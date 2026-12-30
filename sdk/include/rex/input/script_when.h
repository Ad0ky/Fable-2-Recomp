/**
 * When an entry of input_script presses its button (port 2172, from Sonic Unleashed's port, the user's own: its SwitchInputScript). Entries
 * counted seconds only, so a run at another speed (the memory predictor's recorder at a tenth of it, an emulator) needed its presses timed
 * anew. An entry may count the game's frames (its Swaps) now, and may press again and again:
 *
 *   30:A             at 30 s (as before)
 *   900f:A           at the game's 900th frame, held 8 frames; '@20' behind the name: 20 frames
 *   20-60/2:A        from 20 s to 60 s, every 2 s
 *   900-3000f/60:A   from frame 900 to frame 3000, every 60 frames
 *
 * Tested by tools/tests/script_when_test.cpp.
 */
#pragma once

#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <string>
#include <utility>
#include <vector>

namespace rex::input {

struct ScriptWhen {
  double at = 0.0;
  double until = 0.0;   // of a repeated press: none begins at or behind it
  double period = 0.0;  // 0: one press
  bool frames = false;  // the three above and the hold count the game's frames, not seconds
};
inline constexpr double kScriptHoldSeconds = 0.2, kScriptHoldFrames = 8.0;

// "20", "900f", "20-60/2", "900-3000f/60". A repeat that says nothing usable (no end, an end before the start, no period) is one press.
inline ScriptWhen ParseScriptWhen(const std::string& text) {
  ScriptWhen when;
  const char* p = text.c_str();
  char* end = nullptr;
  const auto number = [&](double& out) {
    const double v = std::strtod(p, &end);
    if (end == p || !std::isfinite(v) || v < 0.0) return false;
    out = v;
    p = end;
    if (*p == 'f' || *p == 'F') when.frames = true, ++p;
    return true;
  };
  if (!number(when.at) || *p != '-') return when;
  ++p;
  double until = 0.0, period = 0.0;
  if (!number(until) || *p != '/') return when;
  ++p;
  if (!number(period) || period <= 0.0 || until <= when.at) return when;
  when.until = until;
  when.period = period;
  return when;
}

// Is the press held now? 'hold' counts what the entry counts. 'started' is the entry's own (-1: not yet): one press begins at the first look at
// or behind its time, so a game that looks late (a stalled emulator) gets it late and not never (sa2-nx's, by banjo-nx; port 2174).
inline bool ScriptHeld(const ScriptWhen& when, double hold, double seconds, double frames, double& started) {
  const double now = when.frames ? frames : seconds;
  if (now < when.at) return false;
  if (when.period <= 0.0) {
    if (started < 0.0) started = now;
    return now < started + hold;
  }
  const double since = now - when.at;
  const double begun = std::floor(since / when.period) * when.period;  // the last press's start
  return when.at + begun < when.until && since - begun < hold;
}

// 'LS0.5/-1' or 'RS/0.3/2': a stick tilted x and y of its way (-1 to 1, up positive), and how long; false: no such name (port 2174, banjo-nx).
struct ScriptTilt {
  int axis = 0;  // 0 the left stick, 2 the right
  int16_t x = 0, y = 0;
  double hold = 0.0;
};
inline bool ParseScriptTilt(const std::string& name, double hold, ScriptTilt& out) {
  if (name.size() < 3 || name[1] != 'S' || (name[0] != 'L' && name[0] != 'R') || name.find('/') == std::string::npos) return false;
  double v[3] = {0.0, 0.0, hold};
  size_t p = 2;
  for (double& part : v) {
    const size_t q = name.find('/', p);
    const std::string text = name.substr(p, q == std::string::npos ? std::string::npos : q - p);
    if (!text.empty()) {
      const double got = std::strtod(text.c_str(), nullptr);
      if (std::isfinite(got)) part = got;
    }
    if (q == std::string::npos) break;
    p = q + 1;
  }
  const auto way = [](double f) { return int16_t(std::fmax(-1.0, std::fmin(1.0, f)) * 32767.0); };
  out = {name[0] == 'L' ? 0 : 2, way(v[0]), way(v[1]), std::fmax(0.0, v[2])};
  return true;
}

// The script's clock with its wait items ('90:W4000', port 2174, banjo-nx): it stands at 90 s until the renderer's frames have had 4,000 draws or
// more for three seconds; what comes later keeps its distance. A load takes seconds on a console and minutes in an emulator.
class ScriptClock {
 public:
  static constexpr double kSettledSeconds = 3.0;
  void AddWait(double at, uint32_t draws) {  // before the first look, in any order
    size_t i = waits_.size();
    waits_.push_back({at, draws});
    for (; i > 0 && waits_[i - 1].at > at; --i) std::swap(waits_[i - 1], waits_[i]);
  }
  bool Waits() const { return !waits_.empty(); }
  // The script's seconds at 'raw' seconds on the wall. 'held' (when given) is set at a wait's first look (1) and at its end (2).
  double Seconds(double raw, uint32_t frame_draws, int* held = nullptr) {
    const double t = raw - shift_;
    if (next_ >= waits_.size() || t < waits_[next_].at) return t;
    if (!said_ && held) *held = 1;
    said_ = true;
    good_since_ = frame_draws < waits_[next_].draws ? -1.0 : good_since_ < 0.0 ? raw : good_since_;
    const double at = waits_[next_].at;
    shift_ = raw - at;
    if (good_since_ >= 0.0 && raw - good_since_ >= kSettledSeconds) {
      if (held) *held = 2;
      ++next_, good_since_ = -1.0, said_ = false;
    }
    return at;
  }
  double Shift() const { return shift_; }

 private:
  struct Wait {
    double at;
    uint32_t draws;
  };
  std::vector<Wait> waits_;
  double shift_ = 0.0, good_since_ = -1.0;
  size_t next_ = 0;
  bool said_ = false;
};

}  // namespace rex::input
