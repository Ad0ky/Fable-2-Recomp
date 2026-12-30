// Port 2180 (naughty-bear-nx 4680d612): sdk/include/rex/ui/overlay_frames.h, the frames a console overlay counts.
// Build: clang++ -std=c++20 -O2 -static -I sdk/include tools/tests/overlay_frames_test.cpp -o of && ./of (exit 0: all pass)
#include <cstdio>

#include <rex/ui/overlay_frames.h>

static int failures = 0;
static void Check(bool ok, const char* what) {
  if (!ok) { ++failures; std::printf("FAIL: %s\n", what); }
}

int main() {
  constexpr uint64_t f = 19200000;
  uint64_t t = 7 * f;
  rex::ui::OverlayFrames o;
  uint64_t was = 0;
  const auto since = [&] { const uint64_t n = o.Count() - was; was = o.Count(); return n; };
  int beats = 0;
  for (int i = 0; i < 30; ++i, t += f / 30) beats += o.Presented(t, f);
  Check(since() == 30 && beats == 30, "no generator: the game's presents");
  // x2 at 30 real: the game presents, the generator's thread shows two images.
  beats = 0;
  for (int i = 0; i < 60; ++i, t += f / 30) {
    beats += o.Presented(t, f);
    beats += o.Shown(t + f / 200);
    beats += o.Shown(t + f / 60 + f / 200);
  }
  Check(since() == 121 && beats == 121, "x2: 60 a second (and the one present before its first image)");
  // Dynamic, every other real frame left out: what is shown counts, not what the game made.
  for (int i = 0; i < 40; ++i, t += f / 40) {
    o.Presented(t, f);
    if (i & 1) o.Shown(t + f / 400);
    o.Shown(t + f / 80);
  }
  Check(since() == 60, "a real frame left out is no frame");
  // The generator stops: a quarter of a second later the presents count again.
  const uint64_t stopped = t;
  for (int i = 0; i < 60; ++i, t += f / 60) o.Presented(t, f);
  const uint64_t n = since();
  Check(n >= 44 && n <= 47, "the generator stopped: at most a quarter of a second without a count");
  for (int i = 0; i < 60; ++i, t += f / 60) o.Presented(t, f);
  Check(since() == 60 && t > stopped, "then every present");
  // A present stamped before the image (two threads, two clock reads) is the generator's stretch still.
  o.Shown(t + 10);
  Check(!o.Presented(t, f) && since() == 1, "a clock read just before the image's: not counted besides");
  o.Enable(false);
  beats = 0;
  for (int i = 0; i < 30; ++i, t += f / 30) { beats += o.Presented(t, f); beats += o.Shown(t); beats += o.Shown(t); }
  Check(since() == 30 && beats == 30, "the key off: the game's presents alone");
  o.Enable(true);
  Check(o.Shown(0) && !o.Presented(1, f), "a clock at 0 is a clock");
  if (failures) return 1;
  std::printf("overlay_frames: all pass\n");
  return 0;
}
