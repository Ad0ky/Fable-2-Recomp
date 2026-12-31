// Port 2331 (after LP3-nx, ramonDias07, 2026-12-30: "the UI thread built a whole ImGui frame 60 times a second for as long as any dialog wanted
// one: all session with the fps counter on"; its answer was 33 ms for every dialog, the menu too). Here only for a frame of dialogs that
// show and take no input (ImGuiDialog::OnlyShows: the FPS counter): two frames one after the other (ImGui fits a window to its text one frame
// late), then none until the pace is over; the last one stays on screen. The dialogs shown changed, another size or another font: at once.
// Checked by tools/tests/overlay_pace_test.cpp.
#pragma once

#include <cstdint>

namespace rex::ui {

class OverlayPace {
 public:
  static constexpr int kPair = 2, kAfterChange = 4;  // frames in a row

  // Whether to build a frame now. 'shown': the dialogs that want one, as one number; only_show: every one of them only shows.
  bool Frame(uint64_t shown, bool only_show, bool fresh, int64_t now_ms, int64_t every_ms) {
    if (!only_show || every_ms <= 0) {
      left_ = 0;
      known_ = false;  // the next one that only shows begins anew
      return true;
    }
    if (!known_ || shown != shown_ || fresh) {
      known_ = true;
      shown_ = shown;
      return Begin(now_ms, kAfterChange);
    }
    if (left_ > 0) {
      --left_;
      return true;
    }
    if (now_ms < since_ || now_ms - since_ >= every_ms) return Begin(now_ms, kPair);
    return false;
  }
  void Hidden() { known_ = false; }  // nothing shown: the next frame is at once

 private:
  bool Begin(int64_t now_ms, int frames) {
    since_ = now_ms;
    left_ = frames - 1;
    return true;
  }

  uint64_t shown_ = 0;
  int64_t since_ = 0;  // when the frames in a row began
  int left_ = 0;       // of them, still to come
  bool known_ = false;
};

// The dialogs that want a frame as one number, in their order.
constexpr uint64_t AddShown(uint64_t shown, uint64_t dialog) { return (shown ^ dialog) * 0x9E3779B97F4A7C15ull + 1; }

}  // namespace rex::ui
