/**
 * @file    gpu/d3d/hooks/draw.cpp
 * @brief   Draw, clear and resolve entry points, and the shader setters.
 *
 * The draws replace N&B's D3D entirely: the originals would flush the device's
 * dirty state into GPU packets, including binding shaders by reading their
 * microcode, which renderer-owned shader objects do not carry. Clear, Resolve
 * and tiling queue their host work and do the device work of N&B's D3D
 * natively (d3d_native.h): dirty masks, the tiling state, fences on the
 * destination.
 *
 * The host work runs on the render thread (queued.h); a device recording a
 * command buffer records its draws, clears and resolves (command_buffers.h)
 * instead. Neither takes State().mutex here.
 */
#include <algorithm>
#include <bit>
#include <cmath>
#include <cstring>
#include <mutex>
#include <new>  // port 1639
#include <unordered_map>
#include <vector>

#include <rex/cvar.h>
#include <rex/latched_switch.h>  // port 1178
#include <rex/hook.h>

#include "renut_engine/gpu/banjo_renut_select.h"
#include <rex/types.h>

#include "renut_engine/gpu/guest/command_buffers.h"
#include "renut_engine/gpu/d3d/d3d.h"
#include "renut_engine/gpu/d3d/d3d_native.h"
#include "renut_engine/gpu/d3d/d3d_native_setters.h"  // port 1409: RENUT_QUICK_HOOK
#include "renut_engine/gpu/d3d/code_ahead.h"  // port 1720
#include "renut_engine/gpu/render/draw.h"
#include "renut_engine/gpu/guest/guest_memory.h"
#include "renut_engine/gpu/guest/guest_records.h"
#include "renut_engine/gpu/guest/resources.h"  // port 1183: OwnDeclarationNow
#include "renut_engine/gpu/log.h"
#include "renut_engine/gpu/backend/cold_start.h"  // port 1889
#include "renut_engine/gpu/backend/queued.h"
#include "renut_engine/gpu/backend/render_thread.h"
#include "renut_engine/gpu/render/cpu_read_watch.h"  // port 2453
#include "renut_engine/gpu/render/surfaces.h"
#include "renut_engine/gpu/render/textures.h"  // port 618: NoteResolvedTextureVa
#include "renut_engine/gpu/shaders/shader_cache.h"
#include "renut_engine/gpu/render/tile_rules.h"  // port 2273
#include "renut_engine/gpu/backend/video.h"
#include "profiler/profiler.h"  // katamari-nx: the frame boundary at Present
#include "profiler/switch_stall_watch.h"  // port 2182
#include "renut_engine/gpu/d3d/menu_pause.h"  // port 2182
#include "plume_deko3d_scene_twins_rules.h"  // fable2-nx (2027-01-01)
#if defined(PLUME_DEKO3D)
#include "plume_deko3d.h"
#endif
#include <atomic>
extern std::atomic<uint64_t> g_banjo_game_frames;  // katamari_keys.cpp: frames presented
#include <chrono>
#include <thread>
#include <rex/cvar.h>

// deadpool-nx (2026-11-17, its checkpoint 8c90b5ca): D3DDevice_DrawIndexedVerticesUP below.
// Port 441 (Theft4-NX's R3: one inline draw's vertices fit in 1 MiB in GTA IV, whose guest physical memory is short).
REXCVAR_DEFINE_INT32(renut_vertices_scratch_mb, 4, "Renut",
                     "The guest scratch Begin*Vertices hands out, per device, in MiB: 1 to 16 (a draw larger than it is "
                     "refused, as before at 4). A port short of guest physical memory can take 1. 4: as before")
    .range(1, 16)
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);
// Port 2273 (devilmc-nx, jetstrike94, 2026-12-30): TileLocalResolveRect below.
REXCVAR_DEFINE_BOOL(renut_tile_local_resolves, true, "Renut",
                    "Predicated tiling: a resolve of one tile through a target other than those BeginTiling saw takes its "
                    "source rect from the tile's origin, as D3D's does (exact). false: from the screen's, as before (the second "
                    "tile's lines were read from the first tile). Read at start")
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);
REXCVAR_DEFINE_BOOL(deadpool_up_min_vertex, true, "Banjo/Enhancements",
                    "deadpool-nx (exact for legal indices): DrawIndexedVerticesUP copies the NumVertices vertices from "
                    "MinVertexIndex on (the base vertex -MinVertexIndex), not MinVertexIndex + NumVertices from vertex 0, "
                    "and a draw with no vertex or no index is not queued. false: as before")
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);

REXCVAR_DEFINE_BOOL(renut_diag_cpu_reads, false, "Renut/Diagnostics",
                    "PC only, for porting: logs which resolves the game's CPU reads or writes in guest memory ([cpu-read]: size, format, address, "
                    "the code's place in the program), at most 8 lines a size and format. The renderer keeps a resolve on the host, so such a "
                    "game reads old bytes (a white or black scene from an auto exposure, noise in a save's picture): the lines say what to give "
                    "sasrt_renut_resolve_readback, nier_resolve_level_readback or renut_resolve_lock_by_memory. The memory is closed until its "
                    "first access: slow, and a file read straight into it fails. From fc4-nx (port 2453)")
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);

REXCVAR_DEFINE_BOOL(fable2_scene_depth_first, true, "Fable2/GPU",
                    "The scene's depth is drawn before the screen's shadow mask is made from it, as on the console: the shadows fit what moves. The "
                    "opaque things that read the mask are drawn twice, first without colours. false: the mask is made from the last frame's depth (a "
                    "ghost beside whatever moves)")
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);
REXCVAR_DEFINE_BOOL(fable2_scene_twins, false, "Fable2/GPU",
                    "With fable2_scene_depth_first on deko3d: the GPU counts the samples of each thing that is drawn for its depth, and leaves its draw for "
                    "the picture out where none passed (it is behind something, or outside the view). The same pixels. Off until the console has timed it. In-run A/B 100101")
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);
REXCVAR_DEFINE_BOOL(fable2_scene_twins_check, false, "Fable2/Debug",
                    "A test of fable2_scene_twins (slower): no draw is left out; the GPU counts each one's samples too, and the log says how many showed "
                    "something although their depth's draw had not (0 is right). The constants that the vertex shaders read are compared as well")
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);

using namespace renut::gpu;

// Port 2182 (naughty-bear-nx, 2026-12-20): see menu_pause.h and D3DDevice_Present_hook. Off: a row of the menu shows its effect in the running
// game (menu_apply_at_once), which this would hold back until the menu closes, and a game online cannot wait.
REXCVAR_DEFINE_BOOL(renut_menu_pauses_game, false, "Renut",
                    "The game waits between two frames while the port's menu is open (the last picture stays, the menu "
                    "over it; the game's sounds go on, and what a row changes shows when the menu closes). A game whose "
                    "own clock runs on takes one long step after it, as after a load. false: the game runs on behind it")
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);
namespace blur {
extern std::atomic<bool> g_renut_game_menu_open;  // game_menu.cpp
}

// A float argument also takes the GPR (or stack) slot of its position, which
// the marshaling does not skip: the u32 after each double in the hooks'
// parameters stands in for it.

namespace {

constexpr u32 kE_OUTOFMEMORY = 0x8007000Eu;
// D3DVIEWPORT9 {0, 0, 0xFFFF, 0xFFFF, 0.0, 1.0} in N&B's data (unk_82001744):
// the whole surface.
constexpr u32 kFullViewport = 0x82001AA8;  // fable2-nx (N&B TU3->Fable 2): 0x82001744->0x82001AA8
// D3DRS_HIZWRITEENABLE's index in the render state table.
constexpr u32 kRenderStateHiZWriteEnable = 97;

// Guest memory Begin*Vertices hands out; the game writes one draw's vertices
// into it before its next D3D call. One per device, as devices record on
// different threads.
// Port 441 (2026-11-30; Theft4-NX's R3, renut_vertices_scratch_mb): 4 MiB by default, as before; read once.
std::atomic<u32> g_vertices_scratch_size{0};  // port 455: as RingSinkSize (every BeginVertices reads it)
u32 VerticesScratchSize() {
  u32 size = g_vertices_scratch_size.load(std::memory_order_relaxed);
  if (!size) [[unlikely]] {
    size = u32(std::clamp(int(REXCVAR_GET(renut_vertices_scratch_mb)), 1, 16)) << 20;
    g_vertices_scratch_size.store(size, std::memory_order_relaxed);
  }
  return size;
}
std::mutex g_vertices_scratch_mutex;  // devices call from their own threads
std::unordered_map<u32, u32> g_vertices_scratch;

// Port 1419: the device last given its scratch here, and that scratch, in one word (read and written whole). A device's
// scratch never changes, so whoever reads it reads the truth: the thread's own answers (a call for the thread's block on the
// Switch) are only for a second device.
std::atomic<uint64_t> g_vertices_scratch_last{0};
[[gnu::noinline]] u32 VerticesScratchOther(u32 device);
[[gnu::always_inline]] inline u32 VerticesScratch(u32 device) {
  const uint64_t last = g_vertices_scratch_last.load(std::memory_order_relaxed);
  if (u32(last >> 32) == device && last) [[likely]]
    return u32(last);
  return VerticesScratchOther(device);
}
u32 VerticesScratchOther(u32 device) {
  // blur-nx (2026-11-17, the 24-hour run): a device's scratch never changes once made (the map is never erased), so
  // the thread's last answers are kept and a Begin*Vertices draw takes the lock only for a device new to its thread.
  thread_local u32 t_device[4], t_scratch[4];
  const u32 slot = (device * 2654435761u) >> 30;
  if (t_device[slot] == device && t_scratch[slot])
    return t_scratch[slot];
  std::lock_guard lock(g_vertices_scratch_mutex);
  u32 &scratch = g_vertices_scratch[device];
  if (!scratch)
    scratch = records::AllocPhysicalBlock(VerticesScratchSize());
  t_device[slot] = device;
  t_scratch[slot] = scratch;
  if (scratch)
    g_vertices_scratch_last.store((uint64_t(device) << 32) | scratch, std::memory_order_relaxed);
  return scratch;
}

// Port 1765: 'device' is in a step without its picture (backend/render_thread.h UnseenDevice): what it would draw is left out, what it
// records into a command buffer is not.
bool Active(u32 device) {
  if (render_thread::UnseenDevice() == device && device && !IsRecordingCommandBuffer(device)) [[unlikely]]
    return false;
  auto &s = State();
  // pgr4-nx (2026-12-10, the game thread's host code): relaxed, was acquire (at every draw hook; an acquire load holds
  // every later load back until it completes): the flag only decides whether the draw is queued, and nothing read after
  // it depends on the store that set it.
  return s.host_ready && !s.shutting_down.load(std::memory_order_relaxed);
}

void StoreU32(u32 va, u32 value) {
  if (auto *p = GuestPtr<be_u32>(va))
    *p = value;
}

u32 LoadU32(u32 va) {
  const auto *p = GuestPtr<const be_u32>(va);
  return p ? u32(*p) : 0;
}

bool ReadRect(u32 va, ClearRect &rect) {
  const auto *p = GuestPtr<const be_u32>(va);
  if (!p)
    return false;
  rect = {i32(u32(p[0])), i32(u32(p[1])), i32(u32(p[2])), i32(u32(p[3]))};
  return true;
}

bool ReadVector4(u32 va, float out[4]) {
  const auto *p = GuestPtr<const be_u32>(va);
  if (!p)
    return false;
  for (int i = 0; i < 4; ++i) {
    const u32 bits = p[i];
    std::memcpy(&out[i], &bits, 4);
  }
  return true;
}

// Port 1183 (mf2_nx; own_declaration_rule.h): a draw about to be queued or recorded takes the game's own vertex
// declaration as it is now.
[[gnu::always_inline]] inline void TakeOwnDeclaration(u32 device, DrawCall &call) {
  if (g_own_declarations_seen.load(std::memory_order_relaxed)) [[unlikely]]
    call.own_declaration = OwnDeclarationNow(device);
  if (g_own_shaders_seen.load(std::memory_order_relaxed)) [[unlikely]]  // port 2322
    TakeOwnShaders(device);
}

// Port 2474 (renut_occlusion_box_history): a draw with vertices of its own inside an occlusion query whose boxes are kept.
[[gnu::always_inline]] inline void NoteOcclusionUp(u32 device, const DrawCall &call) {
  if (native::OcclusionBoxesOpen(device)) [[unlikely]]
    native::NoteOcclusionDraw(device, call, false);
}

// fable2-nx (2026-12-31, fable2_scene_depth_first): Fable II draws its scene between BeginTiling and EndTiling with a one-pass Z pass (flags 6):
// the console runs the list of the opaque things twice, first for their depth (predication bits 0x55555555), which is copied into a texture
// at that pass's end (sub_82A6CAD8: predication 1), then for the picture (0xAAAAAAAA), whose first part is the screen's shadow mask, made from
// that depth (sub_821CCF58: predication 2). Run once in the order it is recorded, the mask is made before the depth: from the last frame's, and
// a shadow's outline stays behind whatever moves. So the mask's function has the list of the opaque things drawn for its depth first, then
// the game's own copy of the depth made (sub_821CCF58's hook below), and the game's call of the list draws the picture. What does not read the
// mask (texture 8) is drawn whole the first time and left out the second: the ground, and the far trees, small pictures of them made at the
// frame's start, which the game's list gives only once. In the first the others draw no colour (the renderer leaves their pixel shader out
// where it discards nothing) and lie a hair behind their place, so that the second draws each pixel it drew before.
enum class ScenePass : u8 { kNone, kDepth, kPicture };
ScenePass g_scene_pass = ScenePass::kNone;  // (the thread that draws the scene: only it is inside)
bool g_scene_colours_off = false;           // kDepth: the device has no colour writes and the bias now
float g_scene_bias = 0.0f, g_scene_bias_game = 0.0f;
struct SceneDepthCounts {
  u32 frames = 0, depth_draws = 0, whole_draws = 0, picture_draws = 0, left_out = 0, unknown = 0;
};
SceneDepthCounts g_scene_counts;
// fable2-nx (2027-01-01, fable2_scene_twins; plume_deko3d_scene_twins_rules.h): the things that are drawn twice by their place in the list, which is run
// twice behind one another by this thread, and what tells that it is the same thing. At the first that is not, the rest of the scene is drawn whole.
struct SceneTwins {
  static constexpr u32 kMost = 4096;
  bool on = false, check = false, same = false;
  u32 scene = 0, depth = 0, picture = 0;
  u32 tagged = 0, others = 0, scenes = 0;  // (for the log: the picture's draws with a twin, and without)
  uint64_t was[kMost];
  // The check: each one's constants the first time; pairs compared, those with others, and things that were not the same.
  uint64_t constants[kMost];
  uint64_t compared = 0, differ = 0, strangers = 0;
} g_scene_twins;
uint64_t SceneThing(const native::Device &d, u32 device, u32 kind, u32 start, u32 count, u32 base) {
  const auto mix = [](uint64_t h, uint64_t v) { return (h ^ v) * 0x9E3779B97F4A7C15ull ^ (h >> 29); };
  uint64_t h = mix(mix(uint64_t(kind) << 32 | count, uint64_t(start) << 32 | base), uint64_t(d.W(native::off::IndexBuffer)) << 32 | d.W(native::setters::kPixelShader));
  (void)device;
  return h | 1;
}
// The check: the constants that the draw's vertex shader reads (where the thing stands among them); 0: not known.
uint64_t SceneConstants(const native::Device &d, u32 device) {
  const u32 shader = d.W(native::setters::kVertexShader);
  const ShaderCacheEntry *entry = nullptr;
  if (const ShaderRecord *const record = shader ? ShaderRecordAt(shader, RecordKind::VertexShader) : nullptr)
    entry = record->entry;
  else if (!shader || !InPlaceShaderEntry(shader, RecordKind::VertexShader, &entry))
    entry = nullptr;
  if (!entry)
    return 0;
  const auto *const c = GuestPtr<const u8>(device + 0x780);
  uint64_t h = entry->hash;
  for (u32 k = 0; k < 256; ++k) {
    if (!(entry->floatConstants[k >> 5] >> (k & 31) & 1))
      continue;
    uint64_t v[2];
    std::memcpy(v, c + k * 16, 16);
    h = ((h ^ v[0]) * 0x9E3779B97F4A7C15ull ^ (h >> 29) ^ v[1]) * 0xD6E8FEB86659FD93ull;
  }
  return h | 1;
}
// The draw's number in this pass, and its tag if it has a twin. 'thing' 0: one that is not told apart (no plain draw).
void SceneTwin(bool picture, uint64_t thing, uint64_t constants) {
  SceneTwins &t = g_scene_twins;
  if (!picture) {
    if (t.depth < SceneTwins::kMost) {
      t.constants[t.depth] = constants;
      t.was[t.depth++] = thing;
      if (thing)
        g_scene_tag = plume::Deko3DSceneTwins::Tag(t.scene, false, t.depth);
    } else {
      t.same = false;
    }
    return;
  }
  const u32 n = t.picture++;
  if (t.same && (n >= t.depth || t.was[n] != thing)) [[unlikely]] {
    t.same = false;
    static u32 said = 0;
    if (++t.strangers && said++ < 8)
      RGPU_INFO("[fable2] scene twins: thing {} of {} is another the second time ({:016X}, {:016X})", n + 1, t.depth, n < t.depth ? t.was[n] : 0, thing);
  }
  if (t.check && t.same && constants && t.constants[n]) {
    ++t.compared;
    t.differ += constants != t.constants[n];
  }
  if (t.same && thing) {
    g_scene_tag = plume::Deko3DSceneTwins::Tag(t.scene, true, n + 1);
    ++t.tagged;
  } else {
    ++t.others;
  }
}

void SceneColours(u32 device, bool on) {
  FlushDeferredVertices(device);
  native::Device d = native::DeviceAt(device);
  if (!d)
    return;
  u32 mask = 0;
  for (u32 i = 0; on && i < 4; ++i) {
    if (d.W(native::off::RenderTargets + i * 4))
      mask |= (d.W(native::setters::kColorWriteEnable + i * 4) & 0xF) << (i * 4);
  }
  if ((d.W(native::off::ColorMask) & 0xFFFF) != mask) {
    d.SetW(native::off::ColorMask, native::Insert(d.W(native::off::ColorMask), mask, 0, 16));
    d.Dirty(native::setters::kPendingStates, u64(1) << 37);
  }
  const float bias = d.F(0x2A54);  // RsDepthBias's
  if (!on) {
    if (!g_scene_colours_off || bias != g_scene_bias) {
      g_scene_bias_game = bias;
      const u32 test = (d.W(native::off::DepthControl) >> 4) & 7;
      const float behind = 0x1p-20f;  // two steps of the 24-bit float depth
      g_scene_bias = bias + (test == 4 || test == 6 ? -behind : behind);  // (the scene's far plane is at 0)
      native::setters::RsDepthBias(d, std::bit_cast<u32>(g_scene_bias));
    }
  } else if (g_scene_colours_off && bias == g_scene_bias) {
    native::setters::RsDepthBias(d, std::bit_cast<u32>(g_scene_bias_game));
  }
  g_scene_colours_off = !on;
}
// Before a draw of the scene's opaque things. false: it is not for this pass.
[[gnu::noinline]] bool SceneDrawNow(u32 device, u32 kind, u32 start, u32 count, u32 base) {
  native::Device d = native::DeviceAt(device);
  if (!d)
    return true;
  constexpr u32 kShadowMaskTexture = 8;
  bool reads_mask = false;
  if (const u32 shader = d.W(native::setters::kPixelShader)) {
    const ShaderCacheEntry *entry = nullptr;
    if (const ShaderRecord *const record = ShaderRecordAt(shader, RecordKind::PixelShader))
      entry = record->entry;
    else if (!InPlaceShaderEntry(shader, RecordKind::PixelShader, &entry))  // (Fable II's lie in its own memory)
      entry = nullptr;
    g_scene_counts.unknown += !entry;
    reads_mask = !entry || (entry->textureFetchMask >> kShadowMaskTexture & 1);  // (not known: drawn twice)
  }
  if (g_scene_pass == ScenePass::kPicture) {
    ++(reads_mask ? g_scene_counts.picture_draws : g_scene_counts.left_out);
    if (reads_mask && g_scene_twins.on)
      SceneTwin(true, kind ? SceneThing(d, device, kind, start, count, base) : 0, g_scene_twins.check ? SceneConstants(d, device) : 0);
    return reads_mask;
  }
  ++(reads_mask ? g_scene_counts.depth_draws : g_scene_counts.whole_draws);
  if (!reads_mask) {
    if (g_scene_colours_off)
      SceneColours(device, true);
  } else {
    SceneColours(device, false);  // (each time: the game may have set them since)
    if (g_scene_twins.on)
      SceneTwin(false, kind ? SceneThing(d, device, kind, start, count, base) : 0, g_scene_twins.check ? SceneConstants(d, device) : 0);
  }
  return true;
}
[[gnu::always_inline]] inline bool SceneDraw(u32 device, u32 kind = 0, u32 start = 0, u32 count = 0, u32 base = 0) {
  return g_scene_pass == ScenePass::kNone || SceneDrawNow(device, kind, start, count, base);
}

// void D3DDevice_DrawVertices(D3DDevice*, D3DPRIMITIVETYPE, UINT StartVertex,
//                             UINT VertexCount) [0x821FB880]
// Port 1419: with DrawIndexedVertices below: the usual draw queued from its words (QueuePlainDraw), any other DrawPlainOther's.
void D3DDevice_DrawVertices_hook(u32 device, u32 primitive, u32 start_vertex, u32 vertex_count) {
  if (!SceneDraw(device, primitive | 0x100, start_vertex, vertex_count, 0)) [[unlikely]]
    return;
  QueuePlainDraw(device, primitive, start_vertex, vertex_count, 0, false);
}

// Port 1097 (smwos-nx, Web of Shadows; 2026-12-26; reworked): an index buffer whose header the game builds in per-frame
// scratch memory, with its indices, and writes over before the render thread gets to the draw: the header's address was then
// float data (crashes in the index read). With the key on, a draw made outside a command buffer checks the header and takes
// the indices now, as DrawIndexedVerticesUP does (renut_up_index_cache keeps the copies that come again); a header that is
// no index buffer's drops the draw, one whose byte order or range does not fit is left to the render thread, as before.
// Off by default: every draw's indices copied on the game's thread, for a game that needs none of it.
}  // namespace
// (outside: backend/queued.cpp reads it, port 1419)
REXCVAR_DEFINE_BOOL(renut_index_copy_at_draw, false, "Renut",
                    "DrawIndexedVertices checks its index buffer's header and copies the draw's indices when the game "
                    "makes the call, not when the render thread draws (smwos-nx: a game that reuses both within the "
                    "frame crashed). Off by default: a copy at every indexed draw that other games do not need")
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);
namespace {
// The draw's indices into 'call' as UP ones (their bytes in 'bytes', 0: left as they are); false: drop the draw.
[[gnu::cold, gnu::noinline]] bool TakeIndicesAtDraw(u32 device, DrawCall &call, u32 &bytes) {
  const u32 header = LoadU32(device + d3d::kDeviceOffsetIndexBuffer);
  const auto *ib = header ? GuestPtr<const d3d::IndexBuffer>(header) : nullptr;
  if (!ib || !call.count)
    return true;
  const u32 common = ib->resource.Common, address = ib->Address, size = ib->Size;
  // A physical address, or one of the physical memory's views: 0x20000000-0x7FFFFFFF is neither.
  if ((common & d3d::kCommonTypeMask) != u32(d3d::ResourceType::IndexBuffer) ||
      (address >= 0x20000000u && address < 0x80000000u)) {
    static std::atomic<u32> logged{0};
    if (logged.fetch_add(1, std::memory_order_relaxed) < 8)
      RGPU_WARN("[renut] DrawIndexedVertices with no index buffer at {:08X} (Common {:08X}, address {:08X}, size {:08X}; "
                "{} indices from {}): dropped (renut_index_copy_at_draw)", header, common, address, size, call.count,
                call.start_index);
    return false;
  }
  const bool is32 = (common & d3d::kIndexBufferCommon32Bit) != 0;
  const u32 each = is32 ? 4u : 2u, total = size / each;
  const u8 *base = address < 0x20000000u ? GuestPhysicalPtr<const u8>(address) : GuestPtr<const u8>(address);
  if (!base || d3d::IndexBufferEndian(common) != (is32 ? 2u : 1u) || call.count > total ||
      call.start_index > total - call.count)
    return true;
  call.up_indices = base + size_t(call.start_index) * each;
  call.up_indices_32 = is32;
  call.start_index = 0;
  bytes = call.count * each;
  return true;
}

// void D3DDevice_DrawIndexedVertices(D3DDevice*, D3DPRIMITIVETYPE, INT BaseVertexIndex,
//                                    UINT StartIndex, UINT IndexCount) [0x8263F358]
void D3DDevice_DrawIndexedVertices_hook(u32 device, u32 primitive, u32 base_vertex,
                                        u32 start_index, u32 index_count) {
  if (!SceneDraw(device, primitive | 0x200, start_index, index_count, base_vertex)) [[unlikely]]
    return;
  QueuePlainDraw(device, primitive, start_index, index_count, base_vertex, true);
}

// void D3DDevice_DrawIndexedTessellatedVertices(D3DDevice*, D3DTESSPRIMITIVETYPE,
//     INT BaseVertexIndex, UINT StartIndex, UINT IndexCount) [0x821FF958]
// Replaced like the other draws: the original's state flush binds the shader
// from its microcode, and bugchecks (0xF5) on a tessellation shader without
// the tessellation state the original SetVertexShader keeps. The draw is
// tessellated on the host (DrawCall::tessellation).
void D3DDevice_DrawIndexedTessellatedVertices_hook(u32 device, u32 primitive, u32 base_vertex,
                                                   u32 start_index, u32 index_count) {
  if (!Active(device))
    return;
  if (!SceneDraw(device)) [[unlikely]]
    return;
  DrawCall call;
  call.primitive = primitive;
  call.tessellation = true;
  call.indexed = true;
  call.base_vertex = i32(base_vertex);
  call.start_index = start_index;
  call.count = index_count;
  TakeOwnDeclaration(device, call);
  if (IsRecordingCommandBuffer(device))
    RecordDraw(device, call, 0, 0);
  else
    QueueDraw(device, call, 0, 0);
}

// Port 2179 (2026-12-30): the base's D3DDevice_DrawTessellatedVertices hook, for Katamari's sub_824DA548 (its count: the vertices). fable2-nx
// (sync 76053388): Fable 2's own below, bound at its sub_8221C9C8, whose last argument is the patch count; the base's left out (one
// definition of the name).

// fable2-nx (2026-11-15): void D3DDevice_DrawTessellatedVertices(D3DDevice*, D3DTESSPRIMITIVETYPE, UINT StartVertex,
// UINT PatchCount) [Fable 2: sub_8221C9C8]: the non-indexed form. Its body writes VGT_INDX_OFFSET = StartVertex and
// DRAW_INDX with auto-generated indices (initiator 0x192: quad patches, source select 2), PatchCount in its top half;
// for the renderer the same draw as the indexed one's, the patches counted from StartVertex.
void D3DDevice_DrawTessellatedVertices_hook(u32 device, u32 primitive, u32 start_vertex, u32 patch_count) {
  if (!Active(device))
    return;
  if (!SceneDraw(device)) [[unlikely]]
    return;
  DrawCall call;
  call.primitive = primitive;
  call.tessellation = true;
  call.indexed = false;
  call.base_vertex = i32(start_vertex);
  call.count = patch_count;
  if (IsRecordingCommandBuffer(device))
    RecordDraw(device, call, 0, 0);
  else
    QueueDraw(device, call, 0, 0);
}

// Port 2327 (LP3-nx, ramonDias07, 2026-12-30: its console froze at an explosion whose draw had sizes of no real use): the vertices and indices a
// draw brings along are copied for the render thread, and their count times their stride was taken as 32 bits. More than 32 MB of either
// (the console's own ring for them has a few), or a stride no stream has, is no draw: left out and told.
[[gnu::cold, gnu::noinline]] void SayNoSuchUpDraw(u32 primitive, u32 vertices, u32 stride, u32 indices) {
  static std::atomic<u32> logged{0};
  if (logged.fetch_add(1, std::memory_order_relaxed) < 8)
    RGPU_WARN("[renut] a draw from memory left out: primitive {}, {} vertices of {} bytes, {} indices", primitive, vertices, stride, indices);
}
constexpr bool UpDrawFits(u64 vertices, u32 stride, u32 indices, u32 index_bytes) {
  constexpr u64 kMost = 32u << 20;
  return stride <= 1024u && vertices * stride <= kMost && u64(indices) * index_bytes <= kMost;
}

// void D3DDevice_DrawVerticesUP(D3DDevice*, D3DPRIMITIVETYPE, UINT VertexCount,
//                               const void *pVertexStreamZeroData, UINT Stride) [0x821FD698]
void D3DDevice_DrawVerticesUP_hook(u32 device, u32 primitive, u32 vertex_count, u32 data,
                                   u32 stride) {
  if (!Active(device) || !data)
    return;
  if (!SceneDraw(device)) [[unlikely]]
    return;
  if (!UpDrawFits(vertex_count, stride, 0, 0)) [[unlikely]]
    return SayNoSuchUpDraw(primitive, vertex_count, stride, 0);  // port 2327
  DrawCall call;
  call.primitive = primitive;
  call.count = vertex_count;
  call.up_vertices = GuestPtr<const u8>(data);
  call.up_stride = stride;
  call.up_vertex_count = vertex_count;
  TakeOwnDeclaration(device, call);
  NoteOcclusionUp(device, call);
  if (IsRecordingCommandBuffer(device))
    RecordDraw(device, call, vertex_count * stride, 0);
  else
    QueueDraw(device, call, vertex_count * stride, 0);
}

// void D3DDevice_DrawIndexedVerticesUP(D3DDevice*, D3DPRIMITIVETYPE, UINT MinVertexIndex,
//     UINT NumVertices, UINT IndexCount, const void *pIndexData, D3DFORMAT IndexDataFormat,
//     const void *pVertexStreamZeroData, UINT VertexStreamZeroStride) [0x8263F2B8]
void D3DDevice_DrawIndexedVerticesUP_hook(u32 device, u32 primitive, u32 min_vertex,
                                          u32 num_vertices, u32 index_count, u32 index_data,
                                          u32 index_format, u32 vertex_data, u32 stride) {
  if (!Active(device) || !index_data || !vertex_data)
    return;
  if (!SceneDraw(device)) [[unlikely]]
    return;
  // deadpool-nx (deadpool_up_min_vertex): the vertices the indices can name only (D3D: MinVertexIndex <= every index <
  // MinVertexIndex + NumVertices); BindStreams reads from base vertex + the lowest index, the same vertex as before.
  static std::atomic<int8_t> up_min_vertex_slot{0};  // port 1178
  const bool up_min_vertex =
      ::rex::LatchedFlag(up_min_vertex_slot, [] { return bool(REXCVAR_GET(deadpool_up_min_vertex)); });
  if (up_min_vertex && (!num_vertices || !index_count))
    return;
  if (!UpDrawFits(up_min_vertex ? num_vertices : u64(min_vertex) + num_vertices, stride, index_count, (index_format & 4) != 0 ? 4 : 2)) [[unlikely]]
    return SayNoSuchUpDraw(primitive, num_vertices, stride, index_count);  // port 2327
  DrawCall call;
  call.primitive = primitive;
  call.indexed = true;
  if (up_min_vertex)
    call.base_vertex = -i32(min_vertex);
  call.count = index_count;
  call.up_indices = GuestPtr<const u8>(index_data);
  call.up_indices_32 = (index_format & 4) != 0;  // D3DFMT_INDEX32
  call.up_vertices = GuestPtr<const u8>(up_min_vertex ? vertex_data + min_vertex * stride : vertex_data);
  call.up_stride = stride;
  call.up_vertex_count = up_min_vertex ? num_vertices : min_vertex + num_vertices;
  const u32 vertex_bytes = call.up_vertex_count * stride;
  const u32 index_bytes = index_count * (call.up_indices_32 ? 4 : 2);
  TakeOwnDeclaration(device, call);
  NoteOcclusionUp(device, call);
  if (IsRecordingCommandBuffer(device))
    RecordDraw(device, call, vertex_bytes, index_bytes);
  else
    QueueDraw(device, call, vertex_bytes, index_bytes);
}

// void *D3DDevice_BeginVertices(D3DDevice*, D3DPRIMITIVETYPE, UINT VertexCount,
//                               UINT VertexStreamZeroStride) [0x821FBD30]
// Callers write the vertices, then end inline by restoring m_pRing from the
// device, so the draw's state is captured now and its vertices copied at the
// device's next hook (FlushDeferredVertices).
// Port 1636 (host code round 2, 2026-12-27): the usual one goes from its words (backend/queued.h QueueBeginUsual), any other here.
[[gnu::noinline]] u32 BeginVerticesOther(u32 device, u32 primitive, u32 vertex_count, u32 stride) {
  const u64 size = u64(vertex_count) * stride;
  if (!size || size > VerticesScratchSize())
    return 0;
  const u32 bytes = u32(size);
  // The inline end: m_pRing = [device + kDeviceOffsetVerticesRingEnd].
  StoreU32(device + d3d::kDeviceOffsetVerticesRingEnd,
           LoadU32(device + u32(offsetof(d3d::Device, m_pRing))));

  const u32 scratch = VerticesScratch(device);
  if (!scratch)
    return 0;
  DrawCall call;
  call.primitive = primitive;
  call.count = vertex_count;
  call.up_vertices = GuestPtr<const u8>(scratch);
  call.up_stride = stride;
  call.up_vertex_count = vertex_count;
  TakeOwnDeclaration(device, call);
  // Either way the device's previous Begin*Vertices data leaves the scratch
  // before the game writes this draw's over it.
  if (IsRecordingCommandBuffer(device))
    RecordDeferredDraw(device, call, call.up_vertices, bytes);
  else if (Active(device)) {
    if (native::OcclusionBoxesOpen(device)) [[unlikely]] {  // port 2474 (the kept way and a joined draw would not be seen)
      FlushDeferredVertices(device);
      native::NoteOcclusionDraw(device, call, true);
      QueueDeferredDraw(device, call, call.up_vertices, bytes);
      PlainDrawsWhileRecording(device, true);
      return scratch;
    }
    if (!g_own_declarations_seen.load(std::memory_order_relaxed))
      KeepBeginWay(device, scratch, VerticesScratchSize());  // (for its next ones)
    if (const u32 at = JoinImmediateRun(device, call, bytes, VerticesScratchSize()))  // port 1760: behind the waiting draw's
      return scratch + at;
    QueueDeferredDraw(device, call, call.up_vertices, bytes);
  } else
    FlushDeferredVertices(device);
  return scratch;
}
u32 D3DDevice_BeginVertices_hook(u32 device, u32 primitive, u32 vertex_count, u32 stride) {
  SceneDraw(device);
  if (const u32 scratch = QueueBeginUsual(device, primitive, vertex_count, stride)) [[likely]]
    return scratch;
  return BeginVerticesOther(device, primitive, vertex_count, stride);
}

}  // namespace

// Port 1419: DrawVertices and DrawIndexedVertices that are not the usual draw (queued.h): the hooks' own steps.
void renut::gpu::DrawPlainOther(u32 device, u32 primitive, u32 start, u32 count, u32 base_vertex, bool indexed) {
  if (!Active(device))
    return;
  DrawCall call;
  call.primitive = primitive;
  call.indexed = indexed;
  call.base_vertex = i32(base_vertex);
  (indexed ? call.start_index : call.start_vertex) = start;
  call.count = count;
  TakeOwnDeclaration(device, call);
  if (IsRecordingCommandBuffer(device)) {
    RecordDraw(device, call, 0, 0);
    return;
  }
  u32 index_bytes = 0;
  static std::atomic<int8_t> copy_at_draw{0};  // port 1097 (its key; port 1419: latched without a guard)
  if (indexed && ::rex::LatchedFlag(copy_at_draw, [] { return bool(REXCVAR_GET(renut_index_copy_at_draw)); }) &&
      !TakeIndicesAtDraw(device, call, index_bytes)) [[unlikely]]
    return;
  const bool boxes = native::OcclusionBoxesOpen(device);  // port 2474
  if (boxes) [[unlikely]]
    native::NoteOcclusionDraw(device, call, false);
  QueueDraw(device, call, 0, index_bytes);
  if (boxes) [[unlikely]]
    PlainDrawsWhileRecording(device, true);  // (the draw may have opened the short ways again)
}

namespace {

// fable2-nx (2026-11-09, the [renut-census] and [drawlog] runs): HRESULT D3DDevice_BeginIndexedVertices(D3DDevice*,
//     D3DPRIMITIVETYPE, INT BaseVertexIndex, UINT NumVertices, UINT IndexCount, D3DFORMAT IndexDataFormat,
//     UINT VertexStreamZeroStride, void **ppIndexData, void **ppVertexData) [Fable: ProcessAndProcessAndProcess576_82217EE8,
// the hook map's 0.51 candidate for RunCommandBuffer; N&B never calls it, so reNut had no hook]. Fable's main draw path:
// up to 3,000 a frame, every one lost (they went into the ring, which reNut never reads) and the screen black but for
// the post-process passes. As BeginVertices: the game writes the vertices and indices into memory this hands out, then
// ends inline (m_pRing restored from the device), so the draw's state is captured now and its data copied at the
// device's next hook. One scratch: the vertices, then the indices 16-byte aligned. ppVertexData is the ninth argument
// (the caller's stack, r1 + 0x54).
u32 BeginIndexedVertices(u32 device, u32 primitive, i32 base_vertex, u32 vertex_count, u32 index_count,
                         u32 index_format, u32 stride, u32 &index_data_va) {
  const bool index32 = (index_format & 4) != 0;  // D3DFMT_INDEX32 (the original's rlwinm. r22,r8,0,29,29)
  const u64 vertex_bytes = u64(vertex_count) * stride;
  const u64 index_offset = (vertex_bytes + 15) & ~u64(15);
  const u64 index_bytes = u64(index_count) * (index32 ? 4 : 2);
  if (!vertex_bytes || !index_bytes || index_offset + index_bytes > VerticesScratchSize())
    return 0;
  StoreU32(device + d3d::kDeviceOffsetVerticesRingEnd,
           LoadU32(device + u32(offsetof(d3d::Device, m_pRing))));
  const u32 scratch = VerticesScratch(device);
  if (!scratch)
    return 0;
  index_data_va = scratch + u32(index_offset);
  DrawCall call;
  call.primitive = primitive;
  call.indexed = true;
  call.base_vertex = base_vertex;
  call.count = index_count;
  call.up_vertices = GuestPtr<const u8>(scratch);
  call.up_stride = stride;
  call.up_vertex_count = vertex_count;
  call.up_indices = GuestPtr<const u8>(index_data_va);
  call.up_indices_32 = index32;
  if (IsRecordingCommandBuffer(device))
    FlushDeferredVertices(device);  // Fable records no command buffers (nothing stores device+13516)
  else if (Active(device))
    QueueDeferredDraw(device, call, call.up_vertices, u32(vertex_bytes), call.up_indices, u32(index_bytes));
  else
    FlushDeferredVertices(device);
  return scratch;
}


// A clear: the renderer's, recorded or queued, then N&B's device work.
// whole_target: BeginTiling's, of one tile's worth of EDRAM, which on the
// host is the whole tiled target.
void Clear(u32 device, u32 flags, const ClearRect *rect, const float color[4], float z,
           u32 stencil, bool whole_target) {
  const ClearRect *host_rect = whole_target ? nullptr : rect;
  if (IsRecordingCommandBuffer(device))
    RecordClear(device, flags, host_rect, color, z, stencil);
  else if (Active(device))
    QueueClear(device, flags, host_rect, color, z, stencil);
  const native::Rect native_rect = rect ? native::Rect{rect->x1, rect->y1, rect->x2, rect->y2}
                                        : native::Rect{};
  native::Clear(native::DeviceAt(device), flags, rect ? &native_rect : nullptr);
}

// Port 2453 (fc4-nx, Steammaker212, 2026-12-30; render/cpu_read_watch.h): the memory the resolve is for, watched, and the hits so far told.
[[gnu::cold, gnu::noinline]] static void WatchResolveForCpuReads(u32 texture_va) {
  static std::mutex mutex;
  std::lock_guard lock(mutex);
  static std::unordered_map<uint64_t, u32> told;  // by size and format
  cpu_read_watch::Hit hits[64];
  for (size_t n = cpu_read_watch::Take(hits, std::size(hits)), i = 0; i < n; ++i) {
    const cpu_read_watch::Hit &h = hits[i];
    const cpu_read_watch::Destination &d = h.destination;
    if (h.offset >= d.bytes || told[uint64_t(d.width) << 40 | uint64_t(d.height) << 16 | d.format]++ >= 8)
      continue;
    RGPU_INFO("[cpu-read] the CPU {} byte {} of the {}x{} resolve (format {}) at {:08X}: the program's code at +{:X}, thread {} "
              "(renut_diag_cpu_reads)", h.write ? "writes" : "reads", h.offset, d.width, d.height, d.format, d.address, h.code, h.thread);
  }
  const auto *header = texture_va ? GuestPtr<const d3d::BaseTexture>(texture_va) : nullptr;
  if (!header)
    return;
  const TextureFetch fetch = TextureFetch::FromHeader(header->Format);
  u32 width = 0, height = 0, depth = 0, base_bytes = 0, mip_bytes = 0;
  if (!fetch.IsTexture() || !fetch.BasePage())
    return;
  fetch.Size(width, height, depth);
  GetTextureDataSizes(fetch, base_bytes, mip_bytes);
  const u32 address = fetch.BasePage() << 12 & 0x1FFFFFFF;
  const cpu_read_watch::Destination d{address, uint16_t(width), uint16_t(height), u32(fetch.Format()),
                                      std::min({base_bytes, 0x100000u, 0x20000000u - address})};
  const auto counted = told.find(uint64_t(d.width) << 40 | uint64_t(d.height) << 16 | d.format);
  if (counted != told.end() && counted->second >= 8)
    return;
  // (The last view begins 4 KB into physical memory and ends before the devices' registers: rex::memory::Memory::GetPhysicalAddress.)
  const bool last = address >= 0x1000 && uint64_t(address) + d.bytes <= 0x1FD00000u;
  uint8_t *const views[] = {GuestPtr<u8>(0xA0000000u + address), GuestPtr<u8>(0xC0000000u + address),
                            last ? GuestPtr<u8>(0xE0000000u + address - 0x1000u) : nullptr};
  cpu_read_watch::Watch(d, views, std::size(views));
}

// A resolve: the renderer's copy (and clear), then N&B's device work.
void Resolve(u32 device, u32 flags, const ClearRect *rect, u32 dest_texture, i32 dest_x,
             i32 dest_y, u32 dest_level, u32 dest_slice, u32 color_va, float clear_z,
             u32 clear_stencil, u32 parameters) {
  float color[4] = {0, 0, 0, 0};
  const bool has_color = color_va && ReadVector4(color_va, color);
  // Port 618 (f3-nx v1.0.1, f3_resolve_lock_readback): the destination noted here, on the game's thread, when the resolve
  // is issued: the render thread's note comes after the work queued before it, so a lock right after the resolve found
  // the texture not noted yet (three saves of four in F3NX's logs). Nothing while the key is off.
  if (dest_texture && dest_level == 0 && dest_slice == 0)
    NoteResolvedTextureVa(dest_texture);
  static const bool cpu_reads = REXCVAR_GET(renut_diag_cpu_reads);  // port 2453
  if (cpu_reads) [[unlikely]]
    WatchResolveForCpuReads(dest_texture);
  if (IsRecordingCommandBuffer(device)) {
    RecordResolve(device, flags, rect, dest_texture, dest_x, dest_y, dest_level, dest_slice,
                  has_color ? color : nullptr, clear_z, clear_stencil);
  } else if (Active(device)) {
    QueueResolve(device, flags, rect, dest_texture, dest_x, dest_y, dest_level, dest_slice,
                 has_color ? color : nullptr, clear_z, clear_stencil);
  }
  native::Resolve(native::DeviceAt(device), flags, dest_texture, clear_z, clear_stencil,
                  parameters);
}

// void D3DDevice_ClearF(D3DDevice*, DWORD Flags, const D3DRECT *pRect,
//                       const D3DVECTOR4 *pColor, float Z, DWORD Stencil) [0x8224F110]
// Z takes r7's slot, so Stencil arrives in r8.
void D3DDevice_ClearF_hook(u32 device, u32 flags, u32 rect_va, u32 color_va, double z,
                           u32 /*z_slot*/, u32 stencil) {
  ClearRect rect;
  const bool has_rect = rect_va && ReadRect(rect_va, rect);
  float color[4] = {0, 0, 0, 0};  // unk_82001160 without one
  if (color_va)
    ReadVector4(color_va, color);
  Clear(device, flags, has_rect ? &rect : nullptr, color, float(z), stencil, false);
}

// void D3DDevice_Clear(D3DDevice*, DWORD Count, const D3DRECT *pRects, DWORD Flags,
//     D3DCOLOR Color, float Z, DWORD Stencil) [0x8224F238]: ClearF with the
// color as a vector (XMLoadColor: each byte as 1 + b / 2^23, scaled by
// 2^23 / 255 and offset), per rect. Z takes r8's slot.
void D3DDevice_Clear_hook(u32 device, u32 count, u32 rects_va, u32 flags, u32 color_argb,
                          double z, u32 /*z_slot*/, u32 stencil) {
  const float scale = std::bit_cast<float>(0x47008081u);  // aG, unk_82001150
  auto channel = [scale](u32 byte) {
    return std::fmaf(std::bit_cast<float>(0x3F800000u | (byte & 0xFF)), scale, -scale);
  };
  const float color[4] = {channel(color_argb >> 16), channel(color_argb >> 8),
                          channel(color_argb), channel(color_argb >> 24)};
  if (!rects_va) {
    Clear(device, flags, nullptr, color, float(z), stencil, false);
    return;
  }
  for (u32 i = 0; i < count; ++i) {
    ClearRect rect;
    if (ReadRect(rects_va + i * 16, rect))
      Clear(device, flags, &rect, color, float(z), stencil, false);
  }
}

// Port 2273 (devilmc-nx, jetstrike94, 2026-12-30): a rect in one tile's own coordinates moved to that tile's place in our target
// (tile_rules.h TileOfLocalResolve). Devil May Cry 4 resolves so: a view of its own over the target at EDRAM base 0, then per tile
// SetPredication(3 << 2i) and Resolve(the tile's rect less its origin, at the tile's place in the texture). Without it the lines from the
// second tile down came from the first one (dark there; the peer's picture).
[[gnu::noinline]] static void TileLocalResolveRect(native::Device d, ClearRect &rect) {
  static const bool on = REXCVAR_GET(renut_tile_local_resolves);
  if (!on)
    return;
  const i32 tile = TileOfLocalResolve(true, native::TilingBoundSurfaces(d), d.W(native::off::TilePredication), d.W(native::off::TileCount));
  if (tile < 0)
    return;
  const i32 x = i32(d.W(native::off::TileOrigins + u32(tile) * 8)), y = i32(d.W(native::off::TileOrigins + u32(tile) * 8 + 4));
  if (x < 0 || y < 0 || x > 8192 || y > 8192 || rect.x2 > 8192 || rect.y2 > 8192)  // (no tile lies there, no target is that large)
    return;
  static std::atomic<bool> said{false};
  if ((x || y) && !said.exchange(true, std::memory_order_relaxed))
    RGPU_INFO("[renut] a resolve of tile {} in the tile's own coordinates ({},{} to {},{}): taken from {},{} on "
              "(renut_tile_local_resolves)", tile, rect.x1, rect.y1, rect.x2, rect.y2, x, y);
  rect.x1 += x, rect.x2 += x;
  rect.y1 += y, rect.y2 += y;
}

// void D3DDevice_Resolve(D3DDevice*, DWORD Flags, const D3DRECT *pSourceRect,
//     D3DBaseTexture *pDestTexture, const D3DPOINT *pDestPoint, UINT DestLevel,
//     UINT DestSliceOrFace, const D3DVECTOR4 *pClearColor, float ClearZ,
//     DWORD ClearStencil, const D3DRESOLVE_PARAMETERS *pParameters) [0x821FC7A0]
// ClearZ is in f1 and takes the first stack slot; ClearStencil and pParameters
// are in the two after it.
void D3DDevice_Resolve_hook(u32 device, u32 flags, u32 rect_va, u32 dest_texture, u32 point_va,
                            u32 dest_level, u32 dest_slice, u32 color_va, double clear_z,
                            u32 /*z_slot*/, u32 clear_stencil, u32 parameters) {
  ClearRect rect;
  const bool has_rect = rect_va && ReadRect(rect_va, rect);
  i32 dest_x = 0, dest_y = 0;
  if (const auto *p = GuestPtr<const be_u32>(point_va)) {
    dest_x = i32(u32(p[0]));
    dest_y = i32(u32(p[1]));
  }
  if (has_rect)
    if (const native::Device d = native::DeviceAt(device); d && (d.B(native::off::Flags) & 0x20)) [[unlikely]]  // between BeginTiling and EndTiling
      TileLocalResolveRect(d, rect);  // port 2273
  Resolve(device, flags, has_rect ? &rect : nullptr, dest_texture, dest_x, dest_y, dest_level,
          dest_slice, color_va, float(clear_z), clear_stencil, parameters);
}

// void D3DDevice_BeginTiling(D3DDevice*, DWORD Count, const D3DRECT *pTileRects,
//     const D3DVECTOR4 *pClearColor) [0x82215510]: TU3's build dropped the
// arguments BeginTiling never used (Flags, ClearZ, ClearStencil).
// The surfaces bound from here to EndTiling are backed by targets covering
// every tile (SetTilingExtentLocked). N&B's BeginTiling clears with Z 0.0 and
// stencil 0, unless the device records a one-pass Z pass (Flags3 0x20); its
// ring segment for the tiles is left out.
// katamari-nx (2026-10-30): XDK 2.0.5632's BeginTiling keeps the full public form, BeginTiling(Flags, Count,
// pTileRects, pClearColor, ClearZ, ClearStencil) (sub_824EFBC8: r4 Flags, r5 Count, r6 rects, r7 colour, f1 Z,
// r9 stencil). It clears with ClearZ / ClearStencil and keeps them at +0x3390 / +0x3394 for EndTiling (stfs f31 /
// stw r24 there), stores Flags at +0x337C, sets Flags3 0x20 (and 0x10 with Flags bit 2) when Flags has bit 1, and
// skips its first clear when Flags has bit 0 or Flags3 has 0x20. KatamariBeginTiling passes those through; N&B's
// update form (no Flags, Z 0.0, stencil 0) is the call with flags 0 and the default clear values.
static void BeginTilingImpl(u32 device, u32 count, u32 rects_va, u32 color_va, u32 flags, float clear_z,
                            u32 clear_stencil);
void D3DDevice_BeginTiling_hook(u32 device, u32 count, u32 rects_va, u32 color_va) {
  BeginTilingImpl(device, count, rects_va, color_va, 0, 0.0f, 0);
}
// The clear BeginTiling makes: everything bound, 'width' x 'height' from the corner (the largest tile, from its origin: it covers
// a tile of EDRAM), with the viewport and scissor rect as they were after it. Port 2008: a function of its own, for BeginZPass.
static void ClearTile(native::Device d, u32 device, u32 width, u32 height, const float (&color)[4], float clear_z,
                      u32 clear_stencil) {
  // The viewport (x, y, width, height, min z, max z) and scissor rect, for
  // after the clear.
  float viewport[6];
  for (u32 i = 0; i < 6; ++i)
    viewport[i] = d.F(d3d::kDeviceOffsetViewport + i * 4);  // dmc_devil-nx: d3d.h's (fable2-nx (N&B TU3->Fable 2): 0x3170->0x3168)
  i32 scissor[4];
  for (u32 i = 0; i < 4; ++i)
    scissor[i] = i32(d.W(native::off::ScissorRect + i * 4));
  native::SetViewport(d, kFullViewport);
  native::SetScissorRect(d, 0, 0, 0xFFFF, 0xFFFF);  // dword_82001190
  const ClearRect rect{0, 0, i32(width), i32(height)};
  Clear(device, 0x3F, &rect, color, clear_z, clear_stencil, true);
  native::SetViewport(d, viewport[0], viewport[1], viewport[2], viewport[3], viewport[4],
                      viewport[5]);
  native::SetScissorRect(d, scissor[0], scissor[1], scissor[2], scissor[3]);
}
static void BeginTilingImpl(u32 device, u32 count, u32 rects_va, u32 color_va, u32 flags, float clear_z,
                            u32 clear_stencil) {
  if (render_thread::g_push_look.hold_passes) [[likely]]
    cold_start::AskPass(cold_start::Pass::kTiles);  // port 1889: this function's own code and what it sends
  native::Device d = native::DeviceAt(device);
  if (!d)
    return;
  if (flags & 2) {
    d.SetB(native::off::Flags3, d.B(native::off::Flags3) | 0x20 | ((flags & 4) ? 0x10 : 0));
  }
  // Port 1639 (host code round 2, 2026-12-27): the tiles read into an array of this call's own (more than 16, which the device has no room for: a
  // vector as before), and sent in one block with their extent; it was five allocations each frame (the vector growing, its copy, the function).
  constexpr u32 kFewTiles = 16;
  ClearRect few[kFewTiles];
  std::vector<ClearRect> many;
  const bool are_few = count <= kFewTiles;
  u32 read = 0;
  for (; read < count; ++read) {
    ClearRect rect;
    if (!ReadRect(rects_va + read * 16, rect))
      break;
    if (are_few) [[likely]]
      few[read] = rect;
    else
      many.push_back(rect);
  }
  const ClearRect *const tiles = are_few ? few : many.data();
  count = read;
  if (!IsRecordingCommandBuffer(device)) {
    FlushDeferredVertices(device);
    struct TilesItem {
      u32 width = 0, height = 0, count = 0;
      u32 surfaces[5] = {};  // fable2-nx (2026-12-31): the 4 targets, then depth
    };
    static_assert(std::is_trivially_copyable_v<ClearRect> && alignof(ClearRect) <= alignof(TilesItem));
    auto *const item = new (::operator new(sizeof(TilesItem) + count * sizeof(ClearRect))) TilesItem;  // (the rects behind it)
    item->count = count;
    for (u32 i = 0; i < 5; ++i)
      item->surfaces[i] = d.W(native::off::RenderTargets + i * 4);
    for (u32 i = 0; i < count; ++i) {
      item->width = std::max(item->width, u32(tiles[i].x2));
      item->height = std::max(item->height, u32(tiles[i].y2));
    }
    if (count)
      std::memcpy(static_cast<void *>(item + 1), tiles, count * sizeof(ClearRect));
    render_thread::Queue([item] {
      SetTilingExtentLocked(item->width, item->height);
      SetTilesLocked(reinterpret_cast<const ClearRect *>(item + 1), item->count, item->surfaces);
      ::operator delete(item);
    });
  }

  d.SetW(native::off::TileCount, count);
  u32 extent_x = 0, extent_y = 0;
  for (u32 i = 0; i < count; ++i) {
    const ClearRect &rect = tiles[i];
    extent_x = std::max(extent_x, u32(rect.x2));
    extent_y = std::max(extent_y, u32(rect.y2));
    d.SetW(native::off::TileRects + i * 16, u32(rect.x1));
    d.SetW(native::off::TileRects + i * 16 + 4, u32(rect.y1));
    d.SetW(native::off::TileRects + i * 16 + 8, u32(rect.x2));
    d.SetW(native::off::TileRects + i * 16 + 12, u32(rect.y2));
    d.SetW(native::off::TileOrigins + i * 8, u32(rect.x1) & ~31u);
    d.SetW(native::off::TileOrigins + i * 8 + 4, u32(rect.y1) & ~31u);
  }
  d.SetW(native::off::TilingExtent, extent_x);
  d.SetW(native::off::TilingExtent + 4, extent_y);
  d.SetW(native::off::TilingFlags, flags);  // XDK 2.0.5632 keeps Flags there (N&B's update: 0)

  if (!(flags & 1) && !(d.B(native::off::Flags3) & 0x20)) {
    // The largest tile, from its origin: its clear covers a tile of EDRAM.
    u32 width = 0, height = 0;
    for (u32 i = 0; i < count; ++i) {
      width = std::max(width, u32(tiles[i].x2) - d.W(native::off::TileOrigins + i * 8));
      height = std::max(height, u32(tiles[i].y2) - d.W(native::off::TileOrigins + i * 8 + 4));
    }
    float color[4] = {0, 0, 0, 0};
    if (color_va)
      ReadVector4(color_va, color);
    ClearTile(d, device, width, height, color, clear_z, clear_stencil);
  }
  if (const auto *color = color_va ? GuestPtr<const u8>(color_va) : nullptr)
    std::memcpy(d.bytes + native::off::TilingClearColor, color, 16);  // port 1099: named (d3d_native.h)
  else
    std::memset(d.bytes + native::off::TilingClearColor, 0, 16);
  d.SetF(native::off::TilingClearZ, clear_z);  // flt_82000D18 (XDK 2.0.5632: the ClearZ argument)
  d.SetW(native::off::TilingClearStencil, clear_stencil);  // XDK 2.0.5632: the ClearStencil argument

  const u32 target = d.W(native::off::RenderTargets);
  d.SetW(native::off::TilingSurface, target ? target : d.W(native::off::DepthStencil));
  for (u32 i = 0; i < 5; ++i)  // the 4 targets, then depth
    d.SetW(native::off::TilingSurfaces + i * 4, d.W(native::off::RenderTargets + i * 4));
  d.SetW(native::off::TilingState, 2);
  d.SetB(native::off::Flags, d.B(native::off::Flags) | 0x20);
  d.SetW(native::off::PredicationSet, 0);
  native::UpdateTilePredicated(d);
  d.SetW(native::off::RunPredicationState, 0);
  d.SetW(native::off::Predication, ~0u);
  d.SetW(native::off::TilePredication, 0);
  d.SetW(native::off::RunPredication, 0);
  // The tiles' commands go into a ring segment of their own from a KickOff.
  native::KickOff(device);
  native::SetViewport(d, kFullViewport);
  native::ResetAllState(d);
}

// HRESULT D3DDevice_EndTiling(D3DDevice*, D3DBaseTexture *pDestTexture,
//     const D3DVECTOR4 *pClearColor) [0x821B17C0]: TU3's build dropped the
// arguments EndTiling never used (ResolveFlags, pResolveRects, ClearZ,
// ClearStencil, pParameters).
// N&B's EndTiling resolves each tile's rect (flags 0x300: color and depth
// cleared) with BeginTiling's clear values, the last one with pClearColor,
// Z 1.0 and stencil 0. The host resolve reads each rect from the full-size
// target. Left out: the tiles' ring segment, D3D's WorkerDpc callback that
// replays it per tile, and its fence's packets.
// katamari-nx (2026-10-30): XDK 2.0.5632's EndTiling keeps the full form, EndTiling(ResolveFlags, pResolveRects,
// pDestTexture, pClearColor, ClearZ, ClearStencil, pParameters) (sub_824F0150: r4, r5, r6, r7, f1, r9, r10). Every
// tile but the last resolves with ResolveFlags | 0x100 when a colour target is bound (+0x3090) | 0x200 when a depth
// surface is (+0x30A0), BeginTiling's clear values (+0x3380 colour, +0x3390 Z, +0x3394 stencil) and no parameters;
// the last with ResolveFlags, the caller's colour, Z, stencil and parameters. The dest point is each tile's origin
// in both. (N&B's update dropped these arguments: always 0x300, then Z 1.0, stencil 0.) The game passes no
// pResolveRects (all three calls at 0x8272F2E0..0x8272F384).
// Port 2177 (naughty-bear-nx 4af571b0, 2026-12-22): a game that does pass pResolveRects gets them: sub_824F0150 takes r5's array in the place of
// the device's tile rects (+0x31C8) for both the source rect and the dest point (the rect's own corner, before its end is rounded up to 8), one
// rect a tile. It was logged and the tiles resolved instead. Naughty Bear shows other cameras on TVs in the corner of the picture: each is
// its own tiled pass into the picture's texture with the TV's rect here; the tile's whole rect went over the picture, black but for the TV.
REXCVAR_DEFINE_BOOL(renut_tiling_resolve_rects, true, "Renut",
                    "EndTiling with pResolveRects resolves those rects, one a tile, each to its own place, as D3D does (a view drawn into "
                    "a part of the picture). false: the tiles' whole rects, as before. Nothing changes in a game that passes none")
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);
static u32 EndTilingImpl(u32 device, bool katamari, u32 resolve_flags, u32 rects_va, u32 dest_texture, u32 color_va,
                         float clear_z, u32 clear_stencil, u32 params);
u32 D3DDevice_EndTiling_hook(u32 device, u32 dest_texture, u32 color_va) {
  return EndTilingImpl(device, false, 0x300, 0, dest_texture, color_va, 1.0f, 0, 0);
}
static u32 EndTilingImpl(u32 device, bool katamari, u32 resolve_flags, u32 rects_va, u32 dest_texture, u32 color_va,
                         float clear_z, u32 clear_stencil, u32 params) {
  native::Device d = native::DeviceAt(device);
  if (!d)
    return 0;
  const u32 count = d.W(native::off::TileCount);
  bool own_rects = false;
  if (rects_va && dest_texture) [[unlikely]] {  // port 2177
    static const bool on = REXCVAR_GET(renut_tiling_resolve_rects);
    own_rects = on;
    static std::atomic<bool> said{false};
    if (!said.exchange(true, std::memory_order_relaxed))
      RGPU_INFO("[renut] EndTiling with pResolveRects 0x{:08X} ({} tiles): {} (renut_tiling_resolve_rects)", rects_va, count,
                on ? "its rects are resolved" : "the tiles' whole rects resolved instead");
  }
  if (dest_texture) {
    for (u32 i = 0; i < count; ++i) {
      const u32 tile = native::off::TileRects + i * 16;
      ClearRect rect{i32(d.W(tile)), i32(d.W(tile + 4)), i32(d.W(tile + 8)), i32(d.W(tile + 12))};
      if (own_rects) [[unlikely]]
        ReadRect(rects_va + i * 16, rect);  // (one that cannot be read: the tile's)
      const i32 dest_x = rect.x1, dest_y = rect.y1;
      // A tile at the surface's edge resolves to a multiple of 8.
      const u32 surface = d.W(native::off::TilingSurface);
      const auto *s = surface ? GuestPtr<const be_u32>(surface) : nullptr;
      const u32 size = s ? u32(s[9]) : 0;
      if (u32(rect.x2) == (size >> 18) + 1)
        rect.x2 = i32((u32(rect.x2) + 7) & ~7u);
      if (u32(rect.y2) == native::Extract(size, 3, 15) + 1)
        rect.y2 = i32((u32(rect.y2) + 7) & ~7u);
      native::SetPredication(d, 3u << (i * 2));
      native::SetRenderState(d, kRenderStateHiZWriteEnable,
                             (d.B(native::off::Flags3) & 0x20) ? 0 : 2);
      if (i + 1 < count) {
        u32 flags = resolve_flags;
        if (katamari) {
          if (d.W(native::off::RenderTargets))
            flags |= 0x100;
          if (d.W(native::off::DepthStencil))
            flags |= 0x200;
        }
        Resolve(device, flags, &rect, dest_texture, dest_x, dest_y, 0, 0, device + native::off::TilingClearColor,
                d.F(native::off::TilingClearZ), d.W(native::off::TilingClearStencil), 0);
      } else {
        Resolve(device, resolve_flags, &rect, dest_texture, dest_x, dest_y, 0, 0, color_va,
                clear_z /*N&B: flt_82000C1C*/, clear_stencil, params);
      }
    }
  }
  native::SetPredication(d, 0);
  native::SetRenderState(d, kRenderStateHiZWriteEnable, 2);
  if (count != 1) {
    // Around the WorkerDpc callback.
    native::SetPredication(d, 0x80000000u);
    native::SetPredication(d, 0);
  }
  native::KickOff(device);

  d.SetB(native::off::Flags3, d.B(native::off::Flags3) & 0xCF);
  d.SetB(native::off::Flags, d.B(native::off::Flags) & 0xDF);
  d.SetW(native::off::TilingSurface, 0);
  d.SetW(native::off::PredicationSet, 0);
  native::UpdateTilePredicated(d);
  d.SetW(native::off::RunPredicationState, 0);
  d.SetW(native::off::Predication, ~0u);
  d.SetW(native::off::TilePredication, 0);
  d.SetW(native::off::RunPredication, 0);
  // sub_821DF678: the segment's fence, unless the device's command memory ran
  // out (EndCommandBuffer marks a device so until the next Begin).
  const bool out_of_memory = (d.B(native::off::Flags1) & 0x20) != 0;
  if (out_of_memory) {
    d.SetB(native::off::Flags1, d.B(native::off::Flags1) & 0xDF);
    native::RewindRing(d);
  } else {
    native::SetFence(device);
  }
  native::SetViewport(d, kFullViewport);

  if (!IsRecordingCommandBuffer(device)) {
    render_thread::Queue([] {
      SetTilingExtentLocked(0, 0);
      SetTilesLocked(nullptr, 0);
    });
  }
  if (out_of_memory) {
    native::ResetAllState(d);
    return kE_OUTOFMEMORY;
  }
  return 0;
}

// Port 2008 (splatterhouse-nx, 2026-12-25): void D3DDevice_BeginZPass(D3DDevice*, DWORD Flags) and HRESULT D3DDevice_EndZPass(D3DDevice*), around
// a game's opaque draws. The console records the draws between them once and runs them twice, depth first: the picture is that of one run, which is
// what the renderer draws. Their own code writes packets for the ring and patches them, which nothing here reads. What must be kept is
// BeginZPass's clear: BeginTiling with Flags bit 1 (a one-pass Z pass: Flags3 0x20 until EndTiling) leaves its clear to it.
// A port binds them at its addresses (splatterhouse-nx: sub_8223B7B0 and sub_8223BF60, its CDevice's layout as Sonic 4's).
// Port 2179 (2026-12-30): Katamari's XDK 2.0.5632 has them, against what port 2008 said: sub_824F0610 (r4 = Flags; the device's Flags 0x20 or a
// KickOff, the word 0x83000000 at the segments' write pointer, the largest tile over TileRects - TileOrigins, then BeginTiling's
// clear values from TilingClearColor / Z / Stencil: SetPredication 1 and ClearF 0x30, SetPredication 2 and ClearF 0x3F or 0xF, viewport and scissor
// put back) and sub_824F0958 (an HRESULT). Two methods of an object of the game's call them (sub_8271F8F8, sub_8271F948). No run has shown a call.
constexpr u32 kDeviceTiles = (native::off::TileOrigins - native::off::TileRects) / 16;  // the tiles a device has room for: 15
void D3DDevice_BeginZPass_hook(u32 device, u32 /*flags*/) {
  native::Device d = native::DeviceAt(device);
  if (!d || (d.W(native::off::TilingFlags) & 1) || !(d.B(native::off::Flags3) & 0x20))
    return;  // (no clear asked for, or BeginTiling has made it)
  u32 width = 0, height = 0;
  for (u32 i = 0, count = std::min(u32(d.W(native::off::TileCount)), kDeviceTiles); i < count; ++i) {
    width = std::max(width, d.W(native::off::TileRects + i * 16 + 8) - d.W(native::off::TileOrigins + i * 8));
    height = std::max(height, d.W(native::off::TileRects + i * 16 + 12) - d.W(native::off::TileOrigins + i * 8 + 4));
  }
  if (!width || !height)
    return;
  float color[4];
  for (u32 i = 0; i < 4; ++i)
    color[i] = d.F(native::off::TilingClearColor + i * 4);
  ClearTile(d, device, width, height, color, d.F(native::off::TilingClearZ), d.W(native::off::TilingClearStencil));
}
u32 D3DDevice_EndZPass_hook(u32 /*device*/) { return 0; }

// void D3DDevice_BeginExport(D3DDevice*, DWORD Index, D3DResource*, DWORD Flags)
// [0x82237FE8]. The renderer finds a draw's memexport streams in its shaders.
void D3DDevice_BeginExport_hook(u32 device, u32 index, u32 resource, u32 flags) {
  native::BeginExport(native::DeviceAt(device), index, resource, flags);
}

// void D3DDevice_EndExport(D3DDevice*, DWORD Index, D3DResource*, DWORD Flags)
// [0x82237D80]: the resource is busy until the current fence, which completes
// once the render thread has written the stream's results.
void D3DDevice_EndExport_hook(u32 device, u32 index, u32 resource, u32 flags) {
  native::EndExport(native::DeviceAt(device), index, resource, flags);
}

// void D3DDevice_Present(D3DDevice*) [0x826352B8]: the automatic back buffer
// resolved into the automatic front buffer, then Swap. N&B creates its device
// without an automatic front buffer, so its callers (XUI, the threaded movie
// player) have nothing to resolve to.
void D3DDevice_Present_hook(u32 device) {
  native::Device d = native::DeviceAt(device);
  if (!d)
    return;
  FlushDeferredVertices(device);
  float viewport[6];
  for (u32 i = 0; i < 6; ++i)
    viewport[i] = d.F(d3d::kDeviceOffsetViewport + i * 4);  // dmc_devil-nx: d3d.h's (fable2-nx (N&B TU3->Fable 2): 0x3170->0x3168)
  i32 scissor[4];
  for (u32 i = 0; i < 4; ++i)
    scissor[i] = i32(d.W(native::off::ScissorRect + i * 4));
  native::SetRenderTarget(d, 0, d.W(native::off::AutoBackBuffer));
  // SynchronizeToPresentationInterval (0x82258778): its swap callback and wait
  // go into the ring; the swap is pending.
  native::SetPredication(d, 0);
  d.SetB(native::off::Flags1, d.B(native::off::Flags1) | d3d::kSwapFlagPending);
  const u32 front_buffer = d.W(native::off::AutoFrontBuffer);
  if (front_buffer)
    Resolve(device, 0, nullptr, front_buffer, 0, 0, 0, 0, 0, 1.0f, 0, 0);
  native::KickOff(device);
  native::SetViewport(d, viewport[0], viewport[1], viewport[2], viewport[3], viewport[4],
                      viewport[5]);
  native::SetScissorRect(d, scissor[0], scissor[1], scissor[2], scissor[3]);
  native::Swap(device, front_buffer, device + native::off::SwapParameters);
  // katamari-nx: one game frame ends at Present (N&B's ended at its appMainDraw hook, renut_engine/FPS.cpp): frame
  // time, the Switch profiler's frame marks, the stall watchdog.
  // fable2-nx (2026-11-16): the frame count and the frame boundary moved to D3DDevice_Swap_hook (native::Swap above).
  // Port 2182: here nothing of a frame is in the making and no lock is held; the overlay goes on by itself (PresentOverlayOnly, as during a
  // load) and the menu reads the pad itself.
  static const bool menu_pauses = REXCVAR_GET(renut_menu_pauses_game);
  if (menu_pauses) [[unlikely]]
    WaitWhileMenuOpen([] { return blur::g_renut_game_menu_open.load(std::memory_order_relaxed); },
                      [] { std::this_thread::sleep_for(std::chrono::milliseconds(kMenuPauseSleepMs)); },
                      [] {
#if defined(__SWITCH__)
                        os::switch_stall_watch::OnFrame();
#endif
                      });
}

// void D3DDevice_SetVertexShader(D3DDevice*, D3DVertexShader*) [0x821F90D8]
void D3DDevice_SetVertexShader_hook(u32 device, u32 shader) {
  native::SetVertexShader(native::DeviceAt(device), shader);
}

// void D3DDevice_SetPixelShader(D3DDevice*, D3DPixelShader*) [0x821F58A8]
void D3DDevice_SetPixelShader_hook(u32 device, u32 shader) {
  native::SetPixelShader(native::DeviceAt(device), shader);
}

} // namespace

// fable2-nx: D3DDevice_BeginIndexedVertices (see BeginIndexedVertices above); nine arguments, so a raw hook.
BANJO_RENUT_HOOK_RAW(ProcessAndProcessAndProcess576_82217EE8) {
  const u32 device = ctx.r3.u32;
  u32 index_data = 0;
  const u32 vertex_data = BeginIndexedVertices(device, ctx.r4.u32, i32(ctx.r5.u32), ctx.r6.u32, ctx.r7.u32,
                                               ctx.r8.u32, ctx.r9.u32, index_data);
  const u32 pp_index = ctx.r10.u32;
  const u32 pp_vertex = LoadU32(ctx.r1.u32 + 0x54);
  if (!vertex_data) {
    ctx.r3.u64 = 0x8007000Eu;  // E_OUTOFMEMORY: the original's failure (lis r3,-32761; ori r3,r3,14)
    return;
  }
  StoreU32(pp_index, index_data);
  StoreU32(pp_vertex, vertex_data);
  ctx.r3.u64 = 0;  // S_OK
}

// fable2-nx (2026-11-10, gameplay drawn without vertex shaders: ~85 % of the draws, from Fable's mesh loop
// sub_8221BCC8): D3DDevice_GpuLoadShaders(device, D3DVertexShader*, D3DPixelShader*, flow control) = sub_82221978,
// which N&B never calls. Fable's shader binder (sub_82220A18) unbinds D3D's shaders (sub_82222850: the shader dirty
// bits cleared, then SetVertexShader(NULL)) and loads its own straight into the GPU's shader memory with it (IM_LOAD
// packets; the device's shader words stay NULL), so reNut saw no shader at those draws. Here the load is the device's
// vertex and pixel shader (a NULL pixel shader: none, as the original loads none), and nothing goes to the ring.
// The binder's second call (the vertex and the pixel shader) follows any first (a vertex shader alone).
BANJO_RENUT_HOOK_RAW(sub_82221978) {
  const u32 device = ctx.r3.u32;
  D3DDevice_SetVertexShader_hook(device, ctx.r4.u32);
  D3DDevice_SetPixelShader_hook(device, ctx.r5.u32);
}

BANJO_RENUT_HOOK(ProcessAndProcessAndProcess841_8221C518, D3DDevice_DrawVertices_hook);  // D3DDevice_DrawVertices  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(sub_8221E0F0, D3DDevice_DrawIndexedVertices_hook);  // D3DDevice_DrawIndexedVertices  // fable2-nx: fable2-nx's table
// fable2-nx (2026-11-14, the missing ground and snow): Fable 2's D3DDevice_DrawIndexedTessellatedVertices is sub_82207C30
// (fable2-nx's hook map had it at 0.79, too low to bind). Its body sets the tessellator words (+10612, +10632..+10656),
// flushes the dirty register blocks and writes VGT_INDX_OFFSET (0x2102) and DRAW_INDX (0xC0032201, quad patches, in
// 65535-patch chunks) into the ring: unhooked, every such draw went to the ring sink, which reNut never reads (the ring
// census: reg2102 / op22 x15456 in 10 s of gameplay, ~240 draws a frame). Its one caller (sub_82A82F10) passes
// r4 = 18 (quad patch), r5 = 0, r6 the start index, r7 the patch count: the hook's arguments.
BANJO_RENUT_HOOK(sub_82207C30, D3DDevice_DrawIndexedTessellatedVertices_hook);  // D3DDevice_DrawIndexedTessellatedVertices
// fable2-nx (2026-11-15, the black ground): the non-indexed tessellated draw, sub_8221C9C8 (one patch a call from
// sub_8221FD60: r4 = 18, r5 the start, r6 = 1), the rest of the ring census' DRAW_INDX (op22 with 2 words, x10228 in
// 10 s with the indexed one hooked, ~140 a frame).
BANJO_RENUT_HOOK(sub_8221C9C8, D3DDevice_DrawTessellatedVertices_hook);  // D3DDevice_DrawTessellatedVertices
BANJO_RENUT_HOOK(sub_82265C98, D3DDevice_DrawVerticesUP_hook);  // D3DDevice_DrawVerticesUP  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(sub_8222E168, D3DDevice_DrawIndexedVerticesUP_hook);  // D3DDevice_DrawIndexedVerticesUP  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(ProcessAndProcessAndProcess876_822060A0, D3DDevice_BeginVertices_hook);  // D3DDevice_BeginVertices  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(ProcessAndProcessAndProcess919_821E2BA0, D3DDevice_ClearF_hook);  // D3DDevice_ClearF  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(sub_821E2708, D3DDevice_Clear_hook);  // D3DDevice_Clear  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(ProcessAndProcessAndProcess806_822069C0, D3DDevice_Resolve_hook);  // D3DDevice_Resolve  // fable2-nx: fable2-nx's table
BANJO_RENUT_UNHOOKED_HOOK_SHARED(sub_82246798, D3DDevice_BeginTiling_hook);  // D3DDevice_BeginTiling: TU3's form (Fable 2: the full form, below)
BANJO_RENUT_UNHOOKED_HOOK(sub_821E17C0, D3DDevice_EndTiling_hook);  // D3DDevice_EndTiling: TU3's form (Fable 2: the full form, below)

// banjo_gpu2_particles_once (A/B 4330) is Nuts & Bolts' own: its addresses, its loop over the tiles, its particle shaders. Not here (fable2-nx).
namespace renut::gpu {
bool ParticlesOnce(uint32_t) { return false; }
std::string ParticlesOnceReport() { return {}; }
}  // namespace renut::gpu
// Port 1720 (gpu/d3d/code_ahead.h): what a Clear and a Resolve run.
RENUT_CODE_PIECE(g_code_clear_hook, kClear, &Clear, 9);
RENUT_CODE_PIECE(g_code_clear_queue, kClear, &renut::gpu::QueueClear, 7);
RENUT_CODE_PIECE(g_code_resolve_hook, kResolve, &Resolve, 16);
RENUT_CODE_PIECE(g_code_resolve_queue, kResolve, &renut::gpu::QueueResolve, 37);
// katamari-nx (2026-10-30): XDK 2.0.5632's BeginTiling (sub_824EFBC8: it stores the count at TileCount +0x31C4 and
// the targets at TilingSurfaces +0x31B0, where the zones put N&B's fields; the game calls it at 0x8271E62C) and
// EndTiling (sub_824F0150: sig 0.66/0.36, resolves through Resolve sub_824F12B8; called at 0x8272F2E0..0x8272F384),
// with their full arguments read from the registers (the float argument takes r8's place: ClearStencil is r9).
// fable2-nx (2026-11-13): Fable 2's XDK 2.0.7645 (N&B's base game, as Katamari's 5632) keeps the full forms too
// (fable2-nx's renderer: BeginTiling(device, Flags, Count, rects, colour, f1 ClearZ, r9 ClearStencil), EndTiling(device,
// ResolveFlags, rects, dest, colour, f1 ClearZ, r9 ClearStencil, r10 parameters)): Fable's BeginTiling
// ProcessAndProcessAndProcess1500_822A5F80 and EndTiling ProcessAndProcessAndProcess1482_8227F0B0 take these bodies.
BANJO_RENUT_HOOK_RAW(ProcessAndProcessAndProcess1500_822A5F80) {
  BeginTilingImpl(ctx.r3.u32, ctx.r5.u32, ctx.r6.u32, ctx.r7.u32, ctx.r4.u32, float(ctx.f1.f64), ctx.r9.u32);
}
BANJO_RENUT_HOOK_RAW(ProcessAndProcessAndProcess1482_8227F0B0) {
  ctx.r3.u64 = EndTilingImpl(ctx.r3.u32, true, ctx.r4.u32, ctx.r5.u32, ctx.r6.u32, ctx.r7.u32, float(ctx.f1.f64),
                             ctx.r9.u32, ctx.r10.u32);
}
// fable2-nx (2026-12-31, fable2_scene_depth_first; ScenePass above). sub_82236EE8(layers, view, r5) draws the scene: its preparation with the
// shadow mask (sub_821CCF58(view, targets)), the opaque things (sub_82236FD0(layers + 40, view, r5)), the copy of the depth, and what lies over them
// (sub_82236FD0(layers + 56, ..)). Only the thread that draws comes here.
REX_EXTERN(__imp__sub_82A6CC18);
REX_EXTERN(ProcessAndProcessAndProcess1515_82A6CAD8);
REX_EXTERN(__imp__ProcessAndProcessAndProcess900_82236FD0);
REX_EXTERN(__imp__ProcessAndProcessAndProcess928_82236EE8);
REX_EXTERN(__imp__ProcessAndProcessAndProcess1463_821CCF58);
REX_EXTERN(__imp__ProcessAndProcessAndProcess1161_821A4F60);
static struct {
  u32 layers = 0, view = 0, last = 0;
  bool depth_done = false;
} g_scene;
static bool SceneDepthFirstOn() {
  static const bool on = REXCVAR_GET(fable2_scene_depth_first);
  return on;
}
static void SceneTwinsBegin() {
  SceneTwins &t = g_scene_twins;
#if defined(PLUME_DEKO3D)
  static const bool on = REXCVAR_GET(fable2_scene_twins), check = REXCVAR_GET(fable2_scene_twins_check);
  if (on && check && !t.check)
    plume::Deko3DSetSceneTwinsCheck(true);
  t.on = on;
  t.check = check;
#endif
  t.scene = t.scene % 255 + 1;
  t.depth = t.picture = 0;
  t.same = true;
  ++t.scenes;
}
static void SceneTwinsReport() {
#if defined(PLUME_DEKO3D)
  SceneTwins &t = g_scene_twins;
  if (!t.on || !t.scenes)
    return;
  static u32 said = 0;
  plume::Deko3DSceneTwinStats s;
  plume::Deko3DSceneTwinsStats(s);
  using S = plume::Deko3DSceneTwinStats;
  if (said++ < 40)
    RGPU_INFO("[fable2] scene twins (fable2_scene_twins, A/B 100101): a frame {} of the picture's draws with their depth's, {} without; the GPU, so far: {} scenes, {} draws "
              "counted for the depth ({} not), {} of the picture's left to the counts ({} without any), about {} in 100 of them empty{}", t.tagged / t.scenes, t.others / t.scenes,
              s.n[S::kScenes], s.n[S::kDepth], s.n[S::kParts], s.n[S::kPicture], s.n[S::kAlone], s.n[S::kEmpty] * 100 / std::max<uint64_t>(s.n[S::kLooked], 1),
              t.check ? fmt::format("; the check: {} of the picture's draws counted, {} whose depth's draw showed nothing, {} of those showed something (none is right); {} pairs' constants compared, {} differ; {} scenes with a stranger",
                                    s.n[S::kChecked], s.n[S::kNothing], s.n[S::kWrong], t.compared, t.differ, t.strangers) : std::string());
  t.tagged = t.others = t.scenes = 0;
#endif
}
BANJO_RENUT_HOOK_RAW(ProcessAndProcessAndProcess928_82236EE8) {
  const auto before = g_scene;
  g_scene = {ctx.r3.u32, ctx.r4.u32, ctx.r5.u32, false};
  __imp__ProcessAndProcessAndProcess928_82236EE8(ctx, base);
  g_scene = before;
}
BANJO_RENUT_HOOK_RAW(ProcessAndProcessAndProcess900_82236FD0) {
  const bool picture = g_scene.depth_done && ctx.r3.u32 == g_scene.layers + 40;
  if (picture)
    g_scene_pass = ScenePass::kPicture;
  __imp__ProcessAndProcessAndProcess900_82236FD0(ctx, base);
  if (picture) {
    g_scene_pass = ScenePass::kNone;
    g_scene_tag = 0;
    g_scene.depth_done = false;
  }
}
BANJO_RENUT_HOOK_RAW(ProcessAndProcessAndProcess1463_821CCF58) {
  const u32 layers = g_scene.layers, view = g_scene.view, device = LoadU32(0x8336019C);
  // (nothing opaque to draw, or no shadows: dword 0x83496CC8 is what the mask's function asks for first)
  if (layers && device && ctx.r3.u32 == view && !g_scene.depth_done && g_scene_pass == ScenePass::kNone && SceneDepthFirstOn() &&
      LoadU32(0x83496CC8) && ((LoadU32(layers + 48) - LoadU32(layers + 44)) & ~3u) && !IsRecordingCommandBuffer(device)) {
    const u64 r3 = ctx.r3.u64, r4 = ctx.r4.u64, lr = ctx.lr;
    const auto every_tile = [device] {
      native::NoteRingPredication(device, 0);
      native::SetPredication(native::DeviceAt(device), 0);
    };
    every_tile();
    g_scene_pass = ScenePass::kDepth;
    SceneTwinsBegin();
    ctx.r3.u64 = layers + 40;
    ctx.r4.u64 = view;
    ctx.r5.u64 = g_scene.last;
    __imp__ProcessAndProcessAndProcess900_82236FD0(ctx, base);
    if (g_scene_colours_off)
      SceneColours(device, true);
    g_scene_pass = ScenePass::kNone;
    g_scene_tag = 0;
    // The game's copy of the depth, as sub_82236EE8 chooses it.
    const u32 targets = LoadU32(view + 20);
    const auto *bytes = GuestPtr<const u8>(targets);
    ctx.r3.u64 = layers;
    ctx.r4.u64 = view;
    if (bytes && !bytes[104] && LoadU32(targets + 20) != 1)
      __imp__sub_82A6CC18(ctx, base);
    else
      ProcessAndProcessAndProcess1515_82A6CAD8(ctx, base);
    every_tile();
    g_scene.depth_done = true;
    SceneDepthCounts &c = g_scene_counts;
    if (++c.frames == 300) {  // (the picture's draws: of the frames before)
      static u32 said = 0;
      if (said++ < 40)
        RGPU_INFO("[fable2] scene depth first: each frame {} draws for the depth alone, {} whole; then {} for the picture, {} left out ({} with an unknown shader) "
                  "(fable2_scene_depth_first)", c.depth_draws / c.frames, c.whole_draws / c.frames, c.picture_draws / c.frames,
                  c.left_out / c.frames, c.unknown / c.frames);
      SceneTwinsReport();
      c = {};
    }
    ctx.r3.u64 = r3;
    ctx.r4.u64 = r4;
    ctx.lr = lr;
  }
  __imp__ProcessAndProcessAndProcess1463_821CCF58(ctx, base);
}
// The water layers (sub_821A4F60) keep a count of their own: each is counted up when the scene is prepared (sub_821C8EB0) and down when it is
// drawn, and the last one down empties the list of the frame's waters (834A4BA0). One of them is among the opaque things, so the pass for the
// depth would count it down once more: the count fell by one a frame, the list was never emptied again, and leaving the level left waters in
// it that were gone (a crash on the way to the main menu, 2026-12-31). So that pass counts it up first; it is then not the last one either.
BANJO_RENUT_HOOK_RAW(ProcessAndProcessAndProcess1161_821A4F60) {
  constexpr u32 kWaterLayersLeft = 0x8335F780;
  if (g_scene_pass == ScenePass::kDepth)
    StoreU32(kWaterLayersLeft, LoadU32(kWaterLayersLeft) + 1);
  __imp__ProcessAndProcessAndProcess1161_821A4F60(ctx, base);
  if (const i32 left = i32(LoadU32(kWaterLayersLeft)); left < 0) [[unlikely]] {
    static u32 said = 0;
    if (said++ < 8)
      RGPU_WARN("[fable2] the count of the scene's water layers fell to {}: the frame's list of waters is not emptied", left);
  }
}
// fable2-nx (2026-12-30): BeginZPass / EndZPass (ports 2008, 2179) not bound at Fable 2's addresses yet: post_codegen's
// unhooked_d3d_check says whether the game reaches them (Katamari's sub_824F0610 / sub_824F0958 are other functions here).
BANJO_RENUT_UNHOOKED_HOOK(sub_824F0610, D3DDevice_BeginZPass_hook);  // D3DDevice_BeginZPass  // fable2-nx: not hooked (Katamari's address)
BANJO_RENUT_UNHOOKED_HOOK(sub_824F0958, D3DDevice_EndZPass_hook);  // D3DDevice_EndZPass  // fable2-nx: not hooked (Katamari's address)
BANJO_RENUT_UNHOOKED_HOOK(sub_82237FE8, D3DDevice_BeginExport_hook);  // D3DDevice_BeginExport  // fable2-nx: not hooked: fable2-nx's table (unhooked there)
BANJO_RENUT_HOOK(sub_821969E0, D3DDevice_EndExport_hook);  // D3DDevice_EndExport  // fable2-nx: fable2-nx's table
BANJO_RENUT_UNHOOKED_HOOK(sub_824E9428, D3DDevice_Present_hook);  // D3DDevice_Present  // fable2-nx: not hooked: fable2-nx's table (unhooked there)
// Port 1409 (host code round, 2026-12-27): SetVertexShader and SetPixelShader for the drawing device, in the hook itself
// (QuickHook, banjo_renut_select.h; d3d_native_setters.h): the words native::SetVertexShader and SetPixelShader keep, stored
// and marked by the same rule.
namespace banjo::renut_gpu {
RENUT_QUICK_HOOK_RECORDERS(D3DDevice_SetVertexShader_hook,
                 const bool other = d.ChangeW(::renut::gpu::native::setters::kVertexShader, ctx.r4.u32);
                 d.SetB(::renut::gpu::native::off::Flags2, d.B(::renut::gpu::native::off::Flags2) & 0x7F);
                 if (recording)  // (banjo-nx, 2026-12-29: the hints are for the drawing thread's draw)
                   return true;
                 if (::renut::gpu::native::g_setter_hot.round4 & ::renut::gpu::native::kRound4AskBinding)  // port 1591
                   ::renut::gpu::AskLastBinding(ctx.r4.u32);
                 if (other && ::renut::gpu::native::setters::AsksForRecords())  // port 1831
                   ::renut::gpu::ask_ahead::Shader(ctx.r4.u32);
                 return true;)
RENUT_QUICK_HOOK_RECORDERS(D3DDevice_SetPixelShader_hook,
                 if (d.ChangeW(::renut::gpu::native::setters::kPixelShader, ctx.r4.u32) && !recording &&
                     ::renut::gpu::native::setters::AsksForRecords())  // port 1831
                   ::renut::gpu::ask_ahead::Shader(ctx.r4.u32);
                 return true;)
}  // namespace banjo::renut_gpu
BANJO_RENUT_HOOK(ProcessAndProcessAndProcess657_822324E0, D3DDevice_SetVertexShader_hook);  // D3DDevice_SetVertexShader  // fable2-nx: fable2-nx's table
BANJO_RENUT_HOOK(ProcessAndProcessAndProcess644_82208CE8, D3DDevice_SetPixelShader_hook);  // D3DDevice_SetPixelShader  // fable2-nx: fable2-nx's table
