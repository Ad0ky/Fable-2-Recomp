// Port 2597: from a number of the player's file that is no choice of the row, a press goes to the choice next to it, that way.
// clang++ -std=c++23 -O2 -static tools/tests/game_menu_steps_test.cpp -o t
#include "../../app/src/game_menu_steps.h"

#include <cstdio>
#include <vector>

struct Choice { std::string label, raw; };
static int bad = 0;
static void Check(bool ok, const char* what) { if (!ok) ++bad, std::printf("FAILED: %s\n", what); }

int main() {
  using blur::ChoiceNextTo;
  std::vector<Choice> zone;
  for (int v = 0; v <= 50; ++v) {
    char t[16];
    std::snprintf(t, sizeof(t), "0.%02d", v);
    zone.push_back({"", t});
  }
  Check(ChoiceNextTo(zone, "0.063000", 1) == 7 && ChoiceNextTo(zone, "0.063000", -1) == 6, "between two steps");
  Check(ChoiceNextTo(zone, "0.135", 1) == 14 && ChoiceNextTo(zone, "0.135", -1) == 13, "half way");
  Check(ChoiceNextTo(zone, "0.9", 1) == 50 && ChoiceNextTo(zone, "0.9", -1) == 50, "above the last");
  Check(ChoiceNextTo(zone, "-0.2", 1) == 0 && ChoiceNextTo(zone, "-0.2", -1) == 0, "below the first");
  Check(ChoiceNextTo(zone, "nan", 1) == -1 && ChoiceNextTo(zone, "", 1) == -1 && ChoiceNextTo(zone, "0.2x", 1) == -1 && ChoiceNextTo(zone, "inf", 1) == -1, "no number");
  Check(ChoiceNextTo(std::vector<Choice>{}, "1", 1) == -1, "no choices");
  Check(ChoiceNextTo(std::vector<Choice>{{"", "SMAA"}, {"", "Off"}}, "3", 1) == -1, "words");
  const std::vector<Choice> frames = {{"", "2"}, {"", "4"}, {"", "6"}, {"", "8"}, {"", "12"}, {"", "16"}, {"", "24"}, {"", "32"}};
  for (int v = 1; v <= 40; ++v)
    for (int step : {-1, 1}) {
      const int to = ChoiceNextTo(frames, std::to_string(v), step), n = std::atoi(frames[size_t(to)].raw.c_str());
      if (n == v) { Check(v == (step > 0 ? 32 : 2), "a choice's own value stays only at the end"); continue; }
      if (v > 2 && v < 32) Check(step > 0 ? n > v : n < v, "the other way");
      for (const Choice& c : frames)
        if (const int m = std::atoi(c.raw.c_str()); m != v && v > 2 && v < 32) Check(!(step > 0 ? m > v && m < n : m < v && m > n), "a choice passed over");
    }
  const auto get = [](const char* key) { return std::string(std::string(key) == "banjo_renut_smaa_docked" ? "false" : "true"); };
  Check(blur::AaOfUnsetKey(true, true, get) == "Off" && blur::AaOfUnsetKey(false, true, get) == "SMAA" && blur::AaOfUnsetKey(true, false, get) == "SMAA", "the unset anti-aliasing");
  std::printf("game_menu_steps_test: %s\n", bad ? "FAILED" : "ok");
  return bad != 0;
}
