// Port 2597 (nfsmw-nx, StevensND, 2026-12-30): what a row of the game menu makes of a value the player's file has and the row does not.
// Tested by tools/tests/game_menu_steps_test.cpp.
#pragma once

#include <cmath>
#include <cstdlib>
#include <string>

namespace blur {

// The choice next to a number of the file's own (0.063 of 0.06, 0.07, ...) that way; -1: 'own' or a choice is no number. The choices go up.
// (The row went to its default, however far: a dead zone of 13.5 % was 0 % after one press. The peer takes the nearest, which may lie the other way.)
template <class Choices>
int ChoiceNextTo(const Choices& choices, const std::string& own, int step) {
  const auto number = [](const std::string& text, double& v) {
    char* end = nullptr;
    v = std::strtod(text.c_str(), &end);
    return end != text.c_str() && *end == 0 && std::isfinite(v);
  };
  double v = 0;
  if (choices.empty() || !number(own, v))
    return -1;
  int below = 0, above = int(choices.size()) - 1;
  for (int i = 0; i < int(choices.size()); ++i) {
    double c = 0;
    if (!number(choices[size_t(i)].raw, c))
      return -1;
    if (c < v)
      below = i;
    if (c > v && i < above)
      above = i;
  }
  return step > 0 ? above : below;
}

// The console mode's anti-aliasing where its key was never set: SMAA's keys decide (AaModeNow, banjo_renut_tuning.cpp).
template <class Get>
std::string AaOfUnsetKey(bool docked, bool smaa_per_mode, Get get) {
  const char* const key = !smaa_per_mode ? "banjo_renut_smaa" : docked ? "banjo_renut_smaa_docked" : "banjo_renut_smaa_handheld";
  return get(key) == "true" ? "SMAA" : "Off";
}

}  // namespace blur
