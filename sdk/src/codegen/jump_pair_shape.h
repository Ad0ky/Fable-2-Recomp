#pragma once
// Port 2235 (fh2-recompiled, Gabrick75, its d26098999; 2026-12-30): the C runtime's setjmp and longjmp found by their shape.
//
// They must be named in the config (setjmp_address, longjmp_address): recompiled as plain functions, a longjmp cannot come back to its
// setjmp, and the code after it runs on with a null or half made object. Nothing said so when they were missing: Forza Horizon 2 crashed on
// entering its paint shop (its image decoders leave by longjmp). The XDK's _JUMP_BUFFER is the same in every version seen, so its code is
// too: f14-f31 at 0, r13-r31 at 152, one after the other from one base register: setjmp stores them (stfd, std), longjmp loads them (lfd,
// ld). The register saves of a function's own prologue go down from r1 or r12, not up from 0. Compared with the addresses found by hand:
// the same pair in Beautiful Katamari, Mushihimesama Futari, Guwange, Ketsui and (by its notes) Forza Horizon 2; none in Sonic Transformed.
// No generator types here: tools/tests/jump_pair_shape_test.py.
#include <cstdint>
#include <vector>

namespace rex::codegen::detail {

inline constexpr uint32_t kJumpShapeWords = 18 + 19;
// How far into the function the saves may begin (7 words in setjmp, 15 in longjmp, in every image seen).
inline constexpr uint32_t kJumpShapeEntryReach = 64 * 4;

// 'word(i)': the instruction i words on, as a number. 'loads': longjmp.
template <class Word>
constexpr bool IsJumpShape(Word&& word, bool loads) {
  const uint32_t first = word(0);
  const uint32_t base = (first >> 16) & 31u;
  if (base == 0 || base == 1 || base == 12)  // 0: no register; 1 and 12: a prologue's or an epilogue's
    return false;
  const uint32_t fpr = (loads ? 50u : 54u) << 26 | base << 16;  // lfd / stfd
  const uint32_t gpr = (loads ? 58u : 62u) << 26 | base << 16;  // ld / std
  for (uint32_t k = 0; k < 18; ++k)
    if (word(k) != (fpr | (14 + k) << 21 | 8 * k))
      return false;
  for (uint32_t k = 0; k < 19; ++k)
    if (word(18 + k) != (gpr | (13 + k) << 21 | (152 + 8 * k)))
      return false;
  return true;
}

struct JumpPairChoice {
  uint32_t setjmp = 0;   // what the code generator uses; 0 none
  uint32_t longjmp = 0;
  bool taken = false;      // a half came from the shape
  bool half = false;       // one of the two is still not known: a longjmp cannot be made right
  bool ambiguous = false;  // more than one of a kind: the config has to say
  bool differs = false;    // the config names another function than the only one of the shape
};

// 'found_*': the entries of the functions with the shape. What the config names is always used.
inline JumpPairChoice ChooseJumpPair(uint32_t config_setjmp, uint32_t config_longjmp, const std::vector<uint32_t>& found_setjmp,
                                     const std::vector<uint32_t>& found_longjmp) {
  JumpPairChoice c{config_setjmp, config_longjmp};
  const auto one = [&](uint32_t& use, const std::vector<uint32_t>& found) {
    if (use) {
      if (found.size() == 1 && found[0] != use)
        c.differs = true;
      return;
    }
    if (found.size() > 1)
      c.ambiguous = true;
    else if (found.size() == 1) {
      use = found[0];
      c.taken = true;
    }
  };
  one(c.setjmp, found_setjmp);
  one(c.longjmp, found_longjmp);
  c.half = (c.setjmp == 0) != (c.longjmp == 0);
  if (c.half && c.taken) {  // the shape gave one of the two: neither, as before
    c.setjmp = config_setjmp;
    c.longjmp = config_longjmp;
    c.taken = false;
  }
  return c;
}

}  // namespace rex::codegen::detail
