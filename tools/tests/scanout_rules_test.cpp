// Ports 1064, 1065 and 2250: the scan-out's ramp and shape (backend/scanout_rules.h).
//   clang++ -std=c++20 -O2 -I app/src tools/tests/scanout_rules_test.cpp -o t && ./t
#include "renut_engine/gpu/backend/scanout_rules.h"

#include <cstdio>

using namespace renut::gpu;

// Port 2250 (tools/tests/scanout_rules_test.py builds this against the header with mistakes planted in it)
static bool RectIs(const OutputRect &r, float x, float y, float w, float h) {
  const auto near = [](float a, float b) { return std::fabs(a - b) < 0.01f; };
  return near(r.x, x) && near(r.y, y) && near(r.w, w) && near(r.h, h);
}

int main() {
  int bad = 0;
  const auto expect = [&](bool ok, const char *what) {
    if (!ok) {
      std::printf("FAIL: %s\n", what);
      ++bad;
    }
  };
  for (int step = -5; step <= 3; ++step) {
    expect(ScanOutRampFor(true, 7, step) == ScanOutRamp::Game, "the game's ramp, as before, at every step");
    const ScanOutRamp none = step ? ScanOutRamp::Straight : ScanOutRamp::None;
    expect(ScanOutRampFor(false, 0, step) == none && ScanOutRampFor(false, 7, step) == none, "the key off: straight, none at 0");
    expect(ScanOutRampFor(true, 0, step) == none, "a game that loaded no ramp: the same");
    uint16_t last = 0;
    for (uint32_t i = 0; i < 1024; ++i) {
      const uint16_t e = BrightnessEntry(uint16_t(i), step);
      expect(e <= 1023 && e >= last, "a ramp that never goes down");
      expect(step != 0 || e == i, "step 0 is the entry itself");
      expect(step <= 0 || e >= i, "up is brighter");
      expect(step >= 0 || e <= i, "down is darker");
      last = e;
    }
    expect(BrightnessEntry(0, step) == 0 && BrightnessEntry(1023, step) == 1023 && BrightnessEntry(2000, step) == 1023,
           "black and white stay, an entry past the end is white");
  }
  // a straight ramp at step 0 would be the 8-bit value itself (present_ps.hlsl's index, the texel's level): why 'none' is exact
  for (uint32_t n = 0; n < 256; ++n) {
    const uint32_t v = (n * 2046u + 255u) / 510u;
    expect((v * 510u + 1023u) / 2046u == n, "a straight ramp gives every 8-bit value back");
  }
  expect((kStraightRampVersion & 0xFF000000u) == 0 && kStraightRampVersion > 0x7FFFFFu, "clear of the step's bits");

  expect(!FrameShownWide(false, false, 1024, 720, 1280, 720), "the key off: by the frame's size");
  expect(FrameShownWide(true, false, 1024, 720, 1280, 720) && FrameShownWide(true, false, 1024, 720, 1920, 1080), "wide");
  expect(!FrameShownWide(true, true, 1024, 720, 1280, 720), "not a diagnostic view");
  expect(!FrameShownWide(true, false, 1024, 720, 1024, 720), "not a capture of the frame's own size");
  expect(!FrameShownWide(true, false, 0, 0, 1280, 720), "no frame");
  for (uint32_t h = 360; h <= 1080; h += 9)
    expect(FrameSizeIsWide(h * 16 / 9, h), "every scale of 1280x720");
  expect(!FrameSizeIsWide(1024, 720) && !FrameSizeIsWide(960, 720) && !FrameSizeIsWide(1152, 720) && !FrameSizeIsWide(640, 480) &&
             !FrameSizeIsWide(1280, 800), "the others");

  // port 2250: the console's scaler
  const auto Box = [](uint32_t w, uint32_t h) { return ScalerBox(w, h, 1280, 720); };
  const auto &InBox = FrameShownInBox;
  const auto is = [](const ScreenBox &b, uint32_t w, uint32_t h) { return b.w == w && b.h == h && b.screen_w == 1280 && b.screen_h == 720; };
  expect(is(Box(0, 0), 1280, 720) && Box(0, 0).Whole(), "no size given: the whole screen");
  expect(is(Box(960, 720), 960, 720) && !Box(960, 720).Whole(), "the size the game gives");
  expect(is(Box(960, 0), 960, 720) && is(Box(0, 540), 1280, 540), "one of the two: the other is the screen's");
  expect(is(Box(1920, 1080), 1280, 720) && is(Box(0x82001920, 7), 1280, 720), "words that cannot be a size");
  expect(ScalerBox(960, 720, 0, 0).screen_w == 0 && ScalerBox(0, 0, 1280, 0).screen_w == 0 && ScalerBox(0, 0, 70000, 720).screen_w == 0, "no display known");
  const uint32_t none[4] = {}, all[4] = {0, 0, 1024, 720}, part[4] = {0, 0, 1024, 576}, off[4] = {16, 0, 1024, 720};
  expect(SourceIsWhole(none, 1024, 720) && SourceIsWhole(all, 1024, 720), "the whole buffer");
  expect(!SourceIsWhole(part, 1024, 720) && !SourceIsWhole(off, 1024, 720), "a part of it");
  expect(SameShape(960, 720, 4, 3) && SameShape(641, 480, 4, 3) && !SameShape(880, 720, 4, 3) && !SameShape(1024, 720, 4, 3), "4:3");
  for (uint32_t h = 360; h <= 1080; ++h)
    expect(SameShape((h * 16 + 4) / 9, h, 1280, 720) && FrameSizeIsWide((h * 16 + 4) / 9, h), "a scaled 16:9 frame, rounded");
  const ScreenBox whole = Box(0, 0), pillar = Box(960, 720);
  for (int mode = 0; mode <= 2; ++mode) {
    for (const auto &s : {std::pair{880u, 720u}, {1024u, 720u}, {1152u, 720u}, {1280u, 800u}, {512u, 720u}})
      expect(InBox(mode, whole, false, s.first, s.second, 1920, 1080) == (mode > 0), "over the screen, whatever its size in pixels");
    expect(!InBox(mode, whole, false, 1280, 720, 1920, 1080) && !InBox(mode, pillar, false, 1088, 612, 1280, 720), "16:9 frames as before");
    expect(InBox(mode, whole, false, 640, 480, 1280, 720) == (mode == 2), "640x480 with no size of its own");
    expect(InBox(mode, pillar, false, 640, 480, 1280, 720) == (mode > 0), "640x480 with one");
    expect(!InBox(mode, ScreenBox{}, false, 880, 720, 1280, 720), "no box: by its size");
    expect(!InBox(mode, whole, true, 880, 720, 1280, 720), "not a diagnostic view");
    expect(!InBox(mode, whole, false, 880, 720, 880, 720), "not a capture of the frame's own size");
    expect(!InBox(mode, whole, false, 0, 0, 1280, 720), "no frame");
  }
  expect(RectIs(BoxInOutput(pillar, 1280, 720), 160, 0, 960, 720) && RectIs(BoxInOutput(pillar, 1920, 1080), 240, 0, 1440, 1080), "4:3, bars");
  expect(RectIs(BoxInOutput(Box(1280, 540), 1920, 1080), 0, 135, 1920, 810), "a wide film");
  expect(RectIs(BoxInOutput(Box(1152, 648), 1280, 720), 64, 36, 1152, 648), "a border all round");
  expect(RectIs(BoxInOutput(pillar, 1280, 800), 160, 40, 960, 720), "a window that is higher");
  expect(RectIs(BoxInOutput(pillar, 1720, 720), 380, 0, 960, 720), "a window that is wider");
  std::printf(bad ? "FAILED: %d\n" : "ALL OK\n", bad);
  return bad != 0;
}
