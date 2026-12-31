#pragma once
// Port 2283 (the user, 2026-12-30: see-through parts of the HUD show the moving scene behind them; the method is that of the same day's work on another
// port): how much of the 3D picture is still seen through the 2D drawn over it, kept by the GPU itself while the game draws.
//
// From where the 2D begins (flat_picture_rule.h) the target's alpha channel holds that share, T: 1 there, and then every draw of the 2D multiplies it by
// what its blending does to the picture below (plume_deko3d_cover.h: the alpha factors alone are others; the colours stay the game's, to the bit). R being
// the finished picture, H the one without the 2D and G a generated one without it,
//     G * T + (R - H * T)
// is what the same 2D drawn over G gives. No draw is made twice, nothing is guessed from an earlier picture.
//
// That holds only where a draw does no more than mix its colour with what is below by one share for all of red, green and blue, and where nobody
// wants the alpha that the game had there. Both are looked at in whole frames first, with nothing changed: only when two in a row were right is T
// kept in the next, and the first one that is not right ends it for a while.
//
// Pure: tools/tests/flat_cover_rule_test.cpp.
#include <cstdint>

namespace renut::gpu::flat_cover {

enum class Why : uint8_t {
  kNone,
  kReadsTarget,   // the blending multiplies by the target's colour or alpha
  kMultiplies,    // each of red, green and blue of the picture below has a share of its own
  kMinMax,
  kSubtracts,     // the picture below is taken away from the draw
  kPartOfColour,  // red, green and blue are not all written
  kConstant,      // a constant colour that need not be grey
  kFormat,        // the target has no 8 bits of alpha
  kCleared,       // a clear among the 2D
  kSampled,       // the game reads the picture with the 2D again, by more than a plain copy
  kNotCopied,     // the finished picture is not a copy of that target
  kLonger,        // more stretches than in the frames before
  kFailed,        // one of the renderer's own passes could not be made
};
inline const char *Name(Why w) {
  static constexpr const char *kNames[] = {"waiting for frames without a hindrance",
                                           "a draw of the 2D blends by the target's own colour or alpha",
                                           "a draw of the 2D multiplies the picture below",
                                           "a draw of the 2D blends by MIN or MAX",
                                           "a draw of the 2D subtracts the picture below",
                                           "a draw of the 2D writes a part of the colours",
                                           "a draw of the 2D blends by a constant colour",
                                           "the target has no 8 bits of alpha",
                                           "a clear among the 2D",
                                           "the game reads the picture with the 2D again",
                                           "the picture shown is not a copy of the 2D's target",
                                           "the 2D has more parts than before",
                                           "a pass of the renderer's failed"};
  return kNames[uint8_t(w)];
}

// The 360's RB_BLENDCONTROL and a target's four bits of its colour mask.
constexpr Why BlendOf(uint32_t control, uint32_t mask) {
  if (!(mask & 7u))
    return Why::kNone;  // (no colour: what it writes to the alpha is left out)
  if ((mask & 7u) != 7u)
    return Why::kPartOfColour;
  const uint32_t source = control & 0x1F, op = (control >> 5) & 7, target = (control >> 8) & 0x1F;
  if (op == 2 || op == 3)
    return Why::kMinMax;
  if (op == 1)
    return Why::kSubtracts;
  if (op != 0 && op != 4)  // 4: the target less the source, fine
    return Why::kReadsTarget;
  if ((source >= 8 && source <= 11) || source == 16)
    return Why::kReadsTarget;
  switch (target) {
    case 0: case 1:    // zero, one
    case 6: case 7:    // the source's alpha, 1 less it
    case 14: case 15:  // the constant's alpha, 1 less it
      return Why::kNone;
    case 4: case 5: return Why::kMultiplies;
    case 12: case 13: return Why::kConstant;
    default: return Why::kReadsTarget;
  }
}

class Cover {
 public:
  static constexpr uint32_t kStretches = 4;  // of the 2D in a frame: it goes on in another target behind a plain copy of the picture
  static constexpr uint32_t kGoodFrames = 2, kRest = 120, kLongestRest = 3600;

  // What the renderer is to do before a draw.
  struct Act {
    bool clear = false;  // the target's alpha to 1
    bool on = false;     // the draw's alpha factors are T's
  };

  // The picture without the 2D was taken from the target 'key' (again: what was before is no part of it).
  void Begin(uint64_t key, bool alpha_fits) {
    stretch_ = 0, copied_ = 0, failed_ = false;
    for (Why &w : bad_)
      w = Why::kNone;
    began_ = true;
    at_ = more_ = 0;
    next_ = key;
    fits_ = alpha_fits;
  }
  bool Began() const { return began_; }
  bool Acting() const { return acting_; }

  // Before a draw into 'key'. 'copies': a pass that does nothing but copy a picture with such 2D in it (its Note::cover, not 0) onto all of 'key'.
  Act Draw(uint64_t key, Why blend, bool copies, bool alpha_fits) {
    if (!began_)
      return {};
    if (copies) {
      if (at_ == key)
        at_ = 0;
      next_ = key, fits_ = alpha_fits;
      return {};
    }
    Act act;
    if (at_ != key) {
      if (key != next_)
        return {};
      if (stretch_ >= (acting_ ? expected_ : kStretches)) {
        more_ = key;  // (behind the last copy of the picture it is no 2D of its; should it be copied, Show says so)
        return {};
      }
      at_ = key;
      act.clear = acting_;
      if (!fits_)
        bad_[stretch_] = Why::kFormat;
      ++stretch_;
    }
    if (blend != Why::kNone && bad_[stretch_ - 1] == Why::kNone)
      bad_[stretch_ - 1] = blend;
    act.on = acting_;
    return act;
  }
  void Cleared(uint64_t key) {
    if (at_ && at_ == key && bad_[stretch_ - 1] == Why::kNone)
      bad_[stretch_ - 1] = Why::kCleared;
  }
  // The game samples a texture whose Note::cover is not 0, otherwise than by such a copy.
  void Sampled() { sampled_ = true; }

  // The target 'key' is copied: whether its alpha is to be kept (multiplied onto what is kept), and the texture's Note::cover.
  struct Copy {
    bool keep = false;
    uint32_t cover = 0;
  };
  Copy Copied(uint64_t key) {
    if (!began_)
      return {};
    if (at_ && at_ == key) {
      at_ = 0;
      copied_ = stretch_;
      return {acting_, stretch_};
    }
    return {false, key == more_ ? copied_ + 1 : key == next_ ? copied_ : 0};
  }
  void Failed() { failed_ = true; }

  // The frame is shown; 'cover': the Note::cover of its picture. Whether what is kept is right for it.
  bool Show(uint32_t cover) {
    const bool began = began_, acted = acting_;
    began_ = false;
    at_ = next_ = more_ = 0;
    if (!began)
      return false;
    Why w = failed_ ? Why::kFailed : !cover ? Why::kNotCopied : sampled_ ? Why::kSampled : Why::kNone;
    for (uint32_t i = 0; i < cover && i < kStretches && w == Why::kNone; ++i)
      w = bad_[i];
    if (w == Why::kNone && (cover > kStretches || (acted && cover != copied_)))
      w = Why::kLonger;
    const bool none = !stretch_ && !cover && !failed_ && !sampled_;  // (no 2D in this frame: nothing is learnt, nothing was wrong)
    sampled_ = false;
    why_ = none ? Why::kNone : w;
    if (none)
      return false;
    if (w != Why::kNone) {
      if (acted)
        rest_ = pause_, pause_ = pause_ * 2 < kLongestRest ? pause_ * 2 : kLongestRest;
      acting_ = false;
      good_ = 0;
      return false;
    }
    if (rest_) {
      --rest_;
      return false;
    }
    if (acted) {
      if (++held_ >= kLongestRest)
        held_ = 0, pause_ = kRest;
      return true;
    }
    good_ = expected_ == cover ? good_ + 1 : 1;
    expected_ = cover;
    acting_ = good_ >= kGoodFrames;
    return false;
  }
  // The frame is shown without that picture: nothing is learnt from it.
  void Drop() { began_ = false, at_ = next_ = more_ = 0; }
  Why why() const { return why_; }

 private:
  uint64_t at_ = 0, next_ = 0;  // the target of the stretch being drawn; the one that the next may begin in
  uint64_t more_ = 0;           // drawn into behind the last stretch that is expected
  bool began_ = false, acting_ = false, fits_ = false, sampled_ = false, failed_ = false;
  uint32_t stretch_ = 0, copied_ = 0, expected_ = 0, good_ = 0, rest_ = 0, pause_ = kRest, held_ = 0;
  Why bad_[kStretches] = {}, why_ = Why::kNone;
};

}  // namespace renut::gpu::flat_cover
