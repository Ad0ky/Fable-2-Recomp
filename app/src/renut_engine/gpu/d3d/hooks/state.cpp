/**
 * @file    gpu/d3d/hooks/state.cpp
 * @brief   N&B's D3D state calls, hooked with the native ports (d3d_native.h).
 *
 * The render and sampler state setters are the ones N&B's state tables name
 * (D3D::InitializeApiState puts them into every device's dispatch table,
 * which the game's inline SetRenderState / SetSamplerState call through).
 * The rest are D3DDevice_Set* and the CDevice internals that write the ring.
 */
#include "renut_engine/gpu/ssasr_host50.h"  // ssasr-nx (2026-11-26, batch 4)
#include <rex/latched_switch.h>  // port 459
#include <cstring>

#include <rex/hook.h>

#include "renut_engine/gpu/banjo_renut_select.h"
#include <rex/types.h>

#include "renut_engine/gpu/d3d/d3d_native.h"
#include "renut_engine/gpu/d3d/d3d_native_setters.h"  // port 1402
#include "renut_engine/gpu/guest/guest_memory.h"
#include "renut_engine/gpu/banjo_renut_tuning.h"  // blur-nx (2026-11-10, port 76; its key 213): OcclusionQueriesOn
#include "renut_engine/gpu/log.h"
#include "renut_engine/gpu/render/surfaces.h"  // blur-nx (2026-11-10, port 76; its key 215): NoteSurfaceHeader
#include "renut_engine/gpu/backend/queued.h"  // dmc_devil-nx: FlushDeferredVertices (D3DDevice_EndIndexedVertices_hook)
// Port 395 (Gears-NX): real occlusion queries (renut_occlusion_real)
#include "renut_engine/gpu/backend/backend.h"
#include "renut_engine/gpu/banjo_renut_record.h"  // record::ReportCounter
#include "renut_engine/gpu/banjo_renut_checks.h"  // port 1091: QueueKickFlush
#include "renut_engine/gpu/backend/render_thread.h"
#include "renut_engine/gpu/backend/video.h"
#include "renut_engine/gpu/guest/command_buffers.h"
#include <atomic>
#include <memory>
#include <mutex>
#include <unordered_map>
#include <plume_render_interface.h>
#if defined(PLUME_DEKO3D)
#include <plume_deko3d.h>
#endif
#include <algorithm>
#include <bit>
#include <chrono>
#include <thread>  // port 1091

#include <rex/cvar.h>
#include "renut_engine/gpu/d3d/gpu_constants_rule.h"  // port 2022 (tested)
#include "renut_engine/gpu/occlusion_count_rule.h"  // port 550 (tested)
#include "renut_engine/gpu/occlusion_box_history.h"  // port 2474 (tested)
#include "renut_engine/gpu/render/draw.h"            // port 2474: GuestRangeReadable
#include "renut_engine/gpu/render/vertex_format.h"   // port 2474

// katamari-nx (2026-11-24, the collection screen's columns 2 and 4): the game's viewport and scissor calls as given,
// and what the device holds after each, for a short window.
REXCVAR_DEFINE_INT32(katamari_diag_viewport_log_s, 0, "Katamari/Debug",
                     "Diagnostic: this many seconds after the first SetViewport, log the next "
                     "katamari_diag_viewport_log_count SetViewport / SetScissorRect calls with their arguments and the "
                     "device's viewport and window scissor after each ([vplog]; 0 = off)");
REXCVAR_DEFINE_INT32(katamari_diag_viewport_log_count, 400, "Katamari/Debug",
                     "Diagnostic: how many calls katamari_diag_viewport_log_s logs");
// dmc_devil-nx (527367bb, its D3DDevice_EndVertices_hook; BUGLOG DMC-02): see D3DDevice_EndIndexedVertices_hook.
REXCVAR_DEFINE_BOOL(dmc_end_vertices_flush, true, "Banjo/Enhancements",
                    "dmc_devil-nx: the end of a Begin*Vertices draw (EndIndexedVertices, or XDK 21119's called "
                    "EndVertices, where a port binds the same body) queues the device's deferred draw at once, with "
                    "its vertices and indices as the game has written them, as an ordinary draw is queued at its call "
                    "(on the 360 the inline data is complete in the ring at End). Exact: the device's next hook "
                    "copied the same bytes. "
                    "Inert until a port binds the hook. false: the ring pointer restored only, as before")
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);

using namespace renut::gpu;

namespace {

// katamari_diag_viewport_log_s, read once (0: no [vplog]).
int32_t ViewportLogAt() {
  static std::atomic<int64_t> at_slot{std::numeric_limits<int64_t>::min()};  // port 1178
  return ::rex::LatchedInt(at_slot, [] { return REXCVAR_GET(katamari_diag_viewport_log_s); });
}
// Whether this call is in its window (game thread only): from that second for 15 s, calls
// that pass 'wanted' (the full-screen ones are thousands a frame), at most katamari_diag_viewport_log_count.
bool ViewportLogOn(bool wanted) {
  const int32_t at = ViewportLogAt();
  static const auto start = std::chrono::steady_clock::now();
  static int32_t left = REXCVAR_GET(katamari_diag_viewport_log_count);
  const auto since = std::chrono::steady_clock::now() - start;
  if (!wanted || left <= 0 || since < std::chrono::seconds(at) || since > std::chrono::seconds(at + 15))
    return false;
  --left;
  return true;
}

void ViewportLogAfter(const char *what, u32 device) {
  const native::Device d = native::ReadDevice(device);
  if (!d)
    return;
  const auto f = [&](u32 o) { return std::bit_cast<float>(d.W(o)); };
  const u32 tl = d.W(native::off::WindowScissorTL), br = d.W(native::off::WindowScissorBR);
  RGPU_INFO("[vplog]   after {}: viewport {} {} {} {} | scissor rect {} {} {} {} test {} | window {},{} - {},{} | "
            "vport x {} + {} y {} + {}",
            what, f(d3d::kDeviceOffsetViewport), f(d3d::kDeviceOffsetViewport + 4), f(d3d::kDeviceOffsetViewport + 8),
            f(d3d::kDeviceOffsetViewport + 12), i32(d.W(d3d::kDeviceOffsetScissorRect)),  // fable2-nx: d3d.h's, not Katamari's numbers
            i32(d.W(d3d::kDeviceOffsetScissorRect + 4)), i32(d.W(d3d::kDeviceOffsetScissorRect + 8)),
            i32(d.W(d3d::kDeviceOffsetScissorRect + 12)), d.W(d3d::kDeviceOffsetScissorTestEnable), tl & 0x7FFF, (tl >> 16) & 0x7FFF, br & 0x7FFF, (br >> 16) & 0x7FFF,
            f(0x2908), f(0x290C), f(0x2910), f(0x2914));
}

// Port 1402 (host code round, 2026-12-27): the function of a hook with a short way (QuickHook, below the hooks) is a call of its
// own, not part of the hook: what the short way leaves.
#define QUICK_HOOKS_REST [[gnu::noinline]]
// (Port 1402: the drawing device's calls take the short way, QuickHook below the hooks; these are what is left.)
template <u32 State>
void SetRenderStateHook(u32 device, u32 value) {
  native::SetRenderStateHooked(device, State, value);
}

template <u32 State>
void SetSamplerStateHook(u32 device, u32 sampler, u32 value) {
  native::SetSamplerStateHooked(device, sampler, State, value);
}

template <u32 State>
u32 GetRenderStateHook(u32 device) {
  return native::GetRenderState(device, State);
}

template <u32 State>
u32 GetSamplerStateHook(u32 device, u32 sampler) {
  return native::GetSamplerState(device, sampler, State);
}

// The device's AddRef of a resource it hands out (D3DResource_AddRef,
// resource.cpp).
u32 AddRefResource(u32 resource) {
  return native::AddRefResource(resource);
}

// D3DSurface *GetRenderTarget(D3DDevice*, DWORD Index) [0x82636ED0]
u32 D3DDevice_GetRenderTarget_hook(u32 device, u32 index) {
  const native::Device d = native::ReadDevice(device);
  const u32 surface = d && index < 4 ? d.W(native::off::RenderTargets + index * 4) : 0;
  if (surface)
    AddRefResource(surface);
  return surface;
}

// D3DSurface *GetDepthStencilSurface(D3DDevice*) [0x82636F10]
u32 D3DDevice_GetDepthStencilSurface_hook(u32 device) {
  const native::Device d = native::ReadDevice(device);
  const u32 surface = d ? d.W(native::off::DepthStencil) : 0;
  if (surface)
    AddRefResource(surface);
  return surface;
}

// D3DVertexBuffer *GetStreamSource(D3DDevice*, UINT StreamNumber,
//     UINT *pOffsetInBytes, UINT *pStride) [0x82636E40]: the offset is the
// stream's fetch constant address less the buffer's.
u32 D3DDevice_GetStreamSource_hook(u32 device, u32 stream, mapped_u32 offset, mapped_u32 stride) {
  const native::Device d = native::ReadDevice(device);
  if (!d || stream >= 16)
    return 0;
  const u32 buffer = d.W(native::off::StreamSources + stream * 4);
  u32 bytes = 0;
  if (buffer) {
    const u32 fetch = d.W(native::off::TextureFetch + (95 - stream) * 8);
    bytes = fetch - native::GpuAddress(GuestPtr<const be_u32>(buffer)[6]);
    AddRefResource(buffer);
  }
  if (offset)
    *offset = bytes;
  if (stride)
    *stride = u32(d.B(native::off::StreamStrides + stream)) << 2;
  return buffer;
}

// void D3DDevice_GetViewport(D3DDevice*, D3DVIEWPORT9*) [0x82244B18]
void D3DDevice_GetViewport_hook(u32 device, mapped_u32 viewport) {
  const native::Device d = native::ReadDevice(device);
  if (!d || !viewport)
    return;
  for (u32 i = 0; i < 4; ++i)  // fctidz, the low word
    viewport[i] = u32(native::TruncateToI64(d.F(d3d::kDeviceOffsetViewport + i * 4)));  // dmc_devil-nx: d3d.h's (fable2-nx (N&B TU3->Fable 2): 0x3170->0x3168)
  viewport[4] = d.W(d3d::kDeviceOffsetViewport + 16);  // min z, 0x3170 (fable2-nx (N&B TU3->Fable 2): 0x3180->0x3178)
  viewport[5] = d.W(d3d::kDeviceOffsetViewport + 20);  // max z, 0x3174 (fable2-nx (N&B TU3->Fable 2): 0x3184->0x317C)
}

// void D3DDevice_SetClipPlane(D3DDevice*, DWORD Index, const float *pPlane) [0x826370E8]
void D3DDevice_SetClipPlane_hook(u32 device, u32 index, mapped_u32 plane) {
  native::Device d = native::DeviceOf(device);
  if (!d || !plane || index >= 6)
    return;
  const u32 words[4] = {plane[0], plane[1], plane[2], plane[3]};
  d.SetWords(0x2820 + index * 16, words);
  d.Dirty(4, u64(1) << (54 - index));
}

// void D3DDevice_SetVertexFetchConstant(D3DDevice*, UINT VertexFetchRegister,
//     D3DVertexBuffer*, UINT Offset) [0x82637138]: a vertex fetch slot of the
// 3 in a fetch constant, made a vertex fetch constant first.
void D3DDevice_SetVertexFetchConstant_hook(u32 device, u32 reg, u32 vertex_buffer, u32 offset) {
  native::Device d = native::DeviceOf(device);
  const auto *vb = vertex_buffer ? GuestPtr<const be_u32>(vertex_buffer) : nullptr;
  if (!d || !vb || reg > 0x5F)
    return;
  const u32 slot = (0x5F - reg) / 3;
  const u32 part = (0x5F - reg) - slot * 3;
  const u32 constant = native::off::TextureFetch + slot * 24;
  const u32 type = d.W(constant) & 3;
  if (type == 0 || type == 2)
    std::memset(d.bytes + constant, 0, 24);
  d.TouchRange(constant, 24);  // banjo-nx (2026-10-26, banjo_renut_tags)
  d.SetW(constant, native::Insert(d.W(constant), 1, 0, 2));
  d.Dirty(3, u64(1) << (31 - slot));
  d.SetW(constant + part * 8, native::GpuAddress(u32(vb[6]) + offset));
  d.SetW(constant + part * 8 + 4, native::Insert(u32(vb[7]) - offset, 1, 28, 2));
}

// The boolean and integer shader constants (D3DDevice_Set{Vertex,Pixel}
// ShaderConstant{B,I}): bits from 0x2780 (vertex) / 0x2790 (pixel), a word
// of x, y, z bytes each from 0x27A0 / 0x27E0.
void SetShaderConstantsB(u32 device, u32 base, u32 start, mapped_u32 data, u32 count) {
  native::Device d = native::DeviceOf(device);
  if (!d || !data)
    return;
  // pgr4-nx (2026-12-10, the main game thread's host code): each word's bits gathered and set once (SetW's
  // compare-on-set and mark once a word, not once a bool). The same words, the same marks.
  for (u32 i = 0; i < count;) {
    const u32 first = start & 31;
    const u32 n = std::min<u32>(32 - first, count - i);
    u32 mask = 0, bits = 0;
    for (u32 k = 0; k < n; ++k) {
      mask |= 1u << (first + k);
      bits |= (u32(data[i + k]) & 1) << (first + k);
    }
    const u32 word = base + (start >> 5) * 4;
    d.SetW(word, (d.W(word) & ~mask) | bits);
    i += n;
    start += n;
  }
  d.Dirty(4, u64(1) << 56);
}

void SetShaderConstantsI(u32 device, u32 base, u32 start, mapped_u32 data, u32 count) {
  native::Device d = native::DeviceOf(device);
  if (!d || !data)
    return;
  for (u32 i = 0; i < count; ++i) {
    const u32 x = u32(data[i * 4]) & 0xFF, y = u32(data[i * 4 + 1]) & 0xFF;
    const u32 z = u32(data[i * 4 + 2]) & 0xFF;
    d.SetW(base + (start + i) * 4, (z << 16) | (y << 8) | x);
  }
  d.Dirty(4, u64(1) << 56);
}

// void D3DDevice_SetVertexShaderConstantB(D3DDevice*, UINT StartRegister,
//     const BOOL*, UINT BoolCount) [0x821F0B40], and the others alike.
void D3DDevice_SetVertexShaderConstantB_hook(u32 device, u32 start, mapped_u32 data, u32 count) {
  SetShaderConstantsB(device, 0x2780, start, data, count);
}
void D3DDevice_SetPixelShaderConstantB_hook(u32 device, u32 start, mapped_u32 data, u32 count) {
  SetShaderConstantsB(device, 0x2790, start, data, count);
}
void D3DDevice_SetVertexShaderConstantI_hook(u32 device, u32 start, mapped_u32 data, u32 count) {
  SetShaderConstantsI(device, 0x27A0, start, data, count);
}
void D3DDevice_SetPixelShaderConstantI_hook(u32 device, u32 start, mapped_u32 data, u32 count) {
  SetShaderConstantsI(device, 0x27E0, start, data, count);
}

// void D3DDevice_EndIndexedVertices(D3DDevice*) [0x8263ED90]: the inline end
// of BeginIndexedVertices, back to the ring pointer it saved.
// dmc_devil-nx (527367bb): XDK 21119 ends both Begin*Vertices forms with a called D3DDevice_EndVertices (DmC's
// sub_8253A390, "D3DDevice_EndVertices / EndIndexedVertices"); a port at such an XDK binds this body there:
//   BANJO_RENUT_HOOK(sub_<its address>, D3DDevice_EndIndexedVertices_hook);
// The saved ring pointer is d3d.h's kDeviceOffsetVerticesRingEnd (0x3474 here, the literal before), the one
// BeginVertices / BeginIndexedVertices store, so a port's remap of d3d.h moves both.
void D3DDevice_EndIndexedVertices_hook(u32 device) {
  native::Device d = native::DeviceOf(device);
  if (d)
    d.SetW(native::off::Ring, d.W(d3d::kDeviceOffsetVerticesRingEnd));  // fable2-nx (N&B TU3->Fable 2): 0x3484->0x3484
  // dmc_devil-nx (dmc_end_vertices_flush): the draw's data is complete here; queued now rather than at the device's
  // next hook (the same bytes: the game writes a Begin*Vertices draw's data only between Begin and End).
  static std::atomic<int8_t> flush_latch{0};  // port 459: latched without a guard
  const bool flush = ::rex::LatchedFlag(flush_latch, [&] { return bool(REXCVAR_GET(dmc_end_vertices_flush)); });
  if (flush && d)
    FlushDeferredVertices(device);
}

// void D3DDevice_SetTexture(D3DDevice*, DWORD Sampler, D3DBaseTexture*,
//     UINT64 PendingMask3) [0x821FE558]; the mask is the sampler's fetch
// constant bit, which the port derives from Sampler.
QUICK_HOOKS_REST void D3DDevice_SetTexture_hook(u32 device, u32 sampler, u32 texture) {
  namespace h50 = ::ssasr::host50;
  if (h50::CensusOn()) [[unlikely]] {  // ssasr-nx (2026-11-26, batch 4 #50, #8): its time, and whether it changed anything
    const native::Device d = native::DeviceAt(device);
    const uint64_t before = d ? native::g_touch[d.slot].chunks : 0;
    if (d)
      native::g_touch[d.slot].chunks = 0;
    const uint64_t t0 = h50::Ticks();
    native::SetTexture(d, sampler, texture);
    h50::Add(h50::kTextureTicks, h50::Ticks() - t0);
    h50::Add(h50::kTextureCalls);
    if (d) {
      if (!native::g_touch[d.slot].chunks)
        h50::Add(h50::kTextureSame);
      native::g_touch[d.slot].chunks |= before;
    }
    return;
  }
  native::SetTexture(native::DeviceAt(device), sampler, texture);
}

// void D3DDevice_SetStreamSource(D3DDevice*, UINT StreamNumber, D3DVertexBuffer*,
//     UINT OffsetInBytes, UINT Stride, UINT64 PendingMask3) [0x821F9438]
QUICK_HOOKS_REST void D3DDevice_SetStreamSource_hook(u32 device, u32 stream, u32 vertex_buffer, u32 offset,
                                    u32 stride) {
  namespace h50 = ::ssasr::host50;
  if (h50::CensusOn()) [[unlikely]] {  // ssasr-nx (2026-11-26, batch 4 #50, #12)
    const native::Device d = native::DeviceAt(device);
    const uint64_t before = d ? native::g_touch[d.slot].chunks : 0;
    if (d)
      native::g_touch[d.slot].chunks = 0;
    const uint64_t t0 = h50::Ticks();
    native::SetStreamSource(d, stream, vertex_buffer, offset, stride);
    h50::Add(h50::kStreamTicks, h50::Ticks() - t0);
    h50::Add(h50::kStreamCalls);
    if (d) {
      if (!native::g_touch[d.slot].chunks)
        h50::Add(h50::kStreamSame);
      native::g_touch[d.slot].chunks |= before;
    }
    return;
  }
  native::SetStreamSource(native::DeviceAt(device), stream, vertex_buffer, offset, stride);
}

// void D3DDevice_SetIndices(D3DDevice*, D3DIndexBuffer*) [0x821DE438]
QUICK_HOOKS_REST void D3DDevice_SetIndices_hook(u32 device, u32 index_buffer) {
  native::SetIndices(native::DeviceAt(device), index_buffer);
}

// void D3DDevice_SetVertexDeclaration(D3DDevice*, D3DVertexDeclaration*) [0x821D5060]
QUICK_HOOKS_REST void D3DDevice_SetVertexDeclaration_hook(u32 device, u32 declaration) {
  native::SetVertexDeclaration(native::DeviceAt(device), declaration);
}

// Port 1408 (host code round, 2026-12-27): the [vplog] diagnostic's side of the three hooks below, out of them: each does the
// whole call with its two lines and says so, or says that this call is not one to log.
[[gnu::cold, gnu::noinline]] bool LoggedSetViewport(u32 device, u32 viewport) {
  const auto *v = GuestPtr<const be_u32>(viewport);
  if (!v || !ViewportLogOn(u32(v[2]) <= 300 || u32(v[3]) <= 300))
    return false;
  RGPU_INFO("[vplog] SetViewport(struct {:08X}): {} {} {} {} z {} {}", viewport, u32(v[0]), u32(v[1]), u32(v[2]),
            u32(v[3]), std::bit_cast<float>(u32(v[4])), std::bit_cast<float>(u32(v[5])));
  native::SetViewport(native::DeviceOf(device), viewport);
  ViewportLogAfter("SetViewport", device);
  return true;
}
[[gnu::cold, gnu::noinline]] bool LoggedSetViewport(u32 device, float x, float y, float width, float height, float min_z,
                                                    float max_z) {
  if (!ViewportLogOn(width <= 300.0f || height <= 300.0f))
    return false;
  RGPU_INFO("[vplog] D3D::SetViewport(floats): {} {} {} {} z {} {}", x, y, width, height, min_z, max_z);
  native::SetViewport(native::DeviceOf(device), x, y, width, height, min_z, max_z);
  ViewportLogAfter("D3D::SetViewport", device);
  return true;
}
[[gnu::cold, gnu::noinline]] bool LoggedSetScissorRect(u32 device, mapped_u32 rect) {
  const i32 r[4] = {i32(u32(rect[0])), i32(u32(rect[1])), i32(u32(rect[2])), i32(u32(rect[3]))};
  if (!ViewportLogOn(!(r[0] == 0 && r[1] == 0 && ((r[2] == 65535 && r[3] == 65535) || (r[2] == 1280 && r[3] == 720)))))
    return false;
  RGPU_INFO("[vplog] SetScissorRect: {} {} {} {}", r[0], r[1], r[2], r[3]);
  native::SetScissorRect(native::DeviceOf(device), r[0], r[1], r[2], r[3]);
  ViewportLogAfter("SetScissorRect", device);
  return true;
}

// void D3DDevice_SetViewport(D3DDevice*, const D3DVIEWPORT9*) [0x821F2090]
QUICK_HOOKS_REST void D3DDevice_SetViewport_hook(u32 device, u32 viewport) {
  if (ViewportLogAt() > 0 && LoggedSetViewport(device, viewport)) [[unlikely]]
    return;
  native::SetViewport(native::DeviceAt(device), viewport);
}

// void D3D::SetViewport(D3DDevice*, float X, float Y, float Width, float Height,
//     float MinZ, float MaxZ) [0x821F2110]
void D3D_SetViewport_hook(u32 device, float x, float y, float width, float height, float min_z,
                          float max_z) {
  if (ViewportLogAt() > 0 && LoggedSetViewport(device, x, y, width, height, min_z, max_z)) [[unlikely]]
    return;
  native::SetViewport(native::DeviceAt(device), x, y, width, height, min_z, max_z);
}

// void D3DDevice_SetScissorRect(D3DDevice*, const RECT*) [0x821F2368]
QUICK_HOOKS_REST void D3DDevice_SetScissorRect_hook(u32 device, mapped_u32 rect) {
  if (!rect)
    return;
  if (ViewportLogAt() > 0 && LoggedSetScissorRect(device, rect)) [[unlikely]]
    return;
  native::SetScissorRect(native::DeviceAt(device), i32(u32(rect[0])), i32(u32(rect[1])),
                         i32(u32(rect[2])), i32(u32(rect[3])));
}

// void D3D::SetSurfaceClip(CDevice*, int, int, int, int) [0x821F2460]: the
// window scissor and per-tile clip packets, nothing else.
void D3D_SetSurfaceClip_hook(u32 /*device*/, u32, u32, u32, u32) {}

// void D3DDevice_SetRenderTarget(D3DDevice*, DWORD Index, D3DSurface*) [0x82248BD0]
QUICK_HOOKS_REST void D3DDevice_SetRenderTarget_hook(u32 device, u32 index, u32 surface) {
  NoteSurfaceHeader(surface);  // blur-nx (2026-11-10, port 76; its key 215: blur_renut_stack_surface_headers)
  native::SetRenderTarget(native::DeviceOf(device), index, surface);
}

// void D3DDevice_SetDepthStencilSurface(D3DDevice*, D3DSurface*) [0x82248FB0]
QUICK_HOOKS_REST void D3DDevice_SetDepthStencilSurface_hook(u32 device, u32 surface) {
  NoteSurfaceHeader(surface);  // blur-nx (2026-11-10, port 76; its key 215: blur_renut_stack_surface_headers)
  native::SetDepthStencilSurface(native::DeviceOf(device), surface);
}

// void D3D::SetSurfaceInfo(CDevice*, D3DSurface*) [0x82248F20]
void D3D_SetSurfaceInfo_hook(u32 device, u32 surface) {
  native::SetSurfaceInfo(native::DeviceOf(device), surface);
}

// void D3DDevice_SetPredication(D3DDevice*, DWORD PredicationMask) [0x821F9A48]
QUICK_HOOKS_REST void D3DDevice_SetPredication_hook(u32 device, u32 mask) {
  native::NoteRingPredication(device, mask);  // fable2-nx (2026-12-31): what the ring holds was for the tiles before
  native::SetPredication(native::DeviceOf(device), mask);
}

// void D3DDevice_SetCommandBufferPredication(D3DDevice*, DWORD TilePredication,
//     DWORD RunPredication) [0x826411C0]
void D3DDevice_SetCommandBufferPredication_hook(u32 device, u32 tile_predication,
                                                u32 run_predication) {
  native::NoteRingPredication(device, tile_predication);  // fable2-nx (2026-12-31)
  native::SetCommandBufferPredication(native::DeviceOf(device), tile_predication,
                                      run_predication);
}

// void D3DDevice_SetShaderGPRAllocation(D3DDevice*, DWORD Flags,
//     DWORD VertexShaderCount, DWORD PixelShaderCount) [0x821EFD38]
void D3DDevice_SetShaderGPRAllocation_hook(u32 device, u32 flags, u32 vertex_count,
                                           u32 pixel_count) {
  native::SetShaderGPRAllocation(native::DeviceOf(device), flags, vertex_count, pixel_count);
}

// void D3D::CleanupGprAllocationSetup(CDevice*) [0x82637208]
void D3D_CleanupGprAllocationSetup_hook(u32 device) {
  native::CleanupGprAllocationSetup(native::DeviceOf(device));
}

// void D3DDevice_SetScreenExtentQueryMode(D3DDevice*, D3DSCREENEXTENTQUERYMODE)
// [0x826414C0]
void D3DDevice_SetScreenExtentQueryMode_hook(u32 device, u32 mode) {
  native::SetScreenExtentQueryMode(native::DeviceOf(device), mode);
}

// void D3DDevice_UnsetAll(D3DDevice*) [0x82634C10]
void D3DDevice_UnsetAll_hook(u32 device) {
  native::UnsetAll(native::DeviceOf(device));
}

// void D3D::ResetAllState(CDevice*, BOOL) [0x82255C98]
void D3D_ResetAllState_hook(u32 device, u32 /*skip_packets*/) {
  native::ResetAllState(native::DeviceOf(device));
}

// void D3D::InvalidateConstants(D3DDevice*) [0x82634B90]
void D3D_InvalidateConstants_hook(u32 device) {
  native::InvalidateConstants(native::DeviceOf(device));
}

// void D3DDevice_BlockUntilIdle(D3DDevice*) [0x82640010] (IDA: the second
// D3D::InvalidateConstants): waits for the device's current fence (N&B calls
// it before releasing a device).
void D3DDevice_BlockUntilIdle_hook(u32 device) {
  native::InvalidateConstantsAndWait(native::DeviceOf(device));
}

} // namespace

// blur-nx (2026-11-10/11, port 76; its key 213: blur_renut_occlusion_queries): D3DQuery_GetData's answer. Renut runs no
// GPU packets, so the counts an occlusion query waits for never come: under Renut, Issue(END) leaves the sample blocks
// as they were (zeros, then whatever the memory held) and GetData said "not ready" to every query for ever, so whatever
// a game hides by a query was never drawn (Blur's light glows, the tail lights' red glow). AnswerOcclusionQuery, called
// before the game's own GetData runs, writes into every block of an issued occlusion query what the reference's GPU
// writes at the ZPASS event (the SDK's command_processor.cpp, ExecutePacketType3_EVENT_WRITE_ZPD): the block zeroed,
// Total_A and ZPass_A = 1000 samples passed (little-endian, as the GPU writes them), and clears the issue's fence word,
// which GetData compares with the GPU's read pointer: the counts are in.
// The query object as XDK 2.0.11164's GetData reads it (blur-nx, sub_8224CD70; D3DQuery_Issue is sub_8224CAE8, the two
// functions holding the 0xFFFFFEED sentinel): type 9 (occlusion) at +4, issued (bit 0x40) in the byte at +20, the fence
// at +24, up to 30 sample-block pointers from +28 and their number at +148, 64-byte blocks (END counts at +0, BEGIN at
// +32). A game at another XDK checks its own GetData against this before it registers it.
// Port 2021: XDK 2.0.5632's object marks an issued query elsewhere (occlusion_count_rule.h QueryForm): a game of that XDK
// registers RENUT_D3DQUERY_GETDATA_HOOK_5632 instead (Juiced 2: sub_82394C98).
// Not hooked in the base: Beautiful Katamari's XDK 2.0.5632 image links no D3DQuery_Issue / GetData (no instruction or
// data word of it holds 0xFFFFFEED). A game whose image has GetData adds RENUT_D3DQUERY_GETDATA_HOOK(sub_<address>) to
// the hook list below (or calls AnswerOcclusionQuery from a GetData hook of its own), and runs post-codegen again
// (tools/post_codegen.py: direct_calls.py --redo) so GetData's callers go through the hooked entry.
namespace renut::gpu::native {
namespace {
constexpr u32 kQueryFakeSamples = 1000;  // the SDK's query_occlusion_fake_sample_count
u32 QueryBe(const u8 *p) { return u32(p[0]) << 24 | u32(p[1]) << 16 | u32(p[2]) << 8 | u32(p[3]); }
void QueryLe(u8 *p, u32 v) {
  p[0] = u8(v);
  p[1] = u8(v >> 8);
  p[2] = u8(v >> 16);
  p[3] = u8(v >> 24);
}
}  // namespace

// blur-nx (2026-11-11, port 76; its key 213): a query block's physical address as the game's GetData forms it from a
// pointer at query +28: (p & 0x1FFFFFFF) + (((p >> 20) + 0x200) & 0x1000), read through the 0xC0000000 mapping. A
// pointer in the 0xE0000000 range (Blur's blocks: E6D8DFC0) is a page further on (the console's 4 KB offset of that
// range). Answers written at the pointer's own page were never read: GetData read the sentinel there and said not ready.
u32 QueryBlockPhysical(u32 p) { return (p & 0x1FFFFFFFu) + ((((p >> 20) + 0x200u) & 0x1000u)); }

// Port 395 (Gears-NX, StevensND/Gears-NX 1.0.0, 2026-11-20; renut_occlusion_real, off): real occlusion queries. A game
// that culls by occlusion queries (Gears' UE3 culls nearly everything it draws by them) read "1000 samples passed" for
// every one, so nothing behind a wall was ever culled. With this on (deko3d), the game's D3DQuery_Issue (a port's
// RENUT_D3DQUERY_ISSUE_HOOK) puts a samples-passed report of the GPU (DkCounter_SamplesPassed) into the render
// thread's stream at BEGIN and END, in order with the draws, into a ring of report pairs; AnswerOcclusionQuery (the
// port's RENUT_D3DQUERY_GETDATA_HOOK, blur_renut_occlusion_queries on) answers END minus BEGIN once the GPU has written
// both (each report's timestamp word, zeroed when its pair is handed out, no longer 0), and 1000 until then, as before:
// never a wait (UE3 spins on GetData until it is ready, so a query the GPU has not run yet reads visible instead of
// stalling the game on the GPU). Gears' console: 442,000 -> 317,000-335,000 draws a 10 s, GPU 28.5 -> 24.1 ms, render
// thread 23.2 -> 16.4 ms, 23 -> 26-27 fps; a picture change only in that culled primitives are not drawn, as on the 360.
// The query object's layout (the type at +4, the issued state, the fence, the blocks and their count) is the XDK's:
// this file's is Blur's XDK; Gears' 2.0.3529 had to change AnswerOcclusionQuery's offsets (its docs/gears-notes.md).
REXCVAR_DEFINE_BOOL(renut_occlusion_real, false, "Banjo/Renut",
                    "deko3d, with blur_renut_occlusion_queries and a port's D3DQuery_Issue and GetData hooks: occlusion "
                    "queries answered with the GPU's real count of samples passed when it is in by the time the game "
                    "asks (visible until then): primitives behind walls culled as on the 360 (Gears-NX: 23 -> 26-27 "
                    "fps). false: every query reads 1000 samples passed, as before")
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);

// Port 1089 (clos2-nx's renut_occlusion_guest_samples in OcclusionSamples, BAO-NX's memo; 2026-12-26; reworked).
// (a) OcclusionSamples gave the host's samples where OcclusionLatest gave the guest's: with MSAA or a render scale the
// count was that many times too high, and a game that takes a ratio of it (a lens flare's strength) drew it wrong.
// (b) An answer read a pair's reports from CPU-uncached memory up to six times, and UE3 asks for each query about four
// times (115,000 answers for 28,071 pairs in one of BAO-NX's windows): a pair's answer is kept from its first, and a pair
// not in yet costs one read (its END report's timestamp).
REXCVAR_DEFINE_BOOL(renut_occlusion_guest_samples, true, "Renut",
                    "renut_occlusion_real: a query's count is given in the guest's samples (the host's divided by the "
                    "render scale squared and the extra MSAA samples), as on the 360 (clos2-nx). false: the host's, as "
                    "before")
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);
REXCVAR_DEFINE_BOOL(renut_occlusion_memo, true, "Renut",
                    "renut_occlusion_real: a query's answer is kept once the GPU's count is in, instead of read again "
                    "from uncached memory each time the game asks (the same answer; BAO-NX). false: read every time")
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);
// Port 1090 (clos2-nx, 2026-12-26; its default there: on): a query whose count is not in yet is answered with the newest
// count of the same query object that is, not with "1000 samples passed": Castlevania's flares flashed through the walls
// for the frame or two the GPU is behind. OFF by default: it holds only where a query object always asks about the same
// thing. Unreal hands its query objects round a pool, so an older count there is another primitive's, and one seen now
// would stay culled for a frame.
REXCVAR_DEFINE_BOOL(renut_occlusion_last_known, false, "Renut",
                    "renut_occlusion_real: a query whose count is not in yet is answered with the last count the same "
                    "query object had, not as visible (clos2-nx: no light flashing through walls). Off by default: a "
                    "game that reuses its query objects for other things (Unreal's pool) would read another object's "
                    "count and hide something in view for a frame")
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);
// Port 1091 (Enslaved-NX, 2026-12-26; reworked): the console's GetData lets the game wait for the GPU's count. Here a
// count not in yet reads visible, and in Enslaved's heavy views the counts always came after the question, so nothing was
// culled just where it matters. With a bound on the wait, and kicks that let the GPU work beside the CPU
// (renut_kick_draws, backend/queued.cpp), 1,760 -> 948 draws and 22.9 -> 27.9 fps on its console. Off by default: it is
// timing, and only a game whose reports are submitted by the time it asks gains; the wait stops itself where they are not
// (gpu/occlusion_count_rule.h OcclusionWaitBudget).
REXCVAR_DEFINE_INT32(renut_occlusion_wait_us, 0, "Renut",
                     "renut_occlusion_real: how long all of a frame's occlusion answers together may wait for the GPU's "
                     "counts, in microseconds (Enslaved-NX: 60000, with renut_kick_draws 300); past it a query reads "
                     "visible. 0: never wait. Off by default: timing, per game")
    .range(0, 100000)
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);
// Port 2474 (remember-me-nx, mcmxi, 2026-12-17, its rm_occlusion_history, after masseffect-nx's query mode 3 and lp3-nx's boxes; reworked): a
// count not in yet, answered from what the same box was last seen to be. The renderer is a frame or two behind the game, so in a heavy view most
// answers come late and read visible: nothing is culled just where it matters. Unreal hands its query objects round (renut_occlusion_last_known
// cannot help there); the box it draws in the query stays the same (gpu/occlusion_box_history.h). Remember Me, by its author, in Ryujinx: 99,450
// of 99,587 such answers right, about a quarter fewer draws together with the counts that are in time. Off by default: what comes into sight is
// drawn a frame or two late, and it needs a port's D3DQuery_Issue hook.
REXCVAR_DEFINE_INT32(renut_occlusion_box_history, 0, "Renut",
                     "renut_occlusion_real: a query whose count is not in yet reads hidden when the same box (told by its place and size, not by "
                     "the query object) had no sample in the last N frames it was asked in (Unreal Engine 3; remember-me-nx: 2). 0: it reads "
                     "visible. Off by default: a thing that comes into sight can be missing for a frame or two")
    .range(0, 60)
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);
REXCVAR_DEFINE_INT32(renut_occlusion_box_max_age, 16, "Renut",
                     "renut_occlusion_box_history: a box's result older than this many frames is not used")
    .range(1, 600)
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);
REXCVAR_DEFINE_INT32(renut_occlusion_box_camera, 5, "Renut",
                     "renut_occlusion_box_history: the vertex shader constant that is added to the boxes' places, so that a moving camera does not "
                     "make every box a new one (Unreal Engine 3's PreViewTranslation: 5). -1: they are the world's own places")
    .range(-1, 255)
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);

namespace {
constexpr u32 kOcclusionPairs = 4096;  // ~100 queries a frame: a pair is handed out again ~40 frames later
// Port 550 (fnxf_xiii-2, renut_edram_stencil): report pairs of the renderer's own draws inside an open query, after the
// query pairs in the same pool (OcclusionExcludeBeginLocked); a query pair keeps up to kExclusionsPerPair of them.
constexpr u32 kExcludePairs = 1024, kExclusionsPerPair = 4;  // (port 1988: up to four a query, for as long as its answer is out)
std::unique_ptr<plume::RenderQueryPool> g_occlusion_pool;           // render thread
std::atomic<const volatile uint64_t *> g_occlusion_words{nullptr};  // its memory (CPU uncached), 2 words a report
std::atomic<bool> g_occlusion_pool_asked{false};
std::mutex g_occlusion_mutex;
struct OcclusionPair {
  u32 pair = 0;
  bool ended = false;
  // pgr3-nx (2026-12-01, OcclusionLatest): the ended pairs this query object had before, newest first. A game that
  // issues the same query every frame and reads it before issuing it again (PGR3's sun glare) would never find its
  // newest pair in: under Renut the render thread and the GPU run a frame or two behind the game.
  u32 older[3] = {};
  u32 older_count = 0;
  uint64_t begun_ns = 0;  // pgr3-nx: when the newest pair's BEGIN was issued (steady clock), for OcclusionLatest
  u32 serial = 0;  // port 1089: this BEGIN's number
  uint64_t box = 0;  // port 2474: the key of the boxes drawn in it (0: none kept)
};
std::unordered_map<u32, OcclusionPair> g_occlusion_queries;  // by query object; g_occlusion_mutex
u32 g_occlusion_next = 0;
std::atomic<uint64_t> g_occlusion_counts[4];  // answered with a count above 0, with 0, not in yet, without a pair
// pgr3-nx (2026-12-01): host samples per guest sample of each pair's draws (the render thread's
// g_occlusion_draw_ratio at its END; 0: no draw between, taken as 1).
std::atomic<float> g_occlusion_ratio[kOcclusionPairs];
std::atomic<uint64_t> g_occlusion_memo[kOcclusionPairs];  // port 1089: OcclusionMemo of the pair's last answered BEGIN
// Port 550: each query pair's exclusions (the renderer's own draws while it was open: the numbers of their exclusion pairs);
// g_occlusion_mutex. Render thread: the open pair and the exclusion pairs' ring.
struct OcclusionExclusions {
  u32 number[kExclusionsPerPair] = {};
  u32 count = 0;
};
OcclusionExclusions g_occlusion_excl[kOcclusionPairs];
u32 g_occlusion_open_pair = UINT32_MAX;
OcclusionOwnPairs<kExcludePairs> g_occlusion_excl_pairs;
int64_t g_occlusion_excl_pending = -1;  // the number of the exclusion pair begun and not ended (-1: none)
}  // namespace
bool g_occlusion_query_open = false;  // render thread: between a BEGIN and its END (draw.cpp keeps such draws)
float g_occlusion_draw_ratio = 0.0f;  // render thread: render/draw.cpp's draws inside a query (pgr3-nx, port 1250)

bool RealOcclusionOn() {
#if defined(PLUME_DEKO3D)
  static std::atomic<int8_t> on_slot{0};  // port 1178
  const bool on = ::rex::LatchedFlag(on_slot, [] {
    return REXCVAR_GET(renut_occlusion_real) && IsDeko3D() && banjo::renut_gpu::OcclusionQueriesOn();
  });
  return on;
#else
  return false;
#endif
}

namespace {
void OcclusionReportLocked(u32 index) {
#if defined(PLUME_DEKO3D)
  VideoState &s = State();
  // Through the record wrapper: with the deko3d command stage (port 251) the list is the stage's proxy (plume's own call
  // on it aborted deko3d at the first query in Gears-NX).
  if (s.command_list && g_occlusion_pool)
    banjo::renut_gpu::record::ReportCounter(s.command_list, g_occlusion_pool.get(), index, 2);  // DkCounter_SamplesPassed
#else
  (void)index;
#endif
}
}  // namespace

// Port 2474: the open query's boxes. The thread that issues it draws them; the word names its device to the draws' hooks, which else read
// nothing of this (d3d/hooks/draw.cpp; the short ways of a plain draw are shut meanwhile: PlainDrawsWhileRecording).
std::atomic<u32> g_occlusion_boxes_device{0};
bool OcclusionPairCount(const volatile uint64_t *words, u32 pair, u32 &samples, bool &in);  // (below)
namespace {
struct OpenOcclusionBoxes {
  u32 query = 0, device = 0;
  OcclusionBoxKey key;
  float camera[3] = {};
  // A Begin*Vertices draw's vertices, which the game writes after the call and which stay until the next.
  const u8 *later = nullptr;
  u32 later_count = 0, later_stride = 0;
  void TakeLater() {
    if (later)
      key.AddVertices(later, later_count, later_stride, camera);
    later = nullptr;
  }
};
thread_local OpenOcclusionBoxes t_occlusion_boxes;
struct OcclusionBoxes {
  std::mutex mutex;  // (taken before g_occlusion_mutex, never behind it)
  OcclusionBoxHistory history;
  OcclusionBoxesWaiting waiting;
  u32 folded_frame = 0;
  uint64_t hidden = 0, right = 0, wrong = 0;  // answers from the history; what the GPU said of them later
  u32 guessed[kOcclusionPairs] = {};          // the serial + 1 of the pair's BEGIN that was answered so
};
OcclusionBoxes *BoxesKept() {
  static OcclusionBoxes *const kept =
      REXCVAR_GET(renut_occlusion_box_history) > 0 && RealOcclusionOn() ? new OcclusionBoxes : nullptr;
  return kept;
}
u32 OcclusionBoxAge() {
  static const u32 age = u32(REXCVAR_GET(renut_occlusion_box_max_age));
  return age;
}
u32 SwapsOf(u32 device_va) {
  const native::Device d = native::ReadDevice(device_va);
  return d ? d.W(d3d::kDeviceOffsetSwapCount) : 0;
}

// The boxes of a draw without indices as Unreal's later versions make them (lp3-nx's find): 36 vertices each of one cube, placed by the
// vertex shader with POSITION1 (the middle) and POSITION2 (the size) of vertex number 'box'. Whatever is not so has no key.
void AddStreamBoxes(OpenOcclusionBoxes &open, const native::Device &d, const DrawCall &call) {
  constexpr u32 kVertices = 36, kMostBoxes = 32;
  const u32 boxes = call.count / kVertices, first = call.start_vertex / kVertices;
  if (call.indexed || call.tessellation || call.count % kVertices || call.start_vertex % kVertices || !boxes || boxes > kMostBoxes)
    return open.key.Spoil();
  // The device's own declaration, or the one the shader was bound with, and then its strides.
  u32 strides[d3d::kMaxStreams] = {};
  const u32 declaration_va = d.W(d3d::kDeviceOffsetVertexDeclaration);
  const VertexDeclarationRecord *const declaration =
      declaration_va ? FindRecord<VertexDeclarationRecord>(declaration_va, RecordKind::VertexDeclaration)
                     : BindingDeclaration(LastBindingOf(d.W(d3d::kDeviceOffsetVertexShader)), strides);
  if (!declaration)
    return open.key.Spoil();
  const GuestVertexElement *middle = nullptr, *size = nullptr;
  for (const GuestVertexElement &e : declaration->elements) {
    if (e.Usage != 0)  // D3DDECLUSAGE_POSITION
      continue;
    if (e.UsageIndex == 1 && !middle)
      middle = &e;
    else if (e.UsageIndex == 2 && !size)
      size = &e;
  }
  const u8 *at[2] = {};
  u32 step[2] = {}, endian[2] = {};
  for (u32 k = 0; k < 2; ++k) {
    const GuestVertexElement *const e = k ? size : middle;
    if (!e)
      return open.key.Spoil();
    const DeclType type = DeclType::Decode(BoundDeclType(u32(e->Type)));
    const u32 stream = u32(e->Stream);
    // Three or four floats, x, y, z in their order.
    if ((type.format != 57 && type.format != 38) || type.swizzle[0] != 0 || type.swizzle[1] != 1 || type.swizzle[2] != 2 || stream >= d3d::kMaxStreams)
      return open.key.Spoil();
    const u32 fetch = native::off::VertexFetch + 8 * d3d::StreamFetchIndex(stream);
    const u32 base = d.W(fetch) & ~3u, words = d.W(fetch + 4), bytes = words & 0x3FFFFFCu;
    step[k] = strides[stream] ? strides[stream] : u32(d.B(native::off::StreamStrides + stream)) * 4;
    endian[k] = words & 3;
    uint64_t begin = 0, end = 0;
    if (!OcclusionBoxPlace(base, bytes, step[k], u32(e->Offset), first, begin) ||
        !OcclusionBoxPlace(base, bytes, step[k], u32(e->Offset), first + boxes - 1, end))
      return open.key.Spoil();
    // Through the buffer's own address, where the game wrote it, as GetStreamSource (render/draw.cpp).
    const u8 *data = GuestPhysicalPtr<const u8>(base & 0x1FFFFFFFu);
    const auto *const vb = GuestPtr<const d3d::VertexBuffer>(d.W(native::off::StreamSources + 4 * stream));
    if (vb && GuestRangeReadable(reinterpret_cast<const u8 *>(vb), sizeof(d3d::VertexBuffer))) {
      const u32 cpu = u32(vb->Format.dword[0]) & ~3u, gpu = d3d::CpuToGpuAddress(cpu);
      if (cpu >= 0x20000000u && base >= gpu && base - gpu < (u32(vb->Format.dword[1]) & 0x3FFFFFCu) &&
          uint64_t(cpu) + (base - gpu) + end + 12 <= 0x100000000ull)
        data = GuestPtr<const u8>(cpu + (base - gpu));
    }
    if (!data || !GuestRangeReadable(data + begin, size_t(end - begin) + 12))
      return open.key.Spoil();
    at[k] = data + begin;
  }
  for (u32 i = 0; i < boxes; ++i) {
    float m[3], s[3];
    if (!OcclusionBoxFloats(at[0] + size_t(i) * step[0], endian[0], m) || !OcclusionBoxFloats(at[1] + size_t(i) * step[1], endian[1], s))
      return open.key.Spoil();
    open.key.AddBox(m, s, open.camera);
  }
}

// The counts that have come in since, into the boxes' history; under kept.mutex.
void FoldOcclusionBoxes(OcclusionBoxes &kept, const volatile uint64_t *words) {
  static const bool memo_on = REXCVAR_GET(renut_occlusion_memo);
  u32 next;
  {
    std::lock_guard lock(g_occlusion_mutex);
    next = g_occlusion_next;
  }
  using Query = OcclusionBoxesWaiting::Query;
  kept.waiting.TakeReady(
      [&](const Query &q, u32 &samples) {
        if (memo_on && OcclusionMemoOf(g_occlusion_memo[q.pair].load(std::memory_order_relaxed), q.serial, samples))
          return true;
        bool in = false;
        if (OcclusionPairCount(words, q.pair, samples, in))
          return true;
        samples = 1;  // (in, but the counter went back: seen)
        return in;
      },
      // Its pair is handed out again soon, or a list without its reports was dropped: do not hold up the rest.
      [&](const Query &q) { return next - q.serial >= kOcclusionPairs / 2; },
      [&](const Query &q, u32 samples) {
        kept.history.Fold(q.key, q.frame, samples, OcclusionBoxAge());
        if (kept.guessed[q.pair] == q.serial + 1)
          ++(samples ? kept.wrong : kept.right);
      });
}

// BEGIN and END of 'query': after the pair is made, before its END report is queued.
void OpenOcclusionBoxesOf(OcclusionBoxes &kept, u32 query, u32 device_va, const volatile uint64_t *words) {
  const native::Device d = native::ReadDevice(device_va);
  OpenOcclusionBoxes &open = t_occlusion_boxes;
  open = {};
  if (!d)
    return;
  open.query = query, open.device = device_va;
  g_occlusion_boxes_device.store(device_va, std::memory_order_relaxed);
  PlainDrawsWhileRecording(device_va, true);
  const u32 frame = SwapsOf(device_va);
  std::lock_guard lock(kept.mutex);
  if (kept.folded_frame != frame) {
    kept.folded_frame = frame;
    FoldOcclusionBoxes(kept, words);
  }
}
uint64_t CloseOcclusionBoxesOf(u32 query, u32 device_va) {
  OpenOcclusionBoxes &open = t_occlusion_boxes;
  // (another thread's query opened meanwhile, or another query of this one: its draws were not all noted)
  const bool whole = open.device == device_va && open.query == query && OcclusionBoxesOpen(device_va);
  if (open.device == device_va && OcclusionBoxesOpen(device_va))
    g_occlusion_boxes_device.store(0, std::memory_order_relaxed);
  if (open.device)
    PlainDrawsWhileRecording(open.device, false);
  if (whole)
    open.TakeLater();
  const uint64_t key = whole ? open.key.Value() : 0;
  open.device = open.query = 0;
  return key;
}

// Whether a query whose count is not in reads hidden.
bool HiddenByOcclusionBox(OcclusionBoxes &kept, const OcclusionPair &q, const volatile uint64_t *words, u32 device_va) {
  static const u32 after = u32(REXCVAR_GET(renut_occlusion_box_history));
  if (!q.box)
    return false;
  std::lock_guard lock(kept.mutex);
  FoldOcclusionBoxes(kept, words);
  if (!kept.history.Hidden(q.box, SwapsOf(device_va), after, OcclusionBoxAge()))
    return false;
  if (kept.guessed[q.pair] != q.serial + 1) {
    kept.guessed[q.pair] = q.serial + 1;
    ++kept.hidden;
  }
  return true;
}
}  // namespace

void NoteOcclusionDraw(u32 device_va, const DrawCall &call, bool written_later) {
  OpenOcclusionBoxes &open = t_occlusion_boxes;
  const native::Device d = native::ReadDevice(device_va);
  if (open.device != device_va || !d)
    return;
  open.TakeLater();
  static const int32_t camera = REXCVAR_GET(renut_occlusion_box_camera);
  if (camera >= 0) {
    const u8 *const at = d.bytes + offsetof(d3d::Device, m_Constants) + offsetof(d3d::Constants, VertexShaderF) + size_t(camera) * 16;
    if (!OcclusionBoxFloats(at, 2, open.camera))
      return open.key.Spoil();
  }
  if (!call.up_vertices)
    return AddStreamBoxes(open, d, call);
  if (written_later) {
    open.later = call.up_vertices, open.later_count = call.up_vertex_count, open.later_stride = call.up_stride;
    return;
  }
  open.key.AddVertices(call.up_vertices, call.up_vertex_count, call.up_stride, open.camera);
}

// D3DQuery_Issue(query, flags), on the game's thread, after the game's own: BEGIN (flags bit 2) hands the query a pair
// and queues its first report, END (bit 1) its second; the draws between went into the stream in between (the deferred
// Begin*Vertices ones are flushed first).
void NoteOcclusionIssue(u32 query, u32 flags) {
  if (!RealOcclusionOn())
    return;
  const u8 *q = GuestPtr<u8>(query);
  if (!q || QueryBe(q + 4) != 9 || !(flags & 3))
    return;
  const u32 device_va = QueryBe(q);
  if (IsRecordingCommandBuffer(device_va))
    return;
  const volatile uint64_t *words = g_occlusion_words.load(std::memory_order_acquire);
  if (!words) {
    if (!g_occlusion_pool_asked.exchange(true)) {
      render_thread::Queue([] {
        VideoState &s = State();
        g_occlusion_pool = s.device ? s.device->createQueryPool((kOcclusionPairs + kExcludePairs) * 2) : nullptr;
#if defined(PLUME_DEKO3D)
        if (g_occlusion_pool)
          g_occlusion_words.store(plume::Deko3DQueryPoolWords(g_occlusion_pool.get()), std::memory_order_release);
#endif
        RGPU_INFO("[renut] occlusion queries: a ring of {} report pairs {} (renut_occlusion_real)", kOcclusionPairs,
                  g_occlusion_pool ? "made" : "NOT made");
      });
    }
    return;
  }
  FlushDeferredVertices(device_va);
  // Port 2474: the boxes drawn since the BEGIN (their vertices stay in the scratch memory until the next Begin*Vertices).
  OcclusionBoxes *const boxes = BoxesKept();
  const uint64_t box = boxes && !(flags & 2) ? CloseOcclusionBoxesOf(query, device_va) : 0;
  OcclusionBoxesWaiting::Query waits;
  u32 index;
  {
    std::lock_guard lock(g_occlusion_mutex);
    if (flags & 2) {  // BEGIN
      const u32 serial = g_occlusion_next++;
      const u32 pair = serial % kOcclusionPairs;
      auto *w = const_cast<uint64_t *>(words) + size_t(pair) * 4;  // both reports' value and timestamp words
      w[0] = w[1] = w[2] = w[3] = 0;
      OcclusionPair next{pair, false};
      next.serial = serial;  // port 1089
      next.begun_ns = uint64_t(std::chrono::duration_cast<std::chrono::nanoseconds>(
                                   std::chrono::steady_clock::now().time_since_epoch()).count());
      // pgr3-nx (2026-12-01): the query's earlier pairs kept, newest first (OcclusionLatest); OcclusionSamples (Gears)
      // reads only the newest, as before.
      if (const auto it = g_occlusion_queries.find(query); it != g_occlusion_queries.end()) {
        const OcclusionPair &was = it->second;
        if (was.ended)
          next.older[next.older_count++] = was.pair;
        for (u32 i = 0; i < was.older_count && next.older_count < 3; ++i)
          next.older[next.older_count++] = was.older[i];
      }
      g_occlusion_queries[query] = next;
      g_occlusion_excl[pair].count = 0;  // port 550: the pair's exclusions start again
      index = pair * 2;
    } else {  // END
      const auto it = g_occlusion_queries.find(query);
      if (it == g_occlusion_queries.end() || it->second.ended)
        return;
      it->second.ended = true;
      it->second.box = box;
      waits = {box, it->second.pair, it->second.serial, 0};
      index = it->second.pair * 2 + 1;
    }
  }
  if (boxes && (flags & 2)) {  // port 2474
    OpenOcclusionBoxesOf(*boxes, query, device_va, words);
  } else if (boxes && box) {
    waits.frame = SwapsOf(device_va);
    std::lock_guard lock(boxes->mutex);
    boxes->waiting.Put(waits);
  }
  const bool begin = (flags & 2) != 0;
  render_thread::Queue([index, begin] {
    OcclusionReportLocked(index);
    // pgr3-nx (2026-12-01): the units of the pair's count, from the targets its draws went to (draw.cpp).
    if (begin)
      g_occlusion_draw_ratio = 0.0f;
    else
      g_occlusion_ratio[index / 2].store(g_occlusion_draw_ratio, std::memory_order_release);
    g_occlusion_query_open = begin;
    SteadyOffLocked();  // port 1600
    g_occlusion_open_pair = begin ? index / 2 : UINT32_MAX;  // port 550: the pair the renderer's own draws are taken off
  });
}

// Port 550 (fnxf_xiii-2, renut_edram_stencil; gpu/occlusion_count_rule.h): the renderer's own samples inside a query
// pair (its exclusions' report pairs); false while any of them is not written yet, or for good when one has gone to a later draw.
bool PairOwnSamples(u32 pair, const volatile uint64_t *words, uint64_t &own) {
  own = 0;
  OcclusionExclusions excl;
  {
    std::lock_guard lock(g_occlusion_mutex);
    excl = g_occlusion_excl[pair % kOcclusionPairs];
  }
  for (u32 i = 0; i < excl.count && i < kExclusionsPerPair; ++i) {
    const volatile uint64_t *w = words + size_t(kOcclusionPairs + g_occlusion_excl_pairs.Place(excl.number[i])) * 4;
    if (!w[1] || !w[3])
      return false;
    std::atomic_thread_fence(std::memory_order_acquire);  // port 1089: the counts after the timestamps
    own += OcclusionOwnSamples(w[0], w[2]);
    if (!g_occlusion_excl_pairs.Held(excl.number[i])) [[unlikely]]
      return false;
  }
  return true;
}

// Port 550 (renut_edram_stencil, render/draw.cpp EdramStencilFromColourLocked): render thread, State().mutex held. The
// renderer's own draws between these two, while a game query is open, are kept out of its count: a pair of reports of
// their own around them, taken off the query's when it is answered. Nothing while no query is open.
void OcclusionExcludeBeginLocked() {
  g_occlusion_excl_pending = -1;
  if (!RealOcclusionOn() || !g_occlusion_query_open || g_occlusion_open_pair >= kOcclusionPairs)
    return;
  const volatile uint64_t *words = g_occlusion_words.load(std::memory_order_acquire);
  if (!words)
    return;
  const u32 number = g_occlusion_excl_pairs.Take(), e = g_occlusion_excl_pairs.Place(number);
  auto *w = const_cast<uint64_t *>(words) + size_t(kOcclusionPairs + e) * 4;
  w[0] = w[1] = w[2] = w[3] = 0;
  OcclusionReportLocked((kOcclusionPairs + e) * 2);
  g_occlusion_excl_pending = int64_t(number);
}

// Port 1988: the open query can have one more pair taken off it (or there is none that counts).
bool OcclusionExcludeRoomLocked() {
  if (!RealOcclusionOn() || !g_occlusion_query_open || g_occlusion_open_pair >= kOcclusionPairs)
    return true;
  std::lock_guard lock(g_occlusion_mutex);
  return g_occlusion_excl[g_occlusion_open_pair].count < kExclusionsPerPair;
}

void OcclusionExcludeEndLocked() {
  if (g_occlusion_excl_pending < 0)
    return;
  const u32 number = u32(g_occlusion_excl_pending);
  g_occlusion_excl_pending = -1;
  OcclusionReportLocked((kOcclusionPairs + g_occlusion_excl_pairs.Place(number)) * 2 + 1);
  if (g_occlusion_open_pair >= kOcclusionPairs)
    return;
  std::lock_guard lock(g_occlusion_mutex);
  OcclusionExclusions &x = g_occlusion_excl[g_occlusion_open_pair];
  if (x.count < kExclusionsPerPair) {
    x.number[x.count++] = number;
  } else {
    static std::atomic<bool> told{false};
    if (!told.exchange(true))
      RGPU_INFO("[renut] occlusion queries: more than {} renderer draws in one query: the rest counted as the game's "
                "(renut_edram_stencil)", kExclusionsPerPair);
  }
}

// pgr3-nx (2026-12-01, the user: "please fix the sun glare"; renut_occlusion_real): the newest of a query object's
// pairs (its last BEGIN / END, then up to three before it) that the GPU has written both reports of, its count in
// guest samples (divided by g_occlusion_ratio: the render scale squared and the host's samples per pixel over the
// guest's). Unlike OcclusionSamples (Gears: the newest pair or visible), a game reading a query each frame before it
// issues it again gets a count a frame or two old.
// The answer (d3d_native.h OcclusionAnswer): kOcclusionIn with the count; kOcclusionPending while the query was issued
// under a second ago and no pair is in (a GetData hook answers "not ready", S_FALSE, as the console's D3D does while its
// GPU has not written the counts); kOcclusionNever for a query never issued (the console's GetData then sums blocks
// holding no counts: S_OK, 0 samples; PGR3's glare issues a query only after a GetData that said S_OK, so answering
// S_FALSE there stopped every glare query for good: Ryujinx run ryuglare4); kOcclusionStale when it has been pending
// for a second (a GPU that writes no reports: the hook answers as without real queries); kOcclusionOff.
int OcclusionLatest(u32 query, u32 &samples) {
  if (!RealOcclusionOn())
    return kOcclusionOff;
  const volatile uint64_t *words = g_occlusion_words.load(std::memory_order_acquire);
  if (!words)
    return kOcclusionNever;  // the pool is being made: its first query is issued after this answer
  u32 pairs[4];
  u32 count = 0;
  bool known = false;
  uint64_t begun_ns = 0;
  {
    std::lock_guard lock(g_occlusion_mutex);
    const auto it = g_occlusion_queries.find(query);
    if (it != g_occlusion_queries.end()) {
      known = true;
      begun_ns = it->second.begun_ns;
      if (it->second.ended)
        pairs[count++] = it->second.pair;
      for (u32 i = 0; i < it->second.older_count; ++i)
        pairs[count++] = it->second.older[i];
    }
  }
  bool in = false;
  for (u32 i = 0; i < count && !in; ++i) {
    const volatile uint64_t *w = words + size_t(pairs[i]) * 4;
    if (!w[1] || !w[3])
      continue;
    const uint64_t a = w[0], b = w[2];
    if (b < a)
      continue;
    uint64_t own = 0;  // port 550: the renderer's own draws inside it
    if (!PairOwnSamples(pairs[i], words, own))
      continue;
    float ratio = g_occlusion_ratio[pairs[i]].load(std::memory_order_acquire);
    if (!(ratio > 0.0f))
      ratio = 1.0f;
    samples = u32(std::min(double(OcclusionGameSamples(a, b, own)) / double(ratio) + 0.5, double(0xFFFFFFFFu)));
    g_occlusion_counts[samples ? 0 : 1].fetch_add(1, std::memory_order_relaxed);
    in = true;
  }
  int answer = kOcclusionIn;
  if (!in) {
    const uint64_t now_ns = uint64_t(std::chrono::duration_cast<std::chrono::nanoseconds>(
                                         std::chrono::steady_clock::now().time_since_epoch()).count());
    answer = !known ? kOcclusionNever : now_ns - begun_ns < 1'000'000'000ull ? kOcclusionPending : kOcclusionStale;
    g_occlusion_counts[answer == kOcclusionPending ? 2 : 3].fetch_add(1, std::memory_order_relaxed);
  }
  static std::atomic<uint32_t> calls{0};
  const uint32_t n = calls.fetch_add(1, std::memory_order_relaxed) + 1;
  if (n <= 4 || n % 2000 == 0)
    RGPU_INFO("[renut] occlusion queries (renut_occlusion_real, OcclusionLatest), so far: {} with the GPU's count ({} "
              "of them 0 samples), {} not in yet, {} never issued or stale; this one {:08X}: {}",
              g_occlusion_counts[0].load() + g_occlusion_counts[1].load(), g_occlusion_counts[1].load(),
              g_occlusion_counts[2].load(), g_occlusion_counts[3].load(), query,
              in ? fmt::format("{} samples", samples)
                 : std::string(answer == kOcclusionPending ? "not in yet"
                               : answer == kOcclusionNever ? "never issued" : "stale"));
  return answer;
}

// Port 1089: the count of a pair whose reports are both in (the renderer's own draws off, in the guest's samples); false
// while they are not, or when the counter went back. The END report's timestamp is read first: the reports lie in memory
// the CPU reads uncached, and most questions asked too early end there. The fence keeps the counts from being read ahead
// of the timestamps that say they are written.
bool OcclusionPairCount(const volatile uint64_t *words, u32 pair, u32 &samples, bool &in) {
  static const bool guest = REXCVAR_GET(renut_occlusion_guest_samples);
  const volatile uint64_t *w = words + size_t(pair) * 4;
  uint64_t own = 0;  // port 550: the renderer's own draws inside it
  in = w[3] && w[1] && PairOwnSamples(pair, words, own);
  if (!in)
    return false;
  std::atomic_thread_fence(std::memory_order_acquire);
  const uint64_t a = w[0], b = w[2];
  if (b < a)
    return false;
  samples = OcclusionGuestCount(OcclusionGameSamples(a, b, own),
                                guest ? g_occlusion_ratio[pair].load(std::memory_order_acquire) : 1.0f);
  return true;
}

// Port 1091 (renut_occlusion_wait_us): waits for a pair's two reports within the burst's budget. The game's thread that asks. The burst's first wait asks for a kick, as the reports may still sit in the open list.
void OcclusionWaitIn(const volatile uint64_t *w, u32 device_va) {
  static const int64_t budget_us = REXCVAR_GET(renut_occlusion_wait_us);
  if (!budget_us || (w[3] && w[1]))
    return;
  const auto now = [] {
    return int64_t(std::chrono::duration_cast<std::chrono::microseconds>(
                       std::chrono::steady_clock::now().time_since_epoch()).count());
  };
  thread_local OcclusionWaitBudget budget;
  thread_local uint64_t bursts = 0, waited_us = 0, late = 0;
  budget.budget_us = budget_us;
  const int64_t start = now();
  bool first = false;
  const int64_t may = budget.Ask(start, first);
  if (first && ++bursts % 600 == 0)
    RGPU_INFO("[renut] renut_occlusion_wait_us: {} bursts of answers so far, {:.2f} ms waited in each, {} waits in vain",
              bursts, double(waited_us) / 1000.0 / double(bursts), late);
  if (!may)
    return;
  if (first) {
    FlushDeferredVertices(device_va);
    banjo::renut_gpu::checks::QueueKickFlush();
  }
  bool in = false;
  int64_t us = 0;
  while (us < may) {
    std::this_thread::sleep_for(std::chrono::microseconds(50));
    us = now() - start;
    if (w[3] && w[1]) {
      in = true;
      break;
    }
  }
  budget.Waited(start + us, us, in);
  waited_us += uint64_t(us);
  late += in ? 0 : 1;
}

// The samples GetData reads for an issued query: the GPU's count once both reports are in, else the fallback.
u32 OcclusionSamples(u32 query, u32 fallback) {
  if (!RealOcclusionOn())
    return fallback;
  const volatile uint64_t *words = g_occlusion_words.load(std::memory_order_acquire);
  static const bool memo_on = REXCVAR_GET(renut_occlusion_memo);              // port 1089
  static const bool last_known = REXCVAR_GET(renut_occlusion_last_known);    // port 1090
  OcclusionPair q;
  bool have = false;
  {
    std::lock_guard lock(g_occlusion_mutex);
    const auto it = g_occlusion_queries.find(query);
    if (it != g_occlusion_queries.end() && it->second.ended) {
      q = it->second;
      have = true;
    }
  }
  u32 samples = fallback;
  if (!have || !words) {
    g_occlusion_counts[3].fetch_add(1, std::memory_order_relaxed);
  } else if (u32 kept = 0; memo_on && OcclusionMemoOf(g_occlusion_memo[q.pair].load(std::memory_order_relaxed), q.serial, kept)) {
    samples = kept;  // port 1089: answered before
    g_occlusion_counts[samples ? 0 : 1].fetch_add(1, std::memory_order_relaxed);
  } else {
    OcclusionWaitIn(words + size_t(q.pair) * 4, QueryBe(GuestPtr<const u8>(query)));  // port 1091 (0: no wait)
    bool in = false;
    if (OcclusionPairCount(words, q.pair, samples, in) && memo_on)
      g_occlusion_memo[q.pair].store(OcclusionMemo(q.serial, samples), std::memory_order_relaxed);
    if (in) {
      g_occlusion_counts[samples ? 0 : 1].fetch_add(1, std::memory_order_relaxed);
    } else {
      g_occlusion_counts[2].fetch_add(1, std::memory_order_relaxed);
      if (OcclusionBoxes *const boxes = BoxesKept(); boxes && HiddenByOcclusionBox(*boxes, q, words, QueryBe(GuestPtr<const u8>(query))))
        in = true, samples = 0;  // port 2474
      for (u32 i = 0; last_known && !in && i < q.older_count; ++i)  // port 1090: the newest that is in
        OcclusionPairCount(words, q.older[i], samples, in);
    }
  }
  static std::atomic<uint32_t> calls{0};
  if ((calls.fetch_add(1, std::memory_order_relaxed) + 1) % 5000 == 0) {
    RGPU_INFO("[renut] occlusion queries (renut_occlusion_real), so far: {} answered with the GPU's count ({} of them 0 "
              "samples: culled), {} not in yet (visible), {} without a pair (visible)",
              g_occlusion_counts[0].load() + g_occlusion_counts[1].load(), g_occlusion_counts[1].load(),
              g_occlusion_counts[2].load(), g_occlusion_counts[3].load());
    if (OcclusionBoxes *const boxes = BoxesKept()) {  // port 2474
      std::lock_guard lock(boxes->mutex);
      RGPU_INFO("[renut] renut_occlusion_box_history: {} of those not in yet read hidden; the GPU's counts since: {} right, {} wrong", boxes->hidden,
                boxes->right, boxes->wrong);
    }
  }
  return samples;
}

bool AnswerOcclusionQuery(u32 query, QueryForm form) {
  if (!banjo::renut_gpu::OcclusionQueriesOn())
    return false;
  u8 *q = GuestPtr<u8>(query);
  if (!q || QueryBe(q + 4) != 9 || !QueryIssued(q, form))
    return false;
  const u32 blocks = std::min<u32>(QueryBe(q + 148), 30);
  // Port 395 (Gears-NX): the GPU's count in the first block and 0 in the rest with renut_occlusion_real; off, 1000 in
  // every block, as before.
  const bool real = RealOcclusionOn();
  u32 samples = real ? OcclusionSamples(query, kQueryFakeSamples) : kQueryFakeSamples;
  bool answered = false;
  for (u32 i = 0; i < blocks; ++i) {
    const u32 pointer = QueryBe(q + 28 + 4 * i);
    if (!pointer)
      continue;
    // Every issued query, not only blocks holding the sentinel (under Renut they hold zeros or leftover memory): the
    // reference's answer for every query is 1000 passed.
    u8 *block = GuestPhysicalPtr<u8>(QueryBlockPhysical(pointer));
    std::memset(block, 0, 64);
    QueryLe(block + 0, samples);   // Total_A
    QueryLe(block + 16, samples);  // ZPass_A
    if (real)
      samples = 0;  // port 395: the later blocks add nothing (the count is the first block's)
    answered = true;
  }
  if (answered) {
    std::memset(q + 24, 0, 4);
    static uint32_t logged = 0;
    if (logged++ < 4)
      RGPU_INFO("[renut] occlusion query {:08X}: {} block(s) answered with {} samples passed, as the reference's GPU "
                "does (blur_renut_occlusion_queries)", query, blocks, kQueryFakeSamples);
  }
  return answered;
}

// Port 1092 (Street12-NX, 2026-12-26; hardened): the XDK's occlusion query batches (resource type 12,
// D3DDevice_CreateOcclusionQueryBatch). The object keeps the number of queries at +24, the records of a query at +28, their
// bytes together at +32 (32 a record), the records issued at +36 and the data at +40, which it fills with 0xFFFFFEED; the
// batch's GetData locks the data and waits until the last issued record no longer holds that, which only the GPU's ZPASS
// events write: under Renut it waited for ever, and FIFA Street's loading of a match hung with it. As
// AnswerOcclusionQuery, called before the game's own GetData: each issued record that still holds the sentinel is zeroed
// and gets Total_A (+0) and ZPass_A (+16), little-endian, as the reference's GPU answers one (1000 samples each). A game
// takes the difference of two records, so every query then reads 0 samples; renut_occlusion_query_batches = 2 counts up by
// 1000 a record instead (every query seen) for a game that hides what a batch says is covered. Guarded: the type, the
// stride a whole number of records and at most 64 KB, at most 65,536 records, the data all in guest memory.
REXCVAR_DEFINE_INT32(renut_occlusion_query_batches, 1, "Renut",
                     "Answers to the XDK's occlusion query batches in a port that hooks their GetData "
                     "(RENUT_D3D_OCCLUSION_BATCH_GETDATA; without them it waits for ever, Street12-NX): 1 the "
                     "reference GPU's (1000 samples in each record), 2 a count rising by 1000 a record (every query "
                     "seen). 0: none, as before")
    .range(0, 2)
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);
[[maybe_unused]] void AnswerOcclusionQueryBatch(u32 batch) {
  static const int mode = REXCVAR_GET(renut_occlusion_query_batches);
  const u8 *b = mode ? GuestPtr<const u8>(batch) : nullptr;
  if (!b || (QueryBe(b) & 0xF) != 12)
    return;
  const u32 stride = QueryBe(b + 32), issued = QueryBe(b + 36), data_va = QueryBe(b + 40);
  if (!data_va || !stride || stride % kOcclusionRecordBytes || stride > 0x10000 || !issued || issued > 0x10000)
    return;
  const uint64_t bytes = uint64_t(stride) * issued;
  u8 *data = GuestPtr<u8>(data_va);
  if (!data || bytes > 0x10000000u || uint64_t(data_va) + bytes > 0xFFFFFFFFull)
    return;
  const u32 answered = AnswerOcclusionRecords(data, u32(bytes / kOcclusionRecordBytes), kQueryFakeSamples, mode == 2);
  static uint32_t logged = 0;
  if (answered && logged++ < 4)
    RGPU_INFO("[renut] occlusion query batch {:08X}: {} record(s) answered (renut_occlusion_query_batches = {})", batch,
              answered, mode);
}
}  // namespace renut::gpu::native

// Port 1092: the batch's GetData at the game's own address (FIFA Street: 82703DA0 in its module, XDK 2.0.20764): the
// records answered, then the game's own. The batch comes first; the other registers go through as they are. The base
// registers none; two lines here, the second written out in full (the post-codegen tools find hooks by their text):
//   RENUT_D3D_OCCLUSION_BATCH_GETDATA(sub_XXXXXXXX)
//   BANJO_RENUT_HOOK(sub_XXXXXXXX, renut_batch_get_data_sub_XXXXXXXX);
#define RENUT_D3D_OCCLUSION_BATCH_GETDATA(subroutine)                                                             \
  REX_IMPORT(__imp__##subroutine, renut_batch_get_data_original_##subroutine, u32(u32, u32, u32, u32, u32, u32)); \
  static u32 renut_batch_get_data_##subroutine(u32 batch, u32 a, u32 b, u32 c, u32 d, u32 e) {                    \
    ::renut::gpu::native::AnswerOcclusionQueryBatch(batch);                                                       \
    return renut_batch_get_data_original_##subroutine(batch, a, b, c, d, e);                                      \
  }

// blur-nx (2026-11-10/11, port 76; its key 213): D3DQuery_GetData(query, data, size, flags) at the game's own address:
// the answer above, then the game's GetData (its __imp__), whose result the game gets. Under the emulated renderer the
// game's GetData alone (BANJO_RENUT_HOOK). One line in the hook list: RENUT_D3DQUERY_GETDATA_HOOK(sub_8224CD70);
// (blur-nx's address; the base registers none, see AnswerOcclusionQuery). Port 2021: _5632 for a game of XDK 2.0.5632, whose
// query object marks an issued query in another byte.
#define RENUT_D3DQUERY_GETDATA_FORM(subroutine, form)                                                             \
  REX_IMPORT(__imp__##subroutine, renut_query_get_data_original_##subroutine, u32(u32, u32, u32, u32));          \
  static u32 renut_query_get_data_##subroutine(u32 query, u32 data, u32 size, u32 flags) {                        \
    ::renut::gpu::native::AnswerOcclusionQuery(query, ::renut::gpu::QueryForm::form);                             \
    return renut_query_get_data_original_##subroutine(query, data, size, flags);                                  \
  }                                                                                                               \
  BANJO_RENUT_HOOK(subroutine, renut_query_get_data_##subroutine)
#define RENUT_D3DQUERY_GETDATA_HOOK(subroutine) RENUT_D3DQUERY_GETDATA_FORM(subroutine, kBitAt20)
#define RENUT_D3DQUERY_GETDATA_HOOK_5632(subroutine) RENUT_D3DQUERY_GETDATA_FORM(subroutine, kByteAt16)

// Port 395 (Gears-NX; renut_occlusion_real): a port's D3DQuery_Issue (the device at query +0, flags bit 2 BEGIN, bit 1
// END), the game's own first, then the query's report into the render thread's stream. One line in the hook list:
// RENUT_D3DQUERY_ISSUE_HOOK(sub_82242AC0); (Gears' address; the base registers none).
#define RENUT_D3DQUERY_ISSUE_HOOK(subroutine)                                                                     \
  REX_IMPORT(__imp__##subroutine, renut_query_issue_original_##subroutine, void(u32, u32));                       \
  static void renut_query_issue_##subroutine(u32 query, u32 flags) {                                              \
    renut_query_issue_original_##subroutine(query, flags);                                                        \
    ::renut::gpu::native::NoteOcclusionIssue(query, flags);                                                       \
  }                                                                                                               \
  BANJO_RENUT_HOOK(subroutine, renut_query_issue_##subroutine)

// Port 629 (nier-nx dc28b744, 2026-12-08; LoLrD/nier-nx): the XDK's D3DDevice_GpuLoadShaderConstantF4Pointer(device,
// pixel, start, count, constant buffer, offset in vectors) loads a shader's float constants from a constant buffer by a
// LOAD_ALU_CONSTANT packet the game's own code writes into its ring, past every SetShaderConstantF: Renut never saw them
// (NieR's sky, many of its materials and every effect pass drew with the constants before). At the game's own address the
// constants are copied from the buffer (its data address at +24, as a vertex buffer's) into the device's m_Constants and
// their groups marked in m_Pending, as SetVertexShaderConstantF / SetPixelShaderConstantF do. Hardened: at most 256
// registers, the device, the buffer and its data checked. renut_gpu_load_shader_constants = false: the game's own
// function, as before. One line in the hook list: RENUT_GPU_LOAD_SHADER_CONSTANTS_HOOK(sub_8260C7D0); (NieR's address;
// the base registers none: Katamari does not call it).
REXCVAR_DEFINE_BOOL(renut_gpu_load_shader_constants, true, "Renut",
                    "A port's D3DDevice_GpuLoadShaderConstantF4Pointer (RENUT_GPU_LOAD_SHADER_CONSTANTS_HOOK) or "
                    "D3DDevice_GpuLoadShaderConstantF4 (RENUT_GPU_LOAD_SHADER_CONSTANTS_ADDRESS_HOOK, port 2478) copies "
                    "the constants into the device as SetShaderConstantF does (nier-nx). false: the game's own "
                    "function, whose ring packet Renut does not read")
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);
namespace renut::gpu::native {
bool GpuLoadShaderConstantsOn() {
  static std::atomic<int8_t> on_slot{0};  // port 1178
  const bool on = ::rex::LatchedFlag(on_slot, [] { return bool(REXCVAR_GET(renut_gpu_load_shader_constants)); });
  return on;
}
// 'count' constants at 'data_va' into the device's registers from 'start', marked as SetShaderConstantF marks them. False: none.
static bool LoadShaderConstants(u32 device_va, u32 pixel, u32 start, u32 count, u32 data_va) {
  auto *device = GuestPtr<d3d::Device>(device_va);
  const auto *data = GuestPtr<const u8>(data_va);
  count = d3d::GpuConstantsThatFit(start, count);
  if (!device || !data || !count)
    return false;
  auto *registers = pixel ? device->m_Constants.PixelShaderF : device->m_Constants.VertexShaderF;
  std::memcpy(registers[start], data, size_t(count) * 16);
  const uint64_t mask = d3d::FloatConstantGroups(start, count);
  device->m_Pending[pixel ? 1 : 0] = uint64_t(device->m_Pending[pixel ? 1 : 0]) | mask;
  return true;
}
void GpuLoadShaderConstantF4Pointer(u32 device_va, u32 pixel, u32 start, u32 count, u32 buffer_va, u32 offset) {
  const auto *buffer = GuestPtr<const be_u32>(buffer_va);
  const u32 data_va = buffer ? u32(buffer[6]) + offset * 16 : 0;
  if (!buffer || !LoadShaderConstants(device_va, pixel, start, count, data_va))
    return;
  static uint32_t logged = 0;
  if (logged++ < 4)
    RGPU_INFO("[renut] GpuLoadShaderConstantF4Pointer: {} constants {}-{} from {:08X} (renut_gpu_load_shader_constants)",
              pixel ? "pixel" : "vertex", start, start + count - 1, data_va);
}
// Port 2478 (saintsrow-nx, youlaX, 2026-12-20): the same by address, D3DDevice_GpuLoadShaderConstantF4(device, pixel, start, data,
// count): "skinning bones loaded by the GPU from memory". Every skinned character of Saints Row (192 registers from c52) drew
// with the constants before: spikes across the screen. The registers are copied when the game asks; the 360's GPU reads the
// memory a little later, when it comes to the packet. Data that is not there is left alone (the peer read it unasked).
void GpuLoadShaderConstantF4(u32 device_va, u32 pixel, u32 start, u32 data_va, u32 count) {
  const u32 fit = d3d::GpuConstantsThatFit(start, count);
  const auto *data = GuestPtr<const u8>(data_va);
  const bool loaded = data && fit && GuestRangeReadable(data, size_t(fit) * 16) &&
                      LoadShaderConstants(device_va, pixel, start, fit, data_va);
  static std::atomic<uint32_t> logged{0};
  if (logged.load(std::memory_order_relaxed) < 4 && logged.fetch_add(1, std::memory_order_relaxed) < 4)
    RGPU_INFO("[renut] GpuLoadShaderConstantF4: {} {} constants from c{} at {:08X}{} (renut_gpu_load_shader_constants)", count,
              pixel ? "pixel" : "vertex", start, data_va, loaded ? "" : ": NOT taken (no such registers or memory)");
}
}  // namespace renut::gpu::native
// One line in the hook list, at the game's own address: RENUT_GPU_LOAD_SHADER_CONSTANTS_ADDRESS_HOOK(sub_825DAE10); (Saints Row's,
// XDK 2.0.3215; the base registers none: Katamari does not call it).
#define RENUT_GPU_LOAD_SHADER_CONSTANTS_ADDRESS_HOOK(subroutine)                                                   \
  REX_IMPORT(__imp__##subroutine, renut_gpu_load_address_original_##subroutine, void(u32, u32, u32, u32, u32));    \
  static void renut_gpu_load_address_##subroutine(u32 device, u32 pixel, u32 start, u32 data, u32 count) {         \
    if (::renut::gpu::native::GpuLoadShaderConstantsOn()) {                                                         \
      ::renut::gpu::native::GpuLoadShaderConstantF4(device, pixel, start, data, count);                             \
      return;                                                                                                       \
    }                                                                                                               \
    renut_gpu_load_address_original_##subroutine(device, pixel, start, data, count);                                \
  }                                                                                                                 \
  BANJO_RENUT_HOOK(subroutine, renut_gpu_load_address_##subroutine)
#define RENUT_GPU_LOAD_SHADER_CONSTANTS_HOOK(subroutine)                                                           \
  REX_IMPORT(__imp__##subroutine, renut_gpu_load_constants_original_##subroutine,                                 \
             void(u32, u32, u32, u32, u32, u32));                                                                \
  static void renut_gpu_load_constants_##subroutine(u32 device, u32 pixel, u32 start, u32 count, u32 buffer,        \
                                                    u32 offset) {                                                   \
    if (::renut::gpu::native::GpuLoadShaderConstantsOn()) {                                                         \
      ::renut::gpu::native::GpuLoadShaderConstantF4Pointer(device, pixel, start, count, buffer, offset);            \
      return;                                                                                                       \
    }                                                                                                               \
    renut_gpu_load_constants_original_##subroutine(device, pixel, start, count, buffer, offset);                    \
  }                                                                                                                 \
  BANJO_RENUT_HOOK(subroutine, renut_gpu_load_constants_##subroutine)

// Port 2022 (juiced2-nx, EN07Z, 2026-12-28): the XDK's D3DDevice_GpuBeginShaderConstantF4(device, pixel, start, count) opens a
// packet of 'count' float constants in the ring and hands the game a pointer into it: the constants the game then writes there
// reach the GPU alone, past every SetShaderConstantF, and Renut drew with the ones before (all of Juiced 2's vertex and pixel
// constants go this way). At the game's own address the pointer is to the registers in the device's m_Constants instead, and their
// groups are marked in m_Pending; the next draw reads them there, after the game's writes. A call that names no registers of the
// 256 goes to the game's own function (the peer handed the game a null pointer to write through). One line in the hook list:
// RENUT_GPU_BEGIN_SHADER_CONSTANTS_HOOK(sub_82397038); (Juiced 2's address, XDK 2.0.5632; the base registers none: Katamari does
// not call it).
REXCVAR_DEFINE_BOOL(renut_gpu_begin_shader_constants, true, "Renut",
                    "A port's D3DDevice_GpuBeginShaderConstantF4 (RENUT_GPU_BEGIN_SHADER_CONSTANTS_HOOK) hands the game the "
                    "device's own constants to write (juiced2-nx). false: the game's own function, whose ring packet Renut does "
                    "not read")
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);
namespace renut::gpu::native {
// Where the game writes the constants; 0: the game's own function is to answer.
u32 GpuBeginShaderConstantF4(u32 device_va, u32 pixel, u32 start, u32 count) {
  static std::atomic<int8_t> on_slot{0};
  if (!::rex::LatchedFlag(on_slot, [] { return bool(REXCVAR_GET(renut_gpu_begin_shader_constants)); }))
    return 0;
  auto *device = GuestPtr<d3d::Device>(device_va);
  if (!device || !d3d::GpuConstantsInRange(pixel, start, count)) [[unlikely]] {
    static uint32_t logged = 0;
    if (logged++ < 4)
      RGPU_WARN("[renut] GpuBeginShaderConstantF4: device {:08X}, stage {}, {} constants from {}: left to the game's own function",
                device_va, pixel, count, start);
    return 0;
  }
  const uint64_t mask = d3d::FloatConstantGroups(start, count), pending = device->m_Pending[pixel];
  if (mask & ~pending)
    device->m_Pending[pixel] = pending | mask;
  constexpr u32 kFirst[2] = {u32(offsetof(d3d::Device, m_Constants) + offsetof(d3d::Constants, VertexShaderF)),
                             u32(offsetof(d3d::Device, m_Constants) + offsetof(d3d::Constants, PixelShaderF))};
  return device_va + kFirst[pixel] + start * 16;
}
}  // namespace renut::gpu::native
#define RENUT_GPU_BEGIN_SHADER_CONSTANTS_HOOK(subroutine)                                                          \
  REX_IMPORT(__imp__##subroutine, renut_gpu_begin_constants_original_##subroutine, u32(u32, u32, u32, u32));       \
  static u32 renut_gpu_begin_constants_##subroutine(u32 device, u32 pixel, u32 start, u32 count) {                 \
    const u32 at = ::renut::gpu::native::GpuBeginShaderConstantF4(device, pixel, start, count);                    \
    return at ? at : renut_gpu_begin_constants_original_##subroutine(device, pixel, start, count);                 \
  }                                                                                                                 \
  BANJO_RENUT_HOOK(subroutine, renut_gpu_begin_constants_##subroutine)

// Port 1402-1404 (host code round, 2026-12-27): the hooks' short way (QuickHook, banjo_renut_select.h): a call for the drawing
// device while SetterHot::plain names it (d3d_native.h) is done here, in the hook itself, with the setter's own body for
// that device (d3d_native_setters.h): one test for everything the general way asks, then the words compared and, when one
// differs, written and marked. The arguments are read as HostToGuestFunction reads them for the hook's function (r3 on; a
// float from f1 on). Any other device, or any switch off its default: false, and the hook's function runs as before.
namespace banjo::renut_gpu {
namespace {
namespace setters = ::renut::gpu::native::setters;
}  // namespace
#define RENUT_QUICK_STATE(state)                                                                         \
  RENUT_QUICK_HOOK_RECORDERS(SetRenderStateHook<state>,                                                  \
                   setters::kRenderStateFns<setters::PlainDevice>[state](d, ctx.r4.u32); return true;)
#define RENUT_QUICK_SAMPLER(state)                                                                       \
  RENUT_QUICK_HOOK_RECORDERS(SetSamplerStateHook<state>,                                                 \
                   if (ctx.r4.u32 >= setters::kTextureSamplers) [[unlikely]] return false;               \
                   setters::kSamplerStateFns<setters::PlainDevice>[state](d, ctx.r4.u32, ctx.r5.u32);    \
                   return true;)
// The states games set draw by draw; the others are set seldom and stay on the general way alone.
RENUT_QUICK_STATE(10) RENUT_QUICK_STATE(11) RENUT_QUICK_STATE(12) RENUT_QUICK_STATE(13) RENUT_QUICK_STATE(14)
RENUT_QUICK_STATE(15) RENUT_QUICK_STATE(16) RENUT_QUICK_STATE(18) RENUT_QUICK_STATE(19) RENUT_QUICK_STATE(20)
RENUT_QUICK_STATE(21) RENUT_QUICK_STATE(22) RENUT_QUICK_STATE(23) RENUT_QUICK_STATE(24) RENUT_QUICK_STATE(25)
RENUT_QUICK_STATE(26) RENUT_QUICK_STATE(27) RENUT_QUICK_STATE(28) RENUT_QUICK_STATE(29) RENUT_QUICK_STATE(30)
RENUT_QUICK_STATE(31) RENUT_QUICK_STATE(32) RENUT_QUICK_STATE(33) RENUT_QUICK_STATE(34) RENUT_QUICK_STATE(35)
RENUT_QUICK_STATE(50) RENUT_QUICK_STATE(51) RENUT_QUICK_STATE(52) RENUT_QUICK_STATE(53) RENUT_QUICK_STATE(76)
RENUT_QUICK_STATE(96) RENUT_QUICK_STATE(97)
RENUT_QUICK_SAMPLER(0) RENUT_QUICK_SAMPLER(1) RENUT_QUICK_SAMPLER(2) RENUT_QUICK_SAMPLER(4) RENUT_QUICK_SAMPLER(5)
RENUT_QUICK_SAMPLER(6) RENUT_QUICK_SAMPLER(7) RENUT_QUICK_SAMPLER(8) RENUT_QUICK_SAMPLER(9) RENUT_QUICK_SAMPLER(13)
// pgr4-nx, host slice 5, 2026-12-30 (renut_quick_setters_more, A/B 4901): what Project Gotham Racing 4 sets draw by draw besides, which went
// the general way (the look for the device, its touch slot and a table of functions, about 60 instructions for a word that stays as it is).
#define RENUT_QUICK_MORE \
  if (!(::renut::gpu::native::g_setter_hot.round4 & ::renut::gpu::native::kRound4QuickMore)) [[unlikely]] return false;
#define RENUT_QUICK_STATE_MORE(state)                                                                    \
  RENUT_QUICK_HOOK_RECORDERS(SetRenderStateHook<state>, RENUT_QUICK_MORE                                 \
                   setters::kRenderStateFns<setters::PlainDevice>[state](d, ctx.r4.u32); return true;)
#define RENUT_QUICK_SAMPLER_MORE(state)                                                                  \
  RENUT_QUICK_HOOK_RECORDERS(SetSamplerStateHook<state>, RENUT_QUICK_MORE                                \
                   if (ctx.r4.u32 >= setters::kTextureSamplers) [[unlikely]] return false;               \
                   setters::kSamplerStateFns<setters::PlainDevice>[state](d, ctx.r4.u32, ctx.r5.u32);    \
                   return true;)
RENUT_QUICK_STATE_MORE(77) RENUT_QUICK_STATE_MORE(81) RENUT_QUICK_STATE_MORE(84)
RENUT_QUICK_SAMPLER_MORE(10) RENUT_QUICK_SAMPLER_MORE(11) RENUT_QUICK_SAMPLER_MORE(15)
RENUT_QUICK_HOOK(D3DDevice_SetVertexShaderConstantB_hook, RENUT_QUICK_MORE
                 return setters::PlainSetShaderConstantsB<0x2780>(d, ctx.r4.u32, ctx.r5.u32, ctx.r6.u32);)
RENUT_QUICK_HOOK(D3DDevice_SetPixelShaderConstantB_hook, RENUT_QUICK_MORE
                 return setters::PlainSetShaderConstantsB<0x2790>(d, ctx.r4.u32, ctx.r5.u32, ctx.r6.u32);)
// (banjo-nx, 2026-12-29: RENUT_QUICK_HOOK_RECORDERS: a recording device's too, banjo_renut_recorders_plain.)
RENUT_QUICK_HOOK_RECORDERS(D3DDevice_SetTexture_hook,
                           if (recording) return setters::RecordingSetTexture(d.id, d.base, ctx.r4.u32, ctx.r5.u32);
                           return setters::PlainSetTexture(d, ctx.r4.u32, ctx.r5.u32);)
RENUT_QUICK_HOOK_RECORDERS(D3DDevice_SetStreamSource_hook,
                 if (recording)
                   return setters::RecordingSetStreamSource(d.id, d.base, ctx.r4.u32, ctx.r5.u32, ctx.r6.u32, ctx.r7.u32);
                 return setters::PlainSetStreamSource(d, ctx.r4.u32, ctx.r5.u32, ctx.r6.u32, ctx.r7.u32);)
RENUT_QUICK_HOOK_RECORDERS(D3DDevice_SetIndices_hook,
                           if (recording) return setters::RecordingSetIndices(d.id, d.base, ctx.r4.u32);
                           return setters::PlainSetIndices(d, ctx.r4.u32);)
RENUT_QUICK_HOOK_RECORDERS(D3DDevice_SetVertexDeclaration_hook,
                 if (d.ChangeW(setters::kVertexDeclaration, ctx.r4.u32) && !recording && setters::AsksForRecords())  // port 1831
                   ::renut::gpu::ask_ahead::Declaration(ctx.r4.u32);
                 return true;)
RENUT_QUICK_HOOK(D3DDevice_SetPredication_hook, ::renut::gpu::native::NoteRingPredication(ctx.r3.u32, ctx.r4.u32);  // fable2-nx
                 setters::SetPredication(d.id, d.base, ctx.r4.u32); return true;)
RENUT_QUICK_HOOK(D3DDevice_SetViewport_hook, if (!ctx.r4.u32) [[unlikely]] return false;
                 setters::SetViewportWords(d.id, d.base, d.Guest(ctx.r4.u32)); return true;)
RENUT_QUICK_HOOK(D3DDevice_SetScissorRect_hook, if (!ctx.r4.u32) [[unlikely]] return false;
                 const be_u32 *const r = d.Guest(ctx.r4.u32);
                 setters::SetScissorRect(d, i32(u32(r[0])), i32(u32(r[1])), i32(u32(r[2])), i32(u32(r[3]))); return true;)
RENUT_QUICK_HOOK(D3DDevice_SetRenderTarget_hook, NoteSurfaceHeader(ctx.r5.u32);
                 setters::SetRenderTarget(d.id, d.base, ctx.r4.u32, ctx.r5.u32); return true;)
RENUT_QUICK_HOOK(D3DDevice_SetDepthStencilSurface_hook, NoteSurfaceHeader(ctx.r4.u32);
                 setters::SetDepthStencilSurface(d.id, d.base, ctx.r4.u32); return true;)
RENUT_QUICK_HOOK(D3D_SetSurfaceInfo_hook, setters::SetSurfaceInfo(d.id, d.base, ctx.r4.u32); return true;)
}  // namespace banjo::renut_gpu

// Render states, by their index in N&B's table (off_82E506F0).
BANJO_RENUT_HOOK(ProcessAndProcessAndProcess1018_822868E0, SetRenderStateHook<10>);  // D3DDevice_SetRenderState_ZEnable  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(ProcessAndProcessAndProcess1362_821BFFF0, SetRenderStateHook<11>);  // D3DDevice_SetRenderState_ZFunc  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(ProcessAndProcessAndProcess950_8226B018, SetRenderStateHook<12>);  // D3DDevice_SetRenderState_ZWriteEnable  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(ProcessAndProcessAndProcess1346_82188300, SetRenderStateHook<13>);  // D3DDevice_SetRenderState_FillMode  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(ProcessAndProcessAndProcess937_8220B5A8, SetRenderStateHook<14>);  // D3DDevice_SetRenderState_CullMode  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(ProcessAndProcessAndProcess1067_821DC600, SetRenderStateHook<15>);  // D3DDevice_SetRenderState_AlphaBlendEnable  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(sub_82B908D0, SetRenderStateHook<16>);  // D3DDevice_SetRenderState_SeparateAlphaBlendEnable  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(ProcessAndProcessAndProcess1360_821A89E8, SetRenderStateHook<17>);  // D3DDevice_SetRenderState_BlendFactor  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(ProcessAndProcessAndProcess976_821DBCB8, SetRenderStateHook<18>);  // D3DDevice_SetRenderState_SrcBlend  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(ProcessAndProcessAndProcess968_821F0358, SetRenderStateHook<19>);  // D3DDevice_SetRenderState_DestBlend  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(ProcessAndProcessAndProcess1381_822C0960, SetRenderStateHook<20>);  // D3DDevice_SetRenderState_BlendOp  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(sub_82B907F0, SetRenderStateHook<21>);  // D3DDevice_SetRenderState_SrcBlendAlpha  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(sub_82B90860, SetRenderStateHook<22>);  // D3DDevice_SetRenderState_DestBlendAlpha  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(sub_82B90780, SetRenderStateHook<23>);  // D3DDevice_SetRenderState_BlendOpAlpha  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(ProcessAndProcessAndProcess1041_822155B8, SetRenderStateHook<24>);  // D3DDevice_SetRenderState_AlphaTestEnable  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(ProcessAndProcessAndProcess1038_82225F28, SetRenderStateHook<25>);  // D3DDevice_SetRenderState_AlphaRef  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(ProcessAndProcessAndProcess1059_821B1548, SetRenderStateHook<26>);  // D3DDevice_SetRenderState_AlphaFunc  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(ProcessAndProcessAndProcess1219_821E52B8, SetRenderStateHook<27>);  // D3DDevice_SetRenderState_StencilEnable  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(sub_82B90B18, SetRenderStateHook<28>);  // D3DDevice_SetRenderState_TwoSidedStencilMode  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(ProcessAndProcessAndProcess1349_82188388, SetRenderStateHook<29>);  // D3DDevice_SetRenderState_StencilFail  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(ProcessAndProcessAndProcess1350_821883B0, SetRenderStateHook<30>);  // D3DDevice_SetRenderState_StencilZFail  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(ProcessAndProcessAndProcess1061_8229A778, SetRenderStateHook<31>);  // D3DDevice_SetRenderState_StencilPass  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(ProcessAndProcessAndProcess1367_822A5F40, SetRenderStateHook<32>);  // D3DDevice_SetRenderState_StencilFunc  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(ProcessAndProcessAndProcess1365_822398E8, SetRenderStateHook<33>);  // D3DDevice_SetRenderState_StencilRef  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(ProcessAndProcessAndProcess1377_822C08E0, SetRenderStateHook<34>);  // D3DDevice_SetRenderState_StencilMask  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(ProcessAndProcessAndProcess1060_821B1568, SetRenderStateHook<35>);  // D3DDevice_SetRenderState_StencilWriteMask  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(sub_82B90BC0, SetRenderStateHook<36>);  // D3DDevice_SetRenderState_CCWStencilFail  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(sub_82B90BF8, SetRenderStateHook<37>);  // D3DDevice_SetRenderState_CCWStencilZFail  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(sub_82B90C30, SetRenderStateHook<38>);  // D3DDevice_SetRenderState_CCWStencilPass  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(sub_82B90B90, SetRenderStateHook<39>);  // D3DDevice_SetRenderState_CCWStencilFunc  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(sub_82B90C78, SetRenderStateHook<40>);  // D3DDevice_SetRenderState_CCWStencilRef  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(sub_82B90C98, SetRenderStateHook<41>);  // D3DDevice_SetRenderState_CCWStencilMask  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(sub_82B90CB8, SetRenderStateHook<42>);  // D3DDevice_SetRenderState_CCWStencilWriteMask  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(sub_82B90CD8, SetRenderStateHook<43>);  // D3DDevice_SetRenderState_ClipPlaneEnable  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(ProcessAndProcessAndProcess1379_822C0900, SetRenderStateHook<44>);  // D3DDevice_SetRenderState_PointSize  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(ProcessAndProcessAndProcess1359_8219CD68, SetRenderStateHook<45>);  // D3DDevice_SetRenderState_PointSizeMin  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(ProcessAndProcessAndProcess1378_822C08F8, SetRenderStateHook<46>);  // D3DDevice_SetRenderState_PointSpriteEnable  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(ProcessAndProcessAndProcess1348_82188348, SetRenderStateHook<47>);  // D3DDevice_SetRenderState_PointSizeMax  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(sub_82B90D70, SetRenderStateHook<48>);  // D3DDevice_SetRenderState_MultiSampleAntiAlias  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(sub_82B90DA0, SetRenderStateHook<49>);  // D3DDevice_SetRenderState_MultiSampleMask  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(sub_82B90D28, SetRenderStateHook<50>);  // D3DDevice_SetRenderState_ScissorTestEnable  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(ProcessAndProcessAndProcess1361_821A8A78, SetRenderStateHook<51>);  // D3DDevice_SetRenderState_SlopeScaleDepthBias  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(ProcessAndProcessAndProcess1324_82289648, SetRenderStateHook<52>);  // D3DDevice_SetRenderState_DepthBias  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(ProcessAndProcessAndProcess1053_821C9220, SetRenderStateHook<53>);  // D3DDevice_SetRenderState_ColorWriteEnable  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(sub_82B90DC8, SetRenderStateHook<54>);  // D3DDevice_SetRenderState_ColorWriteEnable1  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(sub_82B90E08, SetRenderStateHook<55>);  // D3DDevice_SetRenderState_ColorWriteEnable2  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(sub_82B90E48, SetRenderStateHook<56>);  // D3DDevice_SetRenderState_ColorWriteEnable3  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(ProcessAndProcessAndProcess1366_8229A750, SetRenderStateHook<57>);  // D3DDevice_SetRenderState_TessellationMode  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(sub_82B911E0, SetRenderStateHook<58>);  // D3DDevice_SetRenderState_MinTessellationLevel  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(ProcessAndProcessAndProcess1347_82188320, SetRenderStateHook<59>);  // D3DDevice_SetRenderState_MaxTessellationLevel  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(ProcessAndProcessAndProcess1376_822C08C0, SetRenderStateHook<60>);  // D3DDevice_SetRenderState_Wrap0  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(ProcessAndProcessAndProcess1351_821883D8, SetRenderStateHook<61>);  // D3DDevice_SetRenderState_Wrap1  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(ProcessAndProcessAndProcess1372_822C0820, SetRenderStateHook<62>);  // D3DDevice_SetRenderState_Wrap2  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(ProcessAndProcessAndProcess1355_82188470, SetRenderStateHook<63>);  // D3DDevice_SetRenderState_Wrap3  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(ProcessAndProcessAndProcess1371_822C07F8, SetRenderStateHook<64>);  // D3DDevice_SetRenderState_Wrap4  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(ProcessAndProcessAndProcess1356_82188498, SetRenderStateHook<65>);  // D3DDevice_SetRenderState_Wrap5  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(ProcessAndProcessAndProcess1370_822C07D0, SetRenderStateHook<66>);  // D3DDevice_SetRenderState_Wrap6  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(ProcessAndProcessAndProcess1357_821884C0, SetRenderStateHook<67>);  // D3DDevice_SetRenderState_Wrap7  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(ProcessAndProcessAndProcess1369_822C07B0, SetRenderStateHook<68>);  // D3DDevice_SetRenderState_Wrap8  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(ProcessAndProcessAndProcess1358_821884E0, SetRenderStateHook<69>);  // D3DDevice_SetRenderState_Wrap9  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(ProcessAndProcessAndProcess1375_822C0898, SetRenderStateHook<70>);  // D3DDevice_SetRenderState_Wrap10  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(ProcessAndProcessAndProcess1352_82188400, SetRenderStateHook<71>);  // D3DDevice_SetRenderState_Wrap11  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(ProcessAndProcessAndProcess1374_822C0870, SetRenderStateHook<72>);  // D3DDevice_SetRenderState_Wrap12  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(ProcessAndProcessAndProcess1353_82188428, SetRenderStateHook<73>);  // D3DDevice_SetRenderState_Wrap13  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(ProcessAndProcessAndProcess1373_822C0848, SetRenderStateHook<74>);  // D3DDevice_SetRenderState_Wrap14  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(ProcessAndProcessAndProcess1354_82188450, SetRenderStateHook<75>);  // D3DDevice_SetRenderState_Wrap15  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(sub_82B90FC0, SetRenderStateHook<76>);  // D3DDevice_SetRenderState_ViewportEnable  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(ProcessAndProcessAndProcess554_8221E540, SetRenderStateHook<77>);  // D3DDevice_SetRenderState_HighPrecisionBlendEnable  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(sub_82B91018, SetRenderStateHook<78>);  // D3DDevice_SetRenderState_HighPrecisionBlendEnable1  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(sub_82B910B0, SetRenderStateHook<79>);  // D3DDevice_SetRenderState_HighPrecisionBlendEnable2  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(sub_82B91148, SetRenderStateHook<80>);  // D3DDevice_SetRenderState_HighPrecisionBlendEnable3  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(ProcessAndProcessAndProcess1052_82272E00, SetRenderStateHook<81>);  // D3DDevice_SetRenderState_HalfPixelOffset  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(sub_82B91248, SetRenderStateHook<82>);  // D3DDevice_SetRenderState_PrimitiveResetEnable  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(sub_82B91278, SetRenderStateHook<83>);  // D3DDevice_SetRenderState_PrimitiveResetIndex  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(ProcessAndProcessAndProcess1364_8220A5C8, SetRenderStateHook<84>);  // D3DDevice_SetRenderState_AlphaToMaskEnable  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(ProcessAndProcessAndProcess1363_82208158, SetRenderStateHook<85>);  // D3DDevice_SetRenderState_AlphaToMaskOffsets  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(sub_82B912C8, SetRenderStateHook<86>);  // D3DDevice_SetRenderState_GuardBand_X  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(sub_82B912F8, SetRenderStateHook<87>);  // D3DDevice_SetRenderState_GuardBand_Y  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(sub_82B91328, SetRenderStateHook<88>);  // D3DDevice_SetRenderState_DiscardBand_X  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(sub_82B91350, SetRenderStateHook<89>);  // D3DDevice_SetRenderState_DiscardBand_Y  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(ProcessAndProcessAndProcess1368_822A5F60, SetRenderStateHook<90>);  // D3DDevice_SetRenderState_HiStencilEnable  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(ProcessAndProcessAndProcess1016_8226AE38, SetRenderStateHook<91>);  // D3DDevice_SetRenderState_HiStencilWriteEnable  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(ProcessAndProcessAndProcess1015_821E07B8, SetRenderStateHook<92>);  // D3DDevice_SetRenderState_HiStencilFunc  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(ProcessAndProcessAndProcess1380_822C0948, SetRenderStateHook<93>);  // D3DDevice_SetRenderState_HiStencilRef  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(sub_82B913D8, SetRenderStateHook<94>);  // D3DDevice_SetRenderState_PresentInterval  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(sub_82B913E8, SetRenderStateHook<95>);  // D3DDevice_SetRenderState_PresentImmediateThreshold  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(ProcessAndProcessAndProcess1345_8221D2C0, SetRenderStateHook<96>);  // D3DDevice_SetRenderState_HiZEnable  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(ProcessAndProcessAndProcess1019_8229F550, SetRenderStateHook<97>);  // D3DDevice_SetRenderState_HiZWriteEnable  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(sub_82B90A10, SetRenderStateHook<98>);  // D3DDevice_SetRenderState_LastPixel  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(sub_82B90A48, SetRenderStateHook<99>);  // D3DDevice_SetRenderState_LineWidth  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(sub_82B90AB8, SetRenderStateHook<100>);  // D3DDevice_SetRenderState_Buffer2Frames  // fable2-nx: fable2-nx's table

// Sampler states, by their index in N&B's table (off_82E50BD0).
BANJO_RENUT_HOOK(SetBitField3_82202E48, SetSamplerStateHook<0>);  // D3DDevice_SetSamplerState_AddressU  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(SetBitField4_8222C5C0, SetSamplerStateHook<1>);  // D3DDevice_SetSamplerState_AddressV  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(SetBitField_82237430, SetSamplerStateHook<2>);  // D3DDevice_SetSamplerState_AddressW  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(ProcessAndProcessAndProcess795_8226B808, SetSamplerStateHook<3>);  // D3DDevice_SetSamplerState_BorderColor  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(ProcessAndProcessAndProcess663_82238440, SetSamplerStateHook<4>);  // D3DDevice_SetSamplerState_MagFilter  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(ProcessAndProcessAndProcess662_82238168, SetSamplerStateHook<5>);  // D3DDevice_SetSamplerState_MinFilter  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(ProcessAndProcessAndProcess740_8222C870, SetSamplerStateHook<6>);  // D3DDevice_SetSamplerState_MipFilter  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(ProcessAndProcessAndProcess794_821EC608, SetSamplerStateHook<7>);  // D3DDevice_SetSamplerState_MipMapLodBias  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(ProcessAndProcessAndProcess2524_82B91778, SetSamplerStateHook<8>);  // D3DDevice_SetSamplerState_MaxMipLevel  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(ProcessAndProcessAndProcess793_821E4E50, SetSamplerStateHook<9>);  // D3DDevice_SetSamplerState_MaxAnisotropy  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(ProcessAndProcessAndProcess2521_82B91520, SetSamplerStateHook<10>);  // D3DDevice_SetSamplerState_MagFilterZ  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(ProcessAndProcessAndProcess2520_82B91440, SetSamplerStateHook<11>);  // D3DDevice_SetSamplerState_MinFilterZ  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(ProcessAndProcessAndProcess2522_82B915D8, SetSamplerStateHook<12>);  // D3DDevice_SetSamplerState_SeparateZFilterEnable  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(ProcessAndProcessAndProcess2525_82B917F8, SetSamplerStateHook<13>);  // D3DDevice_SetSamplerState_MinMipLevel  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(SetBitField2_822398A8, SetSamplerStateHook<14>);  // D3DDevice_SetSamplerState_TrilinearThreshold  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(ProcessAndProcessAndProcess2523_82B91690, SetSamplerStateHook<15>);  // D3DDevice_SetSamplerState_AnisotropyBias  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(ProcessAndProcessAndProcess2526_82B918F8, SetSamplerStateHook<16>);  // D3DDevice_SetSamplerState_HGradientExpBias  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(ProcessAndProcessAndProcess2527_82B91950, SetSamplerStateHook<17>);  // D3DDevice_SetSamplerState_VGradientExpBias  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(ProcessAndProcessAndProcess2528_82B919A8, SetSamplerStateHook<18>);  // D3DDevice_SetSamplerState_WhiteBorderColorW  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(ProcessAndProcessAndProcess2529_82B91A00, SetSamplerStateHook<19>);  // D3DDevice_SetSamplerState_PointBorderEnable  // fable2-nx: fable2-nx's table

BANJO_RENUT_HOOK(ProcessAndProcessAndProcess510_821B7020, D3DDevice_SetTexture_hook);  // D3DDevice_SetTexture  // fable2-nx: fable2-nx's table
BANJO_RENUT_UNHOOKED_HOOK(sub_824A3D40, D3DDevice_SetTexture_hook);  // D3DDevice_SetTexture_Inline  // fable2-nx: not hooked: fable2-nx's table (unhooked there)
BANJO_RENUT_HOOK(ProcessAndProcessAndProcess642_821B6DA0, D3DDevice_SetStreamSource_hook);  // D3DDevice_SetStreamSource  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(ProcessAndProcessAndProcess1064_8219CCD8, D3DDevice_SetIndices_hook);  // D3DDevice_SetIndices  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(sub_822225C8, D3DDevice_SetVertexDeclaration_hook);  // D3DDevice_SetVertexDeclaration  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(ProcessAndProcessAndProcess603_821F9E28, D3DDevice_SetViewport_hook);  // D3DDevice_SetViewport  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(ProcessAndProcessAndProcess602_821F9BD0, D3D_SetViewport_hook);  // D3D_SetViewport  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(ProcessAndProcessAndProcess600_821F9AD8, D3DDevice_SetScissorRect_hook);  // D3DDevice_SetScissorRect  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(ProcessAndProcessAndProcess568_821F97E8, D3D_SetSurfaceClip_hook);  // D3D_SetSurfaceClip  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(ProcessAndProcessAndProcess567_82286508, D3DDevice_SetRenderTarget_hook);  // D3DDevice_SetRenderTarget  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(ProcessAndProcessAndProcess811_82264550, D3DDevice_SetDepthStencilSurface_hook);  // D3DDevice_SetDepthStencilSurface  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(ProcessAndProcessAndProcess733_82286850, D3D_SetSurfaceInfo_hook);  // D3D_SetSurfaceInfo  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(ProcessAndProcessAndProcess791_822655B0, D3DDevice_SetPredication_hook);  // D3DDevice_SetPredication  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(sub_82B9B5D0, D3DDevice_SetCommandBufferPredication_hook);  // D3DDevice_SetCommandBufferPredication  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(ProcessAndProcessAndProcess905_8219CE10, D3DDevice_SetShaderGPRAllocation_hook);  // D3DDevice_SetShaderGPRAllocation  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(ProcessAndProcessAndProcess906_82B92790, D3D_CleanupGprAllocationSetup_hook);  // D3D_CleanupGprAllocationSetup  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(ProcessAndProcessAndProcess965_822AF3A0, D3DDevice_SetScreenExtentQueryMode_hook);  // D3DDevice_SetScreenExtentQueryMode  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(sub_82B9C3D0, D3DDevice_UnsetAll_hook);  // D3DDevice_UnsetAll  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(ProcessAndProcessAndProcess1046_822A6318, D3D_ResetAllState_hook);  // D3D_ResetAllState  // fable2-nx: fable2-nx's table
BANJO_RENUT_UNHOOKED_HOOK(sub_82634B90, D3D_InvalidateConstants_hook);  // D3D_InvalidateConstants  // fable2-nx: not hooked: fable2-nx's table (unhooked there)
BANJO_RENUT_HOOK(sub_82B9B970, D3DDevice_BlockUntilIdle_hook);  // D3DDevice_BlockUntilIdle  // fable2-nx: fable2-nx's table
// Through a thunk (j_D3DDevice_SetRenderTarget 0x82636EC8).
BANJO_RENUT_UNHOOKED_HOOK(sub_82636EC8, D3DDevice_SetRenderTarget_hook);  // D3DDevice_SetRenderTarget_Thunk  // fable2-nx: not hooked: fable2-nx's table (unhooked there)
BANJO_RENUT_HOOK(sub_82B91A60, D3DDevice_GetRenderTarget_hook);  // D3DDevice_GetRenderTarget  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(sub_82B91AA0, D3DDevice_GetDepthStencilSurface_hook);  // D3DDevice_GetDepthStencilSurface  // fable2-nx: fable2-nx's table
BANJO_RENUT_UNHOOKED_HOOK(sub_82636E40, D3DDevice_GetStreamSource_hook);  // D3DDevice_GetStreamSource  // fable2-nx: not hooked: fable2-nx's table (unhooked there)
BANJO_RENUT_UNHOOKED_HOOK(sub_82244B18, D3DDevice_GetViewport_hook);  // D3DDevice_GetViewport  // fable2-nx: not hooked: fable2-nx's table (unhooked there)
BANJO_RENUT_UNHOOKED_HOOK(sub_826370E8, D3DDevice_SetClipPlane_hook);  // D3DDevice_SetClipPlane  // fable2-nx: not hooked: fable2-nx's table (unhooked there)
BANJO_RENUT_UNHOOKED_HOOK(sub_82637138, D3DDevice_SetVertexFetchConstant_hook);  // D3DDevice_SetVertexFetchConstant  // fable2-nx: not hooked: fable2-nx's table (unhooked there)
BANJO_RENUT_HOOK(ProcessAndProcessAndProcess979_821C6778, D3DDevice_SetVertexShaderConstantB_hook);  // D3DDevice_SetVertexShaderConstantB  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(sub_8226E0D0, D3DDevice_SetPixelShaderConstantB_hook);  // D3DDevice_SetPixelShaderConstantB  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(sub_82B92A40, D3DDevice_SetVertexShaderConstantI_hook);  // D3DDevice_SetVertexShaderConstantI  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(sub_82B92A98, D3DDevice_SetPixelShaderConstantI_hook);  // D3DDevice_SetPixelShaderConstantI  // fable2-nx: fable2-nx's table
BANJO_RENUT_UNHOOKED_HOOK(sub_8263ED90, D3DDevice_EndIndexedVertices_hook);  // D3DDevice_EndIndexedVertices  // fable2-nx: not hooked: fable2-nx's table (unhooked there)

// Render state getters, by their index in N&B's table (off_82E506F0, field 0).
BANJO_RENUT_HOOK(sub_82B90AE8, GetRenderStateHook<10>);  // D3DDevice_GetRenderState_ZEnable  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(sub_82B90B00, GetRenderStateHook<11>);  // D3DDevice_GetRenderState_ZFunc  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(sub_82B90AF0, GetRenderStateHook<12>);  // D3DDevice_GetRenderState_ZWriteEnable  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(sub_82B90720, GetRenderStateHook<13>);  // D3DDevice_GetRenderState_FillMode  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(sub_82B90710, GetRenderStateHook<14>);  // D3DDevice_GetRenderState_CullMode  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(sub_82B90740, GetRenderStateHook<15>);  // D3DDevice_GetRenderState_AlphaBlendEnable  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(sub_82B90958, GetRenderStateHook<16>);  // D3DDevice_GetRenderState_SeparateAlphaBlendEnable  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(sub_82B909A0, GetRenderStateHook<17>);  // D3DDevice_GetRenderState_BlendFactor  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(sub_82B90760, GetRenderStateHook<18>);  // D3DDevice_GetRenderState_SrcBlend  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(sub_82B90770, GetRenderStateHook<19>);  // D3DDevice_GetRenderState_DestBlend  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(sub_82B90750, GetRenderStateHook<20>);  // D3DDevice_GetRenderState_BlendOp  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(sub_82B90850, GetRenderStateHook<21>);  // D3DDevice_GetRenderState_SrcBlendAlpha  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(sub_82B908C0, GetRenderStateHook<22>);  // D3DDevice_GetRenderState_DestBlendAlpha  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(sub_82B907E0, GetRenderStateHook<23>);  // D3DDevice_GetRenderState_BlendOpAlpha  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(sub_82B90730, GetRenderStateHook<24>);  // D3DDevice_GetRenderState_AlphaTestEnable  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(sub_82B90968, GetRenderStateHook<25>);  // D3DDevice_GetRenderState_AlphaRef  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(sub_82B90990, GetRenderStateHook<26>);  // D3DDevice_GetRenderState_AlphaFunc  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(sub_82B90B10, GetRenderStateHook<27>);  // D3DDevice_GetRenderState_StencilEnable  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(sub_82B90B40, GetRenderStateHook<28>);  // D3DDevice_GetRenderState_TwoSidedStencilMode  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(sub_82B90B60, GetRenderStateHook<29>);  // D3DDevice_GetRenderState_StencilFail  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(sub_82B90B70, GetRenderStateHook<30>);  // D3DDevice_GetRenderState_StencilZFail  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(sub_82B90B80, GetRenderStateHook<31>);  // D3DDevice_GetRenderState_StencilPass  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(sub_82B90B50, GetRenderStateHook<32>);  // D3DDevice_GetRenderState_StencilFunc  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(sub_82B90C60, GetRenderStateHook<33>);  // D3DDevice_GetRenderState_StencilRef  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(sub_82B90C68, GetRenderStateHook<34>);  // D3DDevice_GetRenderState_StencilMask  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(sub_82B90C70, GetRenderStateHook<35>);  // D3DDevice_GetRenderState_StencilWriteMask  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(sub_82B90BE8, GetRenderStateHook<36>);  // D3DDevice_GetRenderState_CCWStencilFail  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(sub_82B90C20, GetRenderStateHook<37>);  // D3DDevice_GetRenderState_CCWStencilZFail  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(sub_82B90C50, GetRenderStateHook<38>);  // D3DDevice_GetRenderState_CCWStencilPass  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(sub_82B90BB0, GetRenderStateHook<39>);  // D3DDevice_GetRenderState_CCWStencilFunc  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(sub_82B90C90, GetRenderStateHook<40>);  // D3DDevice_GetRenderState_CCWStencilRef  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(sub_82B90CB0, GetRenderStateHook<41>);  // D3DDevice_GetRenderState_CCWStencilMask  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(sub_82B90CD0, GetRenderStateHook<42>);  // D3DDevice_GetRenderState_CCWStencilWriteMask  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(sub_82B90D18, GetRenderStateHook<43>);  // D3DDevice_GetRenderState_ClipPlaneEnable  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(sub_82B90E90, GetRenderStateHook<44>);  // D3DDevice_GetRenderState_PointSize  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(sub_82B90EA0, GetRenderStateHook<45>);  // D3DDevice_GetRenderState_PointSizeMin  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(sub_82B90E88, GetRenderStateHook<46>);  // D3DDevice_GetRenderState_PointSpriteEnable  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(sub_82B90EB0, GetRenderStateHook<47>);  // D3DDevice_GetRenderState_PointSizeMax  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(sub_82B90D90, GetRenderStateHook<48>);  // D3DDevice_GetRenderState_MultiSampleAntiAlias  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(sub_82B90DB8, GetRenderStateHook<49>);  // D3DDevice_GetRenderState_MultiSampleMask  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(sub_82B90D38, GetRenderStateHook<50>);  // D3DDevice_GetRenderState_ScissorTestEnable  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(sub_82B90D40, GetRenderStateHook<51>);  // D3DDevice_GetRenderState_SlopeScaleDepthBias  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(sub_82B90D60, GetRenderStateHook<52>);  // D3DDevice_GetRenderState_DepthBias  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(sub_82B90DC0, GetRenderStateHook<53>);  // D3DDevice_GetRenderState_ColorWriteEnable  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(sub_82B90E00, GetRenderStateHook<54>);  // D3DDevice_GetRenderState_ColorWriteEnable1  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(sub_82B90E40, GetRenderStateHook<55>);  // D3DDevice_GetRenderState_ColorWriteEnable2  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(sub_82B90E80, GetRenderStateHook<56>);  // D3DDevice_GetRenderState_ColorWriteEnable3  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(sub_82B91228, GetRenderStateHook<57>);  // D3DDevice_GetRenderState_TessellationMode  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(sub_82B91208, GetRenderStateHook<58>);  // D3DDevice_GetRenderState_MinTessellationLevel  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(sub_82B91218, GetRenderStateHook<59>);  // D3DDevice_GetRenderState_MaxTessellationLevel  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(sub_82B90EC0, GetRenderStateHook<60>);  // D3DDevice_GetRenderState_Wrap0  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(sub_82B90ED0, GetRenderStateHook<61>);  // D3DDevice_GetRenderState_Wrap1  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(sub_82B90EE0, GetRenderStateHook<62>);  // D3DDevice_GetRenderState_Wrap2  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(sub_82B90EF0, GetRenderStateHook<63>);  // D3DDevice_GetRenderState_Wrap3  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(sub_82B90F00, GetRenderStateHook<64>);  // D3DDevice_GetRenderState_Wrap4  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(sub_82B90F10, GetRenderStateHook<65>);  // D3DDevice_GetRenderState_Wrap5  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(sub_82B90F20, GetRenderStateHook<66>);  // D3DDevice_GetRenderState_Wrap6  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(sub_82B90F30, GetRenderStateHook<67>);  // D3DDevice_GetRenderState_Wrap7  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(sub_82B90F40, GetRenderStateHook<68>);  // D3DDevice_GetRenderState_Wrap8  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(sub_82B90F50, GetRenderStateHook<69>);  // D3DDevice_GetRenderState_Wrap9  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(sub_82B90F60, GetRenderStateHook<70>);  // D3DDevice_GetRenderState_Wrap10  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(sub_82B90F70, GetRenderStateHook<71>);  // D3DDevice_GetRenderState_Wrap11  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(sub_82B90F80, GetRenderStateHook<72>);  // D3DDevice_GetRenderState_Wrap12  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(sub_82B90F90, GetRenderStateHook<73>);  // D3DDevice_GetRenderState_Wrap13  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(sub_82B90FA0, GetRenderStateHook<74>);  // D3DDevice_GetRenderState_Wrap14  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(sub_82B90FB0, GetRenderStateHook<75>);  // D3DDevice_GetRenderState_Wrap15  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(sub_82B91000, GetRenderStateHook<76>);  // D3DDevice_GetRenderState_ViewportEnable  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(sub_82B91010, GetRenderStateHook<77>);  // D3DDevice_GetRenderState_HighPrecisionBlendEnable  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(sub_82B910A8, GetRenderStateHook<78>);  // D3DDevice_GetRenderState_HighPrecisionBlendEnable1  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(sub_82B91140, GetRenderStateHook<79>);  // D3DDevice_GetRenderState_HighPrecisionBlendEnable2  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(sub_82B911D8, GetRenderStateHook<80>);  // D3DDevice_GetRenderState_HighPrecisionBlendEnable3  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(sub_82B91238, GetRenderStateHook<81>);  // D3DDevice_GetRenderState_HalfPixelOffset  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(sub_82B91268, GetRenderStateHook<82>);  // D3DDevice_GetRenderState_PrimitiveResetEnable  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(sub_82B91298, GetRenderStateHook<83>);  // D3DDevice_GetRenderState_PrimitiveResetIndex  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(sub_82B912A0, GetRenderStateHook<84>);  // D3DDevice_GetRenderState_AlphaToMaskEnable  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(sub_82B912B0, GetRenderStateHook<85>);  // D3DDevice_GetRenderState_AlphaToMaskOffsets  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(sub_82B912F0, GetRenderStateHook<86>);  // D3DDevice_GetRenderState_GuardBand_X  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(sub_82B91320, GetRenderStateHook<87>);  // D3DDevice_GetRenderState_GuardBand_Y  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(sub_82B91348, GetRenderStateHook<88>);  // D3DDevice_GetRenderState_DiscardBand_X  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(sub_82B91378, GetRenderStateHook<89>);  // D3DDevice_GetRenderState_DiscardBand_Y  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(sub_82B913A0, GetRenderStateHook<90>);  // D3DDevice_GetRenderState_HiStencilEnable  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(sub_82B913B0, GetRenderStateHook<91>);  // D3DDevice_GetRenderState_HiStencilWriteEnable  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(sub_82B913C0, GetRenderStateHook<92>);  // D3DDevice_GetRenderState_HiStencilFunc  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(sub_82B913D0, GetRenderStateHook<93>);  // D3DDevice_GetRenderState_HiStencilRef  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(sub_82B913E0, GetRenderStateHook<94>);  // D3DDevice_GetRenderState_PresentInterval  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(sub_82B913F8, GetRenderStateHook<95>);  // D3DDevice_GetRenderState_PresentImmediateThreshold  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(sub_82B91380, GetRenderStateHook<96>);  // D3DDevice_GetRenderState_HiZEnable  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(sub_82B91390, GetRenderStateHook<97>);  // D3DDevice_GetRenderState_HiZWriteEnable  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(sub_82B90A38, GetRenderStateHook<98>);  // D3DDevice_GetRenderState_LastPixel  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(sub_82B90A88, GetRenderStateHook<99>);  // D3DDevice_GetRenderState_LineWidth  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(sub_82B90AD8, GetRenderStateHook<100>);  // D3DDevice_GetRenderState_Buffer2Frames  // fable2-nx: fable2-nx's table

// Sampler state getters (off_82E50BD0, field 0).
BANJO_RENUT_HOOK(sub_82B91898, GetSamplerStateHook<0>);  // D3DDevice_GetSamplerState_AddressU  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(sub_82B918B0, GetSamplerStateHook<1>);  // D3DDevice_GetSamplerState_AddressV  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(sub_82B918C8, GetSamplerStateHook<2>);  // D3DDevice_GetSamplerState_AddressW  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(sub_82B91878, GetSamplerStateHook<3>);  // D3DDevice_GetSamplerState_BorderColor  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(sub_82B914E8, GetSamplerStateHook<4>);  // D3DDevice_GetSamplerState_MagFilter  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(sub_82B91408, GetSamplerStateHook<5>);  // D3DDevice_GetSamplerState_MinFilter  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(sub_82B915C0, GetSamplerStateHook<6>);  // D3DDevice_GetSamplerState_MipFilter  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(sub_82B91738, GetSamplerStateHook<7>);  // D3DDevice_GetSamplerState_MipMapLodBias  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(sub_82B917E8, GetSamplerStateHook<8>);  // D3DDevice_GetSamplerState_MaxMipLevel  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(sub_82B91680, GetSamplerStateHook<9>);  // D3DDevice_GetSamplerState_MaxAnisotropy  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(sub_82B915B0, GetSamplerStateHook<10>);  // D3DDevice_GetSamplerState_MagFilterZ  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(sub_82B914D8, GetSamplerStateHook<11>);  // D3DDevice_GetSamplerState_MinFilterZ  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(sub_82B91670, GetSamplerStateHook<12>);  // D3DDevice_GetSamplerState_SeparateZFilterEnable  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(sub_82B91868, GetSamplerStateHook<13>);  // D3DDevice_GetSamplerState_MinMipLevel  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(sub_82B918E0, GetSamplerStateHook<14>);  // D3DDevice_GetSamplerState_TrilinearThreshold  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(sub_82B916F0, GetSamplerStateHook<15>);  // D3DDevice_GetSamplerState_AnisotropyBias  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(sub_82B91938, GetSamplerStateHook<16>);  // D3DDevice_GetSamplerState_HGradientExpBias  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(sub_82B91990, GetSamplerStateHook<17>);  // D3DDevice_GetSamplerState_VGradientExpBias  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(sub_82B919E8, GetSamplerStateHook<18>);  // D3DDevice_GetSamplerState_WhiteBorderColorW  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(sub_82B91A48, GetSamplerStateHook<19>);  // D3DDevice_GetSamplerState_PointBorderEnable  // fable2-nx: fable2-nx's table
