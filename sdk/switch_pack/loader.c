/*
 * Port 2257: the packed NRO's loader. The idea is mf2_nx 0.3.0's (MasaGratoR, 2026-12-30, from fnxf_xiii_lr; GPL-3.0): the NRO on the card is a
 * small program with the real one packed inside; it unpacks that to a 2 MB boundary of the heap and maps it at an address on such a boundary, so
 * the kernel can use 2 MB blocks for the code and the data. hbloader maps an NRO at any 4 KB page, for which the program had to copy itself at
 * its start (switch_code_blocks.cpp) while its first copy stayed in the heap.
 *
 * Written anew for the base, with these differences:
 *  - zstd instead of LZ4: Katamari's 48.0 MB are 18.3 packed (LZ4: 27.9).
 *  - The pack lies in the NRO's image, which hbloader has read already, not in its romfs: no file is opened here, so argv, the card and a port's
 *    own romfs do not matter. Its pages go back to the heap: the program gets them as RexProgramPack.spare, before its own memory.
 *  - The program can go back to hbloader (envSetNextLoad, port 205): RexPackComeBack takes it out again and puts the loader's own pages
 *    back as hbloader mapped them, or hbloader would stop with 2347-0024. (The peer's process ends there.)
 *  - Without a loader (an emulator) the heap is taken here, and the program told how much of it is its own.
 *  - The memory it is about to write is asked for first, a refused address is tried again elsewhere, and what cannot go on ends with a number of
 *    its own: 2347-0100 + one of kNo... below (docs/switch-packed-nro.md).
 *
 * No C library but memcpy and its like, no libnx, nothing opened, the thread's own words not touched. tools/tests/switch_pack_test.py runs this file
 * on the PC against a kernel made for it.
 */
#include "loader.h"

#include <stdlib.h>
#include <string.h>

#define ZSTD_STATIC_LINKING_ONLY
#include "zstd.h"

#include <rex/switch_program_pack.h>

enum {  // 2347-0100 + n
  kNoPack = 1,         // the NRO is not what pack_nro.py wrote
  kNoHeap = 2,         // the loader names no heap or no process handle
  kNoRoom = 3,         // the heap is too small for the program
  kNoPlainMemory = 4,  // that part of the heap is lent to somebody
  kNoUnpacking = 5,    // the pack is damaged
  kNoProgram = 6,      // what came out is no NRO, or not one for this loader
  kNoPlace = 7,        // no free address, or the kernel refuses each
  kNoPermission = 8,
};

enum { kEndOfList = 0, kOverrideHeap = 3, kProcessHandle = 10, kEntries = 48 };
enum { kPermR = 1, kPermRw = 3, kPermRx = 5 };
enum { kMemHeap = 5, kMemLent = 1 };
enum { kInfoAlias = 2, kInfoHeap = 4, kInfoRandom = 11, kInfoAslr = 12, kInfoStack = 14 };  // an address; its size is the next one
#define kSelf 0xFFFF8001u  // the kernel's word for this process
#define kBlock 0x200000ull
#define kPage 0x1000ull
#define UP(v, a) (((v) + (a) - 1) & ~((u64)(a) - 1))

#if !defined(REX_PACK_TEST)
// Named by the unpacker for contexts and dictionaries of its own making; it has none here. (The C library's bring a heap along.)
void *malloc(size_t bytes) { return (void)bytes, (void *)0; }
void *calloc(size_t count, size_t bytes) { return (void)count, (void)bytes, (void *)0; }
void free(void *memory) { (void)memory; }
#endif

typedef struct {
  u32 magic, version, size, flags;
  struct {
    u32 at, size;
  } segment[3];
  u32 bss, reserved;
} Nro;  // at 0x10

u64 rex_pack_program = 0;  // its first instruction (start.S hands faults on to it)
static RexLoaderEntry g_entries[kEntries];
static struct {
  u64 lr, sp;                         // hbloader's
  u64 to, from;                       // the program: mapped here, its memory there
  u64 at[3], size[3];                 // its segments, the last one with the bss
  u64 pack, pack_memory, pack_bytes;  // this NRO's own pages that were given to the heap (bytes 0: none)
  u32 process;
} g;

__attribute__((noreturn)) static void Fail(u32 why) {
  const u32 result = 347 | (100 + why) << 9;
  SvcBreak(0, (u64)&result, sizeof(result));
  for (;;) SvcExitProcess();
}

static u64 Info(u32 type) {
  u64 v = 0;
  return SvcGetInfo(&v, type, kSelf, 0) == 0 ? v : 0;
}

// Is every page of [at, end) the process's own heap, lent to nobody?
static int Plain(u64 at, u64 end) {
  while (at < end) {
    RexMemoryInfo m;
    if (SvcQueryMemory(&m, at) != 0 || (m.type & 0xFF) != kMemHeap || m.perm != kPermRw || m.attr != 0 || m.addr + m.size <= at) return 0;
    at = m.addr + m.size;
  }
  return 1;
}

static int Overlaps(u64 at, u64 size, u32 info) {
  const u64 begin = Info(info), bytes = Info(info + 1);
  return bytes && at < begin + bytes && begin < at + size;
}

// Maps 'bytes' of memory at 'from' at a random free address on a 2 MB boundary. Its address, or 0.
static u64 MapSomewhere(u64 from, u64 bytes) {
  const u64 region = Info(kInfoAslr), length = Info(kInfoAslr + 1), room = UP(bytes, kBlock);
  const u64 first = UP(region, kBlock);
  if (length < room + 2 * kBlock) return 0;
  const u64 places = (region + length - first - room) / kBlock;
  u64 seed = Ticks() * 0x9E3779B97F4A7C15ull;
  for (u32 i = 0; i < 4; ++i) {
    u64 v = 0;
    if (SvcGetInfo(&v, kInfoRandom, 0, i) == 0) seed = (seed ^ v) * 0xBF58476D1CE4E5B9ull;
  }
  for (u32 tries = 0; tries < 4096; ++tries) {
    seed += 0x9E3779B97F4A7C15ull;
    u64 r = (seed ^ seed >> 30) * 0xBF58476D1CE4E5B9ull;
    r = (r ^ r >> 27) * 0x94D049BB133111EBull;
    const u64 to = first + (r ^ r >> 31) % places * kBlock;
    if (Overlaps(to, room, kInfoHeap) || Overlaps(to, room, kInfoAlias)) continue;
    if (tries < 2048 && Overlaps(to, room, kInfoStack)) continue;  // (the threads' stacks are mapped there: left free where there is a choice)
    RexMemoryInfo m;
    if (SvcQueryMemory(&m, to) != 0 || (m.type & 0xFF) != 0 || m.addr + m.size < to + room) continue;
    if (SvcMapProcessCodeMemory(g.process, to, from, bytes) == 0) return to;
  }
  return 0;
}

// pack_nro.py wrote the targets of the calls (bl) as addresses in the program instead of distances: the same function is then the same four bytes
// everywhere, which packs better. Back to distances.
static void CallsBack(u8 *program, u64 bytes) {
  u32 *const code = (u32 *)program;
  for (u64 i = 0; i < bytes / 4; ++i)
    if (code[i] >> 26 == 0x25) code[i] = 0x94000000u | ((code[i] - (u32)i) & 0x3FFFFFFu);
}

__attribute__((noreturn)) void RexPackBoot(const RexLoaderEntry *loader, u64 thread, u64 lr, u64 sp) {
  const u64 ticks = Ticks();
  const u8 *const image = RexPackImage();
  RexPackParams p;
  memcpy(&p, image + REX_PACK_PARAMS_AT, sizeof(p));
  if (p.magic != REX_PACK_PARAMS_MAGIC || !p.pack_bytes || (p.pack_at & (kPage - 1)) || (p.image_bytes & (kPage - 1)) ||
      p.pack_at + UP(p.pack_bytes, kPage) != p.image_bytes || p.block_at + sizeof(RexProgramPack) > p.program_bytes || p.calls > p.program_bytes)
    Fail(kNoPack);

  // The heap: behind this NRO in hbloader's, whose first bytes are this NRO's pages. Without a loader it is taken now, as large as the program.
  const u64 workspace = ZSTD_estimateDCtxSize();
  u64 heap = 0, heap_end = 0, pack_memory = 0, spare = 0;
  RexLoaderEntry *heap_entry = 0;
  g.process = 0;
  if (loader) {
    u32 n = 0;
    while (n < kEntries && (g_entries[n] = loader[n]).key != kEndOfList) {
      if (g_entries[n].key == kOverrideHeap) heap_entry = &g_entries[n];
      if (g_entries[n].key == kProcessHandle) g.process = (u32)g_entries[n].value[0];
      ++n;
    }
    if (n == kEntries || !heap_entry || !g.process) Fail(kNoHeap);
    heap = heap_entry->value[0];
    heap_end = heap + heap_entry->value[1];
    // Is this NRO's memory where hbloader keeps it, right in front of the heap? Only asked: the kernel refuses a wrong answer below.
    RexMemoryInfo m;
    pack_memory = heap - p.image_bytes + p.pack_at;
    if (heap < p.image_bytes || SvcQueryMemory(&m, pack_memory) != 0 || (m.type & 0xFF) != kMemHeap || !(m.attr & kMemLent) ||
        m.addr + m.size < heap)
      pack_memory = 0;
  } else {
    g.process = kSelf;
    const u64 take = UP(workspace + 64, kBlock) + UP(p.program_bytes, kBlock);  // (the bss comes on top once its size is known)
    if (SvcSetHeapSize(&heap, take) != 0) Fail(kNoHeap);
    heap_end = heap + take;
  }
  if (heap >= heap_end) Fail(kNoHeap);

  // [this NRO | the pack's pages, and what follows them, 'spare_bytes' or more | the program on a 2 MB boundary | the program's heap]. While it
  // unpacks, the unpacker's own memory is in the part behind the pack.
  const u64 work = UP(heap, 64);
  u64 from = work + workspace;
  if (pack_memory && p.spare_bytes < heap_end - pack_memory && from < pack_memory + p.spare_bytes) from = pack_memory + p.spare_bytes;
  from = UP(from, kBlock);
  if (from >= heap_end || heap_end - from < p.program_bytes) Fail(kNoRoom);
  if (!Plain(heap, from + p.program_bytes)) Fail(kNoPlainMemory);

  u8 *const program = (u8 *)from;
  ZSTD_DCtx *const unpacker = ZSTD_initStaticDCtx((void *)work, workspace);
  if (!unpacker || ZSTD_decompressDCtx(unpacker, program, p.program_bytes, image + p.pack_at, p.pack_bytes) != p.program_bytes) Fail(kNoUnpacking);
  CallsBack(program, p.calls);

  Nro nro;
  memcpy(&nro, program + 0x10, sizeof(nro));
  const u64 bytes = UP((u64)nro.size + nro.bss, kPage);
  if (nro.magic != 0x304F524E || nro.size != p.program_bytes || (nro.size & (kPage - 1))) Fail(kNoProgram);
  for (u32 i = 0, end = 0; i < 3; end = nro.segment[i].at + nro.segment[i].size, ++i) {
    if (nro.segment[i].at != end || !nro.segment[i].size || (nro.segment[i].size & (kPage - 1)) || nro.segment[i].size > nro.size - end) Fail(kNoProgram);
    g.at[i] = nro.segment[i].at;
    g.size[i] = nro.segment[i].size;
  }
  if (g.at[2] + g.size[2] != nro.size || p.block_at < g.at[2]) Fail(kNoProgram);
  g.size[2] = bytes - g.at[2];
  const RexProgramPack *const theirs = (const RexProgramPack *)(program + p.block_at);
  if (memcmp(theirs->magic, REX_PROGRAM_PACK_MAGIC, sizeof(theirs->magic)) != 0 || theirs->version != REX_PROGRAM_PACK_VERSION) Fail(kNoProgram);
  if (!loader) {
    u64 same = 0;
    const u64 take = UP(from + bytes - heap, kBlock);
    if (SvcSetHeapSize(&same, take) != 0 || same != heap) Fail(kNoHeap);
    heap_end = heap + take;
  }
  if (heap_end - from < bytes) Fail(kNoRoom);
  if (!Plain(from + nro.size, from + bytes)) Fail(kNoPlainMemory);
  memset(program + nro.size, 0, bytes - nro.size);
  FlushData(from, bytes);

  const u64 to = MapSomewhere(from, bytes);
  if (!to) Fail(kNoPlace);
  if (SvcSetProcessMemoryPermission(g.process, to + g.at[0], g.size[0], kPermRx) != 0 ||
      SvcSetProcessMemoryPermission(g.process, to + g.at[1], g.size[1], kPermR) != 0 ||
      SvcSetProcessMemoryPermission(g.process, to + g.at[2], g.size[2], kPermRw) != 0)
    Fail(kNoPermission);

  // The pack is done with: its pages are heap again.
  g.pack = (u64)image + p.pack_at;
  g.pack_memory = pack_memory;
  g.pack_bytes = 0;
  if (pack_memory && SvcUnmapProcessCodeMemory(g.process, g.pack, pack_memory, p.image_bytes - p.pack_at) == 0) {
    g.pack_bytes = p.image_bytes - p.pack_at;
    spare = pack_memory;
  }

  RexProgramPack *const block = (RexProgramPack *)(to + p.block_at);
  block->mapped = to;
  block->source = from;
  block->bytes = bytes;
  block->packed_bytes = p.pack_bytes;
  block->spare = spare;
  block->spare_bytes = spare ? from - spare : 0;
  block->heap_taken = loader ? 0 : heap_end - heap;
  g.lr = lr;
  g.sp = sp;
  g.to = to;
  g.from = from;
  if (loader) {
    heap_entry->value[0] = from + bytes;
    heap_entry->value[1] = heap_end - (from + bytes);
    SvcBreak(0x80000004u, to, bytes);  // for a debugger only: a module was loaded (hbloader says it of an NRO)
  }
  block->ticks = Ticks() - ticks;
  rex_pack_program = to;
  RexPackGo(loader ? (u64)g_entries : 0, thread, to, sp, loader ? (u64)RexPackReturn : lr);
}

// The program came back (its result): everything as hbloader left it, and back to hbloader, which takes this NRO out next. If that cannot be
// done the process ends: hbloader would stop at its first call.
__attribute__((noreturn)) void RexPackComeBack(u64 result) {
  rex_pack_program = 0;
  SvcBreak(0x80000005u, g.to, g.at[2] + g.size[2]);  // (a module is about to go)
  int ok = 1;
  for (int i = 2; i >= 0 && ok; --i) {  // the data first: a system call of a paused thread may still have a buffer in it, 0.2 s for that
    ok = 0;
    for (u32 tries = 0; tries < 200 && !ok; ++tries) {
      if (tries) SvcSleepThread(1000000);
      ok = SvcUnmapProcessCodeMemory(g.process, g.to + g.at[i], g.from + g.at[i], g.size[i]) == 0;
    }
  }
  if (ok && g.pack_bytes) {
    ok = SvcMapProcessCodeMemory(g.process, g.pack, g.pack_memory, g.pack_bytes) == 0 &&
         SvcSetProcessMemoryPermission(g.process, g.pack, g.pack_bytes, kPermRw) == 0;
  }
  SvcBreak(0x80000006u, g.to, g.at[2] + g.size[2]);
  while (!ok) SvcExitProcess();
  RexPackLeave(result, g.lr, g.sp);
}
