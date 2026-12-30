// banjo-nx (2026-12-30, banjo_renut_diag_repeat_ops): what a replayed draw has in common with the same draw one frame ago. A census only, and
// slow: nothing here takes part in a draw. guest/command_buffers.cpp fills in the draws and writes the 10 s line, render/draw.cpp says what the
// draw found; tools/tests/repeat_ops_test.py runs this file.
//
// The question: with the camera standing the game records the same draws anew at every frame, and the main thread works out the same pipeline,
// textures, mesh and spec answers again. Answers kept by a draw's place (not looked up by its content, as the host packets were) pay only if
// the same draw is found at its place nearly always, its state is the same, the answers are too, and few counters have to be asked about them.
#pragma once

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <vector>

namespace renut::gpu::repeat_ops {

// What a draw's state is told apart by: the device's fields as they are (render/draw.h DrawField, a bit each), then what a draw is given besides.
constexpr uint32_t kFields = 18;
enum Part : uint32_t {
  kPartCall = kFields,  // the draw call's own numbers
  kPartTextures,        // the texture objects the recording gave
  kPartMesh,            // the buffers' objects and headers
  kPartSlots,           // the fetch constants and texture words of the slots the shaders sample
  kPartFloats,          // the float constants the shaders read
  kParts
};
constexpr const char *kPartNames[kParts] = {
    "all fetch constants", "bools", "blend", "view packets", "misc", "29C0", "unread", "private", "declaration", "tail", "index buffer",
    "targets", "streams", "all texture words", "scissor", "shaders", "predication", "vertex fetches", "call", "texture objects", "mesh objects",
    "sampled slots", "floats"};
constexpr uint32_t Bit(uint32_t part) { return 1u << part; }
// Not looked at for "the same state": the slots no shader of the draw samples (kPartSlots has the others), what no draw reads, and the floats,
// which are sent at every draw as it is.
constexpr uint32_t kPartsLoose = Bit(0) | Bit(13) | Bit(6) | Bit(7) | Bit(kPartFloats);

enum Answer : uint32_t {
  kAnShaders,
  kAnDeclaration,
  kAnTargets,
  kAnPipeline,
  kAnSpec,
  kAnViewport,
  kAnTextures,
  kAnFetch,
  kAnStreams,
  kAnBlock,
  kAnswers
};
constexpr const char *kAnswerNames[kAnswers] = {"shaders",          "declaration", "targets",      "pipeline",        "spec answers",
                                                "viewport",         "textures",    "fetch copies", "streams and index", "the whole shared block"};
enum Counter : uint32_t {
  kCnSurface,
  kCnFramebuffer,
  kCnTexture,
  kCnDepth,
  kCnLayout,
  kCnHanded,
  kCnFrame,
  kCnSlotDims,
  kCnSpec,
  kCnExports,
  kCnPrebuild,
  kCnTextureBinds,
  kCounters
};
constexpr const char *kCounterNames[kCounters] = {"surface", "framebuffer", "texture", "depth",  "layout",   "hand-over",
                                                  "frame",   "slot sizes",  "spec",    "exports", "prebuild", "texture binds"};

struct Draw {
  uint64_t name = 0;  // its mesh, shaders and range: what it is looked for by
  uint32_t part[kParts] = {};
  uint32_t answer[kAnswers] = {};
  uint64_t counter[kCounters] = {};
  bool answered = false;  // the answers are this draw's (false: a way of drawing that keeps none)
};

constexpr uint64_t Mix(uint64_t h, uint64_t v) {
  h = (h ^ v) * 0xFF51AFD7ED558CCDull;
  return h ^ (h >> 32);
}
constexpr uint32_t Short(uint64_t h) { return uint32_t(h >> 32) ^ uint32_t(h); }

// A field's number from its words, whatever order they came in: each word mixed with its place, all of them XORed. (A changed word is taken out
// by its old value and put in by its new one: what a recording thread could keep up with the words it finds changed anyway.)
constexpr uint64_t WordPart(uint32_t word, uint32_t at) { return Mix(0x9E3779B97F4A7C15ull ^ (uint64_t(at) << 32), word); }

// The device image's fields. 'Fields' gives a byte offset's bits, 'kBegin' to 'kEnd' is looked at, 'kSkipBegin' to 'kSkipEnd' (the float
// constants) is not.
template <uint32_t kBegin, uint32_t kSkipBegin, uint32_t kSkipEnd, uint32_t kEnd, uint32_t (*Fields)(uint32_t)>
struct Image {
  static_assert(kBegin % 4 == 0 && kSkipBegin % 4 == 0 && kSkipEnd % 4 == 0 && kEnd % 4 == 0);
  std::vector<uint8_t> held = std::vector<uint8_t>(kEnd);  // (zeros: their parts are in 'field' from the start)
  uint64_t field[kFields] = {};
  Image() {
    Walk([this](uint32_t at) { Put(at, 0); });
  }
  void Take(const uint8_t *state) {
    Walk([this, state](uint32_t at) {
      uint32_t was, is;
      std::memcpy(&was, held.data() + at, 4);
      std::memcpy(&is, state + at, 4);
      if (was == is)
        return;
      Put(at, was);  // (out)
      Put(at, is);   // (in)
      std::memcpy(held.data() + at, &is, 4);
    });
  }

 private:
  template <class F>
  static void Walk(F f) {
    for (uint32_t at = kBegin; at < kSkipBegin; at += 4)
      f(at);
    for (uint32_t at = kSkipEnd; at < kEnd; at += 4)
      f(at);
  }
  void Put(uint32_t at, uint32_t word) {
    const uint32_t fields = Fields(at);
    const uint64_t part = WordPart(word, at);
    for (uint32_t f = 0; f < kFields; ++f)
      if (fields >> f & 1u)
        field[f] ^= part;
  }
};

// Which draw of 'last' a draw is: the next one, else the nearest within the window that no other draw was found to be (draws came or went, or
// the order is another). One found behind the place leaves the place where it is.
constexpr uint32_t kWindow = 96;
constexpr uint32_t kNone = 0xFFFFFFFFu;
struct Place {
  uint32_t at = 0;
  std::vector<uint8_t> used;
  void Start(size_t count) {
    at = 0;
    used.assign(count, 0);
  }
  // 'in_place': it was the next one.
  uint32_t Find(const std::vector<Draw> &last, uint64_t name, bool &in_place) {
    const uint32_t count = uint32_t(last.size());
    const auto is = [&](uint32_t i) { return i < count && !used[i] && last[i].name == name; };
    in_place = is(at);
    if (in_place) {
      used[at] = 1;
      return at++;
    }
    for (uint32_t d = 1; d <= kWindow; ++d) {
      if (is(at + d)) {
        const uint32_t found = at + d;
        used[found] = 1;
        at = found + 1;
        return found;
      }
      if (at >= d && is(at - d)) {
        used[at - d] = 1;
        return at - d;
      }
    }
    return kNone;
  }
};

// The parts that are another's.
constexpr uint32_t Differ(const Draw &a, const Draw &b) {
  uint32_t differ = 0;
  for (uint32_t p = 0; p < kParts; ++p)
    differ |= uint32_t(a.part[p] != b.part[p]) << p;
  return differ;
}

struct Counts {
  uint64_t draws = 0, in_place = 0, moved = 0;
  uint64_t same = 0, same_loose = 0, same_all = 0;  // the state; with every slot's words too; with the floats too
  uint64_t differ[kParts] = {}, alone[kParts] = {};  // of the draws found with another state: this part differs; nothing else does
  uint64_t answered = 0, kept = 0;                   // of the draws with the same state: both had answers; every answer but the block the same
  uint64_t answer[kAnswers] = {};                    // ... this one the same
  uint64_t stood[kCounters] = {};                    // ... this counter where it was at the same draw the last time
  uint64_t runs = 0, run_draws[3] = {};              // draws in place with the same state and answers in a row; draws in runs of 4, 16, 64 or more
  uint64_t run = 0;
  void EndRun() {
    if (!run)
      return;
    ++runs;
    for (uint32_t i = 0; i < 3; ++i)
      if (run >= (4u << (2 * i)))
        run_draws[i] += run;
    run = 0;
  }
  // 'last': the draw it was found to be, or null.
  void Take(const Draw &d, const Draw *last, bool was_in_place) {
    ++draws;
    if (!last)
      return EndRun();
    ++(was_in_place ? in_place : moved);
    const uint32_t other = Differ(d, *last), other_state = other & ~kPartsLoose;
    if (other_state) {
      for (uint32_t p = 0; p < kParts; ++p)
        if (other_state >> p & 1u) {
          ++differ[p];
          alone[p] += other_state == Bit(p);
        }
      return EndRun();
    }
    ++same;
    same_loose += !(other & (Bit(0) | Bit(13)));
    same_all += !(other & Bit(kPartFloats));
    if (!d.answered || !last->answered)
      return EndRun();
    ++answered;
    bool all = true;
    for (uint32_t a = 0; a < kAnswers; ++a) {
      const bool is = d.answer[a] == last->answer[a];
      answer[a] += is;
      all = all && (is || a == kAnBlock);
    }
    for (uint32_t c = 0; c < kCounters; ++c)
      stood[c] += d.counter[c] == last->counter[c];
    kept += all;
    if (!all || !was_in_place)
      return EndRun();
    ++run;
  }
};

}  // namespace renut::gpu::repeat_ops

namespace renut::gpu {
// render/draw.cpp: what the draw just made found (repeat_ops::Answer, Counter), the texture slots its shaders sample and the constant groups they
// read (bit 63 - group). false: it was drawn a way that keeps none of it.
bool RepeatOpsAnswersLocked(repeat_ops::Draw &d, uint32_t &slots, uint64_t &vs_groups, uint64_t &ps_groups);
}  // namespace renut::gpu
