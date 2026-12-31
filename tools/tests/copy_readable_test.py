#!/usr/bin/env python3
"""Port 2355 (renut_copy_readable_check): an index buffer, a kept copy's source and a verifier's range that the game gave back are not read.
The renderer's own text (render/draw.cpp: GuestBytesReadable in its Windows form and in the plain one, CopySourceReadable, ReadIndices,
ReadIndices16WithRange, SameAsProven, the verifiers' hashes) over 4.5 GB of real address space whose pages come and go: a read of a page that
is gone ends the program. The heap at 0xE0000000 lies 4 KB further on the host in the Windows form, as it does there.
  python tools/tests/copy_readable_test.py              (with the faults planted: each must be seen)"""
import os
import subprocess
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
CLANG = 'C:/devkitPro/msys2/clang64/bin/clang++.exe'
RENDER = os.path.join(ROOT, 'app', 'src', 'renut_engine', 'gpu', 'render')
DRAW = open(os.path.join(RENDER, 'draw.cpp'), encoding='utf-8').read().replace('\r\n', '\n')


def function(source, start):
    a = source.index('\n' + start) + 1
    return source[a:source.index('\n}\n', a) + 3]


PRELUDE = r'''
#include <windows.h>
#include <algorithm>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <random>
#include <vector>
#include "readable_blocks.h"
#include "copy_pages_rule.h"
#define REXCVAR_GET(name) key_##name
#define RGPU_WARN(...) (void)0
#define REX_KERNEL_MEMORY() (&g_memory)
using u8 = uint8_t; using u32 = uint32_t;
static bool key_renut_copy_readable_check = true, key_renut_readable_memo_chunks = true, key_tt_readable_blocks = true;
static bool key_pgr3_renut_page_hashes = false, key_pgr3_renut_page_hashes_verify = false;
constexpr u32 kMaxDrawIndices = 1u << 20;
static u8 *g_base;                       // the guest's 4 GB, then its physical 512 MB
constexpr uint64_t kPhysicalAt = 0x100000000ull;
static uint64_t HostOf(u32 guest) { return uint64_t(guest) + (REX_PLATFORM_WIN32 && guest >= 0xE0000000u ? 0x1000u : 0u); }
namespace rex::memory {
enum class PageAccess : uint32_t { kNoAccess = 0, kReadOnly = 1, kReadWrite = 3 };
enum class HeapType { kGuestVirtual, kGuestPhysical };
constexpr uint32_t kAccessGenNone = ~0u;
std::atomic<uint64_t> g_page_access_generation{1};
struct BaseHeap {
  uint32_t from = 0, pages = 0; HeapType type = HeapType::kGuestVirtual; std::vector<uint8_t> there; uint64_t generation = 1;
  HeapType heap_type() const { return type; }
  uint64_t access_generation_for(uint32_t, uint32_t, uint32_t *chunk) const { *chunk = kAccessGenNone; return generation; }
  PageAccess QueryRangeAccess(uint32_t lo, uint32_t hi) {
    if (lo < from || (hi - from) >> 12 >= pages) return PageAccess::kNoAccess;
    for (uint32_t p = (lo - from) >> 12; p <= (hi - from) >> 12; ++p) if (!there[p]) return PageAccess::kNoAccess;
    return PageAccess::kReadWrite;
  }
};
struct Memory {
  BaseHeap low, view, physical;
  BaseHeap *GetPhysicalHeap() { return &physical; }
  BaseHeap *LookupHeap(uint32_t a) { return a - low.from < low.pages << 12 && a >= low.from ? &low : a >= 0xE0000000u && a < 0xFFD00000u ? &view : nullptr; }
  uint32_t GetPhysicalAddress(uint32_t a) const { return a < 0xA0000000u || a >= 0xFFD00000u ? UINT32_MAX : (a & 0x1FFFFFFFu) + (a >= 0xE0000000u ? 0x1000u : 0u); }
  uint32_t HostToGuestVirtual(const void *p) const { uint64_t v = uint64_t(static_cast<const u8 *>(p) - g_base); if (v >= 0xE0001000ull && v < 0xFFD01000ull) v -= 0x1000; return uint32_t(v); }
};
}
static rex::memory::Memory g_memory;
namespace detail { static const u8 *GuestVirtualBase() { return g_base; } static const u8 *GuestPhysicalBase() { return g_base + kPhysicalAt; } }
namespace sasrt::gpu_round { enum { kRt2ReadableMemo }; static bool On(int) { return true; } static void Count(int, int = 0, int = 0) {} }
namespace banjo::renut_gpu {
static bool VertexReadableCheckOn() { return true; } static bool TtAbOn(int) { return true; } static bool StoreCardsOn() { return true; }
static uint64_t ContentHash64(const void *p, size_t n) { uint64_t h = n; for (size_t i = 0; i < n; ++i) h = (h ^ static_cast<const u8 *>(p)[i]) * 1099511628211ull; return h; }
}
static uint64_t ExactHash(const void *p, size_t n) { return banjo::renut_gpu::ContentHash64(p, n); }
static uint64_t SmallExactHash(const void *p, size_t n) { return banjo::renut_gpu::ContentHash64(p, n); }
static u32 PhysicalOf(const u8 *) { return UINT32_MAX; } static bool CopyPageHeadsOn() { return false; } static u32 NextPageWritten(u32, u32 to, u32) { return to; }
struct PageHashed { const u8 *data = nullptr; size_t size = 0; uint64_t whole = 0; std::vector<uint64_t> pages; };
static PageHashed g_page_hashed[8192]; static uint64_t g_page_hash_stats[4];
struct StreamKey { const u8 *guest; u32 count, stride; }; struct IndexKey { const u8 *src; u32 count; bool is32; };
static std::vector<u32> g_indices;
static void SwapEndian(u32, const void *from, void *to, size_t n) { std::memcpy(to, from, n); }
static bool GuestBytesReadable(const u8 *p, size_t len, bool memo);
using namespace renut::gpu;
'''

MAIN = r'''
static long __stdcall Fault(EXCEPTION_POINTERS *e) {
  std::printf("memory that is gone is read (guest %llX)\n", (unsigned long long)(e->ExceptionRecord->ExceptionInformation[1] - uintptr_t(g_base))); std::fflush(stdout); ExitProcess(1);
}
constexpr u32 kPages = 96;
// A page of the heap 'low' at 0x40000000, or of the physical one from 0x100000 on: seen there, and through the view at 0xE0000000.
static void Page(bool physical, u32 page, bool there) {
  rex::memory::BaseHeap &h = physical ? g_memory.physical : g_memory.low; h.there[page] = there; ++h.generation; ++rex::memory::g_page_access_generation;
  const u32 at = h.from + (page << 12);
  for (u8 *p : {g_base + (physical ? kPhysicalAt + at : uint64_t(at)), physical ? g_base + HostOf(0xE0000000u + at - 0x1000u) : nullptr}) if (p) {
    if (there) { if (!VirtualAlloc(p, 4096, MEM_COMMIT, PAGE_READWRITE)) { std::puts("no memory"); ExitProcess(2); } std::memset(p, int(page), 4096); }
    else VirtualFree(p, 4096, MEM_DECOMMIT);
  }
}
int main() {
  SetUnhandledExceptionFilter(Fault);
  g_base = static_cast<u8 *>(VirtualAlloc(nullptr, 0x120010000ull, MEM_RESERVE, PAGE_NOACCESS));
  if (!g_base) return std::puts("no address space"), 2;
  using namespace rex::memory;
  g_memory.low = {0x40000000u, kPages, HeapType::kGuestVirtual, std::vector<uint8_t>(kPages)};
  g_memory.physical = {0x100000u, kPages, HeapType::kGuestVirtual, std::vector<uint8_t>(kPages)};
  g_memory.view = {0xE0000000u, 0, HeapType::kGuestPhysical, {}};
  std::mt19937 r(2355); for (u32 i = 0; i < kPages; ++i) Page(false, i, r() % 8 != 0), Page(true, i, r() % 8 != 0);
  uint64_t n[2] = {}; int bad = 0;
  for (int step = 0; step < 400000 && !bad; ++step) {
    if (r() % 3 == 0) Page(r() % 2, r() % kPages, r() % 8 != 0);
    const bool physical = r() % 3 != 0, view = physical && r() % 2, is32 = r() % 2;
    const BaseHeap &h = physical ? g_memory.physical : g_memory.low;
    const u32 count = 1 + r() % 3000, size = is32 ? 4 : 2, bytes = count * size, off = (r() % (kPages * 4096 - 12000)) & ~3u;
    const u8 *const p = view ? g_base + HostOf(0xE0000000u + h.from + off - 0x1000u) : g_base + (physical ? kPhysicalAt : 0) + h.from + off;
    bool there = true; for (u32 a = off >> 12; a <= (off + bytes - 1) >> 12; ++a) there &= h.there[a] != 0;
    ++n[there]; u32 lo = 0, hi = 0; bool got = there;
    switch (r() % 6) {
      case 0: got = ReadIndices(p, count, is32, 2); break;
      case 1: got = is32 ? there : ReadIndices16WithRange(p, count, 1, lo, hi); break;
      case 2: got = SameAsProven(p, bytes, 1, there ? banjo::renut_gpu::ContentHash64(p, bytes) : 7); break;
      case 3: got = VerifyGuestStream({p, count, size}) != 0; break;
      case 4: got = VerifyIndices({p, count, is32}) != 0; break;
      default: got = GuestBytesReadable(p, bytes, r() % 2); break;
    }
    if (got != there) { std::printf("step %d: %u bytes at %llX are %s, the answer is another\n", step, bytes, (unsigned long long)(p - g_base), there ? "there" : "gone"); bad = 1; }
  }
  std::vector<u8> own(4096, 5);  // the renderer's own copies (Draw*UP) are always read
  if (!ReadIndices(own.data(), 1024, true, 2)) { std::puts("the renderer's own memory is refused"); bad = 1; }
  std::printf("%llu ranges there, %llu not\n", (unsigned long long)n[1], (unsigned long long)n[0]); std::fflush(stdout);
  ExitProcess(bad || n[0] < 50000 || n[1] < 50000);
}
'''


def program(draw, windows):
    parts = [PRELUDE, function(draw, 'static bool CopySourceReadable('), function(draw, 'bool SameAsProven('), function(draw, 'uint64_t HashGuestStream('),
             function(draw, 'uint64_t VerifyGuestStream('), function(draw, 'uint64_t HashIndices('), function(draw, 'uint64_t VerifyIndices('),
             function(draw, 'bool ReadIndices('), function(draw, 'bool ReadIndices16WithRange('), 'static renut::gpu::readable_blocks::Kept g_readable_blocks;\n',
             'static bool GuestBytesReadableAsk(const u8 *p, size_t len, bool memo, bool blocks, uint64_t process);\n',
             function(draw, 'static bool GuestBytesReadable(const u8 *p, size_t len, bool memo = true) {').replace('bool memo = true', 'bool memo'),
             function(draw, '[[gnu::noinline]] static bool GuestBytesReadableAsk('), MAIN]
    with tempfile.TemporaryDirectory() as tmp:
        path, exe = os.path.join(tmp, 'copy_readable.cpp'), os.path.join(tmp, 'copy_readable.exe')
        open(path, 'w', encoding='utf-8').write('\n'.join(parts))
        env = dict(os.environ, PATH=os.path.dirname(CLANG) + os.pathsep + os.environ['PATH'])
        r = subprocess.run([CLANG, '-std=c++23', '-O1', '-static', '-w', '-DNOMINMAX', '-DWIN32_LEAN_AND_MEAN', '-DREX_PLATFORM_WIN32=%d' % windows, '-DREX_PLATFORM_MAC=0',
                            '-I', RENDER, '-I', os.path.join(ROOT, 'app', 'src'), path, '-o', exe], capture_output=True, text=True, env=env)
        if r.returncode:
            sys.exit('copy_readable_test: does not compile:\n' + r.stderr[:3000])
        r = subprocess.run([exe], capture_output=True, text=True, env=env, timeout=100)
        return r.returncode, r.stdout.strip()


# (the text, what takes its place, seen in the Windows form (1) or in the plain one (0))
FAULTS = {
    'an index buffer read unasked': (' || !CopySourceReadable(src, size_t(count) * (is32 ? 4 : 2)))  // port 2355', ')', 0),
    '16-bit indices read unasked': (' || !CopySourceReadable(src, size_t(count) * 2))  // port 2355', ')', 0),
    'a copy compared unasked': ('  if (!CopySourceReadable(data, size)) [[unlikely]]', '  if (false)', 0),
    'the verifier of the streams': ('return CopySourceReadable(key.guest, size_t(key.count) * key.stride, false) ?', 'return true ?', 0),
    'the verifier of the indices': ('return CopySourceReadable(key.src, size_t(key.count) * (key.is32 ? 4 : 2), false) ?', 'return true ?', 0),
    'Windows: always yes': ('  return GuestBytesReadableAsk(p, len, memo, false, 0);\n', '  return true;\n', 1),
    "Windows: the view's host offset kept": ('    address = memory->HostToGuestVirtual(p);  // port 2355\n', '    address = uint64_t(p - vbase);\n', 1),
}


def main():
    for windows in (1, 0):
        status, out = program(DRAW, windows)
        print('%s form: %s' % ('Windows' if windows else 'plain', out))
        if status:
            sys.exit('copy_readable_test: failed')
    for what, (old, new, windows) in FAULTS.items():
        if DRAW.count(old) != 1:
            sys.exit('copy_readable_test: %s: %d places' % (what, DRAW.count(old)))
        status, out = program(DRAW.replace(old, new), windows)
        print('planted (%s): %s' % (what, out.split('\n')[0] if status else 'NOT SEEN'))
        if not status:
            sys.exit('copy_readable_test: failed')
    # Where a whole copy and a fetch copy are made, the source is asked about before it is read.
    whole, fetch = function(DRAW, 'CachedStream *WholeStreamCopy('), function(DRAW, 'const FetchPoolEntry *FetchPoolCopy(')
    if not 0 < whole.find('CopySourceReadable(key.guest') < whole.index('ConvertVertices(') or not 0 < fetch.find('CopySourceReadable(src, size)') < fetch.index('std::memcpy('):
        sys.exit('copy_readable_test: a whole copy is made of memory nobody asked about')
    print('copy_readable_test: ok')


if __name__ == '__main__':
    main()
