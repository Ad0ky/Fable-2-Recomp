// Port 2592 (brazuca-nx, xsaja, 2026-12-28): see rex/filesystem/write_behind.h. The program's one queue, its keys and its log lines.
#include <rex/filesystem/write_behind.h>
#include <rex/filesystem/write_behind_queue.h>

#include <algorithm>
#include <atomic>

#include <rex/cvar.h>
#include <rex/logging.h>
#include <rex/platform.h>
#include <rex/string.h>
#include <rex/thread.h>

#if REX_PLATFORM_SWITCH
#include <unistd.h>
extern "C" char* fake_heap_end;  // libnx: the end of the malloc heap
extern "C" void RexSwitchSetCurrentThreadPriority(int priority);  // core/threading_switch.cpp
#endif

REXCVAR_DEFINE_INT32(cache_write_behind_mb, 16, "Filesystem",
                     "Memory (MB) for what a game writes to the console's utility partition (its cache: drive, such as a match's "
                     "replay recording): the game writes there and a thread takes it to the card in the same order, so a card that "
                     "stops answering for a while does not stop the game. Taken only while such a file is written; never for saves. "
                     "0: the game waits for the card at every write, as before. Read at the start")
    .range(0, 128)
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);

namespace rex::filesystem {
namespace {

#if REX_PLATFORM_SWITCH
// The heap can grow by less than this: the queue keeps to a small part of its memory (WriteBehindQueue::kShortLimit).
constexpr ptrdiff_t kHeapRoom = 48 * 1024 * 1024;
bool ShortOfMemory() {
  const char* const top = static_cast<const char*>(sbrk(0));
  return fake_heap_end && top && top != reinterpret_cast<const char*>(-1) && fake_heap_end - top < kHeapRoom;
}
#endif

void ThreadStarts() {
  rex::thread::set_current_thread_name("Cache writer");
#if REX_PLATFORM_SWITCH
  RexSwitchSetCurrentThreadPriority(0x3B);  // as the game's threads, never above them
#endif
}

// One line for each of the first slow writes and failures, and what the queue did, once a minute at most.
void Wrote(const std::filesystem::path& file, size_t bytes, uint64_t us, bool ok, const WriteBehindStats& now) {
  static uint32_t slow = 0;  // (the writing thread's alone)
  static std::chrono::steady_clock::time_point last{};
  if (!ok) {
    REXFS_WARN("[cache] the card did not take {} KB of '{}' (is it full?): its writes go straight to the card from here on",
               bytes / 1024, rex::path_to_utf8(file));
  } else if (us >= 250000 && slow++ < 50) {
    REXFS_WARN("[cache] SLOW: the card took {} ms for {} KB of '{}'; the game went on (it has waited {} times so far)", us / 1000,
               bytes / 1024, rex::path_to_utf8(file), now.waits);
  }
  const auto time = std::chrono::steady_clock::now();
  if (time - last < std::chrono::seconds(60))
    return;
  last = time;
  REXFS_INFO("[cache] {} KB written by the game, {} KB on the card in {} writes (the slowest {} ms), {} KB waiting, {} KB of memory; "
             "reads: {} from memory, {} from the card; the game waited {} times; {} KB direct; {} errors (cache_write_behind_mb)",
             now.bytes_in / 1024, now.bytes_out / 1024, now.blocks_out, now.slowest_us / 1000, now.waiting / 1024, now.held / 1024,
             now.reads_memory, now.reads_card, now.waits, now.bytes_direct / 1024, now.errors);
}

std::atomic<bool> g_used{false};  // a file went through it: nothing below makes the queue for a program that has no such device

WriteBehindQueue& Queue() {
  // Never destroyed: its thread may still be waiting on it at the end.
  static WriteBehindQueue* const queue = [] {
    WriteBehindQueue::Options options;
    options.limit = size_t(std::max(REXCVAR_GET(cache_write_behind_mb), 0)) << 20;
    options.thread_starts = ThreadStarts;
    options.wrote = Wrote;
#if REX_PLATFORM_SWITCH
    options.short_of_memory = ShortOfMemory;
#endif
    return new WriteBehindQueue(options);
  }();
  return *queue;
}

}  // namespace

bool WriteBehindOn() { return Queue().on(); }

std::unique_ptr<FileHandle> WrapWriteBehind(const std::filesystem::path& path, std::unique_ptr<FileHandle> handle) {
  g_used.store(true, std::memory_order_relaxed);
  return Queue().Wrap(path, std::move(handle));
}

void DiscardWriteBehind(const std::filesystem::path& path) {
  if (g_used.load(std::memory_order_relaxed))
    Queue().Discard(path);
}

void RetireWriteBehind(const std::filesystem::path& path, bool keep) {
  if (g_used.load(std::memory_order_relaxed))
    Queue().Retire(path, keep);
}

bool WriteBehindKnows(const std::filesystem::path& path, uint64_t* end) {
  *end = 0;
  return g_used.load(std::memory_order_relaxed) && Queue().Known(path, end);
}

bool FinishWriteBehind(std::chrono::milliseconds timeout) {
  if (!g_used.load(std::memory_order_relaxed))
    return true;
  const bool all = Queue().Finish(timeout);
  if (!all)
    REXFS_WARN("[cache] the program ends with writes to the cache drive that the card did not take in {} ms", timeout.count());
  return all;
}

}  // namespace rex::filesystem
