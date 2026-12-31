// Ports 2281 and 2282: where a frame's 2D begins, and whether it has a 3D picture at all (app/src/renut_engine/gpu/render/flat_picture_rule.h), over
// made frames: a composite with the HUD over it, the HUD in the scene's own target, a composite into the target the HUD is drawn in, bloom,
// three-dimensional things in the HUD, a map, a letterboxed movie, a fade, a count that changes, two views, a picture shown twice.
//   clang++ -std=c++20 -I app/src tools/tests/flat_picture_rule_test.cpp -o t && ./t
#include "renut_engine/gpu/render/flat_picture_rule.h"

#include <cstdio>
#include <string>
#include <vector>

using namespace renut::gpu::flat_picture;

static int g_bad = 0;
static void Is(const std::string &what, bool ok) {
  if (!ok)
    ++g_bad, std::printf("WRONG: %s\n", what.c_str());
}

// A made frame's steps. The draws' numbers count from 1 in each frame.
struct Op {
  enum What { kScene, kFlat, kUnsure, kPass, kPlain, kHud3d, kCopy, kCopyPart, kDepthClear, kSmallPicture } what;
  uint64_t target = 0;
  uint32_t count = 1;
  uint64_t texture = 0;
};
struct Result {
  Verdict verdict = Verdict::kUnknown;
  std::vector<uint32_t> takes;  // the draws before which the picture was taken
  uint32_t draws = 0;
};
static Result Play(Finder &f, const std::vector<Op> &ops, uint64_t shown, bool can_take = true) {
  Result r;
  for (const Op &op : ops) {
    if (op.what == Op::kCopy || op.what == Op::kCopyPart) {
      f.Copied(op.target, op.texture, op.what == Op::kCopy);
      continue;
    }
    if (op.what == Op::kDepthClear) {
      f.DepthCleared();
      continue;
    }
    for (uint32_t i = 0; i < op.count; ++i) {
      ++r.draws;
      Look l;
      l.known = true;
      const Note *under = nullptr;
      bool own_view = false;
      switch (op.what) {
        case Op::kScene: l.w_varies = l.depth_test = true; break;
        case Op::kHud3d: l.w_varies = l.depth_test = true, own_view = op.texture != 0; break;
        case Op::kUnsure: l.depth_test = true; break;
        case Op::kPass:
        case Op::kPlain:
          under = f.Texture(op.texture);
          l.pass = true, l.pass_scene = !under || HasScene(*under);
          break;
        default: break;
      }
      if (l.depth_test && r.takes.empty() && f.GoesOn(op.target))  // (as render/flat_notes.inl does)
        continue;
      const Finder::Drawn d = f.Draw(op.target, KindOf(l), l.pass, own_view, under, op.what == Op::kPlain);
      if (d.take && can_take)
        r.takes.push_back(r.draws), f.Taken();
    }
  }
  r.verdict = f.Show(shown);
  return r;
}
constexpr uint64_t S = 1, B = 2, C = 3, D = 4;  // targets
constexpr uint64_t TS = 11, TB = 12, F = 13, F2 = 14, MAP = 15, TC = 16;  // textures

static void Kinds() {
  Is("perspective", KindOf({.known = true, .w_varies = true}) == Kind::kScene);
  Is("nothing known", KindOf({}) == Kind::kScene);
  Is("in pixels", KindOf({.screen_space = true}) == Kind::kFlat);
  Is("flat, tested", KindOf({.known = true, .depth_test = true}) == Kind::kUnsure);
  Is("a composite", KindOf({.known = true, .pass = true, .pass_scene = true}) == Kind::kScene);
  Is("a composite of 2D", KindOf({.known = true, .pass = true}) == Kind::kFlat);
  Is("a composite in pixels", KindOf({.screen_space = true, .pass = true, .pass_scene = true}) == Kind::kScene);
  Is("the target's size", CoversLikeAPass(1280, 720, 1280, 720, 60));
  Is("bloom, a quarter", CoversLikeAPass(320, 180, 1280, 720, 3));
  Is("bloom, many vertices", !CoversLikeAPass(320, 180, 1280, 720, 60));
  Is("a map", !CoversLikeAPass(256, 256, 1280, 720, 4));
  Is("a face", !CoversLikeAPass(128, 160, 1280, 720, 4));
  Is("an item of the screen's shape, tiny", !CoversLikeAPass(64, 36, 1280, 720, 4));
  Is("a mirror", !CoversLikeAPass(512, 128, 1280, 720, 4));
  Is("a view of its own", OwnView(200, 200, 1280, 720) && !OwnView(1280, 720, 1280, 720) && !OwnView(1280, 600, 1280, 720));
}

// The same frame many times: the first has no place yet, every later one its picture before the first draw of the HUD.
static void Steady(const char *name, const std::vector<Op> &ops, uint64_t shown, uint32_t at) {
  Finder f;
  for (int i = 0; i < 100; ++i) {
    const Result r = Play(f, ops, shown);
    const std::string n = std::string(name) + ", frame " + std::to_string(i);
    if (!i)
      Is(n + ": known when it is over", r.verdict == Verdict::kWhole && r.takes.empty());
    else if (at)
      Is(n + ": taken before the 2D", r.verdict == Verdict::kBare && !r.takes.empty() && r.takes.back() == at);
    if (i > 40)
      Is(n + ": once", r.takes.size() == 1);
    if (g_bad > 20)
      return;
  }
}

int main() {
  Kinds();
  // The scene, copied; bloom from it; the composite; the HUD; the last copy, shown. (Katamari's order.)
  const std::vector<Op> composite = {{Op::kScene, S, 300}, {Op::kCopy, S, 1, TS}, {Op::kPass, B, 3, TS}, {Op::kCopy, B, 1, TB},
                                     {Op::kPass, C, 1, TS}, {Op::kPass, C, 1, TB}, {Op::kFlat, C, 40}, {Op::kCopy, C, 1, F}};
  Steady("composite", composite, F, 306);
  // The HUD in the scene's target; behind flat things in the scene (a flare, a light's quad), which are turns of their own.
  Steady("one target", {{Op::kScene, S, 200}, {Op::kFlat, S, 30}, {Op::kCopy, S, 1, F}}, F, 201);
  Steady("flares", {{Op::kScene, S, 200}, {Op::kFlat, S, 3}, {Op::kScene, S, 100}, {Op::kFlat, S, 3}, {Op::kScene, S, 90}, {Op::kFlat, S, 30}, {Op::kCopy, S, 1, F}},
         F, 397);
  // The HUD first, then the frame copied once more by a plain pass into the target that is shown: the turn is the one below.
  Steady("a last pass", {{Op::kScene, S, 200}, {Op::kFlat, S, 30}, {Op::kCopy, S, 1, TS}, {Op::kPlain, C, 1, TS}, {Op::kCopy, C, 1, F}}, F, 201);
  // ... with more flat things over it (a subtitle): they go on with the same 2D, and a coin over that.
  Steady("a last pass and a line", {{Op::kScene, S, 200}, {Op::kFlat, S, 30}, {Op::kCopy, S, 1, TS}, {Op::kPlain, C, 1, TS}, {Op::kFlat, C, 2}, {Op::kCopy, C, 1, F}},
         F, 201);
  Steady("a last pass, a line, a coin", {{Op::kScene, S, 200}, {Op::kFlat, S, 30}, {Op::kCopy, S, 1, TS}, {Op::kPlain, C, 1, TS}, {Op::kFlat, C, 2},
                                         {Op::kDepthClear}, {Op::kHud3d, C, 1, 1}, {Op::kFlat, C, 2}, {Op::kCopy, C, 1, F}}, F, 201);
  // ... a pass that changes the picture (its colours): what is flat behind it, and nothing before.
  Steady("graded with the HUD", {{Op::kScene, S, 200}, {Op::kFlat, S, 30}, {Op::kCopy, S, 1, TS}, {Op::kPass, C, 1, TS}, {Op::kFlat, C, 2}, {Op::kCopy, C, 1, F}},
         F, 232);
  {
    Finder f;
    for (int i = 0; i < 4; ++i)
      Is("graded with the HUD, nothing over it", Play(f, {{Op::kScene, S, 200}, {Op::kFlat, S, 30}, {Op::kCopy, S, 1, TS}, {Op::kPass, C, 1, TS}, {Op::kCopy, C, 1, F}},
                                                      F).verdict == Verdict::kWhole);
  }
  // The scene's composite by a plain copy, then the HUD.
  Steady("a plain composite", {{Op::kScene, S, 200}, {Op::kCopy, S, 1, TS}, {Op::kPlain, C, 1, TS}, {Op::kFlat, C, 30}, {Op::kCopy, C, 1, F}}, F, 202);
  // Things in three dimensions in the HUD: with the depth cleared, or in their own view.
  Steady("a coin", {{Op::kScene, S, 200}, {Op::kFlat, S, 10}, {Op::kDepthClear}, {Op::kHud3d, S, 2}, {Op::kFlat, S, 10}, {Op::kHud3d, S, 1}, {Op::kCopy, S, 1, F}}, F, 201);
  Steady("a face", {{Op::kScene, S, 200}, {Op::kFlat, S, 10}, {Op::kHud3d, S, 6, 1}, {Op::kFlat, S, 10}, {Op::kCopy, S, 1, F}}, F, 201);
  // Not those: a second half of the scene behind a flat thing, with or without a clear.
  Steady("the sky last", {{Op::kScene, S, 60}, {Op::kFlat, S, 1}, {Op::kDepthClear}, {Op::kScene, S, 60}, {Op::kFlat, S, 9}, {Op::kCopy, S, 1, F}}, F, 122);
  Steady("few, no clear", {{Op::kScene, S, 200}, {Op::kFlat, S, 1}, {Op::kScene, S, 5}, {Op::kFlat, S, 9}, {Op::kCopy, S, 1, F}}, F, 207);
  Steady("few, the clear long before", {{Op::kDepthClear}, {Op::kScene, S, 200}, {Op::kFlat, S, 1}, {Op::kScene, S, 5}, {Op::kFlat, S, 9}, {Op::kCopy, S, 1, F}}, F, 207);
  Steady("a pass behind the clear", {{Op::kScene, S, 200}, {Op::kFlat, S, 10}, {Op::kCopy, S, 1, TS}, {Op::kDepthClear}, {Op::kPass, S, 1, TS}, {Op::kFlat, S, 2},
                                     {Op::kCopy, S, 1, F}}, F, 212);
  // The hero in a corner, drawn last, in the whole picture's view and with no clear (Beautiful Katamari): over a composite he is part of the HUD.
  Steady("the hero over a composite", {{Op::kScene, S, 200}, {Op::kCopy, S, 1, TS}, {Op::kPass, C, 1, TS}, {Op::kFlat, C, 20}, {Op::kHud3d, C, 9}, {Op::kFlat, C, 3},
                                       {Op::kHud3d, C, 4}, {Op::kCopy, C, 1, F}}, F, 202);
  Steady("... and a last copy", {{Op::kScene, S, 200}, {Op::kCopy, S, 1, TS}, {Op::kPass, C, 1, TS}, {Op::kFlat, C, 20}, {Op::kHud3d, C, 9}, {Op::kCopy, C, 1, TC},
                                 {Op::kPlain, D, 1, TC}, {Op::kCopy, D, 1, F}}, F, 202);
  // ... but a second half of the scene over a copy of its first half is the scene: the 2D begins behind it.
  Steady("the scene goes on over a copy", {{Op::kScene, S, 200}, {Op::kCopy, S, 1, TS}, {Op::kPlain, C, 1, TS}, {Op::kFlat, C, 1}, {Op::kScene, C, 90}, {Op::kFlat, C, 20},
                                           {Op::kCopy, C, 1, F}}, F, 293);
  // A menu whose draws are all tested against the depth, which was cleared behind the scene (Table Tennis): 2D. Not cleared: nobody can tell.
  Steady("a tested menu, the depth cleared", {{Op::kDepthClear}, {Op::kScene, S, 200}, {Op::kCopy, S, 1, TS}, {Op::kDepthClear}, {Op::kPass, C, 1, TS}, {Op::kUnsure, C, 54},
                                              {Op::kDepthClear}, {Op::kUnsure, C, 9}, {Op::kCopy, C, 1, F}}, F, 202);
  Steady("... in the scene's own target", {{Op::kDepthClear}, {Op::kScene, S, 200}, {Op::kDepthClear}, {Op::kUnsure, S, 54}, {Op::kCopy, S, 1, F}}, F, 201);
  {
    Finder f;
    for (int i = 0; i < 5; ++i) {
      const std::string n = "frame " + std::to_string(i);
      Is("a tested menu, the depth as the scene left it, " + n,
         Play(f, {{Op::kDepthClear}, {Op::kScene, S, 200}, {Op::kUnsure, S, 54}, {Op::kCopy, S, 1, F}}, F).verdict == Verdict::kNo2d);
      Is("a parallel view, " + n, Play(f, {{Op::kDepthClear}, {Op::kUnsure, S, 300}, {Op::kFlat, S, 9}, {Op::kCopy, S, 1, F}}, F).verdict == Verdict::kWhole);
    }
  }
  // A map drawn before into a target of its own, put into the HUD.
  Steady("a map", {{Op::kScene, B, 20}, {Op::kFlat, B, 5}, {Op::kCopy, B, 1, MAP}, {Op::kScene, S, 200}, {Op::kFlat, S, 30}, {Op::kCopy, S, 1, F}}, F, 226);
  // Flat things tested against the depth among the scene's draws.
  Steady("sprites", {{Op::kScene, S, 200}, {Op::kUnsure, S, 90}, {Op::kFlat, S, 9}, {Op::kCopy, S, 1, F}}, F, 291);

  {  // No HUD: the picture is the picture.
    Finder f;
    for (int i = 0; i < 9; ++i) {
      const Result r = Play(f, {{Op::kScene, S, 200}, {Op::kCopy, S, 1, TS}, {Op::kPass, C, 1, TS}, {Op::kCopy, C, 1, F}}, F);
      Is("a scene alone", r.verdict == Verdict::kNo2d && r.takes.empty());
    }
    // A pass that reads what nobody noted (a texture of the frame before, drawn by other means) is the scene's.
    const Result r = Play(f, {{Op::kPass, C, 1, 99}, {Op::kCopy, C, 1, F}}, F);
    Is("a picture nobody knows", r.verdict == Verdict::kNo2d);
  }
  {  // A movie (its picture a flat rectangle, bars, a line of text), a menu, a fade to black; then the game, and back.
    Finder f;
    const std::vector<Op> movie = {{Op::kFlat, C, 1}, {Op::kFlat, C, 12}, {Op::kCopy, C, 1, F}};
    const std::vector<Op> movie_drawn = {{Op::kFlat, B, 1}, {Op::kCopy, B, 1, TB}, {Op::kPass, C, 1, TB}, {Op::kFlat, C, 3}, {Op::kCopy, C, 1, F}};
    const std::vector<Op> menu = {{Op::kFlat, C, 80}, {Op::kUnsure, C, 6}, {Op::kCopy, C, 1, F}};
    for (int i = 0; i < 5; ++i) {
      Is("a movie", Play(f, movie, F).verdict == Verdict::kFlat);
      Is("a movie drawn into a target first", Play(f, movie_drawn, F).verdict == Verdict::kFlat);
      Is("a menu", Play(f, menu, F).verdict == Verdict::kFlat);
      Is("black", Play(f, {{Op::kCopy, C, 1, F}}, F).verdict == Verdict::kFlat);
    }
    Is("the game", Play(f, composite, F).verdict == Verdict::kWhole);
    Is("the game, again", Play(f, composite, F).verdict == Verdict::kBare);
    Is("a movie after it", Play(f, movie, F).verdict == Verdict::kFlat);
    Is("the game, its place still known", Play(f, composite, F).verdict == Verdict::kBare);
    // A menu with something three-dimensional in it is not 2D; a parallel view neither, but its 2D is not told from it.
    Is("a menu with a model", Play(f, {{Op::kFlat, C, 20}, {Op::kScene, C, 9}, {Op::kFlat, C, 9}, {Op::kCopy, C, 1, F}}, F).verdict != Verdict::kFlat);
    Is("a parallel view", Play(f, {{Op::kUnsure, C, 400}, {Op::kFlat, C, 9}, {Op::kCopy, C, 1, F}}, F).verdict == Verdict::kWhole);
  }
  {  // A count that changes: fewer turns than expected, none taken, and the next frame's is; more: taken again at each.
    Finder f;
    const auto frame = [](uint32_t flares, uint32_t hud = 30) {
      std::vector<Op> ops;
      for (uint32_t i = 0; i < flares; ++i)
        ops.push_back({Op::kScene, S, 100}), ops.push_back({Op::kFlat, S, 2});
      ops.push_back({Op::kScene, S, 100});
      if (hud)
        ops.push_back({Op::kFlat, S, hud});
      ops.push_back({Op::kCopy, S, 1, F});
      return ops;
    };
    (void)Play(f, frame(2), F);
    Is("three turns", Play(f, frame(2), F).verdict == Verdict::kBare);
    Is("two of them: none", Play(f, frame(1), F).verdict == Verdict::kWhole);
    Is("two: taken", Play(f, frame(1), F).verdict == Verdict::kBare);
    Result r = Play(f, frame(2), F);
    Is("three again: the last taken", r.verdict == Verdict::kBare && r.takes.size() == 2 && r.takes.back() == 305);
    // A flare that comes and goes: from the second frame on, no frame without its picture.
    uint32_t without = 0;
    for (int i = 0; i < 200; ++i)
      without += Play(f, frame(i % 7 ? 2 : 1), F).verdict != Verdict::kBare;
    Is("a flare that comes and goes", without == 0);
    // At most four a frame.
    r = Play(f, frame(9), F);
    Is("no more than four", r.takes.size() == Finder::kMostTakes && r.verdict == Verdict::kWhole);
    for (int i = 0; i < 80; ++i)  // (the three of before are learnt first)
      r = Play(f, frame(9), F);
    Is("ten turns, learnt", r.verdict == Verdict::kBare && r.takes.size() == 1);
  }
  {  // Refused by the renderer (a target it cannot show): never said to be taken.
    Finder f;
    for (int i = 0; i < 5; ++i)
      Is("not taken", Play(f, composite, F, false).verdict == Verdict::kWhole);
  }
  {  // Two views, one above the other, each with its HUD: the turn is the second one's; copied in two parts too.
    const std::vector<Op> split = {{Op::kScene, S, 100}, {Op::kFlat, S, 9}, {Op::kScene, S, 100}, {Op::kFlat, S, 9}, {Op::kCopy, S, 1, F}};
    Steady("two views", split, F, 210);
  }
  {  // Two tiles, each with a few draws that may be a parallel view's: together they are one.
    Finder f;
    Is("two tiles of a parallel view", Play(f, {{Op::kUnsure, S, 20}, {Op::kCopyPart, S, 1, F}, {Op::kUnsure, B, 20}, {Op::kCopyPart, B, 1, F}}, F).verdict ==
                                           Verdict::kWhole);
  }
  {  // Tiles: never taken apart, and once that is known nothing is taken in vain.
    Finder f;
    const std::vector<Op> tiles = {{Op::kScene, S, 100}, {Op::kFlat, S, 9}, {Op::kCopyPart, S, 1, F}, {Op::kFlat, B, 3}, {Op::kCopyPart, B, 1, F}};
    const std::vector<Op> tiles2 = {{Op::kFlat, B, 3}, {Op::kCopyPart, B, 1, F}, {Op::kScene, S, 100}, {Op::kFlat, S, 9}, {Op::kCopyPart, S, 1, F}};
    for (int i = 0; i < 5; ++i) {
      const Result a = Play(f, tiles, F), b = Play(f, tiles2, F);
      Is("tiles", a.verdict == Verdict::kWhole && b.verdict == Verdict::kWhole && a.takes.empty() && b.takes.empty());
    }
    // One part alone is a picture.
    (void)Play(f, {{Op::kScene, S, 100}, {Op::kFlat, S, 9}, {Op::kCopyPart, S, 1, F}}, F);
    Is("one part", Play(f, {{Op::kScene, S, 100}, {Op::kFlat, S, 9}, {Op::kCopyPart, S, 1, F}}, F).verdict == Verdict::kBare);
    (void)Play(f, tiles, F);
    Is("tiles again: nothing taken", Play(f, tiles, F).takes.empty());
  }
  {  // Two front buffers in turn; one shown twice; one shown that nobody noted.
    Finder f;
    (void)Play(f, composite, F);
    std::vector<Op> other = composite;
    other.back().texture = F2;
    Is("the other buffer", Play(f, other, F2).verdict == Verdict::kBare);
    Is("the same again", Play(f, {}, F2).verdict == Verdict::kRepeat);
    Is("and on", Play(f, composite, F).verdict == Verdict::kBare);
    Is("nobody's", Play(f, composite, 77).verdict == Verdict::kWhole);
  }

  {  // A clear of all of a target: what it held is gone, its turns go on counting. Two views of one memory. A scene that goes on.
    Finder f;
    const auto scene = [&](uint64_t t, uint32_t n) {
      for (uint32_t i = 0; i < n; ++i)
        (void)f.Draw(t, Kind::kScene, false, false, nullptr);
    };
    scene(S, 20);
    Is("goes on", f.GoesOn(S) && f.Target(S).run == 21 && !f.GoesOn(B));
    Is("a turn", f.Draw(S, Kind::kFlat, false, false, nullptr).turned && !f.GoesOn(S));
    f.Cleared(S);
    Is("cleared: no scene, no 2D", !HasScene(f.Target(S)) && !EndOf(f.Target(S)).serial);
    Is("flat alone turns nothing", !f.Draw(S, Kind::kFlat, false, false, nullptr).turned);
    scene(S, 20);
    Is("the second turn", f.Draw(S, Kind::kFlat, false, false, nullptr).turned && f.Target(S).turns == 2);
    f.Carried(S, B);
    Is("carried", f.Target(B).scene && EndOf(f.Target(B)).serial == EndOf(f.Target(S)).serial && f.Target(B).turns == 0);
    f.Copied(B, F, true);
    Is("shown through the other view", f.Show(F) == Verdict::kWhole);
    (void)f.Draw(S, Kind::kScene, false, true, nullptr);
    Is("a view of its own is looked at each time", !f.GoesOn(S));
    f.NextFrame();
    Is("not into the next frame", !f.GoesOn(S));
  }

  // What the generator gets.
  Feed feed;
  Step s = feed.Next(Verdict::kBare, false);
  Is("the first", s.chain && s.bare && s.shown && !s.restart);
  s = feed.Next(Verdict::kNo2d, false);
  Is("a scene without 2D goes on", s.bare && s.shown);
  s = feed.Next(Verdict::kWhole, false);
  Is("a whole one: not shown", s.chain && !s.bare && !s.shown);
  s = feed.Next(Verdict::kWhole, false);
  Is("a second whole one: shown", !s.bare && s.shown);
  for (uint32_t i = 1; i < Feed::kGoodFrames; ++i)
    Is("not back at once", !feed.Next(Verdict::kBare, false).bare);
  s = feed.Next(Verdict::kBare, false);
  Is("back: not shown", s.bare && !s.shown);
  Is("back: shown", feed.Next(Verdict::kBare, false).shown);
  s = feed.Next(Verdict::kRepeat, false);
  Is("a repeat touches nothing", !s.chain && !s.shown);
  Is("... nothing", !feed.Next(Verdict::kBare, false).restart);
  s = feed.Next(Verdict::kFlat, false);
  Is("a movie: as it is", !s.chain && !s.shown);
  (void)feed.Next(Verdict::kFlat, false);
  s = feed.Next(Verdict::kBare, false);
  Is("behind it: a start", s.chain && s.bare && s.restart && s.shown);
  Is("one start", !feed.Next(Verdict::kBare, false).restart);
  s = feed.Next(Verdict::kFlat, true);
  Is("a movie with the key: generated", s.chain && !s.bare);
  Is("... and shown", feed.Next(Verdict::kFlat, true).shown);
  Is("nothing known", feed.Next(Verdict::kUnknown, false).chain);

  // The two ways to a place.
  Places p;
  Is("looks", p.notes);
  Is("by the draws", p.Next(false, Verdict::kWhole) == Verdict::kWhole && p.notes);
  for (uint32_t i = 0; i < Places::kCompared; ++i)
    Is("by the composite, compared", p.notes && p.Next(true, Verdict::kWhole) == Verdict::kBare);
  Is("then not looked at", !p.notes && p.Next(true, Verdict::kUnknown) == Verdict::kBare);
  Is("it does not come: as it is", p.Next(false, Verdict::kFlat) == Verdict::kRepeat && p.notes);
  Is("then the draws say", p.Next(false, Verdict::kFlat) == Verdict::kFlat);

  std::printf(g_bad ? "%d wrong\n" : "flat_picture_rule_test: ok\n", g_bad);
  return g_bad != 0;
}
