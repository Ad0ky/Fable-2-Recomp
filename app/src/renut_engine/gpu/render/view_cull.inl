// Port 2166 (2026-12-30; part of render/draw.cpp, as state_objects.inl is): a triangle draw whose vertices all lie outside one side of the view
// is not drawn, in any game. The idea is pgr3-nx's (pgr3_gpu_view_cull: ten shaders by their hashes) and Sonic Unleashed's port's
// (gpu/draw_bounds.h: a list of its shaders; 3.3 ms of its GPU's frame); what is new here: how a vertex shader makes its position is read
// out of its microcode (position_program.h), so no list is needed, and a draw's box is found by the box of the draw before it.
//
// - A box is made after its draw was drawn, from the vertices its indices name, in memory the store cards say is not written since.
// - Before a later draw of the same words (streams, indices, declaration, shader, range) the box goes through the shader's own instructions
//   with the constants of the moment (view_box.h). It is left out only when all of it is past one side by more than any rounding, the near
//   and far planes among them while the game's clipping is on.
// - Never: a draw that a query counts, any while TAA or FSR 3.1 is chosen (port 2210), one that writes or reads exported memory, one behind a change of targets (a pass's first draw is always
//   there), one whose viewport transform is off, one whose memory was written since the box was made.
// - The changes of a draw left out go to the next draw (Take), and its shader constants stay marked until a draw uploads them.
// - A pass where fewer than one draw in twelve is outside is looked at one frame in sixteen: the look costs less than a draw saves by then.
//   Unless what is outside is large, 128 indices for each draw looked at: Katamari's hub has 5 of 79 outside, one of them of 44,798 indices,
//   for which the console's GPU takes 50 us to show nothing.
// - banjo-nx (2026-12-30, banjo_gpu3_copy_cull, banjo_gpu3_bone_cull; view_bones.h): draws of many copies of a mesh and of vertices on bones are
//   asked by a box for each copy or bone, by its own rows.
// - banjo-nx (2026-12-30, banjo_renut_view_cull_recorded): a recorded draw is looked at by the thread that records it (Recorded), and the replay
//   asks for one that lies outside only what the recording could not know (LeftOutAsRecorded).
REXCVAR_DEFINE_BOOL(renut_view_cull_check, false, "Renut",
                    "Diagnostic of renut_view_cull: every draw it would leave out is drawn, and the GPU counts the triangles of it that are left "
                    "after clipping; the log says how many draws had any (none is the answer wanted), and of 256 draws after each report how "
                    "far their boxes are from each side. Costs CPU")
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);
REXCVAR_DEFINE_BOOL(banjo_renut_view_cull_recorded, true, "Banjo/Enhancements",
                    "Renut's renderer (banjo-nx, 2026-12-30), with renut_view_cull: whether the view sees a recorded draw is asked by the thread that "
                    "records it, which leaves the answer in the draw's op; the replay asks only whether the mesh's memory is as it was, and only of "
                    "draws found outside. The same draws left out, or a few fewer. In-run A/B 4110. false: the replay asks everything of "
                    "every draw, as before")
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);
REXCVAR_DEFINE_BOOL(banjo_renut_view_cull_recorded_verify, false, "Banjo/Diagnostics",
                    "banjo_renut_view_cull_recorded: the replay asks everything of every draw as well and goes by its own answer; a draw outside for "
                    "its recording and inside for the replay is logged and counted (none is the answer wanted)")
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);
// Port 2210 (2026-12-30; Sonic Unleashed's session found the same in its own skip).
REXCVAR_DEFINE_BOOL(renut_view_cull_beside_scene, false, "Renut",
                    "renut_view_cull also while TAA or FSR 3.1 is chosen. Both find the scene's camera and its motion by the draws of a frame, and a "
                    "draw left out is not among them: with few things in view they may take another camera, or none for a frame. false: every "
                    "draw is made while one of the two is chosen")
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);
namespace view_cull {

struct alignas(64) Box {
  // What names it, as the device has it: the vertex shader, the declaration, the index buffer, stream 0's fetch words, its stride with the
  // primitive and the declaration's number, the first index (or vertex), the count, the base vertex.
  // banjo-nx (2026-12-30): and three that no address says: the shader's hash (another shader may lie at the address by now), and what lays
  // out its inputs (DeclarationName). A box of other elements or strides is not this draw's.
  u32 words[12] = {};
  // (These two are written by the recording threads as well, and read as one load: no more than hints.)
  u32 next = 0;      // the box that was asked for behind this one
  u32 used = 0;      // the frame
  u32 version = 0;   // banjo-nx (2026-12-30): one more behind each change of the box (recorded_view_rule.h)
  u8 tries = 0;      // how often it could not be made or kept
  u8 state = 0;      // 0 to be made, 1 made, 2 never
  u8 w_is_one = 0;   // every vertex's own w
  u8 twin = 0;       // banjo-nx (2026-12-30): it has a list of other indices (depth_twins.inl)
  union {  // the second line
    view_box::Box box{};
    struct {  // banjo-nx (2026-12-30): of vertices on bones, or of copies, each put by rows of its own: its boxes in Bones::boxes, and
      u32 first, count, reach;  // how many bytes are read from where row 0 of the bones, or constant 0, lies
      u32 scale[3];             // copies: the constant's x, y and w that the boxes were made with, as the game keeps them
    } bones;
  };
  uint64_t clean = 0;               // the flush interval its memory was last seen unwritten in
  u32 vertex_bytes = 0, index_bytes = 0;
  const u8 *vertices = nullptr, *indices = nullptr;
  const position_program::Program *program = nullptr;  // banjo-nx (2026-12-30): its shader's (never freed: ViewProgramOf)
};
static_assert(sizeof(Box) == 128 && offsetof(Box, box) == 64);

// banjo-nx (2026-12-30): what became of a pass's draws since they were last added up by the size of its target, for the report.
enum PassCount : u32 { kLooked, kLeftOut, kUnread, kQuiet, kUnboxed, kBoxless, kPassCounts };
struct alignas(64) Pass {
  u32 target = 0;
  u32 tested = 0, outside = 0, indices = 0;
  u32 frame = 0;
  bool on = true;
  u32 size = 0;  // its target as it is drawn, width << 16 | height; 0: not known
  u32 count[kPassCounts] = {};
};
static_assert(sizeof(Pass) == 64);
struct BySize {
  u32 size = 0;
  uint64_t count[kPassCounts] = {};
};
enum Why : u32 { kNoTriangles, kNoHint, kQuery, kShader, kQuietPass, kScreenSpace, kNoPlace, kNoBox, kNever, kNewTargets, kWhyCount };
enum NotAsRecorded : u32 { kNotBox, kNotQuery, kNotShader, kNotMemory, kNotTargets, kNotCount };
struct State {
  static constexpr u32 kBoxes = 1u << recorded_view::kBoxBits, kNone = ~0u;
  std::unique_ptr<Box[]> boxes;
  // The changes of the draws left out, for the next one.
  uint64_t total = 0, last_raw = 0, changed[2] = {};
  u32 pending = 0, fields = 0;
  // The draw before's.
  const ShaderRecord *vs = nullptr;
  uint64_t vs_hash = 0;
  const position_program::Program *program = nullptr;
  u32 last = kNone;  // its box
  // This one's, for the box to be made behind it.
  u32 size = 0;  // its target's (Pass::size)
  bool wanted = false, checked = false;
  u32 slot = 0;
  u32 words[12] = {};
  Pass passes[16];
  u32 budget_frame = 0;
  u32 told = 0;  // renut_view_cull_check: how many more draws the log describes
  int32_t budget = 0;
  // The log's.
  uint64_t reported = 0, tested = 0, outside = 0, outside_indices = 0, made = 0, refused = 0, rewritten = 0, followed = 0, rows_differ = 0, rows_alone = 0;
  uint64_t passed[kWhyCount] = {}, refusals[12] = {};
  BySize sizes[16];
  // banjo-nx (2026-12-30): what became of the draws that their recordings found outside; and, for the verify, whether this one would be left out
  // by that and what the replay's own look said (0: none was taken, 1: inside, 2: outside).
  uint64_t recorded_out = 0, recorded_indices = 0, recorded_not[kNotCount] = {};
  uint64_t recorded_kind[2] = {}, recorded_kind_indices[2] = {}, recorded_moved = 0;  // ... of copies, of bones; and bones that were others by now
  bool proven = false;
  u8 answer = 0;
  uint64_t compared = 0, wrong = 0, missed = 0;
};
State g_cull;
// banjo-nx (2026-12-30, view_bones.h): the boxes of the meshes whose vertices hang on bones, one behind the other; when there is no more room all of
// them are made anew. And what was found, by the size of the target.
struct Bones {
  static constexpr u32 kBoxes = 1u << 15;  // 1 MB
  struct Count {
    u32 size = 0;
    u8 kind = 0;  // 0: copies, 1: bones
    uint64_t draws = 0, outside = 0, indices = 0, outside_indices = 0, boxes = 0, looked = 0, first = 0, unboxed = 0, never = 0, no_rows = 0, no_memory = 0,
             exported = 0, written = 0, unread[size_t(position_program::Refusal::Count)] = {}, part = 0, part_boxes = 0, part_out = 0, part_run = 0;
  };
  std::unique_ptr<view_bones::BoneBox[]> boxes;
  u32 used = 0;
  Count counts[16];
  uint64_t made = 0, emptied = 0, refused[2][8 + size_t(view_bones::Maker::Why::Count)] = {};

  Count &Of(u32 size, u32 kind) {
    Count *to = counts;
    while (to != std::end(counts) - 1 && to->size && (to->size != size || to->kind != kind))
      ++to;
    to->size = size;
    to->kind = u8(kind);
    return *to;
  }
};
Bones g_bones;
std::atomic<const view_bones::BoneBox *> g_bone_boxes{nullptr};  // Bones::boxes, for the recording threads
// Whether the draws of a kind of program are left out in this half of an A/B run ('ab': its number).
inline bool KindOn(const position_program::Program &program, int ab) {
  static const bool copies = REXCVAR_GET(banjo_gpu3_copy_cull), bones = REXCVAR_GET(banjo_gpu3_bone_cull);
  return program.copies.on ? copies && ab != 4341 : bones && ab != 4340;
}
// What the recording threads read of this besides the boxes themselves, and their counts for the report.
std::atomic<Box *> g_boxes{nullptr};  // State::boxes, once they are there
recorded_view::Unread g_unread;
std::atomic<uint64_t> g_recorded_count[recorded_view::Device::kCounts];

// banjo-nx (2026-12-30): a pass's counts to those of its size (the last place takes what has none left; one of an unknown size keeps them).
[[gnu::noinline]] void AddUp(Pass &pass) {
  if (!pass.size)
    return;
  BySize *to = g_cull.sizes;
  while (to != std::end(g_cull.sizes) - 1 && to->size && to->size != pass.size)
    ++to;
  if (!to->size)
    to->size = pass.size;
  for (u32 i = 0; i < kPassCounts; ++i)
    to->count[i] += std::exchange(pass.count[i], 0);
}
// The first draw of a pass in a frame: the size of its target, the colour one or else the depth surface ('va': GuestDevice's words).
[[gnu::noinline]] void MeasurePass(Pass &pass, u32 colour_va, u32 depth_va) {
  const HostSurface *const surface = FindHostSurfaceLocked(colour_va ? colour_va : depth_va);
  const u32 size = surface ? u32(surface->scale.Size(surface->width)) << 16 | u32(surface->scale.Size(surface->height)) : pass.size;
  if (size != pass.size)
    AddUp(pass);
  pass.size = size;
}

[[gnu::always_inline]] inline void Take(uint64_t &raw) {
  ChainHint &h = g_chain_hint;
  raw = h.seq;
  State &s = g_cull;
  if (!raw || !(s.total | s.pending))
    return;
  if (s.pending) {
    if (raw == s.last_raw + 1) {
      h.changed[0] |= s.changed[0];
      h.changed[1] |= s.changed[1];
      h.fields |= s.fields;
      s.total += s.pending;
    }
    s.pending = 0;  // (another number: a gap the readers see, as without this)
  }
  h.seq = raw - s.total;
}
inline void Skipped(uint64_t raw) {
  const ChainHint &h = g_chain_hint;
  State &s = g_cull;
  s.changed[0] = h.changed[0];
  s.changed[1] = h.changed[1];
  s.fields = h.fields;
  s.last_raw = raw;
  s.pending = 1;
}
inline bool Not(Why why) {
  ++g_cull.passed[why];
  return false;
}
inline bool Not(Why why, Pass &pass, PassCount count) {
  ++pass.count[count];
  return Not(why);
}
[[gnu::always_inline]] inline u32 Raw(const u8 *device_state, u32 offset) {
  u32 v;
  std::memcpy(&v, device_state + offset, 4);
  return v;
}

// banjo-nx (2026-12-30): the number of the declaration a draw takes its inputs by, as DrawDeclarationLocked finds it: the device's by its
// elements; without one (every draw of Nuts & Bolts) what the shader was bound to, else its own fetches', which its hash names.
inline u32 DeclarationName(const ShaderRecord &vs, u32 declaration_word) {
  if (!declaration_word) [[likely]]
    return vs.shared_declaration ? vs.shared_declaration : vs.applied_binding | 0x80000000u;
  const u32 va = __builtin_bswap32(declaration_word);
  const VertexDeclarationRecord *const d =
      va == g_last_declaration_va ? g_last_declaration : FindRecord<VertexDeclarationRecord>(va, RecordKind::VertexDeclaration);
  return d ? d->elements_id : 0;  // (the game's own: named by own_declaration)
}
// banjo-nx (2026-12-30): the index buffer's header as the draw reads it: a replayed draw's as it was recorded (GuestDrawIndices), which
// may be another by now; this read the header in memory, one more cache line too.
struct IndexHeader {
  u32 common = 0, address = 0, size = 0;
};
inline IndexHeader IndexHeaderOf(u32 ib_word) {
  if (g_draw_resources && g_draw_resources->ib_valid)
    return {g_draw_resources->ib[0], g_draw_resources->ib[1], g_draw_resources->ib[2]};
  const auto *ib = GuestPtr<const d3d::IndexBuffer>(__builtin_bswap32(ib_word));
  return ib ? IndexHeader{u32(ib->resource.Common), u32(ib->Address), u32(ib->Size)} : IndexHeader{};
}

// banjo-nx (2026-12-30): the parts of the look that the replay and the recording threads share.
// What the device has of a box's name: Box::words 0 to 8, as pairs (the first of two in the low half). They stay in registers: written as words
// and read as pairs, the reads would wait for the writes.
struct DeviceName {
  uint64_t pair[4];
  u32 last;
  bool Of(const u32 *words) const {
    uint64_t other[4];
    for (u32 i = 0; i < 4; ++i)
      std::memcpy(&other[i], words + 2 * i, 8);
    return ((other[0] ^ pair[0]) | (other[1] ^ pair[1]) | (other[2] ^ pair[2]) | (other[3] ^ pair[3]) | (words[8] ^ last)) == 0;
  }
  recorded_view::Places Places() const {
    uint64_t key = 0x9E3779B97F4A7C15ull;
    for (const uint64_t two : pair) {
      key = (key ^ two) * 0xFF51AFD7ED558CCDull;
      key ^= key >> 32;
    }
    key = (key ^ last) * 0xFF51AFD7ED558CCDull;
    return recorded_view::Places(key);
  }
};
static_assert(offsetof(DeviceName, last) == 32);
// banjo-nx (2026-12-30, banjo_gpu3_view_every / A/B 4344; 'ab': the half's number).
inline bool EveryOn(int ab) {
  static const bool on = REXCVAR_GET(banjo_gpu3_view_every);
  return on && ab != 4344;
}
// How many places a box's name has: by the key alone. In an A/B run the off half would not find what lies in the other two, and make it anew.
inline u32 PlacesOfName() {
  static const u32 count = REXCVAR_GET(banjo_gpu3_view_every) ? 4 : 2;
  return count;
}
[[gnu::always_inline]] inline DeviceName NameOf(const u8 *device_state, const DrawCall &call) {
  constexpr u32 kFetch = u32(offsetof(d3d::Device, m_Constants)) + (d3d::kFirstVertexFetchIndex + d3d::StreamFetchIndex(0)) * 8;
  const auto two = [](u32 low, u32 high) { return low | uint64_t(high) << 32; };
  return {{two(__builtin_bswap32(Raw(device_state, d3d::kDeviceOffsetVertexShader)), Raw(device_state, d3d::kDeviceOffsetVertexDeclaration)),
           two(call.indexed ? Raw(device_state, d3d::kDeviceOffsetIndexBuffer) : 0, Raw(device_state, kFetch)),
           two(Raw(device_state, kFetch + 4),  // (port 1183: own_declaration)
               u32(device_state[d3d::kDeviceOffsetStreamStrides]) | call.primitive << 8 | call.own_declaration << 16),
           two(call.indexed ? call.start_index : call.start_vertex, call.count)},
          call.indexed ? u32(call.base_vertex) : 0};
}
inline bool Triangles(const DrawCall &call) {
  return !call.tessellation && call.count >= 3 && (call.primitive == kTriangleStrip || call.primitive == kTriangleList);
}
inline u32 TargetOf(const u8 *device_state) {  // (the colour target and the depth surface)
  return Raw(device_state, d3d::kDeviceOffsetRenderTargets) ^ Raw(device_state, d3d::kDeviceOffsetRenderTargets + 16) * 3;
}
inline bool ScreenSpace(const d3d::Device &dev) {  // (ComputeViewportSlow's screen_space)
  return (u32(dev.m_ControlPacket.VteControl) & 0x0Fu) != 0x0Fu || !(float(dev.m_ValuesPacket.VportXScale) > 0.0f) ||
         !(float(dev.m_ValuesPacket.VportYScale) < 0.0f);
}
// The near and far planes count while the game's clipping is on (clip_disable, bit 16: the pipeline may clamp depth then, port 289).
inline u32 SidesThatCount(const d3d::Device &dev) {
  return u32(dev.m_ControlPacket.ClipControl) & 0x10000u ? ~view_box::kNearFar : ~0u;
}
inline bool RangesOn() {  // banjo-nx (2026-12-30, range_cull.inl)
  static const bool on = REXCVAR_GET(banjo_gpu7_index_ranges) && ViewCullWanted() && REXCVAR_GET(banjo_renut_view_cull_recorded);
  return on;
}
static_assert(index_ranges::Table::kSlots == State::kBoxes);
inline bool DepthTwinsOn() {
  static const bool on = REXCVAR_GET(banjo_gpu3_depth_twins) && ViewCullWanted() && REXCVAR_GET(banjo_renut_view_cull_recorded);
  return on;
}
// banjo-nx (2026-12-30, depth_twins.inl): whether a draw may be one that writes depth alone (the replay knows: it has no pixel shader then), into a
// buffer that keeps the nearest or the farthest, without a stencil.
inline bool DepthAlone(const u8 *words, const d3d::Device &dev) {
  return depth_twin::AnyOrder(u32(dev.m_ControlPacket.DepthControl)) &&
         (!Raw(words, d3d::kDeviceOffsetPixelShader) || !Raw(words, d3d::kDeviceOffsetRenderTargets) || !u32(dev.m_ValuesPacket.ColorMask));
}
// 'at'(r): where the constant r lies, as the game keeps it.
template <class At>
[[gnu::always_inline]] inline u32 SidesByRows(const position_program::Program &program, const view_box::Box &box, At &&at) {
  const auto row = [&](u32 k) __attribute__((always_inline)) { return view_box::Row(at(program.row[k]), program.bytes); };
  return view_box::SidesPastRows(box, row(0), row(1), row(2), program.has_z ? row(3) : view_box::V4{}, program.has_z, program.z_plus);
}
// Of a box found outside: whether its vertices' and indices' memory is as it was when it was made, and no export is still to be written there.
enum class Memory : u8 { kSame, kWritten, kExported };
[[gnu::noinline]] Memory MemoryOf(Box &box, const DrawCall &call) {
  bool same = true;
  IndexHeader ib;
  if (call.indexed) {
    ib = IndexHeaderOf(box.words[2]);
    const u32 size = (ib.common & d3d::kIndexBufferCommon32Bit) ? 4 : 2;
    const u8 *const base = ib.address ? AddressPtr(ib.address) : nullptr;
    same = base && base + size_t(call.start_index) * size == box.indices && call.count * size == box.index_bytes &&
           (uint64_t(call.start_index) + call.count) * size <= ib.size;
  }
  if (!same || !PagesClean(box.vertices, box.vertex_bytes, box.clean) || (box.index_bytes && !PagesClean(box.indices, box.index_bytes, box.clean)))
    return Memory::kWritten;
  box.clean = g_flush_serial;
  if (AnyPendingExports() &&
      (PendingExportSlotsMemo(kExportAnswerFetch + ((d3d::kFirstVertexFetchIndex + d3d::StreamFetchIndex(0) - 64) & 31),
                              __builtin_bswap32(box.words[3]) & ~3u, __builtin_bswap32(box.words[4]) & 0x3FFFFFCu) ||
       (ib.address && PendingExportSlotsMemo(kExportAnswerIndex, ib.address, ib.size))))
    return Memory::kExported;
  return Memory::kSame;
}

// banjo-nx (2026-12-30): where the bones of a draw lie that 'program' reads, as the shader will find them; null: not known, or not all there.
inline const u8 *BonesOf(const u8 *device_state, const position_program::Program &program, u32 reach, u32 &address, u32 &size) {
  const GuestDevice device(device_state);
  const u32 w0 = device.VertexFetchWord(program.skin.fetch, 0), w1 = device.VertexFetchWord(program.skin.fetch, 1);
  address = w0 & ~3u;
  size = std::min(w1 & 0x3FFFFFCu, kMaxFetchCopyBytes);
  if (program.skin.fetch < 64 || !address || address >= 0x20000000u || (w1 & 3) != 2 || reach > size)  // (2: the bytes of each word turned round)
    return nullptr;
  return GuestPhysicalPtr<const u8>(address);
}

// The three numbers by which copies are told apart, as the game keeps the constant.
inline void ScaleOf(const position_program::Copies &copies, const u8 *constant, u32 (&to)[3]) {
  std::memcpy(&to[0], constant + copies.vertex_lane * 4, 4);
  std::memcpy(&to[1], constant + copies.less_lane * 4, 4);
  std::memcpy(&to[2], constant + copies.step_lane * 4, 4);
}
// Whether somebody counts the draws: then none is left out.
inline bool Counted() {
  static const bool beside_scene = REXCVAR_GET(renut_view_cull_beside_scene);
  return g_tile_twin.active || native::g_occlusion_query_open || (fsr3::g_live && !beside_scene);
}
// banjo-nx (2026-12-30, banjo_gpu3_copy_cull / A/B 4341, banjo_gpu3_bone_cull / 4340): a draw of copies, or of vertices on bones, with its place in the
// table: whether it is left out. (banjo_gpu3_bone_cull_count: counted by the size of its target as well.)
[[gnu::noinline]] bool OutsideByRows(const u8 *device_state, const DrawCall &call, const ReplayConstants *replay, const ShaderRecord &vs, Box &box, u32 slot,
                                     Pass &pass, bool counting) {
  State &s = g_cull;
  const position_program::Program &program = *s.program;
  const bool copies = program.copies.on;
  Bones::Count unasked, &n = counting ? g_bones.Of(pass.size, !copies) : unasked;
  if (box.state != 1) {
    s.slot = slot;
    s.wanted = box.state == 0;
    ++(box.state == 0 ? n.unboxed : n.never);
    return Not(box.state == 0 ? kNoBox : kNever, pass, box.state == 0 ? kUnboxed : kBoxless);
  }
  if (!program.rows) {
    ++n.no_rows;
    return Not(kNever, pass, kBoxless);
  }
  const FloatConstants constants = DrawFloatConstants(device_state, replay, false);
  const u8 *rows = nullptr;
  alignas(16) u8 together[256 * 16];
  if (copies) {
    u32 scale[3];
    ScaleOf(program.copies, constants.Register(program.copies.scale), scale);
    if (std::memcmp(scale, box.bones.scale, sizeof(scale)) != 0) {  // (another number of copies: other vertices)
      box.state = ++box.tries > 12 ? 2 : 0;
      s.slot = slot;
      s.wanted = box.state == 0;
      ++n.unboxed;
      return Not(kNoBox, pass, kUnboxed);
    }
    for (u32 r = program.copies.base; r < box.bones.reach / 16; ++r)  // (each four registers may lie elsewhere)
      std::memcpy(together + r * 16, constants.Register(r), 16);
    rows = together;
  } else {
    u32 address, size;
    rows = BonesOf(device_state, program, box.bones.reach, address, size);
    if (!rows || !GuestBytesReadable(rows, box.bones.reach, true)) {
      ++n.no_memory;
      return false;
    }
    if (AnyPendingExports() && PendingExportSlotsMemo(kExportAnswerCopy + ((program.skin.fetch - 64) & 31), address, size)) {
      ++n.exported;
      return false;
    }
  }
  const auto row = [&](u32 k) { return view_box::Row(constants.Register(program.row[k]), program.bytes); };
  const view_bones::BoneBox *const boxes = &g_bones.boxes[box.bones.first];
  const u32 counts = SidesThatCount(*reinterpret_cast<const d3d::Device *>(device_state));
  const auto sides_of = [&](u32 first, u32 count, u32 *looked) {
    return view_bones::SidesPastBones(boxes + first, count, rows, box.bones.reach, row(0), row(1), row(2), program.has_z ? row(3) : view_box::V4{}, program.has_z,
                                      program.z_plus, counts, looked);
  };
  u32 looked = 0;
  const u32 sides = sides_of(0, box.bones.count, &looked);
  ++n.draws;
  n.indices += call.count;
  n.boxes += box.bones.count;
  n.looked += looked;
  ++s.tested;
  ++pass.tested;
  ++pass.count[kLooked];
  s.answer = sides ? 2 : 1;
  if (!sides) {
    if (counting && copies && box.bones.count > 1) [[unlikely]] {  // how much of it lies outside by itself, and in one piece at an end
      u32 out = 0, front = 0, back = 0;
      for (u32 i = 0; i < box.bones.count; ++i) {
        const bool is_out = sides_of(i, 1, nullptr) != 0;
        out += is_out;
        front += is_out && front == i;
        back = is_out ? back + 1 : 0;
      }
      ++n.part;
      n.part_boxes += box.bones.count;
      n.part_out += out;
      n.part_run += front + back;
    }
    return false;
  }
  if (g_chain_hint.fields & kFieldTargets) {
    ++n.first;
    return Not(kNewTargets);
  }
  if (!vs.draw_summary.known || vs.draw_summary.exports)
    return Not(kShader);
  if (const Memory memory = MemoryOf(box, call); memory == Memory::kWritten) {
    ++n.written;
    ++s.rewritten;
    box.state = ++box.tries > 12 ? 2 : 0;
    s.slot = slot;
    s.wanted = box.state == 0;
    return false;
  } else if (memory == Memory::kExported) {
    return false;
  }
  ++n.outside;
  n.outside_indices += call.count;
  if (!KindOn(program, banjo::renut_gpu::g_ab_off_plain))
    return false;
  ++pass.count[kLeftOut];
  ++pass.outside;
  pass.indices += std::min(call.count, 65536u);
  ++s.outside;
  s.outside_indices += call.count;
  static const bool check = REXCVAR_GET(renut_view_cull_check);
  if (check) [[unlikely]] {
    s.checked = true;
    return false;
  }
  return true;
}

// Whether this draw is left out. Otherwise 'wanted' says that its box is still to be made.
[[gnu::noinline]] bool Outside(const u8 *device_state, const DrawCall &call, const ReplayConstants *replay) {
  State &s = g_cull;
  s.wanted = s.checked = false;
  s.answer = 0;
  const u32 before = s.last;
  s.last = State::kNone;
  if (!Triangles(call) || call.up_vertices || call.up_indices)
    return Not(kNoTriangles);
  if (!g_chain_hint.seq)
    return Not(kNoHint);
  if (Counted())
    return Not(kQuery);
  // The pass first: where nothing is outside, that is all a draw costs.
  const u32 frame = u32(TextureFrameLocked()), target = TargetOf(device_state);
  const u32 mixed = target ^ target >> 16;
  Pass &pass = s.passes[(mixed ^ mixed >> 8 ^ mixed >> 4) & 15];
  if (pass.target != target) {
    AddUp(pass);
    pass = {target, 0, 0, 0, frame - 1, true};
  }
  if (pass.frame != frame) {
    if (pass.tested >= 32) {
      pass.on = pass.outside * 12 >= pass.tested || pass.indices >= pass.tested * 128;
      pass.tested = pass.outside = pass.indices = 0;
    }
    pass.frame = frame;
    MeasurePass(pass, __builtin_bswap32(Raw(device_state, d3d::kDeviceOffsetRenderTargets)),
                __builtin_bswap32(Raw(device_state, d3d::kDeviceOffsetRenderTargets + 16)));
  }
  s.size = pass.size;
  static const bool counting = BoneCountWanted(), every = counting || TwinCountWanted();  // banjo-nx (2026-12-30): then every pass is looked at
  // (banjo_gpu3_view_every: what a recording thread leaves to the replay it has thought about; most have no box yet, and would get none here.)
  static const bool by_recording = REXCVAR_GET(banjo_renut_view_cull_recorded);
  const int ab = banjo::renut_gpu::g_ab_off_plain;
  if (!pass.on && (frame & 15) && !every && !(by_recording && replay && ab != 4110 && EveryOn(ab)))
    return Not(kQuietPass, pass, kQuiet);
  const u32 vs_va = __builtin_bswap32(Raw(device_state, d3d::kDeviceOffsetVertexShader));
  const ShaderRecord *vs = FindShaderLocked(vs_va, RecordKind::VertexShader);
  if (!vs || !vs->entry)
    return Not(kShader);
  if (vs != s.vs || vs->hash != s.vs_hash) {
    s.vs = vs;
    s.vs_hash = vs->hash;
    s.program = vs->export_only || !vs->view_program || !*vs->view_program ? nullptr : vs->view_program;
  }
  if (!s.program && counting) [[unlikely]] {
    ++g_bones.Of(pass.size, 1).unread[vs->view_program && !vs->export_only ? size_t(vs->view_program->refusal) : 0];
    return Not(kShader, pass, kUnread);
  }
  if (!s.program) {
    // (The recording threads need not ask for this one again: its number, while the numbers are good.)
    if (replay && replay->shader_generation && replay->shader_generation == g_recorded_shaders.Now() && replay->shaders &&
        replay->shaders[1] > recorded_shaders::kNoShader)
      g_unread.Note(replay->shaders[1], replay->shader_generation);
    return Not(kShader, pass, kUnread);
  }
  if (s.program->Put() && !counting && !KindOn(*s.program, banjo::renut_gpu::g_ab_off_plain)) [[unlikely]]
    return Not(kShader, pass, kUnread);
  const d3d::Device &dev = *reinterpret_cast<const d3d::Device *>(device_state);
  if (ScreenSpace(dev))
    return Not(kScreenSpace);
  if (!s.boxes) [[unlikely]] {
    s.boxes = std::make_unique<Box[]>(State::kBoxes);
    g_boxes.store(s.boxes.get(), std::memory_order_release);
  }
  const DeviceName name = NameOf(device_state, call);
  u32(&w)[12] = s.words;
  std::memcpy(w, &name, 9 * sizeof(u32));
  w[9] = u32(vs->hash);
  w[10] = u32(vs->hash >> 32);
  w[11] = DeclarationName(*vs, w[1]);
  // The box behind the draw before's, as in the frame before; else by its words.
  u32 slot = before != State::kNone ? __atomic_load_n(&s.boxes[before].next, __ATOMIC_RELAXED) : State::kNone;
  if (slot != State::kNone && std::memcmp(s.boxes[slot].words, w, sizeof(s.words)) == 0) [[likely]] {
    ++s.followed;
  } else {
    const recorded_view::Places places = name.Places();
    const u32 count = PlacesOfName();
    slot = places.Find(count, [&](u32 at) { return std::memcmp(s.boxes[at].words, w, sizeof(s.words)) == 0; });
    if (slot == State::kNone) {
      s.slot = places.ForNew(count, [&](u32 at) { return s.boxes[at].words[0] ? frame - s.boxes[at].used : ~0u; });
      if (s.slot == State::kNone)
        return Not(kNoPlace, pass, kUnboxed);  // all in use
      s.wanted = true;
      return Not(kNoBox, pass, kUnboxed);
    }
    if (before != State::kNone)
      __atomic_store_n(&s.boxes[before].next, slot, __ATOMIC_RELAXED);
  }
  Box &box = s.boxes[slot];
  s.last = slot;
  if (const u32 next = __atomic_load_n(&box.next, __ATOMIC_RELAXED); next != State::kNone) {
    __builtin_prefetch(&s.boxes[next]);
    __builtin_prefetch(&s.boxes[next].box);
  }
  __atomic_store_n(&box.used, frame, __ATOMIC_RELAXED);
  if (s.program->Put()) [[unlikely]]
    return OutsideByRows(device_state, call, replay, *vs, box, slot, pass, counting);
  if (box.state != 1) {
    s.slot = slot;
    s.wanted = box.state == 0;
    return box.state == 0 ? Not(kNoBox, pass, kUnboxed) : Not(kNever, pass, kBoxless);
  }
  if (s.program->uses_w && !box.w_is_one) [[unlikely]]
    return Not(kNever, pass, kBoxless);
  ++pass.count[kLooked];
  ++pass.tested;  // (only draws with a box: while they were still being made, every view looked as if nothing was ever outside it)
  ++s.tested;
  const FloatConstants constants = DrawFloatConstants(device_state, replay, false);
  const auto constant = [&](u32 r) {
#if defined(__aarch64__)
    return view_box::V4(vreinterpretq_f32_u8(vrev32q_u8(vld1q_u8(constants.Register(r)))));
#else
    float v[4];
    for (u32 i = 0; i < 4; ++i) {
      const u32 word = __builtin_bswap32(Raw(constants.Register(r), i * 4));
      std::memcpy(&v[i], &word, 4);
    }
    return view_box::V4{v[0], v[1], v[2], v[3]};
#endif
  };
  const u32 counts = SidesThatCount(dev);
  static const bool check = REXCVAR_GET(renut_view_cull_check);
  float how_far[7];
  // banjo-nx (2026-12-30): a program that is a matrix's rows without going through its instructions (Program::rows). With the check on both
  // ways are gone, and the report says how often they differ.
  const position_program::Program &program = *s.program;
  u32 sides = 0;
  if (program.rows) [[likely]]
    sides = SidesByRows(program, box.box, [&](u32 r) __attribute__((always_inline)) { return constants.Register(r); }) & counts;
  if (!program.rows || check) [[unlikely]] {
    const u32 by_program = view_box::SidesPast(program, box.box, constant, [](u32) { return false; },  // (none by a bool is kept: ViewProgramOf)
                                               check ? how_far : nullptr) & counts;
    s.rows_differ += program.rows && by_program != sides;
    s.rows_alone += program.rows && (sides & ~by_program);
    if (!program.rows)
      sides = by_program;
  }
  if (check && s.told) [[unlikely]] {
    --s.told;
    RGPU_INFO("[view cull] {} vertices of {:016X} at {:08X}: past {:02X}; most of w+x {:.4g}, w-x {:.4g}, w+y {:.4g}, w-y {:.4g}, w {:.4g}, z {:.4g}, "
              "w-z {:.4g}; box {:.4g} {:.4g} {:.4g} +- {:.4g} {:.4g} {:.4g}",
              call.count, vs->hash, target, sides, how_far[0], how_far[1], how_far[2], how_far[3], how_far[4], how_far[5], how_far[6], box.box.center[0],
              box.box.center[1], box.box.center[2], box.box.extent[0], box.box.extent[1], box.box.extent[2]);
  }
  s.answer = sides ? 2 : 1;
  if (!sides)
    return false;
  // Outside. Is the box this draw's still?
  if (g_chain_hint.fields & kFieldTargets)  // (a pass's first draw is made whatever it shows: what it does to the targets stays)
    return Not(kNewTargets);
  if (!vs->draw_summary.known || vs->draw_summary.exports)
    return Not(kShader);
  if (const Memory memory = MemoryOf(box, call); memory == Memory::kWritten) {
    ++s.rewritten;
    box.state = ++box.tries > 12 ? 2 : 0;
    s.slot = slot;
    s.wanted = box.state == 0;
    return false;
  } else if (memory == Memory::kExported) {
    return false;
  }
  ++pass.count[kLeftOut];
  ++pass.outside;
  pass.indices += std::min(call.count, 65536u);
  ++s.outside;
  s.outside_indices += call.count;
  if (check) [[unlikely]] {
    s.checked = true;
    return false;
  }
  return true;
}

// banjo-nx (2026-12-30, banjo_renut_view_cull_recorded / A/B 4110): the same look by the thread that records the draw: some 2,000 of Showdown
// Town's draws a frame come to a box, 430 instructions each on the main thread, and four in seven of them are drawn all the same. What it may go by:
// - 'words', the device as its last op saw it: what the replay of the recording puts together again to the last bit. (A replay with words of the
//   running device goes by another loop, which asks for itself.)
// - 'device': the constants themselves, but only of groups that this recording has set ('vs_set'): the rest are the running device's at the replay.
// - no shader record: it may be gone by now. A box names its shader's program, and the replay compares the shader itself.
// The answer is a word for the draw's op (recorded_view_rule.h). kDrawn is never wrong; it costs what the draw costs. One such answer in 64 is
// left to the replay all the same, which makes a box anew whose memory was written.
// banjo-nx (2026-12-30): of copies, or of vertices on bones: the sides that all of it is past; 'known' false: the replay has to ask.
// The rows of the copies are constants of this recording. The bones are read where they lie now; the replay reads them again (LeftOutAsRecorded).
[[gnu::noinline]] u32 RecordedByRows(recorded_view::Device &v, const u8 *words, const u8 *device, const position_program::Program &program, const Box &box,
                                     uint64_t vs_set, bool &known) {
  using V = recorded_view::Device;
  known = false;
  const view_bones::BoneBox *const boxes = g_bone_boxes.load(std::memory_order_acquire);
  const u32 first = box.bones.first, count = box.bones.count, reach = box.bones.reach;
  if (!boxes || !count || count > Bones::kBoxes || first > Bones::kBoxes - count)  // (the box is being changed)
    return 0;
  constexpr u32 kConstants = u32(offsetof(d3d::Device, m_Constants)) + u32(offsetof(d3d::Constants, VertexShaderF));
  const auto groups = [](u32 from, u32 to) { return ~uint64_t(0) >> (from / 4) & ~uint64_t(0) << (63 - to / 4); };  // (of four registers, both among them)
  uint64_t needs = 0;
  for (u32 k = 0; k < (program.has_z ? 4u : 3u); ++k)
    needs |= groups(program.row[k], program.row[k]);
  const u8 *rows = device + kConstants;
  const bool copies = program.copies.on;
  if (copies) {
    if (reach > 256 * 16 || reach < 16)
      return 0;
    needs |= groups(program.copies.scale, program.copies.scale) | groups(program.copies.base, reach / 16 - 1);
    u32 scale[3];
    ScaleOf(program.copies, rows + program.copies.scale * 16, scale);
    if (std::memcmp(scale, box.bones.scale, sizeof(scale)) != 0)
      return 0;
  }
  if ((vs_set & needs) != needs)
    return 0;
  if (!copies) {
    u32 address, size;
    rows = BonesOf(words, program, reach, address, size);
    if (!rows || !v.readable.Has(uintptr_t(rows), reach, PageAccessGeneration(), [&](uintptr_t p, size_t bytes) {
          return GuestBytesReadableAsk(reinterpret_cast<const u8 *>(p), bytes, false, false, 0);
        }))
      return 0;
  }
  known = true;
  u32 looked = 0;
  const auto row = [&](u32 k) { return view_box::Row(device + kConstants + program.row[k] * 16, program.bytes); };
  const u32 sides = view_bones::SidesPastBones(boxes + first, count, rows, reach, row(0), row(1), row(2), program.has_z ? row(3) : view_box::V4{},
                                               program.has_z, program.z_plus, SidesThatCount(*reinterpret_cast<const d3d::Device *>(words)), &looked);
  const u32 kind = copies ? 0 : 3;
  ++v.count[V::kCopies + kind];
  v.count[V::kCopiesOutside + kind] += sides != 0;
  v.count[V::kCopiesAsked + kind] += looked;
  return sides;
}
// Whether this recording has set the constant by which copies are told apart, to what the box was made with.
inline bool CopiesAsBoxed(const u8 *device, const position_program::Program &program, const Box &box, uint64_t vs_set) {
  constexpr u32 kConstants = u32(offsetof(d3d::Device, m_Constants)) + u32(offsetof(d3d::Constants, VertexShaderF));
  if (!(vs_set >> (63 - program.copies.scale / 4) & 1))
    return false;
  u32 scale[3];
  ScaleOf(program.copies, device + kConstants + program.copies.scale * 16, scale);
  return std::memcmp(scale, box.bones.scale, sizeof(scale)) == 0;
}
// banjo-nx (2026-12-30, range_cull.inl): a draw that is past no side whole, and is to be drawn as 'view' says: which of its ranges are. 'box', 'version': its box's; the
// rows are constants of this recording (Recorded, RecordedByRows asked for them). recorded_view::kInParts: 'cut' has the pieces; else 'view'.
[[gnu::noinline]] u32 RecordedRanges(recorded_view::Device &v, const u8 *words, const u8 *device, const DrawCall &call, const position_program::Program &program, const Box &box,
                                     u32 slot, u32 version, u32 view, recorded_view::Cut &cut) {
  using V = recorded_view::Device;
  const index_ranges::Table *const table = range_cull::g_table.load(std::memory_order_acquire);
  const bool twin = recorded_view::IsTwin(view), copies = program.copies.on;
  if (!table || !range_cull::KindOn(copies, twin, banjo::renut_gpu::g_ab_off.load(std::memory_order_relaxed)))
    return view;
  const index_ranges::Table::Found of = table->Find(slot);
  if (!of.count || of.twin != twin) {
    ++v.count[V::kNoRanges];
    return view;
  }
  constexpr u32 kConstants = u32(offsetof(d3d::Device, m_Constants)) + u32(offsetof(d3d::Constants, VertexShaderF));
  const u8 *const constants = device + kConstants;
  const auto row = [&](u32 k) { return view_box::Row(constants + program.row[k] * 16, program.bytes); };
  const index_ranges::Planes planes = index_ranges::PlanesOf(row(0), row(1), row(2), program.has_z ? row(3) : view_box::V4{}, program.has_z, program.z_plus,
                                                             SidesThatCount(*reinterpret_cast<const d3d::Device *>(words)));
  const auto center = [](const auto &b) { return view_box::V4{b.center[0], b.center[1], b.center[2], 1.0f}; };
  const auto extent = [](const auto &b) { return view_box::V4{b.extent[0], b.extent[1], b.extent[2], 0.0f}; };
  bool some;
  if (!copies) {
    const u32 crossed = index_ranges::Crossed(planes, center(box.box), extent(box.box));
    ++v.count[crossed ? V::kRangesAsked : V::kInside];
    if (!crossed)
      return view;
    some = index_ranges::Choose(of.ranges, of.count, [&](u32 i) __attribute__((always_inline)) {
      const index_ranges::Range &r = of.ranges[i];
      return index_ranges::Past(planes, center(r), extent(r), crossed) != 0;
    }, cut);
  } else {
    const u32 reach = std::min(box.bones.reach, 256u * 16u);
    u32 last = ~0u;
    index_ranges::Planes own = planes;
    ++v.count[V::kRangesAsked];
    some = index_ranges::Choose(of.ranges, of.count, [&](u32 i) __attribute__((always_inline)) {
      const index_ranges::Range &r = of.ranges[i];
      const u32 first = __atomic_load_n(&r.row, __ATOMIC_RELAXED);
      if (first >= 256 || (first + 3) * 16 > reach) [[unlikely]]  // (the box or the ranges are being changed)
        return false;
      if (first != last) {
        const u8 *const at = constants + first * 16;
        own = index_ranges::Through(planes, view_bones::KeptRow(at), view_bones::KeptRow(at + 16), view_bones::KeptRow(at + 32));
        last = first;
      }
      return index_ranges::Past(own, center(r), extent(r), own.sides) != 0;
    }, cut);
  }
  v.count[V::kRangesLooked] += of.count;
  if (!some)
    return view;
  ++v.count[V::kParts];
  cut.view = view;
  cut.box = recorded_view::Outside(slot, version);
  cut.serial = of.serial;
  cut.twin = twin;
  cut.copies = copies;
  return recorded_view::kInParts;
}
[[gnu::noinline]] u32 Recorded(recorded_view::Device &v, const u8 *words, const u8 *device, const DrawCall &call, uint64_t vs_set, u32 shader,
                               u32 generation, recorded_view::Cut &cut) {
  using V = recorded_view::Device;
  Box *const boxes = g_boxes.load(std::memory_order_acquire);
  if (!boxes) [[unlikely]]
    return recorded_view::kAsk;
  if (++v.draws >= 4096) [[unlikely]] {
    v.draws = 0;
    for (u32 i = 0; i < V::kCounts; ++i)
      g_recorded_count[i].fetch_add(std::exchange(v.count[i], 0), std::memory_order_relaxed);
  }
  const auto answer = [&](V::Count why, u32 view) {
    ++v.count[why];
    return view;
  };
  const u32 before = std::exchange(v.box, State::kNone);
  if (!Triangles(call))
    return answer(V::kNever, recorded_view::kDrawn);
  if (call.own_declaration) [[unlikely]]  // (the replay takes note of those)
    return answer(V::kNoBox, recorded_view::kAsk);
  if (shader != v.shader || generation != v.shader_generation) {
    v.shader = shader;
    v.shader_generation = generation;
    v.unread = shader > recorded_shaders::kNoShader && generation && g_unread.Has(shader, generation);
  }
  if (v.unread)
    return answer(V::kUnread, recorded_view::kDrawn);
  const u32 target = TargetOf(words), mixed = target ^ target >> 16;
  recorded_view::Pass &pass = v.passes[(mixed ^ mixed >> 8 ^ mixed >> 4) & 3];
  const d3d::Device &dev = *reinterpret_cast<const d3d::Device *>(words);
  const bool rests = pass.Rests(target), alone = DepthTwinsOn() && DepthAlone(words, dev) && banjo::renut_gpu::g_ab_off.load(std::memory_order_relaxed) != 4342;
  if (rests && !alone)
    return answer(V::kResting, recorded_view::kDrawn);
  if (ScreenSpace(dev))
    return answer(V::kNever, recorded_view::kDrawn);
  // Its box: the one behind the draw before's, else by the words. The version is read before anything else of a box.
  const DeviceName name = NameOf(words, call);
  u32 version = 0;
  const bool every = EveryOn(banjo::renut_gpu::g_ab_off.load(std::memory_order_relaxed));
  const auto is = [&](u32 at) __attribute__((always_inline)) {
    version = __atomic_load_n(&boxes[at].version, __ATOMIC_ACQUIRE);
    return name.Of(boxes[at].words);
  };
  u32 slot = before < State::kBoxes ? __atomic_load_n(&boxes[before].next, __ATOMIC_RELAXED) : State::kNone;
  if (slot >= State::kBoxes || !is(slot)) {
    slot = name.Places().Find(PlacesOfName(), is);
    if (slot == State::kNone)
      return rests ? answer(V::kResting, recorded_view::kDrawn) : answer(V::kNoBox, recorded_view::kAsk);
    if (before < State::kBoxes)
      __atomic_store_n(&boxes[before].next, slot, __ATOMIC_RELAXED);
  }
  Box &box = boxes[slot];
  v.box = slot;
  if (const u32 next = __atomic_load_n(&box.next, __ATOMIC_RELAXED); next < State::kBoxes) {
    __builtin_prefetch(&boxes[next]);
    __builtin_prefetch(&boxes[next].box);
  }
  if (const u32 frame = u32(__atomic_load_n(&g_texture_frame, __ATOMIC_RELAXED)); __atomic_load_n(&box.used, __ATOMIC_RELAXED) != frame)
    __atomic_store_n(&box.used, frame, __ATOMIC_RELAXED);  // (so that the replay does not give its place away)
  const position_program::Program *const program = __atomic_load_n(&box.program, __ATOMIC_RELAXED);
  u32 to_draw = recorded_view::kDrawn;  // banjo-nx (2026-12-30): or with the box's other indices
  if (alone && __atomic_load_n(&box.twin, __ATOMIC_ACQUIRE) && box.state == 1 && program &&
      (!program->copies.on || CopiesAsBoxed(device, *program, box, vs_set))) {
    to_draw = recorded_view::Twin(slot, version);
    ++v.count[V::kTwins];
  }
  if (rests)
    return answer(V::kResting, to_draw);
  const auto drawn = [&](V::Count why) {
    return ++v.count[why] % 64 ? to_draw : answer(V::kAgain, recorded_view::kAsk);
  };
  const auto seen = [&]() __attribute__((always_inline)) {  // banjo-nx (2026-12-30, range_cull.inl): some of it, that is
    const u32 view = drawn(V::kLooked);
    return view != recorded_view::kAsk && call.count >= index_ranges::kFewest && RangesOn()
               ? RecordedRanges(v, words, device, call, *program, box, slot, version, view, cut)
               : view;
  };
  if (box.state == 2)
    return drawn(V::kNever);
  if (box.state != 1 || !program)
    return answer(V::kNoBox, recorded_view::kAsk);
  if (program->Put()) {
    if (!program->rows || !KindOn(*program, banjo::renut_gpu::g_ab_off.load(std::memory_order_relaxed)))
      return drawn(V::kNever);
    bool known;
    const u32 past = RecordedByRows(v, words, device, *program, box, vs_set, known);
    if (!known)
      return answer(V::kNoConstant, recorded_view::kAsk);
    pass.LookedByRows(past != 0, call.count, every);
    return past ? answer(V::kOutside, recorded_view::Outside(slot, version)) : program->copies.on ? seen() : drawn(V::kLooked);
  }
  if (program->uses_w && !box.w_is_one)
    return drawn(V::kNever);
  if (!program->rows)  // (800 instructions: seldom, and the replay's)
    return answer(V::kNoRows, recorded_view::kAsk);
  uint64_t needs = 0;
  for (u32 k = 0; k < (program->has_z ? 4u : 3u); ++k)
    needs |= uint64_t(1) << (63 - program->row[k] / 4);
  if ((vs_set & needs) != needs)
    return answer(V::kNoConstant, recorded_view::kAsk);
  constexpr u32 kConstants = u32(offsetof(d3d::Device, m_Constants)) + u32(offsetof(d3d::Constants, VertexShaderF));
  const u32 sides = SidesByRows(*program, box.box, [&](u32 r) __attribute__((always_inline)) { return device + kConstants + r * 16; }) & SidesThatCount(dev);
  pass.Looked(sides != 0, call.count, every);
  if (!sides)
    return seen();
  return answer(V::kOutside, recorded_view::Outside(slot, version));
}
// Whether all the bones of a draw's box are past a side still, as they are now that it is drawn (the game may have written them behind the
// recording, and what the GPU is still to write nobody can say).
[[gnu::noinline]] bool BonesOutside(const u8 *device_state, const ReplayConstants &replay, const Box &box) {
  const position_program::Program &program = *box.program;
  u32 address, size;
  const u8 *const rows = BonesOf(device_state, program, box.bones.reach, address, size);
  if (!rows || !GuestBytesReadable(rows, box.bones.reach, true) ||
      (AnyPendingExports() && PendingExportSlotsMemo(kExportAnswerCopy + ((program.skin.fetch - 64) & 31), address, size)))
    return false;
  const FloatConstants constants = DrawFloatConstants(device_state, &replay, false);
  const auto row = [&](u32 k) { return view_box::Row(constants.Register(program.row[k]), program.bytes); };
  return view_bones::SidesPastBones(&g_bones.boxes[box.bones.first], box.bones.count, rows, box.bones.reach, row(0), row(1), row(2),
                                    program.has_z ? row(3) : view_box::V4{}, program.has_z, program.z_plus,
                                    SidesThatCount(*reinterpret_cast<const d3d::Device *>(device_state))) != 0;
}
// banjo-nx (2026-12-30): whether the box that a recording's word names is this draw's, as it was then: kNotCount, or what is another.
[[gnu::always_inline]] inline NotAsRecorded AsRecorded(Box &box, const DrawCall &call, const ReplayConstants &replay, u32 view) {
  if (!recorded_view::SameVersion(view, box.version) || box.state != 1)
    return kNotBox;
  if (Counted())
    return kNotQuery;
  ShaderPair named;
  const ShaderRecord *const vs = replay.shaders && RecordedShadersOf(replay.shaders, replay.shader_generation, named)
                                     ? named.vs
                                     : FindShaderLocked(box.words[0], RecordKind::VertexShader);
  // (Of the box's shader Make knew that it exports nothing.)
  if (!vs || !vs->entry || u32(vs->hash) != box.words[9] || u32(vs->hash >> 32) != box.words[10] || DeclarationName(*vs, box.words[1]) != box.words[11])
    return kNotShader;
  return MemoryOf(box, call) == Memory::kSame ? kNotCount : kNotMemory;
}
// Whether a draw that its recording found outside ('view': its op's word) is left out: what the recording could not know is asked here. No: the
// draw goes the way of one whose recording said nothing. 'first': it may be a pass's first draw, or draws of others came before it.
[[gnu::noinline]] bool LeftOutAsRecorded(const u8 *device_state, const DrawCall &call, const ReplayConstants &replay, u32 view, bool first) {
  State &s = g_cull;
  const auto no = [&](NotAsRecorded why) {
    ++s.recorded_not[why];
    return false;
  };
  if (first)
    return no(kNotTargets);
  Box &box = s.boxes[recorded_view::BoxOf(view)];
  if (const NotAsRecorded why = AsRecorded(box, call, replay, view); why != kNotCount)
    return no(why);
  if (box.program->Put()) {  // banjo-nx (2026-12-30)
    if (box.program->skin.influences && !BonesOutside(device_state, replay, box)) {
      ++s.recorded_moved;
      return no(kNotMemory);
    }
    ++s.recorded_kind[!box.program->copies.on];
    s.recorded_kind_indices[!box.program->copies.on] += call.count;
  }
  __atomic_store_n(&box.used, u32(TextureFrameLocked()), __ATOMIC_RELAXED);
  ++s.recorded_out;
  s.recorded_indices += call.count;
  return true;
}
std::unordered_map<u32, depth_twins::Job> g_range_jobs;  // what the ranges were made of, for the verify
// banjo-nx (2026-12-30, banjo_gpu7_index_ranges_verify): the pieces of a draw against its mesh as it is now and the constants it is drawn with.
[[gnu::cold, gnu::noinline]] void VerifyParts(const u8 *device_state, const ReplayConstants &replay, const recorded_view::Cut &cut) {
  range_cull::State &r = range_cull::g_state;
  const auto kept = g_range_jobs.find(recorded_view::BoxOf(cut.box));
  if (kept == g_range_jobs.end())
    return;
  const depth_twins::Job &j = kept->second;
  const position_program::Program &program = *j.program;
  depth_twins::Keys keys;
  const FloatConstants constants = DrawFloatConstants(device_state, &replay, false);
  view_box::V4 row[4] = {};
  for (u32 k = 0; k < (program.has_z ? 4u : 3u); ++k)
    row[k] = view_box::Row(constants.Register(program.row[k]), program.bytes);
  const auto dot = [](view_box::V4 a, const double (&b)[3]) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2] + a[3]; };
  const bool same = depth_twins::KeysOf(j, keys) && j.listed.size() / 3 == cut.count / 3 &&
                    index_ranges::AllPast(cut, SidesThatCount(*reinterpret_cast<const d3d::Device *>(device_state)) & (program.has_z ? 127u : 31u),
                                          [&](u32 i, float(&p)[3], u32 &of) { return depth_twins::CornerOf(j, keys, j.listed[i], p, of); },
                                          [&](const float(&p)[3], u32 of, double(&to)[4]) {
                                            double at[3] = {p[0], p[1], p[2]};
                                            if (program.copies.on) {
                                              const double from[3] = {p[0], p[1], p[2]};
                                              for (u32 k = 0; k < 3; ++k)
                                                at[k] = dot(view_bones::KeptRow(constants.Register(of + k)), from);
                                            }
                                            for (u32 k = 0; k < 4; ++k)
                                              to[k] = dot(row[k], at);
                                            to[3] += program.z_plus;
                                          });
  ++r.compared;
  if (!same && ++r.differ <= 16)
    RGPU_WARN("[renut] banjo_gpu7_index_ranges_verify: box {} ({} indices, {} left out{}{}): a triangle that is left out is not past a side", recorded_view::BoxOf(cut.box), cut.count,
              cut.left, cut.twin ? ", a twin's list" : "", cut.copies ? ", copies" : "");
}
// Before a draw that its recording made pieces of: it is drawn in them (range_cull::g_draw) if all is as it was then. Else whole.
[[gnu::noinline]] void InPart(const u8 *device_state, const DrawCall &call, const ReplayConstants &replay, const recorded_view::Cut &cut) {
  range_cull::State &r = range_cull::g_state;
  const int ab = banjo::renut_gpu::g_ab_off_plain;
  if (!range_cull::KindOn(cut.copies, cut.twin, ab) || (cut.twin && ab == 4343)) {  // (4343: the twins' lists are in the game's order in that half, and the ranges are of the other)
    ++r.not_taken[range_cull::kNotHalf];
    return;
  }
  const u32 slot = recorded_view::BoxOf(cut.box);
  Box &box = g_cull.boxes[slot];
  if (r.table->Serial(slot) != cut.serial) {
    ++r.not_taken[range_cull::kNotRanges];
    return;
  }
  if (const NotAsRecorded why = AsRecorded(box, call, replay, cut.box); why != kNotCount) [[unlikely]] {
    ++r.not_taken[why == kNotBox ? range_cull::kNotBox : why == kNotQuery ? range_cull::kNotQuery : why == kNotShader ? range_cull::kNotShader : range_cull::kNotMemory];
    // (Written since: the box is made anew behind the next draw, and its ranges with it; one that is written again and again keeps its box and loses them.)
    if (why == kNotMemory && !AnyPendingExports()) {
      ++r.written;
      depth_twins::Drop(slot);
      if (box.tries < 8) {
        ++box.tries;
        box.twin = 0;
        box.state = 0;
        recorded_view::Changed(box.version);
      } else if (box.twin) {
        box.twin = 0;
        recorded_view::Changed(box.version);
      }
    }
    return;
  }
  range_cull::g_draw = &cut;
  static const bool verify = REXCVAR_GET(banjo_gpu7_index_ranges_verify);
  if (verify && r.taken % 4 == 0) [[unlikely]]
    VerifyParts(device_state, replay, cut);
}
// A draw of which its recording said that it is to be drawn: only what the draws left out before it left behind is handed on.
[[maybe_unused, gnu::always_inline]] inline void Seen() {
  uint64_t raw;
  Take(raw);
  g_cull.last = State::kNone;
}
// banjo_renut_view_cull_recorded_verify: the replay's own look has been taken as well.
[[maybe_unused, gnu::cold, gnu::noinline]] void Compare(u32 view, const DrawCall &call) {
  State &s = g_cull;
  const bool out = std::exchange(s.proven, false);
  if (view == recorded_view::kAsk || !s.answer)
    return;
  ++s.compared;
  s.missed += view == recorded_view::kDrawn && s.answer == 2;
  if (!out || s.answer == 2)
    return;
  if (++s.wrong <= 16)
    RGPU_WARN("[view cull] {} vertices or indices of a shader at {:08X} lie outside for their recording (box {}), and inside at the replay",
              call.count, s.words[0], recorded_view::BoxOf(view));
}

using view_bones::HalfFloat;
// The host attribute's first four components as the vertex shader gets them.
bool HostFloats(plume::RenderFormat format, const u8 *p, float (&out)[4]) {
  using F = plume::RenderFormat;
  const auto s16 = [&](u32 i) { int16_t v; std::memcpy(&v, p + i * 2, 2); return float(v); };
  const auto u16_ = [&](u32 i) { uint16_t v; std::memcpy(&v, p + i * 2, 2); return float(v); };
  out[0] = out[1] = out[2] = 0.0f;
  out[3] = 1.0f;
  switch (format) {
  case F::R32_FLOAT: std::memcpy(out, p, 4); return true;
  case F::R32G32_FLOAT: std::memcpy(out, p, 8); return true;
  case F::R32G32B32_FLOAT: std::memcpy(out, p, 12); return true;
  case F::R32G32B32A32_FLOAT: std::memcpy(out, p, 16); return true;
  case F::R16G16B16A16_SNORM: for (u32 i = 0; i < 4; ++i) out[i] = std::max(s16(i) / 32767.0f, -1.0f); return true;
  case F::R16G16B16A16_SSCALED: for (u32 i = 0; i < 4; ++i) out[i] = s16(i); return true;
  case F::R16G16B16A16_UNORM: for (u32 i = 0; i < 4; ++i) out[i] = u16_(i) / 65535.0f; return true;
  case F::R16G16B16A16_USCALED: for (u32 i = 0; i < 4; ++i) out[i] = u16_(i); return true;
  // banjo-nx (2026-12-30): most of Nuts & Bolts' meshes; without these their boxes were refused for good.
  case F::R16G16B16A16_FLOAT: for (u32 i = 0; i < 4; ++i) out[i] = HalfFloat(uint16_t(p[i * 2] | p[i * 2 + 1] << 8)); return true;
  case F::R16G16_FLOAT: for (u32 i = 0; i < 2; ++i) out[i] = HalfFloat(uint16_t(p[i * 2] | p[i * 2 + 1] << 8)); return true;
  case F::R16G16_SNORM: for (u32 i = 0; i < 2; ++i) out[i] = std::max(s16(i) / 32767.0f, -1.0f); return true;
  case F::R16G16_UNORM: for (u32 i = 0; i < 2; ++i) out[i] = u16_(i) / 65535.0f; return true;
  case F::R8G8B8A8_UNORM: for (u32 i = 0; i < 4; ++i) out[i] = float(p[i]) / 255.0f; return true;
  default: return false;
  }
}

}  // namespace view_cull
// banjo-nx (2026-12-30, range_cull.inl): the corners of a list by the keys that its thread told them apart by (depth_twins.inl KeysOf).
bool depth_twins::CornerOf(const Job &j, const Keys &keys, u32 index, float (&p)[3], u32 &row) {
  const u8 *const key = keys(index);
  float at[4];
  if (!j.from) {
    if (!view_cull::HostFloats(j.of[0].host_format, key, at))
      return false;
    p[0] = at[0], p[1] = at[1], p[2] = at[j.program->third];
    row = 0;
    return true;
  }
  std::memcpy(&row, key, 4);
  view_bones::CopyPosition(j.copies, key + 4, at);
  const float three[3] = {at[0], at[1], at[j.program->third]};
  for (u32 k = 0; k < 3; ++k)  // (as Maker::Into)
    p[k] = j.copies.from[k] < 3 ? three[j.copies.from[k]] : 1.0f;
  return true;
}
void depth_twins::MakeRanges(Job &j, const Keys &keys, const std::vector<u32> &list) {
  index_ranges::Make(u32(list.size()), [&](u32 i, float(&p)[3], u32 &row) { return CornerOf(j, keys, list[i], p, row); }, j.ranges);
  static const bool keep = REXCVAR_GET(banjo_gpu7_index_ranges_verify);
  if (keep) [[unlikely]]
    j.listed = list;
}
namespace view_cull {
// banjo-nx (2026-12-30): what a maker made, into the table of all such boxes.
void KeepBoxes(view_bones::Maker &maker, Box &box) {
  static std::vector<view_bones::BoneBox> made;
  maker.Finish(made);
  Bones &b = g_bones;
  if (!b.boxes) {
    b.boxes = std::make_unique<view_bones::BoneBox[]>(Bones::kBoxes);
    g_bone_boxes.store(b.boxes.get(), std::memory_order_release);
  }
  if (b.used + made.size() > Bones::kBoxes) {
    State &s = g_cull;
    for (u32 i = 0; i < State::kBoxes; ++i)
      if (Box &other = s.boxes[i]; &other != &box && other.state == 1 && other.program && other.program->Put()) {
        other.state = 0;
        recorded_view::Changed(other.version);
      }
    b.used = 0;
    ++b.emptied;
  }
  std::copy(made.begin(), made.end(), b.boxes.get() + b.used);
  box.bones = {b.used, u32(made.size()), maker.Reach(), {}};
  b.used += u32(made.size());
  ++b.made;
}

// The boxes of the copies that a draw's indices name, one for each. The shader fetches the vertex by itself, from stream 0's buffer (Copies::fetch), so
// no declaration has a word in it. 'first' and 'bytes': the memory that was read. 0, or why there are none; kLater: not now.
constexpr u32 kLater = ~0u;
[[gnu::noinline]] u32 MakeOfCopies(const u8 *device_state, const ReplayConstants *replay, const position_program::Program &program, const DrawCall &call,
                                   u32 marker, uint64_t now, Box &box, const u8 *&first, u32 &bytes) {
  const position_program::Copies &copies = program.copies;
  view_bones::Maker maker(program);
  if (!maker.Order() || copies.fetch != d3d::kFirstVertexFetchIndex + d3d::StreamFetchIndex(0))
    return 1;
  const GuestDevice device(device_state);
  const u32 w0 = device.VertexFetchWord(copies.fetch, 0), w1 = device.VertexFetchWord(copies.fetch, 1);
  const u32 address = w0 & ~3u, size = std::min(w1 & 0x3FFFFFCu, kMaxFetchCopyBytes);
  if (!address || address >= 0x20000000u || (w1 & 3) != 2)
    return 2;
  const u8 *const kept = DrawFloatConstants(device_state, replay, false).Register(copies.scale);
  float scale[4];
  for (u32 i = 0; i < 4; ++i)
    scale[i] = std::bit_cast<float>(__builtin_bswap32(Raw(kept, i * 4)));
  static std::vector<std::pair<u32, u32>> named;  // vertex and row
  named.clear();
  u32 lo = ~0u, hi = 0;
  for (const u32 i : g_indices) {
    if (i == marker)
      continue;
    u32 vertex, row;
    if (!view_bones::CopyOf(copies, scale, i + u32(call.base_vertex), vertex, row))
      return 3;
    named.emplace_back(vertex, row);
    lo = std::min(lo, vertex);
    hi = std::max(hi, vertex);
  }
  const u32 stride = copies.stride * 4u, length = view_bones::PositionBytes(copies);
  if (named.empty() || hi - lo > 65535 || (uint64_t(hi) * stride + copies.offset * 4u + length) > size)
    return 4;
  std::sort(named.begin(), named.end());
  named.erase(std::unique(named.begin(), named.end()), named.end());
  first = GuestPhysicalPtr<const u8>(address) + size_t(lo) * stride;
  bytes = (hi - lo) * stride + copies.offset * 4u + length;
  if (GuestReadablePrefix(first, bytes, false) != bytes || !PagesClean(first, bytes, now))
    return kLater;
  for (const auto &[vertex, row] : named) {
    float p[4];
    view_bones::CopyPosition(copies, first + size_t(vertex - lo) * stride + copies.offset * 4u, p);
    if (const auto took = maker.AddCopy(p, row); took != view_bones::Maker::Why::Taken)
      return 8 + u32(took);
  }
  KeepBoxes(maker, box);
  ScaleOf(copies, kept, box.bones.scale);
  return 0;
}

// banjo-nx (2026-12-30): the boxes of a mesh whose vertices hang on bones, one for each bone (view_bones.h). 'host': the positions as 'position' has
// them, of vertices lo to lo + count - 1, the first at 'vertices'; g_indices: the draw's, 'marker' between two strips. 0, or why there are none.
[[gnu::noinline]] u32 MakeOnBones(const VertexDeclarationRecord &declaration, const position_program::Program &program, const DrawCall &call,
                                  const StreamSource &src, const u8 *positions, const HostVertexElement &position, const u8 *vertices, u32 lo, u32 count,
                                  u32 marker, Box &box) {
  const position_program::Skin &skin = program.skin;
  view_bones::Maker maker(program);
  if (!maker.Order())
    return 1;
  // The numbers and the weights: two attributes of stream 0.
  HostVertexElement of[2];
  std::vector<u8> host[2];
  for (u32 k = 0; k < 2; ++k) {
    const u32 attribute = k ? skin.influence[0].weight : skin.influence[0].number;
    for (u32 i = 1; i < skin.influences; ++i)
      if ((k ? skin.influence[i].weight : skin.influence[i].number) != attribute)
        return 1;
    const HostVertexElement *found = nullptr;
    for (const HostVertexElement &e : declaration.layout.streams[0].elements)
      if ((u32(e.usage) << 4 | e.usage_index) == attribute)
        found = &e;
    if (!found || found->host_size > 16)
      return 2;
    of[k] = *found;
    of[k].host_offset = 0;
    host[k].resize(size_t(count) * 16);
    ConvertVertices(&of[k], 1, 16, vertices, src.stride, count, src.endian, host[k].data());
  }
  std::vector<bool> seen(count, false);
  u32 why = 0;
  const auto add = [&](u32 i) {
    if (seen[i - lo])
      return true;
    seen[i - lo] = true;
    float p[4], v[2][4];
    if (!HostFloats(position.host_format, positions + size_t(i - lo) * 16, p) || !HostFloats(of[0].host_format, host[0].data() + size_t(i - lo) * 16, v[0]) ||
        !HostFloats(of[1].host_format, host[1].data() + size_t(i - lo) * 16, v[1])) {
      why = 3;
      return false;
    }
    using Why = view_bones::Maker::Why;
    const Why took = maker.Add(p, [&](u8 attribute) { return attribute == skin.influence[0].number ? v[0] : v[1]; });
    if (took != Why::Taken)
      why = 8 + u32(took);
    return took == Why::Taken;
  };
  if (call.indexed) {
    for (const u32 i : g_indices)
      if (i != marker && !add(i))
        return why;
  } else {
    for (u32 i = lo; i < lo + count; ++i)
      if (!add(i))
        return why;
  }
  KeepBoxes(maker, box);
  return 0;
}

// banjo-nx (2026-12-30, banjo_gpu3_twin_count; depth_twin.h): how often the vertex shader runs for the draws that write depth alone, and how often it
// would with other indices for the same triangles. Diagnostics: no draw is another.
struct Twins {
  struct Of {  // a box's draw
    u32 now = 0, same = 0, order = 0, order_alone = 0;  // the shader's runs: as it is; with one vertex for all that are the same; the triangles in another order too; that alone
    bool counted = false;
  };
  struct Count {
    u32 size = 0;
    uint64_t draws = 0, indices = 0, now = 0, same = 0, order = 0, order_alone = 0, other = 0, other_indices = 0, not_ordered = 0;
  };
  std::unique_ptr<Of[]> of;
  Count counts[16];
  uint64_t meshes = 0, bytes = 0, triangles = 0, same_ns = 0, order_ns = 0;
};
Twins g_twins;
// 'key'(index): the 'bytes' bytes of its vertex that make the position; the draw's indices are in g_indices.
template <class Key>
void TwinsOf(u32 slot, u32 bytes, Key &&key) {
  Twins &t = g_twins;
  if (!t.of)
    t.of = std::make_unique<Twins::Of[]>(State::kBoxes);
  Twins::Of &of = t.of[slot];
  const u32 count = u32(g_indices.size());
  std::vector<u32> indices(g_indices.begin(), g_indices.end()), alone = indices;
  const auto now = [] { return uint64_t(std::chrono::steady_clock::now().time_since_epoch() / std::chrono::nanoseconds(1)); };
  of.now = depth_twin::Runs(indices.data(), count);
  const uint64_t at = now();
  depth_twin::Same(indices, bytes, key);
  const uint64_t same = now();
  of.same = depth_twin::Runs(indices.data(), count);
  const uint64_t from = now();
  depth_twin::Order(indices);
  t.order_ns += now() - from;
  t.same_ns += same - at;
  t.triangles += count / 3;
  of.order = std::min(of.same, depth_twin::Runs(indices.data(), count));
  depth_twin::Order(alone);
  of.order_alone = std::min(of.now, depth_twin::Runs(alone.data(), count));
}
// The attributes that make the position: itself, and with bones their numbers and weights. One behind the other, no byte between them: ConvertVertices
// leaves such a byte as it finds it, and where it goes by chunks that is what the thread's stack held before (r38_chk: a position's 12 bytes on 16, and
// the same vertex was another one at every other look). Returns the bytes of a vertex.
[[gnu::noinline]] u32 ElementsOfPosition(const VertexDeclarationRecord &declaration, const position_program::Program &program, const HostVertexElement &position,
                                          std::vector<HostVertexElement> &of) {
  of.assign(1, position);
  const auto want = [&](u8 attribute) {
    for (const HostVertexElement &e : declaration.layout.streams[0].elements)
      if ((u32(e.usage) << 4 | e.usage_index) == attribute && std::none_of(of.begin(), of.end(), [&](const auto &o) { return o.location == e.location; }))
        of.push_back(e);
  };
  for (u32 i = 0; i < program.skin.influences; ++i) {
    want(program.skin.influence[i].number);
    want(program.skin.influence[i].weight);
  }
  u32 bytes = 0;
  for (HostVertexElement &e : of)
    e.host_offset = std::exchange(bytes, bytes + e.host_size);
  return bytes;
}
// A mesh whose vertices are the declaration's: 'vertices' as in Make.
[[gnu::noinline]] void TwinsOfMesh(const VertexDeclarationRecord &declaration, const position_program::Program &program, const HostVertexElement &position,
                                   const u8 *vertices, const StreamSource &src, u32 lo, u32 count, u32 slot) {
  std::vector<HostVertexElement> of;
  const u32 bytes = ElementsOfPosition(declaration, program, position, of);
  std::vector<u8> host(size_t(count) * bytes, 0);
  ConvertVertices(of.data(), u32(of.size()), bytes, vertices, src.stride, count, src.endian, host.data());
  TwinsOf(slot, bytes, [&](u32 i) { return host.data() + size_t(i - lo) * bytes; });
}
// Copies of a mesh: the copy's number and the vertex's position, as MakeOfCopies found them.
[[gnu::noinline]] void TwinsOfCopies(const u8 *device_state, const ReplayConstants *replay, const position_program::Copies &copies, u32 base_vertex, u32 slot) {
  const u8 *const from = GuestPhysicalPtr<const u8>(GuestDevice(device_state).VertexFetchWord(copies.fetch, 0) & ~3u);
  const u8 *const kept = DrawFloatConstants(device_state, replay, false).Register(copies.scale);
  float scale[4];
  for (u32 i = 0; i < 4; ++i)
    scale[i] = std::bit_cast<float>(__builtin_bswap32(Raw(kept, i * 4)));
  u32 lo = ~0u, hi = 0;
  for (const u32 i : g_indices)
    lo = std::min(lo, i), hi = std::max(hi, i);
  std::vector<u32> keys(size_t(hi - lo + 1) * 4, 0);
  for (const u32 i : g_indices) {
    u32 vertex = 0, row = 0;
    view_bones::CopyOf(copies, scale, i + base_vertex, vertex, row);
    u32 *const key = &keys[size_t(i - lo) * 4];
    key[0] = row;
    std::memcpy(key + 1, from + (size_t(vertex) * copies.stride + copies.offset) * 4, view_bones::PositionBytes(copies));
  }
  TwinsOf(slot, 16, [&](u32 i) { return reinterpret_cast<const u8 *>(&keys[size_t(i - lo) * 4]); });
}
// Behind a draw that was made (and is not one that only the check keeps).
[[gnu::noinline]] void CountTwins(const u8 *device_state, const DrawCall &call) {
  const State &s = g_cull;
  const FastState &f = Fast();
  if (!s.size || !Triangles(call) || call.up_vertices || call.up_indices || !f.valid || !(f.depth_only || !f.ps))
    return;
  Twins &t = g_twins;
  Twins::Count *to = t.counts;
  while (to != std::end(t.counts) - 1 && to->size && to->size != s.size)
    ++to;
  to->size = s.size;
  if (s.last == State::kNone || !t.of || !t.of[s.last].now || s.boxes[s.last].state != 1) {
    ++to->other;
    to->other_indices += call.count;
    return;
  }
  Twins::Of &of = t.of[s.last];
  if (!of.counted) {
    of.counted = true;
    ++t.meshes;
    t.bytes += s.boxes[s.last].index_bytes;
  }
  // (Another order: depth is written, and what is kept is the least, or the greatest; no stencil.)
  const bool ordered = depth_twin::AnyOrder(u32(reinterpret_cast<const d3d::Device *>(device_state)->m_ControlPacket.DepthControl));
  ++to->draws;
  to->indices += call.count;
  to->now += of.now;
  to->same += of.same;
  to->order += ordered ? of.order : of.same;
  to->order_alone += ordered ? of.order_alone : of.now;
  to->not_ordered += !ordered;
}
[[gnu::cold, gnu::noinline]] void ReportTwins(double frames) {
  Twins &t = g_twins;
  for (Twins::Count &n : t.counts) {
    if (!n.size)
      continue;
    RGPU_INFO("[renut] depth twins (banjo_gpu3_twin_count), {}x{}, a frame: {:.1f} draws that write depth alone, {:.0f} indices; the vertex shader runs {:.0f} times (batches of 32 "
              "triangles and 32 vertices), {:.0f} with one vertex for those that are the same, {:.0f} with the triangles in another order as well, {:.0f} in another order "
              "alone; {:.1f} of them may not be in another order; {:.1f} draws ({:.0f} indices) not looked at",
              n.size >> 16, n.size & 0xFFFF, n.draws / frames, n.indices / frames, n.now / frames, n.same / frames, n.order / frames, n.order_alone / frames, n.not_ordered / frames,
              n.other / frames, n.other_indices / frames);
    n = {n.size};
  }
  RGPU_INFO("[renut] depth twins, since the start: {} meshes drawn so, {} KB of indices; making them {:.2f} us a triangle for the same vertices, {:.2f} for the order ({} triangles)",
            t.meshes, t.bytes >> 10, t.triangles ? t.same_ns / 1000.0 / t.triangles : 0.0, t.triangles ? t.order_ns / 1000.0 / t.triangles : 0.0, t.triangles);
}

// Behind a box that was just made (banjo_gpu3_depth_twins; depth_twins.inl): what the lists' thread has to know, when the draw wrote depth alone.
[[gnu::noinline]] bool AskTwin(const u8 *device_state, const DrawCall &call, const Box &box, depth_twins::Job &j) {
  const FastState &f = Fast();
  if (!call.indexed || call.primitive != kTriangleList || call.count > depth_twins::kMostIndices || box.words[1])
    return false;
  j.wants_twin = DepthTwinsOn() && (f.depth_only || !f.ps) && DepthAlone(device_state, *reinterpret_cast<const d3d::Device *>(device_state));
  j.wants_ranges = RangesOn() && call.count >= index_ranges::kFewest && !box.program->skin.influences;  // banjo-nx (2026-12-30, range_cull.inl)
  if (!j.wants_twin && !j.wants_ranges)
    return false;
  j.program = box.program;
  // (The fur's: a part's first draw of a frame keeps the rows of each vertex that it runs, and the draws behind it read them for all of the game's
  // indices: with fewer vertices run, some would read rows that nobody wrote. banjo_deko3d_skin_once, FurSkinLocked.)
  if (IsSkinOnceVs(f.vs->hash))
    return false;
  const IndexHeader ib = IndexHeaderOf(box.words[2]);
  static const bool order = REXCVAR_GET(banjo_gpu3_depth_order);
  j.slot = g_cull.slot;
  j.version = box.version + 1;  // (as Make leaves it: Change)
  j.wide = (ib.common & d3d::kIndexBufferCommon32Bit) != 0;
  j.order = d3d::IndexBufferEndian(ib.common);
  j.key = depth_twins::KeyOf(*f.vs, ib.address + (call.start_index << (j.wide ? 2 : 1)));
  j.since = box.clean;
  j.vertices = {box.vertices, box.vertex_bytes};
  j.indices = {box.indices, box.index_bytes};
  j.count = call.count;
  j.may_order = order;
  return true;
}
// One more block of memory for the lists.
[[gnu::cold, gnu::noinline]] bool AddTwinBlock() {
  depth_twins::State &t = depth_twins::g_state;
  auto block = ::renut::gpu::State().device->createBuffer(CpuFilled(plume::RenderBufferDesc::UploadBuffer(depth_twins::kBlockBytes, plume::RenderBufferFlag::INDEX)));
  void *const cpu = block ? block->map() : nullptr;
  if (!cpu)
    return false;
  block->setName("renut depth twins");
  std::lock_guard lock(t.shared->mutex);
  t.shared->cpu[t.block_count] = static_cast<u8 *>(cpu);
  t.shared->room.Add(depth_twins::kBlockBytes);
  t.blocks[t.block_count++] = std::move(block);
  return true;
}
// Once a frame: what the lists' thread has made goes to its boxes; what the boxes have asked for goes to it.
[[gnu::noinline]] void TwinsFrame() {
  depth_twins::State &t = depth_twins::g_state;
  State &s = g_cull;
  if (!t.shared || t.dead)
    return;
  ++t.frame;
  for (const u32 slot : t.lost) {  // (written: the box is made anew, and its list with it)
    Box &box = s.boxes[slot];
    depth_twins::Drop(slot);
    if (std::exchange(box.twin, u8(0)) && box.state == 1) {
      box.state = ++box.tries > 12 ? 2 : 0;
      recorded_view::Changed(box.version);
    }
  }
  t.lost.clear();
  const auto stands = [&](const depth_twins::Job &j) { return s.boxes[j.slot].state == 1 && s.boxes[j.slot].version == j.version; };
  if (!t.waiting.empty() && t.frame % 64 == 0) {  // those that found no room, once more
    std::erase_if(t.waiting, [&](const depth_twins::Job &j) { return !stands(j); });
    std::move(t.waiting.begin(), t.waiting.end(), std::back_inserter(t.asked));
    t.waiting.clear();
    t.full = false;
  }
  if (t.full)  // the lists of boxes that no draw has asked for in 600 frames
    for (u32 i = 0; i < 128; ++i, t.sweep = (t.sweep + 1) % State::kBoxes)
      if (Box &box = s.boxes[t.sweep]; box.twin && u32(TextureFrameLocked()) - box.used > 600) {
        box.twin = 0;
        depth_twins::Drop(t.sweep);
        ++t.idle;
      }
  if (range_cull::State &r = range_cull::g_state; r.full) {  // likewise the ranges: such a box is made anew if a draw comes back to it
    for (u32 i = 0; i < 128; ++i, ++r.sweep)
      if (Box &box = s.boxes[r.sweep % State::kBoxes]; box.state == 1 && u32(TextureFrameLocked()) - box.used > 600 && r.table->Find(r.sweep % State::kBoxes).count) {
        depth_twins::Drop(r.sweep % State::kBoxes);
        box.twin = 0;
        box.state = 0;
        recorded_view::Changed(box.version);
        ++r.idle;
      }
    r.full = r.sweep % State::kBoxes != 0;
  }
  const bool wake = !t.asked.empty();
  {
    std::lock_guard lock(t.shared->mutex);
    std::move(t.asked.begin(), t.asked.end(), std::back_inserter(t.shared->asked));
    std::swap(t.made, t.shared->made);
    for (const auto &piece : t.given)
      t.shared->room.Give(piece, t.frame);
    t.shared->room.Turn(t.frame);
  }
  t.asked.clear();
  t.given.clear();
  if (wake)
    t.shared->wake.notify_one();
  static const u32 most = std::min(u32(REXCVAR_GET(banjo_gpu3_depth_twins_mb)), depth_twins::kBlocks);
  static const bool verify = REXCVAR_GET(banjo_gpu3_depth_twins_verify);
  bool added = false;  // (one block a frame: what else finds no room now asks again)
  for (depth_twins::Job &j : t.made) {
    if (!stands(j)) {
      if (j.piece)
        t.given.push_back(j.piece);
      continue;
    }
    if (j.wants_ranges) {  // banjo-nx (2026-12-30, range_cull.inl)
      range_cull::Keep(j.slot, j.ranges, bool(j.piece));
      j.ranges.clear();
      static const bool keep = REXCVAR_GET(banjo_gpu7_index_ranges_verify);
      if (keep) [[unlikely]]
        g_range_jobs[j.slot] = j;
    }
    if (!j.wants_twin)
      continue;
    if (j.no_room) {
      if (added || (t.block_count < most && AddTwinBlock())) {
        added = true;
        t.asked.push_back(std::move(j));
      } else {
        t.full = true;
        ++t.refused;
        if (t.waiting.size() < 2048)
          t.waiting.push_back(std::move(j));
      }
      continue;
    }
    ++t.made_count;
    t.triangles += j.count / 3;
    t.runs_now += j.lists.now;
    t.runs_same += j.lists.same;
    t.runs_order += j.lists.order;
    if (!j.piece) {
      ++t.not_worth;
      continue;
    }
    mesh_pages::Span vertices, indices;
    vertices.Add(PhysicalOf(j.vertices.at), j.vertices.bytes);
    indices.Add(PhysicalOf(j.indices.at), j.indices.bytes);
    const mesh_pages::Words pages = mesh_pages::Make(vertices, &indices);
    depth_twins::Twin &to = t.twins[j.slot];
    to.version = j.version;
    to.proven = u32(j.since);
    to.pages = pages.all;
    to.index_pages = pages.index;
    to.first = j.piece.offset / (j.wide ? 4 : 2);
    to.key = j.key;
    to.count = uint16_t(j.lists.by_same.size());
    to.was = uint16_t(j.count);
    to.saved = uint16_t(std::min(j.lists.now - j.lists.Best(), 65535u));
    to.block = u8(j.piece.block);
    to.flags = u8((j.wide ? depth_twins::kWide : 0) | (j.both ? depth_twins::kBoth : 0));
    t.rest[j.slot] = {j.piece, j.vertices, j.indices};
    ++t.live;
    t.live_bytes += j.piece.bytes;
    const u32 slot = j.slot;
    if (verify) [[unlikely]] {
      j.lists = {};
      t.kept[slot] = std::move(j);
    }
    __atomic_store_n(&s.boxes[slot].twin, u8(1), __ATOMIC_RELEASE);
  }
  t.made.clear();
}
[[gnu::cold, gnu::noinline]] void ReportDepthTwins(double frames, double proposed) {
  depth_twins::State &t = depth_twins::g_state;
  const double triangles = double(std::max<uint64_t>(t.triangles, 1));
  RGPU_INFO("[renut] depth twins (banjo_gpu3_depth_twins, A/B 4342; banjo_gpu3_depth_order, 4343), a frame: {:.1f} draws proposed where they are recorded, {:.1f} drawn with their "
            "list ({:.0f} indices, {:.0f} runs of the vertex shader fewer by the batches' rule), {:.1f} by the game's since something was another at the replay, {:.1f} near an "
            "export. Lists since the start: {} made, {} of them not worth it, {} found no room, {} idle ones gone, {} meshes written; {} there now, {} KB in {} MB. Of those made: {} "
            "triangles, {:.3f} runs a triangle, {:.3f} with the same vertices, {:.3f} in another order{}",
            proposed, t.taken / frames, t.indices / frames, t.saved / frames, t.others / frames, t.near_export / frames, t.made_count, t.not_worth, t.refused, t.idle, t.written, t.live,
            t.live_bytes >> 10, t.block_count, t.triangles, t.runs_now / triangles, t.runs_same / triangles, t.runs_order / triangles,
            t.compared ? fmt::format("; the verify: {} lists compared with their mesh ({} in another order than the game's), {} are another (since the start; none is the answer "
                                     "wanted){}",
                                     t.compared, t.other_order, t.differ, depth_twins::WrongWords())
                       : std::string());
  t.taken = t.indices = t.saved = t.others = t.near_export = 0;
}

// After a draw without a box was drawn: its box, from the shader and declaration that draw was drawn with (the fast state).
[[gnu::noinline]] void Make(const u8 *device_state, const DrawCall &call, const ReplayConstants *replay) {
  State &s = g_cull;
  const FastState &f = Fast();
  if (!f.valid || f.vs != s.vs || !(f.declaration || s.program->copies.on))
    return;
  const u32 frame = u32(TextureFrameLocked());
  if (s.budget_frame != frame) {
    s.budget_frame = frame;
    s.budget = 12000;  // vertices and indices a frame
  }
  if (s.budget <= 0)
    return;
  Box &box = s.boxes[s.slot];
  if (std::memcmp(box.words, s.words, sizeof(s.words)) != 0) {
    Box fresh;
    fresh.next = State::kNone;
    fresh.version = box.version;
    std::memcpy(fresh.words, s.words, sizeof(s.words));
    box = fresh;
  }
  // (However it ends: the recording threads' word for the box is a new one.)
  struct Change {
    Box &box;
    ~Change() { recorded_view::Changed(box.version); }
  } const change{box};
  s.last = s.slot;
  box.used = frame;
  box.twin = 0;
  depth_twins::Drop(s.slot);
  const auto refuse = [&](u32 why) {
    box.state = 2;
    ++s.refused;
    ++s.refusals[why];
  };
  const auto later = [&] {
    if (++box.tries > 12)
      refuse(0);
  };
  if (!f.vs->draw_summary.known)
    return later();
  if (f.vs->draw_summary.exports)  // (its draws are made whatever they show)
    return refuse(10);
  const GuestDevice device(device_state);
  // POSITION0 has to be stream 0's. An attribute the shader makes a 1 of has to be numbers: a format without others.
  const HostVertexElement *position = nullptr;
  const bool copies = s.program->copies.on;  // banjo-nx (2026-12-30): (its vertices are not the declaration's)
  for (u32 stream = 0; stream < kMaxVertexStreams && !copies; ++stream) {
    const HostVertexStream &hs = f.declaration->layout.streams[stream];
    if (!hs.used)
      continue;
    for (const HostVertexElement &e : hs.elements) {
      if (e.location == 0 && stream == 0)
        position = &e;
      else if (e.location == 0)
        return refuse(1);
      using F = plume::RenderFormat;
      const u32 attribute = u32(e.usage) << 4 | e.usage_index;
      if ((attribute == s.program->ones[0] || attribute == s.program->ones[1]) &&
          (e.host_format == F::R32_FLOAT || e.host_format == F::R32G32_FLOAT || e.host_format == F::R32G32B32_FLOAT || e.host_format == F::R32G32B32A32_FLOAT ||
           e.host_format == F::R16G16_FLOAT || e.host_format == F::R16G16B16A16_FLOAT))
        return refuse(2);
    }
  }
  if (!copies && (!position || position->host_size > 16))
    return refuse(1);
  const bool skin = s.program->skin.influences != 0;  // banjo-nx (2026-12-30)
  const StreamSource src = GetStreamSource(device, call, *f.vs, f.shader_strides, 0);
  if (!src.data || src.held || (!copies && (!src.stride || !src.vertex_count)) || (copies && !call.indexed) || call.count > 65536)
    return refuse(3);
  const uint64_t now = g_flush_serial;
  const u8 *indices = nullptr;
  u32 index_bytes = 0, lo = ~0u, hi = 0, marker = 0;
  const bool strip = call.indexed && call.primitive == kTriangleStrip;
  if (call.indexed) {
    const IndexHeader ib = IndexHeaderOf(s.words[2]);
    if (!ib.address)
      return refuse(3);
    const u32 common = ib.common, size = (common & d3d::kIndexBufferCommon32Bit) ? 4 : 2, total = ib.size / size;
    indices = AddressPtr(ib.address);
    if (!indices || call.count > total || call.start_index > total - call.count)
      return refuse(4);
    indices += size_t(call.start_index) * size;
    index_bytes = call.count * size;
    if (GuestReadablePrefix(indices, index_bytes, false) != index_bytes || !PagesClean(indices, index_bytes, now))
      return later();
    marker = size == 4 ? 0xFFFFFFFFu : 0xFFFFu;
    if (!ReadVertexIndices(indices, call.count, size == 4, d3d::IndexBufferEndian(common)))
      return refuse(5);
    for (const u32 i : g_indices)
      if (!(strip && i == marker)) {
        lo = std::min(lo, i);
        hi = std::max(hi, i);
      }
  } else {
    lo = call.start_vertex;
    hi = call.start_vertex + call.count - 1;
  }
  if (copies) {  // banjo-nx (2026-12-30)
    const u8 *read = nullptr;
    u32 bytes = 0;
    s.budget -= int32_t(call.count * 2);
    if (const u32 why = MakeOfCopies(device_state, replay, *s.program, call, strip ? marker : ~0u, now, box, read, bytes)) {
      if (why == kLater)
        return later();
      ++g_bones.refused[0][why];
      return refuse(11);
    }
    box.w_is_one = true;
    box.vertices = read;
    box.indices = indices;
    box.vertex_bytes = bytes;
    box.index_bytes = index_bytes;
    box.clean = now;
    __atomic_store_n(&box.program, s.program, __ATOMIC_RELEASE);
    box.state = 1;
    ++s.made;
    if (TwinCountWanted() && !strip) [[unlikely]]
      TwinsOfCopies(device_state, replay, s.program->copies, u32(call.base_vertex), s.slot);
    if (depth_twins::Job j; AskTwin(device_state, call, box, j)) {
      j.from = GuestPhysicalPtr<const u8>(device.VertexFetchWord(s.program->copies.fetch, 0) & ~3u);
      j.copies = s.program->copies;
      const u8 *const kept = DrawFloatConstants(device_state, replay, false).Register(j.copies.scale);
      for (u32 i = 0; i < 4; ++i)
        j.scale[i] = std::bit_cast<float>(__builtin_bswap32(Raw(kept, i * 4)));
      j.base_vertex = u32(call.base_vertex);
      depth_twins::Ask(std::move(j));
    }
    return;
  }
  const int64_t base = call.indexed ? int64_t(call.base_vertex) : 0;
  const int64_t first = int64_t(lo) + base, last = int64_t(hi) + base;
  if (lo > hi || first < 0 || last >= int64_t(src.vertex_count))
    return refuse(6);
  if (hi - lo > 65535 || hi - lo > call.count * 8 + 64)
    return refuse(7);
  const u32 count = hi - lo + 1;
  s.budget -= int32_t((call.indexed ? call.count : 0) + count * 2);
  const u8 *const vertices = src.data + size_t(first) * src.stride;
  const u32 vertex_bytes = count * src.stride;
  if (GuestReadablePrefix(vertices, vertex_bytes, false) != vertex_bytes || !PagesClean(vertices, vertex_bytes, now))
    return later();
  HostVertexElement element = *position;
  element.host_offset = 0;
  static std::vector<u8> host;
  host.resize(size_t(count) * 16);
  ConvertVertices(&element, 1, 16, vertices, src.stride, count, src.endian, host.data());
  float mn[3] = {INFINITY, INFINITY, INFINITY}, mx[3] = {-INFINITY, -INFINITY, -INFINITY};
  bool ones = true;
  if (skin) {
    if (const u32 why = MakeOnBones(*f.declaration, *s.program, call, src, host.data(), element, vertices, lo, count, strip ? marker : ~0u, box)) {
      ++g_bones.refused[1][why];
      return refuse(11);
    }
  }
  const auto add = [&](u32 i) {
    float p[4];
    if (!HostFloats(element.host_format, host.data() + size_t(i - lo) * 16, p))
      return 8u;
    p[2] = p[s.program->third];  // banjo-nx (2026-12-30): the box is of what the program reads
    if (!(std::fabs(p[0]) < 1e9f) || !(std::fabs(p[1]) < 1e9f) || !(std::fabs(p[2]) < 1e9f))
      return 9u;
    ones &= p[3] == 1.0f;
    for (u32 k = 0; k < 3; ++k) {
      mn[k] = std::min(mn[k], p[k]);
      mx[k] = std::max(mx[k], p[k]);
    }
    return 0u;
  };
  if (skin) {
  } else if (call.indexed) {
    for (const u32 i : g_indices)
      if (!(strip && i == marker))
        if (const u32 why = add(i))
          return refuse(why);
  } else {
    for (u32 i = lo; i <= hi; ++i)
      if (const u32 why = add(i))
        return refuse(why);
  }
  for (u32 k = 0; k < 3 && !skin; ++k) {
    box.box.center[k] = (mn[k] + mx[k]) * 0.5f;
    box.box.extent[k] = std::max(mx[k] - box.box.center[k], box.box.center[k] - mn[k]) * 1.0001f;
  }
  box.w_is_one = ones;
  box.vertices = vertices;
  box.indices = indices;
  box.vertex_bytes = vertex_bytes;
  box.index_bytes = index_bytes;
  box.clean = now;
  __atomic_store_n(&box.program, s.program, __ATOMIC_RELEASE);
  box.state = 1;
  ++s.made;
  if (TwinCountWanted() && call.indexed && !strip) [[unlikely]]
    TwinsOfMesh(*f.declaration, *s.program, *position, vertices, src, lo, count, s.slot);
  if (depth_twins::Job j; AskTwin(device_state, call, box, j)) {
    std::vector<HostVertexElement> of;
    j.key_bytes = ElementsOfPosition(*f.declaration, *s.program, *position, of);
    if (of.size() > std::size(j.of))
      return;
    std::copy(of.begin(), of.end(), j.of);
    j.of_count = u32(of.size());
    j.lo = lo;
    j.vertex_count = count;
    j.stride = src.stride;
    j.vertex_order = src.endian;
    depth_twins::Ask(std::move(j));
  }
}

// banjo-nx (2026-12-30): the draws of copies and of vertices on bones; with banjo_gpu3_bone_cull_count by the size of the drawn target as well.
[[gnu::cold, gnu::noinline]] void ReportRows(double frames, const double *recorded) {
  using position_program::Refusal;
  using V = recorded_view::Device;
  State &s = g_cull;
  Bones &b = g_bones;
  std::string refused[2];
  for (u32 k = 0; k < 2; ++k)
    for (const uint64_t n : b.refused[k])
      refused[k] += fmt::format(" {}", n);
  RGPU_INFO("[renut] view cull by rows, a frame: copies of a mesh by indices (banjo_gpu3_copy_cull, A/B 4341): {:.1f} draws looked at where they are recorded, {:.1f} of them "
            "outside, {:.1f} boxes asked; {:.1f} left out ({:.0f} indices). Vertices on bones (banjo_gpu3_bone_cull, A/B 4340): {:.1f}, {:.1f}, {:.1f}; {:.1f} left "
            "out ({:.0f}), {:.1f} drawn since their bones were others at the replay. {} meshes boxed, {} boxes in use, the table emptied {} times; never "
            "boxed, by reason (1 inputs, 2 the buffer, or no such attribute in stream 0, 3 format, or indices that are no copies, 4 range, 9 order, 10 a "
            "bone's number, 11 weights that do not sum to 1, 12 position, 13 own w, 14 too many): copies{}, bones{}",
            recorded[V::kCopies], recorded[V::kCopiesOutside], recorded[V::kCopiesAsked], s.recorded_kind[0] / frames, s.recorded_kind_indices[0] / frames,
            recorded[V::kOnBones], recorded[V::kOnBonesOutside], recorded[V::kOnBonesAsked], s.recorded_kind[1] / frames, s.recorded_kind_indices[1] / frames,
            s.recorded_moved / frames, b.made, b.used, b.emptied, refused[0], refused[1]);
  s.recorded_moved = 0;
  std::fill(std::begin(s.recorded_kind), std::end(s.recorded_kind), 0);
  std::fill(std::begin(s.recorded_kind_indices), std::end(s.recorded_kind_indices), 0);
  if (!BoneCountWanted())
    return;
  for (Bones::Count &n : b.counts) {
    if (!n.size)
      continue;
    std::string other;
    for (u32 i = 0; i < u32(Refusal::Count); ++i)
      if (n.unread[i])
        other += fmt::format(" {:.1f} {};", n.unread[i] / frames, i ? position_program::Name(Refusal(i)) : "not read");
    RGPU_INFO("[renut] view cull by rows (banjo_gpu3_bone_cull_count), {}, {}x{}, a frame: {:.1f} of {:.1f} draws outside the view, {:.0f} of {:.0f} indices ({:.1f} boxes a draw, "
              "{:.1f} asked); of the others with several copies ({:.1f} draws, {:.1f} copies) {:.1f} copies are outside, {:.1f} of them at an end of the draw; "
              "{:.1f} outside but a pass's first, {:.1f} but its mesh written since; not asked: {:.1f} no box yet, {:.1f} never one, {:.1f} no matrix behind the "
              "rows, {:.1f} bones not found, {:.1f} bones the GPU writes{}",
              n.kind ? "vertices on bones" : "copies", n.size >> 16, n.size & 0xFFFF, n.outside / frames, n.draws / frames, n.outside_indices / frames, n.indices / frames,
              n.draws ? double(n.boxes) / n.draws : 0.0, n.draws ? double(n.looked) / n.draws : 0.0, n.part / frames, n.part_boxes / frames, n.part_out / frames,
              n.part_run / frames, n.first / frames, n.written / frames, n.unboxed / frames, n.never / frames, n.no_rows / frames, n.no_memory / frames,
              n.exported / frames, other.empty() ? std::string() : "; other vertex shaders without a program:" + other);
    n = {n.size, n.kind};
  }
}
// banjo-nx (2026-12-30, range_cull.inl)
[[gnu::cold, gnu::noinline]] void ReportRanges(double frames, const double *recorded) {
  using V = recorded_view::Device;
  range_cull::State &r = range_cull::g_state;
  const u32 lists = r.table ? r.table->lists : 0, places = r.table ? r.table->in_use : 0;
  RGPU_INFO("[renut] index ranges (banjo_gpu7_index_ranges, A/B 4454; copies 4455, the depth twins' lists 4456), a frame: {:.1f} draws made in {:.1f} pieces ({:.1f} of copies, {:.1f} of twins' "
            "lists): {:.0f} of their {:.0f} indices left out. Where they are recorded: {:.1f} of a mesh with ranges are inside the view, of {:.1f} the ranges were asked ({:.0f}), {:.1f} "
            "are to be made in pieces; {:.1f} of a large mesh without ranges. Drawn whole all the same: {:.1f} since their box was another at the replay, {:.1f} their ranges, {:.1f} in a query "
            "or beside TAA / FSR 3.1, {:.1f} another shader, {:.1f} their memory, {:.1f} in the other half of an A/B, {:.1f} another list, {:.1f} of several instances, {:.1f} by another way than the fast draw's. "
            "Since the start: {} meshes with ranges, {} without (a corner not known, two copies in a triangle), {} found no room, {} idle ones gone, {} written; {} there now, {} KB{}",
            r.taken / frames, r.pieces / frames, r.copies / frames, r.twins / frames, r.left / frames, r.indices / frames, recorded[V::kInside], recorded[V::kRangesAsked],
            recorded[V::kRangesLooked], recorded[V::kParts], recorded[V::kNoRanges], r.not_taken[range_cull::kNotBox] / frames, r.not_taken[range_cull::kNotRanges] / frames,
            r.not_taken[range_cull::kNotQuery] / frames, r.not_taken[range_cull::kNotShader] / frames, r.not_taken[range_cull::kNotMemory] / frames, r.not_taken[range_cull::kNotHalf] / frames,
            r.not_taken[range_cull::kNotList] / frames, r.not_taken[range_cull::kNotInstances] / frames, r.not_taken[range_cull::kNotFast] / frames, r.made, r.none, r.no_room, r.idle, r.written, lists,
            places * sizeof(index_ranges::Range) >> 10,
            r.compared ? fmt::format("; the verify: {} compared, {} with a triangle left out that is not past a side (since the start; none is the answer wanted)", r.compared, r.differ) : std::string());
  r.taken = r.twins = r.copies = r.pieces = r.indices = r.left = 0;
  std::fill(std::begin(r.not_taken), std::end(r.not_taken), 0);
}
[[gnu::cold, gnu::noinline]] void Report(uint64_t frame) {
  State &s = g_cull;
  const double frames = double(frame - s.reported);
  s.reported = frame;
  uint64_t checked = 0, wrong = 0;
#if defined(PLUME_DEKO3D)
  plume::Deko3DCheckedDraws(checked, wrong);
#endif
  std::string refusals;
  for (const uint64_t n : s.refusals)
    refusals += fmt::format(" {}", n);
  RGPU_INFO("[renut] view cull (renut_view_cull, A/B 1310): of {:.1f} draws a frame looked at {:.2f} lay outside the view ({:.0f} indices), {:.1f} found by "
            "the draw before; {} boxes made, {} never (by reason:{}), {} made again (written){}; not looked at: {:.0f} no triangles, {:.0f} without a hint, "
            "{:.0f} in a query or beside TAA / FSR 3.1, {:.0f} another vertex shader, {:.0f} in passes where hardly one is outside (those are looked at one frame in 16: "
            "all these numbers are a mean over all frames), {:.0f} screen space, {:.0f} no place, {:.0f} no box yet, {:.0f} never one; {:.0f} outside but a pass's first",
            s.tested / frames, s.outside / frames, s.outside_indices / frames, s.followed / frames, s.made, s.refused, refusals, s.rewritten,
            checked ? fmt::format("; the GPU's check: {} such draws drawn, {} of them had a triangle left; {} answers by rows unlike the program's, {} of them past "
                                  "a side for the rows alone (none is the answer wanted)", checked, wrong, s.rows_differ, s.rows_alone)
                    : std::string(),
            s.passed[kNoTriangles] / frames, s.passed[kNoHint] / frames, s.passed[kQuery] / frames, s.passed[kShader] / frames, s.passed[kQuietPass] / frames,
            s.passed[kScreenSpace] / frames, s.passed[kNoPlace] / frames, s.passed[kNoBox] / frames, s.passed[kNever] / frames, s.passed[kNewTargets] / frames);
  // banjo-nx (2026-12-30): the same by the size of the drawn target, the largest eight.
  for (Pass &pass : s.passes)
    AddUp(pass);
  std::sort(std::begin(s.sizes), std::end(s.sizes), [](const BySize &a, const BySize &b) {
    return uint64_t(a.size >> 16) * (a.size & 0xFFFF) > uint64_t(b.size >> 16) * (b.size & 0xFFFF);
  });
  std::string sizes;
  for (const BySize &z : std::span(s.sizes, 8))
    if (z.size)
      sizes += fmt::format("{} {}x{}: {:.1f} of {:.1f} ({:.1f}, {:.1f}, {:.1f}, {:.1f})", sizes.empty() ? "" : ";", z.size >> 16, z.size & 0xFFFF,
                           z.count[kLeftOut] / frames, z.count[kLooked] / frames, z.count[kUnread] / frames, z.count[kQuiet] / frames,
                           z.count[kUnboxed] / frames, z.count[kBoxless] / frames);
  RGPU_INFO("[renut] view cull by the size of the target, a frame: left out of those looked at (and passed over: another vertex shader, a pass where "
            "hardly one is outside, looked at one frame in 16, no box yet, never one):{}",
            sizes);
  std::fill(std::begin(s.sizes), std::end(s.sizes), BySize{});
  // banjo-nx (2026-12-30): what the recording threads found, and what the replay made of it.
  using V = recorded_view::Device;
  double r[V::kCounts];
  for (u32 i = 0; i < V::kCounts; ++i)
    r[i] = double(g_recorded_count[i].exchange(0, std::memory_order_relaxed)) / frames;
  if (s.recorded_out || r[V::kLooked] || r[V::kUnread])
    RGPU_INFO("[renut] view cull by the recording threads (banjo_renut_view_cull_recorded, A/B 4110), a frame: {:.1f} draws looked at, {:.1f} of them "
              "outside; to be drawn without a look: {:.0f} of another vertex shader, {:.0f} where hardly one is outside, {:.0f} never one; left to the "
              "replay: {:.1f} without a box, {:.1f} with a constant from before the recording, {:.1f} whose shader is no matrix, {:.1f} to be asked "
              "again. The replay left {:.1f} out ({:.0f} indices); it drew or asked again {:.1f} for their box, {:.1f} in a query or beside TAA / FSR 3.1, {:.1f} for their shader, "
              "{:.1f} for their memory, {:.1f} a pass's first{}",
              r[V::kLooked] + r[V::kOutside], r[V::kOutside], r[V::kUnread], r[V::kResting], r[V::kNever], r[V::kNoBox], r[V::kNoConstant],
              r[V::kNoRows], r[V::kAgain], s.recorded_out / frames, s.recorded_indices / frames, s.recorded_not[kNotBox] / frames,
              s.recorded_not[kNotQuery] / frames, s.recorded_not[kNotShader] / frames, s.recorded_not[kNotMemory] / frames,
              s.recorded_not[kNotTargets] / frames,
              s.compared ? fmt::format("; the verify: {} compared, {} outside for the recording and inside at the replay (since the start; none is the "
                                       "answer wanted), {} the other way round (drawn)",
                                       std::exchange(s.compared, 0), s.wrong, std::exchange(s.missed, 0))
                         : std::string());
  if (REXCVAR_GET(banjo_gpu3_copy_cull) || REXCVAR_GET(banjo_gpu3_bone_cull) || BoneCountWanted())
    ReportRows(frames, r);
  if (TwinCountWanted())
    ReportTwins(frames);
  if (DepthTwinsOn())
    ReportDepthTwins(frames, r[V::kTwins]);
  if (RangesOn())
    ReportRanges(frames, r);
  s.recorded_out = s.recorded_indices = 0;
  std::fill(std::begin(s.recorded_not), std::end(s.recorded_not), 0);
  std::fill(std::begin(s.passed), std::end(s.passed), 0);
  s.tested = s.outside = s.outside_indices = s.followed = 0;
  s.told = 256;
}
// Behind a draw that was not left out.
inline void After(const u8 *device_state, const DrawCall &call, const ReplayConstants *replay, bool drawn) {
  State &s = g_cull;
  if (s.wanted) [[unlikely]] {
    if (drawn) {
      if (TwinCountWanted() && g_twins.of) [[unlikely]]
        g_twins.of[s.slot] = {};
      Make(device_state, call, replay);
    }
    s.wanted = false;
  }
  static const bool twins = TwinCountWanted();
  if (twins && drawn && !s.checked) [[unlikely]]
    CountTwins(device_state, call);
}

}  // namespace view_cull
