/* Port 2257: sdk/switch_pack/loader.c on the PC, against a kernel made for it. switch_pack_test.py builds it and makes the NROs.
 *   switch_pack_kernel PACKED.nro PLAIN.nro CASE        prints "ok ..." and ends with 0, or says what is wrong
 * The heap and the address space are two blocks of memory; a mapping copies the pages to their address (and back when it is undone), the
 * lent ones are filled with rubbish meanwhile: what reads or writes the wrong side is found out.
 */
#define REX_PACK_TEST 1
#include "loader.h"
#include <assert.h>
#include <rex/switch_program_pack.h>

#include <setjmp.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static_assert(sizeof(RexProgramPack) == 88, "the C side");
#define PAGE 0x1000ull
#define BLOCK 0x200000ull
#define HEAP_PAGES (128 << 8)   /* 128 MB */
#define SPACE_PAGES (160 << 8)  /* 160 MB */
enum { FREE = 0, CODE = 3, DATA = 4, HEAP = 5 };
typedef struct {
  u8 type, attr, perm;
  u64 pair; /* a mapped page: its memory; a lent one: 0 */
} Page;
static u8 *heap, *space;
static Page hp[HEAP_PAGES], sp_[SPACE_PAGES];
static u64 heap_pages;          /* what svcSetHeapSize gave */
static u8 *image;
static jmp_buf out;
static struct { u64 x0, x1, to, sp, lr; } went;
static struct { u64 result, lr, sp; } left;
static u32 failed;
static int refuse_maps, refuse_perm, refuse_unmap, maps, sleeps, notes, no_heap;
static u64 busy_page; static int busy_until;
extern u64 rex_pack_program;
__attribute__((noreturn)) void RexPackBoot(const RexLoaderEntry *loader, u64 thread, u64 lr, u64 sp);
__attribute__((noreturn)) void RexPackComeBack(u64 result);

#define CHECK(c) do { if (!(c)) { printf("line %d: %s\n", __LINE__, #c); exit(1); } } while (0)

static Page *PageOf(u64 at) {
  if (at >= (u64)heap && at < (u64)heap + heap_pages * PAGE) return &hp[(at - (u64)heap) / PAGE];
  if (at >= (u64)space && at < (u64)space + SPACE_PAGES * PAGE) return &sp_[(at - (u64)space) / PAGE];
  return 0;
}
u32 SvcSetHeapSize(u64 *address, u64 size) {
  if (no_heap || size % BLOCK || size / PAGE > HEAP_PAGES) return 0xD001;
  for (u64 i = size / PAGE; i < heap_pages; ++i) CHECK(hp[i].type == HEAP && !hp[i].attr); /* only what is nobody's is taken away */
  for (u64 i = heap_pages; i < size / PAGE; ++i) hp[i] = (Page){HEAP, 0, 3, 0};
  heap_pages = size / PAGE;
  *address = (u64)heap;
  return 0;
}
u32 SvcQueryMemory(RexMemoryInfo *info, u64 at) {
  Page *p = PageOf(at);
  if (!p) { *info = (RexMemoryInfo){at & ~(PAGE - 1), PAGE, 0x10, 0, 0, 0, 0, 0}; return 0; }
  at &= ~(PAGE - 1);
  u64 begin = at, end = at + PAGE;
  for (Page *q; (q = PageOf(begin - PAGE)) && q->type == p->type && q->attr == p->attr && q->perm == p->perm;) begin -= PAGE;
  for (Page *q; (q = PageOf(end)) && q->type == p->type && q->attr == p->attr && q->perm == p->perm;) end += PAGE;
  *info = (RexMemoryInfo){begin, end - begin, p->type, p->attr, p->perm, 0, 0, 0};
  return 0;
}
u32 SvcGetInfo(u64 *v, u32 type, u32 handle, u64 sub) {
  CHECK(type == 11 ? handle == 0 && sub < 4 : handle == 0xFFFF8001u && sub == 0);
  *v = type == 12 ? (u64)space : type == 13 ? SPACE_PAGES * PAGE : type == 4 ? (u64)heap : type == 5 ? HEAP_PAGES * PAGE :
       type == 14 ? (u64)space : type == 15 ? 16 * BLOCK : type == 11 ? (u64)rand() << 32 | (u64)rand() : 0;
  return 0;
}
u32 SvcMapProcessCodeMemory(u32 process, u64 to, u64 from, u64 size) {
  ++maps;
  if (refuse_maps) { if (refuse_maps > 0) --refuse_maps; return 0xDC01; }
  CHECK(process == 77 || process == 0xFFFF8001u);
  CHECK(size && !((to | from | size) & (PAGE - 1)));
  for (u64 i = 0; i < size; i += PAGE) {
    Page *f = PageOf(from + i), *t = PageOf(to + i);
    if (!f || !t || f->type != HEAP || f->attr || f->perm != 3 || t->type != FREE) return 0xD401;
  }
  for (u64 i = 0; i < size; i += PAGE) {
    memcpy((void *)(to + i), (void *)(from + i), PAGE);
    memset((void *)(from + i), 0xCC, PAGE);
    *PageOf(from + i) = (Page){HEAP, 1, 0, 0};
    *PageOf(to + i) = (Page){CODE, 0, 0, from + i};
  }
  return 0;
}
u32 SvcUnmapProcessCodeMemory(u32 process, u64 to, u64 from, u64 size) {
  if (refuse_unmap) return 0xD401;
  CHECK(process == 77 || process == 0xFFFF8001u);
  for (u64 i = 0; i < size; i += PAGE) {
    Page *f = PageOf(from + i), *t = PageOf(to + i);
    if (!f || !t || t->pair != from + i || f->attr != 1 || (to + i == busy_page && sleeps < busy_until)) return 0xD401;
  }
  for (u64 i = 0; i < size; i += PAGE) {
    memcpy((void *)(from + i), (void *)(to + i), PAGE);
    memset((void *)(to + i), 0xDD, PAGE);
    *PageOf(from + i) = (Page){HEAP, 0, 3, 0};
    *PageOf(to + i) = (Page){FREE, 0, 0, 0};
  }
  return 0;
}
u32 SvcSetProcessMemoryPermission(u32 process, u64 at, u64 size, u32 perm) {
  (void)process;
  if (refuse_perm && !--refuse_perm) return 0xD801;
  for (u64 i = 0; i < size; i += PAGE) {
    Page *p = PageOf(at + i);
    CHECK(p && (p->type == CODE || p->type == DATA));
    p->perm = (u8)perm;
    if (perm == 3) p->type = DATA;
  }
  return 0;
}
void SvcExitProcess(void) { longjmp(out, 4); }
void SvcSleepThread(u64 ns) { CHECK(ns == 1000000); ++sleeps; }
void SvcBreak(u32 reason, u64 a, u64 b) {
  if (reason & 0x80000000u) { ++notes; return; }
  CHECK(b == 4);
  failed = *(const u32 *)a;
  longjmp(out, 3);
}
u64 Ticks(void) { static u64 t = 1000; return t += 5; }
void FlushData(u64 at, u64 size) { CHECK(PageOf(at) && PageOf(at + size - 1)); }
const u8 *RexPackImage(void) { return image; }
void RexPackGo(u64 x0, u64 x1, u64 to, u64 sp, u64 lr) { went.x0 = x0; went.x1 = x1; went.to = to; went.sp = sp; went.lr = lr; longjmp(out, 1); }
void RexPackLeave(u64 result, u64 lr, u64 sp) { left.result = result; left.lr = lr; left.sp = sp; longjmp(out, 2); }
void RexPackReturn(void) {}

static u8 *Aligned(u64 bytes) { u8 *p = malloc(bytes + BLOCK); CHECK(p); return (u8 *)(((u64)p + BLOCK - 1) & ~(BLOCK - 1)); }
static u8 *File(const char *name, u64 *size) {
  FILE *f = fopen(name, "rb"); CHECK(f); fseek(f, 0, SEEK_END); *size = (u64)ftell(f); rewind(f);
  u8 *d = malloc(*size); CHECK(fread(d, 1, *size, f) == *size); fclose(f); return d;
}
static u32 U32(const u8 *p) { u32 v; memcpy(&v, p, 4); return v; }
static int Is(const char *a, const char *b) { return strcmp(a, b) == 0; }

int main(int argc, char **argv) {
  CHECK(argc == 4);
  const char *const what = argv[3];
  u64 packed_size, plain_size;
  u8 *const packed = File(argv[1], &packed_size), *const plain = File(argv[2], &plain_size);
  const u64 image_bytes = U32(packed + 0x18), program = U32(plain + 0x18), bss = U32(plain + 0x38);
  const u64 whole = (program + bss + PAGE - 1) & ~(PAGE - 1);
  RexPackParams p;
  memcpy(&p, packed + REX_PACK_PARAMS_AT, sizeof(p));
  heap = Aligned(HEAP_PAGES * PAGE); space = Aligned(SPACE_PAGES * PAGE);
  memset(heap, 0xEE, HEAP_PAGES * PAGE); memset(space, 0xDD, SPACE_PAGES * PAGE);
  srand((unsigned)strlen(what) * 77u + 5u);
  const int emulator = Is(what, "emulator") || Is(what, "emulator_no_heap");
  RexLoaderEntry env[64] = {{1, 0, {11, 0}}, {10, 1, {77, 0}}, {5, 0, {0, 12345}}, {3, 1, {0, 0}}, {0, 0, {111, 222}}};
  if (!emulator) {  /* hbloader: the NRO at the heap's start, mapped at any page */
    u64 a;
    CHECK(SvcSetHeapSize(&a, Is(what, "small_heap") ? (image_bytes + whole) / BLOCK * BLOCK : HEAP_PAGES * PAGE) == 0);
    memcpy(heap, packed, image_bytes);
    image = space + 37 * PAGE;
    CHECK(SvcMapProcessCodeMemory(77, (u64)image, (u64)heap, image_bytes) == 0);
    for (int i = 0; i < 3; ++i)
      CHECK(SvcSetProcessMemoryPermission(77, (u64)image + U32(packed + 0x20 + 8 * i), U32(packed + 0x24 + 8 * i), i == 0 ? 5 : i == 1 ? 1 : 3) == 0);
    env[3].value[0] = (u64)heap + image_bytes;
    env[3].value[1] = heap_pages * PAGE - image_bytes;
  } else {
    image = space + 37 * PAGE;
    memcpy(image, packed, image_bytes);
    for (u64 i = 0; i < image_bytes / PAGE; ++i) sp_[37 + i] = (Page){CODE, 0, 1, 0};
    no_heap = Is(what, "emulator_no_heap");
  }
  maps = 0;
  if (Is(what, "places")) refuse_maps = 5;
  if (Is(what, "no_place")) refuse_maps = -1;
  if (Is(what, "no_permission")) refuse_perm = 2;
  if (Is(what, "damaged")) image[p.pack_at + p.pack_bytes / 2] ^= 4;
  if (Is(what, "not_packed")) memset(image + REX_PACK_PARAMS_AT, 0, sizeof(p));
  if (Is(what, "no_process")) env[1].key = 14;
  if (Is(what, "no_heap_entry")) env[3].key = 14;
  if (Is(what, "endless")) for (int i = 4; i < 64; ++i) env[i].key = 14;
  if (Is(what, "lent_page")) hp[image_bytes / PAGE + 900] = (Page){HEAP, 1, 0, 0};
  if (Is(what, "lent_bss")) hp[((p.pack_at + p.spare_bytes + BLOCK - 1) / BLOCK * BLOCK + whole) / PAGE - 1] = (Page){HEAP, 4, 3, 0};
  if (Is(what, "pack_stays")) refuse_unmap = 1;
  if (Is(what, "other_loader")) env[3].value[0] += 5 * PAGE, env[3].value[1] -= 5 * PAGE;  /* its NRO not right in front of the heap */
  static const struct { const char *name; u32 why; } kFails[] = {
      {"damaged", 5}, {"not_packed", 1}, {"no_process", 2}, {"no_heap_entry", 2}, {"endless", 2}, {"small_heap", 3}, {"lent_page", 4},
      {"lent_bss", 4}, {"no_place", 7}, {"no_permission", 8}, {"old_program", 6}, {"emulator_no_heap", 2}};
  u32 want = 0;
  for (unsigned i = 0; i < sizeof(kFails) / sizeof(*kFails); ++i) if (Is(what, kFails[i].name)) want = kFails[i].why;

  int how = setjmp(out);
  if (!how) RexPackBoot(emulator ? 0 : env, emulator ? 9 : ~0ull, 0x1111, 0x2220);
  if (want) {
    CHECK(how == 3 && failed == (347 | (100 + want) << 9) && !rex_pack_program);
    printf("ok %s: stops with 2347-%04u\n", what, failed >> 9);
    return 0;
  }
  if (how == 3) printf("stopped with 2347-%04u\n", failed >> 9);
  CHECK(how == 1);

  /* The program as hbloader would have left it, but for its block. */
  CHECK(went.to % BLOCK == 0 && went.to == rex_pack_program && went.sp == 0x2220);
  u8 *const now = (u8 *)went.to;
  RexProgramPack b;
  memcpy(&b, now + p.block_at, sizeof(b));
  CHECK(memcmp(now, plain, p.block_at) == 0 && memcmp(now + p.block_at + sizeof(b), plain + p.block_at + sizeof(b), program - p.block_at - sizeof(b)) == 0);
  CHECK(memcmp(b.magic, plain + p.block_at, 16) == 0 && b.version == 1);
  for (u64 i = program; i < whole; ++i) CHECK(now[i] == 0);
  CHECK(b.mapped == went.to && b.bytes == whole && b.source % BLOCK == 0 && b.packed_bytes == p.pack_bytes && b.ticks);
  for (int i = 0; i < 3; ++i) {
    const u64 at = U32(plain + 0x20 + 8 * i), size = i < 2 ? U32(plain + 0x24 + 8 * i) : whole - at;
    for (u64 k = 0; k < size; k += PAGE) CHECK(PageOf(went.to + at + k)->perm == (i == 0 ? 5 : i == 1 ? 1 : 3) && PageOf(went.to + at + k)->pair == b.source + at + k);
  }
  CHECK(PageOf(went.to + whole) == 0 || PageOf(went.to + whole)->type == FREE || PageOf(went.to + whole)->pair == 0 || PageOf(went.to + whole)->pair < b.source);
  if (emulator) {
    CHECK(went.x0 == 0 && went.x1 == 9 && went.lr == 0x1111 && !b.spare && !b.spare_bytes && notes == 0);
    CHECK(b.heap_taken == heap_pages * PAGE && b.heap_taken >= whole && b.heap_taken < whole + 3 * BLOCK);
    u64 a;
    CHECK(SvcSetHeapSize(&a, HEAP_PAGES * PAGE) == 0);  /* the program's own call: the rest is its heap */
    for (u64 i = b.heap_taken; i < HEAP_PAGES * PAGE; i += PAGE) CHECK(PageOf((u64)heap + i)->attr == 0);
    printf("ok %s: %llu MB taken\n", what, (unsigned long long)(b.heap_taken >> 20));
    return 0;
  }
  const RexLoaderEntry *const e = (const RexLoaderEntry *)went.x0;
  CHECK(e != env && went.x1 == ~0ull && went.lr == (u64)RexPackReturn && b.heap_taken == 0 && notes == 1);
  CHECK(e[0].key == 1 && e[1].value[0] == 77 && e[2].value[1] == 12345 && e[4].key == 0 && e[4].value[0] == 111 && e[4].value[1] == 222);
  CHECK(e[3].key == 3 && e[3].value[0] == b.source + whole && e[3].value[0] + e[3].value[1] == (u64)heap + heap_pages * PAGE);
  for (u64 i = e[3].value[0]; i < e[3].value[0] + e[3].value[1]; i += PAGE) CHECK(PageOf(i)->attr == 0 && PageOf(i)->perm == 3);
  if (Is(what, "places")) CHECK(maps >= 6);
  if (Is(what, "pack_stays") || Is(what, "other_loader")) {
    CHECK(!b.spare && !b.spare_bytes);
    refuse_unmap = 0;
  } else {
    CHECK(b.spare == (u64)heap + p.pack_at && b.spare + b.spare_bytes == b.source && b.spare_bytes >= p.spare_bytes);
    CHECK(b.source - (u64)heap < p.pack_at + (p.spare_bytes > image_bytes ? p.spare_bytes : image_bytes) + 2 * BLOCK);  /* at most 2 MB and a little lost */
    for (u64 i = b.spare; i < b.source; i += PAGE) CHECK(PageOf(i)->attr == 0 && PageOf(i)->perm == 3);
    memset((void *)b.spare, 0x5A, b.spare_bytes);  /* the program uses it */
  }
  memset((void *)e[3].value[0], 0x5B, e[3].value[1]);

  /* It goes back to hbloader. */
  if (Is(what, "busy") || Is(what, "stuck")) busy_page = went.to + U32(plain + 0x30), busy_until = Is(what, "busy") ? 50 : 1 << 30;
  sleeps = 0;
  if (Is(what, "spare_lent")) hp[(b.spare - (u64)heap) / PAGE + 3].attr = 4;
  how = setjmp(out);
  if (!how) RexPackComeBack(0x1234);
  CHECK(!rex_pack_program);
  if (Is(what, "stuck") || Is(what, "spare_lent")) {
    CHECK(how == 4 && (Is(what, "stuck") ? sleeps == 199 : sleeps == 0));
    printf("ok %s: the process ends\n", what);
    return 0;
  }
  CHECK(how == 2 && left.result == 0x1234 && left.lr == 0x1111 && left.sp == 0x2220 && notes == 3);
  if (Is(what, "busy")) CHECK(sleeps == 50);
  /* hbloader takes its NRO out: segment by segment, from its own copy. */
  for (int i = 0; i < 3; ++i) {
    const u64 at = U32(packed + 0x20 + 8 * i), size = U32(packed + 0x24 + 8 * i);
    CHECK(SvcUnmapProcessCodeMemory(77, (u64)image + at, (u64)heap + at, size) == 0);
  }
  for (u64 i = 0; i < SPACE_PAGES; ++i) CHECK(sp_[i].type == FREE);
  for (u64 i = 0; i < heap_pages; ++i) CHECK(hp[i].type == HEAP && hp[i].attr == 0 && hp[i].perm == 3);
  printf("ok %s: %llu bytes at a 2 MB boundary, %llu KB spare, and back\n", what, (unsigned long long)whole, (unsigned long long)(b.spare_bytes >> 10));
  return 0;
}
