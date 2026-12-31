// Port 2592 (brazuca-nx, xsaja, 2026-12-28; its sdk/src/filesystem/write_behind.cpp, rewritten): writes that do not wait for the card.
//
// 2014 FIFA World Cup records every frame of a match for its replays on the console's utility partition (cache:), through a ring of
// writes made for a hard disk. NtWriteFile is complete when it returns, so a card that stops answering for some tenths of a second
// stops the match. Here a write to such a file is a copy into memory, and one thread takes the blocks to the card. Reads see what
// is still in memory; the last blocks written stay there while there is room, for a game that reads back what it has just written.
//
// The rules:
//  - The card gets the blocks in the order the game wrote them, over all files: whatever ends the program, what is on the card is
//    what the game had written up to some moment (a mark "the copy is whole" never lies there before the copy). A write is added
//    to the block before it only when nothing was written in between. A block nothing is added to goes out after idle_ms.
//  - A write that fails, or that finds no memory, makes its file "direct": every later write of it goes to the card itself, as before,
//    after what came before it. After a failure the file's next write fails too, once: the game was told the lost one was made.
//  - No lock is held while the card is asked.
//  - Only for what may be lost when the console is switched off (a cache). Never for saves.
//
// No platform code, no keys, no log here (write_behind.cpp). Tested by tools/tests/write_behind_queue_test.cpp.
#pragma once

#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <cstring>
#include <deque>
#include <filesystem>
#include <map>
#include <memory>
#include <mutex>
#include <new>
#include <string>
#include <system_error>
#include <thread>
#include <utility>
#include <vector>

#include <rex/filesystem.h>

namespace rex::filesystem {

struct WriteBehindStats {
  uint64_t bytes_in = 0;        // written by the game into memory
  uint64_t bytes_out = 0;       // taken to the card
  uint64_t blocks_out = 0;      // in how many writes
  uint64_t bytes_direct = 0;    // written by the game straight to the card
  uint64_t reads_memory = 0;    // reads answered without the card
  uint64_t reads_card = 0;      // reads that needed it
  uint64_t waits = 0;           // times the game waited: the memory was full of blocks not written yet
  uint64_t slowest_us = 0;      // the slowest write of a block
  uint64_t errors = 0;          // writes the card did not take
  uint64_t held = 0;            // bytes of memory in use
  uint64_t waiting = 0;         // of them not on the card yet
};

class WriteBehindQueue {
 public:
  using Clock = std::chrono::steady_clock;
  static constexpr size_t kBlock = 256 * 1024;  // one write to the card at most: it answers nothing else meanwhile
  static constexpr size_t kSmallest = 4 * 1024;
  static constexpr size_t kShortLimit = 4 * 1024 * 1024;

  struct Options {
    size_t limit = 0;       // bytes of blocks at most; 0: every write goes to the card, as without this
    uint32_t idle_ms = 500;
    bool (*short_of_memory)() = nullptr;  // the program has little memory left: kShortLimit at most
    void (*thread_starts)() = nullptr;    // on the writing thread, first
    // After each write to the card, on the writing thread with no lock held.
    void (*wrote)(const std::filesystem::path& file, size_t bytes, uint64_t microseconds, bool ok, const WriteBehindStats& now) = nullptr;
  };

  WriteBehindQueue() = default;
  explicit WriteBehindQueue(const Options& options) : options_(options) {}
  // For tests: the program's own queue lives until the process ends.
  ~WriteBehindQueue() {
    {
      std::lock_guard lock(mutex_);
      stop_ = true;
      work_.notify_all();
    }
    if (thread_.joinable())
      thread_.join();
  }
  WriteBehindQueue(const WriteBehindQueue&) = delete;
  WriteBehindQueue& operator=(const WriteBehindQueue&) = delete;

  bool on() const { return options_.limit != 0; }

  // The handle the game gets for a file just opened; `handle` itself when nothing is to be held in memory.
  std::unique_ptr<FileHandle> Wrap(const std::filesystem::path& path, std::unique_ptr<FileHandle> handle) {
    if (!handle || !on())
      return handle;
    std::lock_guard lock(mutex_);
    FileRef& f = files_[KeyOf(path)];
    if (!f) {
      f = std::make_shared<File>();
      f->path = path;
    }
    ++f->handles;
    return std::make_unique<Handle>(*this, path, std::move(handle), f);
  }

  // The file is about to be emptied by another way than its handles: what is in memory goes.
  void Discard(const std::filesystem::path& path) {
    if (!on())
      return;
    std::shared_ptr<FileHandle> out;  // closed with no lock held
    std::unique_lock lock(mutex_);
    const auto it = files_.find(KeyOf(path));
    if (it == files_.end())
      return;
    const FileRef f = it->second;
    done_.wait(lock, [&] { return !f->writing; });
    Drop(*f, 0);
    f->failed = false;
    out = std::move(f->out);
    Forget(f);
    done_.notify_all();
    lock.unlock();
  }

  // The file, or everything below the folder, is about to be renamed or deleted. keep: what waits goes to the card first; else it is
  // dropped (kept all the same for a file the game has open: the deletion may be refused). Handles still open on it write straight
  // to the card from then on.
  void Retire(const std::filesystem::path& path, bool keep) {
    if (!on())
      return;
    const std::string key = KeyOf(path), below = key + '/';
    std::vector<FileRef> found;
    std::vector<std::shared_ptr<FileHandle>> out;
    std::unique_lock lock(mutex_);
    for (const auto& [name, f] : files_)
      if (name == key || name.starts_with(below))
        found.push_back(f);
    for (const FileRef& f : found) {
      f->direct = true;  // nothing new comes in
      if (keep || f->handles)
        WaitFor(lock, [&] { return !f->writing && !f->waiting; });
      else
        done_.wait(lock, [&] { return !f->writing; });
      Drop(*f, 0);
      out.push_back(std::move(f->out));
      Forget(f);
    }
    done_.notify_all();
    lock.unlock();
  }

  // Everything written so far to the card, for at most `timeout`: false when it was not all taken. Does not hang on a thread that was
  // ended with the lock in its hands.
  bool Finish(std::chrono::milliseconds timeout) {
    if (!on())
      return true;
    const auto give_up = Clock::now() + timeout;
    std::unique_lock lock(mutex_, std::try_to_lock);
    while (!lock.owns_lock()) {
      if (Clock::now() >= give_up)
        return false;
      std::this_thread::sleep_for(std::chrono::milliseconds(2));
      (void)lock.try_lock();
    }
    ++hurry_;
    work_.notify_all();
    while (!waiting_.empty()) {
      const auto now = Clock::now();
      if (now >= give_up)
        break;
      done_.wait_for(lock, std::chrono::duration_cast<std::chrono::milliseconds>(give_up - now) + std::chrono::milliseconds(1));
    }
    --hurry_;
    return waiting_.empty();
  }

  // Whether the file's size is known here better than on the card: it is open through this queue or not all written yet. `end`: where
  // what memory holds of it ends (0: nothing).
  bool Known(const std::filesystem::path& path, uint64_t* end) {
    *end = 0;
    if (!on())
      return false;
    std::lock_guard lock(mutex_);
    const auto it = files_.find(KeyOf(path));
    if (it == files_.end())
      return false;
    for (const BlockRef& b : it->second->blocks)
      *end = std::max(*end, b->at + b->size);
    return !it->second->direct;
  }

  WriteBehindStats Stats() {
    std::lock_guard lock(mutex_);
    return StatsLocked();
  }

 private:
  struct File;
  struct Block {
    File* file = nullptr;  // lives as long as this block is in one of the queue's lists
    uint64_t at = 0;
    size_t size = 0, room = 0;
    bool sealed = false;  // nothing more is added to it
    bool gone = false;    // on the card, or dropped
    Clock::time_point touched{};
    std::unique_ptr<uint8_t[]> data;  // the bytes below `size` never change
  };
  using BlockRef = std::shared_ptr<Block>;
  struct File : std::enable_shared_from_this<File> {
    std::filesystem::path path;
    std::shared_ptr<FileHandle> out;  // a handle of the game's that may write: held until its blocks are out
    std::deque<BlockRef> blocks;      // in the order written: those on the card first
    uint32_t handles = 0;
    uint32_t waiting = 0;  // blocks not on the card
    size_t last_size = 0;  // of the block before
    bool writing = false;  // the thread is in a write of it, with no lock
    bool direct = false;   // no more memory for it
    bool failed = false;   // a write was lost: the next one says so
  };
  using FileRef = std::shared_ptr<File>;

  static std::string KeyOf(const std::filesystem::path& path) {
    const auto text = path.lexically_normal().generic_u8string();
    std::string key(reinterpret_cast<const char*>(text.data()), text.size());
    while (key.size() > 1 && key.back() == '/')
      key.pop_back();
    return key;
  }

  WriteBehindStats StatsLocked() const {
    WriteBehindStats now = stats_;
    now.held = held_;
    for (const BlockRef& b : waiting_)
      now.waiting += b->size;
    return now;
  }

  // Waits for `ready` with the newest block let out too.
  template <typename Ready>
  void WaitFor(std::unique_lock<std::mutex>& lock, const Ready& ready) {
    if (ready())
      return;
    ++hurry_;
    work_.notify_all();
    done_.wait(lock, ready);
    --hurry_;
  }

  void LetGo(const BlockRef& block) {
    block->gone = true;
    held_ -= block->room;
  }

  // Drops the file's blocks that begin at or past `from`, wherever they are. Not while one of them is being written.
  void Drop(File& f, uint64_t from) {
    if (f.blocks.empty())
      return;
    const auto drop = [&](const BlockRef& b) { return b->file == &f && b->at >= from; };
    std::erase_if(waiting_, [&](const BlockRef& b) {
      if (!drop(b))
        return false;
      --f.waiting;
      return true;
    });
    std::erase_if(written_, drop);
    std::erase_if(f.blocks, [&](const BlockRef& b) {
      if (b->at < from)
        return false;
      LetGo(b);
      return true;
    });
  }

  // A file nobody has open and with nothing left to write leaves the list. The caller keeps a reference past the lock (closing its handle
  // asks the card).
  void Forget(const FileRef& f) {
    if (f->handles || f->writing || f->waiting)
      return;
    Drop(*f, 0);
    const auto it = files_.find(KeyOf(f->path));
    if (it != files_.end() && it->second == f)
      files_.erase(it);
  }

  bool Started() {
    if (started_)
      return true;
    try {
      thread_ = std::thread([this] { Work(); });
      started_ = true;
    } catch (const std::system_error&) {
      options_.limit = 0;  // no thread: everything to the card, as before
    }
    return started_;
  }

  // Room for `want` more bytes of the file, as a block of its own at the end of the list. Null: no memory, or the file is direct.
  BlockRef NewBlock(std::unique_lock<std::mutex>& lock, File& f, size_t want) {
    size_t room = std::clamp(std::max(want, 2 * f.last_size), kSmallest, kBlock);
    room = (room + kSmallest - 1) & ~(kSmallest - 1);
    bool counted = false;
    std::unique_ptr<uint8_t[]> data;
    for (;;) {
      if (f.direct || f.failed)
        return nullptr;
      size_t limit = options_.limit;
      if (options_.short_of_memory && options_.short_of_memory())
        limit = std::min(limit, kShortLimit);
      if (held_ + room <= limit) {
        data.reset(new (std::nothrow) uint8_t[room]);
        if (data)
          break;
        if (written_.empty())
          return nullptr;
      }
      if (!written_.empty()) {  // the oldest one on the card gives its place
        const BlockRef oldest = written_.front();
        written_.pop_front();
        std::erase(oldest->file->blocks, oldest);
        LetGo(oldest);
        continue;
      }
      if (waiting_.empty())
        return nullptr;  // the limit is smaller than a block
      if (!counted) {
        counted = true;
        ++stats_.waits;
      }
      const BlockRef first = waiting_.front();
      WaitFor(lock, [&] { return first->gone; });
    }
    auto block = std::make_shared<Block>();
    block->file = &f;
    block->room = room;
    block->data = std::move(data);
    held_ += room;
    if (!waiting_.empty())
      waiting_.back()->sealed = true;
    waiting_.push_back(block);
    f.blocks.push_back(block);
    ++f.waiting;
    return block;
  }

  void Work() {
    if (options_.thread_starts)
      options_.thread_starts();
    std::unique_lock lock(mutex_);
    for (;;) {
      if (waiting_.empty()) {
        if (stop_)
          return;
        work_.wait(lock);
        continue;
      }
      const BlockRef block = waiting_.front();
      if (!block->sealed) {
        const auto rest = block->touched + std::chrono::milliseconds(options_.idle_ms) - Clock::now();
        if (!hurry_ && !stop_ && rest > Clock::duration::zero()) {
          work_.wait_for(lock, std::chrono::duration_cast<std::chrono::milliseconds>(rest) + std::chrono::milliseconds(1));
          continue;
        }
        block->sealed = true;
      }
      FileRef file = block->file->shared_from_this();
      std::shared_ptr<FileHandle> out = file->out;
      file->writing = true;
      const size_t size = block->size;
      lock.unlock();
      const auto t0 = Clock::now();
      size_t put = 0;
      const bool ok = out && out->Write(size_t(block->at), block->data.get(), size, &put) && put == size;
      const uint64_t us = uint64_t(std::chrono::duration_cast<std::chrono::microseconds>(Clock::now() - t0).count());
      out.reset();  // (the file has its own while `writing`)
      lock.lock();
      stats_.slowest_us = std::max(stats_.slowest_us, us);
      if (ok) {
        // (still the first: only its own file's Drop takes it away, and that waits for the write)
        waiting_.pop_front();
        --file->waiting;
        block->gone = true;
        written_.push_back(block);
        stats_.bytes_out += size;
        ++stats_.blocks_out;
      } else {
        ++stats_.errors;
        file->failed = file->direct = true;
        Drop(*file, 0);
      }
      if (!file->handles && !file->waiting && file->out) {
        // Closed with no lock held, and before `writing` ends: who waits for that may rename or delete the file, which Horizon refuses for
        // an open one.
        out = std::move(file->out);
        lock.unlock();
        out.reset();
        lock.lock();
      }
      file->writing = false;
      Forget(file);
      const WriteBehindStats now = StatsLocked();
      done_.notify_all();
      lock.unlock();
      if (options_.wrote)
        options_.wrote(file->path, size, us, ok, now);
      file.reset();
      lock.lock();
    }
  }

  class Handle : public FileHandle {
   public:
    Handle(WriteBehindQueue& queue, const std::filesystem::path& path, std::shared_ptr<FileHandle> card, FileRef file)
        : FileHandle(path), q_(queue), card_(std::move(card)), file_(std::move(file)) {}

    ~Handle() override {
      std::shared_ptr<FileHandle> out;
      std::lock_guard lock(q_.mutex_);
      --file_->handles;
      if (!file_->waiting)
        out = std::move(file_->out);  // (the lock goes before `out`: it was made after it)
      q_.Forget(file_);
    }

    bool Read(size_t at, void* buffer, size_t length, size_t* out_read) override {
      struct Piece {
        BlockRef block;
        uint64_t from, to;
      };
      std::vector<Piece> pieces;
      const uint64_t start = at, end = start + length;
      uint64_t held_to = start;  // memory holds every byte from `start` to here
      uint64_t file_end = 0;     // the file is at least this long, whatever the card says yet
      {
        std::lock_guard lock(q_.mutex_);
        for (const BlockRef& b : file_->blocks) {
          file_end = std::max(file_end, b->at + b->size);
          if (b->at < end && b->at + b->size > start)
            pieces.push_back({b, std::max(start, b->at), std::min(end, b->at + b->size)});
        }
        for (bool grew = true; grew && held_to < end;) {
          grew = false;
          for (const Piece& p : pieces)
            if (p.from <= held_to && p.to > held_to) {
              held_to = p.to;
              grew = true;
            }
        }
        if (length)
          ++(held_to >= end ? q_.stats_.reads_memory : q_.stats_.reads_card);
      }
      auto* const to = static_cast<uint8_t*>(buffer);
      size_t got = length;
      if (held_to < end || !length) {
        got = 0;
        if (!card_->Read(at, buffer, length, &got)) {
          // An error, or a PC's way to say the end of the file on the disk: what memory holds from the start on is right all the same,
          // nothing past it is known.
          got = size_t(held_to - start);
          if (!got) {
            *out_read = 0;
            return false;
          }
        } else if (const uint64_t last = std::min(end, file_end); got < length && last > start + got) {
          // Past the end on the card memory holds more: what lies between reads as zeros.
          std::memset(to + got, 0, size_t(last - start) - got);
          got = size_t(last - start);
        }
      }
      for (const Piece& p : pieces)  // in the order written: a later write covers an earlier one
        if (const uint64_t stop = std::min(p.to, start + got); p.from < stop)
          std::memcpy(to + (p.from - start), p.block->data.get() + (p.from - p.block->at), size_t(stop - p.from));
      *out_read = got;
      return true;
    }

    bool Write(size_t at, const void* buffer, size_t length, size_t* out_written) override {
      *out_written = 0;
      const auto* from = static_cast<const uint8_t*>(buffer);
      size_t left = length;
      uint64_t to = at;
      std::unique_lock lock(q_.mutex_);
      if (length && q_.Started()) {
        while (left && !file_->direct && !file_->failed) {
          Block* b = q_.waiting_.empty() ? nullptr : q_.waiting_.back().get();
          if (!b || b->sealed || b->file != file_.get() || b->at + b->size != to || b->size == b->room) {
            if (!file_->out)
              file_->out = card_;
            const BlockRef made = q_.NewBlock(lock, *file_, left);
            if (!made)
              break;
            b = made.get();
            b->at = to;
            q_.work_.notify_one();
          }
          const size_t n = std::min(left, b->room - b->size);
          std::memcpy(b->data.get() + b->size, from, n);
          b->size += n;
          b->touched = Clock::now();
          if (b->size == b->room) {
            b->sealed = true;
            q_.work_.notify_one();
          }
          file_->last_size = b->size;
          from += n;
          to += n;
          left -= n;
          q_.stats_.bytes_in += n;
        }
      }
      if (file_->failed) {  // the card did not take an earlier write: said now, once
        file_->failed = false;
        return false;
      }
      if (length && !left) {
        *out_written = length;
        return true;
      }
      // To the card itself, after everything that came before it.
      if (!q_.waiting_.empty()) {
        const BlockRef last = q_.waiting_.back();
        q_.WaitFor(lock, [&] { return last->gone && !file_->waiting && !file_->writing; });
      }
      q_.Drop(*file_, 0);
      q_.stats_.bytes_direct += left;
      lock.unlock();
      size_t put = 0;
      const bool ok = card_->Write(size_t(to), from, left, &put);
      *out_written = length - left + put;
      return ok;
    }

    bool SetLength(size_t length) override {
      std::unique_lock lock(q_.mutex_);
      q_.done_.wait(lock, [&] { return !file_->writing; });
      q_.Drop(*file_, length);
      for (const BlockRef& b : file_->blocks)
        if (b->at + b->size > length) {
          b->size = size_t(length - b->at);
          b->sealed = true;
        }
      q_.done_.notify_all();
      q_.work_.notify_one();
      lock.unlock();
      return card_->SetLength(length);
    }

    // A cache may be lost when the console is switched off: nothing waits for the card.
    void Flush() override {
      std::lock_guard lock(q_.mutex_);
      if (file_->direct || !file_->waiting)
        return;
      q_.waiting_.back()->sealed = true;
      q_.work_.notify_one();
    }

    bool deferred() const override { return true; }

   private:
    WriteBehindQueue& q_;
    std::shared_ptr<FileHandle> card_;
    FileRef file_;
  };

  std::mutex mutex_;
  std::condition_variable work_;  // for the thread
  std::condition_variable done_;  // a block went
  Options options_;
  std::map<std::string, FileRef> files_;
  std::deque<BlockRef> waiting_;  // not on the card, in the order written over all files; only the last one may not be sealed
  std::deque<BlockRef> written_;  // on the card, kept for reads; the oldest first
  size_t held_ = 0;               // the room of all of them
  uint32_t hurry_ = 0;            // somebody waits: the last block goes too
  bool started_ = false, stop_ = false;
  WriteBehindStats stats_;
  std::thread thread_;
};

}  // namespace rex::filesystem
