// banjo-nx (2026-12-30, banjo_renut_shaders_in_ops, A/B 4310): a recorded draw's shader records, written into its op by the recording thread.
//
// Showdown Town sets a shader object a mesh: about 5,500 changes of shader a frame, and at each the main thread asked twice which record the
// object's address stands for (once ahead, once for the draw): 0.8 ms a frame. The recording thread asked something for the same addresses
// too, the vertex shaders' last binds, in a table of 128 KB: 0.95 ms. With the camera standing a command buffer is recorded with the same
// shaders in the same order as the last time (99 of 100), so what was found then stands in that order (List): one compare of both addresses
// gives both records and the bind. Only a pair that is not at its place is looked up (Table).
//
// A record is a number of 32 bits, so that both fit where the op had room. The recording thread never reads a record: it may be gone by the
// time the number is written, or by the time it is replayed. What makes a number good is the table's generation, raised whenever an address that had
// a number stands for another record or none: a recording keeps the generation from before its first look, and its numbers are taken
// only while the table still has that one. Then nothing it could have read has changed, and the numbers are what a look-up would say now.
//
// No other header of the project, so that tools/tests/recorded_shaders_test.py runs this file.
#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <utility>
#include <vector>

namespace renut::gpu::recorded_shaders {

constexpr uint32_t kUnknown = 0;  // to be looked up as before
constexpr uint32_t kNoShader = 1;  // the address is 0

// Which record an address stands for, both kinds in one table. One thread at a time writes (the one that replays), any number read. An address keeps
// its place once it has one, so a look ends at it or at an empty place. The places (512 KB) are there from the first look on: a game that records
// no draws never has them. The look only says so (wanted); who writes makes them and tells every address again.
struct Table {
  static constexpr uint32_t kBits = 16, kPlaces = 1u << kBits, kMost = kPlaces / 4 * 3;
  // Read together, written when a shader goes: on a line of their own.
  // 0: no record has been told yet.
  alignas(64) std::atomic<uint32_t> generation{0};
  const char *from = nullptr;  // the numbers count from here (the writer's thread alone)
  uint32_t used = 0;
  std::atomic<std::atomic<uint64_t> *> places{nullptr};  // address << 32 | number
  mutable std::atomic<bool> wanted{false};               // a look came before there were places

  static uint32_t PlaceOf(uint32_t va) { return (va * 0x9E3779B1u) >> (32 - kBits); }
  uint32_t Now() const { return generation.load(std::memory_order_relaxed); }

  // The writer's thread: whether it is to make the places now, and all addresses told again behind it.
  bool Wanted() const { return !places.load(std::memory_order_relaxed) && wanted.load(std::memory_order_relaxed); }
  void MakePlaces() { places.store(new std::atomic<uint64_t>[kPlaces]{}, std::memory_order_release); }

  // The number of a record: its distance from the first one in steps of 16 bytes, and its kind in the lowest bit. kUnknown: it has none.
  uint32_t NumberOf(const void *record, bool pixel) {
    const char *const p = static_cast<const char *>(record);
    if (!p)
      return kUnknown;
    if (!from) {
      from = p - 16;  // (so that no record's distance is 0)
      Raise();
    }
    const int64_t steps = (p - from) / 16;
    if ((p - from) % 16 != 0 || steps == 0 || steps != int64_t(int32_t(uint32_t(steps) << 1) >> 1))
      return kUnknown;
    return uint32_t(steps) << 1 | uint32_t(pixel);
  }
  // Not for kUnknown or kNoShader.
  template <typename Record>
  Record *RecordOf(uint32_t number) const {
    return reinterpret_cast<Record *>(const_cast<char *>(from) + int64_t(int32_t(number) >> 1) * 16);
  }

  // 'va' stands for 'record' from here on. False: no room (Clear, and all of them again).
  bool Set(uint32_t va, const void *record, bool pixel) {
    if (!va)
      return true;
    std::atomic<uint64_t> *const at = places.load(std::memory_order_relaxed);
    if (!at)
      return true;  // (told again when there are places)
    const uint32_t number = NumberOf(record, pixel);
    for (uint32_t i = PlaceOf(va);; i = (i + 1) % kPlaces) {
      const uint64_t e = at[i].load(std::memory_order_relaxed);
      if (e && uint32_t(e >> 32) != va)
        continue;
      if (!e) {
        if (number == kUnknown)
          return true;
        if (used >= kMost)
          return false;
        ++used;
      }
      const uint32_t was = uint32_t(e);
      if (was != number) {
        at[i].store(uint64_t(va) << 32 | number, std::memory_order_relaxed);
        if (was != kUnknown)
          Raise();
      }
      return true;
    }
  }
  // 'va' stands for nothing known (a shader that goes, or the answer may be another).
  void Drop(uint32_t va) { Set(va, nullptr, false); }
  void Clear() {
    std::atomic<uint64_t> *const at = places.load(std::memory_order_relaxed);
    if (!at)
      return;
    for (uint32_t i = 0; i < kPlaces; ++i)
      at[i].store(0, std::memory_order_relaxed);
    used = 0;
    Raise();
  }

  // Any thread, behind Now() and an acquire fence. kUnknown: not in the table, or of the other kind.
  uint32_t Look(uint32_t va, bool pixel) const {
    if (!va)
      return kNoShader;
    const std::atomic<uint64_t> *const at = places.load(std::memory_order_acquire);
    if (!at) {
      wanted.store(true, std::memory_order_relaxed);
      return kUnknown;
    }
    for (uint32_t i = PlaceOf(va);; i = (i + 1) % kPlaces) {
      const uint64_t e = at[i].load(std::memory_order_relaxed);
      if (uint32_t(e >> 32) == va)
        return uint32_t(e) && (uint32_t(e) & 1u) == uint32_t(pixel) ? uint32_t(e) : kUnknown;
      if (!e)
        return kUnknown;
    }
  }

private:
  // Behind the store: who reads the new generation reads the new entry too.
  void Raise() { generation.store(generation.load(std::memory_order_relaxed) + 1, std::memory_order_release); }
};

// A change of shaders in a recording, and what was found for it.
struct Change {
  uint64_t words = 0;                         // the device's two shader words, as they lie there (the pixel shader's first)
  uint32_t number[2] = {kUnknown, kUnknown};  // the pixel shader's record, the vertex shader's
  uint32_t bind = 0;                          // the vertex shader's last bind (LastBindingOf)
};

// A command buffer's changes in order, the last recording's and this one's. The recording thread's alone.
struct List {
  static constexpr uint32_t kNear = 8;  // places looked at further on (draws left out)
  std::vector<Change> last, now;
  uint32_t place = 0;
  // The generations from before the first look of either: of the records (Table::generation; 0: not started), of the binds.
  uint32_t last_records = 0, last_binds = 0, now_records = 0, now_binds = 0;

  // Where a command buffer is begun anew: what 'before' has written is the last recording's. ('before' may be this one.)
  void Follow(List &before) {
    last.swap(before.now);
    last_records = before.now_records;
    last_binds = before.now_binds;
    now.clear();
    place = 0;
    now_records = now_binds = 0;
  }
  // The recording's first draw.
  void Start(uint32_t records, uint32_t binds) {
    now.clear();
    place = 0;
    now_records = records;
    now_binds = binds;
  }
  // The next change: 'look' finds what is not at its place. 'records', 'binds': the generations now.
  template <class Look>
  const Change &Next(uint64_t words, uint32_t records, uint32_t binds, uint64_t &looks, Look &&look) {
    if (last_records == records && last_binds == binds) {
      const uint32_t count = uint32_t(last.size());
      for (uint32_t i = place, end = place + kNear < count ? place + kNear : count; i < end; ++i) {
        if (last[i].words != words)
          continue;
        place = i + 1;
        if (last[i].number[0] == kUnknown || last[i].number[1] == kUnknown)
          break;  // (it may be known by now)
        return now.emplace_back(last[i]);
      }
    }
    ++looks;
    return now.emplace_back(look(words));
  }
};

}  // namespace renut::gpu::recorded_shaders
