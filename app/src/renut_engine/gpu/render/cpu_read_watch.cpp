// Port 2453 (fc4-nx, Steammaker212, 2026-12-30): see cpu_read_watch.h. The pages are made inaccessible; the first access faults, is noted, and
// the page is given back as it was. What else faults goes on to the handlers behind this one. (The peer's walked a list of up to 65,536 pages in
// the handler, gave every page back as readable and writable, and took a page once in a run.)
#include "renut_engine/gpu/render/cpu_read_watch.h"

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <atomic>
#include <mutex>

namespace renut::gpu::cpu_read_watch {
namespace {

constexpr size_t kPage = 0x1000;
constexpr uint32_t kPages = 1u << 15, kMostPages = kPages / 4 * 3;  // of 4 KB, all views: 96 MB of them
enum State : uint32_t { kFree, kGivingBack, kWatched };
// Found by its address, and never taken out again: the handler reads the table with no lock.
struct Page {
  std::atomic<uintptr_t> address{0};
  std::atomic<uint32_t> state{kFree};
  std::atomic<uint32_t> protection{0};
  Destination destination;  // (Watch's while kFree, the handler's while kGivingBack)
  uint32_t offset = 0;
};
Page g_pages[kPages];
uint32_t g_page_count = 0;
std::mutex g_mutex;  // Watch's
constexpr uint32_t kHits = 256;
enum : uint32_t { kEmpty, kWriting, kReady };
struct Slot {
  std::atomic<uint32_t> state{kEmpty};
  Hit hit;
};
Slot g_hits[kHits];
std::atomic<uint32_t> g_hits_made{0};  // written (or lost: no room)
uint32_t g_hits_taken = 0;
std::mutex g_take_mutex;

inline uint32_t PlaceOf(uintptr_t page) { return uint32_t((uint64_t(page) >> 12) * 0x9E3779B97F4A7C15ull >> 49); }
static_assert(kPages == 1u << (64 - 49));

Page *Find(uintptr_t address) {
  for (uint32_t i = PlaceOf(address);; i = (i + 1) & (kPages - 1)) {
    const uintptr_t at = g_pages[i].address.load(std::memory_order_acquire);
    if (at == address)
      return &g_pages[i];
    if (!at)
      return nullptr;
  }
}

LONG CALLBACK Handler(EXCEPTION_POINTERS *info) {
  const EXCEPTION_RECORD &r = *info->ExceptionRecord;
  if (r.ExceptionCode != EXCEPTION_ACCESS_VIOLATION || r.NumberParameters < 2)
    return EXCEPTION_CONTINUE_SEARCH;
  const uintptr_t address = uintptr_t(r.ExceptionInformation[1]), start = address & ~uintptr_t(kPage - 1);
  Page *const page = Find(start);
  if (!page)
    return EXCEPTION_CONTINUE_SEARCH;
  uint32_t state = kWatched;
  if (page->state.compare_exchange_strong(state, kGivingBack, std::memory_order_acq_rel)) {
    DWORD before = 0;
    const bool given = VirtualProtect(reinterpret_cast<void *>(start), kPage, page->protection.load(std::memory_order_relaxed), &before) != 0;
    const Destination destination = page->destination;
    const uint32_t offset = page->offset;
    page->state.store(kFree, std::memory_order_release);
    if (!given)
      return EXCEPTION_CONTINUE_SEARCH;
    const uint32_t n = g_hits_made.fetch_add(1, std::memory_order_acq_rel);
    Slot &slot = g_hits[n % kHits];
    uint32_t empty = kEmpty;
    if (slot.state.compare_exchange_strong(empty, kWriting, std::memory_order_acq_rel)) {  // (one not taken yet keeps its place)
      HMODULE module = nullptr;
      const uintptr_t code = uintptr_t(r.ExceptionAddress);
      GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, reinterpret_cast<LPCSTR>(code),
                         &module);
      slot.hit = {destination, offset + uint32_t(address - start), r.ExceptionInformation[0] == 1, code - uintptr_t(module),
                  GetCurrentThreadId()};
      slot.state.store(kReady, std::memory_order_release);
    }
    return EXCEPTION_CONTINUE_EXECUTION;
  }
  // Another thread's access took it just now, or the fault is another one's (a page someone else protects).
  while (page->state.load(std::memory_order_acquire) == kGivingBack)
    YieldProcessor();
  if (page->state.load(std::memory_order_acquire) == kWatched)
    return EXCEPTION_CONTINUE_EXECUTION;  // (watched again since: it faults again)
  MEMORY_BASIC_INFORMATION m{};
  if (!VirtualQuery(reinterpret_cast<const void *>(start), &m, sizeof(m)) || m.State != MEM_COMMIT || (m.Protect & PAGE_GUARD))
    return EXCEPTION_CONTINUE_SEARCH;
  DWORD now = m.Protect & 0xFF, before = 0;
  // Closed, and not watched: Watch closed it as another's fault had it given back. (Watch takes no page that was closed before.)
  if (now == PAGE_NOACCESS && VirtualProtect(reinterpret_cast<void *>(start), kPage, page->protection.load(std::memory_order_relaxed), &before))
    return EXCEPTION_CONTINUE_EXECUTION;
  const bool writes = now == PAGE_READWRITE || now == PAGE_WRITECOPY || now == PAGE_EXECUTE_READWRITE || now == PAGE_EXECUTE_WRITECOPY;
  const bool reads = writes || now == PAGE_READONLY || now == PAGE_EXECUTE_READ;
  return (r.ExceptionInformation[0] == 1 ? writes : r.ExceptionInformation[0] == 0 && reads) ? EXCEPTION_CONTINUE_EXECUTION : EXCEPTION_CONTINUE_SEARCH;
}

}  // namespace

bool Watch(const Destination &destination, uint8_t *const *views, size_t view_count) {
  const size_t bytes = destination.bytes;
  if (!bytes)
    return false;
  std::lock_guard lock(g_mutex);
  static const bool installed = AddVectoredExceptionHandler(1, Handler) != nullptr;
  if (!installed)
    return false;
  bool any = false;
  for (size_t v = 0; v < view_count; ++v) {
    if (!views[v])
      continue;
    const uintptr_t first = uintptr_t(views[v]) & ~uintptr_t(kPage - 1), end = uintptr_t(views[v]) + bytes;
    for (uintptr_t at = first; at < end; at += kPage) {
      Page *page = Find(at);
      if (!page) {
        if (g_page_count >= kMostPages)
          return any;
        uint32_t i = PlaceOf(at);
        while (g_pages[i].address.load(std::memory_order_relaxed))
          i = (i + 1) & (kPages - 1);
        page = &g_pages[i];
        page->address.store(at, std::memory_order_release);
        ++g_page_count;
      }
      if (page->state.load(std::memory_order_acquire) != kFree) {
        any = true;
        continue;
      }
      MEMORY_BASIC_INFORMATION m{};
      if (!VirtualQuery(reinterpret_cast<const void *>(at), &m, sizeof(m)) || m.State != MEM_COMMIT || (m.Protect & (PAGE_NOACCESS | PAGE_GUARD)))
        continue;
      page->protection.store(m.Protect, std::memory_order_relaxed);
      page->destination = destination;
      page->offset = uint32_t(at - uintptr_t(views[v]));  // (the first page: what comes before it wraps)
      page->state.store(kWatched, std::memory_order_release);  // (before the page is closed: the handler has to know it)
      DWORD before = 0;
      if (!VirtualProtect(reinterpret_cast<void *>(at), kPage, PAGE_NOACCESS, &before))
        page->state.store(kFree, std::memory_order_release);
      else
        any = true;
    }
  }
  return any;
}

size_t Take(Hit *out, size_t room) {
  std::lock_guard lock(g_take_mutex);
  size_t count = 0;
  for (uint32_t looked = 0; looked < kHits && count < room; ++looked) {
    Slot &slot = g_hits[g_hits_taken % kHits];
    if (slot.state.load(std::memory_order_acquire) != kReady) {
      if (g_hits_taken == g_hits_made.load(std::memory_order_acquire))
        break;
      ++g_hits_taken;  // (lost, or still being written: its place is looked at again on the way round)
      continue;
    }
    out[count++] = slot.hit;
    slot.state.store(kEmpty, std::memory_order_release);
    ++g_hits_taken;
  }
  return count;
}

}  // namespace renut::gpu::cpu_read_watch
#else
namespace renut::gpu::cpu_read_watch {
bool Watch(const Destination &, uint8_t *const *, size_t) { return false; }
size_t Take(Hit *, size_t) { return 0; }
}  // namespace renut::gpu::cpu_read_watch
#endif
