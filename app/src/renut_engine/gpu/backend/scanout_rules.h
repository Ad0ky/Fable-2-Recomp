/**
 * @file    gpu/backend/scanout_rules.h
 * @brief   Ports 1064 and 1065 (clos2-nx, jetstrike94, its 57a2c75c4, 052a5b044 and 756bb5462; the first also tw2de_nx's finding;
 *          2026-12-26): which gamma ramp the scan-out takes and the shape the frame is shown in (backend/present.cpp). Checked by
 *          tools/tests/scanout_rules_test.cpp. Port 2250 (sonic-free-riders-nx, 2026-12-30): the shape by the console's scaler.
 */
#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace renut::gpu {

// Port 1064: the menu's Brightness row (ssasr_brightness) puts an exponent on the gamma ramp the game loads. Without that ramp
// (banjo_renut_game_gamma off, the default, or a game that never loads one) the row did nothing. It now goes on a straight ramp
// there; at step 0 there is no ramp at all, the picture as before.
enum class ScanOutRamp : uint8_t { None, Game, Straight };
constexpr ScanOutRamp ScanOutRampFor(bool game_gamma_on, uint32_t game_ramp_version, int step) {
  if (game_gamma_on && game_ramp_version != 0)
    return ScanOutRamp::Game;
  return step != 0 ? ScanOutRamp::Straight : ScanOutRamp::None;
}
// The straight ramp's version: the game's ramps count up from 1, the step's bits start at 24 (PrepareGameGammaLocked).
constexpr uint32_t kStraightRampVersion = 1u << 23;
// A ramp entry (of 1023) at a brightness step: an exponent of 1 - 0.1 x step; 0 and 1023 stay.
inline uint16_t BrightnessEntry(uint16_t entry, int step) {
  const double exponent = 1.0 - 0.1 * step;
  return uint16_t(std::lround(1023.0 * std::pow(std::min(double(entry), 1023.0) / 1023.0, exponent)));
}

// Port 1065 (renut_present_16_9): the 360's video scaler stretches the front buffer over the screen whatever its size in pixels;
// a 1024x720 one is a 16:9 picture. True: fitted as 16:9 instead of by its size. Not a diagnostic view of one texture, and not an
// output of exactly the frame's size (the captures), which gets the frame texel by texel.
constexpr bool FrameShownWide(bool key_on, bool diagnostic_view, uint32_t src_w, uint32_t src_h, uint32_t out_w, uint32_t out_h) {
  return key_on && !diagnostic_view && src_w != 0 && src_h != 0 && !(out_w == src_w && out_h == src_h);
}
// Whether a frame's size in pixels is 16:9 (within a pixel each way: a scaled size is rounded): the key changes nothing for it.
constexpr bool FrameSizeIsWide(uint32_t w, uint32_t h) {
  const uint64_t a = uint64_t(w) * 9, b = uint64_t(h) * 16;
  return (a > b ? a - b : b - a) <= 16;
}

// Port 2250 (sonic-free-riders-nx, boraeskicioglu, 2026-12-30: its races' 880x720 frame, which it took for 16:9 by a range of
// shapes): the frame's place on the screen as the console's Direct3D gives it to the video scaler. Read from that code (the 2.0.5632
// library's Swap): the front buffer goes into ScaledOutputWidth x ScaledOutputHeight of the D3DVIDEO_SCALER_PARAMETERS (Swap's, or
// the device's copy of the presentation parameters'), in the middle of the screen; a width that is not given is the screen's, and on
// a widescreen display so is a height. The front buffer's own size in pixels has no say, so a game may render 1024x720 or 880x720
// for a 16:9 screen, and one that wants bars gives the size.
struct ScreenBox {  // the picture's size and the screen's, in the display mode's pixels; screen_w 0: not known, the shape by the frame's size
  uint16_t w = 0, h = 0, screen_w = 0, screen_h = 0;
  constexpr bool Whole() const { return w == screen_w && h == screen_h; }
};
static_assert(sizeof(ScreenBox) == 8);
// A size word that cannot be one (under 64 pixels, over the screen: a field read at another library's offset) counts as not given.
constexpr ScreenBox ScalerBox(uint32_t scaled_w, uint32_t scaled_h, uint32_t screen_w, uint32_t screen_h) {
  if (screen_w < 64 || screen_h < 64 || screen_w > 0xFFFF || screen_h > 0xFFFF)
    return {};
  const auto side = [](uint32_t given, uint32_t screen) { return uint16_t(given >= 64 && given <= screen ? given : screen); };
  return {side(scaled_w, screen_w), side(scaled_h, screen_h), uint16_t(screen_w), uint16_t(screen_h)};
}
// The scaler's source rect (x1, y1, x2, y2; all 0: the whole buffer) leaves nothing of a w x h front buffer out.
constexpr bool SourceIsWhole(const uint32_t (&rect)[4], uint32_t w, uint32_t h) {
  return (rect[0] | rect[1] | rect[2] | rect[3]) == 0 || (rect[0] == 0 && rect[1] == 0 && rect[2] == w && rect[3] == h);
}
// Whether w x h has the shape of a x b, within a pixel each way (as FrameSizeIsWide: a scaled size is rounded).
constexpr bool SameShape(uint32_t w, uint32_t h, uint32_t a, uint32_t b) {
  const uint64_t p = uint64_t(w) * b, q = uint64_t(h) * a;
  return (p > q ? p - q : q - p) <= std::max(a, b);
}
// renut_present_scaler: 0 the shape by the frame's size, 1 the box, but a 4:3 frame without a size of its own (640x480) keeps its
// shape, 2 the box always (the console). As above not a diagnostic view, not a capture of the frame's own size; a frame of the
// screen's shape is left alone (nothing changes for it but a border some games ask for, for a television's edges).
constexpr bool FrameShownInBox(int mode, const ScreenBox &box, bool diagnostic_view, uint32_t src_w, uint32_t src_h, uint32_t out_w,
                               uint32_t out_h) {
  return mode > 0 && box.screen_w != 0 && !SameShape(src_w, src_h, box.screen_w, box.screen_h) &&
         FrameShownWide(true, diagnostic_view, src_w, src_h, out_w, out_h) &&
         (mode > 1 || !box.Whole() || !SameShape(src_w, src_h, 4, 3));
}
// A box that is not the whole screen, in the output: its share of the largest picture of the screen's shape, in the middle.
struct OutputRect {
  float x = 0, y = 0, w = 0, h = 0;
};
constexpr OutputRect BoxInOutput(const ScreenBox &box, uint32_t out_w, uint32_t out_h) {
  const bool wide = uint64_t(out_w) * box.screen_h > uint64_t(out_h) * box.screen_w;  // bars at the sides
  const float w = wide ? float(out_h) * float(box.w) / float(box.screen_h) : float(out_w) * float(box.w) / float(box.screen_w);
  const float h = wide ? float(out_h) * float(box.h) / float(box.screen_h) : float(out_w) * float(box.h) / float(box.screen_w);
  return {(float(out_w) - w) * 0.5f, (float(out_h) - h) * 0.5f, w, h};
}

}  // namespace renut::gpu
