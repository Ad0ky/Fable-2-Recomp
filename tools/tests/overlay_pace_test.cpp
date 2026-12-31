// Port 2331 (LP3-nx, ramonDias07): sdk/include/rex/ui/overlay_pace.h, how often an overlay that only shows is built.
//   clang++ -std=c++20 -O1 -static -Isdk/include -o overlay_pace_test tools/tests/overlay_pace_test.cpp && ./overlay_pace_test
#include <cstdio>

#include <rex/ui/overlay_pace.h>

static int g_bad = 0;
static void Check(bool ok, const char* what) {
  if (!ok) ++g_bad, std::printf("overlay_pace_test: %s\n", what);
}

int main() {
  using rex::ui::AddShown;
  using rex::ui::OverlayPace;
  const uint64_t fps = AddShown(0, 0x1000), both = AddShown(fps, 0x2000);
  Check(fps != both && AddShown(AddShown(0, 0x2000), 0x1000) != both && AddShown(0, 0x2000) != fps, "the dialogs are told apart");
  {  // a second of ticks of 16 ms with the counter alone
    OverlayPace p;
    int frames = 0, last = -1, longest = 0, pairs = 0;
    bool before = false;
    for (int t = 0; t < 1000; t += 16) {
      const bool now = p.Frame(fps, true, false, t, 100);
      if (t < 4 * 16) Check(now, "the first four ticks each build one");
      if (now) {
        ++frames;
        if (last >= 0 && t - last > longest) longest = t - last;
        last = t;
        pairs += before && t > 64;
      }
      before = now;
    }
    Check(frames >= 18 && frames <= 24, "about twenty frames a second, not sixty-two");
    Check(longest <= 112, "never longer than the pace and a tick without one");
    Check(pairs >= 8, "two in a row each time");
  }
  {  // another dialog, another font or size, and a dialog that takes input
    OverlayPace p;
    for (int i = 0; i < 4; ++i) p.Frame(fps, true, false, i, 100);
    Check(!p.Frame(fps, true, false, 5, 100), "after them none");
    Check(p.Frame(both, true, false, 6, 100), "another dialog: at once");
    for (int i = 0; i < 3; ++i) p.Frame(both, true, false, 7, 100);
    Check(!p.Frame(both, true, false, 8, 100), "then none");
    Check(p.Frame(both, true, true, 9, 100), "another size or font: at once");
    for (int i = 0; i < 20; ++i) Check(p.Frame(both, false, false, 10 + i, 100), "a menu is built at every tick");
    Check(p.Frame(both, true, false, 30, 100), "and its end is shown at once");
    for (int i = 0; i < 3; ++i) p.Frame(both, true, false, 31, 100);
    Check(!p.Frame(both, true, false, 32, 100), "then none again");
    p.Hidden();
    Check(p.Frame(both, true, false, 33, 100), "hidden and shown again: at once");
  }
  {  // off, and a clock that went back
    OverlayPace p;
    for (int i = 0; i < 50; ++i) Check(p.Frame(fps, true, false, i, 0), "0: every tick, as before");
    for (int i = 0; i < 4; ++i) p.Frame(fps, true, false, 5000, 100);
    Check(!p.Frame(fps, true, false, 5001, 100), "none within the pace");
    Check(p.Frame(fps, true, false, 10, 100), "a clock that went back does not stop it");
  }
  std::printf("overlay_pace_test: %s\n", g_bad ? "FAILED" : "ok");
  return g_bad != 0;
}
