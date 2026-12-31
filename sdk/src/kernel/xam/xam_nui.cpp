/**
 ******************************************************************************
 * Xenia : Xbox 360 Emulator Research Project                                 *
 ******************************************************************************
 * Copyright 2022 Ben Vanik. All rights reserved.                             *
 * Released under the BSD license - see LICENSE in the root for more details. *
 ******************************************************************************
 *
 * @modified    Tom Clay, 2026 - Adapted for ReXGlue runtime
 */

#include <rex/logging.h>
#include <rex/hook.h>
#include <rex/runtime.h>
#include <rex/system/flags.h>
#include <rex/system/kernel_state.h>

// Port 2251 (after sonic-free-riders-nx, boraeskicioglu, 2026-12-30): the three yes-or-no questions a title asks before it uses the
// sensor. They were stubs that left r3 as it was, mostly "yes", next to a XamNuiGetDeviceStatus that says there is none.
REXCVAR_DEFINE_BOOL(xam_nui_absent, true, "Kernel",
                    "XamNuiIsDeviceReady, XamNuiHudIsEnabled and XamNuiIsChatMicEnabled answer no: there is no Kinect sensor (the first yes "
                    "with kinect_from_pad). "
                    "false: whatever the register held, as before")
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);

// Port 2252 (after sonic-free-riders-nx, boraeskicioglu, 2026-12-30): rex/kernel/xam/kinect_pad.h.
REXCVAR_DEFINE_BOOL(kinect_from_pad, false, "Kernel",
                    "For a port of a Kinect title that has bound the skeleton functions of its Kinect library (REX_KINECT_HOOK, "
                    "rex/kernel/xam/kinect_pad.h): the system says a sensor is there, and the skeletons come from the controllers: the "
                    "sticks move the hands, the shoulder buttons push them forward, BACK lowers them, the direction pad steps aside, "
                    "jumps and crouches. Off (the default): no sensor, as before; without the hooks a title told that there is one "
                    "waits for it for ever")
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);

namespace rex {
namespace kernel {
namespace xam {

extern std::atomic<int> xam_dialogs_shown_;

// Port 1222: four words. This cleared six, so the eight bytes behind the caller's structure too (Xenia Canary's note on the
// console's own function: it writes the camera's, the motor's and the microphone's status and the bits).
struct X_NUI_DEVICE_STATUS {
  rex::be<uint32_t> camera_status;
  rex::be<uint32_t> tilt_status;
  rex::be<uint32_t> mic_status;
  rex::be<uint32_t> status;
};
static_assert(sizeof(X_NUI_DEVICE_STATUS) == 16, "Size matters");

// Port 1222 (fh1-nx, KazekiKitten, 2026-12-26): it answered nothing, so r3 kept the pointer, which a title takes for a
// success code. Without a Kinect the console answers 0xC0050006 (Xenia Canary too).
u32 XamNuiGetDeviceStatus_entry(ppc_ptr_t<X_NUI_DEVICE_STATUS> status_ptr) {
  if (status_ptr) {
    status_ptr.Zero();
    status_ptr->status = REXCVAR_GET(kinect_from_pad) ? 3 : 0;  // 0: not connected; port 2252: connected and ready
  }
  return REXCVAR_GET(kinect_from_pad) ? 0 : 0xC0050006;
}

u32 XamShowNuiTroubleshooterUI_entry(u32 unk1, u32 unk2, u32 unk3) {
  // unk1 is 0xFF - possibly user index?
  // unk2, unk3 appear to always be zero.

  if (REXCVAR_GET(headless)) {
    return 0;
  }
  // TODO(tomc): Implement imgui stuff
  // const Runtime* emulator = REX_KERNEL_STATE()->emulator();
  // ui::Window* display_window = emulator->display_window();
  // ui::ImGuiDrawer* imgui_drawer = emulator->imgui_drawer();
  // if (display_window && imgui_drawer) {
  //  rex::thread::Fence fence;
  //  if (display_window->app_context().CallInUIThreadSynchronous([&]() {
  //        rex::ui::ImGuiDialog::ShowMessageBox(
  //            imgui_drawer, "NUI Troubleshooter",
  //            "The game has indicated there is a problem with NUI (Kinect).")
  //            ->Then(&fence);
  //      })) {
  //    ++xam_dialogs_shown_;
  //    fence.Wait();
  //    --xam_dialogs_shown_;
  //  }
  //}

  return 0;
}

}  // namespace xam
}  // namespace kernel
}  // namespace rex

REX_EXPORT(__imp__XamNuiGetDeviceStatus, rex::kernel::xam::XamNuiGetDeviceStatus_entry)
REX_EXPORT(__imp__XamShowNuiTroubleshooterUI, rex::kernel::xam::XamShowNuiTroubleshooterUI_entry)

REX_EXPORT_STUB(__imp__XamEnableNatalPlayback);
REX_EXPORT_STUB(__imp__XamEnableNuiAutomation);
REX_EXPORT_STUB(__imp__XamKinectGetHardwareType);
REX_EXPORT_STUB(__imp__XamNatalDeviceAudioCalibrate);
REX_EXPORT_STUB(__imp__XamNuiCameraAdjustTilt);
REX_EXPORT_STUB(__imp__XamNuiCameraElevationAutoTilt);
REX_EXPORT_STUB(__imp__XamNuiCameraElevationGetAngle);
REX_EXPORT_STUB(__imp__XamNuiCameraElevationReverseAutoTilt);
REX_EXPORT_STUB(__imp__XamNuiCameraElevationSetAngle);
REX_EXPORT_STUB(__imp__XamNuiCameraElevationSetCallback);
REX_EXPORT_STUB(__imp__XamNuiCameraElevationStopMovement);
REX_EXPORT_STUB(__imp__XamNuiCameraGetTiltControllerType);
REX_EXPORT_STUB(__imp__XamNuiCameraRememberFloor);
REX_EXPORT_STUB(__imp__XamNuiCameraSetFlags);
REX_EXPORT_STUB(__imp__XamNuiCameraTiltGetStatus);
REX_EXPORT_STUB(__imp__XamNuiCameraTiltReportStatus);
REX_EXPORT_STUB(__imp__XamNuiCameraTiltSetCallback);
REX_EXPORT_STUB(__imp__XamNuiEnableChatMic);
REX_EXPORT_STUB(__imp__XamNuiGetCameraIntrinsics);
REX_EXPORT_STUB(__imp__XamNuiGetDepthCalibration);
REX_EXPORT_STUB(__imp__XamNuiGetDeviceSerialNumber);
REX_EXPORT_STUB(__imp__XamNuiGetFanRate);
REX_EXPORT_STUB(__imp__XamNuiGetLoadedDepthCalibration);
REX_EXPORT_STUB(__imp__XamNuiGetSupportString);
REX_EXPORT_STUB(__imp__XamNuiGetSystemGestureControl);
REX_EXPORT_STUB(__imp__XamNuiGetTrueColorInfo);
REX_EXPORT_STUB(__imp__XamNuiHudEnableInputFilter);
REX_EXPORT_STUB(__imp__XamNuiHudGetEngagedEnrollmentIndex);
REX_EXPORT_STUB(__imp__XamNuiHudGetEngagedTrackingID);
REX_EXPORT_STUB(__imp__XamNuiHudGetInitializeFlags);
REX_EXPORT_STUB(__imp__XamNuiHudGetVersions);
REX_EXPORT_STUB(__imp__XamNuiHudInterpretFrame);
REX_EXPORT_STUB_RETURN_IF(__imp__XamNuiHudIsEnabled, REXCVAR_GET(xam_nui_absent), 0);  // port 2251
REX_EXPORT_STUB(__imp__XamNuiHudSetEngagedTrackingID);
REX_EXPORT_STUB(__imp__XamNuiIdentityAbort);
REX_EXPORT_STUB(__imp__XamNuiIdentityEnrollForSignIn);
REX_EXPORT_STUB(__imp__XamNuiIdentityGetColorTexture);
REX_EXPORT_STUB(__imp__XamNuiIdentityGetEnrollmentInfo);
REX_EXPORT_STUB(__imp__XamNuiIdentityGetQualityFlags);
REX_EXPORT_STUB(__imp__XamNuiIdentityGetQualityFlagsMessage);
REX_EXPORT_STUB(__imp__XamNuiIdentityGetSessionId);
REX_EXPORT_STUB(__imp__XamNuiIdentityIdentifyWithBiometric);
REX_EXPORT_STUB(__imp__XamNuiIdentityUnenroll);
REX_EXPORT_STUB_RETURN_IF(__imp__XamNuiIsChatMicEnabled, REXCVAR_GET(xam_nui_absent), 0);  // port 2251
REX_EXPORT_STUB_RETURN_IF(__imp__XamNuiIsDeviceReady, REXCVAR_GET(xam_nui_absent), REXCVAR_GET(kinect_from_pad) ? 1 : 0);  // ports 2251, 2252
REX_EXPORT_STUB(__imp__XamNuiNatalCameraUpdateComplete);
REX_EXPORT_STUB(__imp__XamNuiNatalCameraUpdateStarting);
REX_EXPORT_STUB(__imp__XamNuiPlayerEngagementUpdate);
REX_EXPORT_STUB(__imp__XamNuiSetForceDeviceOff);
REX_EXPORT_STUB(__imp__XamNuiSkeletonGetBestSkeletonIndex);
REX_EXPORT_STUB(__imp__XamNuiSkeletonScoreUpdate);
REX_EXPORT_STUB(__imp__XamNuiStoreDepthCalibration);
