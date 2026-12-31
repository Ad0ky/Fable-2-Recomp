/**
 * @file    rex/kernel/xam/kinect_pad.h
 * @brief   Port 2252 (after sonic-free-riders-nx, boraeskicioglu, 2026-12-30; GPL-3.0): the skeleton half of the Kinect library, fed from
 *          controllers, for a port of a Kinect title.
 *
 * The library (xnui) is linked into the title, so its functions have no names here: a port finds them in its own game and binds each at its
 * address, in a source file of its own:
 *
 *   #include <rex/kernel/xam/kinect_pad.h>
 *   REX_KINECT_HOOK(sub_XXXXXXXX, NuiInitialize)
 *
 * The base binds none, and the key is off: with it off a bound function runs the game's own, and XamNuiGetDeviceStatus says there is no
 * sensor. A port that has bound them sets kinect_from_pad = true in its toml, which also makes the system say that the sensor is ready.
 * How to find them: NuiInitialize is the caller of XamNuiGetDeviceStatus; the others hang on the same lock and state words.
 * Not here: the colour and depth pictures, speech, and what a game does with the body (steering, its menus' cursor): SetPose is for that.
 */
#pragma once

#include <rex/cvar.h>
#include <rex/hook.h>
#include <rex/kernel/xam/kinect_rules.h>

REXCVAR_DECLARE(bool, kinect_from_pad);

namespace rex::kinect {

// HRESULT NuiInitialize(DWORD dwFlags, DWORD dwHardwareThread), void NuiShutdown()
void NuiInitialize(PPCContext& ctx, uint8_t* base);
void NuiShutdown(PPCContext& ctx, uint8_t* base);
// HRESULT NuiSkeletonTrackingEnable(HANDLE hNextFrameEvent, DWORD dwFlags): the event is set at each of the sensor's frames.
void NuiSkeletonTrackingEnable(PPCContext& ctx, uint8_t* base);
void NuiSkeletonTrackingDisable(PPCContext& ctx, uint8_t* base);
// HRESULT NuiSkeletonGetNextFrame(DWORD dwMillisecondsToWait, NUI_SKELETON_FRAME *pSkeletonFrame)
void NuiSkeletonGetNextFrame(PPCContext& ctx, uint8_t* base);
// HRESULT NuiTransformSmooth(NUI_SKELETON_FRAME *, const NUI_TRANSFORM_SMOOTH_PARAMETERS *): these joints do not tremble.
void NuiTransformSmooth(PPCContext& ctx, uint8_t* base);
// HRESULT NuiIdentityIdentify(DWORD dwTrackingID, DWORD dwFlags, NUI_IDENTITY_CALLBACK, void *pContext)
void NuiIdentityIdentify(PPCContext& ctx, uint8_t* base);

// A port's own body for a player (0 or 1), called for each frame with the pad's: change `joints` (a race's lean), or leave them. Before the
// game starts; it runs on the thread that asked for the frame, inside this file's lock.
using PoseFilter = void (*)(uint32_t player, const Pad& pad, Joints& joints);
void SetPose(PoseFilter filter);

}  // namespace rex::kinect

#define REX_KINECT_HOOK(address, function)       \
  REX_EXTERN(__imp__##address);                  \
  REX_HOOK_RAW(address) {                        \
    if (REXCVAR_GET(kinect_from_pad))            \
      ::rex::kinect::function(ctx, base);        \
    else                                         \
      __imp__##address(ctx, base);               \
  }
