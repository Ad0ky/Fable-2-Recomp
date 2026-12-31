// Port 2283: when the share of the 3D picture that is seen through the 2D is kept in the target's alpha, and where it is not (app/src/
// renut_engine/gpu/render/flat_cover_rule.h), over made frames on a made GPU: each frame is drawn twice, over the scene and over another one, and what
// frame generation makes of the first must be the second. The alpha factors are plume's own (plume_deko3d_cover.h).
//   clang++ -std=c++20 -I app/src -I app/thirdparty/plume tools/tests/flat_cover_rule_test.cpp -o t && ./t
#include "renut_engine/gpu/render/flat_cover_rule.h"

#include "plume_deko3d_cover.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <map>
#include <random>
#include <string>
#include <vector>

using namespace renut::gpu::flat_cover;

static int g_bad = 0;
static void Is(const std::string &what, bool ok) {
  if (!ok)
    ++g_bad, std::printf("WRONG: %s\n", what.c_str());
}

constexpr uint32_t Control(uint32_t source, uint32_t op, uint32_t target) { return source | op << 5 | target << 8 | 1u << 16; }
constexpr uint32_t kOpaque = 0x00010001, kAlpha = Control(6, 0, 7), kAdd = Control(6, 0, 1), kPremultiplied = Control(1, 0, 7), kInverse = Control(7, 0, 6),
                   kTakeAway = Control(6, 4, 1);

struct Pixel {
  float c[3] = {}, a = 0;
};
static float U8(float v) { return std::round(std::clamp(v, 0.0f, 1.0f) * 255.0f) / 255.0f; }
// The 360's factors (0..15) in deko3d's numbers, as render/format.cpp and plume_deko3d.cpp make them.
static uint32_t DkFactor(uint32_t f) {
  using C = plume::Deko3DCover;
  switch (f) {
    case 0: return C::kZero;
    case 1: return C::kOne;
    case 6: return C::kSrcAlpha;
    case 7: return C::kInvSrcAlpha;
    case 14: return C::kConstAlpha;
    case 15: return C::kInvConstAlpha;
    default: return 0x7F;
  }
}
static float Factor(uint32_t dk, float a, float constant) {
  using C = plume::Deko3DCover;
  switch (dk) {
    case C::kZero: return 0;
    case C::kOne: return 1;
    case C::kSrcAlpha: return a;
    case C::kInvSrcAlpha: return 1 - a;
    case C::kConstAlpha: return constant;
    case C::kInvConstAlpha: return 1 - constant;
  }
  return NAN;
}
struct Layer {
  uint32_t control = kOpaque, mask = 15;
  Pixel p;
};
static void Blend(Pixel &t, const Layer &l, bool on, float constant = 0.25f) {
  const uint32_t source = DkFactor(l.control & 31), target = DkFactor(l.control >> 8 & 31), op = l.control >> 5 & 7;
  const bool blends = l.control != kOpaque;
  Pixel out;
  for (int i = 0; i < 3; ++i) {
    const float s = l.p.c[i] * (blends ? Factor(source, l.p.a, constant) : 1), d = blends ? t.c[i] * Factor(target, l.p.a, constant) : 0;
    out.c[i] = l.mask >> i & 1 ? U8(op == 4 ? d - s : s + d) : t.c[i];
  }
  if (on) {
    const plume::Deko3DCover::Alpha a = plume::Deko3DCover::Of(blends, target, l.mask & 15);
    out.a = a.mask & 8 ? U8(t.a * Factor(a.target, l.p.a, constant)) : t.a;
  } else {
    out.a = l.mask & 8 ? U8(l.p.a) : t.a;
  }
  t = out;
}

struct Op {
  enum What { kBegin, kDraw, kCopy, kPlain, kSampled, kClear, kOther } what;
  uint64_t target = 0, texture = 0;
  uint32_t control = kOpaque, mask = 15;
};
constexpr uint64_t S = 1, C = 2, X = 3, T1 = 11, F = 12;

struct World {
  Cover cover;
  std::map<uint64_t, uint32_t> note;  // of the textures
  std::mt19937 random{7};
  bool fits = true;
  struct Out {
    bool right = false, acted = false;
    float worst = 0;       // out of 255, against the 2D drawn over the other scene
    bool touched = false;  // a draw outside the 2D was given T's factors, or an alpha was set there
  };
  float R01() { return float(random() % 256) / 255.0f; }

  Out Frame(const std::vector<Op> &ops, uint64_t shown) {
    Out o;
    o.acted = cover.Acting();
    Pixel h, g;
    for (int i = 0; i < 3; ++i)
      h.c[i] = 0.1f + 0.5f * R01(), g.c[i] = 0.1f + 0.5f * R01(), h.c[i] = U8(h.c[i]), g.c[i] = U8(g.c[i]);
    std::map<uint64_t, Pixel> over_h, over_g;
    float kept = 1;
    for (const Op &op : ops) {
      Layer l{op.control, op.mask, {}};
      for (float &c : l.p.c)
        c = 0.12f * R01();
      l.p.a = R01();
      switch (op.what) {
        case Op::kBegin:
          over_h[op.target] = h, over_g[op.target] = g;
          over_h[op.target].a = R01();
          kept = 1;
          cover.Begin(op.target, fits);
          break;
        case Op::kDraw:
        case Op::kOther: {
          const Cover::Act a = cover.Draw(op.target, BlendOf(op.control, op.mask), false, fits);
          o.touched |= op.what == Op::kOther && (a.on || a.clear);
          if (a.clear)
            over_h[op.target].a = 1;
          if (BlendOf(op.control, op.mask) == Why::kNone)
            Blend(over_h[op.target], l, a.on), Blend(over_g[op.target], l, false);
          break;
        }
        case Op::kCopy: {
          const Cover::Copy c = cover.Copied(op.target);
          if (c.keep)
            kept = U8(kept * over_h[op.target].a);
          note[op.texture] = c.cover;
          over_h[op.texture] = over_h[op.target], over_g[op.texture] = over_g[op.target];
          break;
        }
        case Op::kPlain:
          (void)cover.Draw(op.target, Why::kNone, note[op.texture] != 0, fits);
          over_h[op.target] = over_h[op.texture], over_g[op.target] = over_g[op.texture];
          break;
        case Op::kSampled:
          if (note[op.texture])
            cover.Sampled();
          break;
        case Op::kClear: cover.Cleared(op.target); break;
      }
    }
    o.right = cover.Show(note[shown]);
    if (o.right)
      for (int i = 0; i < 3; ++i) {
        const float out = std::clamp(g.c[i] * kept + (over_h[shown].c[i] - h.c[i] * kept), 0.0f, 1.0f);
        o.worst = std::max(o.worst, std::fabs(out - over_g[shown].c[i]) * 255.0f);
      }
    return o;
  }
};

// 'why' kNone: the third frame and all behind it are right, to 'within' of 255; else none is, and that is the reason.
static void Steady(const std::string &name, const std::vector<Op> &ops, Why why, float within = 3.0f, bool fits = true) {
  World w;
  w.fits = fits;
  for (int i = 0; i < 300; ++i) {
    const World::Out o = w.Frame(ops, F);
    const std::string n = name + ", frame " + std::to_string(i);
    Is(n + ": right from the third on", o.right == (why == Why::kNone && i >= 2));
    Is(n + ": the reason", w.cover.why() == why || (!i && why == Why::kSampled));  // (in the first there is nothing to read yet)
    Is(n + ": as the 2D over the other scene", o.worst <= within);
    Is(n + ": nothing else touched", !o.touched);
    if (g_bad > 12)
      return;
  }
}

int main() {
  Is("opaque", BlendOf(kOpaque, 15) == Why::kNone);
  Is("no colour", BlendOf(Control(8, 2, 9), 8) == Why::kNone);
  Is("a part", BlendOf(kAlpha, 3) == Why::kPartOfColour && BlendOf(kAlpha, 7) == Why::kNone);
  Is("min, max", BlendOf(Control(1, 2, 1), 15) == Why::kMinMax && BlendOf(Control(1, 3, 1), 15) == Why::kMinMax);
  Is("subtract", BlendOf(Control(1, 1, 1), 15) == Why::kSubtracts && BlendOf(kTakeAway, 15) == Why::kNone);
  Is("multiply", BlendOf(Control(0, 0, 4), 15) == Why::kMultiplies && BlendOf(Control(8, 0, 0), 15) == Why::kReadsTarget);
  Is("the target's alpha", BlendOf(Control(10, 0, 11), 15) == Why::kReadsTarget && BlendOf(Control(6, 0, 10), 15) == Why::kReadsTarget &&
                              BlendOf(Control(16, 0, 1), 15) == Why::kReadsTarget && BlendOf(Control(11, 0, 1), 15) == Why::kReadsTarget);
  Is("a constant", BlendOf(Control(1, 0, 12), 15) == Why::kConstant && BlendOf(Control(14, 0, 15), 15) == Why::kNone);
  Is("unknown", BlendOf(Control(1, 0, 20), 15) == Why::kReadsTarget && BlendOf(Control(1, 6, 1), 15) == Why::kReadsTarget);

  const auto draws = [](uint64_t t, std::initializer_list<uint32_t> controls) {
    std::vector<Op> v;
    for (const uint32_t c : controls)
      v.push_back({Op::kDraw, t, 0, c});
    return v;
  };
  const auto join = [](std::initializer_list<std::vector<Op>> parts) {
    std::vector<Op> v;
    for (const auto &p : parts)
      v.insert(v.end(), p.begin(), p.end());
    return v;
  };
  const std::vector<Op> begin = {{Op::kBegin, S}}, copy = {{Op::kCopy, S, F}};
  Steady("alpha", join({begin, draws(S, {kAlpha, kAlpha, kAlpha}), copy}), Why::kNone);
  Steady("all that fit", join({begin, draws(S, {kAlpha, kAdd, kPremultiplied, kInverse, kTakeAway, Control(14, 0, 15), kAlpha}), copy}), Why::kNone, 6);
  Steady("opaque below", join({begin, draws(S, {kOpaque, kAlpha}), copy}), Why::kNone);
  Steady("no alpha written by the game", join({begin, {{Op::kDraw, S, 0, kAlpha, 7}, {Op::kDraw, S, 0, kOpaque, 7}}, copy}), Why::kNone);
  Steady("no alpha written by the game, blended", join({begin, {{Op::kDraw, S, 0, kAlpha, 7}}, copy}), Why::kNone);
  Steady("the alpha alone written among them", join({begin, draws(S, {kAlpha}), {{Op::kDraw, S, 0, kOpaque, 8}}, copy}), Why::kNone);
  Steady("a multiply", join({begin, draws(S, {kAlpha, Control(0, 0, 4), kAlpha}), copy}), Why::kMultiplies);
  Steady("a part of the colours", join({begin, {{Op::kDraw, S, 0, kAlpha, 1}}, copy}), Why::kPartOfColour);
  Steady("a clear", join({begin, draws(S, {kAlpha}), {{Op::kClear, S}}, draws(S, {kAlpha}), copy}), Why::kCleared);
  Steady("a clear elsewhere", join({begin, draws(S, {kAlpha}), {{Op::kClear, X}}, copy}), Why::kNone);
  Steady("10-10-10-2", join({begin, draws(S, {kAlpha}), copy}), Why::kFormat, 3, false);
  // Beautiful Katamari's last copy: another target, and more over it.
  const std::vector<Op> last = {{Op::kCopy, S, T1}, {Op::kPlain, C, T1}}, shown = {{Op::kCopy, C, F}};
  Steady("a last copy", join({begin, draws(S, {kAlpha, kAlpha}), last, shown}), Why::kNone);
  Steady("a last copy, more over it", join({begin, draws(S, {kAlpha}), last, draws(C, {kAlpha, kAdd}), shown}), Why::kNone, 4);
  Steady("a last copy into the same target", join({begin, draws(S, {kAlpha}), {{Op::kCopy, S, T1}, {Op::kPlain, S, T1}}, draws(S, {kAlpha}), copy}), Why::kNone, 4);
  Steady("the last copy twice", join({begin, draws(S, {kAlpha}), last, draws(C, {kAlpha}), {{Op::kPlain, C, T1}}, draws(C, {kAlpha}), shown}), Why::kNone, 4);
  Steady("copied in between, for nothing", join({begin, draws(S, {kAlpha}), {{Op::kCopy, S, T1}}, draws(S, {kAlpha}), copy}), Why::kNone, 4);
  Steady("a multiply behind the last copy", join({begin, draws(S, {kAlpha}), last, draws(C, {Control(0, 0, 4)}), shown}), Why::kMultiplies);
  // The menu behind frosted glass: the picture with the 2D is read again.
  Steady("glass", join({begin, draws(S, {kAlpha}), {{Op::kCopy, S, T1}, {Op::kSampled, S, T1}}, draws(S, {kAlpha}), copy}), Why::kSampled);
  Steady("read in the next frame", join({{{Op::kSampled, S, F}}, begin, draws(S, {kAlpha}), copy}), Why::kSampled);
  // What is drawn elsewhere in between, or into the same target behind the last copy, stays the game's.
  Steady("elsewhere", join({begin, draws(S, {kAlpha}), {{Op::kOther, X, 0, kAlpha}}, draws(S, {kAlpha}), copy}), Why::kNone);
  Steady("a map in between", join({begin, draws(S, {kAlpha}), {{Op::kOther, X, 0, kOpaque}, {Op::kCopy, X, 21}, {Op::kSampled, X, 21}}, draws(S, {kAlpha}), copy}), Why::kNone);
  {
    World w;
    const std::vector<Op> ops = join({begin, draws(S, {kAlpha}), copy, {{Op::kOther, S, 0, Control(10, 0, 11)}}});
    for (int i = 0; i < 9; ++i) {
      const World::Out o = w.Frame(ops, F);
      Is("behind the last copy: right", o.right == (i >= 2) && o.touched == false);
    }
  }
  {  // One wrong frame ends it, for longer each time; what is not a picture of the 2D changes nothing.
    World w;
    const std::vector<Op> good = join({begin, draws(S, {kAlpha}), copy}), bad = join({begin, draws(S, {kAlpha, Control(0, 0, 4)}), copy});
    const std::vector<Op> longer = join({begin, draws(S, {kAlpha}), last, draws(C, {kAlpha}), shown});
    for (int i = 0; i < 4; ++i)
      (void)w.Frame(good, F);
    Is("kept", w.cover.Acting());
    Is("a bad one", !w.Frame(bad, F).right && !w.cover.Acting());
    const auto until = [&] {
      uint32_t n = 0;
      while (!w.Frame(good, F).right && n < 9999)
        ++n;
      return n;
    };
    const uint32_t first = until();
    (void)w.Frame(bad, F);
    const uint32_t second = until();
    Is("a rest", first >= Cover::kRest && first < Cover::kRest + 5);
    Is("a longer one", second >= 2 * Cover::kRest && second < 2 * Cover::kRest + 5);
    Is("more stretches than before", !w.Frame(longer, F).right && w.cover.why() == Why::kLonger);
    (void)until();
    w.cover.Begin(S, true);
    (void)w.cover.Draw(S, Why::kNone, false, true);
    w.cover.Drop();
    Is("a frame shown otherwise", w.cover.Acting() && w.Frame(good, F).right);
    Is("a frame without its picture", !w.cover.Show(0) && w.cover.Acting());
    w.cover.Failed();
    w.cover.Begin(S, true);
    w.cover.Failed();
    (void)w.cover.Draw(S, Why::kNone, false, true);
    Is("a pass that failed", !w.cover.Show(w.cover.Copied(S).cover) && w.cover.why() == Why::kFailed);
    (void)until();
    Is("a picture of another target", (w.cover.Begin(S, true), w.cover.Draw(S, Why::kNone, false, true), !w.cover.Show(0)) && w.cover.why() == Why::kNotCopied);
    for (int i = 0; i < 3; ++i)
      (void)w.Frame(join({{{Op::kSampled, S, F}}, begin, draws(S, {kAlpha}), copy}), F);
    Is("read again no more", until() < Cover::kLongestRest + 5);
    // Shorter than before: what is kept is all there is. No 2D at all: nothing to say, nothing learnt.
    World v;
    for (int i = 0; i < 4; ++i)
      (void)v.Frame(longer, F);
    Is("the longer one", v.cover.Acting() && v.Frame(longer, F).right);
    Is("the shorter one", v.Frame(good, F).right && v.cover.Acting());
    v.cover.Begin(S, true);
    Is("none", !v.cover.Show(v.cover.Copied(S).cover) && v.cover.Acting() && v.cover.why() == Why::kNone);
    Is("and on", v.Frame(longer, F).right);
  }
  {  // Five stretches: never.
    std::vector<Op> five = begin;
    for (int i = 0; i < 5; ++i)
      five.push_back({Op::kDraw, S, 0, kAlpha}), five.push_back({Op::kCopy, S, F});
    Steady("five stretches", five, Why::kLonger);
  }
  std::printf(g_bad ? "%d wrong\n" : "flat_cover_rule_test: ok\n", g_bad);
  return g_bad != 0;
}
