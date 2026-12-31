/**
 * @file    kernel/xam/kinect_pad.cpp
 * @brief   Port 2252 (after sonic-free-riders-nx, boraeskicioglu, 2026-12-30; GPL-3.0): see rex/kernel/xam/kinect_pad.h. Nothing of this
 *          runs in a port that binds none of the functions.
 */
#include <rex/kernel/xam/kinect_pad.h>

#include <chrono>
#include <mutex>

#include <rex/input/input.h>
#include <rex/input/input_system.h>
#include <rex/kernel/xam/private.h>
#include <rex/logging.h>
#include <rex/runtime.h>
#include <rex/system/function_dispatcher.h>
#include <rex/system/kernel_state.h>
#include <rex/system/xevent.h>
#include <rex/system/xthread.h>
#include <rex/thread.h>

namespace rex::kernel::xam {
u32 XamUserGetSigninState_entry(u32 user_index);  // xam_user.cpp
}

namespace rex::kinect {
namespace {

constexpr uint32_t kOk = 0, kPending = 0x8000000Au, kPointer = 0x80004003u, kInvalidArg = 0x80070057u;
constexpr uint32_t kNoData = 0x83010001u;  // E_NUI_FRAME_NO_DATA

uint64_t SinceStart() {
  static const auto start = std::chrono::steady_clock::now();
  return uint64_t(std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - start).count());
}

struct Sensor {
  std::mutex mutex;
  std::array<PadBody, kBodies> bodies;
  std::array<uint32_t, kBodies> enrollment = {kNotIdentified, kNotIdentified};
  std::array<bool, kBodies> seen = {};
  uint64_t frame = 0;    // the last one a title was given
  uint64_t stepped = 0;  // when the bodies moved last, us
  PoseFilter pose = nullptr;
  std::mutex event_mutex;  // (of its own: a game's thread that waits in GetNextFrame holds neither)
  system::object_ref<system::XEvent> event;
};
Sensor& TheSensor() {
  static Sensor* const sensor = new Sensor;  // never ends: the thread below looks at it to the last
  return *sensor;
}

// The sensor's interrupt: the title's event at the start of each frame. One thread, from the first event on.
void EventThread() {
  Sensor& s = TheSensor();
  for (;;) {
    const uint64_t now = SinceStart();
    rex::thread::Sleep(std::chrono::microseconds(StartOf(FrameAt(now) + 1) - now));
    system::object_ref<system::XEvent> event;
    {
      std::lock_guard lock(s.event_mutex);
      event = s.event;
    }
    if (event && system::kernel_state())
      event->Set(0, false);
  }
}

void SetEvent(system::object_ref<system::XEvent> event) {
  Sensor& s = TheSensor();
  const bool wanted = bool(event);
  {
    std::lock_guard lock(s.event_mutex);
    s.event = std::move(event);
  }
  if (!wanted)
    return;
  static const bool started = [] {
    rex::thread::Thread::CreationParameters params;
    params.stack_size = 128 * 1024;
    rex::thread::Thread* const thread = rex::thread::Thread::Create(params, EventThread).release();  // never ends
    if (thread)
      thread->set_name("rex kinect frames");
    return thread != nullptr;
  }();
  if (!started)
    REXKRNL_ERROR("[kinect] no thread for the frames' event: a title that waits for it waits for ever");
}

bool ReadPad(uint32_t user, Pad& pad) {
  auto* const input = static_cast<rex::input::InputSystem*>(REX_KERNEL_STATE()->emulator()->input_system());
  rex::input::X_INPUT_STATE state{};
  if (!input || input->GetState(user, &state) != 0)
    return false;
  pad.buttons = uint16_t(state.gamepad.buttons);
  pad.lx = int16_t(state.gamepad.thumb_lx);
  pad.ly = int16_t(state.gamepad.thumb_ly);
  pad.rx = int16_t(state.gamepad.thumb_rx);
  pad.ry = int16_t(state.gamepad.thumb_ry);
  return true;
}

}  // namespace

void SetPose(PoseFilter filter) { TheSensor().pose = filter; }

void NuiInitialize(PPCContext& ctx, uint8_t*) {
  REXKRNL_INFO("[kinect] NuiInitialize({:#x}, {:#x}): a body moved by the controller (kinect_from_pad)", ctx.r3.u32, ctx.r4.u32);
  ctx.r3.u64 = kOk;
}

void NuiShutdown(PPCContext& ctx, uint8_t*) {
  SetEvent({});
  ctx.r3.u64 = kOk;
}

void NuiSkeletonTrackingEnable(PPCContext& ctx, uint8_t*) {
  const uint32_t handle = ctx.r3.u32;
  system::object_ref<system::XEvent> event;
  if (handle) {
    event = REX_KERNEL_STATE()->object_table()->LookupObject<system::XEvent>(handle);
    if (!event) {
      ctx.r3.u64 = kInvalidArg;
      return;
    }
  }
  REXKRNL_INFO("[kinect] NuiSkeletonTrackingEnable(event {:08X}, flags {:#x})", handle, ctx.r4.u32);
  SetEvent(std::move(event));
  ctx.r3.u64 = kOk;
}

void NuiSkeletonTrackingDisable(PPCContext& ctx, uint8_t*) {
  SetEvent({});
  ctx.r3.u64 = kOk;
}

void NuiSkeletonGetNextFrame(PPCContext& ctx, uint8_t* base) {
  const uint32_t timeout_ms = ctx.r3.u32, out = ctx.r4.u32;
  if (!out) {
    ctx.r3.u64 = kPointer;
    return;
  }
  Sensor& s = TheSensor();
  for (;;) {
    uint64_t wait;
    {
      std::lock_guard lock(s.mutex);
      const uint64_t now = SinceStart();
      wait = WaitForFrame(now, s.frame, timeout_ms);
      if (wait == 0) {
        s.frame = FrameAt(now);
        const float seconds = float(double(now - s.stepped) / 1e6);
        s.stepped = now;
        std::array<Body, kBodies> bodies;
        std::array<const Body*, kBodies> shown = {};
        for (uint32_t i = 0; i < kBodies; ++i) {
          Pad pad;
          const bool here = ReadPad(i, pad);
          if (here != s.seen[i]) {  // somebody steps in front of the sensor, or away
            REXKRNL_INFO("[kinect] player {} {}", i + 1, here ? "is there" : "has gone");
            s.seen[i] = here;
            s.enrollment[i] = kNotIdentified;
            s.bodies[i].Rest();
          }
          if (!here)
            continue;
          s.bodies[i].Step(pad, seconds);
          bodies[i].joints = s.bodies[i].Pose();
          bodies[i].enrollment = s.enrollment[i];
          if (s.pose)
            s.pose(i, pad, bodies[i].joints);
          shown[i] = &bodies[i];
        }
        WriteFrame(rex::memory::GuestPtr<uint8_t*>(base, out), now / 1000, uint32_t(s.frame), shown);
        ctx.r3.u64 = kOk;
        return;
      }
    }
    if (wait == kNoFrame) {
      rex::thread::Sleep(std::chrono::milliseconds(timeout_ms));
      ctx.r3.u64 = kNoData;
      return;
    }
    rex::thread::Sleep(std::chrono::microseconds(wait));
  }
}

void NuiTransformSmooth(PPCContext& ctx, uint8_t*) { ctx.r3.u64 = ctx.r3.u32 ? kOk : kPointer; }

// The title asks who a skeleton is before that player may take part. The answer comes through its callback, as (context, message): the
// message's words are 1 (the operation is over), the tracking id, 0 and the enrollment index, as Sonic Free Riders reads it (XDK 2.0.11775,
// the one title this was seen in). Player 1 is the signed-in profile, anybody else a guest.
void NuiIdentityIdentify(PPCContext& ctx, uint8_t* base) {
  const uint32_t id = ctx.r3.u32, slot = SlotOfTrackingId(id), callback = ctx.r5.u32, context = ctx.r6.u32;
  if (ctx.r4.u32 || slot == kBodies) {
    ctx.r3.u64 = kInvalidArg;
    return;
  }
  const uint32_t who = slot == 0 && uint32_t(kernel::xam::XamUserGetSigninState_entry(0)) != 0 ? 0u : kGuest;
  {
    Sensor& s = TheSensor();
    std::lock_guard lock(s.mutex);
    s.enrollment[slot] = who;
  }
  REXKRNL_INFO("[kinect] NuiIdentityIdentify(tracking id {}): {}", id, who == kGuest ? "a guest" : "the signed-in profile");
  if (callback) {
    const uint64_t r1 = ctx.r1.u64;
    const uint32_t message = (ctx.r1.u32 - 0x100u) & ~15u;  // on the caller's stack, below its frame
    auto* const words = rex::memory::GuestPtr<rex::be<uint32_t>*>(base, message);
    for (uint32_t i = 0; i < 8; ++i)
      words[i] = 0;
    words[0] = 1;
    words[1] = id;
    words[3] = who;
    ctx.r1.u64 = message - 0x80u;
    uint64_t args[] = {context, message};
    REX_KERNEL_STATE()->function_dispatcher()->ExecuteTrap(system::XThread::GetCurrentThread()->thread_state(), callback, args, 2);
    ctx.r1.u64 = r1;
  }
  ctx.r3.u64 = kPending;
}

}  // namespace rex::kinect
