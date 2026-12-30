// tools/tests/script_when_test.cpp: ports 2172 and 2174, rex/input/script_when.h: entries of input_script by seconds and by frames, once and
// repeated, looked at late, the tilted sticks and the clock with its waits.
//   clang++ -std=c++20 -O2 -static -Isdk/include tools/tests/script_when_test.cpp -o t.exe && t.exe
#include <cstdio>

#include "rex/input/script_when.h"

using rex::input::ParseScriptTilt;
using rex::input::ParseScriptWhen;
using rex::input::ScriptClock;
using rex::input::ScriptHeld;
using rex::input::ScriptTilt;
using rex::input::ScriptWhen;
int bad = 0;
void Is(const char* text, double at, double until, double period, bool frames) {
  const ScriptWhen w = ParseScriptWhen(text);
  if (w.at != at || w.until != until || w.period != period || w.frames != frames)
    ++bad, std::printf("BAD %s: %g %g %g %d\n", text, w.at, w.until, w.period, w.frames);
}
void Held(const char* text, double hold, double s, double f, bool want) {  // looked at often: the press began at its time
  const ScriptWhen when = ParseScriptWhen(text);
  double started = (when.frames ? f : s) >= when.at ? when.at : -1.0;
  if (ScriptHeld(when, hold, s, f, started) != want) ++bad, std::printf("BAD %s at %g s, frame %g: not %d\n", text, s, f, want);
}
int main() {
  Is("30", 30, 0, 0, false);
  Is("30.5", 30.5, 0, 0, false);
  Is("900f", 900, 0, 0, true);
  Is("20-60/2", 20, 60, 2, false);
  Is("900-3000f/60", 900, 3000, 60, true);
  Is("900f-3000f/60f", 900, 3000, 60, true);
  // nothing usable behind the start: one press
  Is("20-", 20, 0, 0, false);
  Is("20-60", 20, 0, 0, false);
  Is("20-60/", 20, 0, 0, false);
  Is("20-60/0", 20, 0, 0, false);
  Is("20-10/2", 20, 0, 0, false);
  Is("20-60/-2", 20, 0, 0, false);
  Is("", 0, 0, 0, false);
  Is("x", 0, 0, 0, false);
  Is("nan", 0, 0, 0, false);
  // seconds, as they always were: held from 'at' (with it) to at + hold (without it)
  Held("30", 0.2, 29.99, 0, false);
  Held("30", 0.2, 30.0, 0, true);
  Held("30", 0.2, 30.19, 0, true);
  Held("30", 0.2, 30.2001, 0, false);
  // frames do not look at the seconds, and the other way round
  Held("900f", 8, 1e6, 899, false);
  Held("900f", 8, 0, 900, true);
  Held("900f", 8, 0, 907, true);
  Held("900f", 8, 0, 908, false);
  Held("30", 0.2, 0, 30, false);
  // repeated: every period, up to the end
  int presses = 0, held = 0;
  bool was = false;
  double none = -1.0;
  for (int f = 0; f < 4000; ++f) {
    const bool now = ScriptHeld(ParseScriptWhen("900-3000f/60"), 8, 0, f, none);
    presses += now && !was, held += now, was = now;
    if (now && (f < 900 || f >= 3000)) ++bad, std::printf("BAD held at frame %d\n", f);
  }
  if (presses != 35 || held != 35 * 8) ++bad, std::printf("BAD %d presses, %d frames held\n", presses, held);
  // a press begun just before the end is held its whole time
  Held("0-61f/60", 8, 0, 67, true);
  Held("0-60f/60", 8, 0, 61, false);
  // a game that looks late: the press comes late, whole, and once
  double started = -1.0;
  const ScriptWhen at30 = ParseScriptWhen("30");
  const double looks[] = {29.0, 31.0, 31.1, 31.19, 31.3, 40.0};
  const bool want[] = {false, true, true, true, false, false};
  for (int i = 0; i < 6; ++i)
    if (ScriptHeld(at30, 0.2, looks[i], 0, started) != want[i]) ++bad, std::printf("BAD a late look at %g s\n", looks[i]);
  // tilts
  const auto tilt = [](const char* name, bool good, int axis, int x, int y, double hold) {
    ScriptTilt t;
    const bool got = ParseScriptTilt(name, 0.2, t);
    if (got != good || (good && (t.axis != axis || t.x != x || t.y != y || t.hold != hold))) ++bad, std::printf("BAD tilt %s: %d %d %d %d %g\n", name, got, t.axis, t.x, t.y, t.hold);
  };
  tilt("LS0.5/-1", true, 0, 16383, -32767, 0.2);
  tilt("RS/0.25/2.5", true, 2, 0, 8191, 2.5);
  tilt("LS7/-9/1", true, 0, 32767, -32767, 1.0);
  tilt("LS1/0/-3", true, 0, 32767, 0, 0.0);
  tilt("LS", false, 0, 0, 0, 0);
  tilt("LSUP", false, 0, 0, 0, 0);
  tilt("A", false, 0, 0, 0, 0);
  tilt("XS1/1", false, 0, 0, 0, 0);
  // the clock: it stands at 10 s from the wall's 10 s on, until frames of 4,000 draws have come for 3 s without a break; then on from there
  ScriptClock clock;
  clock.AddWait(20.0, 100);
  clock.AddWait(10.0, 4000);  // (any order)
  int said = 0, ended = 0;
  double last = 0.0;
  for (double raw = 0.0; raw < 60.0; raw += 0.125) {
    const uint32_t draws = raw < 14.0 ? 10 : raw < 15.0 ? 5000 : raw < 16.0 ? 10 : 5000;  // a break at 15 s
    int held = 0;
    const double t = clock.Seconds(raw, draws, &held);
    said += held == 1, ended += held == 2;
    const double wanted = raw < 10.0 ? raw : raw <= 19.0 ? 10.0 : raw < 29.0 ? raw - 9.0 : raw <= 32.0 ? 20.0 : raw - 12.0;
    if (t != wanted) ++bad, std::printf("BAD the clock says %g at %g s, not %g\n", t, raw, wanted);
    if (t < last) ++bad, std::printf("BAD the clock goes back at %g s\n", raw);
    last = t;
  }
  if (said != 2 || ended != 2 || clock.Shift() != 12.0) ++bad, std::printf("BAD the waits: %d begun, %d ended, %g s\n", said, ended, clock.Shift());
  std::printf(bad ? "%d BAD\n" : "ok\n", bad);
  return bad != 0;
}
