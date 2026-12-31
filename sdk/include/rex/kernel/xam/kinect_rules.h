/**
 * @file    rex/kernel/xam/kinect_rules.h
 * @brief   Port 2252 (after sonic-free-riders-nx, boraeskicioglu, 2026-12-30, itself after Free-Riders-Recompiled; GPL-3.0): what a
 *          Kinect title gets for a sensor that is not there: a skeleton frame as the title's NUI library hands it out, a body a
 *          controller moves, and the sensor's thirty frames a second. No console, no guest memory: xam/kinect_pad.cpp has those.
 *          Checked by tools/tests/kinect_rules_test.py.
 */
#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>

namespace rex::kinect {

// NUI_SKELETON_FRAME, big-endian, 2736 bytes: the time in ms (8 bytes), the frame's number, flags, the floor's plane at +16, the
// normal to gravity at +32, then six NUI_SKELETON_DATA of 448 bytes: tracking state, tracking id, enrollment index, user index,
// the position at +16, twenty joints of four floats at +32, their states at +352, quality flags at +432.
constexpr uint32_t kFrameBytes = 2736, kSkeletonsAt = 48, kSkeletonBytes = 448, kSkeletonSlots = 6;
constexpr uint32_t kTracked = 2;  // a skeleton's and a joint's state
constexpr uint32_t kBodies = 2;   // the sensor tracks two players' joints at once
static_assert(kSkeletonsAt + kSkeletonSlots * kSkeletonBytes == kFrameBytes);

enum Joint : uint32_t {  // NUI_SKELETON_POSITION_INDEX
  kHipCenter, kSpine, kShoulderCenter, kHead, kShoulderLeft, kElbowLeft, kWristLeft, kHandLeft, kShoulderRight, kElbowRight,
  kWristRight, kHandRight, kHipLeft, kKneeLeft, kAnkleLeft, kFootLeft, kHipRight, kKneeRight, kAnkleRight, kFootRight, kJoints
};
static_assert(kJoints == 20);

struct Point {  // metres from the sensor: x to the player's right, y up, z away from it
  float x = 0, y = 0, z = 0;
  bool operator==(const Point &) const = default;
};
using Joints = std::array<Point, kJoints>;

// The enrollment index: nobody asked who this is yet (the title calls NuiIdentityIdentify), or a player without a profile. 0 to 7: a
// profile the sensor knows.
constexpr uint32_t kNotIdentified = 0xFFFFFFFFu, kGuest = 0xFFFFFFFEu;

struct Body {
  Joints joints;
  uint32_t enrollment = kNotIdentified;
};

// The tracking id of the body in a slot, and the other way round (kBodies: none). Never 0, which a title takes for "a controller".
constexpr uint32_t TrackingId(uint32_t slot) { return slot + 1; }
constexpr uint32_t SlotOfTrackingId(uint32_t id) { return id >= 1 && id <= kBodies ? id - 1 : kBodies; }

// A whole frame into `out` (kFrameBytes): a body for each slot that has one, the others not tracked.
inline void WriteFrame(uint8_t *out, uint64_t time_ms, uint32_t number, const std::array<const Body *, kBodies> &bodies) {
  std::memset(out, 0, kFrameBytes);
  const auto word = [out](uint32_t at, uint32_t v) {
    for (int i = 0; i < 4; ++i)
      out[at + i] = uint8_t(v >> (24 - 8 * i));
  };
  const auto real = [&word](uint32_t at, float v) {
    uint32_t bits;
    std::memcpy(&bits, &v, 4);
    word(at, bits);
  };
  const auto point = [&real](uint32_t at, const Point &p, float w) {
    real(at, p.x);
    real(at + 4, p.y);
    real(at + 8, p.z);
    real(at + 12, w);
  };
  word(0, uint32_t(time_ms >> 32));
  word(4, uint32_t(time_ms));
  word(8, number);
  point(16, {0, 1, 0}, 1);  // the floor a metre below the sensor
  point(32, {0, 1, 0}, 0);
  for (uint32_t slot = 0; slot < kBodies; ++slot) {
    if (!bodies[slot])
      continue;
    const Body &body = *bodies[slot];
    const uint32_t at = kSkeletonsAt + slot * kSkeletonBytes;
    word(at, kTracked);
    word(at + 4, TrackingId(slot));
    word(at + 8, body.enrollment);
    word(at + 12, slot);
    point(at + 16, body.joints[kHipCenter], 1);
    for (uint32_t j = 0; j < kJoints; ++j) {
      point(at + 32 + j * 16, body.joints[j], 1);
      word(at + 352 + j * 4, kTracked);
    }
  }
}

// The sensor's frames, thirty a second: which one there is `us` microseconds after the first, and when one comes. A title gets each
// once: it asks again after the event, or waits in the call. (The peer made a frame for every call, so a body moved as fast as the
// title asked.)
constexpr uint64_t FrameAt(uint64_t us) { return us * 30 / 1'000'000; }
constexpr uint64_t StartOf(uint64_t frame) { return (frame * 1'000'000 + 29) / 30; }
// How long a call that may wait `timeout_ms` (0xFFFFFFFF, for ever, is 49 days here) waits for a frame after `last`: 0 there is one,
// kNoFrame there will be none in that time (it waits the time and says so).
constexpr uint64_t kNoFrame = ~uint64_t(0);
constexpr uint64_t WaitForFrame(uint64_t us, uint64_t last, uint32_t timeout_ms) {
  if (FrameAt(us) > last)
    return 0;
  const uint64_t wait = StartOf(last + 1) - us;
  return wait > uint64_t(timeout_ms) * 1000 ? kNoFrame : wait;
}

struct Pad {
  uint16_t buttons = 0;
  int16_t lx = 0, ly = 0, rx = 0, ry = 0;
};
constexpr uint16_t kPadUp = 0x0001, kPadDown = 0x0002, kPadLeft = 0x0004, kPadRight = 0x0008, kPadBack = 0x0020, kPadLeftShoulder = 0x0100,
                   kPadRightShoulder = 0x0200;

constexpr float StickAxis(int16_t value) {  // -1 to 1, XInput's dead zone out of it
  const float v = float(value), dead = 7849.0f;
  if (v > -dead && v < dead)
    return 0;
  return std::clamp((v - (v < 0 ? -dead : dead)) / (32767.0f - dead), -1.0f, 1.0f);
}

// A player 2.5 m in front of the sensor. The right stick moves the right hand and the left stick the left one, at a speed, as a cursor; they
// stay where they are left, and BACK lowers both. A shoulder button pushes its hand towards the sensor. The direction pad steps to a side,
// jumps and crouches while it is held. Every part moves at a hand's speed, never from one place to another.
class PadBody {
 public:
  void Step(const Pad &pad, float seconds) {
    if (!(seconds > 0))
      return;
    const float s = std::min(seconds, 0.1f);  // (a title that did not ask for a while: no leap)
    const bool rest = pad.buttons & kPadBack;
    MoveHand(right_, 1, StickAxis(pad.rx), StickAxis(pad.ry), pad.buttons & kPadRightShoulder, rest, s);
    MoveHand(left_, -1, StickAxis(pad.lx), StickAxis(pad.ly), pad.buttons & kPadLeftShoulder, rest, s);
    const auto held = [&pad](uint16_t one, uint16_t other) { return float(bool(pad.buttons & one)) - float(bool(pad.buttons & other)); };
    Towards(side_, kStep * held(kPadRight, kPadLeft), 2.0f * s);
    const float up = held(kPadUp, kPadDown);
    Towards(height_, up > 0 ? kJump : up < 0 ? -kCrouch : 0.0f, 2.5f * s);
  }

  Joints Pose() const {
    Joints j{};
    j[kHipCenter] = {0, -0.05f, kZ};
    j[kSpine] = {0, 0.1f, kZ};
    j[kShoulderCenter] = {0, 0.42f, kZ};
    j[kHead] = {0, 0.62f, kZ};
    const auto side = [&j](float s, uint32_t shoulder, uint32_t hip, const Point &hand) {
      const Point from = j[shoulder] = {s * 0.18f, 0.38f, kZ};
      const auto on_the_way = [&](float t) {
        return Point{from.x + (hand.x - from.x) * t, from.y + (hand.y - from.y) * t, from.z + (hand.z - from.z) * t};
      };
      j[shoulder + 1] = on_the_way(0.5f);
      j[shoulder + 1].y -= 0.05f;
      j[shoulder + 2] = on_the_way(0.92f);
      j[shoulder + 3] = hand;
      j[hip] = {s * 0.1f, -0.1f, kZ};
      j[hip + 1] = {s * 0.11f, -0.52f, kZ};
      j[hip + 2] = {s * 0.12f, -0.92f, kZ};
      j[hip + 3] = {s * 0.12f, -0.97f, kZ - 0.08f};
    };
    side(-1, kShoulderLeft, kHipLeft, left_);
    side(1, kShoulderRight, kHipRight, right_);
    for (uint32_t i = 0; i < kJoints; ++i) {
      const uint32_t leg = i < kHipLeft ? 0 : (i - kHipLeft) % 4;  // 1 knee, 2 ankle, 3 foot
      j[i].x += side_;
      if (height_ >= 0 || leg == 0) {
        j[i].y += height_;
      } else if (leg == 1) {  // crouching: the feet stay, the knees go down half the way and forward
        j[i].y += height_ * 0.5f;
        j[i].z += height_ * 0.7f;
      }
    }
    return j;
  }

  void Rest() { *this = PadBody{}; }

 private:
  static constexpr float kZ = 2.5f, kStep = 0.35f, kJump = 0.25f, kCrouch = 0.3f;
  static constexpr Point HandAtRest(float side) { return {side * 0.25f, -0.15f, 2.45f}; }
  static void Towards(float &at, float to, float most) { at = at < to ? std::min(at + most, to) : std::max(at - most, to); }
  static void MoveHand(Point &hand, float side, float x, float y, bool push, bool rest, float s) {
    if (rest) {
      const Point to = HandAtRest(side);
      Towards(hand.x, to.x, 2 * s);
      Towards(hand.y, to.y, 2 * s);
      Towards(hand.z, to.z, 2 * s);
      return;
    }
    // Metres a second with the stick all the way over: a menu's cursor crosses the screen in a bit more than a second either way.
    hand.x = side * std::clamp(side * (hand.x + x * 0.35f * s), -0.4f, 0.7f);
    hand.y = std::clamp(hand.y + y * 1.0f * s, -0.3f, 0.8f);
    const bool raised = hand.y > -0.1f || side * hand.x > 0.3f;
    Towards(hand.z, push ? 2.1f : raised ? 2.25f : 2.45f, 2 * s);
  }
  Point right_ = HandAtRest(1), left_ = HandAtRest(-1);
  float side_ = 0, height_ = 0;
};

}  // namespace rex::kinect
