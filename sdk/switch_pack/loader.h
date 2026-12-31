#pragma once
// Port 2257: what pack_nro.py writes into the loader, and the kernel calls the loader makes. loader.c.
#include <stdint.h>

typedef uint8_t u8;
typedef uint32_t u32;
typedef uint64_t u64;

// At 0x80 of the NRO (start.S). All zero in a loader that holds no pack.
#define REX_PACK_PARAMS_AT 0x80
#define REX_PACK_PARAMS_MAGIC 0x4B50584552ull  // "REXPK"
typedef struct {
  u64 magic;
  u64 pack_at, pack_bytes;  // one zstd frame with its size and its checksum, on a page of its own; the rest of its last page is zero
  u64 image_bytes;          // the loader and the pack: the NRO's size for hbloader
  u64 program_bytes;        // the program's NRO, unpacked (its bss not counted)
  u64 block_at;             // RexProgramPack in it
  u64 spare_bytes;          // the memory from the pack on that the program would like as one piece
  u64 calls;                // the first bytes of the program whose call instructions hold absolute targets (0: none)
  u64 plain_bytes, reserved;  // the unpacked NRO's file (pack_nro.py --unpack)
} RexPackParams;

typedef struct {
  u64 addr, size;
  u32 type, attr, perm, ipc_refs, device_refs, pad;
} RexMemoryInfo;

typedef struct {
  u32 key, flags;
  u64 value[2];
} RexLoaderEntry;  // the homebrew ABI's (libnx env.c)

// start.S (a test has its own). Hidden: an address of theirs is a distance, not a word somebody must relocate (loader.ld refuses those).
#pragma GCC visibility push(hidden)
const u8 *RexPackImage(void);
__attribute__((noreturn)) void RexPackGo(u64 x0, u64 x1, u64 to, u64 sp, u64 lr);
__attribute__((noreturn)) void RexPackLeave(u64 result, u64 lr, u64 sp);
void RexPackReturn(void);
#pragma GCC visibility pop

#if defined(__aarch64__) && !defined(REX_PACK_TEST)
#define REX_SVC(n) __asm__ volatile("svc %[id]" : "+r"(x0), "+r"(x1), "+r"(x2), "+r"(x3) : [id] "i"(n) \
                                    : "x4", "x5", "x6", "x7", "x8", "x9", "x10", "x11", "x12", "x13", "x14", "x15", "x16", "x17", "cc", "memory")
#define REX_SVC_ARGS(a, b, c, d) register u64 x0 __asm__("x0") = (a), x1 __asm__("x1") = (b), x2 __asm__("x2") = (c), x3 __asm__("x3") = (d)
static inline u32 SvcSetHeapSize(u64 *address, u64 size) {
  REX_SVC_ARGS(0, size, 0, 0);
  REX_SVC(0x01);
  *address = x1;
  return (u32)x0;
}
static inline u32 SvcQueryMemory(RexMemoryInfo *info, u64 address) {
  REX_SVC_ARGS((u64)info, 0, address, 0);
  REX_SVC(0x06);
  return (u32)x0;
}
static inline void SvcExitProcess(void) {
  REX_SVC_ARGS(0, 0, 0, 0);
  REX_SVC(0x07);
}
static inline void SvcSleepThread(u64 ns) {
  REX_SVC_ARGS(ns, 0, 0, 0);
  REX_SVC(0x0B);
}
static inline void SvcBreak(u32 reason, u64 a, u64 b) {
  REX_SVC_ARGS(reason, a, b, 0);
  REX_SVC(0x26);
}
static inline u32 SvcGetInfo(u64 *out, u32 type, u32 handle, u64 sub) {
  REX_SVC_ARGS(0, type, handle, sub);
  REX_SVC(0x29);
  *out = x1;
  return (u32)x0;
}
static inline u32 SvcSetProcessMemoryPermission(u32 process, u64 at, u64 size, u32 perm) {
  REX_SVC_ARGS(process, at, size, perm);
  REX_SVC(0x73);
  return (u32)x0;
}
static inline u32 SvcMapProcessCodeMemory(u32 process, u64 to, u64 from, u64 size) {
  REX_SVC_ARGS(process, to, from, size);
  REX_SVC(0x77);
  return (u32)x0;
}
static inline u32 SvcUnmapProcessCodeMemory(u32 process, u64 to, u64 from, u64 size) {
  REX_SVC_ARGS(process, to, from, size);
  REX_SVC(0x78);
  return (u32)x0;
}
static inline u64 Ticks(void) {
  u64 t;
  __asm__ volatile("isb\n\tmrs %0, cntpct_el0" : "=r"(t));
  return t;
}
static inline void FlushData(u64 at, u64 size) {
  u64 line;
  __asm__ volatile("mrs %0, ctr_el0" : "=r"(line));
  line = 4ull << ((line >> 16) & 15);
  for (u64 p = at & ~(line - 1); p < at + size; p += line) __asm__ volatile("dc civac, %0" : : "r"(p) : "memory");
  __asm__ volatile("dsb sy" : : : "memory");
}
#else
u32 SvcSetHeapSize(u64 *address, u64 size);
u32 SvcQueryMemory(RexMemoryInfo *info, u64 address);
void SvcExitProcess(void);
void SvcSleepThread(u64 ns);
void SvcBreak(u32 reason, u64 a, u64 b);
u32 SvcGetInfo(u64 *out, u32 type, u32 handle, u64 sub);
u32 SvcSetProcessMemoryPermission(u32 process, u64 at, u64 size, u32 perm);
u32 SvcMapProcessCodeMemory(u32 process, u64 to, u64 from, u64 size);
u32 SvcUnmapProcessCodeMemory(u32 process, u64 to, u64 from, u64 size);
u64 Ticks(void);
void FlushData(u64 at, u64 size);
#endif
