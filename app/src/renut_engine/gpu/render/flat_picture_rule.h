#pragma once
// Port 2281 (the user, 2026-12-30: "can you make lfsg not effect 2D UI elements or movies", "universally"): where in a frame the 3D picture is
// finished and the 2D over it begins, for frame generation (renut_lsfg_keep_2d), found out by the draws themselves, with no list of a game's
// shaders; and port 2282: whether a frame has a 3D picture at all (a movie, a menu, a loading screen has none).
//
// A draw is of one of three kinds:
//   scene   the clip position's w is another one at each vertex (perspective); or a pass over most of its target that reads a picture the game
//           drew which has something of the scene in it (a composite, bloom, grading); or nothing is known of it.
//   flat    w is the same over the whole draw, or the position is the game's own in pixels: the HUD, a movie's picture, a fade. A small drawn
//           picture put somewhere flat (a map, a face, an item) is flat too.
//   unsure  flat, but tested against the depth: it may be a sprite of the scene's or a HUD whose states nobody set. It changes nothing, unless the
//           depth was cleared behind the frame's last three-dimensional draw: nothing of the scene can hide it then, and it is flat (Table Tennis
//           draws its menus and its score that way). A frame with no three-dimensional draw keeps its unsure ones: a view may be parallel.
// Where a flat draw follows scene draws in one target is a turn; behind the last turn of a frame lies its 2D. That turn is known only when the
// frame is over, so the frame before says which one it is, and the picture without 2D is taken there: just before the flat draw. Should more
// turns come, it is taken again at each; should fewer come, there is none in this frame, and the frame is generated as a whole, as before.
// What a pass or a copy carries from one target into the next goes with it (Note, kept for textures as well): behind a pass whose shader does
// nothing but copy (Beautiful Katamari's last one), the 2D of the picture below goes on; a pass that changes the picture closes what is below.
// A picture put together from parts (tiles) has no one place where its 2D begins: it is generated as a whole.
//
// Three-dimensional things in the HUD (a coin that turns, a face, the hero in a corner): few draws behind the first turn, beside those that made the
// scene, and with the depth cleared before them, or in a view of their own, or over a finished picture of the scene (a pass brought it here with
// all its draws; what comes into that target afterwards is seldom the scene's). They are part of the 2D.
//
// Pure: tools/tests/flat_picture_rule_test.cpp.
#include <algorithm>
#include <cstddef>
#include <cstdint>

namespace renut::gpu::flat_picture {

enum class Kind : uint8_t { kFlat, kUnsure, kScene };

struct Look {
  bool known = false;         // the vertex shader's program says what w is made of
  bool w_varies = false;
  bool screen_space = false;  // the viewport's transform is off: the position is in pixels
  bool depth_test = false;    // the depth test is on and may fail
  bool pass = false;          // it reads a picture the game drew, over most of its target (CoversLikeAPass)
  bool pass_scene = false;    // ... which has something of the scene in it, or of which nothing is known
};
constexpr Kind KindOf(const Look &l) {
  if (!l.screen_space && (!l.known || l.w_varies))
    return Kind::kScene;
  if (l.pass)
    return l.pass_scene ? Kind::kScene : Kind::kFlat;
  return l.depth_test ? Kind::kUnsure : Kind::kFlat;
}

// Whether a flat draw of 'vertices' that reads a drawn picture of w x h is a pass over its target, by the sizes alone: the picture is nearly as large
// as the target; or it has the target's shape and few vertices are drawn (bloom at a half, a quarter, an eighth). A map, a face, a mirror in a
// corner has another shape.
constexpr bool CoversLikeAPass(uint32_t w, uint32_t h, uint32_t target_w, uint32_t target_h, uint32_t vertices) {
  if (!w || !h || !target_w || !target_h)
    return false;
  if (uint64_t(w) * 4 >= uint64_t(target_w) * 3 && uint64_t(h) * 4 >= uint64_t(target_h) * 3)
    return true;
  const uint64_t a = uint64_t(w) * target_h, b = uint64_t(h) * target_w;
  return vertices <= 6 && uint64_t(w) * 16 >= target_w && (a > b ? a - b : b - a) * 24 <= (a > b ? a : b);
}

// Whether something is drawn into a small part of the target ('w' x 'h': the viewport's size).
constexpr bool OwnView(float w, float h, uint32_t target_w, uint32_t target_h) {
  return w > 0.0f && h > 0.0f && double(w) * double(h) * 2.0 < double(target_w) * double(target_h);
}

struct Turn {
  uint64_t target = 0;  // whose
  uint32_t number = 0;  // in the frame, from 1
  uint64_t serial = 0;  // of all turns ever; 0: no turn
};

// What is known of a target's content, and of a texture's that it was copied into.
struct Note {
  uint64_t frame = ~uint64_t(0);
  uint64_t stamp = 0;        // of a texture: the copy that made it (none is another's)
  bool scene = false;        // something of the scene is in it
  bool baked = false;        // 2D of a picture below is in it, gone through a pass that is no plain copy
  bool parts = false;        // of a texture: copied into in parts
  uint32_t cover = 0;        // Cover's (flat_cover_rule.h): which stretch of the 2D is the last in it; its alpha is not the game's then
  uint32_t unsure = 0;       // draws of that kind
  // The scene's draws since the last turn, when any came ('open'): how many, whether a pass was among them, whether all had a view of their own.
  bool open = false, run_pass = false, run_own_view = false, run_cleared = false;
  uint32_t run = 0;
  uint32_t scene_draws = 0, turns = 0;  // of the runs that counted
  uint32_t through = 0;                 // of a picture of the scene that a pass brought here: the draws that made it (0: none did)
  uint32_t below_draws = 0;             // the same of the picture 'below' is of
  uint64_t turned_at = 0, last_scene = 0;  // draws' numbers: the last turn's; the last scene draw's before it
  uint64_t run_last = 0;     // the last scene draw's of this run
  Turn last;                 // in this target
  Turn below;                // in the picture that the last pass copied, when that one ends with 2D
};

// Fewer unsure draws than this and no scene: nothing three-dimensional is in it. (A game whose view is parallel draws hundreds, a menu with
// nobody's states a few.)
constexpr uint32_t kUnsureScene = 24;

inline bool HasScene(const Note &n) { return n.scene || n.unsure >= kUnsureScene; }

// Whether the open run is a part of the scene, not a thing in the HUD.
constexpr bool RunCounts(const Note &n) {
  if (!n.last.serial || n.run_pass)
    return true;
  const uint32_t made = n.scene_draws + n.through;
  return n.run * 8 > made || made < 16 || !(n.run_own_view || n.run_cleared || n.through);
}
// All draws that made the scene in it, as far as they are known.
constexpr uint32_t MadeOf(const Note &n) { return n.scene_draws + n.through + (n.open ? n.run : 0); }

// Where the 2D over a finished picture begins. serial 0: nothing flat lies over its scene.
inline Turn EndOf(const Note &n) {
  if (!n.open || !RunCounts(n))
    return n.last;
  return n.below;
}

enum class Verdict : uint8_t {
  kUnknown,  // nothing was looked for: as without this
  kRepeat,   // the picture shown is the last one again, or one that nobody looked at
  kFlat,     // nothing three-dimensional is in it
  kWhole,    // a scene with 2D over it, and no picture without the 2D
  kBare,     // the picture without the 2D was taken
  kNo2d,     // a scene, nothing flat over it: the picture is that picture
};
inline const char *Name(Verdict v) {
  static constexpr const char *kNames[] = {"not looked at", "the last picture again", "2D only", "3D with 2D over it, not taken apart",
                                           "3D and 2D apart", "3D alone"};
  return kNames[size_t(v)];
}

class Finder {
 public:
  struct Drawn {
    bool turned = false, take = false;  // 'take': the picture as it is now, before this draw, is to be taken
    bool goes_on = false;               // the 2D of the picture that was copied here goes on
  };
  static constexpr uint32_t kMostTakes = 4;    // in a frame
  static constexpr uint32_t kFramesToRise = 30;

  uint64_t frame() const { return frame_; }
  uint64_t order() const { return order_; }
  const Turn &wanted() const { return want_; }

  Note &Target(uint64_t key) { return targets_.At(key, order_); }
  Note *Texture(uint64_t key) { return textures_.Find(key); }

  // Before a draw into the target 'key'. 'under': what the picture a pass reads holds; null: not known. 'copy': the pass changes nothing of it.
  Drawn Draw(uint64_t key, Kind kind, bool pass, bool own_view, const Note *under, bool copy = false) {
    Note &n = Fresh(Target(key));
    ++order_;
    if (kind == Kind::kScene && !pass)
      solid_ = order_, solid_frame_ = frame_;
    if (kind == Kind::kUnsure && solid_frame_ == frame_ && cleared_ >= solid_)
      kind = Kind::kFlat;
    if (kind == Kind::kUnsure) {
      ++n.unsure;
      return {};
    }
    if (kind == Kind::kScene) {
      if (!n.open) {
        n.open = true, n.run = 0, n.run_pass = false, n.run_own_view = true;
        n.run_cleared = cleared_ >= n.turned_at;
      }
      ++n.run;
      n.run_pass |= pass;
      n.run_own_view &= own_view;
      n.scene = true;
      if (pass && under && under->scene)
        n.through = std::max(n.through, MadeOf(*under));
      n.run_last = order_;
      n.below = pass && under && copy ? EndOf(*under) : Turn{};
      n.below_draws = n.below.serial ? under->scene_draws : 0;
      n.baked |= pass && under && !copy && (under->baked || EndOf(*under).serial);
      return {};
    }
    if (!n.open)
      return {};
    const bool counts = RunCounts(n);
    n.open = false;
    if (!counts)
      return {};
    n.turned_at = order_;
    if (n.below.serial) {
      n.last = n.below;
      n.scene_draws = n.below_draws;
      return {.goes_on = true};
    }
    n.scene_draws += n.run;
    n.last_scene = n.run_last;
    n.last = {key, ++n.turns, ++serial_};
    Drawn d;
    d.turned = true;
    d.take = want_.number && want_.target == key && n.turns >= want_.number && takes_ < kMostTakes;
    if (d.take)
      ++takes_, asked_ = n.last.serial;
    return d;
  }
  // Whether the target's last draw was of the scene, not in a view of its own: one more of those needs no Draw() (it changes nothing but the count).
  // Not behind a clear of the depth: a draw that is tested may be flat there.
  bool GoesOn(uint64_t key) {
    if (solid_frame_ != frame_ || cleared_ >= solid_)
      return false;
    Note *const n = targets_.Find(key);
    if (!n || n->frame != frame_ || !n->open || n->run_own_view)
      return false;
    ++n->run;
    n->run_last = ++order_;
    solid_ = order_, solid_frame_ = frame_;
    return true;
  }
  // All of a target's colour was cleared: what it held is gone (its turns are counted on).
  void Cleared(uint64_t key) {
    Note &n = Fresh(Target(key));
    const uint32_t turns = n.turns;
    n = Note{};
    n.frame = frame_, n.turns = turns;
  }
  // The target 'to' gets what 'from' holds (two views of one memory).
  void Carried(uint64_t from, uint64_t to) {
    if (from == to)
      return;
    const Note held = Fresh(Target(from));
    Note &n = Fresh(Target(to));
    const uint32_t turns = n.turns;
    n = held;
    n.turns = turns;
  }
  // The picture asked for last was taken.
  void Taken() { taken_ = asked_; }
  // A depth target was cleared.
  void DepthCleared() { cleared_ = order_; }
  // The target's content copied into a texture. 'whole': all of the texture.
  void Copied(uint64_t key, uint64_t texture, bool whole) {
    const Note &from = Fresh(Target(key));
    Note &to = textures_.At(texture, order_);
    if (whole || to.frame != from.frame) {
      to = from;
    } else {  // (another part of the same picture)
      const uint32_t unsure = to.unsure + from.unsure;
      if (from.scene && !to.scene)
        to = from;
      to.unsure = unsure;
      to.parts = true;
    }
    to.stamp = ++stamps_;
  }
  // The game shows the texture; the next draw is the next frame's.
  Verdict Show(uint64_t texture) {
    const Note *const shown = textures_.Find(texture);
    const Verdict v = Judge(shown);
    shown_ = shown ? *shown : Note{};
    NextFrame();
    return v;
  }
  void NextFrame() { ++frame_, takes_ = 0; }
  // What Show looked at last.
  const Note &shown() const { return shown_; }

 private:
  template <size_t N>
  struct Table {
    uint64_t key[N] = {}, used[N] = {};
    Note note[N];
    Note *Find(uint64_t k) {
      for (size_t i = 0; i < N; ++i)
        if (key[i] == k && used[i])
          return &note[i];
      return nullptr;
    }
    Note &At(uint64_t k, uint64_t now) {
      size_t oldest = 0;
      for (size_t i = 0; i < N; ++i) {
        if (key[i] == k && used[i]) {
          used[i] = now + 1;
          return note[i];
        }
        if (used[i] < used[oldest])
          oldest = i;
      }
      key[oldest] = k, used[oldest] = now + 1;
      return note[oldest] = Note{};
    }
  };
  Note &Fresh(Note &n) {
    if (n.frame != frame_) {
      n = Note{};
      n.frame = frame_;
    }
    return n;
  }
  Verdict Judge(const Note *shown) {
    if (!shown)
      return Verdict::kWhole;  // (drawn in a way that nothing was noted of)
    if (shown->stamp == last_stamp_)
      return Verdict::kRepeat;
    last_stamp_ = shown->stamp;
    if (!HasScene(*shown))
      return Verdict::kFlat;
    if (!shown->scene)
      return Verdict::kWhole;
    if (shown->parts) {
      want_ = {};
      return Verdict::kWhole;
    }
    const Turn end = EndOf(*shown);
    if (!end.serial)
      return shown->baked ? Verdict::kWhole : Verdict::kNo2d;
    Learn(end);
    return end.serial == taken_ ? Verdict::kBare : Verdict::kWhole;
  }
  // The turn that the next frame's picture is taken at: fewer at once, more when it has been more for half a second (a thing that comes and goes
  // would else have no picture taken in the frame it is gone).
  void Learn(const Turn &end) {
    if (end.target != want_.target || end.number < want_.number || !want_.number) {
      want_ = end;
      rising_ = 0;
    } else if (end.number == want_.number) {
      rising_ = 0;
    } else {
      least_ = rising_ ? (end.number < least_ ? end.number : least_) : end.number;
      if (++rising_ >= kFramesToRise)
        want_.number = least_, rising_ = 0;
    }
  }

  Table<16> targets_;
  Table<48> textures_;
  uint64_t frame_ = 1, order_ = 0, serial_ = 0, stamps_ = 0, last_stamp_ = 0;
  uint64_t cleared_ = 0;
  uint64_t solid_ = 0, solid_frame_ = 0;  // the last three-dimensional draw (no pass) of any target, and its frame
  uint64_t asked_ = 0, taken_ = 0;
  uint32_t takes_ = 0;
  Turn want_;
  uint32_t rising_ = 0, least_ = 0;
  Note shown_;
};

// What the generator gets of a frame. Its history has to hold pictures of one sort: between one with the 2D in it and one without lies no
// picture worth showing.
struct Step {
  bool chain = true;      // it gets this frame
  bool bare = false;      // ... without the 2D
  bool shown = true;      // the picture it makes is shown
  bool restart = false;   // what it had before is of long ago
};
class Feed {
 public:
  static constexpr uint32_t kGoodFrames = 8;  // with a picture without 2D, before it goes over to those (again)

  Step Next(Verdict v, bool generate_flat) {
    if (v == Verdict::kRepeat)
      return {false, false, false, false};
    if (v == Verdict::kFlat && !generate_flat) {
      left_ = true;
      return {false, false, false, false};
    }
    Step s;
    s.restart = left_;
    if (left_)
      fed_ = kNothing;
    left_ = false;
    const bool has = v == Verdict::kBare || v == Verdict::kNo2d;
    good_ = has ? good_ + (good_ < kGoodFrames) : 0;
    s.bare = has && (fed_ != kAll || good_ >= kGoodFrames);
    const uint8_t now = s.bare ? kBareOnes : kAll;
    s.shown = fed_ == now || fed_ == kNothing;
    fed_ = now;
    return s;
  }
  void Reset() { *this = Feed{}; }

 private:
  enum : uint8_t { kNothing, kAll, kBareOnes };
  uint8_t fed_ = kNothing;
  uint32_t good_ = 0;
  bool left_ = false;
};

// Which of the two finds the place. The composite's shader, where a game's settings name it and it drew in the last frame (its anti-aliasing and
// scale stand there already); then the draws need not be looked at, but for the first frames, in which the two are compared.
struct Places {
  static constexpr uint32_t kCompared = 120;
  uint32_t composites = 0;  // frames in a row
  bool notes = true;        // the draws of the frame now being made are looked at

  // A frame is over. Its verdict: 'by_composite': the picture was taken behind its composite; 'by_draws': Finder::Show's (with 'notes').
  Verdict Next(bool by_composite, Verdict by_draws) {
    const bool looked = notes;
    composites = by_composite ? composites + (composites < kCompared) : 0;
    notes = composites < kCompared;
    // (The composite did not come and nobody looked at the draws: shown as it is; the next frame's are looked at.)
    return by_composite ? Verdict::kBare : looked ? by_draws : Verdict::kRepeat;
  }
};

}  // namespace renut::gpu::flat_picture
