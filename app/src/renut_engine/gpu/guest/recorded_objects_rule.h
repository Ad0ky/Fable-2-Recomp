// banjo-nx (2026-12-30, banjo_renut_objects_in_order, A/B 4111): the texture, stream and index buffer objects of a recorded op, found at the place
// they had in the last recording of the same command buffer.
//
// Each recording device remembers the last object of every slot, stream and index buffer (ResourceMemo), but the next draw mostly brings others:
// in Showdown Town 12,800 looks a frame went past it into the tables, each with a hash of up to 13 words and a line of a table of 2 MB:
// 1.3 ms a frame of the recording threads. With the camera standing a command buffer brings the same objects in the same order as the last
// time. So each op leaves behind which places of the tables it took (List: eight bytes a look), and the op that stands there in the next
// recording gets them put into the device's memory before it looks: the look then ends there, as if the draw before had had them.
//
// Nothing here answers anything. What is put into the memory is an object with its own key, as the tables have it, and the op compares the
// whole key as it always did. A guess that is wrong costs a look into the tables, never another object.
//
// An entry of the textures' table also keeps for which state of the exports' memory (export_zone_rule.h) its texture was found far from all of
// it: the extents memory was asked for that at every changed slot, a line of 22 KB of memory each (0.6 ms a frame).
//
// No other header of the project, so that tools/tests/recorded_objects_test.py runs this file.
#pragma once

#include <atomic>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <vector>

namespace renut::gpu::recorded_objects {

// The recording threads' tables: a place holds an object's key beside its number + 1 (0: empty; busy: its key is being written), so that a look
// reads one line. A place once taken stays as it is.
constexpr uint32_t kNameWords = 12;
struct alignas(64) TextureSlot {
  std::atomic<uint32_t> id;
  uint32_t va;
  uint32_t words[kNameWords];
  mutable std::atomic<uint32_t> away;  // the number of the exports' memory that the texture of its fetch words was found far from; 0: not asked
};
static_assert(sizeof(TextureSlot) == 64);
template <uint32_t kWords>
struct alignas(kWords == 6 ? 32 : 16) GeometrySlot {
  std::atomic<uint32_t> id;
  uint32_t key[kWords];
};
static_assert(sizeof(GeometrySlot<6>) == 32 && sizeof(GeometrySlot<3>) == 16);

// Where an object stands in an op, a bit each of a mask: the texture slots, the streams, the index buffer.
constexpr uint32_t kStream0 = 32, kIndex = 48, kWheres = 49;

struct List {
  // An entry: the address of the place, where the object stands, and whether it is its op's last. (The address itself: it is asked for two or
  // three times as often as it is used, with nothing to work out.)
  using Entry = uint64_t;
  static constexpr uint32_t kShift = 48, kWhere = 63;
  static constexpr Entry kLast = Entry(1) << 63, kPlace = (Entry(1) << kShift) - 1;
  static constexpr Entry kNothing = Entry(kWhere) << kShift | kLast;  // an op that brought nothing
  static Entry Of(uint32_t where, const void *place) { return Entry(where) << kShift | (Entry(reinterpret_cast<uintptr_t>(place)) & kPlace); }
  static uint32_t WhereOf(Entry e) { return uint32_t(e >> kShift) & kWhere; }
  static const char *PlaceOf(Entry e) { return reinterpret_cast<const char *>(uintptr_t(e & kPlace)); }
  static constexpr uint32_t kAhead = 4;     // entries copied, and asked for, at once
  static constexpr uint32_t kNear = 32;     // ops looked at further on, where some were left out
  static constexpr uint32_t kFar = 512;     // and at each 16th op once that has not helped 16 times

  std::vector<Entry> last, now;  // the last recording's and this one's (their size is their room)
  uint32_t last_count = 0, count = 0;
  uint32_t place = 0, end = 0;  // the op's entries in 'last'
  uint32_t lost = 0;            // ops since one was found at its place

  void Forget() { last_count = count = place = end = lost = 0; }
  // Where a command buffer is begun anew: what 'before' has written is the last recording's. ('before' may be this one.)
  void Follow(List &before) {
    last.swap(before.now);
    last_count = before.count;
    before.count = 0;
    count = place = end = lost = 0;
  }

  // Before an op's looks: put(where, the place in its table) for what the op here brought last time. The mask of it.
  template <class Put>
  [[gnu::always_inline]] inline uint64_t Give(Put &&put) {
    end = place;
    if (place >= last_count || lost > 1) [[unlikely]]
      return 0;
    const Entry *const from = last.data(), *at = from + place;
    Entry e = *at++;
    uint64_t given = 0;
    if (e != kNothing) {
      for (;; e = *at++) {
        const uint32_t where = WhereOf(e);
        given |= uint64_t(1) << where;
        put(where, PlaceOf(e));
        if (e & kLast)
          break;
      }
    }
    end = uint32_t(at - from);
    return given;
  }
  // Behind them. 'used': of what was given, that which the op found to be its own; 'found': what the tables had to give, from the places
  // at[where]. True: all as the last time.
  [[gnu::always_inline]] inline bool Took(uint64_t given, uint64_t used, uint64_t found, const void *const *at) {
    if (now.size() < count + kWheres + kAhead) [[unlikely]]
      now.resize(now.empty() ? 256 : now.size() * 2);
    const uint32_t n = end - place;
    if (n && used == given && !found) [[likely]] {
      std::memcpy(now.data() + count, last.data() + place, kAhead * sizeof(Entry));
      if (n > kAhead) [[unlikely]]
        std::memcpy(now.data() + count, last.data() + place, n * sizeof(Entry));
      count += n;
      place = end;
      lost = 0;
      return true;
    }
    Other(used, found, at);
    return false;
  }
  [[gnu::noinline]] void Other(uint64_t used, uint64_t found, const void *const *at) {
    Entry *const to = now.data() + count;
    uint32_t n = 0;
    for (uint32_t i = place; i < end; ++i) {
      if (used >> WhereOf(last[i]) & 1)
        to[n++] = last[i] & ~kLast;
    }
    for (uint64_t bits = found; bits; bits &= bits - 1) {
      const uint32_t where = uint32_t(std::countr_zero(bits));
      to[n++] = Of(where, at[where]);
    }
    if (!n)
      to[n++] = kNothing;
    const Entry key = to[n - 1];  // (the index buffer's if there is one, else a stream's: what says best which draw it is)
    to[n - 1] |= kLast;
    count += n;
    if (used) {  // the same draw with something else on it
      place = end;
      lost = 0;
      return;
    }
    ++lost;
    if (!found || (lost > 16 && lost % 16))
      return;
    const uint32_t most = lost > 16 ? kFar : kNear;
    for (uint32_t i = place, ops = 0; i < last_count && ops < most; ++i) {
      if ((last[i] & ~kLast) == key) {
        while (!(last[i] & kLast))
          ++i;
        place = i + 1;
        lost = 0;
        return;
      }
      ops += uint32_t(last[i] >> 63);
    }
  }
};

// A place in the textures' table in the 32 bits that a device's memory has room for: the low half of its address.
inline uint32_t LowOf(const TextureSlot *place) { return uint32_t(reinterpret_cast<uintptr_t>(place)); }
inline const TextureSlot *PlaceAt(const TextureSlot *table, uint32_t low) {
  return reinterpret_cast<const TextureSlot *>(reinterpret_cast<const char *>(table) + uint32_t(low - LowOf(table)));
}

// The tables, as they are once they were made (they stay until the process ends).
struct Tables {
  const TextureSlot *textures = nullptr;
  const GeometrySlot<6> *streams = nullptr;
  const GeometrySlot<3> *indices = nullptr;
  char *texture_objects = nullptr, *geometry_objects = nullptr;
  bool made = false;  // all of them
};

// Puts the op's entries into 'memo' (its device's: ResourceMemo's names) and asks for the lines of the next ones.
template <size_t kTextureBytes, size_t kGeometryBytes, class Memo>
[[gnu::always_inline]] inline uint64_t Give(List &list, Memo &memo, const Tables &t) {
  using Texture = decltype(memo.tex[0].obj);
  using Geometry = decltype(memo.ib_obj);
  const uint64_t given = list.Give([&](uint32_t where, const char *place) {
    if (where >= kIndex) {
      const auto &s = *reinterpret_cast<const GeometrySlot<3> *>(place);
      std::memcpy(memo.ib, s.key, 12);
      memo.ib_obj = reinterpret_cast<Geometry>(t.geometry_objects + size_t(s.id.load(std::memory_order_relaxed) - 1) * kGeometryBytes);
    } else if (where >= kStream0) {
      const auto &s = *reinterpret_cast<const GeometrySlot<6> *>(place);
      auto &m = memo.stream[where - kStream0];
      std::memcpy(m.key, s.key, 24);
      m.obj = reinterpret_cast<Geometry>(t.geometry_objects + size_t(s.id.load(std::memory_order_relaxed) - 1) * kGeometryBytes);
    } else {
      const auto &s = *reinterpret_cast<const TextureSlot *>(place);
      auto &m = memo.tex[where];
      m.va = s.va;
      std::memcpy(m.words, s.words, sizeof(s.words));
      m.at = LowOf(&s);
      m.obj = reinterpret_cast<Texture>(t.texture_objects + size_t(s.id.load(std::memory_order_relaxed) - 1) * kTextureBytes);
    }
  });
  if (list.end + List::kAhead <= list.last.size()) [[likely]] {
    const List::Entry *const next = list.last.data() + list.end;
    for (uint32_t k = 0; k < List::kAhead; ++k)
      __builtin_prefetch(List::PlaceOf(next[k]));  // (kNothing's is 0: nothing is asked for)
  }
  return given;
}

}  // namespace renut::gpu::recorded_objects
