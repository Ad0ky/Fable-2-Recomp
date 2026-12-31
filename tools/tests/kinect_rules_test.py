"""Port 2252 (after sonic-free-riders-nx, boraeskicioglu, 2026-12-30): rex/kernel/xam/kinect_rules.h, a Kinect title's skeletons from
controllers. The frame's bytes against the library's layout, the thirty frames a second for titles that ask at any pace, and the body: its
speed does not hang on how often it is asked for, nothing leaps, both sides mirror each other. Then the same with mistakes planted; and in
the text of kinect_pad.cpp and xam_nui.cpp that nothing says "sensor" while the key is off."""
import os
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
SDK = os.path.join(HERE, '..', '..', 'sdk')
CXX = os.environ.get('RT_CXX', 'C:/devkitPro/msys2/clang64/bin/clang++.exe')
PROGRAM = r'''
#include "kinect_rules.h"
#include <cstdio>
#include <limits>
using namespace rex::kinect;
#define CHECK(x) do { if (!(x)) { std::printf("line %d: %s\n", __LINE__, #x); return 1; } } while (0)
static uint8_t g_out[kFrameBytes + 16];
static uint32_t Word(uint32_t at) { return uint32_t(g_out[at]) << 24 | uint32_t(g_out[at + 1]) << 16 | uint32_t(g_out[at + 2]) << 8 | g_out[at + 3]; }
static float Real(uint32_t at) { const uint32_t w = Word(at); float f; std::memcpy(&f, &w, 4); return f; }
static bool Near(float a, float b, float by = 0.002f) { return std::fabs(a - b) <= by; }
static float Far(const Joints &a, const Joints &b) {  // the furthest any joint is from where it was
  float most = 0;
  for (uint32_t i = 0; i < kJoints; ++i)
    for (float by : {a[i].x - b[i].x, a[i].y - b[i].y, a[i].z - b[i].z})
      most = std::isnan(by) || std::isnan(most) ? 1e9f : std::max(most, std::fabs(by));
  return most;
}
static Joints After(const Pad &pad, float seconds, int steps, PadBody body = {}) {
  for (int i = 0; i < steps; ++i) body.Step(pad, seconds / float(steps));
  return body.Pose();
}
int main() {
  // the frame's bytes
  std::memset(g_out, 0xEE, sizeof(g_out));
  Body one, two;
  for (uint32_t j = 0; j < kJoints; ++j) one.joints[j] = {float(j) + 1, -float(j), 2.5f}, two.joints[j] = {0, float(j), 3};
  two.enrollment = kGuest;
  WriteFrame(g_out, 0x123456789ABull, 77, {&one, &two});
  CHECK(Word(0) == 0x123 && Word(4) == 0x456789AB && Word(8) == 77 && Word(12) == 0);
  CHECK(Real(16) == 0 && Real(20) == 1 && Real(24) == 0 && Real(28) == 1 && Real(36) == 1 && Real(44) == 0);
  CHECK(Word(48) == 2 && Word(52) == 1 && Word(56) == 0xFFFFFFFF && Word(60) == 0);
  CHECK(Real(64) == 1 && Real(68) == 0 && Real(72) == 2.5f && Real(76) == 1);
  CHECK(Word(496) == 2 && Word(500) == 2 && Word(504) == 0xFFFFFFFE && Word(508) == 1);
  for (uint32_t j = 0; j < 20; ++j) {
    CHECK(Real(80 + 16 * j) == float(j) + 1 && Real(84 + 16 * j) == -float(j) && Real(88 + 16 * j) == 2.5f && Real(92 + 16 * j) == 1);
    CHECK(Word(400 + 4 * j) == 2 && Real(528 + 16 * j + 4) == float(j) && Word(848 + 4 * j) == 2);
  }
  CHECK(Word(480) == 0);
  for (uint32_t at = 944; at < 2736; at += 4) CHECK(Word(at) == 0);
  for (uint32_t at = 2736; at < sizeof(g_out); ++at) CHECK(g_out[at] == 0xEE);
  WriteFrame(g_out, 1, 2, {nullptr, &two});
  CHECK(Word(48) == 0 && Word(52) == 0 && Word(496) == 2 && Word(500) == 2);
  CHECK(SlotOfTrackingId(0) == kBodies && SlotOfTrackingId(3) == kBodies && SlotOfTrackingId(0xFFFFFFFF) == kBodies);
  for (uint32_t s = 0; s < kBodies; ++s) CHECK(TrackingId(s) != 0 && SlotOfTrackingId(TrackingId(s)) == s);

  // the frames' times
  for (uint64_t n = 1; n < 100000; n += 7) CHECK(FrameAt(StartOf(n)) == n && FrameAt(StartOf(n) - 1) == n - 1);
  CHECK(WaitForFrame(40000, 0, 0) == 0 && WaitForFrame(40000, 1, 0) == kNoFrame && WaitForFrame(40000, 1, 26) == kNoFrame);
  CHECK(WaitForFrame(40000, 1, 27) == StartOf(2) - 40000 && WaitForFrame(40000, 1, 0xFFFFFFFF) == StartOf(2) - 40000);
  CHECK(WaitForFrame(40000, 1, 4294968) == StartOf(2) - 40000);  // (over an hour)
  for (uint64_t pace : {8333u, 16667u, 33333u, 50000u}) {  // a title that looks once a turn, for ten seconds
    uint64_t last = 0, got = 0;
    for (uint64_t us = 0; us < 10'000'000; us += pace)
      if (WaitForFrame(us, last, 0) == 0) {
        CHECK(FrameAt(us) > last);
        last = FrameAt(us);
        ++got;
      }
    CHECK(pace > 33334 ? got == 199 : got >= 298 && got <= 300);
  }

  // the body
  CHECK(StickAxis(0) == 0 && StickAxis(7000) == 0 && StickAxis(-7000) == 0 && StickAxis(32767) == 1 && StickAxis(-32768) == -1);
  CHECK(StickAxis(20000) > 0.4f && Near(StickAxis(20000), -StickAxis(-20000)));
  const Joints rest = PadBody{}.Pose();
  CHECK(Far(After({}, 1, 30), rest) < 0.002f);
  for (uint32_t j : {kHandLeft, kHandRight, kFootLeft, kFootRight}) CHECK(rest[j].y < rest[kShoulderLeft].y);
  const Pad all[] = {{.rx = 32767}, {.rx = -32768}, {.ry = 32767}, {.ry = -32768}, {.lx = 32767}, {.ly = 32767}, {.buttons = kPadUp}, {.buttons = kPadDown},
                     {.buttons = kPadLeft}, {.buttons = kPadRight}, {.buttons = kPadRightShoulder}, {.buttons = kPadLeftShoulder},
                     {.buttons = kPadBack | kPadDown, .lx = 9000, .ry = 32767}};
  for (const Pad &pad : all) {
    CHECK(Far(After(pad, 0.4f, 12), After(pad, 0.4f, 24)) < 0.005f);  // the same at 30 and at 60 a second
    PadBody body;
    Joints was = body.Pose();
    for (int i = 0; i < 90; ++i) {  // three seconds: every joint stays in front of the sensor and moves like a limb
      body.Step(pad, 1 / 30.0f);
      const Joints now = body.Pose();
      CHECK(Far(now, was) < 0.1f);
      for (const Point &p : now) CHECK(std::fabs(p.x) < 1.2f && p.y > -1.0f && p.y < 1.2f && p.z > 1.8f && p.z < 2.6f);
      was = now;
    }
    for (int i = 0; i < 30; ++i) {  // and back
      body.Step({.buttons = kPadBack}, 1 / 30.0f);
      CHECK(Far(body.Pose(), was) < 0.1f);
      was = body.Pose();
    }
    CHECK(Far(After(pad, 60, 1), rest) < 0.3f);                                                    // asked after a minute: no leap
    CHECK(Far(After(pad, std::numeric_limits<float>::quiet_NaN(), 1), rest) == 0 && Far(After(pad, -1, 1), rest) == 0);
    CHECK(Far(After({.buttons = kPadBack}, 2, 60, [&] { PadBody b; for (int i = 0; i < 30; ++i) b.Step(pad, 1 / 30.0f); return b; }()), rest) < 0.002f);
  }
  CHECK(Near(After({.rx = 32767}, 3, 90)[kHandRight].x, 0.7f) && Near(After({.lx = -32768}, 3, 90)[kHandLeft].x, -0.7f));  // an arm's reach
  CHECK(Near(After({.rx = -32768}, 3, 90)[kHandRight].x, -0.4f) && Near(After({.lx = 32767}, 3, 90)[kHandLeft].x, 0.4f));
  const Joints right = After({.rx = 20000, .ry = 25000}, 0.5f, 15), left = After({.lx = -20000, .ly = 25000}, 0.5f, 15);
  for (uint32_t j = 0; j < 4; ++j)
    CHECK(Near(right[kShoulderRight + j].x, -left[kShoulderLeft + j].x) && Near(right[kShoulderRight + j].y, left[kShoulderLeft + j].y) &&
          Near(right[kShoulderRight + j].z, left[kShoulderLeft + j].z));
  CHECK(right[kHandRight].y > rest[kHandRight].y + 0.2f && right[kHandRight].x > rest[kHandRight].x && right[kHandLeft] == rest[kHandLeft]);
  CHECK(After({.buttons = kPadRightShoulder}, 1, 30)[kHandRight].z < 2.15f && After({.buttons = kPadRightShoulder}, 1, 30)[kHandLeft].z > 2.4f);
  const Joints jump = After({.buttons = kPadUp}, 1, 30), crouch = After({.buttons = kPadDown}, 1, 30), aside = After({.buttons = kPadRight}, 1, 30);
  for (uint32_t j = 0; j < kJoints; ++j) CHECK(Near(jump[j].y - rest[j].y, 0.25f) && Near(aside[j].x - rest[j].x, 0.35f));
  for (uint32_t j : {kAnkleLeft, kFootLeft, kAnkleRight, kFootRight}) CHECK(crouch[j] == rest[j]);
  CHECK(crouch[kHead].y < rest[kHead].y - 0.25f && crouch[kHipCenter].y < rest[kHipCenter].y - 0.25f && crouch[kKneeLeft].z < 2.4f);
  CHECK(crouch[kHipLeft].y > crouch[kKneeLeft].y && crouch[kKneeLeft].y > crouch[kAnkleLeft].y);
  return 0;
}
'''
PLANTED = (
    ('little-endian words', '24 - 8 * i', '8 * i'),
    ('the time in one word', 'word(0, uint32_t(time_ms >> 32));\n  word(4,', 'word(4, uint32_t(time_ms >> 32));\n  word(0,'),
    ('joints one early', 'at + 32 + j * 16', 'at + 16 + j * 16'),
    ('no joint tracked', 'word(at + 352 + j * 4, kTracked);', ''),
    ('one more slot than there is room for', 'kSkeletonsAt + slot * kSkeletonBytes', 'kSkeletonsAt + (slot + 5) * kSkeletonBytes'),
    ('tracking id 0', 'return slot + 1; }', 'return slot; }'),
    ('any tracking id', 'id >= 1 && id <= kBodies ? id - 1 : kBodies', 'id >= 1 ? id - 1 : kBodies'),
    ('a frame starts early', '(frame * 1\'000\'000 + 29) / 30', '(frame * 1\'000\'000) / 30'),
    ('every call a frame', 'if (FrameAt(us) > last)', 'if (FrameAt(us) >= last)'),
    ('the wait in ms', 'uint64_t(timeout_ms) * 1000', 'uint64_t(timeout_ms)'),
    ('the wait in 32 bits', 'uint64_t(timeout_ms) * 1000', 'timeout_ms * 1000u'),
    ('the stick over its end', 'std::clamp((v - (v < 0 ? -dead : dead)) / (32767.0f - dead), -1.0f, 1.0f)', '(v - (v < 0 ? -dead : dead)) / (32767.0f - dead)'),
    ('the dead zone of one side', 'v > -dead && v < dead', 'v < dead'),
    ('the step by the call', 'const float s = std::min(seconds, 0.1f);', 'const float s = 1 / 30.0f;'),
    ('a leap after a pause', 'const float s = std::min(seconds, 0.1f);', 'const float s = seconds;'),
    ('NaN goes on', 'if (!(seconds > 0))', 'if (seconds <= 0)'),
    ('the left hand not mirrored', 'side * std::clamp(side * (hand.x', 'std::clamp((hand.x'),
    ('BACK leaves the hand', 'Towards(hand.y, to.y, 2 * s);', ''),
    ('the hand jumps to its rest', 'Towards(hand.x, to.x, 2 * s);', 'hand.x = to.x;'),
    ('crouching feet go into the floor', 'if (height_ >= 0 || leg == 0)', 'if (true)'),
    ('one shoulder button for both', 'pad.buttons & kPadLeftShoulder, rest', 'pad.buttons & kPadRightShoulder, rest'),
)


def main():
    bad = 0

    def check(what, ok):
        nonlocal bad
        bad += not ok
        print('%s %s' % ('ok  ' if ok else 'FAIL', what))

    def read(*at):
        return open(os.path.join(SDK, *at), encoding='utf-8').read().replace('\r\n', '\n')

    nui, hook = read('src', 'kernel', 'xam', 'xam_nui.cpp'), read('include', 'rex', 'kernel', 'xam', 'kinect_pad.h')
    check('off: no sensor, and the game\'s own functions', 'REXCVAR_DEFINE_BOOL(kinect_from_pad, false,' in nui and
          'status_ptr->status = REXCVAR_GET(kinect_from_pad) ? 3 : 0;' in nui and
          'return REXCVAR_GET(kinect_from_pad) ? 0 : 0xC0050006;' in nui and '__imp__##address(ctx, base);' in hook)
    source = read('src', 'kernel', 'xam', 'kinect_pad.cpp')
    check('no address of a game', 'sub_8' not in source and '0x82' not in source)
    if not os.path.exists(CXX):
        print('SKIPPED: no %s' % CXX)
        return bad != 0
    header = read('include', 'rex', 'kernel', 'xam', 'kinect_rules.h')
    env = dict(os.environ, PATH=os.path.dirname(CXX) + os.pathsep + os.environ['PATH'])
    with tempfile.TemporaryDirectory() as d:
        open(os.path.join(d, 't.cpp'), 'w').write(PROGRAM)
        exe = os.path.join(d, 't.exe')
        for what, old, new in ((None, '', ''),) + PLANTED:
            assert what is None or header.count(old) == 1, what
            open(os.path.join(d, 'kinect_rules.h'), 'w', encoding='utf-8').write(header if what is None else header.replace(old, new))
            subprocess.run([CXX, '-std=c++20', '-O1', '-static', os.path.join(d, 't.cpp'), '-o', exe], check=True, env=env)
            r = subprocess.run([exe], capture_output=True, text=True)
            check('the rules ' + r.stdout.strip() if what is None else 'planted, found: ' + what, (r.returncode == 0) == (what is None))
    print('%d failed' % bad if bad else 'all ok')
    return bad != 0


if __name__ == '__main__':
    sys.exit(main())
