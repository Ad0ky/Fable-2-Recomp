// Port 2453 (gpu/render/cpu_read_watch.cpp, renut_diag_cpu_reads): the watch over real memory, three views of one block as the guest's are.
//   clang++ -std=c++20 -O1 -I app/src tools/tests/cpu_read_watch_test.cpp app/src/renut_engine/gpu/render/cpu_read_watch.cpp -o cpu_read_watch_test && ./cpu_read_watch_test
#if !defined(_WIN32)
#include <cstdio>
int main() { std::puts("cpu_read_watch_test: skipped (Windows only)"); }
#else
#include <windows.h>

#include <atomic>
#include <cstdio>
#include <cstring>
#include <map>
#include <random>
#include <thread>
#include <vector>

#include "renut_engine/gpu/render/cpu_read_watch.h"

using namespace renut::gpu::cpu_read_watch;
static int bad = 0;
static void Check(bool ok, const char *what) {
  if (!ok && bad++ < 8)
    std::printf("  %s\n", what);
}
// Someone else's protection (the SDK's write watch): its handler stands behind the watch's.
static uint8_t *g_others = nullptr;
static std::atomic<int> g_others_faults{0};
static LONG CALLBACK Others(EXCEPTION_POINTERS *info) {
  const uintptr_t at = uintptr_t(info->ExceptionRecord->ExceptionInformation[1]) & ~uintptr_t(0xFFF);
  if (info->ExceptionRecord->ExceptionCode != EXCEPTION_ACCESS_VIOLATION || at != uintptr_t(g_others))
    return EXCEPTION_CONTINUE_SEARCH;
  DWORD before;
  VirtualProtect(g_others, 0x1000, PAGE_READWRITE, &before);
  ++g_others_faults;
  return EXCEPTION_CONTINUE_EXECUTION;
}

int main() {
  constexpr size_t kSize = 1 << 20;
  const HANDLE map = CreateFileMappingA(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0, kSize, nullptr);
  uint8_t *view[4];
  for (auto &v : view)
    v = static_cast<uint8_t *>(MapViewOfFile(map, FILE_MAP_ALL_ACCESS, 0, 0, kSize));
  uint8_t *const own = view[3];  // the renderer's: never watched
  for (size_t i = 0; i < kSize; ++i)
    own[i] = uint8_t(i * 7 + (i >> 12));
  Hit hits[512];
  std::mt19937 rng(5);
  Check(Take(hits, 512) == 0, "hits before anything is watched");
  // One destination after another, some again; each read in a few places by the guest's views and the renderer's own.
  for (int n = 0; n < 4000; ++n) {
    const uint32_t start = rng() % 200 * 0x400, bytes = 1 + rng() % 0x6000;
    const Destination d{start, uint16_t(1 + rng() % 64), uint16_t(1 + rng() % 64), rng() % 64, bytes};
    uint8_t *const at[] = {view[0] + start, view[1] + start, nullptr, view[2] + start};
    Check(Watch(d, at, 4), "not watched");
    volatile uint8_t sink = own[start + rng() % bytes];
    Check(Take(hits, 512) == 0, "the renderer's own read is told");
    std::map<uint8_t *, std::pair<uint32_t, bool>> first;
    for (int k = rng() % 6; k; --k) {
      const uint32_t offset = rng() % bytes;
      uint8_t *const p = view[rng() % 3] + start + offset;
      uint8_t *const page = reinterpret_cast<uint8_t *>(uintptr_t(p) & ~uintptr_t(0xFFF));
      const bool write = rng() % 3 == 0;
      const uint8_t value = own[start + offset];
      if (write)
        *static_cast<volatile uint8_t *>(p) = uint8_t(value + 1);
      else
        sink = *static_cast<volatile uint8_t *>(p);
      Check(write ? own[start + offset] == uint8_t(value + 1) : sink == value, "another byte read or written");
      first.try_emplace(page, offset, write);
    }
    const size_t count = Take(hits, 512);
    Check(count == first.size(), "not one hit a page");
    for (size_t i = 0; i < count; ++i) {
      bool found = false;
      for (const auto &[page, what] : first)
        found |= hits[i].offset == what.first && hits[i].write == what.second;
      Check(found, "a hit at another place, or a read told as a write");
      Check(hits[i].destination.bytes && hits[i].code && hits[i].code < (1u << 28) && hits[i].thread == GetCurrentThreadId(), "a hit without its code or thread");
    }
    // Open again: what is left of it is given back by reading it all.
    for (int v = 0; v < 3; ++v)
      for (uint32_t o = 0; o < bytes; o += 0x400)
        sink = view[v][start + o];
    for (int v = 0; v < 3; ++v)
      sink = view[v][start + bytes - 1];
    while (Take(hits, 512)) {}
  }
  // Four threads at the same pages while they are watched again and again: nobody may be left with a fault, and every value stands.
  std::atomic<bool> stop{false};
  std::atomic<uint64_t> reads{0};
  std::vector<std::thread> threads;
  for (int t = 0; t < 4; ++t)
    threads.emplace_back([&, t] {
      std::mt19937 r(100 + t);
      while (!stop) {
        const uint32_t at = r() % 0x8000;
        if (*static_cast<volatile uint8_t *>(view[r() % 3] + 0x40000 + at) != *static_cast<volatile uint8_t *>(own + 0x40000 + at))
          Check(false, "a thread read another value");
        ++reads;
      }
    });
  uint64_t told = 0;
  for (const ULONGLONG end = GetTickCount64() + 8000; told < 20000 && GetTickCount64() < end;) {
    uint8_t *const at[] = {view[0] + 0x40000, view[1] + 0x40000, view[2] + 0x40000};
    Watch({0x40000, 64, 64, 6, 0x8000}, at, 3);
    told += Take(hits, 512);
  }
  stop = true;
  for (auto &t : threads)
    t.join();
  while (const size_t n = Take(hits, 512))
    told += n;
  Check(told > 1000 && reads > 1000, "hardly a hit from the threads");
  // A page that is protected already keeps its protection, and a fault of its own goes to the handler it belongs to.
  AddVectoredExceptionHandler(0, Others);
  g_others = view[0] + 0x80000;
  DWORD before;
  VirtualProtect(g_others, 0x1000, PAGE_READONLY, &before);
  uint8_t *const at[] = {g_others};
  Check(Watch({0x80000, 32, 32, 6, 0x1000}, at, 1), "not watched");
  const uint8_t value = *static_cast<volatile uint8_t *>(g_others + 5);
  Check(value == own[0x80005] && Take(hits, 512) == 1 && g_others_faults == 0, "a read of a page that someone protects");
  *static_cast<volatile uint8_t *>(g_others + 5) = 9;
  Check(own[0x80005] == 9 && g_others_faults == 1, "a write that belongs to another handler");
  // More hits than there is room for: the rest is lost, and later ones are told again.
  for (int round = 0; round < 3; ++round) {
    uint8_t *const all[] = {view[0], view[1], view[2]};
    for (auto *v : all)
      for (size_t o = 0; o < 0x80000; o += 0x1000)
        (void)*static_cast<volatile uint8_t *>(v + o);
    while (Take(hits, 512)) {}
    Watch({0, 512, 256, 6, 0x80000}, all, 3);
    for (auto *v : all)
      for (size_t o = 0; o < 0x80000; o += 0x1000)
        (void)*static_cast<volatile uint8_t *>(v + o);
    size_t got = 0;
    while (const size_t n = Take(hits, 512))
      got += n;
    Check(got == 256, "not 256 of 384 hits kept");
    uint8_t *const one[] = {view[1]};
    Check(Watch({0, 1, 1, 6, 4}, one, 1) && Watch({0, 1, 1, 6, 4}, one, 1), "watched already, and said not to be");
    (void)*static_cast<volatile uint8_t *>(view[1]);
    Check(Take(hits, 512) == 1, "a hit after lost ones is not told");
  }
  std::printf("%llu hits while four threads read\n", (unsigned long long)told);
  std::puts(bad ? "cpu_read_watch_test: FAILED" : "cpu_read_watch_test: ALL OK");
  return bad != 0;
}
#endif
