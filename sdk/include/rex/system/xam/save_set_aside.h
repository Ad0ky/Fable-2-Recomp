// A save the game writes again waits set aside until the new one is written (blur-nx 1.0.2, port 330; ContentManager), its file work and
// its list in one place. Tested by tools/tests/save_set_aside_test.cpp.
//
// Port 2325 (LP3-nx, ramonDias07, 2026-12-30): what could lose a save.
//  * One thread at a time. A game lists and opens saves from two threads: both saw the same interrupted write, the first put the save
//    back, the second then deleted what the first had restored and found nothing to put back. And between a save's move aside and its
//    entry in the list, another thread took it for an interrupted one.
//  * keep_until_written: the one set aside goes when the new one holds data, not when it is closed. A write that fails (a full card) and is
//    closed left an empty save, and the good one was deleted. The game sees what it wrote until it ends; the next start puts the save back.
//    A second rewrite before that throws the unfinished one away, not the good one.
//  * A save deleted takes the one left set aside by an earlier run with it (it came back at the next look), but not the one this run's
//    unfinished write set aside.
#pragma once

#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <mutex>
#include <system_error>
#include <vector>

namespace rex::system::xam {

class SaveSetAside {
 public:
  using Path = std::filesystem::path;
  using Remove = std::uintmax_t (*)(const Path&, std::error_code&);  // rex::filesystem::RemoveTree

  SaveSetAside(Remove remove, bool keep_until_written) : remove_(remove), keep_(keep_until_written) {}

  // content_root/xuid/title/type/name -> content_root/xuid/title/Rewriting/type/name (outside the type's folder, so the game's list of saves
  // never shows it).
  static Path Aside(const Path& save) {
    const Path type_dir = save.parent_path();
    return type_dir.parent_path() / "Rewriting" / type_dir.filename() / save.filename();
  }

  enum class Back { kNone, kBack, kFailed };
  // A save whose rewrite never finished, back in its place. open(): a package of this folder is open (its write is still going on);
  // before(): called before the unfinished one goes. Both under the lock.
  template <class Open, class Before>
  Back PutBack(const Path& save, Open&& open, Before&& before, std::error_code& ec) {
    std::lock_guard<std::mutex> lock(mutex_);
    return PutBackLocked(save, open, before, ec);
  }

  enum class Move { kMissing, kAside, kStillAside, kFailed };
  // Before a save is written again. kStillAside: the one there was never finished and is thrown away; the good one still waits.
  // kFailed: nothing was moved.
  template <class Open, class Before>
  Move SetAside(const Path& save, Open&& open, Before&& before, std::error_code& ec) {
    std::lock_guard<std::mutex> lock(mutex_);
    PutBackLocked(save, open, before, ec);  // an older unfinished write first: the save it set aside is the one to keep
    const Path aside = Aside(save);
    ec.clear();
    std::error_code look;
    if (!std::filesystem::exists(save, look)) return Move::kMissing;
    if (keep_ && Rewriting(save) && std::filesystem::exists(aside, look)) {
      remove_(save, ec);
      return ec ? Move::kFailed : Move::kStillAside;
    }
    remove_(aside, ec);
    ec.clear();
    std::filesystem::create_directories(aside.parent_path(), ec);
    ec.clear();
    std::filesystem::rename(save, aside, ec);
    if (ec) return Move::kFailed;
    if (!Rewriting(save)) rewriting_.push_back(save);
    return Move::kAside;
  }

  enum class Close { kNone, kDropped, kKept };
  // The save's package was closed. kDropped: written whole, the one set aside is gone. kKept: nothing was written, it stays.
  Close Closed(const Path& save) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!Rewriting(save)) return Close::kNone;
    const Path aside = Aside(save);
    std::error_code ec;
    const bool waits = std::filesystem::exists(aside, ec);
    if (keep_ && waits && !HasData(save)) return Close::kKept;
    std::erase(rewriting_, save);
    if (!waits) return Close::kNone;
    remove_(aside, ec);
    return Close::kDropped;
  }

  // The game deleted the save.
  void Deleted(const Path& save) {
    if (!keep_) return;
    std::lock_guard<std::mutex> lock(mutex_);
    if (Rewriting(save)) return;
    std::error_code ec;
    if (const Path aside = Aside(save); std::filesystem::exists(aside, ec)) remove_(aside, ec);
  }

  // A file with something in it, the picture the game gives a save not counted. What cannot be read counts as data: "no" keeps an older
  // save in this one's place.
  static bool HasData(const Path& folder) {
    std::error_code ec;
    std::filesystem::recursive_directory_iterator it(folder, ec), end;
    if (ec) return std::filesystem::exists(folder, ec) || ec;
    for (; it != end; it.increment(ec)) {
      if (ec) return true;
      std::error_code file;
      if (it->is_directory(file) && !file) continue;
      if (it->path().filename() == kThumbnail) continue;
      const std::uintmax_t bytes = it->file_size(file);
      if (file || bytes) return true;
    }
    return bool(ec);
  }
  static constexpr const char* kThumbnail = "__thumbnail.png";

 private:
  bool Rewriting(const Path& save) const { return std::find(rewriting_.begin(), rewriting_.end(), save) != rewriting_.end(); }

  template <class Open, class Before>
  Back PutBackLocked(const Path& save, Open&& open, Before&& before, std::error_code& ec) {
    const Path aside = Aside(save);
    std::error_code look;
    if (!std::filesystem::exists(aside, look) || Rewriting(save) || open()) return Back::kNone;
    before();
    remove_(save, ec);
    ec.clear();
    std::filesystem::rename(aside, save, ec);
    return ec ? Back::kFailed : Back::kBack;
  }

  Remove remove_;
  bool keep_;
  std::mutex mutex_;  // taken before the global critical region (open()), never under it
  // The saves set aside in this run whose new one is not written yet: nothing puts these back.
  std::vector<Path> rewriting_;
};

}  // namespace rex::system::xam
