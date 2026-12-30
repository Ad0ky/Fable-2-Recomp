// banjo-nx (2026-12-30; renut_spec_order, A/B 5210): the places a frame's kept answers were found at, in the order they were asked for.
//
// A draw's kept spec answers are found by a key (spec_codes.h). Making the key, the set's names, the answers' two lines and the shader's own
// record were 1.6 ms of the main thread's frame in Showdown Town, most of it waiting for lines that had left the cache since the last frame. A
// frame asks for nearly the same answers in nearly the same order as the one before, so here is that order, a word an ask: the next place is
// known a draw ahead, its lines are asked for then, and the answers there are compared with the draw's own words first. No key is made, no
// name read. Only a guess: where the comparison says no, the key finds the answers as before.
// One frame's list is read while the next one's is written. A draw left out: looked for a little further on. A new draw: the place stays. Lost
// (eight in a row): the two last answers, one behind the other, are looked for in the whole list.
//
// banjo_renut_named_answers (A/B 4311) writes three more things into a place's word. The entry its pipeline was found at: a guess too, the entry is
// compared. And a state (state_numbers.h: everything the answers are made of but the draw's two shaders) with the number of the answers' making: these
// answers, as long as nobody makes others over them, are the ones for their two shaders in that state. That is so wherever it is read, so it
// may be taken over with the place, into any list, by a draw that did not look at it; only a state's number must never stand for another state.
// One thread at a time. No other header of the project: tools/tests/spec_codes_test.py and named_answers_test.py run this file.
#pragma once
#include <cstdint>

namespace renut::gpu {

struct SpecOrderLists {  // (all zeros at the start: no room in the program's file)
  static constexpr uint32_t kMost = 8192;  // asks a frame; those past it are the key's
  alignas(64) uint64_t name[2][1 + kMost + 1];  // in front of a list's first name an empty one, behind its last a 0
};

class SpecOrder {
public:
  // Bits 0-10 the answers' place, one up (0: the list's end); 11-26 their pipeline's entry; 27-39 the state, 0: none; 40-63 their making's number.
  using Name = uint64_t;
  static constexpr uint32_t kMost = SpecOrderLists::kMost;
  static constexpr uint32_t kNear = 8;  // places looked at further on; and misses in a row until the whole list is looked through
  static constexpr uint32_t kPlaces = 0x7FF, kPipelines = 1u << 16, kStates = 0x1FFF;
  static constexpr uint32_t AtFrom1(Name n) { return uint32_t(n & 0x7FF); }
  static constexpr uint32_t At(Name n) { return AtFrom1(n) - 1; }
  static constexpr uint32_t Pipeline(Name n) { return uint32_t(n >> 11) & 0xFFFF; }
  static constexpr uint32_t State(Name n) { return uint32_t(n >> 27) & kStates; }
  static constexpr uint32_t Made(Name n) { return uint32_t(n >> 40); }
  static constexpr uint32_t MadeOf(uint64_t number) { return uint32_t(number) & 0xFFFFFF; }

  explicit constexpr SpecOrder(SpecOrderLists &lists) : read_(lists.name[0] + 1), write_(lists.name[1] + 1), end_(lists.name[1] + 1 + kMost), lists_(lists) {}

  // Where the last frame found what is asked for now (a guess), or 0.
  [[gnu::always_inline]] inline Name Guess(uint16_t frame) {
    if (frame != frame_) [[unlikely]]
      NewFrame(frame);
    return *read_;
  }
  // The same where Guess has been called since the frame began.
  [[gnu::always_inline]] inline Name Next() const { return *read_; }
  // It was there ('name': Guess's). The guess for the next ask.
  [[gnu::always_inline]] inline Name Right(Name name) {
    Note(name);
    lost_ = 0;
    return *++read_;
  }
  // It was at 'at' (or was made there). The guess for the next ask.
  [[gnu::noinline]] Name Wrong(uint32_t at) {
    const uint32_t before = At(write_[-1]);
    for (const Name *p = read_; p < read_ + kNear && *p; ++p) {
      if (At(*p) == at) {
        Note(*p);
        read_ = p + 1;
        lost_ = 0;
        return *read_;
      }
    }
    Note(at + 1);
    if (++lost_ >= kNear) {
      lost_ = 0;
      for (const Name *p = lists_.name[was_] + 2; p[-1]; ++p) {
        if (At(*p) == at && At(p[-1]) == before) {
          read_ = p + 1;
          break;
        }
      }
    }
    return *read_;
  }
  // The name last noted (none yet: the empty one): its pipeline's entry, and what was seen of its answers. (With a full list it is another ask's: the state goes
  // with its own 'at'.)
  uint32_t LastPipeline() const { return Pipeline(write_[-1]); }
  void PipelineIs(uint32_t entry) {
    write_[-1] = (write_[-1] & ~(uint64_t(0xFFFF) << 11)) | uint64_t(entry & 0xFFFF) << 11;
  }
  void Holds(uint32_t at, uint32_t state, uint32_t made) {
    if (made)
      write_[-1] = (write_[-1] & uint64_t(0xFFFF) << 11) | (at + 1) | uint64_t(state) << 27 | uint64_t(made) << 40;
  }
  // The states' numbers begin again: no name has one.
  [[gnu::cold, gnu::noinline]] void ForgetStates() {
    for (auto &list : lists_.name)
      for (Name &n : list)
        n &= (uint64_t(1) << 27) - 1;
  }

private:
  [[gnu::always_inline]] inline void Note(Name name) {
    *write_ = name;
    write_ += write_ != end_;
  }
  [[gnu::noinline]] void NewFrame(uint16_t frame) {
    frame_ = frame;
    *write_ = 0;
    read_ = lists_.name[was_ ^ 1] + 1;
    write_ = lists_.name[was_] + 1;
    end_ = write_ + kMost;
    was_ ^= 1;
    lost_ = 0;
  }

  const Name *read_;  // the last frame's next; never past its list's 0
  Name *write_, *end_;  // where this frame's next goes; the last place, which is the 0's
  SpecOrderLists &lists_;
  uint32_t was_ = 0, lost_ = 0;  // which list is read; misses in a row
  uint16_t frame_ = 0;
};

}  // namespace renut::gpu
