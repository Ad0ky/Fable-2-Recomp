// Port 2404 (lego-lord-of-the-rings-nx, g-brrzzn, 2026-12-18): a list file of a test run, each line once, that costs the threads that
// name the lines no write. banjo_deko3d_variant_log wrote and flushed each new line to the card under the lock every thread that
// builds a pipeline takes: its author saw the render thread wait there, for a quarter of its samples in the worst hitch of
// a console session, while the prebuild thread wrote. So the runs that use the log looked worse than the game is.
//
// Add keeps the lines nobody named before; a thread started with the first one writes what came and flushes it. When no thread can be
// started the caller writes, as before. The last lines before a crash can be missing: another run names them again.
#pragma once

#include <condition_variable>
#include <mutex>
#include <string>
#include <unordered_set>
#include <utility>
#include <vector>

namespace banjo::renut_gpu {

class LineLog {
 public:
  // write(lines): append and flush. start(): begins a thread that runs Loop(), false when it cannot.
  template <typename Write, typename Start>
  void Add(std::string line, Write &&write, Start &&start) {
    std::unique_lock lock(mutex_);
    if (!seen_.insert(line).second)
      return;
    waiting_.push_back(std::move(line));
    if (state_ == kNew)
      state_ = start() ? kThread : kCaller;
    if (state_ == kThread) {
      lock.unlock();
      come_.notify_one();
      return;
    }
    write(waiting_);
    waiting_.clear();
  }

  // The writer's life: 'more' is asked after each write (tests end it there).
  template <typename Write, typename More>
  void Loop(Write &&write, More &&more) {
    std::vector<std::string> lines;
    do {
      {
        std::unique_lock lock(mutex_);
        come_.wait(lock, [this] { return !waiting_.empty(); });
        lines.swap(waiting_);
      }
      write(lines);  // (not under the lock: that is the point)
      lines.clear();
    } while (more());
  }

 private:
  enum State { kNew, kThread, kCaller };
  std::mutex mutex_;
  std::condition_variable come_;
  std::unordered_set<std::string> seen_;
  std::vector<std::string> waiting_;
  State state_ = kNew;
};

} // namespace banjo::renut_gpu
