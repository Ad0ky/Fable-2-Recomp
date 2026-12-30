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
  alignas(64) view_box::Box box{};  // the second line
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
  bool proven = false;
  u8 answer = 0;
  uint64_t compared = 0, wrong = 0, missed = 0;
};
State g_cull;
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
  // The first of the two places a box of this name has (the other: ^ 1).
  u32 Place() const {
    uint64_t key = 0x9E3779B97F4A7C15ull;
    for (const uint64_t two : pair) {
      key = (key ^ two) * 0xFF51AFD7ED558CCDull;
      key ^= key >> 32;
    }
    key = (key ^ last) * 0xFF51AFD7ED558CCDull;
    return u32(key >> 40) & (State::kBoxes - 1);
  }
};
static_assert(offsetof(DeviceName, last) == 32);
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

// Whether this draw is left out. Otherwise 'wanted' says that its box is still to be made.
// Whether somebody counts the draws: then none is left out.
inline bool Counted() {
  static const bool beside_scene = REXCVAR_GET(renut_view_cull_beside_scene);
  return g_tile_twin.active || native::g_occlusion_query_open || (fsr3::g_live && !beside_scene);
}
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
  if (!pass.on && (frame & 15))
    return Not(kQuietPass, pass, kQuiet);
  const u32 vs_va = __builtin_bswap32(Raw(device_state, d3d::kDeviceOffsetVertexShader));
  const ShaderRecord *vs = FindShaderLocked(vs_va, RecordKind::VertexShader);
  if (!vs || !vs->entry)
    return Not(kShader);
  if (vs != s.vs || vs->hash != s.vs_hash) {
    s.vs = vs;
    s.vs_hash = vs->hash;
    s.program = vs->export_only ? nullptr : vs->view_program;
  }
  if (!s.program) {
    // (The recording threads need not ask for this one again: its number, while the numbers are good.)
    if (replay && replay->shader_generation && replay->shader_generation == g_recorded_shaders.Now() && replay->shaders &&
        replay->shaders[1] > recorded_shaders::kNoShader)
      g_unread.Note(replay->shaders[1], replay->shader_generation);
    return Not(kShader, pass, kUnread);
  }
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
    slot = name.Place();
    if (std::memcmp(s.boxes[slot].words, w, sizeof(s.words)) != 0) {
      slot ^= 1;
      if (std::memcmp(s.boxes[slot].words, w, sizeof(s.words)) != 0) {  // neither: the one not used for longer
        const Box &a = s.boxes[slot], &b = s.boxes[slot ^ 1];
        const u32 to = !a.words[0] || (b.words[0] && frame - a.used >= frame - b.used) ? slot : slot ^ 1;
        if (s.boxes[to].words[0] && frame - s.boxes[to].used <= 4)
          return Not(kNoPlace, pass, kUnboxed);  // both in use
        s.slot = to;
        s.wanted = true;
        return Not(kNoBox, pass, kUnboxed);
      }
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
[[gnu::noinline]] u32 Recorded(recorded_view::Device &v, const u8 *words, const u8 *device, const DrawCall &call, uint64_t vs_set, u32 shader,
                               u32 generation) {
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
  if (pass.Rests(target))
    return answer(V::kResting, recorded_view::kDrawn);
  const d3d::Device &dev = *reinterpret_cast<const d3d::Device *>(words);
  if (ScreenSpace(dev))
    return answer(V::kNever, recorded_view::kDrawn);
  // Its box: the one behind the draw before's, else by the words. The version is read before anything else of a box.
  const DeviceName name = NameOf(words, call);
  u32 version = 0;
  const auto is = [&](u32 at) __attribute__((always_inline)) {
    version = __atomic_load_n(&boxes[at].version, __ATOMIC_ACQUIRE);
    return name.Of(boxes[at].words);
  };
  u32 slot = before < State::kBoxes ? __atomic_load_n(&boxes[before].next, __ATOMIC_RELAXED) : State::kNone;
  if (slot >= State::kBoxes || !is(slot)) {
    slot = name.Place();
    if (!is(slot) && !is(slot ^= 1))
      return answer(V::kNoBox, recorded_view::kAsk);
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
  const auto drawn = [&](V::Count why) {
    return ++v.count[why] % 64 ? recorded_view::kDrawn : answer(V::kAgain, recorded_view::kAsk);
  };
  const position_program::Program *const program = __atomic_load_n(&box.program, __ATOMIC_RELAXED);
  if (box.state == 2)
    return drawn(V::kNever);
  if (box.state != 1 || !program)
    return answer(V::kNoBox, recorded_view::kAsk);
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
  pass.Looked(sides != 0, call.count);
  if (!sides)
    return drawn(V::kLooked);
  return answer(V::kOutside, recorded_view::Outside(slot, version));
}
// Whether a draw that its recording found outside ('view': its op's word) is left out: what the recording could not know is asked here. No: the
// draw goes the way of one whose recording said nothing. 'first': it may be a pass's first draw, or draws of others came before it.
[[gnu::noinline]] bool LeftOutAsRecorded(const DrawCall &call, const ReplayConstants &replay, u32 view, bool first) {
  State &s = g_cull;
  const auto no = [&](NotAsRecorded why) {
    ++s.recorded_not[why];
    return false;
  };
  if (first)
    return no(kNotTargets);
  Box &box = s.boxes[recorded_view::BoxOf(view)];
  if (!recorded_view::SameVersion(view, box.version) || box.state != 1)
    return no(kNotBox);
  if (Counted())
    return no(kNotQuery);
  ShaderPair named;
  const ShaderRecord *const vs = replay.shaders && RecordedShadersOf(replay.shaders, replay.shader_generation, named)
                                     ? named.vs
                                     : FindShaderLocked(box.words[0], RecordKind::VertexShader);
  // (Of the box's shader Make knew that it exports nothing.)
  if (!vs || !vs->entry || u32(vs->hash) != box.words[9] || u32(vs->hash >> 32) != box.words[10] || DeclarationName(*vs, box.words[1]) != box.words[11])
    return no(kNotShader);
  if (MemoryOf(box, call) != Memory::kSame)
    return no(kNotMemory);
  __atomic_store_n(&box.used, u32(TextureFrameLocked()), __ATOMIC_RELAXED);
  ++s.recorded_out;
  s.recorded_indices += call.count;
  return true;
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

// banjo-nx (2026-12-30): a half as the GPU gives it to the shader (exact; an infinity or no number stays one).
inline float HalfFloat(uint16_t h) {
  const u32 sign = u32(h & 0x8000u) << 16, exponent = h >> 10 & 31u, mantissa = h & 1023u;
  if (!exponent)
    return std::copysign(float(mantissa) * 0x1p-24f, sign ? -1.0f : 1.0f);
  return std::bit_cast<float>(sign | (exponent == 31 ? 255u : exponent + 112u) << 23 | mantissa << 13);
}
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

// After a draw without a box was drawn: its box, from the shader and declaration that draw was drawn with (the fast state).
[[gnu::noinline]] void Make(const u8 *device_state, const DrawCall &call) {
  State &s = g_cull;
  const FastState &f = Fast();
  if (!f.valid || f.vs != s.vs || !f.declaration)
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
  for (u32 stream = 0; stream < kMaxVertexStreams; ++stream) {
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
  if (!position || position->host_size > 16)
    return refuse(1);
  const StreamSource src = GetStreamSource(device, call, *f.vs, f.shader_strides, 0);
  if (!src.data || !src.stride || src.held || !src.vertex_count || call.count > 65536)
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
  if (call.indexed) {
    for (const u32 i : g_indices)
      if (!(strip && i == marker))
        if (const u32 why = add(i))
          return refuse(why);
  } else {
    for (u32 i = lo; i <= hi; ++i)
      if (const u32 why = add(i))
        return refuse(why);
  }
  for (u32 k = 0; k < 3; ++k) {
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
  s.recorded_out = s.recorded_indices = 0;
  std::fill(std::begin(s.recorded_not), std::end(s.recorded_not), 0);
  std::fill(std::begin(s.passed), std::end(s.passed), 0);
  s.tested = s.outside = s.outside_indices = s.followed = 0;
  s.told = 256;
}
// Behind a draw that was not left out.
inline void After(const u8 *device_state, const DrawCall &call, bool drawn) {
  State &s = g_cull;
  if (s.wanted) [[unlikely]] {
    if (drawn)
      Make(device_state, call);
    s.wanted = false;
  }
}

}  // namespace view_cull
