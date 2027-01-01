/**
 * @file    gpu/d3d/hooks/device.cpp
 * @brief   Device lifecycle hooks: creation and release, the command ring,
 *          fences, command buffer recording and Swap.
 *
 * The command ring is a stub, as in reblue: m_pRing points at a scratch block
 * that KickOff simply rewinds, and none of the hooked D3D calls writes packets
 * (d3d_native.h). The renderer consumes D3D's API-level state instead (the
 * device's constant/packet shadows and the hooked state-setting and draw calls).
 *
 * The renderer runs on its own thread (render_thread.h). KickOff and Swap
 * queue the end of a batch of work and its fence, which completes once the
 * render thread has read the batch's data; D3D's fence waits wait for that
 * (BlockOnFence_hook), and Swap waits when the game gets a frame too far ahead.
 */
#include <cstdio>  // fable2-nx
#include <unordered_map>  // fable2-nx
#include <rex/logging.h>  // fable2-nx
#include <rex/system/xthread.h>  // fable2-nx: GuestGetCurrentThreadId
#include <rex/frame_latency.h>  // banjo-nx (2026-10-19)
#include "renut_engine/gpu/stage_census.h"  // blur-nx (2026-11-17, the Renut audit's census)
#include "renut_engine/gpu/host_batch.h"  // blur-nx (2026-11-18, the Renut host batch)
#include "renut_engine/display_sync.h"
#include "renut_engine/step_keeper_rule.h"  // port 1765 (tested: tools/tests/step_keeper_rule_test.cpp)
#include "renut_engine/gpu/d3d/fence_tag_rule.h"  // port 1319 (tested: tools/tests/fence_tag_rule_test.cpp)
#include "renut_engine/gpu/render/draw.h"  // port 601: kDeviceOwnDeclarationBegin
#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <chrono>
#include <cmath>
#include <cstring>
#include <deque>
#include <mutex>
#include <string>
#include <unordered_map>
#include <utility>
#include <optional>
#include <vector>

#include <rex/hook.h>
#include <rex/system/thread_state.h>  // sasrt-nx (2026-12-03): sasrt_diag_fence_callers

#include "renut_engine/gpu/banjo_renut_tuning.h"  // banjo-nx: CountFenceQuery
#include "renut_engine/gpu/banjo_renut_checks.h"  // banjo-nx (package 27c): QueueKickFlush
#include "renut_engine/gpu/banjo_renut_select.h"
#if defined(__SWITCH__)
#include "renut_engine/gpu/banjo_renut_deko3d.h"  // S4ep2-XBLA-nx: PrepareListedVariants (Switch builds only)
#endif
#include <rex/kernel/xboxkrnl/video.h>
#include <rex/ppc.h>
#include <rex/system/wait_trace.h>  // port 1185
#include <rex/system/xthread.h>  // port 1406: X_KPCR, X_KTHREAD
#include <rex/system/xvideo.h>
#include <rex/types.h>

#include "renut_engine/perf/frame_stats.h"
#include "profiler/profiler.h"  // fable2-nx (2026-11-16): the frame boundary at the swap
#include "renut_engine/gpu/guest/callbacks.h"
#include "renut_engine/gpu/guest/command_buffers.h"
#include "renut_engine/gpu/d3d/d3d.h"
#include "renut_engine/gpu/d3d/d3d_native.h"
#include "renut_engine/gpu/d3d/d3d_native_setters.h"  // port 1406: RENUT_QUICK_HOOK
#include "renut_engine/gpu/d3d/code_ahead.h"  // port 1720
#include "renut_engine/gpu/d3d/auto_front_buffer_rule.h"  // port 951
#include "renut_engine/gpu/render/draw.h"
#include "renut_engine/gpu/guest/guest_memory.h"
#include "renut_engine/gpu/guest/guest_records.h"
#include "renut_engine/gpu/guest/vblank.h"
#include "renut_engine/gpu/guest/widescreen.h"  // port 2250
#include "renut_engine/gpu/guest/vblank_rule.h"  // port 2280
#include "renut_engine/gpu/log.h"
#include "renut_engine/gpu/backend/memory_report.h"
#include "renut_engine/gpu/backend/queued.h"
#include "renut_engine/gpu/backend/render_thread.h"
#include "renut_engine/gpu/render/surfaces.h"
#include "renut_engine/gpu/render/cpu_spike.h"  // port 1190
#include "renut_engine/gpu/render/textures.h"
#include "renut_engine/gpu/backend/video.h"

#include <rex/cvar.h>
#include <rex/latched_switch.h>  // port 1178

// banjo-nx (2026-10-20, from sa2-nx): the SDK's Switch core layout (sdk/src/system/xthread.cpp).
extern "C" uint32_t RexSetGuestThreadCoreLayout(int main_core, uint32_t others_mask, int others_preferred);
void renutFrameLimit();  // katamari_keys.cpp: the player's frame_cap
extern std::atomic<int> g_renut_lsfg_hold_fps;  // katamari_keys.cpp (port 742), for port 1765
void renutSetPresentationInterval(uint32_t interval);  // katamari_keys.cpp (pgr3-nx): frame_cap "Game"
extern std::atomic<uint64_t> g_banjo_game_frames;  // fable2-nx (2026-11-16): katamari_keys.cpp, frames presented

// Port 951 (hydro-thunder-nx, 2026-12-16): see InitializePresentationParameters. Closer to the Xbox 360 (the front buffer the game asks
// for), and a game that disables it never reaches it, so on.
REXCVAR_DEFINE_BOOL(renut_auto_front_buffer, true, "Renut",
                    "A game whose presentation parameters leave DisableAutoFrontBuffer clear gets the automatic front buffer "
                    "(a texture of the back buffer's size D3DDevice_Present resolves into). false: none, the device logs it "
                    "and goes on as before (such a game shows nothing)")
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);

// Port 169 (from fnxf_xiii): see D3DDevice_Swap_hook. Accuracy, so off by default.
REXCVAR_DEFINE_BOOL(banjo_renut_scaler_crop, false, "Banjo/Enhancements",
                    "The scaler's source rect (Swap's D3DVIDEO_SCALER_PARAMETERS, or the device's own copy) picks the "
                    "part of the front buffer scanned out: a game that renders below 720p into a corner of it was shown "
                    "whole. The device's copy is at its XDK's offset (0x3584 here, the base's SetScalerParameters). "
                    "false: the whole front buffer, as before")
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);

// Port 161 (from fnxf_xiii, its note of 2026-11-05): see D3DDevice_Swap_hook's present closure.
REXCVAR_DEFINE_BOOL(banjo_renut_bookkeeping_after_present, true, "Banjo/Enhancements",
                    "The render thread's frame bookkeeping (texture and stream-cache frames, the resolution latch, the "
                    "memory report, the idle pipelines and spare buffers) after the frame's present, while the GPU "
                    "draws it (fnxf_xiii: 15-37 ms spikes in it held the submit back and the frame missed its refresh). "
                    "false: before the present, as before")
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);

// banjo-nx (2026-10-20, from sa2-nx's sa2_renut_core_layout): see D3DDevice_Swap_hook.
REXCVAR_DEFINE_BOOL(banjo_renut_core_layout, false, "Banjo/Enhancements",
                    "Renut's renderer on the Switch: at the first Swap the guest main thread (N&B's drawing thread, the "
                    "one that calls Direct3D) is pinned to core 0 and every other guest thread gets cores 1-2 "
                    "preferring 2 (the render thread is on core 1 at a higher priority), so no game thread time-slices "
                    "with it (Horizon slices a core's threads of one priority in 10 ms). sa2-nx: render thread 12.5 -> "
                    "11.5 ms and game thread 17.6 -> 17.3 ms with its other items. OFF by default since package 36q: in "
                    "Ryujinx it hung the first Swap in 4 of 12 runs (RexSetGuestThreadCoreLayout re-masking running threads "
                    "under the object table's lock); configs/banjo_renut_core_layout_on.toml to try it on the console")
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);

using namespace renut::gpu;

// Kernel exports the device code uses.
// fable2-nx: Fable 2 inlines GetCurrentThreadId (KTHREAD+0x14C, which the runtime sets to the XThread's id), so the id
// is taken from the runtime (Katamari's was sub_824C1C10).
static u32 GuestGetCurrentThreadId() { return rex::system::XThread::GetCurrentThreadId(); }
REX_IMPORT(__imp__RtlInitializeCriticalSection, RtlInitializeCriticalSection, void(u32));
REX_IMPORT(__imp__KeQueryPerformanceFrequency, KeQueryPerformanceFrequency, u32());
REX_IMPORT(__imp__KeGetCurrentProcessType, KeGetCurrentProcessType, u32());
REX_IMPORT(__imp__VdGetCurrentDisplayGamma, VdGetCurrentDisplayGamma, void(u32, u32));

// Port 1319 (PES18-NX, JohnJames29, 2026-12-27): fence_tag_rule.h.
REXCVAR_DEFINE_BOOL(renut_fence_tag_start, true, "Renut",
                    "The device's fence tags start at 3 and its completion word at 1, as the console's D3D starts them: no fence is "
                    "0, which means none. false: at 0, as before: the first kick's resources are never busy, and a game that waits "
                    "for a non-zero fence hangs at its start")
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);
// Port 441 (2026-11-30; Theft4-NX's R3: GTA IV ran its console runs with a 1 MiB sink, its guest physical memory short).
REXCVAR_DEFINE_INT32(renut_ring_sink_mb, 4, "Renut",
                     "The guest ring sink's size in MiB (where the game's inline packet writers write): 1 to 16. A port "
                     "short of guest physical memory can take 1, as Theft4-NX did. 4: as before")
    .range(1, 16)
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);

namespace {

bool g_gamma_piecewise = false;  // halo3-nx (2026-11-03): which form the device's gamma ramp is in (Video::NoteGameGamma)

// Scratch space packets go to: the inline writers in N&B's own code (D3D's
// header helpers), which reserve against m_pRingGuarantee. Large enough for
// the biggest single reservation; the guarantee margin is what inline writers
// assume is free without calling KickOff.
// Port 441 (renut_ring_sink_mb): the sink's size, read once (4 MiB by default, as before).
// Port 455 (2026-11-30): latched in a plain word (0: not read yet), not a guarded static: RewindRing reads it at every
// KickOff, Swap and command buffer on the game's thread.
std::atomic<u32> g_ring_sink_size{0};
u32 RingSinkSize() {
  u32 size = g_ring_sink_size.load(std::memory_order_relaxed);
  if (!size) [[unlikely]] {
    size = u32(std::clamp(int(REXCVAR_GET(renut_ring_sink_mb)), 1, 16)) << 20;
    g_ring_sink_size.store(size, std::memory_order_relaxed);
  }
  return size;
}
constexpr u32 kRingSinkGuaranteeMargin = 256u << 10;
static_assert(kRingSinkGuaranteeMargin < (1u << 20), "port 441: the margin fits the smallest sink");
// Scratch handed out for inline data (RingBufferDeviceAllocate), reused in a
// circle: nothing reads it either.
constexpr u32 kRingDataSize = 1u << 20;

// CDevice-private state Direct3D_CreateDevice (0x82634990) sets up, as byte
// offsets into the device allocation.
// Byte whose 0x80 bit marks a device without GPU hardware (its device-type-2
// path sets it); D3D's code skips hardware work for it.
constexpr u32 kDeviceOffsetFlags = 10940;
constexpr u8 kDeviceFlagNoHardware = 0x80;
// Byte whose 0x2 bit makes CDevice::SetFence (0x82246420) write each fence's
// completion value itself instead of waiting for the GPU to. The title device
// runs without it once created: its fences complete on the render thread.
constexpr u32 kDeviceOffsetFlags2 = 10941;
constexpr u8 kDeviceFlagImmediateFences = 0x02;
// Pointer to the completed-fence word IsFencePending / BlockOnFence read.
constexpr u32 kDeviceOffsetFenceCompletion = 10896;
// Nonzero while a KickOff is in progress (BlockOnFence does not kick then).
constexpr u32 kDeviceOffsetInKickOff = 13232;  // fable2-nx (N&B TU3->Fable 2): 13232->13232
// Side buffer (0x12C0 bytes) every device gets.
constexpr u32 kDeviceOffsetSideBuffer = 16728;  // fable2-nx (N&B TU3->Fable 2): 16728->16728
constexpr u32 kSideBufferSize = 0x12C0;
// Set to -1 by the device-type-2 path.
constexpr u32 kDeviceOffsetsMinusOne[] = {21560, 21564, 14936};  // fable2-nx (N&B TU3->Fable 2): 21560->21560, 21564->21564, 14936->14936
constexpr u32 kDeviceTypeNoHardware = 2;
// Copied from the global qword at 0x82DA3478 into every device.
constexpr u32 kDeviceOffsetGlobalQword = 10880;
constexpr u32 kGlobalQwordVa = 0x83321A70;  // fable2-nx (N&B TU3->Fable 2): 0x82DA3478->0x83321A70
// Hardware-path fields: two critical sections, QueryPerformanceFrequency and
// its reciprocal as floats, and 41 words set to -1.
constexpr u32 kDeviceOffsetCriticalSection0 = 14944;  // fable2-nx (N&B TU3->Fable 2): 14944->14944
constexpr u32 kDeviceOffsetCriticalSection1 = 14972;  // fable2-nx (N&B TU3->Fable 2): 14972->14972
constexpr u32 kDeviceOffsetPerfFrequency = 21588;  // fable2-nx (N&B TU3->Fable 2): 21588->21588
constexpr u32 kDeviceOffsetTitleMinusOne = 23380;  // fable2-nx (N&B TU3->Fable 2): 23380->23380
// Import slot holding the address of the kernel's VdGlobalDevice variable.
constexpr u32 kVdGlobalDeviceImportSlot = 0x820009AC;  // fable2-nx (N&B TU3->Fable 2): 0x820007F8->0x820009AC
// The device's gamma (+0x3A84 here: red, green, blue, 256 words each) for the display to pick up (StoreGamma; the
// Swap hook hands it to Video::NoteGameGamma). dmc_devil-nx (527367bb): named once for both (its remap changed the
// two by hand; this was defined after the Swap hook, which used the literal).
constexpr u32 kDeviceOffsetGammaRamp = 0x3A9C;  // fable2-nx (N&B TU3->Fable 2): 0x3A9C->0x3A9C
// SetScalerParameters' copy of the scaler parameters (14 words; the Swap's crop reads its source rect from it when
// the game passes none), and the word StoreGamma ORs 2 into when the ramp changes (InitializePresentationParameters
// sets it to ~0). dmc_devil-nx (527367bb): each named once (its remap changed the Swap's and StoreGamma's by hand).
constexpr u32 kDeviceOffsetScalerParameters = 0x359C;  // fable2-nx (N&B TU3->Fable 2): 0x359C->0x359C
constexpr u32 kDeviceOffsetGammaUpdateFlags = 0x4144;  // fable2-nx (N&B TU3->Fable 2): 0x4144->0x4144
// dmc_devil-nx: the private fields d3d_native.h names too, checked to be one place (equality, not values).
static_assert(kDeviceOffsetFlags == native::off::Flags);
static_assert(kDeviceOffsetFlags2 == native::off::Flags1);
static_assert(kDeviceOffsetFenceCompletion == native::off::FenceCompletion);
static_assert(kDeviceOffsetSideBuffer == native::off::SideBuffer);

constexpr u32 kE_OUTOFMEMORY = 0x8007000Eu;

u32 g_ring_sink = 0;
void RewindSegments(native::Device d);  // port 2179, above KickOff
u32 g_ring_data = 0;
std::atomic<u32> g_ring_data_offset{0};
// Port 1406 (host code round, 2026-12-27): the three words RewindRing gives a device, as the device holds them (guest order), worked
// out once where the sink is made: 0 until then. It runs at every KickOff, Swap and draw that asks for ring space, and
// the device holds these very words nearly always.
struct RingWords {
  u64 ring_and_limit = 0;  // m_pRing, m_pRingLimit
  u32 guarantee = 0;       // m_pRingGuarantee
};
RingWords g_ring_words;
static_assert(native::off::RingLimit == native::off::Ring + 4 && native::off::RingGuarantee == native::off::Ring + 8);

// Device blocks of released devices, for the next Direct3D_CreateDevice (the
// records heap never frees physical blocks). N&B creates and releases a pair
// of no-hardware devices around every section it loads.
std::mutex g_free_devices_mutex;
std::vector<u32> g_free_devices;

void WriteU32(u8 *device_bytes, u32 offset, u32 value) {
  *reinterpret_cast<be_u32 *>(device_bytes + offset) = value;
}

u32 LoadGuestU32(u32 va) {
  const auto *p = GuestPtr<const be_u32>(va);
  return p ? u32(*p) : 0;
}

// The newest fence queued for completion (the title device's).
std::atomic<u32> g_queued_fence{0};

// What CDevice::SetFence (0x82246420) does at a KickOff: the current fence
// covers the work issued so far, and the device moves on to the next. The
// fence completes when the render thread has read that work's data (and
// written its memexport results): until then the game must not reuse it.
// Without completing no resource tagged with a fence would stop being busy.
// Port 1652: 'with_flush': the kick's flush is not queued yet and goes into the ring with the fence, right before it (banjo_renut_checks.h).
void KickFence(u8 *bytes, bool with_flush) {
  const u32 fence = *reinterpret_cast<const be_u32 *>(bytes + d3d::kDeviceOffsetFenceTag);
  const u32 completion = *reinterpret_cast<const be_u32 *>(bytes + kDeviceOffsetFenceCompletion);
  WriteU32(bytes, d3d::kDeviceOffsetFenceTag, fence + 2);
  g_queued_fence.store(fence, std::memory_order_release);
  if (with_flush) [[likely]]
    banjo::renut_gpu::checks::QueueKickFlushAndFence(completion, fence, LastCallback());
  else
    render_thread::QueueFenceCompletion(completion, fence, LastCallback());
}

// IsFencePending's test.
bool FencePending(const u8 *bytes, u32 fence) {
  const u32 tag = *reinterpret_cast<const be_u32 *>(bytes + d3d::kDeviceOffsetFenceTag);
  const u32 completion = *reinterpret_cast<const be_u32 *>(bytes + kDeviceOffsetFenceCompletion);
  const auto *word = GuestPtr<const be_u32>(completion);
  return word && FenceIsPending(tag, fence, u32(*word));
}

// ---------------------------------------------------------------------------
// Device initialisation (N&B's D3D, natively)
// ---------------------------------------------------------------------------

// D3D::XenonGpu_Initialize: the register image's power-on values, everything
// dirty. (Its register writes go into the ring.)
void XenonGpuInitialize(native::Device d) {
  d.SetQ(0x2E30, 0x00000000FFFFFFFFull);  // fable2-nx (N&B TU3->Fable 2): 0x2E38->0x2E30
  for (u32 i = 0; i < 26; ++i)  // texture fetch constants: type 0
    d.SetW(native::off::TextureFetch + i * 24, d.W(native::off::TextureFetch + i * 24) & ~3u);
  for (u32 i = 0; i < 18; ++i) {  // vertex fetch constants: type 1
    const u32 offset = native::off::VertexFetch + i * 8;
    d.SetW(offset, (d.W(offset) & ~3u) | 1);
  }
  d.SetW(0x28BC, 0x20002000);
  d.SetW(0x29D4, 0xFF000);
  d.SetW(0x2A14, 0x10);
  d.SetW(native::off::ClipControl, d.W(native::off::ClipControl) | 0x80000);
  d.SetW(0x2984, 0xE);
  d.SetW(0x2A10, 0xE);
  d.SetW(0x296C, 8);
  d.SetW(0x29D8, 0xFF100);
  d.SetW(0x2954, 4);
  // PA_SU_SC_MODE_CNTL vtx_window_offset_enable: one-tile draws are in screen
  // space (see draw.cpp, ComputeViewport).
  d.SetW(native::off::ModeControl, d.W(native::off::ModeControl) | 0x10000);
  d.SetW(0x28CC, 0xFFFFFF);
  d.SetW(0x29C0, 4);
  d.SetW(0x2A48, 2);
  for (u32 word = 0; word < 5; ++word)
    d.SetPending(word, ~u64(0));
  d.SetW(0x2AA4, 0xE);
}

// D3D::InitializeApiState (0x82641BC8).
void InitializeApiState(native::Device d) {
  const u32 present_interval = d.W(0x351C);  // fable2-nx (N&B TU3->Fable 2): 0x351C->0x351C
  const u32 behavior_flags2 = d.W(0x5DAC);  // fable2-nx (N&B TU3->Fable 2): 0x5DAC->0x5DAC
  native::InitializeStateTables(d);
  // Port 601 (kanelynch-nx's handoff): the device's own declaration at render/draw.h's kDeviceOwnDeclarationBegin, one
  // constant for the field map, the declaration records and this (a port that moves the layout moves all three).
  d.SetW(kDeviceOwnDeclarationBegin, 5);  // fable2-nx (N&B TU3->Fable 2): 0x2FA8->0x2FA0
  d.SetW(kDeviceOwnDeclarationBegin + 4, 1);  // fable2-nx (N&B TU3->Fable 2): 0x2FAC->0x2FA4 (port 601: the declaration's second word)
  native::SetScreenExtentQueryMode(d, 2);  // D3DSEQM_PRECLIP
  d.SetW(0x3090, 2);  // fable2-nx (N&B TU3->Fable 2): 0x3098->0x3090
  d.SetW(0x2FD8, 0x2A23B9);  // fable2-nx (N&B TU3->Fable 2): 0x2FE0->0x2FD8
  d.SetH(0x2FD4, 0);  // fable2-nx (N&B TU3->Fable 2): 0x2FDC->0x2FD4
  d.SetH(0x2FD6, 0);  // fable2-nx (N&B TU3->Fable 2): 0x2FDE->0x2FD6
  d.SetB(0x2FDC, 0);  // fable2-nx (N&B TU3->Fable 2): 0x2FE4->0x2FDC
  d.SetB(0x2FDD, 0);  // fable2-nx (N&B TU3->Fable 2): 0x2FE5->0x2FDD
  d.SetB(0x2FDE, 0);  // fable2-nx (N&B TU3->Fable 2): 0x2FE6->0x2FDE
  d.SetW(0x2FE4, ~0u);  // fable2-nx (N&B TU3->Fable 2): 0x2FEC->0x2FE4
  // Three zero bytes; N&B leaves the fourth from its stack.
  d.SetW(0x2FE8, 0);  // fable2-nx (N&B TU3->Fable 2): 0x2FF0->0x2FE8
  d.SetW(0x2FE0, 0x00FF0000);  // fable2-nx (N&B TU3->Fable 2): 0x2FE8->0x2FE0
  d.SetW(0x2FB8, 1);  // fable2-nx (N&B TU3->Fable 2): 0x2FC0->0x2FB8
  d.SetW(0x2FBC, 0);  // fable2-nx (N&B TU3->Fable 2): 0x2FC4->0x2FBC
  d.SetW(0x2FD0, 0);  // fable2-nx (N&B TU3->Fable 2): 0x2FD8->0x2FD0
  // The default vertex declaration is the device's own, at +0x2FA8.
  d.SetW(d3d::kDeviceOffsetVertexDeclaration, d.va + kDeviceOwnDeclarationBegin);  // fable2-nx (N&B TU3->Fable 2): 0x2FA8->0x2FA0
  d.Dirty(2, 0x80000);
  d.SetW(0x351C, present_interval);  // fable2-nx (N&B TU3->Fable 2): 0x351C->0x351C
  const u32 flags2 = d.W(0x5DAC);  // fable2-nx (N&B TU3->Fable 2): 0x5DAC->0x5DAC
  d.SetW(0x5DAC, (behavior_flags2 & 1) ? (flags2 | 1) : (flags2 & ~1u));  // fable2-nx (N&B TU3->Fable 2): 0x5DAC->0x5DAC
  d.SetW(native::off::PredicationSet, 0);
  native::UpdateTilePredicated(d);
  d.SetW(native::off::Predication, ~0u);
  d.SetW(native::off::RunPredicationState, 0);
  d.SetW(native::off::TilePredication, 0);
  d.SetW(native::off::RunPredication, 0);
  if (!(d.B(native::off::Flags) & native::kFlagsNoHardware))
    native::SetShaderGPRAllocation(d, 0, 0, 0);
}

// sub_82644AC8: the scaler parameters (D3DPRESENT_PARAMETERS +0x60) the
// device keeps. N&B's code then derives the default scaling for the video
// mode and passes it to VdCallGraphicsNotificationRoutines: the display's.
void SetScalerParameters(native::Device d, const be_u32 *scaler) {
  u32 copy[14] = {};
  for (u32 i = 0; i < 6; ++i)
    copy[i] = scaler[i];
  copy[6] = copy[10] = scaler[6] ? 3 : 0;
  for (u32 i = 0; i < 14; ++i)
    d.SetW(kDeviceOffsetScalerParameters + i * 4, copy[i]);  // fable2-nx (N&B TU3->Fable 2): 0x359C->0x359C
  d.SetB(native::off::Flags2, d.B(native::off::Flags2) | 0x10);
}

void SetGammaRamp(native::Device d, const u16 *ramp);
void SetPWLGamma(native::Device d, const u16 *pwl);

// Port 2250 (sonic-free-riders-nx, boraeskicioglu, 2026-12-30): where the console's scaler puts this front buffer on the screen
// (backend/scanout_rules.h): by the parameters Swap is given or, without them, the device's copy of the presentation parameters'.
// None when the picture is a part of the buffer that port 169 (off) would cut out, and when the game's screen was widened.
struct ScreenSize {
  u32 w = 0, h = 0;
};
static ScreenSize g_screen_size;  // the display mode's, as the device was told it
static ScreenBox BoxOfSwap(u32 device_va, u32 front_buffer, u32 parameters, bool crop) {
  const u32 at = parameters ? parameters : device_va ? device_va + kDeviceOffsetScalerParameters : 0;
  const auto *const p = at ? GuestPtr<const be_u32>(at) : nullptr;
  const auto *const header = front_buffer ? GuestPtr<const d3d::BaseTexture>(front_buffer) : nullptr;
  if (!p || !header || GuestScreenWidth() != 1280)
    return {};
  const u32 rect[4] = {p[0], p[1], p[2], p[3]};
  const u32 size = header->Format.dword[2];  // (a 2D texture's: width - 1 in bits 0-12, height - 1 in bits 13-25)
  if (!crop && !SourceIsWhole(rect, (size & 0x1FFF) + 1, ((size >> 13) & 0x1FFF) + 1)) [[unlikely]]
    return {};
  return ScalerBox(p[4], p[5], g_screen_size.w, g_screen_size.h);
}

// BOOL D3D::InitializePresentationParameters(CDevice*, D3DPRESENT_PARAMETERS*)
// [0x82641EA8]: the video mode, the automatic back/depth buffers and the
// presentation state. N&B's parameters (sub_823BB980) disable the automatic
// front buffer and depth buffer and ask for the back buffer.
bool InitializePresentationParameters(native::Device d, u32 parameters_va) {
  const auto *p = GuestPtr<const be_u32>(parameters_va);
  if (!p)
    return false;
  const u32 width = p[0];
  const u32 height = p[1];
  const u32 back_format = p[2];
  const u32 multisample = p[4];
  const u32 depth_format = p[10];
  u32 front_format = p[16];
  // The front buffer format, as the scanout reads it.
  if (front_format == 0 || front_format == 0x28280186u)
    front_format = 0x28280106u;
  else if (front_format == 0x18280186u)
    front_format = 0x18280106u;
  else if (front_format == 0x282801B6u)
    front_format = 0x28280136u;
  else if (front_format == 0x182801B6u)
    front_format = 0x18280136u;

  rex::system::X_VIDEO_MODE mode{};
  rex::kernel::xboxkrnl::VdQueryVideoMode(&mode);
  d.SetW(0x5428, u32(mode.display_width));  // fable2-nx (N&B TU3->Fable 2): 0x5428->0x5428
  d.SetW(0x5430, u32(mode.display_width));  // fable2-nx (N&B TU3->Fable 2): 0x5430->0x5430
  d.SetW(0x5434, u32(i64(float(mode.refresh_rate) + 0.5f)));  // fable2-nx (N&B TU3->Fable 2): 0x5434->0x5434
  d.SetW(0x542C, u32(mode.display_height));  // fable2-nx (N&B TU3->Fable 2): 0x542C->0x542C
  g_screen_size = {u32(mode.display_width), u32(mode.display_height)};  // port 2250

  // Port 951 (hydro-thunder-nx): a game that does not disable the automatic front buffer gets one (renut_auto_front_buffer).
  switch (native::AutoFrontBufferRule(REXCVAR_GET(renut_auto_front_buffer), p[15], width, height)) {
    case native::AutoFrontBufferAction::kNone:
      break;
    case native::AutoFrontBufferAction::kMake: {
      const u32 front = native::CreateTexture(width, height, 1, 1, 0, front_format, 0, 3);
      if (front)
        d.SetW(native::off::AutoFrontBuffer, front);
      else  // no memory for it: the device goes on without one, as before this port
        RGPU_ERROR("InitializePresentationParameters: CreateTexture(AutoFrontBuffer) failed ({}x{} fmt={:#x})", u32(width),
                   u32(height), front_format);
      break;
    }
    case native::AutoFrontBufferAction::kSkipped:
      RGPU_ERROR("InitializePresentationParameters: an automatic front buffer is not made (renut_auto_front_buffer off, or {}x{})",
                 u32(width), u32(height));
      break;
  }
  if (!p[14]) {  // DisableAutoBackBuffer
    const u32 surface = native::CreateSurface(width, height, back_format, multisample, 0);
    if (!surface)
      return false;
    d.SetW(native::off::AutoBackBuffer, surface);
    native::SetRenderTarget(d, 0, surface);
  }
  if (p[9]) {  // EnableAutoDepthStencil
    const u32 surface = native::CreateSurface(width, height, depth_format, multisample, 0);
    if (!surface)
      return false;
    d.SetW(native::off::AutoDepthStencil, surface);
    native::SetDepthStencilSurface(d, surface);
  }
  for (u32 i = 0; i < 0x7C / 4; ++i)
    d.SetW(0x34E8 + i * 4, p[i]);  // fable2-nx (N&B TU3->Fable 2): 0x34E8->0x34E8
  if ((front_format & 0x3FFC0000u) != 0x24900000u)
    d.SetW(0x3528, (front_format & 0x3F) | 0x28280100u);  // fable2-nx (N&B TU3->Fable 2): 0x3528->0x3528
  SetScalerParameters(d, p + 0x60 / 4);
  // The default gamma: linear, as a piecewise-linear ramp for the front
  // buffer formats 7 and 0x36 (0x32 counts as 6).
  u32 gamma_format = front_format & 0x3F;
  if (gamma_format == 0x32)
    gamma_format = 6;
  else if (gamma_format == 7)
    gamma_format = 0x36;
  u16 ramp[768];
  if (gamma_format == 7 || gamma_format == 0x36) {
    for (u32 k = 0; k < 128; ++k) {
      const u16 base = u16((0xFFFFu * k) / 0x7F);
      const u16 delta = u16((0xFFFFu * (k + 1)) / 0x7F - base);
      for (u32 c = 0; c < 3; ++c) {
        ramp[c * 256 + k * 2] = base;
        ramp[c * 256 + k * 2 + 1] = delta;
      }
    }
    SetPWLGamma(d, ramp);
  } else {
    for (u32 i = 0; i < 256; ++i) {
      const u16 value = u16((((0x3FFu * i) / 0xFF) & 0x3FF) << 6);
      ramp[i] = ramp[256 + i] = ramp[512 + i] = value;
    }
    SetGammaRamp(d, ramp);
  }
  d.SetW(kDeviceOffsetGammaUpdateFlags, ~0u);  // fable2-nx (N&B TU3->Fable 2): 0x4144->0x4144
  return true;
}

// The hardware path (D3D__InitializeHardwareDevice 0x82642300) minus the GPU:
// the device becomes the one D3D internals find through VdGlobalDevice, and
// gets the presentation state and per-device fields they read.
bool InitializeTitleDevice(native::Device d, u32 present_parameters) {
  RtlInitializeCriticalSection(d.va + kDeviceOffsetCriticalSection0);
  RtlInitializeCriticalSection(d.va + kDeviceOffsetCriticalSection1);
  d.SetW(16712, 0);  // fable2-nx (N&B TU3->Fable 2): 16712->16712

  // D3D reads the device through the kernel's VdGlobalDevice from any thread
  // (resource locks, blockers).
  if (const u32 global = LoadGuestU32(kVdGlobalDeviceImportSlot))
    *GuestPtr<be_u32>(global) = d.va;

  const float frequency = float(KeQueryPerformanceFrequency());
  const float period = frequency > 0.0f ? 1.0f / frequency : 0.0f;
  d.SetF(kDeviceOffsetPerfFrequency, frequency);
  d.SetF(kDeviceOffsetPerfFrequency + 4, period);
  for (u32 i = 0; i < 41; ++i)
    d.SetW(kDeviceOffsetTitleMinusOne + i * 4, 0xFFFFFFFFu);

  // pgr3-nx (2026-12-01): the game's PresentationInterval (D3DPRESENT_PARAMETERS +52; PGR3 sub_821B53A8 stores 2 there)
  // for frame_cap "Game" (katamari_keys.cpp): Renut presents at the display's pace whatever the game asks.
  if (present_parameters)
    renutSetPresentationInterval(LoadGuestU32(present_parameters + 52));
  return !present_parameters || InitializePresentationParameters(d, present_parameters);
}

// D3D's CDevice teardown (0x82642568) for our devices: they carry the
// no-hardware flag, which skips everything but unbinding. The side buffer is
// part of our device block, and N&B never gives a device a query block.
void UninitializeDevice(native::Device d) {
  if (d.W(native::off::Ring))
    native::UnsetAll(d);
}

// HRESULT Direct3D_CreateDevice(UINT Adapter, D3DDEVTYPE DeviceType, void *pUnused,
//     DWORD BehaviorFlags, D3DPRESENT_PARAMETERS *pPresentParameters,
//     IDirect3DDevice9 **ppReturnedDeviceInterface)   [0x82634990]
// N&B creates two: type 1 (the title's rendering device) and type 2 (D3D's
// own no-hardware device, which N&B keeps alongside).
u32 Direct3D_CreateDevice_hook(u32 /*adapter*/, u32 device_type, u32 /*unused*/,
                               u32 behavior_flags, u32 present_parameters,
                               mapped_u32 out_device) {
#if defined(__SWITCH__)
  // S4ep2-XBLA-nx (s4ep2_prepare_shaders_list, banjo_renut_deko3d.h): the listed shader variants made ready before the game
  // draws, on its thread (once; nothing with the key empty). banjo_renut_deko3d.cpp is in the Switch build only.
  banjo::renut_gpu::deko3d::PrepareListedVariants();
#endif
  if (out_device)
    *out_device = 0u;

  // Every D3D object the renderer creates from here on lives in this heap.
  if (!records::Init())
    return kE_OUTOFMEMORY;

  // The device, its side buffer and fence word share one block of our own
  // guest memory (64 KiB aligned, so each part keeps its 0x80 alignment).
  static_assert(d3d::kDeviceAllocSize % d3d::kDeviceAlignment == 0);
  constexpr u32 kFenceOffset = d3d::kDeviceAllocSize + ((kSideBufferSize + 0x7F) & ~0x7Fu);
  constexpr u32 kBlockSize = kFenceOffset + 0x80;
  u32 block_va = 0;
  {
    std::lock_guard lock(g_free_devices_mutex);
    if (!g_free_devices.empty()) {
      block_va = g_free_devices.back();
      g_free_devices.pop_back();
    }
  }
  if (!block_va)
    block_va = records::AllocPhysicalBlock(kBlockSize);
  const u32 device_va = block_va;
  const u32 side_buffer_va = block_va ? device_va + d3d::kDeviceAllocSize : 0;
  const u32 fence_va = block_va ? device_va + kFenceOffset : 0;
  if (!g_ring_sink) {
    g_ring_sink = records::AllocPhysicalBlock(RingSinkSize());
    if (g_ring_sink) {  // port 1406
      const be_u32 words[2] = {g_ring_sink, g_ring_sink + RingSinkSize()};
      std::memcpy(&g_ring_words.ring_and_limit, words, sizeof(words));
      const be_u32 guarantee = g_ring_sink + RingSinkSize() - kRingSinkGuaranteeMargin;
      std::memcpy(&g_ring_words.guarantee, &guarantee, sizeof(guarantee));
    }
  }
  if (!g_ring_data)
    g_ring_data = records::AllocPhysicalBlock(kRingDataSize);
  if (!device_va || !g_ring_sink || !g_ring_data) {
    RGPU_ERROR("Direct3D_CreateDevice: guest allocation failed");
    return kE_OUTOFMEMORY;
  }
  std::memset(GuestPtr<u8>(device_va), 0, kBlockSize);
  std::memset(GuestPtr<u8>(g_ring_sink), 0, RingSinkSize());

  const native::Device d = native::DeviceOf(device_va);
  auto *device = GuestPtr<d3d::Device>(device_va);
  auto *bytes = d.bytes;
  const bool title_device = device_type != kDeviceTypeNoHardware;
  device->m_ReferenceCount = 1u;
  // Fields every device gets.
  WriteU32(bytes, kDeviceOffsetGlobalQword, LoadGuestU32(kGlobalQwordVa));
  WriteU32(bytes, kDeviceOffsetGlobalQword + 4, LoadGuestU32(kGlobalQwordVa + 4));
  WriteU32(bytes, d3d::kDeviceOffsetCreationThreadId, GuestGetCurrentThreadId());
  WriteU32(bytes, d3d::kDeviceOffsetIsTitleProcess, 0);  // KeGetCurrentProcessType() != 2
  WriteU32(bytes, kDeviceOffsetSideBuffer, side_buffer_va);
  WriteU32(bytes, kDeviceOffsetFenceCompletion, fence_va);
  if (title_device && REXCVAR_GET(renut_fence_tag_start)) {  // port 1319
    if (auto *completion = GuestPtr<be_u32>(fence_va)) {
      completion[0] = CompletedBefore(kFirstFenceTag);
      WriteU32(bytes, d3d::kDeviceOffsetFenceTag, kFirstFenceTag);
    }
  }
  if (title_device) {
    // The original's default when no ring configuration is requested.
    if (!(behavior_flags & 0x100) && !(behavior_flags & 0x3F000000))
      behavior_flags |= 0xC000000;
    WriteU32(bytes, d3d::kDeviceOffsetBehaviorFlags, behavior_flags);
    // dmc_devil-nx (527367bb): kDeviceOffsetsMinusOne's first two (21532, 21536), not copies of them.
    WriteU32(bytes, kDeviceOffsetsMinusOne[0], 0xFFFFFFFFu);  // fable2-nx (N&B TU3->Fable 2): 21560->21560
    WriteU32(bytes, kDeviceOffsetsMinusOne[1], 0xFFFFFFFFu);  // fable2-nx (N&B TU3->Fable 2): 21564->21564
  } else {
    for (u32 offset : kDeviceOffsetsMinusOne)
      WriteU32(bytes, offset, 0xFFFFFFFFu);
  }
  // Both run without GPU hardware: no hardware setup in the API state, and
  // fences complete as they are written.
  bytes[kDeviceOffsetFlags] |= kDeviceFlagNoHardware;
  bytes[kDeviceOffsetFlags2] |= kDeviceFlagImmediateFences;
  native::RewindRing(d);
  RewindSegments(d);  // port 2179

  XenonGpuInitialize(d);
  if (title_device && !InitializeTitleDevice(d, present_parameters)) {
    RGPU_ERROR("Direct3D_CreateDevice: InitializePresentationParameters failed");
    return kE_OUTOFMEMORY;
  }
  InitializeApiState(d);
  if (title_device)
    native::ResetAllState(d);
  native::RewindRing(d);
  // From here the title device's fences complete on the render thread
  // (KickFence). The no-hardware device only records command buffers.
  if (title_device)
    bytes[kDeviceOffsetFlags2] &= u8(~kDeviceFlagImmediateFences);
  else
    native::TrackDeviceTouches(device_va);  // banjo-nx (2026-10-26, banjo_renut_tags): a recording device

  if (out_device)
    *out_device = device_va;
  if (title_device)
    Video::SetGuestDevice(device_va);
  RGPU_INFO("Guest D3D device (type {}) created at {:#010x}", device_type, device_va);
  return 0;  // S_OK
}

// ULONG D3DDevice_Release(D3DDevice*) [0x82634AE8]
// As the original, but on the last release the device block goes back to our
// free list instead of N&B's heap (the original frees the side buffer and the
// raw allocation Direct3D_CreateDevice kept at device - 4).
u32 D3DDevice_Release_hook(u32 device_va) {
  auto *device = GuestPtr<d3d::Device>(device_va);
  if (!device)
    return 0;
  const u32 count = device->m_ReferenceCount;
  if (count != 1) {
    device->m_ReferenceCount = count - 1;
    return count - 1;
  }
  FlushDeferredVertices(device_va);
  vblank::ForgetDevice(device_va);  // port 1106
  UninitializeDevice(native::DeviceOf(device_va));
  device->m_ReferenceCount = 0u;
  RGPU_INFO("Guest D3D device at {:#010x} released", device_va);
  // The title device stays the renderer's until another replaces it.
  if (device_va != Video::GuestDevice()) {
    std::lock_guard lock(g_free_devices_mutex);
    g_free_devices.push_back(device_va);
  }
  return 0;
}

// The GPU starts on the kicked draws: the guest buffers they read are read
// then (FlushVertexFillsLocked), before the fence tells the game it may reuse
// them. Memexport results reach guest memory later, once the GPU has finished
// the frame (detail::CompleteMemExportsLocked); draws that read them sooner
// wait for them (DrawStateLocked).
// (Port 1409: the device it looked for is the caller's too, whose next step is RewindRing.)
native::Device KickDevice(d3d::Device *device, u32 device_va) {
  native::CodeStep(native::CodeSite::kKick);  // port 1720
  FlushDeferredVertices(device_va);
  // banjo-nx (package 27c): the texture fills too (they were read at the submit, after this fence had let the game
  // rewrite them).
  KickFence(reinterpret_cast<u8 *>(device), banjo::renut_gpu::checks::KickFlushWaits());
  native::Device d = native::DeviceOf(device_va);
  d.Touch(d3d::kDeviceOffsetFenceTag);  // banjo-nx (2026-10-26, banjo_renut_tags)
  return d;
}

// Port 2179 (naughty-bear-nx 4680d612, 2026-12-20): while a frame is tiled D3D puts its packets into segments of 4 KB that hang on the device
// (native::off::SegmentWrite: where the next word goes, and its limit). BeginTiling and EndTiling are hooked, so none is ever made; but a function
// of D3D's that no hook replaces (BeginZPass and EndZPass, ports 2008 and 2179, in a game that calls them) still writes there. With both words 0
// its room check fails and it asks for a segment, which this device was never set up to give: in Naughty Bear the pointer was left at 8 and the
// limit at 0xFFFFFFFC, so it wrote upward from guest address 0 and never asked again. The PC let it; the console has 2 MB mapped there, and the
// first level ended at 0x00200000. The two words point into the ring sink now, as the ring's do, from the device's making on and again at each
// KickOff. Nothing reads what is written.
REXCVAR_DEFINE_BOOL(renut_segment_sink, true, "Renut",
                    "The packets that D3D code without a hook writes while a frame is tiled go to memory of their own, like the ring's; "
                    "without it they went to guest address 0 and up, which ends the game on the console after 2 MB. false: as before. "
                    "Nothing changes in a game that writes none")
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);
void RewindSegments(native::Device d) {
  if constexpr (native::off::SegmentWrite != 0) {
    static const bool on = REXCVAR_GET(renut_segment_sink);
    if (!on || !d || !g_ring_sink)
      return;
    const u32 begin = g_ring_sink, end = begin + RingSinkSize() - kRingSinkGuaranteeMargin;
    const u32 write = d.W(native::off::SegmentWrite), limit = d.W(native::off::SegmentWrite + 4);
    if (write == begin && limit == end) [[likely]]
      return;
    static std::atomic<bool> said{false};
    if (limit == end && !said.exchange(true, std::memory_order_relaxed))
      RGPU_INFO("[renut] D3D code of the game's without a hook wrote {} bytes of a tiled frame's packets (renut_segment_sink): look for BeginZPass "
                "and EndZPass, or another function that stores at device +{:#x}", write - begin, native::off::SegmentWrite);
    d.SetW(native::off::SegmentWrite, begin);
    d.SetW(native::off::SegmentWrite + 4, end);
  }
}

// PRING CDevice::KickOff() [0x821DFFF0]: hand the ring to the GPU. Nothing
// consumes it here, so rewind it and return the new write pointer. A device
// recording a command buffer (N&B records on worker threads with no-hardware
// devices) would chain its segment into the buffer; its draws are recorded on
// the host (command_buffers.h), so it only rewinds.
u32 KickOff_hook(u32 device_va) {
  auto *device = GuestPtr<d3d::Device>(device_va);
  if (!device)
    return 0;
  RewindSegments(native::DeviceOf(device_va));  // port 2179
  if (IsRecordingCommandBuffer(device_va)) {
    native::RewindRing(native::DeviceOf(device_va));
  } else {
    RunReadyCallbacks();
    native::RewindRing(KickDevice(device, device_va));
  }
  return device->m_pRing;
}

// void CDevice::KickOffSegment() [0x821DFC08]
void KickOffSegment_hook(u32 device_va) {
  auto *device = GuestPtr<d3d::Device>(device_va);
  if (!device)
    return;
  RewindSegments(native::DeviceOf(device_va));  // port 2179
  native::RewindRing(IsRecordingCommandBuffer(device_va) ? native::DeviceOf(device_va) : KickDevice(device, device_va));
}

// PRING CDevice::BeginRingBig(DWORD Count) [0x821C7360]: room for Count
// dwords, kicking when the segment is full.
u32 BeginRingBig_hook(u32 device_va, u32 count) {
  const native::Device d = native::ReadDevice(device_va);
  if (!d)
    return 0;
  if (d.W(native::off::Ring) + count * 4 > d.W(native::off::RingLimit))
    native::RewindRing(native::DeviceOf(device_va));
  return d.W(native::off::Ring);
}

// PRING CDevice::BeginRingManual() [0x82A6DD88]
u32 BeginRingManual_hook(u32 device_va) {
  const native::Device d = native::ReadDevice(device_va);
  return d ? d.W(native::off::Ring) : 0;
}

// Inline data space (vertex data of inline draws, clear rects): scratch that
// nothing reads, handed out in a circle.
u32 RingData(u32 bytes, u32 alignment) {
  if (!g_ring_data || bytes > kRingDataSize / 2)
    return 0;
  if (alignment < 4 || (alignment & (alignment - 1)))
    alignment = 4;
  u32 offset = g_ring_data_offset.fetch_add(bytes + alignment, std::memory_order_relaxed);
  offset %= kRingDataSize / 2;
  offset = (offset + alignment - 1) & ~(alignment - 1);
  return g_ring_data + offset;
}

// void *D3D::RingBufferDeviceAllocate(CDevice*, DWORD Flags, DWORD *pSize,
//     DWORD Alignment) [0x821FC4B8]
u32 RingBufferDeviceAllocate_hook(u32 /*device*/, u32 /*flags*/, mapped_u32 size, u32 alignment) {
  return size ? RingData(u32(*size), alignment) : 0;
}

// void *CDevice inline data allocation (sub_821FC318): from the ring, or from
// the allocator of the command buffer being recorded.
u32 AllocateInlineData_hook(u32 /*device*/, u32 dwords, u32 alignment) {
  return RingData(dwords * 4, alignment);
}

// HRESULT D3DDevice_SetRingBufferParameters(D3DDevice*,
//     const D3DRING_BUFFER_PARAMETERS*) [0x82640090]: would replace the ring
// (and our sink) with a freshly allocated one.
u32 D3DDevice_SetRingBufferParameters_hook(u32 /*device*/, u32 /*parameters*/) {
  return 0;  // S_OK
}

// sasrt-nx (2026-12-03, Carrier Zone: the game thread waited on fences 160-800 ms a second, ~1 a frame; Ocean View and
// Snaking Skies ~7 a second): sasrt_diag_fence_callers groups the waits that waited by the blocker type and the guest's
// return address with the two callers above it (the stack's back chain), and every 10 s logs the costliest.
// Port 563 (fnv-nx, CypherNoodle/FNV-NX at e9e53ce): BlockOnFence_hook's wait counts progress from before its check.
REXCVAR_DEFINE_BOOL(renut_fence_wait_snapshot, true, "Renut",
                    "Port 563 (fnv-nx): a fence wait (BlockOnFence) counts the render thread's progress from before it "
                    "checks the fence, so a fence completed between the check and the wait ends the wait at once "
                    "instead of after its 2 ms. false: counted as the wait starts (as before)");
REXCVAR_DEFINE_BOOL(sasrt_diag_fence_callers, false, "SASRT/Diagnostics",
                    "Every 10 s: the fence waits (CDevice::BlockOnFence) that waited, by blocker type and guest caller "
                    "(return address and two callers above), with their count, time and how many fences were queued "
                    "after the waited one")
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);
struct FenceCallerStat {
  uint64_t n = 0;
  double ms = 0.0, worst = 0.0;
  int64_t behind = 0;
};
std::mutex g_fence_callers_mutex;
std::unordered_map<uint64_t, FenceCallerStat> g_fence_callers;  // key: type << 56 | lr1 hash ^ lr
std::unordered_map<uint64_t, std::array<u32, 4>> g_fence_caller_names;
std::chrono::steady_clock::time_point g_fence_callers_next{};
// (Port 1409: BlockOnFence_hook asks for the switch; the rest is out of its way.)
[[gnu::always_inline]] inline bool FenceCallersOn() {
  static std::atomic<int8_t> on_slot{0};  // port 1178
  return ::rex::LatchedFlag(on_slot, [] { return bool(REXCVAR_GET(sasrt_diag_fence_callers)); });
}
[[gnu::cold, gnu::noinline]] void NoteFenceCaller(u32 type, u32 fence, double ms) {
  u32 lr = 0, c1 = 0, c2 = 0;
  if (auto *ts = rex::runtime::ThreadState::Get()) {
    const PPCContext &c = *ts->context();
    lr = u32(c.lr);
    u32 sp = c.r1.u32;
    for (int i = 0; i < 2 && sp; ++i) {
      const auto *back = GuestPtr<const be_u32>(sp);
      if (!back)
        break;
      const u32 b = *back;
      // Port 517: the back chain only upwards and within 1 MB (one thread's stack): a garbage link is not followed into
      // memory that may not be mapped.
      if (!b || b <= sp || b - sp > (1u << 20))
        break;
      const auto *saved = GuestPtr<const be_u32>(b - 8);
      (i == 0 ? c1 : c2) = saved ? u32(*saved) : 0;
      sp = b;
    }
  }
  const uint64_t key = (uint64_t(type & 0xFF) << 56) ^ (uint64_t(lr) << 24) ^ (uint64_t(c1) * 0x9E3779B1u) ^ c2;
  const int64_t behind = int64_t(int32_t(g_queued_fence.load(std::memory_order_relaxed) - fence));
  std::lock_guard lock(g_fence_callers_mutex);
  FenceCallerStat &s = g_fence_callers[key];
  ++s.n;
  s.ms += ms;
  s.worst = std::max(s.worst, ms);
  s.behind = std::max<int64_t>(s.behind, behind);
  g_fence_caller_names[key] = {type, lr, c1, c2};
  const auto now = std::chrono::steady_clock::now();
  if (now < g_fence_callers_next)
    return;
  g_fence_callers_next = now + std::chrono::seconds(10);
  std::vector<std::pair<uint64_t, FenceCallerStat>> v(g_fence_callers.begin(), g_fence_callers.end());
  std::sort(v.begin(), v.end(), [](const auto &a, const auto &b) { return a.second.ms > b.second.ms; });
  std::string out;
  for (size_t i = 0; i < v.size() && i < 8; ++i) {
    const auto &nm = g_fence_caller_names[v[i].first];
    out += fmt::format("{}type {} lr {:08X} < {:08X} < {:08X}: {} waits {:.1f} ms (worst {:.1f}), up to {} fences behind",
                       i ? "; " : "", nm[0], nm[1], nm[2], nm[3], v[i].second.n, v[i].second.ms, v[i].second.worst,
                       v[i].second.behind);
  }
  RGPU_INFO("[sasrt] fence waits by caller, 10 s (sasrt_diag_fence_callers): {}", out.empty() ? "none" : out);
  g_fence_callers.clear();
  g_fence_caller_names.clear();
}

// void CDevice::BlockOnFence(DWORD Fence, CBlocker::Type, BOOL NoKick)
// [0x8225D370]: every fence wait (D3DDevice_BlockOnFence, resource locks and
// destruction, InvalidateConstants). As the original: kick the fence if no
// KickOff has covered it yet, then wait for it, here for the render thread to
// complete it (KickFence).
// The original polls through CBlocker::Check, which after 5 s without
// progress dumps the GPU's registers and traps.
u32 BlockOnFence_hook(u32 device_va, u32 fence, u32 type, u32 /*no_kick*/) {
  banjo::renut_gpu::CountFenceQuery();  // banjo-nx (package 27c): the stream checks' design
  auto *bytes = GuestPtr<u8>(device_va);
  if (!bytes || !FencePending(bytes, fence))
    return 0;
  // Devices with immediate fences (the command buffer recorders) complete
  // theirs as they write them; the original returns at once for them too.
  if (bytes[kDeviceOffsetFlags2] & kDeviceFlagImmediateFences)
    return 0;
  const bool covered =
      int32_t(fence - g_queued_fence.load(std::memory_order_acquire)) <= 0;
  if (!covered) {
    if (*reinterpret_cast<const be_u32 *>(bytes + kDeviceOffsetInKickOff))
      return 0;
    KickOff_hook(device_va);
  }
  // The fence may wait for callbacks, which this thread runs as the render
  // thread reaches them.
  const auto waiting = std::chrono::steady_clock::now();
  const bool hb_census = ::renut::gpu::host_batch::CensusOn();  // blur-nx (2026-11-18, the census's #8)
  const uint64_t hb_t0 = hb_census ? ::renut::gpu::host_batch::Ticks() : 0;
  // port 563 (fnv-nx)
  static std::atomic<int8_t> snapshot_slot{0};  // port 1178
  const bool snapshot = ::rex::LatchedFlag(snapshot_slot, [] { return bool(REXCVAR_GET(renut_fence_wait_snapshot)); });
  for (;;) {
    // Port 563: the count before the check, so a completion between the check and the wait is seen.
    const uint64_t progress = snapshot ? render_thread::FenceProgress() : 0;
    RunReadyCallbacks();
    if (!FencePending(bytes, fence))
      break;
    const bool running = snapshot ? render_thread::WaitForFenceProgress(progress, std::chrono::milliseconds(2))
                                  : render_thread::WaitForFenceProgress(std::chrono::milliseconds(2));
    if (!running)
      break;  // no render thread: nothing would complete it
  }
  if (hb_census) {
    ::renut::gpu::host_batch::Add(::renut::gpu::host_batch::kFenceWaits);
    ::renut::gpu::host_batch::Add(::renut::gpu::host_batch::kFenceWaitTicks, ::renut::gpu::host_batch::Ticks() - hb_t0);
    if (!covered)
      ::renut::gpu::host_batch::Add(::renut::gpu::host_batch::kFenceWaitsKicked);
  }
  const double waited_ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - waiting).count();
  renut::frame_stats::OnGameThreadWait(waited_ms);
  if (FenceCallersOn()) [[unlikely]]
    NoteFenceCaller(type, fence, waited_ms);  // sasrt-nx (2026-12-03, sasrt_diag_fence_callers)
  return 0;
}

// BOOL D3DDevice_IsFencePending(DWORD Fence) [0x8225D468]: on the device D3D
// finds through VdGlobalDevice; the current fence is kicked first. Games
// poll it, and the fence may be waiting for callbacks only a guest thread can
// run.
u32 IsFencePending_hook(u32 fence) {
  banjo::renut_gpu::CountFenceQuery();  // banjo-nx (package 27c): the stream checks' design
  RunReadyCallbacks();
  if (!fence)
    return 0;
  const u32 device_va = native::GlobalDevice();
  auto *bytes = GuestPtr<u8>(device_va);
  if (!bytes)
    return 0;
  if (fence == *reinterpret_cast<const be_u32 *>(bytes + d3d::kDeviceOffsetFenceTag))
    KickOff_hook(device_va);
  return FencePending(bytes, fence) ? 1 : 0;
}

// BOOL CBlocker::Check() [0x82634740]: one poll of a D3D wait for the GPU
// (ring space, fence markers, streaming). Fence waits no longer come here
// (BlockOnFence_hook); nothing on the host advances the others.
u32 CBlocker_Check_hook(u32 /*blocker*/) {
  return 0;
}

// ---------------------------------------------------------------------------
// Command buffers
// ---------------------------------------------------------------------------

// D3DCommandBuffer fields.
constexpr u32 kBufferFence = 0x08;
constexpr u32 kBufferInheritTags = 0x18;  // D3DTAGCOLLECTION
constexpr u32 kBufferSetTags = 0x40;      // its copy
constexpr u32 kBufferFlags = 0x6C;        // low nibble: state (2 recording, 1 done, 7 out of memory)
constexpr u32 kBufferFixedMemory = 0x98;  // memory the caller gave it, or 0 for its allocator
constexpr u32 kBufferAllocatorSize = 0xA8;

// D3D::ConfigureForOnePassZPass(CDevice*, BOOL, DWORD TileCount, DWORD Width)
// [0x82641360]: the EDRAM layout of a buffer recorded for a one-pass Z pass.
void ConfigureForOnePassZPass(native::Device d, bool flag, u32 tile_count, u32 width) {
  u8 flags3 = d.B(native::off::Flags3) | 0x20;
  if (flag)
    flags3 |= 0x10;
  d.SetB(native::off::Flags3, flags3);
  const u32 msaa = d.H(native::off::SurfaceInfo) & 3;
  u32 tile_height = 8, tile_width = 32, unit = 80;
  if (msaa == 0) {
    tile_height = 16;
  } else if (msaa != 1) {
    tile_width = 16;
    unit = 40;
  }
  const u32 pitch = (tile_width + width - 1) & ~(tile_width - 1);
  const u32 tiles_per_row = pitch / tile_width;
  for (u32 i = 0; i < tile_count; ++i) {
    const u32 x = d.W(native::off::TileOrigins + i * 8);
    const u32 y = d.W(native::off::TileOrigins + i * 8 + 4);
    d.SetW(native::off::OnePassTileIndex + i * 4, (y / tile_height) * tiles_per_row + x / tile_width);
  }
  d.SetW(native::off::OnePassPitch, pitch);  // port 1099: named (d3d_native.h)
  d.SetW(native::off::SurfaceInfo, native::Insert(d.W(native::off::SurfaceInfo), pitch, 18, 14));
  d.Dirty(2, 0x100);
  d.SetW(native::off::OnePassSurfacePitch, ((unit + width - 1) / unit) * unit);
  u64 predicated = d.Q(native::off::PredicatedPending2);
  if ((d.B(native::off::Flags3) & 0x20) || (d.W(0x2E4C) & 0xE0000) != 0x40000)  // fable2-nx (N&B TU3->Fable 2): 0x2E54->0x2E4C
    predicated |= 0x100;
  else
    predicated &= ~u64(0x100);
  d.SetQ(native::off::PredicatedPending2, predicated);
}

// HRESULT D3DDevice_BeginCommandBuffer(D3DDevice*, D3DCommandBuffer*, DWORD Flags,
//     const D3DTAGCOLLECTION *pInheritTags, const D3DRECT *pTilingRects,
//     DWORD TileCount) [0x826291F0] (TU3's build dropped the unused
// pPersistTags before pTilingRects)
// The device records into the buffer: the draws on the host (command_buffers.h),
// so the buffer's segments and the reset of their allocator are left out.
u32 D3DDevice_BeginCommandBuffer_hook(u32 device_va, u32 command_buffer, u32 flags,
                                      u32 inherit_tags, u32 tiling_rects, u32 tile_count) {
  // A Begin*Vertices draw recorded into the previous buffer.
  FlushDeferredVertices(device_va);
  native::Device d = native::DeviceOf(device_va);
  auto *buffer = GuestPtr<be_u32>(command_buffer);
  if (!d || !buffer)
    return 0;
  auto bw = [buffer](u32 offset) -> be_u32 & { return buffer[offset / 4]; };
  bw(kBufferFlags) = native::Insert(bw(kBufferFlags), 2, 0, 4);
  if (const u32 fence = bw(kBufferFence)) {
    ::renut::gpu::census::Scope fence_scope(::renut::gpu::census::kBeginCbFence);  // blur-nx (2026-11-17, audit #22)
    native::BlockOnFence(native::GlobalDevice(), fence);
    bw(kBufferFence) = 0u;
  }
  d.SetW(native::off::CommandBuffer, command_buffer);
  PlainDrawsWhileRecording(device_va, true);  // port 1637
  bw(kBufferFlags) = u32(bw(kBufferFlags)) & ~0x70u;
  for (u32 offset : {0x7Cu, 0x80u, 0x84u, 0x70u, 0x90u, 0x74u, 0x78u})
    bw(offset) = 0u;
  d.SetW(0x3A50, 8);  // fable2-nx (N&B TU3->Fable 2): 0x3A50->0x3A50
  d.SetB(native::off::Flags1, d.B(native::off::Flags1) & 0xDF);
  d.SetW(0x3A44, 0);  // fable2-nx (N&B TU3->Fable 2): 0x3A44->0x3A44
  d.SetW(0x3A40, bw(kBufferAllocatorSize));  // fable2-nx (N&B TU3->Fable 2): 0x3A40->0x3A40
  for (u32 offset = 0x34D0; offset <= 0x34E4; offset += 4)  // fable2-nx (N&B TU3->Fable 2): 0x34D0->0x34D0, 0x34E4->0x34E4
    d.SetW(offset, 0);
  native::RewindRing(d);

  // The tags the buffer inherits (none set unless given) and its copy.
  auto *tags = GuestPtr<const be_u64>(inherit_tags);
  auto *own = reinterpret_cast<be_u64 *>(reinterpret_cast<u8 *>(buffer) + kBufferInheritTags);
  auto *own_copy = reinterpret_cast<be_u64 *>(reinterpret_cast<u8 *>(buffer) + kBufferSetTags);
  for (u32 i = 0; i < 5; ++i) {
    own[i] = tags ? u64(tags[i]) : 0;
    own_copy[i] = u64(own[i]);
  }
  u32 buffer_flags = bw(kBufferFlags);
  buffer_flags &= ~0x80u;
  buffer_flags &= ~0x8000u;
  buffer_flags |= (((flags << 3) & 0x100) | ((flags >> 4) & 1)) << 7;
  if (flags & 8) {
    d.SetW(native::off::CommandBufferTagMask, ~0u);
    buffer_flags |= 0x400;
  } else {
    d.SetW(native::off::CommandBufferTagMask, 0x400000);
    buffer_flags &= ~0x400u;
  }
  bw(0x78) = 0u;
  buffer_flags &= ~0x21800u;
  bw(kBufferFlags) = buffer_flags;
  d.SetQ(native::off::PredicatedPending2, 0);
  d.SetB(native::off::Flags3, d.B(native::off::Flags3) & 0xCF);
  d.SetB(native::off::Flags, d.B(native::off::Flags) & 0x87);

  if (flags & 3) {
    if (flags & 2) {
      bw(kBufferFlags) = u32(bw(kBufferFlags)) | 0x800;
      d.SetB(native::off::Flags, d.B(native::off::Flags) | 8);
    } else {
      // Its ring allocation list (0x33C0) is the GPU's.
      bw(kBufferFlags) = u32(bw(kBufferFlags)) | 0x1000;
    }
    d.SetW(native::off::TileCount, tile_count);
    d.SetB(native::off::Flags, d.B(native::off::Flags) | 0x30);
    u32 extent_x = 0, extent_y = 0;
    const auto *rects = GuestPtr<const be_u32>(tiling_rects);
    for (u32 i = 0; rects && i < tile_count; ++i) {
      const u32 x1 = rects[i * 4], y1 = rects[i * 4 + 1];
      const u32 x2 = rects[i * 4 + 2], y2 = rects[i * 4 + 3];
      if (extent_x <= x2)
        extent_x = x2;
      if (extent_y <= y2)
        extent_y = y2;
      d.SetW(native::off::TileRects + i * 16, x1);
      d.SetW(native::off::TileRects + i * 16 + 4, y1);
      d.SetW(native::off::TileRects + i * 16 + 8, x2);
      d.SetW(native::off::TileRects + i * 16 + 12, y2);
      d.SetW(native::off::TileOrigins + i * 8, x1 & ~31u);
      d.SetW(native::off::TileOrigins + i * 8 + 4, y1 & ~31u);
    }
    d.SetW(native::off::TilingExtent, extent_x);
    d.SetW(native::off::TilingExtent + 4, extent_y);
    d.SetW(native::off::TilingFlags, 0);
    d.SetW(native::off::TilingState, 2);
    if (flags & 0x40) {
      ConfigureForOnePassZPass(d, (flags >> 7) & 1, tile_count, extent_x);
      bw(kBufferFlags) = u32(bw(kBufferFlags)) | 0x20000;
    }
  }
  if (flags & 4) {
    d.SetB(native::off::Flags, d.B(native::off::Flags) | 0x40);
    d.SetW(native::off::OnePassZFunc, native::Extract(d.W(native::off::DepthControl), 4, 3));
    if (d.B(native::off::Flags3) & 0x20) {
      u64 predicated = d.Q(native::off::PredicatedPending2) | (u64(1) << 37);
      if (d.W(native::off::OnePassSurfacePitch) != (d.W(native::off::SurfaceInfo) & 0x3FFF))
        predicated |= u64(1) << 57;
      d.SetQ(native::off::PredicatedPending2, predicated);
    }
  }
  d.SetW(native::off::PredicationSet, 0);
  native::UpdateTilePredicated(d);
  d.SetW(native::off::Predication, ~0u);
  d.SetW(native::off::RunPredicationState, 0);
  d.SetW(native::off::TilePredication, 0);
  d.SetW(native::off::RunPredication, 0);
  // The buffer starts with no fetch constants, and dirty in everything it does
  // not inherit.
  std::memset(d.bytes + native::off::TextureFetch, 0, 0x300);
  d.TouchRange(native::off::TextureFetch, 0x300);  // banjo-nx (2026-10-26, banjo_renut_tags)
  for (u32 i = 0; i < 5; ++i)
    d.SetPending(i, ~u64(own[i]));
  static uint32_t begin_logged = 0;  // halo3-nx (2026-11-03): what this game's recordings inherit
  if (begin_logged < 8) {
    ++begin_logged;
    RGPU_INFO("BeginCommandBuffer {:08X} on device {:08X} (global {:08X}): flags {:X}, inherit tags {:016X} {:016X} {:016X} "
              "{:016X} {:016X}, RT0 {:08X}, depth {:08X}",
              command_buffer, device_va, native::GlobalDevice(), flags, u64(own[0]), u64(own[1]), u64(own[2]), u64(own[3]),
              u64(own[4]), d.W(d3d::kDeviceOffsetRenderTargets), d.W(d3d::kDeviceOffsetDepthStencil));
  }

  BeginRecording(device_va, command_buffer);
  return 0;
}

// Port 2479 (saintsrow-nx, youlaX, 2026-12-20): the space a game keeps for a command buffer's packets. Renut records the draws on
// the host and writes few of them, but what the game's own Direct3D still writes between the hooks comes from the pool the game
// made, and nothing here gives a segment back to it: Saints Row's ran dry. Its EndCommandBuffer then answered E_OUTOFMEMORY,
// the game threw the buffer away, and its mesh draws asked D3DDevice_QueryBufferSpace first and left themselves out below
// 64 KB: the world was black. A buffer that is recorded on the host has room, whatever the pool says.
REXCVAR_DEFINE_BOOL(renut_recorded_buffer_room, true, "Renut",
                    "A command buffer that Renut records on the host does not run out of the game's packet pool: EndCommandBuffer "
                    "answers S_OK, and a port's D3DDevice_QueryBufferSpace (RENUT_QUERY_BUFFER_SPACE_HOOK) says 1 MB is free "
                    "(saintsrow-nx: the world was black). false: what the game's pool says, as before")
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);
bool RecordedBufferRoomOn() {
  static std::atomic<int8_t> on_slot{0};
  return ::rex::LatchedFlag(on_slot, [] { return bool(REXCVAR_GET(renut_recorded_buffer_room)); });
}
// The hook's part: false when the device records nothing (the game's own function answers then). A null place is not written.
[[maybe_unused]] bool RecordedBufferSpace(u32 device_va, u32 used_va, u32 free_va) {
  if (!RecordedBufferRoomOn() || !device_va || !IsRecordingCommandBuffer(device_va))
    return false;
  if (auto *used = GuestPtr<be_u32>(used_va))
    *used = 0u;
  if (auto *free = GuestPtr<be_u32>(free_va))
    *free = 0x100000u;
  return true;
}
// One line at the game's own address: RENUT_QUERY_BUFFER_SPACE_HOOK(sub_825DA240); (Saints Row's, XDK 2.0.3215; the base registers
// none: Katamari records no command buffers).
#define RENUT_QUERY_BUFFER_SPACE_HOOK(subroutine)                                                                  \
  REX_IMPORT(__imp__##subroutine, renut_query_space_original_##subroutine, void(u32, u32, u32));                    \
  static void renut_query_space_##subroutine(u32 device, u32 used, u32 free) {                                      \
    if (!RecordedBufferSpace(device, used, free))                                                                   \
      renut_query_space_original_##subroutine(device, used, free);                                                  \
  }                                                                                                                 \
  BANJO_RENUT_HOOK(subroutine, renut_query_space_##subroutine)

// HRESULT D3DDevice_EndCommandBuffer(D3DDevice*) [0x82640DE8]
// The state left dirty would be written into the buffer (Flags bit 5 at
// Begin); then everything is unbound, and the device is pointed at its side
// buffer until the next Begin.
u32 D3DDevice_EndCommandBuffer_hook(u32 device_va) {
  FlushDeferredVertices(device_va);
  native::Device d = native::DeviceOf(device_va);
  if (!d)
    return 0;
  auto *buffer = GuestPtr<be_u32>(d.W(native::off::CommandBuffer));
  const bool recorded = buffer && IsRecordingCommandBuffer(device_va);  // port 2479
  if (buffer && (u32(buffer[kBufferFlags / 4]) & 0x8000)) {
    d.TouchTags();  // banjo-nx (2026-10-26, banjo_renut_tags)
    for (u32 i = 0; i < 5; ++i)
      d.SetPending(i, 0);
  }
  native::UnsetAll(d);
  // A buffer in fixed memory reports running out of it here; recorded on the
  // host, it does not.
  if (buffer) {
    if (u32(buffer[kBufferFlags / 4]) & 0x1000)
      buffer[0x78 / 4] = 0u;  // its ring allocation list: none
  }
  d.SetW(native::off::CommandBuffer, 0);
  PlainDrawsWhileRecording(device_va, false);  // port 1637
  if (buffer) {
    const u32 end = d.W(native::off::Ring) + 4;
    buffer[0x88 / 4] = end;
    buffer[0x8C / 4] = d.W(native::off::RingLimit);
    buffer[0x90 / 4] = native::GpuAddress(end) - 0x40000000u;
  }
  bool out_of_memory = (d.B(native::off::Flags1) & 0x20) != 0;
  if (out_of_memory && recorded && RecordedBufferRoomOn()) [[unlikely]] {  // port 2479
    out_of_memory = false;
    static std::atomic<u32> logged{0};
    if (logged.fetch_add(1, std::memory_order_relaxed) < 2)
      RGPU_INFO("EndCommandBuffer on device {:08X}: the game's packet pool ran out; the draws are recorded on the host, so the "
                "buffer is done (renut_recorded_buffer_room)", device_va);
  }
  if (buffer)
    buffer[kBufferFlags / 4] = native::Insert(buffer[kBufferFlags / 4], out_of_memory ? 7 : 1, 0, 4);
  // CDevice::MarkAsOutOfMemory: the device writes nowhere until the next Begin.
  native::RewindRing(d);
  d.SetB(native::off::Flags1, d.B(native::off::Flags1) | 0x20);
  return out_of_memory ? kE_OUTOFMEMORY : 0;
}

// void D3DDevice_RunCommandBuffer(D3DDevice*, D3DCommandBuffer*,
//     DWORD PredicationSelect) [0x821F1A78]
// Replaces the original, which would send the buffer's packets to the GPU
// (and on a no-hardware device append to a buffer being recorded).
void D3DDevice_RunCommandBuffer_hook(u32 device_va, u32 command_buffer,
                                     u32 /*predication_select*/) {
  if (!command_buffer)
    return;
  if (IsRecordingCommandBuffer(device_va)) {
    RecordRun(device_va, command_buffer);
  } else if (render_thread::UnseenDevice() == device_va && device_va) {  // port 1765: a step without its picture
    FlushDeferredVertices(device_va);
    RunReadyCallbacks();
  } else {
    RunReadyCallbacks();
    QueueRunCommandBuffer(device_va, command_buffer);
  }
}

// Port 1696 (host code round, 2026-12-27): the frame's switches, read at the first Swap: one line and one test for what were five, each a
// guard and a value somewhere else. The render thread reads them in the frames that Swap hands it.
// Port 2280 (clos2-nx, jetstrike94, 2026-12-30): Swap's own loop and D3DDevice_GetSwapStatus take the Swap calls less the swaps shown for the frames
// still to be displayed. The console's vertical blank interrupt counts those; none runs here, so the word stayed 0 and a game that waits for
// the status before its next frame waited for ever (Lords of Shadow 2). Renut's Swap takes each at once, as the callback's data says (guest/vblank.cpp).
REXCVAR_DEFINE_BOOL(renut_swaps_shown, true, "Renut",
                    "Renut's renderer: each Swap counts as shown in the device's own count, which the console's vertical blank interrupt keeps "
                    "(port 2280): a game that asks D3DDevice_GetSwapStatus whether its frames are out waits for ever without it. false: the "
                    "count stays as the game's Direct3D left it")
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);
struct SwapSwitches {
  bool made = false;
  bool after = false;          // banjo_renut_bookkeeping_after_present
  bool crop = false;           // banjo_renut_scaler_crop
  bool hold = false;           // street12_present_two_refreshes, held before the present
  bool hold_at_queue = false;  // held inside it (street12_present_after_submit)
  bool shown = false;          // renut_swaps_shown
};
static constinit SwapSwitches g_swap_switches;

// Port 1696: what a Swap hands the render thread, in a ring: as captures (56 bytes, 64 with port 2250's) they were a block from the heap a frame, made on the
// game's thread and given back on the render thread (blur_small_alloc.cpp's dearest way). QueueFrame returns only when kMaxFramesAhead
// frames at most are not done, so three places are in use at the most.
struct alignas(64) SwapArgs {
  u32 front_buffer = 0;
  std::optional<d3d::TextureFetchConstant> front_format;  // (port 1252)
  uint64_t ordinal = 0;
  std::array<i32, 4> scaler{};
  ScreenBox box;  // port 2250
};
static_assert(sizeof(SwapArgs) == 64);
static SwapArgs g_swap_args[8];
static_assert(std::size(g_swap_args) >= render_thread::kMaxFramesAhead + 2);

// D3DDevice_Swap's first call (port 1409: out of the way of the others).
[[gnu::cold, gnu::noinline]] static void SetCoreLayoutOnce() {
  SwapSwitches &s = g_swap_switches;
  s.after = REXCVAR_GET(banjo_renut_bookkeeping_after_present);
  s.crop = REXCVAR_GET(banjo_renut_scaler_crop);
  s.hold_at_queue = banjo::display_sync::HoldPresentAtQueue();
  s.hold = !s.hold_at_queue && banjo::display_sync::HoldsPresents();
  s.shown = REXCVAR_GET(renut_swaps_shown);
  s.made = true;
#if REX_PLATFORM_SWITCH
  if (REXCVAR_GET(banjo_renut_core_layout)) {
    const uint32_t moved = RexSetGuestThreadCoreLayout(0, 0x6, 2);
    RGPU_INFO("[renut] banjo_renut_core_layout: the guest main thread on core 0, the other guest threads on cores "
              "1-2 ({} threads set)", moved);
  }
#endif
}

// Port 1765 (svr2007-nx, seaman-271, 2026-12-27; step_keeper_rule.h): a game that moves a fixed step a frame keeps its speed when it cannot
// draw every frame: it goes on without the limiter's wait while it is behind the clock, and a step that begins a whole step late
// is played without its draws, clears, resolves and present. (Not while LSFG holds the game to a rate of its own.)
REXCVAR_DEFINE_INT32(renut_keep_speed, 0, "Renut",
                     "The steps a second of a game that moves a fixed step a frame (60 or 30): when its frames are late, a step is "
                     "played without its picture, never two in a row, so that the game keeps its speed and only looks less smooth. "
                     "Such a step's draws, clears and resolves are left out: a game that draws something once, or counts pixels "
                     "with occlusion queries, may show a fault. 0 (the default): the game slows down with its frames, as on "
                     "the Xbox 360")
    .range(0, 120)
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);
[[gnu::cold, gnu::noinline]] static void KeepSpeed(u32 device_va, int rate) {
  using Clock = std::chrono::steady_clock;
  static renut::StepKeeper keeper;  // (the thread that swaps)
  static Clock::time_point last = Clock::now();
  static u32 steps = 0, unseen_steps = 0;
  const double step_ms = 1000.0 / double(rate);
  const auto since = [] { return std::chrono::duration<double, std::milli>(Clock::now() - last).count(); };
  const bool held = g_renut_lsfg_hold_fps.load(std::memory_order_relaxed) > 0;
  if (held || !keeper.Late(since(), step_ms))
    renutFrameLimit();
  const double took_ms = since();
  last = Clock::now();
  bool unseen = false;
  if (held)
    keeper.Reset();
  else
    unseen = keeper.Release(took_ms, step_ms);
  render_thread::g_unseen_device.store(unseen ? device_va : 0, std::memory_order_relaxed);
  if (unseen)
    PausePlainDraws();
  unseen_steps += unseen;
  if (++steps == 600) {
    if (unseen_steps)
      RGPU_INFO("[renut] renut_keep_speed: {} of the last 600 steps played without their picture", unseen_steps);
    steps = unseen_steps = 0;
  }
}

// void D3DDevice_Swap(D3DDevice *pDevice, D3DBaseTexture *pFrontBuffer,
//     const D3DVIDEO_SCALER_PARAMETERS *pParameters) [0x822554F8]
// The frame goes to the render thread, which presents it; the game thread
// goes on with the next one, waiting only when it is more than
// render_thread::kMaxFramesAhead ahead.
void D3DDevice_Swap_hook(u32 device_va, u32 front_buffer, u32 parameters) {
  // banjo-nx (2026-10-20, from sa2-nx, banjo_renut_core_layout, the Switch): once, the guest main thread alone on core 0,
  // the other guest threads on cores 1-2 (preferring 2: the render thread is pinned to core 1 at a higher priority).
  // Before, every guest thread could run on any core, time-sliced at their priority (0x3B).
  if (!g_swap_switches.made) [[unlikely]]
    SetCoreLayoutOnce();
  renut::frame_stats::OnGameFrame();
  // Port 2322 (TD-nx, ramonDias07, 2026-12-30): a game that makes its device by another way than Direct3D_CreateDevice (The Darkness): the
  // device that swaps is the title's. Without one the overlay took the game for not started and showed black pictures between the game's.
  if (device_va && !Video::GuestDevice()) [[unlikely]] {
    RGPU_INFO("Guest D3D device {:#010x} taken from its first swap", device_va);
    Video::SetGuestDevice(device_va);
  }
  rex::system::waitreg::WaitTraceSwap();  // port 1185 (renut_wait_trace_s)
  native::CodeStep(native::CodeSite::kSwap);  // port 1720
  native::HeaderSeqFrame();  // pgr4-nx (2026-12-10, A/B 598): the setters' header sequence, a frame on
  native::RefSeqFrame();     // renut-ultimate (2026-12-18, A/B 701 / 703): the refcount sequence and switches
  // blur-nx (2026-11-17, port 155) counts g_banjo_game_frames here; fable2-nx already counts it at the end of this hook
  // (with the frame boundary, 2026-11-16), so it is counted once, there.
  rex::latency::NoteGuestSwap();  // banjo-nx (2026-10-19, input latency): the probe
  const uint64_t swap_ordinal = rex::latency::SwapCount();
  FlushDeferredVertices(device_va);
  SnapshotDeltasNewFrame();  // banjo-nx (2026-10-20, from sa2-nx, banjo_renut_snapshot_deltas)

  // What the original does after handing the frame to the video hardware:
  // count the swap, record the frame's fence tag, and end the frame with a
  // KickOff, whose fence completes once the render thread gets there.
  auto *device = GuestPtr<u8>(device_va);
  if (device) {
    auto word = [device](u32 offset) -> be_u32 & {
      return *reinterpret_cast<be_u32 *>(device + offset);
    };
    const u32 swaps = u32(word(d3d::kDeviceOffsetSwapCount)) + 1;
    word(d3d::kDeviceOffsetSwapCount) = swaps;
    if (g_swap_switches.shown) [[likely]]
      word(vblank::ShownOffset(d3d::kDeviceOffsetSwapCount)) = swaps;  // port 2280
    const u32 fence_tag = word(d3d::kDeviceOffsetFenceTag);
    word(d3d::kDeviceOffsetSwapFenceTag) = fence_tag;
    word(d3d::kDeviceOffsetPresentFenceTag) = fence_tag;
    native::DeviceOf(device_va).Touch(d3d::kDeviceOffsetSwapFenceTag);  // banjo-nx (2026-10-26, banjo_renut_tags)
    device[d3d::kDeviceOffsetSwapFlags] &= u8(~d3d::kSwapFlagPending);
    // banjo-nx (package 27c): the frame's last vertex and texture fills are read here, before the Swap's fence
    // completes. They were read at the present, after it: the game, told the frame was done, could rewrite a dynamic
    // buffer for the next frame first, and the frame's last draws (the composite, the HUD) took the new bytes.
    KickFence(device, banjo::renut_gpu::checks::KickFlushWaits());
    // banjo-nx (2026-10-20, banjo_renut_game_gamma): the device's gamma ramp (StoreGamma's +0x3A9C) for the present.
    Video::NoteGameGamma(device + kDeviceOffsetGammaRamp, g_gamma_piecewise);  // fable2-nx (N&B TU3->Fable 2): 0x3A9C->0x3A9C; halo3-nx: the form
  }

  // Port 161 (from fnxf_xiii, its note of 2026-11-05; banjo_renut_bookkeeping_after_present): the frame's bookkeeping
  // (texture and stream-cache frames, the resolution latch, the memory report, the idle pipelines and spare buffers)
  // after the present: the frame goes to the GPU and the display first, and the bookkeeping runs while the GPU draws
  // it (fnxf_xiii's vsync timing: 15-37 ms spikes in it held the submit back, and the frame missed its refresh). It
  // still comes before the next frame's commands (one render thread).
  // Port 169 (banjo_renut_scaler_crop): the scaler's source rect, given (D3DVIDEO_SCALER_PARAMETERS: a D3DRECT first) or
  // the device's own (SetScalerParameters' copy at +0x3584).
  const bool crop = g_swap_switches.crop;
  SwapArgs &args = g_swap_args[swap_ordinal % std::size(g_swap_args)];
  args.front_buffer = front_buffer;
  args.ordinal = swap_ordinal;
  args.scaler = {};
  if (crop) {
    const be_u32 *p = parameters ? GuestPtr<const be_u32>(parameters)
                                 : (device_va ? GuestPtr<const be_u32>(device_va + kDeviceOffsetScalerParameters)
                                              : nullptr);
    if (p)
      for (int i = 0; i < 4; ++i)
        args.scaler[i] = i32(u32(p[i]));
  }
  args.box = BoxOfSwap(device_va, front_buffer, parameters, crop);  // port 2250
  cpu_spike::AtSwap();  // port 1190 (renut_diag_cpu_spike_ms, 0: none)
  // Port 1252 (nfsmw-nx): the front buffer's header as the game gives it.
  args.front_format.reset();
  if (const auto *header = PresentResolvedAliasOn() ? GuestPtr<const d3d::BaseTexture>(front_buffer) : nullptr)
    args.front_format = header->Format;
  if (render_thread::UnseenDevice() == device_va && device_va) [[unlikely]]  // port 1765: nothing was drawn, nothing is shown
    render_thread::QueueFrame([](void *) {}, nullptr, false);
  else render_thread::QueueFrame([](void *swap) {
    const SwapArgs &args = *static_cast<const SwapArgs *>(swap);
    const u32 swap_buffer = args.front_buffer;
    const std::optional<d3d::TextureFetchConstant> &front_format = args.front_format;
    const std::array<i32, 4> &scaler = args.scaler;
    const uint64_t swap_ordinal = args.ordinal;
    const auto [made, after, crop, hold, hold_at_queue, shown] = g_swap_switches;  // port 1696
    PresentImage image;
    {
      std::lock_guard lock(State().mutex);
      // (port 1252: the texture the frame was resolved through, for all that looks the front buffer up from here on)
      const u32 front_buffer = front_format ? PresentTextureVaLocked(swap_buffer, *front_format) : swap_buffer;
      UiTargetAtSwapLocked();  // banjo-nx (2026-12-30, banjo_gpu4_ui_into_swap)
      image = crop ? FrontBufferImageLocked(front_buffer, scaler.data()) : FrontBufferImageLocked(front_buffer);
      image.box = args.box;  // port 2250
      FlatShownLocked(front_buffer);  // port 2281
      if (image.texture) {
        State().last_front_buffer = front_buffer;
        State().last_box = args.box;
      }
      if (!after) {
        AdvanceTextureFrameLocked();
        AdvanceStreamCacheFrameLocked();
        LatchResolutionScaleLocked();
      }
    }
    if (!after) {
      MaybeLookAtHeap();  // port 1699: the memory report, the idle prebuilt pipelines, the spare command buffers
    }
    // The front buffer is the texture the game resolved the frame into.
    Video::NotePresentingSwap(swap_ordinal);  // banjo-nx (2026-10-20): the probe's "input -> GPU done"
    // Port 957 (street12_present_after_submit, off): the hold is made inside the present, after the submit, where the image is queued.
    if (hold)
      banjo::display_sync::HoldPresentForCadence(swap_ordinal);  // port 697 (street12_present_two_refreshes, off): even 30 fps steps
    Video::Present(image.texture ? &image : nullptr, hold_at_queue ? swap_ordinal : 0);
    cpu_spike::AfterPresent(swap_ordinal);  // port 1190
    if (after) {
      rex::latency::NotePresented(swap_ordinal);  // banjo-nx (2026-10-19, input latency)
      if (!Video::PresentNoted())                 // port 2366: the stage's present, the stage's note
        banjo::display_sync::NotePresented(swap_ordinal);  // banjo-nx (2026-10-19, latency batch 3)
      {
        std::lock_guard lock(State().mutex);
        AdvanceTextureFrameLocked();
        AdvanceStreamCacheFrameLocked();
        LatchResolutionScaleLocked();
      }
      MaybeLookAtHeap();  // (port 1699)
      return;
    }
    rex::latency::NotePresented(swap_ordinal);  // banjo-nx (2026-10-19, input latency)
    if (!Video::PresentNoted())
      banjo::display_sync::NotePresented(swap_ordinal);  // banjo-nx (2026-10-19, latency batch 3)
  }, &args);
  RunReadyCallbacks();

  if (device) {
    const native::Device d = native::DeviceOf(device_va);
    native::RewindRing(d);
    native::ResetAllState(d);
  }
  if (static const int rate = REXCVAR_GET(renut_keep_speed); rate > 0) [[unlikely]]
    return KeepSpeed(device_va, rate);  // port 1765
  renutFrameLimit();  // katamari-nx: the player's frame_cap; the game's frames end here (it never calls Present)
  // fable2-nx (2026-11-16): the frame boundary (frame time, the Switch profiler's frame marks, the stall watchdog
  // banjo_stall_watch_seconds) was only at D3DDevice_Present_hook, which Fable 2 never calls: the watchdog saw no frame
  // and never dumped. Here at every swap now, and no longer at Present (it swaps through this hook: counted once).
  g_banjo_game_frames.fetch_add(1, std::memory_order_relaxed);
  banjo::profiler::FrameBoundary();
}

// void D3DDevice_InsertCallback(D3DDevice*, D3DCALLBACKTYPE, D3DCALLBACK pCallback,
//                               DWORD Context) [0x821CAF18]
// The GPU would call pCallback(Context) on reaching this point in the ring,
// and the caller may reuse whatever the preceding work reads once it runs: it
// runs once the render thread has read that work's data (callbacks.h). N&B's
// callers: EndTiling (D3D's WorkerDpc) and the XMV renderer
// (CCalVideoRenderer::Render 0x82A6A4C0, which counts frames in flight until
// IXMediaXmvPlayer_Resume and frees itself after the last).
void D3DDevice_InsertCallback_hook(u32 device, u32 /*type*/, u32 callback, u32 context) {
  if (!callback)
    return;
  FlushDeferredVertices(device);
  RunReadyCallbacks();
  InsertCallback(callback, context);
}

// ---------------------------------------------------------------------------
// Device queries, thread ownership, presentation state
// ---------------------------------------------------------------------------

// Port 984 (tabletennis-nx, 2026-12-19): from the struct, so AddRef and Release (which reads d3d::Device) never disagree.
// Ports whose d3d.h has XDK 2135's device head (m_ReferenceCount at +0x0C: Table Tennis, Ridge Racer 6, PGR3) kept
// 0x3C here: every hooked AddRef missed the count and the next Release took the last-release path mid-game
// (UninitializeDevice: Table Tennis's character select crashed). The base's own value stays 0x3C (d3d.h asserts it).
constexpr u32 kDeviceOffsetReferenceCount = offsetof(d3d::Device, m_ReferenceCount);
static_assert(kDeviceOffsetReferenceCount == 0x3C, "Beautiful Katamari's device head (a port with another: this assert goes, the offset follows d3d.h)");
constexpr u32 kDeviceOffsetOwnerThread = 0x2A88;
constexpr u32 kDeviceCapsVa = 0x820FA890;  // N&B's constant D3DCAPS9 (fable2-nx (N&B TU3->Fable 2): 0x82161B30->0x820FA890)
constexpr u32 kDeviceCapsSize = 0x130;
// katamari-nx: XDK 2.0.5632 has no D3D_IsFusion and no such word (N&B's 0x82DC67D4); 0 = not a Fusion GPU.
constexpr u32 kFusionVa = 0;      // non-zero on a Fusion GPU

// ULONG D3DDevice_AddRef(D3DDevice*) [0x82634AD0]
u32 D3DDevice_AddRef_hook(u32 device_va) {
  native::Device d = native::DeviceOf(device_va);
  if (!d)
    return 0;
  const u32 count = d.W(kDeviceOffsetReferenceCount) + 1;
  d.SetW(kDeviceOffsetReferenceCount, count);
  return count;
}

// void D3DDevice_AcquireThreadOwnership(D3DDevice*) [0x82634B40]
void D3DDevice_AcquireThreadOwnership_hook(u32 device_va) {
  native::Device d = native::DeviceOf(device_va);
  if (d)
    d.SetW(kDeviceOffsetOwnerThread, GuestGetCurrentThreadId());
}

// Port 1406 (host code round, 2026-12-27): the running guest thread's id where the game's GetCurrentThreadId reads it, without a call
// of the game: r13 is the thread's control region, +0x100 its current thread's object (X_KPCR), +0x14C the id
// (X_KTHREAD): the kernel's own layout (rex/system/xthread.h), the same in every game.
[[gnu::always_inline]] inline u32 GuestThreadId(const native::setters::PlainDevice &d, u32 r13) {
  static_assert(offsetof(rex::system::X_KPCR, prcb_data) == 0x100 && offsetof(rex::system::X_KTHREAD, thread_id) == 0x14C);
  return d.Guest(d.Guest(r13 + 0x100)[0] + 0x14C)[0];
}

// void D3DDevice_ReleaseThreadOwnership(D3DDevice*) [0x82634B80]
void D3DDevice_ReleaseThreadOwnership_hook(u32 device_va) {
  native::Device d = native::DeviceOf(device_va);
  std::atomic_thread_fence(std::memory_order_seq_cst);  // eieio
  if (d)
    d.SetW(kDeviceOffsetOwnerThread, 0);
}

// void D3DDevice_GetDeviceCaps(D3DDevice*, D3DCAPS9*) [0x82641480]
void D3DDevice_GetDeviceCaps_hook(u32 /*device*/, u32 caps_va) {
  auto *caps = GuestPtr<u8>(caps_va);
  const auto *source = GuestPtr<const u8>(kDeviceCapsVa);
  if (caps && source)
    std::memcpy(caps, source, kDeviceCapsSize);
}

// void D3DDevice_GetDisplayMode(D3DDevice*, UINT iSwapChain, D3DDISPLAYMODE*)
// [0x82641498]: width, height, refresh rate, format.
void D3DDevice_GetDisplayMode_hook(u32 device_va, u32 /*swap_chain*/, mapped_u32 mode) {
  const native::Device d = native::ReadDevice(device_va);
  if (!d || !mode)
    return;
  mode[0] = d.W(0x34E8);  // fable2-nx (N&B TU3->Fable 2): 0x34E8->0x34E8
  mode[1] = d.W(0x34EC);  // fable2-nx (N&B TU3->Fable 2): 0x34EC->0x34EC
  mode[2] = d.W(0x5434);  // fable2-nx (N&B TU3->Fable 2): 0x5434->0x5434
  mode[3] = d.W(0x34F0);  // fable2-nx (N&B TU3->Fable 2): 0x34F0->0x34F0
}

// void D3DDevice_BlockOnFence(DWORD Fence) [0x8225D1D0]: on the device D3D
// finds through VdGlobalDevice.
void D3DDevice_BlockOnFence_hook(u32 fence) {
  if (fence)
    native::BlockOnFence(native::GlobalDevice(), fence);
}

// void D3D::SynchronizeToPresentationInterval(CDevice*, BOOL) [0x82258778]:
// its swap callback (SwapCallback) and the waits around it go into the ring;
// the swap is then pending.
void D3D_SynchronizeToPresentationInterval_hook(u32 device_va, u32 /*immediate*/) {
  native::Device d = native::DeviceOf(device_va);
  if (!d)
    return;
  native::SetPredication(d, 0);
  d.SetB(native::off::Flags1, d.B(native::off::Flags1) | d3d::kSwapFlagPending);
}

// void D3DResource_GetDevice(D3DResource*, D3DDevice**) [0x8263D4B8]: the
// device D3D finds through VdGlobalDevice, referenced.
void D3DResource_GetDevice_hook(u32 /*resource*/, mapped_u32 out_device) {
  const u32 device = native::GlobalDevice();
  if (device)
    D3DDevice_AddRef_hook(device);
  if (out_device)
    *out_device = device;
}

// BOOL D3D::IsFusion() [0x82BC8078]
u32 D3D_IsFusion_hook() {
  return kFusionVa && LoadGuestU32(kFusionVa) != 0 ? 1 : 0;
}

// D3D's gamma tables (sub_82659140, _Gamma_sRGB 0x82659090): 1024 entries
// taking a 10-bit value through the display's gamma (VdGetCurrentDisplayGamma).
// Inverse goes from the display's curve to linear. D3D caches the table per
// display gamma (unk_82FB2558); it is computed per call here.
float Fmsubs(float a, float b, float c) {
  return std::fmaf(a, b, -c);
}

float Bits(u32 bits) {
  return std::bit_cast<float>(bits);
}

float GammaSRGB(float v, bool inverse) {
  if (inverse) {
    return v > 0.04045 ? float(std::pow(double((v + Bits(0x3D6147AE)) * Bits(0x3F72A76F)), 2.4000000953674316))
                       : v * Bits(0x3D9E8391);
  }
  return v > 0.0031308 ? Fmsubs(float(std::pow(double(v), 0.4166666567325592)), Bits(0x3F870A3D),
                                Bits(0x3D6147AE))
                       : v * Bits(0x414EB852);
}

std::array<u16, 1024> GammaTable(bool inverse) {
  // Guest words for the kernel's outputs.
  static const u32 scratch = [] {
    void *host = records::AllocRaw(8);
    return host ? REX_KERNEL_MEMORY()->HostToGuestVirtual(host) : 0u;
  }();
  u32 type = 0;
  float gamma = 0.0f;
  if (scratch) {
    VdGetCurrentDisplayGamma(scratch, scratch + 4);
    type = LoadGuestU32(scratch);
    gamma = std::bit_cast<float>(LoadGuestU32(scratch + 4));
  }
  std::array<u16, 1024> table{};
  for (u32 i = 0; i < 1024; ++i) {
    float v = float(i) * Bits(0x3A802008);  // flt_8219F708, 1 / 1023
    if (!inverse) {
      v = v > 0.04045 ? float(std::pow(double((v + Bits(0x3D6147AE)) * Bits(0x3F72A76F)), 2.4000000953674316))
                      : v * Bits(0x3D9E8391);
    }
    float out;
    if (type == 1) {
      out = GammaSRGB(v, inverse);
    } else if (type == 3) {
      out = float(std::pow(double(v), double(inverse ? gamma : 1.0f / gamma)));
    } else if (inverse) {
      out = v < 0.0812 ? v * Bits(0x3E638E39)
                       : float(std::pow(double((v + Bits(0x3DCAC083)) * Bits(0x3F68F065)), 2.222222328186035));
    } else {
      out = v < 0.018 ? v * 4.5f
                      : Fmsubs(float(std::pow(double(v), 0.44999998807907104)), Bits(0x3F8CAC08),
                               Bits(0x3DCAC083));
    }
    if (inverse) {
      out = out > 0.0031308 ? Fmsubs(float(std::pow(double(out), 0.4166666567325592)), Bits(0x3F870A3D),
                                     Bits(0x3D6147AE))
                            : out * Bits(0x414EB852);
    }
    const i32 value = native::TruncateToI32(std::fma(double(out), 1023.0, 0.5));
    table[i] = u16(std::clamp(value, 0, 0x3FF));
  }
  return table;
}

// The device's gamma (kDeviceOffsetGammaRamp, with the device's other offsets above: red, green, blue, 256 words
// each) for the display to pick up; the renderer presents without it.

void StoreGamma(native::Device d, const be_u16 (&corrected)[768]) {
  if (std::memcmp(corrected, d.bytes + kDeviceOffsetGammaRamp, sizeof(corrected)) == 0)
    return;
  if (KeGetCurrentProcessType() != 2) {
    // The display's pending copy takes the previous ramp first.
    const u32 pending = d.W(0x5D90);  // fable2-nx (N&B TU3->Fable 2): 0x5D90->0x5D90
    if (pending && !(d.W(0x5D94) & 0x80000000u)) {  // fable2-nx (N&B TU3->Fable 2): 0x5D94->0x5D94
      if (auto *dest = GuestPtr<u8>(pending))
        std::memcpy(dest, d.bytes + kDeviceOffsetGammaRamp, sizeof(corrected));
    }
    d.SetW(0x5D94, d.W(0x5D94) | 0x80000000u);  // fable2-nx (N&B TU3->Fable 2): 0x5D94->0x5D94, 0x5D94->0x5D94
  }
  std::memcpy(d.bytes + kDeviceOffsetGammaRamp, corrected, sizeof(corrected));
  d.SetW(kDeviceOffsetGammaUpdateFlags, d.W(kDeviceOffsetGammaUpdateFlags) | 2);  // fable2-nx (N&B TU3->Fable 2): 0x4144->0x4144
}

// D3DDevice_SetGammaRamp's work: the ramp (D3DGAMMARAMP, 3 x 256 words)
// through the gamma table (GammaRampCorrected 0x826593F8).
void SetGammaRamp(native::Device d, const u16 *ramp) {
  g_gamma_piecewise = false;  // halo3-nx
  const std::array<u16, 1024> table = GammaTable(false);
  be_u16 corrected[768];
  for (u32 i = 0; i < 768; ++i)
    corrected[i] = u16((table[ramp[i] >> 6] & 0x3FF) << 6);
  StoreGamma(d, corrected);
}

// D3DDevice_SetPWLGamma's: D3DPWLGAMMA (3 x 128 {base, delta}) through the
// table (sub_82659490), each segment's end clamped to 0x3FF.
void SetPWLGamma(native::Device d, const u16 *pwl) {
  g_gamma_piecewise = true;  // halo3-nx
  const std::array<u16, 1024> table = GammaTable(false);
  be_u16 corrected[768];
  for (u32 c = 0; c < 3; ++c) {
    for (u32 i = 0; i < 128; ++i) {
      const u32 at = c * 256 + i * 2;
      const u32 base = pwl[at] >> 6;
      const u32 end = std::min(base + (pwl[at + 1] >> 6), 0x3FFu);
      corrected[at] = u16((table[base] & 0x3FF) << 6);
      corrected[at + 1] = u16(((table[end] - table[base]) & 0x3FF) << 6);
    }
  }
  StoreGamma(d, corrected);
}

void ReadRamp(u32 ramp_va, u16 (&ramp)[768]) {
  const auto *guest = GuestPtr<const be_u16>(ramp_va);
  for (u32 i = 0; i < 768; ++i)
    ramp[i] = guest ? u16(guest[i]) : 0;
}

// void D3DDevice_SetGammaRamp(D3DDevice*, const D3DGAMMARAMP*) [0x8261FA08]
// (TU3's build dropped the unused Flags between them)
void D3DDevice_SetGammaRamp_hook(u32 device_va, u32 ramp_va) {
  native::Device d = native::DeviceOf(device_va);
  if (!d || !ramp_va)
    return;
  u16 ramp[768];
  ReadRamp(ramp_va, ramp);
  SetGammaRamp(d, ramp);
}

// Port 173 (from rehatched-nx, its commit 9d93d896): XDK 2.0.9407 (and 11164, docs/xdk-notes.md) keeps the Flags
// argument, (D3DDevice*, DWORD Flags, ramp): the two-argument hooks would read Flags as the ramp's address. ilomilo-nx
// (2026-11-25): XDK 2.0.5632 keeps it too: Katamari's SetGammaRamp sub_824DE218 and SetPWLGamma sub_824DE2F8 both begin
// mr r31,r3; mr r4,r5; li r5,0 (the ramp is r5), so the base binds these forms
// (renut-ultimate port 286); a port at any XDK checks its own and binds these at the two functions' addresses in place of
// the two-argument hooks (BANJO_RENUT_HOOK(sub_<address>, D3DDevice_SetGammaRamp_flags_hook), and the PWL one).
void D3DDevice_SetGammaRamp_hook(u32 device_va, u32 ramp_va);
void D3DDevice_SetPWLGamma_hook(u32 device_va, u32 pwl_va);
[[maybe_unused]] void D3DDevice_SetGammaRamp_flags_hook(u32 device_va, u32 /*flags*/, u32 ramp_va) {
  D3DDevice_SetGammaRamp_hook(device_va, ramp_va);
}
[[maybe_unused]] void D3DDevice_SetPWLGamma_flags_hook(u32 device_va, u32 /*flags*/, u32 pwl_va) {
  D3DDevice_SetPWLGamma_hook(device_va, pwl_va);
}

// void D3DDevice_SetPWLGamma(D3DDevice*, const D3DPWLGAMMA*) [0x8261FAD0]
// (TU3's build dropped the unused Flags between them)
void D3DDevice_SetPWLGamma_hook(u32 device_va, u32 pwl_va) {
  native::Device d = native::DeviceOf(device_va);
  if (!d || !pwl_va)
    return;
  u16 pwl[768];
  ReadRamp(pwl_va, pwl);
  SetPWLGamma(d, pwl);
}

// The D3D internals Direct3D_CreateDevice and D3DDevice_Release run, for any
// other caller.
void D3D_XenonGpu_Initialize_hook(u32 device) {
  XenonGpuInitialize(native::DeviceOf(device));
}
void D3D_InitializeApiState_hook(u32 device) {
  InitializeApiState(native::DeviceOf(device));
}
u32 D3D_InitializePresentationParameters_hook(u32 device, u32 parameters) {
  // Port 512 (vivapinata-nx 7cd9761f, 2026-12-02): port 496's frame_cap "Game" read the presentation interval only in
  // InitializeTitleDevice (Direct3D_CreateDevice's path). A game that sets its device up with its own init calls this
  // instead (Viva Pinata: sub_821C0480 calls the init sub_8246BB88 itself), so "Game" never saw its interval 2 and
  // paced as "Off". Every path through the presentation parameters passes here: read it here as well (a reset's new
  // parameters too). frame_cap "Off" or a number still decides as before.
  if (parameters)
    renutSetPresentationInterval(LoadGuestU32(parameters + 52));
  return InitializePresentationParameters(native::DeviceOf(device), parameters) ? 1 : 0;
}
void D3D_CDevice_Uninitialize_hook(u32 device) {
  UninitializeDevice(native::DeviceOf(device));
}

} // namespace

namespace renut::gpu::native {

// fable2-nx (2026-11-11): what the game wrote into the ring sink itself since the last rewind: the packets of the
// Direct3D functions reNut does not hook and of Fable's own code (GpuLoadShaders' microcode loads, constants loaded
// from memory, fetch constants set straight into the ring...). reNut never reads the sink, so each kind of packet here
// is state the renderer does not see. Counted by type-0 register and type-3 opcode; every 10 s one line, busiest
// first ("[renut] ring census").
// fable2-nx (2027-01-01): off unless asked for: some 60,000 packets a second, each looked up in a map, on the game's 3D thread.
REXCVAR_DEFINE_BOOL(fable2_diag_ring_census, false, "Fable2/Diagnostics",
                    "Every 10 s a line with the kinds of packets the game wrote into the ring itself (\"[renut] ring census\")")
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);
void RingCensus(u32 ring) {
  static const bool on = REXCVAR_GET(fable2_diag_ring_census);
  if (!on) [[likely]]
    return;
  static std::mutex mutex;
  static std::unordered_map<u32, std::pair<uint64_t, uint64_t>> &counts =
      *new std::unordered_map<u32, std::pair<uint64_t, uint64_t>>();  // key: type << 16 | reg or opcode; packets, dwords
  static auto last = std::chrono::steady_clock::now();
  if (!ring || ring <= g_ring_sink || ring >= g_ring_sink + RingSinkSize())
    return;
  std::lock_guard lock(mutex);
  const u32 end = ring + 4;  // m_pRing is the last dword written (stwu)
  u32 at = g_ring_sink + 4;
  for (u32 n = 0; at < end && n < 262144; ++n) {
    const u32 header = LoadGuestU32(at);
    const u32 type = header >> 30;
    u32 key = 0, body = 0;
    switch (type) {
      case 0:
        key = header & 0x7FFF;
        body = ((header >> 16) & 0x3FFF) + 1;
        break;
      case 1:
        key = 1u << 16;
        body = 2;
        break;
      case 2:
        key = 2u << 16;
        body = 0;
        break;
      default:
        key = 3u << 16 | ((header >> 8) & 0x7F);
        body = ((header >> 16) & 0x3FFF) + 1;
        break;
    }
    auto &c = counts[key];
    ++c.first;
    c.second += body;
    at += 4 + body * 4;
  }
  const auto now = std::chrono::steady_clock::now();
  if (now - last < std::chrono::seconds(10))
    return;
  last = now;
  std::vector<std::pair<u32, std::pair<uint64_t, uint64_t>>> rows(counts.begin(), counts.end());
  std::sort(rows.begin(), rows.end(), [](const auto &a, const auto &b) { return a.second.first > b.second.first; });
  std::string text;
  for (size_t i = 0; i < rows.size() && i < 40; ++i) {
    const u32 key = rows[i].first;
    char buffer[64];
    if ((key >> 16) == 3)
      std::snprintf(buffer, sizeof(buffer), "%sop%02X x%llu (%llu dw)", text.empty() ? "" : ", ", key & 0x7F,
                    (unsigned long long)rows[i].second.first, (unsigned long long)rows[i].second.second);
    else if ((key >> 16) == 0)
      std::snprintf(buffer, sizeof(buffer), "%sreg%04X x%llu (%llu dw)", text.empty() ? "" : ", ", key,
                    (unsigned long long)rows[i].second.first, (unsigned long long)rows[i].second.second);
    else
      std::snprintf(buffer, sizeof(buffer), "%stype%u x%llu", text.empty() ? "" : ", ", key >> 16,
                    (unsigned long long)rows[i].second.first);
    text += buffer;
  }
  counts.clear();
  REXLOG_INFO("[renut] ring census (10 s, packets the game wrote past reNut): {}", text.empty() ? "none" : text);
}

// fable2-nx (2026-11-12, gameplay geometry in shards; the ring census): Fable writes shader constants and fetch
// constants straight into the ring as type-0 register writes (D3D's GPU-owned constants: VS c8.., c44.., PS c8..,
// c28..; fetch constants 0x4800..), so the device's constant image, which reNut draws from, never had them. The
// device's _D3DConstants (m_Constants, +0x480) is laid out as those registers are: 0x4800 fetch constants (+0x000),
// 0x4000 vertex then pixel float constants (+0x300), 0x4900 bools and loops (+0x2300). Before each draw (Capture in
// backend/queued.cpp) and at each rewind, the ring's new type-0 writes in 0x4000..0x4927 are copied into the image,
// float constant groups marked dirty (m_Pending[0] vertex, [1] pixel, most significant bit first) as an inline
// Set*ShaderConstantF would, every word touched for the snapshot. Other registers (render state written to the ring)
// are left out: counted only (the ring census).
u32 g_ring_scanned = 0;  // the last ring dword applied (the sink's start: none)
// fable2-nx (2027-01-01): a light lock: taken some 5,000 times a frame (every draw, every SetPredication) by the one thread that draws, where
// std::mutex's lock and unlock were 1.6 of its 54 ms (Bower Lake, the busiest scene). Another thread is rare and waits asleep, not spinning.
struct RingApplyLock {
  std::atomic<u32> held{0};
  void lock() {
    while (held.exchange(1, std::memory_order_acquire)) [[unlikely]]
      std::this_thread::sleep_for(std::chrono::microseconds(20));
  }
  void unlock() { held.store(0, std::memory_order_release); }
};
constinit RingApplyLock g_ring_apply_mutex;

// fable2-nx (2026-12-31, fable2_ring_predication): the constants of a predicated LOAD_ALU_CONSTANT (header bit 0) are only for the tiles of
// the mask set then. Fable II sets pixel constants 0-3 so for each tile (sub_8227CDD0): c0.xy is the tile's corner in the scene, with which its
// pixel shaders turn a pixel's position into a place on the screen. All were copied into the one device, so the last tile's stayed (c0.y =
// 0.8: line 576 of 720) while the scene is drawn once over every tile, in screen coordinates: the screen's shadow mask, the scene's depth and
// the water's mirror image were read 0.8 of a screen too low (Bower Lake: flat dark water near the camera, a hard edge where the image ended).
// A load for later tiles only is left out: the first tile's stays, (0, 0). The mask is followed here by the hooks of SetPredication and
// SetCommandBufferPredication (what the ring holds by then is taken with the mask before) and by the bin mask packets (0x60) that the game's
// inlined copies of them write.
REXCVAR_DEFINE_BOOL(fable2_ring_predication, true, "Fable2/GPU",
                    "Shader constants the game loads for one screen tile alone are taken for the first tile only: the scene is drawn once over "
                    "every tile. false: the last tile's stay (water without its mirror image, screen shadows read from the wrong place)")
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);
u32 g_ring_mask = 0;  // under g_ring_apply_mutex: the tile mask at the end of what was scanned (two bits a tile; 0: every tile)
bool RingPredicationOn() {
  static const bool on = REXCVAR_GET(fable2_ring_predication);
  return on;
}

void ApplyRingRegistersLocked(Device device, u32 ring) {
  if (!g_ring_sink || ring < g_ring_sink || ring >= g_ring_sink + RingSinkSize())
    return;
  if (g_ring_scanned < g_ring_sink || g_ring_scanned > ring)
    g_ring_scanned = g_ring_sink;
  u32 at = g_ring_scanned + 4;
  const u32 end = ring + 4;
  u64 vs_groups = 0, ps_groups = 0;
  static uint64_t applied = 0, logged_at = 0;
  for (u32 n = 0; at < end && n < 262144; ++n) {
    const u32 header = LoadGuestU32(at);
    const u32 type = header >> 30;
    u32 body = 0;
    if (type == 0) {
      const u32 reg = header & 0x7FFF;
      body = ((header >> 16) & 0x3FFF) + 1;
      if (header & 0x8000) {  // one register written body times
        if (reg >= 0x4000 && reg < 0x4928 && at + body * 4 < end) {
          const u32 value = LoadGuestU32(at + body * 4);
          const u32 offset = reg >= 0x4800 ? 0x480 + (reg - 0x4800) * 4 : 0x480 + 0x300 + (reg - 0x4000) * 4;
          device.SetW(offset, value);
        }
      } else {
        for (u32 k = 0; k < body && at + 4 + k * 4 < end; ++k) {
          const u32 r = reg + k;
          if (r < 0x4000 || r >= 0x4928)
            continue;
          const u32 value = LoadGuestU32(at + 4 + k * 4);
          if (r >= 0x4800) {
            device.SetW(0x480 + (r - 0x4800) * 4, value);  // fetch constants, then bools and loops (0x4900)
          } else {
            device.SetW(0x480 + 0x300 + (r - 0x4000) * 4, value);
            const u32 constant = (r - 0x4000) / 4;
            if (constant < 256)
              vs_groups |= u64(1) << (63 - constant / 4);
            else
              ps_groups |= u64(1) << (63 - (constant - 256) / 4);
          }
          ++applied;
        }
      }
    } else if (type == 1) {
      body = 2;
    } else if (type == 3) {
      body = ((header >> 16) & 0x3FFF) + 1;
      // LOAD_ALU_CONSTANT (0x2F): the constants from memory, read now (the GPU reads them when it gets there, so
      // the game may fill the memory after the call that wrote the packet). Words: the data's physical address, the
      // first register's dword offset in ALU constant memory (vertex 0..1023, pixel 1024..2047), the dword count.
      const u32 opcode = (header >> 8) & 0x7F;
      if (opcode == 0x60 && at + 4 < end)
        g_ring_mask = LoadGuestU32(at + 4);
      const bool later_tiles_only = (header & 1) && g_ring_mask && !(g_ring_mask & 3u);
      if (opcode == 0x2F && later_tiles_only && RingPredicationOn()) {
        static u32 said = 0;
        if (said < 8 && body >= 3 && at + 12 < end) {
          ++said;
          REXLOG_INFO("[fable2] constants for a later tile left out: tile mask {:08X}, from register {}, {} words (fable2_ring_predication)",
                      g_ring_mask, LoadGuestU32(at + 8) & 0xFFFF, LoadGuestU32(at + 12) & 0xFFFF);
        }
      } else if (opcode == 0x2F && body >= 3 && at + 12 < end) {
        const u32 address = LoadGuestU32(at + 4) & ~3u;
        const u32 first = LoadGuestU32(at + 8) & 0xFFFF;
        const u32 dwords = LoadGuestU32(at + 12) & 0xFFFF;
        const u8 *from = address < 0x20000000u ? GuestPhysicalPtr<const u8>(address) : GuestPtr<const u8>(address);
        if (from && dwords && first + dwords <= 2048) {
          // fable2-nx (2027-01-01): in one copy: some 20,000 words a frame, a call for each changed one. The float constants (0x780 to
          // 0x2780) are in no chunk the setters mark (TouchBit 0: below), so SetW did nothing else than store the word; both sides are
          // in the guest's byte order.
          static_assert(TouchBits(0x480 + 0x300, 2048 * 4) == 0);
          std::memcpy(device.bytes + 0x480 + 0x300 + first * 4, from, size_t(dwords) * 4);
          for (u32 c = first / 4; c <= (first + dwords - 1) / 4; ++c) {
            if (c < 256)
              vs_groups |= u64(1) << (63 - c / 4);
            else
              ps_groups |= u64(1) << (63 - (c - 256) / 4);
          }
          applied += dwords;
        }
      }
    }
    at += 4 + body * 4;
  }
  g_ring_scanned = ring;
  if (vs_groups)
    device.SetPending(0, device.Pending(0) | vs_groups);
  if (ps_groups)
    device.SetPending(1, device.Pending(1) | ps_groups);
  if (applied >= logged_at + 100000 || (applied && !logged_at)) {
    logged_at = applied;
    REXLOG_INFO("[renut] ring constants: {} register words copied into the device's constant image so far", applied);
  }
}

void ApplyRingRegisters(u32 device_va) {
  Device device = DeviceAt(device_va);
  if (!device)
    return;
  std::lock_guard lock(g_ring_apply_mutex);
  ApplyRingRegistersLocked(device, device.W(off::Ring));
}

// Before the tile mask of 'device_va' becomes 'mask'.
void NoteRingPredication(u32 device_va, u32 mask) {
  Device device = DeviceAt(device_va);
  if (!device)
    return;
  const u32 ring = device.W(off::Ring);
  if (!g_ring_sink || ring < g_ring_sink || ring >= g_ring_sink + RingSinkSize())
    return;  // (a recording device: its packets are not read here)
  std::lock_guard lock(g_ring_apply_mutex);
  ApplyRingRegistersLocked(device, ring);
  g_ring_mask = mask;
}

void RewindRing(Device device) {
  if (!device)
    return;
  // Port 1406: all three there already and compare-on-set on: SetW would write nothing.
  u64 ring_and_limit;
  u32 guarantee;
  std::memcpy(&ring_and_limit, device.bytes + off::Ring, sizeof(ring_and_limit));
  std::memcpy(&guarantee, device.bytes + off::RingGuarantee, sizeof(guarantee));
  if (ring_and_limit == g_ring_words.ring_and_limit && guarantee == g_ring_words.guarantee && g_setter_hot.touch_compare) [[likely]]
    return;
  if (!g_ring_sink)
    return;
  RingCensus(device.W(off::Ring));  // fable2-nx (2026-11-11)
  {
    std::lock_guard lock(g_ring_apply_mutex);  // fable2-nx (2026-11-12): the rest, then from the start again
    ApplyRingRegistersLocked(device, device.W(off::Ring));
    g_ring_scanned = g_ring_sink;
  }
  device.SetW(off::Ring, g_ring_sink);
  device.SetW(off::RingLimit, g_ring_sink + RingSinkSize());
  device.SetW(off::RingGuarantee, g_ring_sink + RingSinkSize() - kRingSinkGuaranteeMargin);
}

u32 KickOff(u32 device_va) {
  return KickOff_hook(device_va);
}

void BlockOnFence(u32 device_va, u32 fence) {
  BlockOnFence_hook(device_va, fence, 0, 0);
}

u32 GlobalDevice() {
  const u32 global = LoadGuestU32(kVdGlobalDeviceImportSlot);
  return global ? LoadGuestU32(global) : 0;
}

void Swap(u32 device_va, u32 front_buffer, u32 parameters) {
  D3DDevice_Swap_hook(device_va, front_buffer, parameters);
}

// CDevice::SetFence (0x82246420): with immediate fences the device writes the
// completion itself (unless +0x541C is set); otherwise the fence completes on
// the render thread, as a KickOff's. A device recording a command buffer
// would put it into the buffer, which runs on the host.
void SetFence(u32 device_va) {
  auto *bytes = GuestPtr<u8>(device_va);
  if (!bytes)
    return;
  if (bytes[kDeviceOffsetFlags2] & kDeviceFlagImmediateFences) {
    Device d = DeviceOf(device_va);
    const u32 fence = d.W(off::FenceTag);
    if (!d.W(off::FenceNoWrite)) {  // port 435: named in d3d_native.h
      if (auto *completion = GuestPtr<be_u32>(d.W(off::FenceCompletion))) {
        completion[0] = fence;
        completion[1] = (d.W(off::FenceRingBits) & 3) | d.W(off::Ring);  // port 435
      }
    }
    d.SetW(off::FenceTag, fence + 2);
    return;
  }
  if (!IsRecordingCommandBuffer(device_va))
    KickDevice(GuestPtr<d3d::Device>(device_va), device_va);
}

} // namespace renut::gpu::native

// Port 1406: the two that a game's draw thread calls around its work, for the drawing device.
namespace banjo::renut_gpu {
RENUT_QUICK_HOOK(D3DDevice_AddRef_hook, const u32 count = d.W(kDeviceOffsetReferenceCount) + 1;
                 d.SetW(kDeviceOffsetReferenceCount, count); ctx.r3.u64 = count; return true;)
RENUT_QUICK_HOOK(D3DDevice_AcquireThreadOwnership_hook, d.SetW(kDeviceOffsetOwnerThread, GuestThreadId(d, ctx.r13.u32)); return true;)
RENUT_QUICK_HOOK(D3DDevice_ReleaseThreadOwnership_hook, std::atomic_thread_fence(std::memory_order_seq_cst);  // eieio
                 d.SetW(kDeviceOffsetOwnerThread, 0); return true;)
}  // namespace banjo::renut_gpu

BANJO_RENUT_UNHOOKED_HOOK(sub_824E0590, D3DDevice_InsertCallback_hook);  // D3DDevice_InsertCallback  // fable2-nx: not hooked: fable2-nx's table (unhooked there)
BANJO_RENUT_HOOK(sub_82B9C1E8, D3DDevice_AddRef_hook);  // D3DDevice_AddRef  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(sub_82B9C258, D3DDevice_AcquireThreadOwnership_hook);  // D3DDevice_AcquireThreadOwnership  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(sub_82B9C298, D3DDevice_ReleaseThreadOwnership_hook);  // D3DDevice_ReleaseThreadOwnership  // fable2-nx: fable2-nx's table
BANJO_RENUT_UNHOOKED_HOOK(sub_824E6410, D3DDevice_GetDeviceCaps_hook);  // D3DDevice_GetDeviceCaps  // fable2-nx: not hooked: fable2-nx's table (unhooked there)
BANJO_RENUT_UNHOOKED_HOOK(sub_82641498, D3DDevice_GetDisplayMode_hook);  // D3DDevice_GetDisplayMode  // fable2-nx: not hooked: fable2-nx's table (unhooked there)
BANJO_RENUT_HOOK(sub_82B9B9F0, D3DDevice_BlockOnFence_hook);  // D3DDevice_BlockOnFence  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(ProcessAndProcessAndProcess1258_82B9C7F8, D3D_SynchronizeToPresentationInterval_hook);  // D3D_SynchronizeToPresentationInterval  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(sub_82B986E8, D3DResource_GetDevice_hook);  // D3DResource_GetDevice  // fable2-nx: fable2-nx's table
BANJO_RENUT_UNHOOKED_HOOK(sub_82BC8078, D3D_IsFusion_hook);  // D3D_IsFusion  // fable2-nx: not hooked: fable2-nx's table (unhooked there)
BANJO_RENUT_UNHOOKED_HOOK(sub_824DE218, D3DDevice_SetGammaRamp_hook);  // D3DDevice_SetGammaRamp  // fable2-nx: not hooked: fable2-nx's table (unhooked there)
BANJO_RENUT_UNHOOKED_HOOK(sub_824DE2F8, D3DDevice_SetPWLGamma_hook);  // D3DDevice_SetPWLGamma  // fable2-nx: not hooked: fable2-nx's table (unhooked there)
BANJO_RENUT_UNHOOKED_HOOK(sub_824D0598, Direct3D_CreateDevice_hook);  // Direct3D_CreateDevice  // fable2-nx: not hooked: fable2-nx's table (unhooked there)
// fable2-nx (2026-11-09, third console run: "Call to invalid or unregistered function at guest address 0x0" as the
// intro video ended): D3DDevice_QueryBufferSpace(device, DWORD *pUsed, DWORD *pRemaining), which N&B never calls (so
// reNut has no hook for it). On a no-hardware device (byte 10940 bit 0x80, which reNut sets on its devices) the
// original asks the command buffer being recorded (device+13516) through its callback (+180): reNut records none, so
// it called a null pointer. reNut has no ring to run out of: nothing used, plenty left (4 MB, the original's default
// ring size).
BANJO_RENUT_HOOK_RAW(ProcessAndProcessAndProcess1436_8217ECD8) {
  if (auto *used = GuestPtr<be_u32>(ctx.r4.u32))
    *used = 0u;
  if (auto *remaining = GuestPtr<be_u32>(ctx.r5.u32))
    *remaining = 0x400000u;
}

// fable2-nx (2026-11-10, fifth console run: black gameplay, the "3D Engine" thread at 100% CPU and no hook called,
// the stack samples in sub_8220BDD8 -> sub_8220BE78): IDirect3DQuery9::GetData(query, pData, size, flags) =
// sub_8220BE78, which N&B never calls (so reNut has no hook for it), and Fable's occlusion test sub_8220BDD8 spins on it
// until it returns S_OK. The original reads the query's end fence (+24) against the device's fence words, then the
// counts the GPU wrote at the query's result memory (+28). reNut runs no guest command buffer: the GPU writes nothing
// there, and a fence issued without a hooked KickOff never completes while the caller spins (it kicks only when its
// fence is the current one). So the answers come from here at once:
//   occlusion (type 9): every sample passed (out[0]; with 16 bytes asked, out[1] of out[3] pixels visible, 100%), so
//     Fable draws everything it tested (correct, at most slower);
//   event (8): done (TRUE);
//   screen extent (10): the whole screen (x0, y0, x1, y1 in pixels, then z min / max as floats 0 and 1).
// A query not issued yet (flags +20 without 0x40) and any other type: the original (an error code or S_OK with
// nothing written, no wait).
namespace {
constexpr u32 kQueryTypeEvent = 8;
constexpr u32 kQueryTypeOcclusion = 9;
constexpr u32 kQueryTypeScreenExtent = 10;
constexpr u32 kQueryOcclusionSamples = 0x10000;
}  // namespace

BANJO_RENUT_HOOK_RAW(sub_8220BE78) {
  const u32 query = ctx.r3.u32;
  const u32 out = ctx.r4.u32;
  const u32 size = ctx.r5.u32;
  const u8 *flags = query ? GuestPtr<u8>(query + 20) : nullptr;
  const u32 type = query ? LoadGuestU32(query + 4) : 0;
  if (!flags || !(*flags & 0x40) || !out ||
      (type != kQueryTypeEvent && type != kQueryTypeOcclusion && type != kQueryTypeScreenExtent)) {
    __imp__sub_8220BE78(ctx, base);
    return;
  }
  static std::atomic<u32> logged{0};
  if (!(logged.fetch_or(1u << type) & (1u << type)))
    REXLOG_INFO("[renut] D3DQuery_GetData: Fable's first type {} query answered at once (no GPU results under "
                "reNut; caller {:08X})", type, u32(ctx.lr));
  auto put = [&](u32 offset, u32 value) {
    if (offset + 4 <= size) *GuestPtr<be_u32>(out + offset) = value;
  };
  switch (type) {
    case kQueryTypeEvent:
      put(0, 1);
      break;
    case kQueryTypeOcclusion: {
      // fable2-nx (2026-11-23, fable2_occlusion_queries): the GPU's count when there is one (queued.h). The culling test
      // (sub_8220BDD8, 16 bytes) takes out[0] != 0 as visible and out[1] * 100 / out[3] as its percentage: 100 % or 0.
      u32 samples = kQueryOcclusionSamples;
      // fable2-nx (2026-12-31, fable2_occlusion_wait): a glare's count that is not in yet is S_FALSE with nothing written, unless the caller
      // asks for a flush (r6: D3DGETDATA_FLUSH), whose loop waits.
      bool wait = false;
      if (!OcclusionQueryAnswer(query, size < 16, samples, ctx.r6.u32 ? nullptr : &wait))
        samples = kQueryOcclusionSamples;
      if (wait) {
        ctx.r3.u64 = 1;
        return;
      }
      put(0, samples);
      if (size >= 16) {
        put(4, samples ? 1u : 0u);
        put(8, 0);
        put(12, 1);
      }
      break;
    }
    case kQueryTypeScreenExtent:
      put(0, 0);
      put(4, 0);
      put(8, 1280);
      put(12, 720);
      put(16, std::bit_cast<u32>(0.0f));
      put(20, std::bit_cast<u32>(1.0f));
      break;
  }
  ctx.r3.u64 = 0;  // S_OK
}

// fable2-nx (2026-11-23, fable2_occlusion_queries): D3DQuery_Issue(query, flags) = sub_822195E8 (the function that
// writes the 0xFFFFFEED sentinel): flags bit 1 BEGIN, bit 0 END; the query's device at +0, its type at +4 (9:
// occlusion). The original runs (its packets, the issued flag and fence GetData checks), then an occlusion query's begin
// or end is queued in draw order for the render thread (queued.h). Its callers call it directly (__imp__) until
// tools/direct_calls.py --redo (post_codegen.py) sees this hook.
BANJO_RENUT_HOOK_RAW(sub_822195E8) {
  const u32 query = ctx.r3.u32;
  const u32 flags = ctx.r4.u32;
  const u32 device = query ? LoadGuestU32(query) : 0;
  const u32 type = query ? LoadGuestU32(query + 4) : 0;
  if (device && type == kQueryTypeOcclusion && (flags & 2))
    QueueQueryBegin(device, query);
  __imp__sub_822195E8(ctx, base);
  if (device && type == kQueryTypeOcclusion && (flags & 1))
    QueueQueryEnd(device, query);
}

// fable2-nx (2026-11-07, first console run: "Record heap used before Init", every reNut record null): Fable has no
// Direct3D_CreateDevice of its own. Its engine (sub_82B69978) allocates the device itself (24,192 bytes, the original's
// size), sets its behaviour flags (+23980) and calls CDevice::Initialize(device, present_parameters) = sub_82BA0220,
// then keeps r31, the device, in its global (0x8336019C) and uses it from there. So reNut creates its own device where
// CDevice::Initialize is called, as Direct3D_CreateDevice (title device, Fable's flags and present parameters), and
// hands it back in r31 (the caller's register the device is in: it is stored right after a nonzero return). Fable's
// own block is left unused (24 KB). Its no-hardware devices (sub_82A96DB0) are set up with the original code, whose
// XenonGpu_Initialize and InitializeApiState reNut hooks.
BANJO_RENUT_HOOK_RAW(sub_82BA0220) {
  const u32 fable_block = ctx.r3.u32;
  const u32 present_parameters = ctx.r4.u32;
  const u32 behavior_flags = fable_block ? LoadGuestU32(fable_block + d3d::kDeviceOffsetBehaviorFlags) : 0;
  ctx.r3.u64 = 0;                     // Adapter
  ctx.r4.u64 = 1;                     // D3DDEVTYPE_HAL: the title device
  ctx.r5.u64 = 0;
  ctx.r6.u64 = behavior_flags;
  ctx.r7.u64 = present_parameters;
  ctx.r8.u64 = fable_block;           // the out pointer: the first word of Fable's unused block
  ::rex::ppc::HostToGuestFunction<Direct3D_CreateDevice_hook>(ctx, base);
  const u32 hr = ctx.r3.u32;
  const u32 device = fable_block ? LoadGuestU32(fable_block) : 0;
  if (hr == 0 && device) {
    ctx.r31.u64 = device;
    ctx.r3.u64 = 1;
  } else {
    RGPU_ERROR("fable2-nx: CDevice::Initialize: reNut's device was not created ({:#x})", hr);
    ctx.r3.u64 = 0;
  }
}
BANJO_RENUT_HOOK(sub_82B9C200, D3DDevice_Release_hook);  // D3DDevice_Release  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(sub_82B9F958, D3D_XenonGpu_Initialize_hook);  // D3D_XenonGpu_Initialize  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(sub_82B9FB28, D3D_InitializeApiState_hook);  // D3D_InitializeApiState  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(sub_82B9FD98, D3D_InitializePresentationParameters_hook);  // D3D_InitializePresentationParameters  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(sub_82BA04A8, D3D_CDevice_Uninitialize_hook);  // D3D_CDevice_Uninitialize  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(FastHelper_821E8D20, KickOff_hook);  // D3D_CDevice_KickOff  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(ProcessAndProcessAndProcess939_821E8B98, KickOffSegment_hook);  // D3D_CDevice_KickOffSegment  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(ProcessAndProcessAndProcess764_82213C10, BeginRingBig_hook);  // D3D_CDevice_BeginRingBig  // fable2-nx: fable2-nx's table
BANJO_RENUT_UNHOOKED_HOOK(sub_8255A200, BeginRingManual_hook);  // D3D_CDevice_BeginRingManual  // fable2-nx: not hooked: fable2-nx's table (unhooked there)
BANJO_RENUT_HOOK(ProcessAndProcessAndProcess528_822065F0, RingBufferDeviceAllocate_hook);  // D3D_RingBufferDeviceAllocate  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(ProcessAndProcessAndProcess529_82206820, AllocateInlineData_hook);  // D3D_CDevice_AllocateInlineData  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(sub_82B9BA58, D3DDevice_SetRingBufferParameters_hook);  // D3DDevice_SetRingBufferParameters  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(MainRenderLoop_82B9CD68, D3DDevice_Swap_hook);  // D3DDevice_Swap  // fable2-nx: fable2-nx's table (not SHARED: the base has no Fable override of it; fable2-nx's was its PC diagnostics, fps_meter.h)
BANJO_RENUT_UNHOOKED_HOOK(sub_82640818, D3DDevice_BeginCommandBuffer_hook);  // D3DDevice_BeginCommandBuffer  // fable2-nx: not hooked: fable2-nx's table (unhooked there)
BANJO_RENUT_UNHOOKED_HOOK(sub_82640DE8, D3DDevice_EndCommandBuffer_hook);  // D3DDevice_EndCommandBuffer  // fable2-nx: not hooked: fable2-nx's table (unhooked there)
BANJO_RENUT_UNHOOKED_HOOK(sub_821F1A78, D3DDevice_RunCommandBuffer_hook);  // D3DDevice_RunCommandBuffer  // fable2-nx: not hooked: fable2-nx's table (unhooked there)
BANJO_RENUT_HOOK_SHARED(FrameLimiterWait_82242628, BlockOnFence_hook);  // D3D_CDevice_BlockOnFence  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK_SHARED(GpuProgressCheck_82B9BF90, CBlocker_Check_hook);  // D3D_CBlocker_Check  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(ProcessAndProcessAndProcess1320_821F6140, IsFencePending_hook);  // D3DDevice_IsFencePending  // fable2-nx: fable2-nx's table

// Port 1720 (gpu/d3d/code_ahead.h): what a kick and a Swap run.
RENUT_CODE_PIECE(g_code_kick_device, kKick, &KickDevice, 4);
RENUT_CODE_PIECE(g_code_kick_off, kKick, &renut::gpu::native::KickOff, 4);
RENUT_CODE_PIECE(g_code_kick_fence, kKick, &banjo::renut_gpu::checks::QueueKickFlushAndFence, 2);
RENUT_CODE_PIECE(g_code_kick_here, kKick, &renut::gpu::render_thread::KickHere, 10);  // port 1889: what a kick runs since port 1885
RENUT_CODE_PIECE(g_code_kick_callbacks, kKick, &renut::gpu::RunReadyCallbacks, 4);
RENUT_CODE_PIECE(g_code_kick_ring, kKick, &renut::gpu::native::RewindRing, 2);
RENUT_CODE_PIECE(g_code_swap, kSwap, &D3DDevice_Swap_hook, 17);
RENUT_CODE_PIECE(g_code_swap_queue, kSwap, &renut::gpu::render_thread::QueueFrame, 10);
RENUT_CODE_PIECE(g_code_swap_stats, kSwap, &renut::frame_stats::OnGameFrame, 23);
RENUT_CODE_PIECE(g_code_swap_fence, kSwap, &banjo::renut_gpu::checks::QueueKickFlushAndFence, 2);
RENUT_CODE_PIECE(g_code_swap_here, kSwap, &renut::gpu::render_thread::KickHere, 10);
RENUT_CODE_PIECE(g_code_swap_callbacks, kSwap, &renut::gpu::RunReadyCallbacks, 4);
