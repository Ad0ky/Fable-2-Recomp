// banjo-nx (2026-12-29; banjo_renut_shared_shader_records, A/B 4101): the shaders the game set up in place, one record for all addresses that
// hold the same shader.
//
// The game keeps a shader object a mesh: about 4,000 at a time in Showdown Town, of a few hundred different shaders. Each address had a record of
// its own, so the draws changed records about 3,400 times a kind a frame, each change read two to four lines of a record the caches had long
// lost, and two draws with the same shaders were never told as such by their records (0 of 591,156 in a console run). All a record holds is
// worked out from the shader itself (its container), but for a bind (D3DVertexShader_Bind: ApplyBindingLocked): an address that is bound gets a
// record of its own again (Own).
//
// One thread at a time (State().mutex). No other header of the project, so that tools/tests/shared_shaders_test.py runs this file.
#pragma once
#include <cstdint>
#include <memory>
#include <unordered_map>
#include <utility>

namespace renut::gpu {

// 'Record' has 'hash' (of the whole shader) and 'kind' (0 or 1). Rules:
//   static std::unique_ptr<Record> Copy(const Record &)      a new record of the same shader, with nothing in it that is an address's alone
//   static bool Same(const Record &shared, const Record &)   two records of one hash and kind may be one
//   static void Leaves(Record &, bool last)                  an address leaves this record ('last': no address has it now, it is freed next)
template <typename Record, typename Rules>
class GuestShaders {
public:
  // The record at 'va', null: none. 'shared': the shared one where there are two (the in-run A/B's).
  Record *Find(uint32_t va, bool shared) const {
    const auto it = places_.find(va);
    return it != places_.end() ? it->second.Get(shared) : nullptr;
  }
  // 'record' stands at 'va' from here on (Remove first where one stood). 'share': with the others of its contents; 'both': and its own beside it.
  void Put(uint32_t va, std::unique_ptr<Record> record, bool share, bool both) {
    Place &place = places_[va];
    if (share) {
      Contents &c = contents_[uint32_t(record->kind)][record->hash];
      if (!c.record || Rules::Same(*c.record, *record)) {
        if (!c.record)
          c.record = both ? Rules::Copy(*record) : std::move(record);
        ++c.addresses;
        place.shared = &c;
        if (!both)
          return;
      }
    }
    place.own = std::move(record);
  }
  void Remove(uint32_t va) {
    const auto it = places_.find(va);
    if (it == places_.end())
      return;
    Unshare(it->second);
    if (it->second.own)
      Rules::Leaves(*it->second.own, true);
    places_.erase(it);
  }
  // The record at 'va', which no other address has from here on; null: none. '*other': another record than before.
  Record *Own(uint32_t va, bool *other) {
    *other = false;
    const auto it = places_.find(va);
    if (it == places_.end())
      return nullptr;
    Place &place = it->second;
    if (place.shared) {
      *other = true;
      if (!place.own)
        place.own = Rules::Copy(*place.shared->record);
      Unshare(place);
    }
    return place.own.get();
  }
  // f(va) for every address.
  template <typename F>
  void Each(F f) const {
    for (const auto &place : places_)
      f(place.first);
  }
  size_t Addresses() const { return places_.size(); }
  size_t Shaders() const { return contents_[0].size() + contents_[1].size(); }

private:
  struct Contents {
    std::unique_ptr<Record> record;
    uint32_t addresses = 0;
  };
  struct Place {
    std::unique_ptr<Record> own;
    Contents *shared = nullptr;  // (a map's elements stay where they are)
    Record *Get(bool take_shared) const { return shared && (take_shared || !own) ? shared->record.get() : own.get(); }
  };
  void Unshare(Place &place) {
    Contents *const c = std::exchange(place.shared, nullptr);
    if (!c)
      return;
    const bool last = --c->addresses == 0;
    Rules::Leaves(*c->record, last);
    if (last)
      contents_[uint32_t(c->record->kind)].erase(uint64_t(c->record->hash));
  }

  std::unordered_map<uint32_t, Place> places_;
  std::unordered_map<uint64_t, Contents> contents_[2];  // by kind, by hash
};

} // namespace renut::gpu
