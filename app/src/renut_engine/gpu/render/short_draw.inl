// banjo-nx (2026-12-30; banjo_renut_short_draw, A/B 4160): the usual replayed draw in a form of its own. Part of render/draw.cpp.
//
// 97 % of a town frame's 4,850 draws come from replayed command buffers and go through FastDrawLocked, which serves every kind of draw: the
// usual one ran 2,111 instructions on 231 lines of code there, 8.4 ms of the main thread's 40.6 a frame. Most of that asks questions whose
// answer is the same for a whole pass: the targets, hand-overs, tiles, predication, viewport, clip plane, bools, alpha test, depth bias, blend
// constant, sample mask, the bound buffers, the list, queries, the frame's tools, and some twenty switches.
//
// Here they are asked once. Behind a draw of the long form ShortMakeLocked looks at all of them; when each is as usual, the draws right behind
// it take ShortDrawLocked, one after the other. What may change between two of those is either in the op's fields (a field that is not handled
// here sends the draw to the long form), on one of two lines compared at each draw (the epochs, and what is bound on the list), or calls
// SteadyOffLocked / SteadyPassedLocked, which end the run. What is left is what a draw is: its shaders, geometry, textures, constants, spec
// answers and pipeline, by the same functions as in the long form, and the same state behind it (FastState, g_bound, the shared block), so
// either form can follow the other at any draw.
//
// A draw is given up only before anything of it is recorded: 0 then, and FastDrawLocked draws it (with its geometry, when that was made).
// banjo_renut_fast_draw_verify: three draws of four go this way where they may, and ShortVerifyLocked derives everything again behind each; the
// fourth goes through FastDrawLocked, which checks what the three left. (tools/tests/short_draw_test.py: every field, switch and kept word of the
// long form is handled here or stands in a list with the reason.) banjo_deko3d_command_stage_verify works beside it: ShortHashedLocked.
REXCVAR_DEFINE_BOOL(banjo_renut_short_draw, true, "Banjo/Enhancements",
                    "Renut's renderer (banjo-nx, 2026-12-30): the usual draw of a replayed command buffer (another mesh, other textures, constants or "
                    "shaders in the same pass) takes a short form of its own; what is the same for the whole pass is asked once. The same commands "
                    "(banjo_renut_fast_draw_verify compares). In-run A/B 4160. false: all through the fast path's one function, as before")
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);

// banjo-nx (2026-12-30): 53,000 draws of ten seconds by day (s10_p) went the long way only because a word of the state had been set in front of them.
REXCVAR_DEFINE_BOOL(banjo_renut_short_state, true, "Banjo/Enhancements",
                    "With banjo_renut_short_draw: a draw with another blend, depth, stencil, colour mask, cull or alpha test word than the draw before it in "
                    "the same pass takes the short form too: the render state's number, the pipeline and what else reads those words are asked again for "
                    "it. The same commands (banjo_renut_fast_draw_verify compares). In-run A/B 4163. false: such a draw takes the long form, as before")
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);

namespace {
struct ShortTotals {  // the 10 s line's
  uint64_t draws = 0, shaders = 0, fills = 0, asked = 0, made_answers = 0, looked = 0, second = 0, base_less = 0, fetches = 0;
  uint64_t begun = 0, checked = 0, differ = 0, hashed = 0, said_targets = 0, said_bools = 0, refused[20] = {}, left[kShWhyCount] = {}, replays[10] = {};
  uint64_t states_taken = 0, states_same = 0, state_words[8] = {};
} g_short_totals;

// Why the short form is shut for a whole replay (ShortState::shut).
enum ShortShut : u8 { kShutNone, kShutEntry, kShutKey, kShutUsual, kShutExtras, kShutSpec, kShutObjects, kShutBuffers, kShutDirect, kShutCount };
constexpr const char *kShortShut[kShutCount] = {"",
                                                "the entry's switches",
                                                "banjo_renut_short_draw or A/B 4160",
                                                "a switch or an A/B half that is not the usual one",
                                                "a switch the short form does not know",
                                                "renut_spec_by_codes is off",
                                                "the texture objects are off, or frames are drawn ahead",
                                                "no pushed buffers",
                                                "banjo_renut_replay_direct is off or A/B 4103"};
static_assert(kShutCount <= std::size(ShortState{}.replays));
// Once a replay. The switches that FastDrawLocked<true> still asks at each draw: these have one answer here, the others go on to the functions
// that read them (NoteFastWrites, FetchSectionLocked, PushDrawFloats, EmitFastDraw).
constexpr uint64_t kShortFwOff = FwBit(kFwFetchFilters) | FwBit(kFwEdramCarry) | FwBit(kFwViewSync);
constexpr uint64_t kShortFtOff = FtBit(kFtCubeTwin) | FtBit(kFtPipelineAsks);
constexpr uint64_t kShortFtOn = FtBit(kFtFloatsQuick) | FtBit(kFtSharedQuick) | FtBit(kFtStreamsQuick) | FtBit(kFtStreamsInDraw) | FtBit(kFtNotesQuick);
[[gnu::noinline]] u8 ShortSwitches(uint64_t fw, uint64_t ft) {
  static std::atomic<int8_t> slot{0};
  const int ab = banjo::renut_gpu::g_ab_off_plain;
  if (!::rex::LatchedFlag(slot, [] { return bool(REXCVAR_GET(banjo_renut_short_draw)); }) || ab == 4160)
    return kShutKey;
  if (!FdlUsual(fw & ~FwBit(kFwVerify), ft) || ab == 1103)
    return kShutUsual;
  if ((fw & kShortFwOff) || (ft & kShortFtOff) || (ft & kShortFtOn) != kShortFtOn)
    return kShutExtras;
  if (!SpecByCodesOn())
    return kShutSpec;
  if (!banjo::renut_gpu::CpuMemosOn() || !FineTextureEpochs() || frame_objects::g_ahead)  // (memo_on_objects; UseShaders, UseTargets)
    return kShutObjects;
  return EnsurePushedBuffers() ? kShutNone : kShutBuffers;
}
bool ShortStatesOn() {
  static std::atomic<int8_t> slot{0};
  return ::rex::LatchedFlag(slot, [] { return bool(REXCVAR_GET(banjo_renut_short_state)); }) && banjo::renut_gpu::g_ab_off_plain != 4163;
}

// Behind a draw of the long form: whether the next one may take the short one (g_short.seq). Everything FastDrawLocked asks at each draw that no
// field of an op, no epoch and nothing bound says anything about.
constexpr const char *kShortRefused[] = {"nothing kept", "a steady run", "no kept spec answers", "a query, FSR, the interface's target or a tool",
                                         "a pipeline still being made", "what is bound", "the bound buffers", "no recorder", "an epoch",
                                         "shared words of another kind of draw", "the clip plane or the state's words", "the viewport",
                                         "the sample mask", "a copy's shader", "no objects", "the block's bools", "the targets' words"};
static_assert(std::size(kShortRefused) < std::size(ShortState{}.refused));
// Two words that a draw of the whole way leaves unsaid (StoreFastStateLocked) and FastDrawLocked says again only where the targets or the shaders
// change, so that one such draw shut the short form for the rest of its pass (s7: 260 draws a frame). Both are looked up here instead. The five
// target words: the kept targets were gathered from the device's, and an op that writes them since would have had them gathered again (its field).
// That the block's bools are the device's: compared.
[[gnu::noinline]] void ShortWordsSay(FastState &f, const u8 *device_state, uint64_t fw) {
  if (!f.target_words_valid && Fw(fw, kFwTargetWords)) {
    std::memcpy(f.target_words, device_state + d3d::kDeviceOffsetRenderTargets, sizeof(f.target_words));
    f.target_words_valid = true;
    ++g_short.said_targets;
    if (Fw(fw, kFwVerify)) [[unlikely]]
      VerifyPacketTargets(GuestDevice(device_state), f.targets, f.vs, f.ps, "behind a draw of the whole way (banjo_renut_short_draw):");
  }
  if (!f.bools_read) {
    u32 now[8];
    const u8 *const bools = reinterpret_cast<const u8 *>(&GuestDevice(device_state).dev().m_Constants.VertexShaderB[0]);
    for (u32 i = 0; i < 8; ++i) {
      std::memcpy(&now[i], bools + 4 * i, 4);
      now[i] = __builtin_bswap32(now[i]);
    }
    f.bools_read = SameBytes<32>(now, g_draw_sc.booleans);
    g_short.said_bools += f.bools_read;
  }
}
[[gnu::noinline]] void ShortMakeLocked(const ReplayWay &way) {
  FastState &f = g_fast_single;
  ShortState &m = g_short;
  const uint64_t fw = way.fw, ft = way.ft, seq = g_chain_hint.seq;
  const auto *const keep = static_cast<const SpecKeep *>(f.spec_held_keep);
  const Targets &t = f.targets;
  auto &s = State();
  m.seq = 0;
  if ((!f.target_words_valid || !f.bools_read) && f.valid && seq && f.seq == seq) [[unlikely]]
    ShortWordsSay(f, g_short_device, fw);
  const auto why = [&]() -> u32 {
    if (!f.valid || !seq || f.seq != seq || !f.shaders_fast || f.hooked || !f.vs || !f.declaration)
      return 0;
    if (f.steady_seq || f.steady_armed || f.steady_restate != kRestateAsk)
      return 1;
    if (!keep || !keep->valid || keep != g_spec_cur || f.spec_held_seq != seq || f.spec_held_gen != g_spec_gen || f.spec_held_per_instance ||
        f.spec_held_ab != AbOfKept())
      return 2;
    if (g_early_depth_listed >= 0 || native::g_occlusion_query_open || fsr3::g_live || g_uip.active || g_cube_half.target_va ||
        gpu_profile::Timed() || gpu_profile::FrameDiagActive())
      return 3;
    if (!f.pipeline || !f.kp || !f.pipeline_settled || !PipelineSettled(f.pipeline) || f.key_spec_kp != f.kp || f.key_rs_epoch != f.rs_epoch ||
        f.key_spec_answers != keep->answers_gen)
      return 4;
    if (!s.list_open || g_bound.generation != s.list_generation || !g_bound.framebuffer || g_bound.framebuffer != f.bound_framebuffer ||
        g_bound.pipeline != f.pipeline || !g_bound.layout || g_bound.viewport_serial != f.vp_serial || f.vp_count != u8(t.color_count))
      return 5;
    if (!g_bound.pushed_ubos || !g_bound.shared_words_set || !g_bound.pushed_shared_valid || !g_bound.memexport ||
        g_draw_sc.memexport_address != g_bound.memexport_address || g_bound.upload_replay_set ||
        (!g_bound.depth_bias_set && g_depth_bias_switches.on))
      return 6;
    if (s.command_list != banjo::renut_gpu::record::g_proxy)  // (InlineOps without the stage's verify, whose hash ShortHashedLocked records)
      return 7;
    if (f.surface_epoch != g_surface_epoch || f.framebuffer_epoch != g_framebuffer_epoch || f.layout_epoch != g_layout_epoch ||
        f.bind_layout_epoch != g_layout_epoch || f.handed_none_gen != g_handed_gen)
      return 8;
    if ((g_draw_sc.tessellation[0] | g_draw_sc.tessellation[1] | g_draw_sc.tessellation[2]) != 0 || !g_draw_sc_track.ready ||
        g_draw_sc_track.AnyLeft())
      return 9;
    if (f.clip_kept_seq != seq || !f.rs_valid || !f.rs_sig_valid || f.rs_bool_spec != Fw(fw, kFwBoolSpec))
      return 10;
    if (!f.bools_read)
      return 15;
    if (!f.target_words_valid)
      return 16;
    if ((f.viewport_made == 0 && Ft(ft, kFtViewportNumber)) || f.viewport_tiles != g_tiles.size() || f.viewport_predication != g_replay_predication)
      return 11;
    if (const HostSurface *const first = t.color_count ? t.colors[0] : t.depth;
        Ft(ft, kFtSampleMask) && ((first && first->samples != plume::RenderSampleCount::COUNT_1) || g_bound.sample_mask != 0xFFFFu))
      return 12;
    if (f.ps && f.ps->copies_fetch >= 0 && Fw(fw, kFwCopyDraws))
      return 13;
    if (!g_draw_resources)
      return 14;
    return u32(std::size(kShortRefused));
  }();
  if (why != std::size(kShortRefused)) {
    ++m.refused[why];
    return;
  }
  const d3d::Device &dev = GuestDevice(g_short_device).dev();
  const u32 depth_control = u32(dev.m_ControlPacket.DepthControl);
  const u32 color_mask = u32(dev.m_ValuesPacket.ColorMask) & 0xFFFFu;
  ++m.begun;
  static_assert(sizeof(m.bound) == offsetof(BoundFirst, layout) + sizeof(BoundFirst::layout));
  std::memcpy(m.bound, &g_bound, sizeof(m.bound));
  m.vs_entry = f.vs->entry;
  m.ps_entry = f.ps ? f.ps->entry : nullptr;
  m.base = DrawsWithBaseVertex(f.vs, f.host_vs, (fw & ~(kFwUsualOn | kFwUsualOff)) | kFwUsualOn);
  m.depth_writes = f.targets.depth && (((f.kp_hot.depth_control & 2) && (f.kp_hot.depth_control & 4)) ||
                                       DmcStencilWrites(f.kp_hot.depth_control, f.kp_hot.stencil_ref_mask, true));
  // (FastDrawLocked's answer for targets that hold no hand-over: of the device's words.)
  m.depth_readonly = Fw(fw, kFwHandOverSampled) && !(((depth_control & 2) && (depth_control & 4)) ||
                                                     DmcStencilWrites(depth_control, u32(dev.m_ValuesPacket.StencilRefMask)));
  m.restores = f.targets.depth && Fw(fw, kFwDepthRestore);
  m.writes_colour = t.color_count && (color_mask & ((1u << (4 * t.color_count)) - 1u)) != 0;  // (DrawsWithoutPixelShader's first question)
  m.masked_bools = false;
  for (const u32 word : f.rs_masked_bools)
    m.masked_bools |= word != 0;
  m.layout_hash = f.declaration->layout_hash;
  m.alpha_to_mask = ((u32(dev.m_ControlPacket.ColorControl) >> 4) & 1) && banjo::renut_gpu::AlphaToMaskTestOn();
  m.seq = seq;
}

[[gnu::cold, gnu::noinline]] int ShortLeft(u32 why) {
  ++g_short.left[why];
  return 0;
}
[[gnu::cold, gnu::noinline]] int ShortLeftFields(u32 fields) {
  return ShortLeft((fields & (fields - 1)) ? kShSeveral
                   : fields & kFieldViewPackets ? kShView
                   : fields & kFieldBools       ? kShBools
                   : fields & kFieldDest        ? kShDest
                                                : kShMisc);
}
// FastDrawLocked's questions of a call that may cover its target (ports 1538 and 1549): a pass that nobody reads, textures that it cannot use.
[[gnu::noinline]] bool ShortCovers(const DrawCall &call, const ShaderRecord &ps, uint64_t fw) {
  return CoverShapeOf(call, true) >= 0 && ((Fw(fw, kFwCopyDraws) && ps.unseen) || (Fw(fw, kFwUnread) && ps.unread_ask));
}
[[gnu::cold, gnu::noinline]] int ShortLeftMade(u32 why, const Geometry &geometry, CachedStream *const copies[kMaxVertexStreams], bool mesh_binds,
                                               const MadeGeometry *&made) {
  ++g_short.left[why];
  made = KeepMadeGeometry(geometry, copies, true, mesh_binds);
  return 0;
}
// A draw of ranges: its geometry made as the long form makes it, which draws it.
[[gnu::noinline]] int ShortRanges(const GuestDevice &device, const DrawCall &call, Geometry &geometry, CachedStream *const copies[kMaxVertexStreams],
                                  const MadeGeometry *&made) {
  ++g_short.left[kShGeometry];
  if (PrepareGeometry(device, call, geometry))
    made = KeepMadeGeometry(geometry, copies, false, false);
  return 0;
}
int ShortFailed() {  // (as FastDrawLocked's -1)
  g_short.seq = 0;
  return -1;
}
// The epochs' line differs from the state's: nothing (a texture slot's size: the spec answers ask for that), textures to be filled again, or more.
enum ShortMoved : u32 { kMovedNothing, kMovedTextures, kMovedMore };
[[gnu::noinline]] u32 ShortEpochsMoved(const FastState &f) {
  if (f.surface_epoch != g_surface_epoch || f.framebuffer_epoch != g_framebuffer_epoch || f.layout_epoch != g_layout_epoch ||
      f.handed_none_gen != g_handed_gen)
    return kMovedMore;
  return f.texture_epoch != g_texture_epoch || f.depth_epoch != g_depth_epoch || f.texture_frame != g_texture_frame ? kMovedTextures : kMovedNothing;
}
// Which kinds of a draw's reads are looked for among the pending exports, and whether one is there (FastDrawLocked's: every slot converted for
// the textures' look).
enum : u32 { kAskStreams = 1, kAskFetch = 2, kAskIndex = 4, kAskTextures = 8 };
[[gnu::noinline]] bool ShortExportReads(const GuestDevice &device, const DrawCall &call, const ShaderRecord &vs,
                                        const VertexDeclarationRecord &declaration, u32 texture_mask, u32 ask) {
  FetchStorage storage;
  if (ask & kAskTextures)
    FetchesOfDevice(device.dev(), texture_mask, storage.f);
  return FastExportReads(device, call, vs, declaration, storage.f, texture_mask, (ask & kAskStreams) != 0, (ask & kAskFetch) != 0,
                         (ask & kAskIndex) != 0, (ask & kAskTextures) != 0);
}
// banjo_renut_exports_told (A/B 5220), for a draw that is not told everything: a slot that its recording did not find far from all exports, a shader
// with buffers read by address, or the verify. FastDrawLocked's rule for whole buffers ('fill': its textures_inputs). Whether the draw reads a
// pending export: then nothing is counted here, the long form does.
[[gnu::noinline]] bool ShortExportsNear(const FastState &f, const GuestDevice &device, const DrawCall &call, const ShaderRecord &vs,
                                        const VertexDeclarationRecord &declaration, u32 texture_mask, u32 fields, bool entries_changed, bool fill) {
  const GroupSummary &summary = vs.draw_summary;
  const bool told_buffers = !summary.bound_fetches;
  const bool moved = f.export_generation != g_export_generation, stale = moved || entries_changed;
  u32 ask = 0;
  if (!told_buffers) [[unlikely]] {
    if (stale || !f.export_streams_ok || &declaration != f.declaration ||
        (fields & (kFieldFetch | kFieldVertexFetch | kFieldStreams | kFieldDecl)))
      ask = kAskStreams;
    if (call.indexed && (moved || !f.export_index_ok || (fields & kFieldIndex)))
      ask |= kAskIndex;
  }
  if (summary.memory_fetches && (stale || !f.export_fetch_ok || (fields & (kFieldFetch | kFieldVertexFetch))))
    ask |= kAskFetch;
  const u32 slots = stale || !f.export_textures_ok || fill ? TexturesNearExports(texture_mask) : 0u;
  if (slots)
    ask |= kAskTextures;
  if (ask && ShortExportReads(device, call, vs, declaration, slots, ask)) [[unlikely]]
    return true;
  g_exports_told.slots += u32(std::popcount(slots));
  ++(told_buffers ? g_exports_told.buffers : g_exports_told.others);
  if (g_exports_told.verify) [[unlikely]]
    ExportsToldVerify(device, call, vs, declaration, texture_mask & ~slots, told_buffers);
  return false;
}
// A draw that samples nothing behind one that did (FastDrawLocked's skip_textures).
[[gnu::noinline]] void ShortNoTextures(FastState &f) {
  f.named_slots = f.textures_valid ? f.named_slots : 0u;  // (renut_named_textures: not behind what took them away)
  f.textures_valid = true;
  f.texture_mask = 0;
  KeepTextureBytes(f, 0);
  f.texture_frame = TextureFrameLocked();
  f.texture_epoch = g_texture_epoch;
  f.depth_epoch = g_depth_epoch;
  f.fx_float_sampled = f.fx_words_viewed = 0;
  f.layout_epoch = g_layout_epoch;
}
// The render state's number for the words 'rs' with the kept targets and the bools that the shaders are made for (FastDrawLocked's rs_new).
uint64_t ShortStateNumber(const FastState &f, const u32 (&rs)[20]) {
  u32 key_rs[20];
  std::memcpy(key_rs, rs, sizeof(key_rs));
  if (!f.targets.depth && !f.targets.depth_dropped)
    key_rs[5] = key_rs[6] = key_rs[7] = 0;
  std::memcpy(key_rs + 10, f.rs_masked_bools, 32);
  return RenderStateIdLocked(key_rs, f.rs_sig);
}
// Other shaders, one of which (or of those before) is made for the values of its bools: the render state's number for them.
[[gnu::noinline]] void ShortBoolsLocked(FastState &f, const u32 *vs_mask, const u32 *ps_mask) {
  u32 masked[8] = {};
  u32 any = 0;
  for (u32 w = 0; w < 8; ++w) {
    masked[w] = f.rs[10 + w] & ((vs_mask ? vs_mask[w] : 0u) | (ps_mask ? ps_mask[w] : 0u));
    any |= masked[w];
  }
  g_short.masked_bools = any != 0;
  if (SameBytes<32>(masked, f.rs_masked_bools))
    return;
  std::memcpy(f.rs_masked_bools, masked, sizeof(masked));
  f.rs_epoch = ShortStateNumber(f, f.rs);
}
// The state's words are set in front of the draw (kFieldViewPackets, alone among the fields of a pass; banjo_renut_short_state, A/B 4163): what
// FastDrawLocked asks again for them. The kept state is not touched yet (but the viewport's number, which is right for either form): the draw may still
// be given up. 'm' has the pass's answers for the new words from here on; behind a draw of the long form ShortMakeLocked makes them.
// Its answer: what is another than the draw before's of the words set: the render state, the colour mask for the spec answers. 0: given up ('why').
enum : u32 { kNewWords = 1, kNewState = 2, kNewMask = 4 };
struct ShortNewState {
  uint64_t rs_epoch;
  u32 spec_mask, why;
  u32 rs[20];
};
[[gnu::noinline]] u32 ShortStateLocked(FastState &f, const GuestDevice &device, uint64_t fw, uint64_t ft, ShortNewState &n) {
  ShortState &m = g_short;
  const d3d::Device &dev = device.dev();
  const Targets &t = f.targets;
  const u32 depth_control = u32(dev.m_ControlPacket.DepthControl);
  // (Targets that depend on these words are gathered again: the long form's.)
  if (t.depth_dropped || t.depth_kept_smaller || t.depth_larger ||
      (Fw(fw, kFwDropUnusedDepth) && t.depth && t.color_count && (depth_control & 3u) == 0u)) [[unlikely]] {
    n.why = kShStateDepth;
    return 0;
  }
  const ViewportState &viewport = ComputeViewport(device, t);
  if (const uint64_t made = g_viewport_memo.made[g_viewport_memo.last]; made != f.viewport_made) {
    if (std::memcmp(&viewport, &f.viewport, sizeof(viewport)) != 0) {
      n.why = kShStateView;
      return 0;
    }
    f.viewport_made = made;  // (the same one, for another cull mode)
  }
  FastRenderState(dev, g_draw_sc.booleans, n.rs, true, Ft(ft, kFtClipDisable));
  const bool other = !SameBytes<40>(n.rs, f.rs) || n.rs[18] != f.rs[18];
  n.rs_epoch = other ? ShortStateNumber(f, n.rs) : f.rs_epoch;
  n.spec_mask = Fw(fw, kFwSpecWrittenTargets) ? n.rs[4] : 0xFFFFu;
  m.depth_writes = t.depth && ((depth_control & 6u) == 6u || DmcStencilWrites(depth_control, n.rs[6], true));
  m.depth_readonly = Fw(fw, kFwHandOverSampled) && !((depth_control & 6u) == 6u || DmcStencilWrites(depth_control, u32(dev.m_ValuesPacket.StencilRefMask)));
  m.writes_colour = t.color_count && (n.rs[4] & ((1u << (4 * t.color_count)) - 1u)) != 0;
  m.alpha_to_mask = ((u32(dev.m_ControlPacket.ColorControl) >> 4) & 1) && banjo::renut_gpu::AlphaToMaskTestOn();
  return kNewWords | (other ? u32(kNewState) : 0u) | (n.spec_mask != f.spec_held_mask ? u32(kNewMask) : 0u);
}
// ... and taken into the kept state and the block, by a draw that is this form's now; its alpha test, by its pixel shader (FastDrawLocked's).
[[gnu::noinline]] void ShortStateTake(FastState &f, SharedConstants &sc, const d3d::Device &dev, const ShaderRecord &vs, const ShaderRecord *ps, uint64_t ft,
                                      const ShortNewState &n) {
  SetUserClipPlane(sc, dev, vs.hash, Ft(ft, kFtClipPlaneSkip));
  const u32 color_control = u32(dev.m_ControlPacket.ColorControl);
  u32 func = (color_control & 8) ? (color_control & 7) : 7;
  float threshold = dev.m_ValuesPacket.AlphaRef;
  if (g_short.alpha_to_mask) {
    const HostSurface *const first = f.targets.color_count ? f.targets.colors[0] : f.targets.depth;
    if (ps && first && first->samples == plume::RenderSampleCount::COUNT_1)
      AlphaToMaskTestSingleSample(func, threshold);
  }
  // (Counted by kind, for the 10 s line.)
  ShortState &m = g_short;
  const auto differs = [&](u32 from, u32 to) {
    u32 d = 0;
    for (u32 i = from; i < to; ++i)
      d |= n.rs[i] ^ f.rs[i];
    return u32(d != 0);
  };
  const u32 kinds[8] = {differs(0, 4), differs(4, 5), differs(5, 6), differs(6, 8), differs(8, 9), differs(9, 10) | differs(18, 19),
                        u32(func != f.alpha_test_func), u32(std::memcmp(&threshold, &sc.alpha_threshold, 4) != 0)};
  u32 any = 0;
  for (u32 i = 0; i < 8; ++i)
    m.state_words[i] += kinds[i], any |= kinds[i];
  ++m.states_taken;
  m.states_same += !any;
  std::memcpy(f.rs, n.rs, sizeof(f.rs));
  f.rs_epoch = n.rs_epoch;
  f.spec_held_mask = n.spec_mask;
  SetShared(sc, sc.alpha_test_func, func);
  SetShared(sc, sc.alpha_threshold, threshold);
  f.alpha_test_func = func;
}
// The pipeline's alpha function where the draw has a test (port 1212, and port 1547's proof).
[[gnu::noinline]] u32 ShortAlphaLocked(const FastState &f, const u8 *device_state, const DrawCall &call, const ReplayConstants &replay,
                                       const ShaderRecord &vs, ShaderRecord *ps, const VertexDeclarationRecord &declaration, const u32 *strides,
                                       CachedStream *const *copies, u32 zero_stride_mask) {
  const GuestDevice device(device_state);
  return PipelineAlphaFuncTested(ps, f.alpha_test_func, g_draw_sc.alpha_threshold, device_state, &replay,
                                 {device, call, vs, declaration, strides, copies, zero_stride_mask, f.fx, g_draw_sc, f.targets.depth});
}
// The spec answers made for this draw, in the place SpecByCodes gave.
[[gnu::noinline]] void ShortAnswersMake(SpecKeep &sk, const SpecAsk &ask, const u8 *device_state, const ReplayConstants &replay, const ShaderRecord &vs) {
  ++g_short.made_answers;
  ++g_spec_made;
  ++g_spec_gen;
  SpecKeepMake(sk, ask, g_draw_sc, vs, DrawFloatConstants(device_state, &replay, false), false, true);
  SpecCodesKeep(sk, g_draw_sc);
  if (g_spec_lines_seen & kSpecScalarLines)
    g_shared_marks.scalars_seen = true;
  g_spec_lines_seen = 0;
}
// The pipeline table's first place does not answer by numbers alone: the rest of FastDrawLocked's look (both ways, the key's words, a stand-in
// that is still young), and the pipeline made. Takes the entry's answers into the state.
[[gnu::noinline]] FastPipeline &ShortPipelineOther(FastState &f, const FastKeyAsk &a, u32 index, const ShaderCacheEntry *ps_entry) {
  ++g_short.second;
  const SpecKeep &sk = a.sk;
  const u32 answers_no = AnswersNo(sk.answers_gen);
  const auto same_inputs = [&](const FastPipeline &e) {
    if (!(e.pipeline && e.rs_epoch == f.rs_epoch && e.vs == a.vs->entry && e.ps == ps_entry && e.layout_hash == a.declaration->layout_hash &&
          e.misc == a.misc))
      return false;
    if (answers_no && AnswersNo(e.spec_gen))
      return AnswersNo(e.spec_gen) == answers_no;
    return (e.spec_keep == &sk && e.spec_gen == sk.answers_gen && sk.answers_gen) ||
           (e.key.fetch_pad == (e.key.pixel_shader ? sk.plain : 0u) && (e.key.reserved & 8u) == sk.clip &&
            SameBytes<sizeof(sk.words.w)>(e.key.sasrt_words, sk.words.w) && !FetchSpecDiffers(e.key, sk.fetch));
  };
  const auto fresh = [&](const FastPipeline &e) {
    return (e.prebuild_epoch == a.prebuild_epoch || !e.provisional ||
            ProvisionalTicks() - g_fast_pipeline_made[&e - g_fast_pipelines] < ProvisionalKeepTicks()) &&
           e.generation == g_fast_pipeline_generation;
  };
  FastPipeline *cp = &g_fast_pipelines[index];
  bool same = same_inputs(*cp);
  bool hit = same && fresh(*cp);
  if (!hit) {
    FastPipeline &other = g_fast_pipelines[index ^ 1u];
    const bool other_same = same_inputs(other);
    if (other_same && fresh(other)) {
      cp = &other;
      hit = same = true;
    } else if (!same && (other_same || !other.pipeline ||
                         (cp->pipeline && uint8_t(g_fast_pipeline_stamp - other.stamp) > uint8_t(g_fast_pipeline_stamp - cp->stamp)))) {
      cp = &other;
      same = other_same;
    }
  }
  FastPipeline &c = *cp;
  c.stamp = ++g_fast_pipeline_stamp;
  if (same && !(answers_no && AnswersNo(c.spec_gen) == answers_no)) {
    c.spec_keep = &sk;
    c.spec_gen = sk.answers_gen;
  }
  if (hit) {
    ++g_fast_pipeline_hits;
    f.kp = &c.key;
    f.kp_hot = c.hot;
    f.blend_used = c.blend_used;
    f.pipeline = c.pipeline;
    f.pipeline_settled = !c.provisional;
  } else {
    FastPipelineMake(c, f, same, true, a);
  }
  return c;
}
// A pipeline whose program may still be put in place of its stand-in: looked at at each of its draws, so the run ends behind this one.
[[gnu::cold, gnu::noinline]] void ShortUnsettled(plume::RenderPipeline *pipeline) {
  if (plume::Deko3DRefreshPipeline(pipeline)) {
    g_bound.pipeline = nullptr;
    g_bound.depth_bias_set = false;
  }
  g_short.seq = 0;
}
// Another key reads the blend constant.
[[gnu::noinline]] void ShortBlend(plume::RenderCommandList *cmd, const d3d::Device &dev, const PipelineKey &key) {
  float rgba[4];
  if (DrawBlendConstant(dev, key, rgba) && !(g_bound.blend_constant_set && SameBytes<sizeof(rgba)>(rgba, g_bound.blend_constant)) &&
      SetBlendConstant(cmd, rgba)) {
    std::memcpy(g_bound.blend_constant, rgba, sizeof(rgba));
    g_bound.blend_constant_set = true;
  }
}
// The draws with something of their own behind the pipeline: constant 1406's registers, a point's push.
[[gnu::cold, gnu::noinline]] void ShortExtras(plume::RenderCommandList *cmd, const FastState &f, const ShaderRecord *ps, const u8 *device_state,
                                              const ReplayConstants &replay, const SasrtSpecWords &words) {
  if (ps && (words.w[35] & 80u))
    PushPreshaderLocked(cmd, *ps, DrawFloatConstants(device_state, &replay, true), g_draw_sc, g_pushed_buffers.address + kPushedFloatStride,
                        words.w[35] & 16u, words.w[35] & 64u);
  if (f.kp_hot.notes & KeyHot::kNotePointSprite) {
    const DrawPushConstants push{0, 0, 0};
    cmd->setGraphicsPushConstants(0, &push, 0, sizeof(push));
  }
}
[[gnu::cold, gnu::noinline]] void ShortFloatsLeft(plume::RenderCommandList *cmd, const u8 *device_state, const ReplayConstants &replay,
                                                  const ShaderRecord &vs, const ShaderRecord *ps, u32 stages) {
  PushDrawFloatsLeft(cmd, device_state, &replay, vs, ps, stages, true);
  if (g_bound.upload_replay_set) {
    g_bound.vs_constants.replay = 0;
    g_bound.ps_constants.replay = 0;
    g_bound.upload_replay_set = false;
  }
}

// 1: drawn; -1: failed; 0: not one for the short form, nothing of it recorded ('made': its geometry, when that was made). Render thread, for a
// draw right behind the one of g_short.seq, which is the last one of the kept state too.
// 'kWords': the draws with words of the state set in front of them (banjo_renut_short_state), 4 of 100: a function of their own, so that the usual draw
// asks for none of it (as questions within the one function they were 14 to 21 instructions of each draw, by the compiler's text).
template <bool kWords = false>
[[gnu::noinline]] int ShortDrawLocked(const u8 *device_state, const DrawCall &call, const ReplayConstants &replay, const ReplayWay &way,
                                      const MadeGeometry *&made) {
  FastState &f = g_fast_single;
  ShortState &m = g_short;
  const ChainHint &chain = g_chain_hint;
  // (ShortSwitches' answers as constants, so that nothing below asks for them.)
  const uint64_t fw = (way.fw & ~(kFwUsualOn | kFwUsualOff | kShortFwOff)) | kFwUsualOn;
  const uint64_t ft = (way.ft & ~(kFtUsualOn | kFtUsualOff | kShortFtOn | kShortFtOff)) | kFtUsualOn | kShortFtOn;
  const u32 fields = chain.fields;
  // What the whole pass has the same (ShortMakeLocked), or the long form.
  constexpr u32 kPass = kFieldBools | kFieldDest | kFieldViewPackets | kFieldMisc | kField29C0 | kFieldPredication;
  u32 news = 0;
  ShortNewState state;
  if constexpr (kWords) {
    news = ShortStateLocked(f, GuestDevice(device_state), fw, ft, state);
    if (!news)
      return ShortLeft(state.why);
  } else if (fields & kPass) [[unlikely]] {
    if ((fields & kPass) == kFieldViewPackets && m.states)
      return ShortDrawLocked<true>(device_state, call, replay, way, made);
    return ShortLeftFields(fields & kPass);
  }
  if (call.primitive == kPointList || call.tessellation || call.up_vertices || call.up_indices) [[unlikely]]
    return ShortLeft(kShCall);
  if ((fields & kFieldTargets) && (!SameBytes<16>(device_state + d3d::kDeviceOffsetRenderTargets, f.target_words) ||
                                   std::memcmp(device_state + d3d::kDeviceOffsetRenderTargets + 16, f.target_words + 4, 4) != 0)) [[unlikely]]
    return ShortLeft(kShTargets);
  const GuestDevice device(device_state);
  const d3d::Device &dev = device.dev();
  // The shaders and the declaration.
  ShaderRecord *vs = f.vs, *device_ps = f.ps;
  plume::RenderShader *host_vs = f.host_vs, *host_ps = f.host_ps;
  const VertexDeclarationRecord *declaration = f.declaration;
  const u32 *strides = f.shader_strides;
  bool from_va = f.declaration_from_va, shaders_new = false, entries_changed = false, base = m.base;
  const ShaderCacheEntry *vs_entry = m.vs_entry, *device_ps_entry = m.ps_entry;
  u32 texture_mask = f.draw_texture_mask, pipeline_at = 0;
  if (fields & (kFieldShaders | kFieldDecl)) {
    if (fields & kFieldShaders) {
      if (!(replay.shader_generation && ReplayedShaders(device, replay, vs, device_ps))) {  // (A/B 4310, as FastDrawLocked)
        vs = FindShaderLocked(device.U32(d3d::kDeviceOffsetVertexShader), RecordKind::VertexShader);
        device_ps = FindShaderLocked(device.U32(d3d::kDeviceOffsetPixelShader), RecordKind::PixelShader);
      }
      if (!vs) [[unlikely]]
        return ShortLeft(kShShaders);
      host_vs = HostShaderOf(vs);
      host_ps = device_ps ? HostShaderOf(device_ps) : nullptr;
      shaders_new = vs != f.vs || device_ps != f.ps;
    }
    if (shaders_new) {
      u32 cases = 0;
      if (!host_vs || (device_ps && !host_ps) || ShadersMissWhy(*vs, device_ps, fw, cases) != kFastWhyCount || (cases & kCaseHooked) ||
          (device_ps && device_ps->copies_fetch >= 0 && Fw(fw, kFwCopyDraws))) [[unlikely]]
        return ShortLeft((cases & kCaseSkinOnce) ? kShSkin : kShShaders);
      if (const void *lr = vs->draw_summary.literal_runs)
        __builtin_prefetch(lr);
      if (const void *lr = device_ps ? device_ps->draw_summary.literal_runs : nullptr)
        __builtin_prefetch(lr);
      base = DrawsWithBaseVertex(vs, host_vs, fw);
      vs_entry = vs->entry;
      device_ps_entry = device_ps ? device_ps->entry : nullptr;
      entries_changed = vs_entry != m.vs_entry || device_ps_entry != m.ps_entry;
    }
    declaration = DrawDeclarationLocked<true>(device, call, *vs, strides, from_va);
    if (!declaration) [[unlikely]]
      return ShortLeft(kShDecl);
  }
  if (call.count <= u32(kCoverMost) && device_ps && ShortCovers(call, *device_ps, fw)) [[unlikely]]
    return ShortLeft(kShCover);
  // Whether it is drawn with its pixel shader (none that writes colour is without). A pass goes from draws that have one to draws that have none and
  // back (the shadow maps': only what is tested by its alpha has one): all that follows asks for the shaders of the draw itself. But the alpha
  // test that stands for alpha to coverage goes with the shader (FastDrawLocked's words of it).
  const bool depth_only =
      !kWords && !entries_changed ? f.depth_only : !m.writes_colour && device_ps && DrawsWithoutPixelShader(device, f.targets, *device_ps);
  if constexpr (kWords)
    entries_changed |= depth_only != f.depth_only;  // (without other shaders: by the state's words)
  ShaderRecord *const ps = depth_only ? nullptr : device_ps;
  const ShaderCacheEntry *const ps_entry = depth_only ? nullptr : device_ps_entry;
  if (!kWords && m.alpha_to_mask && (ps == nullptr) != (f.depth_only || !f.ps)) [[unlikely]]
    return ShortLeft(kShAlphaMask);
  const uint64_t layout_hash = declaration->layout_hash;
  if (entries_changed || (news & kNewState)) {
    if (entries_changed)
      texture_mask = vs->draw_summary.texture_fetches | (ps ? ps->draw_summary.texture_fetches : 0u);
    // The pipeline's entry, asked for while the geometry and the textures are made. (banjo_renut_named_answers: with other shaders the draw before
    // asked for the one that this draw's name says.)
    if (!entries_changed || !g_spec_state.on) {
      pipeline_at = FastPipelineIndex(kWords ? state.rs_epoch : f.rs_epoch, vs_entry, ps_entry, layout_hash,
                                      (f.key_misc & ~0xFFFu) | call.primitive | f.alpha_test_func << 9);
      __builtin_prefetch(&g_fast_pipelines[pipeline_at]);
      __builtin_prefetch(&g_fast_pipelines[pipeline_at].hot);
    }
  }
  if ((texture_mask & ~g_draw_resources->mask) != 0) [[unlikely]]  // (a slot from 26 on has no object)
    return ShortLeft(kShTextures);
  // The geometry.
  Geometry geometry;
  CachedStream *copies[kMaxVertexStreams] = {};
  const HostVertexLayout &layout = declaration->layout;
  g_mesh_binds_valid = false;
  if (!WholeGeometryLocked(device, call, *vs, strides, layout, layout.copy_hash, geometry, copies)) [[unlikely]]
    return ShortRanges(device, call, geometry, copies, made);
  const bool mesh_binds = g_mesh_binds_valid;
  // Behind it: what is bound, and the epochs.
  auto &s = State();
  if (!s.list_open || s.list_generation != m.bound[0] || !SameBytes<sizeof(m.bound)>(m.bound, &g_bound)) [[unlikely]]
    return ShortLeftMade(kShBound, geometry, copies, mesh_binds, made);
  u32 moved = kMovedNothing;
  if (banjo::renut_gpu::Line64Differs(reinterpret_cast<const u8 *>(&f), reinterpret_cast<const u8 *>(&g_draw_epochs), true)) [[unlikely]]
    moved = ShortEpochsMoved(f);
  if (moved == kMovedMore || (m.restores && (g_surface_write_seq != f.sasrt_write_seq || g_depth_restores_held != 0)) ||
      (m.depth_writes && f.targets.depth->layout != plume::RenderTextureLayout::DEPTH_WRITE)) [[unlikely]]
    return ShortLeftMade(kShEpochs, geometry, copies, mesh_binds, made);
  // Whether the slots are to be filled.
  bool fill = entries_changed || !f.textures_valid || f.texture_mask != texture_mask || moved != kMovedNothing, bytes_known = false;
  u32 same_bytes = ~0u;
  // (renut_named_textures, A/B 4260: which slots may be others the recording says, without a look at the device or at their objects.)
  const bool named = NamedFillLast(f);
  const u32 others = named ? texture_mask & ~NamedSlotsStanding(f) : texture_mask;
  if (fields & (kFieldFetch | kFieldTexWords)) {
    if (named) [[likely]] {
      fill |= others != 0;
      if (!fill && (FillSwitches() & kFsNamedVerify)) [[unlikely]]
        VerifyNames(f, device_state, texture_mask);
    } else if (steady::ChunksChanged(SlotChunksOf(f, texture_mask), chain.changed)) {
      const u32 same = SlotsWithBytesSame(f, device_state, texture_mask & f.tex_bytes_mask);
      bytes_known = f.tex_bytes_valid;
      same_bytes = bytes_known ? same : ~0u;
      fill |= !bytes_known || same != texture_mask;
    }
  }
  if (!fill) {  // (a slot with another object than its last fill's, or filled without one, whose header the long form would look at: filled)
    u32 differ = 0;
    for (u32 bits = others; bits; bits &= bits - 1) {
      const u32 r = u32(std::countr_zero(bits));
      differ |= u32(f.texture_obj[r] != g_draw_resources->slot[r]);
    }
    fill = differ != 0;
  }
  // The pending exports: none that the draw reads. (banjo_renut_exports_told: whole buffers were asked for where they were found, and the recording
  // knows the slots that lie far from all exports: mostly one compare.)
  const GroupSummary &reads = vs->draw_summary;
  if (AnyPendingExports()) {
    if (g_exports_told.on) [[likely]] {
      if (!(TexturesNearExports(texture_mask) | reads.memory_fetches | reads.bound_fetches | u32(g_exports_told.verify)))
        ++g_exports_told.buffers;
      else if (ShortExportsNear(f, device, call, *vs, *declaration, texture_mask, fields, entries_changed, fill)) [[unlikely]]
        return ShortLeftMade(kShExports, geometry, copies, mesh_binds, made);
    } else {
      u32 ask = kAskStreams | kAskFetch | kAskIndex | kAskTextures;
      if (f.export_generation == g_export_generation) [[likely]] {
        ask = (entries_changed || !f.export_streams_ok || declaration != f.declaration ||
                       (fields & (kFieldFetch | kFieldVertexFetch | kFieldStreams | kFieldDecl))
                   ? u32(kAskStreams)
                   : 0u) |
              (entries_changed || !f.export_fetch_ok || (fields & (kFieldFetch | kFieldVertexFetch)) ? u32(kAskFetch) : 0u) |
              (!f.export_index_ok || (fields & kFieldIndex) ? u32(kAskIndex) : 0u) | (!f.export_textures_ok || fill ? u32(kAskTextures) : 0u);
      }
      if (!call.indexed)
        ask &= ~u32(kAskIndex);
      if (ask && ShortExportReads(device, call, *vs, *declaration, texture_mask, ask)) [[unlikely]]
        return ShortLeftMade(kShExports, geometry, copies, mesh_binds, made);
    }
    f.export_index_ok = call.indexed || (f.export_index_ok && f.export_generation == g_export_generation && !(fields & kFieldIndex));
    f.export_generation = g_export_generation;
    f.export_none = f.export_streams_ok = f.export_fetch_ok = f.export_textures_ok = true;
  }
  // The textures. (What a fill binds may move what the targets' bind reads: then the long form goes on from here, and finds them filled.)
  SharedConstants &sc = g_draw_sc;
  g_handover_depth_readonly = m.depth_readonly;
  if (shaders_new || (kWords && entries_changed))
    g_fetch_3d_mask = Fetch3DMaskOf(vs, ps);
  if (!texture_mask) {
    if (!f.textures_valid || f.texture_mask || moved != kMovedNothing) [[unlikely]]
      ShortNoTextures(f);
  } else if (fill) {
    ++m.fills;
    if (!RefillRecordedTexturesLocked(f, device_state, sc, f.targets, texture_mask, same_bytes, bytes_known)) [[unlikely]]
      RefillTexturesLocked<true>(device_state, sc, f.targets, texture_mask, same_bytes, bytes_known, fw, true, nullptr, nullptr, vs->hash);
    if (!SameBytes<sizeof(m.bound)>(m.bound, &g_bound) || f.bind_layout_epoch != g_layout_epoch || f.surface_epoch != g_surface_epoch ||
        f.framebuffer_epoch != g_framebuffer_epoch || f.handed_none_gen != g_handed_gen) [[unlikely]]
      return ShortLeftMade(kShBound, geometry, copies, mesh_binds, made);
  } else if (Ft(ft, kFtCounts)) {
    m.float_sampled += f.fx_float_sampled;
    m.words_viewed += f.fx_words_viewed;
  }
  // From here the draw is this form's: nothing below gives it up.
  plume::RenderCommandList *const cmd = s.command_list;
  if constexpr (kWords)
    ShortStateTake(f, sc, dev, *vs, ps, ft, state);
  if (kWords || shaders_new) {
    m.shaders += shaders_new;
    if (entries_changed && Fw(fw, kFwBoolSpec)) {
      const u32 *const vm = BoolSpecMaskAny(vs), *const pm = ps ? BoolSpecMaskAny(ps) : nullptr;
      if (vm || pm || m.masked_bools) [[unlikely]]
        ShortBoolsLocked(f, vm, pm);
    }
  }
  m.base_less += !base;
  SetBaseVertex(sc, base ? 0u : geometry.whole_base);
  if (!reads.memory_fetches && !reads.bound_fetches && !FetchWordsLeft()) [[likely]] {
    f.fetch_kept = false;
    g_fetch_record.count = 0;
    g_fetch_record.unusable = false;
  } else {
    ++m.fetches;
    FetchDone done;
    done.no_exports = true;  // (asked above, as FastDrawLocked: every buffer the shader reads by address)
    if (!FetchSectionLocked(f, s, device, call, *vs, *declaration, strides, fields, entries_changed,
                            declaration == f.declaration && strides == f.shader_strides, fw, done)) [[unlikely]]
      return ShortFailed();
  }
  // The constants: the float groups that changed (a draw without a pixel shader leaves the pixel shader's for the next one that has one), then
  // the shared block's lines.
  if (const u32 stages = PushFloatsOfDraw(device_state, &replay, *vs, ps, FloatsHowOf(ft)) & (ps ? 3u : 1u)) [[unlikely]]
    ShortFloatsLeft(cmd, device_state, replay, *vs, ps, stages);
  g_spec_lines_seen |= g_sc_dirty & ~g_sc_spec_exempt;
  g_sc_spec_exempt = 0;
  if (g_sc_dirty)
    PushSharedDirty();
  // The spec answers: the draw before's, or by their key, or made.
  SpecKeep *sk = g_spec_cur;
  if (entries_changed || (news & kNewMask) || f.spec_held_dims != g_texture_slot_dims_epoch || (g_spec_lines_seen & kSpecLines) != 0) {
    ++m.asked;
    const auto ask = [&] {
      return SpecAsk{vs_entry, ps_entry, g_texture_slot_dims_epoch, &f.targets, f.spec_held_mask, std::min<u32>(f.targets.color_count, 4u),
                     f.spec_held_ab, reads.bound_fetches, false};
    };
    bool found = false;
    SpecKeep *const now = SpecNamed(ask, sc, texture_mask, reads.memory_fetches, true, found);
    if (found) [[likely]]
      g_spec_gen += now != sk;
    g_spec_cur = sk = now;
    if (!found) [[unlikely]]
      ShortAnswersMake(*sk, ask(), device_state, replay, *vs);
    f.spec_held_keep = sk;
    f.spec_held_gen = g_spec_gen;
    f.spec_held_bound = reads.bound_fetches;
    f.spec_held_dims = g_texture_slot_dims_epoch;
    if (!sk->valid) [[unlikely]] {
      f.spec_held_keep = nullptr;
      m.seq = 0;
    }
  }
  // The pipeline: the draw before's, or by the numbers of what it is made from.
  u32 key_alpha_func = f.alpha_test_func;
  if (key_alpha_func != 7 && ps)
    key_alpha_func = ShortAlphaLocked(f, device_state, call, replay, *vs, ps, *declaration, strides, copies, geometry.zero_stride_mask);
  const u32 misc = (f.key_misc & ~0xFFFu) | call.primitive | key_alpha_func << 9;
  const uint64_t prebuild_epoch = PrebuildEpochLocked(), answers = sk->answers_gen;
  const u32 answers_no = AnswersNo(answers);
  bool unsettled = false, other_key = kWords;  // (the depth bias and the blend constant are among the state's words)
  if (entries_changed || (news & kNewState) || misc != f.key_misc || layout_hash != m.layout_hash || prebuild_epoch != f.prebuild_epoch ||
      !(answers == f.key_spec_answers || (answers_no && answers_no == AnswersNo(f.key_spec_answers)))) {
    ++m.looked;
    const bool named = entries_changed && g_spec_state.on;  // (by the name that the answers were just found at, A/B 4311)
    if (named)
      pipeline_at = g_spec_order.LastPipeline();
    else if (kWords || !entries_changed || misc != ((f.key_misc & ~0xFFFu) | call.primitive | f.alpha_test_func << 9) || f.rs_epoch != f.key_rs_epoch)
      pipeline_at = FastPipelineIndex(f.rs_epoch, vs_entry, ps_entry, layout_hash, misc);
    FastPipeline *c = &g_fast_pipelines[pipeline_at];
    if (c->pipeline && c->rs_epoch == f.rs_epoch && c->vs == vs_entry && c->ps == ps_entry && c->layout_hash == layout_hash && c->misc == misc &&
        answers_no && AnswersNo(c->spec_gen) == answers_no && c->generation == g_fast_pipeline_generation &&
        (!c->provisional || c->prebuild_epoch == prebuild_epoch)) [[likely]] {
      c->stamp = ++g_fast_pipeline_stamp;
      f.kp = &c->key;
      f.kp_hot = c->hot;
      f.blend_used = c->blend_used;
      f.pipeline = c->pipeline;
      f.pipeline_settled = !c->provisional;
    } else {
      if (named)
        pipeline_at = FastPipelineIndex(f.rs_epoch, vs_entry, ps_entry, layout_hash, misc);
      c = &ShortPipelineOther(f,
                              FastKeyAsk{device, vs, ps, declaration, f.targets, sc, sk->fetch, sk->words, *sk, host_vs, ps ? host_ps : nullptr,
                                         call.primitive, false, key_alpha_func, sk->plain, sk->clip, misc, prebuild_epoch},
                              pipeline_at, ps_entry);
      if (named)
        g_spec_order.PipelineIs(u32(c - g_fast_pipelines));
      if (!f.pipeline) [[unlikely]]
        return ShortFailed();
    }
    f.key_rs_epoch = f.rs_epoch;
    f.key_misc = misc;
    f.prebuild_epoch = prebuild_epoch;
    m.layout_hash = layout_hash;
    other_key = true;
    if (!c->settled) [[unlikely]] {  // (read once for each entry: the pipeline's own line is the stage's)
      c->settled = PipelineSettled(c->pipeline);
      unsettled = !c->settled;
    }
  }
  f.key_spec_gen = g_spec_gen;
  f.key_spec_kp = f.kp;
  f.key_spec_keep = sk;
  f.key_spec_answers = answers;
  if (other_key) {
    if (unsettled) [[unlikely]]
      ShortUnsettled(f.pipeline);
    if (g_bound.pipeline != f.pipeline) {
      banjo::renut_gpu::record::detail::SetPipeline(f.pipeline);
      g_bound.pipeline = f.pipeline;
      m.bound[2] = uint64_t(reinterpret_cast<uintptr_t>(f.pipeline));
    }
  }
  if (f.kp_hot.notes & (KeyHot::kNotePreshader | KeyHot::kNotePointSprite)) [[unlikely]]
    ShortExtras(cmd, f, ps, device_state, replay, sk->words);
  if (other_key) {
    if (g_bound.depth_bias_kind != DepthBiasKindOf(call.primitive) || unsettled || kWords) [[unlikely]]
      SetDrawDepthBias(cmd, dev, f.targets.scale.Factor(), call.primitive);
    if (f.blend_used) [[unlikely]]
      ShortBlend(cmd, dev, *f.kp);
  }
  // The streams, what the targets note of a write, the draw.
  int32_t whole_place = 0;
  u32 draw_streams = 0;
  if (mesh_binds) [[likely]] {
    if (!BindZeroStream(cmd, layout)) [[unlikely]]
      return ShortFailed();
    draw_streams = MeshStreamsNew(layout, base ? 0u : geometry.whole_base);
  } else if (!BindWholeStreams(layout, copies, base ? 0u : geometry.whole_base, geometry.zero_stride_mask, base ? &whole_place : nullptr, nullptr))
      [[unlikely]] {
    return ShortFailed();
  }
  NoteFastWrites(f.targets, f.kp_hot, m.depth_writes, f.viewport.scissor, fw, ft);
  ++s.list_draws;
  if (entries_changed)
    f.vs_texture_fetch = reads.texture_fetches != 0;
  if (f.vs_texture_fetch) [[unlikely]]
    VertexTextureBarrierLocked();
  EmitFastDraw(cmd, geometry, true, base, whole_place, fw, ft, draw_streams, ps ? nullptr : vs);
  // What the next draw finds.
  const uint64_t seq = chain.seq;
  f.seq = f.spec_held_seq = f.clip_kept_seq = seq;
  f.sasrt_write_seq = g_surface_write_seq;
  if (kWords || (fields & (kFieldShaders | kFieldDecl))) {
    f.vs = vs;
    f.ps = device_ps;
    f.host_vs = host_vs;
    f.host_ps = host_ps;
    f.declaration = declaration;
    f.shader_strides = strides;
    f.declaration_from_va = from_va;
    f.draw_texture_mask = texture_mask;
    f.depth_only = depth_only;
    m.vs_entry = vs_entry;
    m.ps_entry = device_ps_entry;
    m.base = base;
  }
  ++m.draws;
  if (m.seq) [[likely]]  // (else something this draw did ended the run: SteadyOffLocked)
    m.seq = seq;
  return 1;
}

// The long form, and whether a short one may come behind it.
[[gnu::noinline]] bool ShortNotLocked(const u8 *device_state, const DrawCall &call, const ReplayConstants &replay, const ReplayWay &way,
                                      const MadeGeometry *made) {
  const int fast = FastDrawLocked<true>(device_state, call, &replay, made, way.fw, way.ft);
  if (!fast) [[unlikely]]
    return DrawStateLockedInner(device_state, call, &replay);
  if (way.small && fast > 0) {
    g_short_device = device_state;
    ShortMakeLocked(way);
  }
  return fast > 0;
}

// banjo_renut_fast_draw_verify: everything of a short draw derived again from the device, against what the draw used and left.
[[gnu::cold, gnu::noinline]] void ShortVerifyLocked(const u8 *device_state, const DrawCall &call, const ReplayConstants &replay, const ReplayWay &way) {
  FastState &f = g_fast_single;
  SharedConstants &sc = DrawSharedLocked();
  const GuestDevice device(device_state);
  const d3d::Device &dev = device.dev();
  const char *what = nullptr;
  const auto say = [&](bool differs, const char *name) {
    if (differs && !what)
      what = name;
  };
  say(g_sc_dirty != 0 || std::memcmp(&g_bound.pushed_shared, &sc, sizeof(sc)) != 0, "the shared block is not the pushed one");
  ShaderRecord *const vs = FindShaderLocked(device.U32(d3d::kDeviceOffsetVertexShader), RecordKind::VertexShader);
  ShaderRecord *const device_ps = FindShaderLocked(device.U32(d3d::kDeviceOffsetPixelShader), RecordKind::PixelShader);
  if (!vs || vs != f.vs || device_ps != f.ps) {
    ++g_short.differ;
    return VerifyNote(kVfShort, "the shaders", vs, device_ps);
  }
  say(HostShaderOf(vs) != f.host_vs || (device_ps ? HostShaderOf(device_ps) : nullptr) != f.host_ps, "the host's shaders");
  const u32 *strides = nullptr;
  bool from_va = false;
  say(DrawDeclarationLocked<true>(device, call, *vs, strides, from_va) != f.declaration || strides != f.shader_strides || from_va != f.declaration_from_va,
      "the declaration");
  u32 cases = 0;
  say(ShadersMissWhy(*vs, device_ps, way.fw, cases) != kFastWhyCount || (cases & kCaseHooked), "a shader of the long form's");
  say(std::memcmp(device_state + d3d::kDeviceOffsetRenderTargets, f.target_words, sizeof(f.target_words)) != 0, "the targets' words");
  VerifyPacketTargets(device, f.targets, f.vs, f.ps, "the targets of a short draw (banjo_renut_short_draw):");
  const bool depth_only = device_ps && DrawsWithoutPixelShader(device, f.targets, *device_ps);
  say(depth_only != f.depth_only, "the depth-only answer");
  say(device_ps && ShortCovers(call, *device_ps, way.fw), "a pass that may cover its target");
  ShaderRecord *const ps = depth_only ? nullptr : device_ps;
  const u32 mask = DrawSummaryOf(*vs).texture_fetches | (ps ? DrawSummaryOf(*ps).texture_fetches : 0u);
  say(mask != f.draw_texture_mask || (mask >> d3d::kTextureFetchSlots) != 0 || f.texture_mask != mask, "the texture mask");
  say(g_fetch_3d_mask != Fetch3DMaskOf(vs, ps), "the slots read through tfetch3D");
  float plane[4];
  ClipPlaneOf(dev, plane);
  say(std::memcmp(plane, sc.user_clip_planes[0], sizeof(plane)) != 0, "the clip plane");
  u32 bools[8];
  for (u32 i = 0; i < 8; ++i) {
    std::memcpy(&bools[i], reinterpret_cast<const u8 *>(&dev.m_Constants.VertexShaderB[0]) + 4 * i, 4);
    bools[i] = __builtin_bswap32(bools[i]);
  }
  say(std::memcmp(bools, sc.booleans, sizeof(bools)) != 0, "the bools");
  const u32 color_control = dev.m_ControlPacket.ColorControl;
  u32 func = (color_control & 8) ? (color_control & 7) : 7;
  float threshold = dev.m_ValuesPacket.AlphaRef;
  if (((color_control >> 4) & 1) && banjo::renut_gpu::AlphaToMaskTestOn())
    if (const HostSurface *first = f.targets.color_count ? f.targets.colors[0] : f.targets.depth;
        ps && first && first->samples == plume::RenderSampleCount::COUNT_1)
      AlphaToMaskTestSingleSample(func, threshold);
  say(func != sc.alpha_test_func || func != f.alpha_test_func || std::memcmp(&threshold, &sc.alpha_threshold, 4) != 0, "the alpha test");
  const ViewportState &viewport = ComputeViewport(device, f.targets);
  say(std::memcmp(&viewport, &f.viewport, sizeof(viewport)) != 0, "the viewport");
  const u32 depth_control = u32(dev.m_ControlPacket.DepthControl);
  const bool writes = ((depth_control & 2) && (depth_control & 4)) || DmcStencilWrites(depth_control, u32(dev.m_ValuesPacket.StencilRefMask));
  say(g_handover_depth_readonly != (Fw(way.fw, kFwHandOverSampled) && !writes), "the depth hand-over's answer");
  say((f.targets.depth && (((f.kp_hot.depth_control & 6) == 6) || DmcStencilWrites(f.kp_hot.depth_control, f.kp_hot.stencil_ref_mask, true))) !=
          g_short.depth_writes, "whether the depth target is written");
  say(g_short.base != DrawsWithBaseVertex(vs, f.host_vs, way.fw) || (g_short.base && sc.tessellation[3] != 0), "the base vertex");
  say((sc.tessellation[0] | sc.tessellation[1] | sc.tessellation[2]) != 0 || g_draw_sc_track.AnyLeft(), "shared words of another kind of draw");
  say(sc.memexport_address != g_bound.memexport_address || !g_bound.memexport, "the export buffer");
  say(sc.resolution_scale != f.targets.scale.Factor(), "the targets' scale");
  // (the render state's number, as FastDrawLocked makes it)
  u32 rs[20];
  FastRenderState(dev, sc.booleans, rs, true, Ft(way.ft, kFtClipDisable));
  say(std::memcmp(rs, f.rs, sizeof(rs)) != 0, "the render state's words");
  u32 masked[8] = {};
  if (Fw(way.fw, kFwBoolSpec))
    for (const ShaderRecord *r : {static_cast<const ShaderRecord *>(vs), static_cast<const ShaderRecord *>(ps)})
      if (const u32 *const m = r ? BoolSpecMaskAny(r) : nullptr)
        for (u32 w = 0; w < 8; ++w)
          masked[w] |= f.rs[10 + w] & m[w];
  say(std::memcmp(masked, f.rs_masked_bools, sizeof(masked)) != 0, "the bools the shaders are made for");
  u32 sig[8];
  RenderStateSig(f.targets, sig);
  say(std::memcmp(sig, f.rs_sig, sizeof(sig)) != 0, "the targets' part of the render state");
  // What is bound.
  say(g_bound.generation != State().list_generation || g_bound.framebuffer != f.bound_framebuffer || g_bound.pipeline != f.pipeline || !g_bound.layout ||
          g_bound.viewport_serial != f.vp_serial || !g_bound.viewport_set || std::memcmp(&g_bound.viewport, &f.viewport.viewport, 24) != 0 ||
          std::memcmp(&g_bound.scissor, &f.viewport.scissor, 16) != 0 || !g_bound.pushed_ubos || !g_bound.shared_words_set ||
          (Ft(way.ft, kFtSampleMask) && g_bound.sample_mask != 0xFFFFu),
      "what is bound");
  {
    const u32 scale = g_bound.depth_bias_scale, offset = g_bound.depth_bias_offset;
    const bool set = g_bound.depth_bias_set;
    SetDrawDepthBias(State().command_list, dev, f.targets.scale.Factor(), call.primitive);
    say(set != g_bound.depth_bias_set || scale != g_bound.depth_bias_scale || offset != g_bound.depth_bias_offset, "the depth bias");
  }
  float rgba[4];
  say(f.blend_used && DrawBlendConstant(dev, *f.kp, rgba) &&
          (!g_bound.blend_constant_set || std::memcmp(rgba, g_bound.blend_constant, sizeof(rgba)) != 0),
      "the blend constant");
  if (AnyPendingExports()) {
    FetchStorage storage;
    FetchesOfDevice(dev, mask, storage.f);
    // (banjo_renut_exports_told: a stream that is declared and read by nothing is not asked for: ExportsToldVerify.)
    const bool told = g_exports_told.on && !DrawSummaryOf(*vs).bound_fetches;
    bool stream = false;
    for (u32 left = told ? f.declaration->layout.used_mask : 0u; left; left &= left - 1) {
      const u32 fetch_index = d3d::kFirstVertexFetchIndex + d3d::StreamFetchIndex(u32(std::countr_zero(left)));
      stream |= PendingExportSlots(device.VertexFetchWord(fetch_index, 0) & ~3u, device.VertexFetchWord(fetch_index, 1) & 0x3FFFFFCu) != 0;
    }
    say(stream || FastExportReads(device, call, *vs, *f.declaration, storage.f, mask, !told, true, call.indexed, true), "a read of a pending export");
  }
  // The spec answers and the key, made whole.
  SpecKeep *const sk = g_spec_cur;
  const SpecAsk ask{vs->entry, ps ? ps->entry : nullptr, Video::TextureSlotDimsEpochLocked(), &f.targets, u32(dev.m_ValuesPacket.ColorMask) & 0xFFFFu,
                    std::min<u32>(f.targets.color_count, 4u), AbOfKept(), DrawSummaryOf(*vs).bound_fetches, false};
  say(f.spec_held_keep != sk || !SpecKeepHolds(*sk, ask), "the spec answers' inputs");
  say(!FdlVerifySpec(*sk, ask, sc, *vs, ps, DrawFloatConstants(device_state, &replay, false), false), "the spec answers");
  FdlVerifyPipeline(f, FastKeyAsk{device, vs, ps, f.declaration, f.targets, sc, sk->fetch, sk->words, *sk, f.host_vs, ps ? f.host_ps : nullptr,
                                  call.primitive, false, (f.key_misc >> 9) & 7u, sk->plain, sk->clip, f.key_misc, f.prebuild_epoch});
  say(f.kp == &f.key, "the pipeline");  // (FdlVerifyPipeline took the one it made)
  // The textures last: a difference is put right in the block.
  {
    u32 before[4][32];
    std::memcpy(before[0], sc.texture_indices, sizeof(before[0]) * 3);
    std::memcpy(before[3], sc.sampler_indices, sizeof(before[3]));
    FetchStorage storage;
    FetchesOfDevice(dev, mask, storage.f);
    const bool named = NamedFillLast(f);
    const u32 in_block = g_draw_sc_track.texture_slots;
    FdlVerifyTextures(device, f.targets, sc, mask, storage.f, vs->hash, false);
    const bool differs =
        std::memcmp(before[0], sc.texture_indices, sizeof(before[0]) * 3) != 0 || std::memcmp(before[3], sc.sampler_indices, sizeof(before[3])) != 0;
    say(differs, "the texture words");
    if (named && !differs) {  // (that fill went into a block of its own: the one by names stays the last, else no short draw behind this one would find one)
      f.named_fill = g_texture_fills;
      g_draw_sc_track.texture_slots = in_block;
    }
  }
  ++g_short.checked;
  g_short.differ += what != nullptr;
  if (what)
    g_short.seq = 0;
  VerifyNote(kVfShort, what, vs, ps);
}
// banjo_deko3d_command_stage_verify: a draw that brings its streams is recorded without the stage's hash, so it goes behind the draw.
[[gnu::cold, gnu::noinline]] void ShortHashedLocked() {
  if (!banjo::renut_gpu::record::StageVerify())
    return;
  banjo::renut_gpu::record::VerifySharedBehind();
  ++g_short.hashed;
}
bool ShortStageCheckedLocked(const u8 *device_state, const DrawCall &call, const ReplayConstants &replay, ReplayWay way);  // (render/draw.cpp)
// ... the draws of a replay under it: three of four the short way where they may, the others the general way, whose own checks look at
// what the short ones left.
[[gnu::cold, gnu::noinline]] bool ShortCheckedLocked(const u8 *device_state, const DrawCall &call, const ReplayConstants &replay, const ReplayWay &way) {
  if (!Fw(way.fw, kFwVerify))
    return ShortStageCheckedLocked(device_state, call, replay, way);
  static u32 turn = 0;
  if (steady::Follows(g_short.seq, g_chain_hint.seq) && g_short.seq == g_fast_single.seq && (++turn & 3u) != 0) {
    const MadeGeometry *made = nullptr;
    if (const int drawn = ShortDrawLocked(device_state, call, replay, way, made)) {
      if (drawn > 0) {
        ShortHashedLocked();
        ShortVerifyLocked(device_state, call, replay, way);
      }
      return drawn > 0;
    }
  }
  g_short.seq = 0;
  // (Behind the view's question, which DrawReplayedLocked has asked. DrawStateLocked asked it again and took the numbers of the draws left out off
  // this one's twice: from the first draw left out on no short draw followed another, and the verify looked at none.)
  if (!DrawBehindEntryLocked(device_state, call, &replay, EntrySwitches()))
    return false;
  g_short_device = device_state;
  ShortMakeLocked(way);
  return true;
}
}  // namespace

// Once a frame (SteadyFoldLocked): the short draws' counts to the counters that FastDrawLocked keeps.
static void ShortFoldLocked() {
  ShortState &m = g_short;
  ShortTotals &t = g_short_totals;
  t.begun += std::exchange(m.begun, 0u);
  for (u32 i = 0; i < std::size(m.refused); ++i)
    t.refused[i] += std::exchange(m.refused[i], 0u);
  for (u32 i = 0; i < kShWhyCount; ++i)
    t.left[i] += std::exchange(m.left[i], 0u);
  t.checked += std::exchange(m.checked, 0u);
  t.differ += std::exchange(m.differ, 0u);
  t.hashed += std::exchange(m.hashed, 0u);
  t.said_targets += std::exchange(m.said_targets, 0u);
  t.said_bools += std::exchange(m.said_bools, 0u);
  t.states_taken += std::exchange(m.states_taken, 0u);
  t.states_same += std::exchange(m.states_same, 0u);
  for (u32 i = 0; i < std::size(m.state_words); ++i)
    t.state_words[i] += std::exchange(m.state_words[i], 0u);
  for (u32 i = 0; i < std::size(m.replays); ++i)
    t.replays[i] += std::exchange(m.replays[i], 0u);
  const uint64_t n = std::exchange(m.draws, 0u);
  const uint64_t shaders = std::exchange(m.shaders, 0u), fills = std::exchange(m.fills, 0u), asked = std::exchange(m.asked, 0u),
                 made = std::exchange(m.made_answers, 0u), looked = std::exchange(m.looked, 0u), second = std::exchange(m.second, 0u),
                 base_less = std::exchange(m.base_less, 0u), fetches = std::exchange(m.fetches, 0u), sampled = std::exchange(m.float_sampled, 0u),
                 viewed = std::exchange(m.words_viewed, 0u);
  if (!n)
    return;
  t.draws += n, t.shaders += shaders, t.fills += fills, t.asked += asked, t.made_answers += made, t.looked += looked, t.second += second;
  t.base_less += base_less, t.fetches += fetches;
  const auto rest = [n](uint64_t seldom) { return n - std::min(n, seldom); };
  g_fast_draws += n;
  g_sasrt_order_draws += n;
  g_kept_unhanded += n;
  g_clip_kept += n;
  g_whole_draws += n;
  g_base_draws += rest(base_less);
  g_fetch_none_kept += rest(fetches);
  g_spec_held += rest(asked);
  g_spec_kept += rest(asked);
  g_spec_by_words += asked - std::min(asked, made);
  g_key_spec_kept += rest(looked);
  g_fast_pipeline_hits += looked - std::min(looked, second);
  g_fast_parts.shaders_new += shaders;
  g_shared_pushes += n;
  g_fast_single.steady_none += u32(n);
  if (!banjo::renut_gpu::Latch().counts) {
    banjo::renut_gpu::g_ab_draws += n;
    return;
  }
  const auto add = [](std::atomic<uint64_t> &to, uint64_t more) { to.store(to.load(std::memory_order_relaxed) + more, std::memory_order_relaxed); };
  add(banjo::renut_gpu::g_shared_uploaded, n);
  banjo::renut_gpu::g_ab_draws += n;
  add(banjo::renut_gpu::g_depth_float_sampled, sampled);
  add(banjo::renut_gpu::g_words_viewed, viewed);
  banjo::renut_gpu::CountPushedConstants(n, 2);
  sasrt::gpu_round::Count(sasrt::gpu_round::kRt3DepthBiasFields, n);
}
// (Always a line, with what shut the form and what refused its draws: a verify run in which every draw was refused had none, and read like a
// clean one.)
std::string ShortReport() {
  const ShortTotals t = std::exchange(g_short_totals, ShortTotals{});
  static constexpr const char *kLeft[] = {"the view's or the state's words", "the bools' field", "the resolve's field", "a rare field",
                                          "several of these fields", "points, patches or the game's own memory", "a pass that may cover its target",
                                          "the targets' words", "the shaders", "a shader that skins once", "no declaration",
                                          "a texture slot without an object", "alpha to coverage", "ranges", "what is bound", "an epoch",
                                          "a pending export", "a depth target that the state's words may drop", "the viewport"};
  static_assert(std::size(kLeft) == kShWhyCount);
  std::string out = fmt::format("; short draws (banjo_renut_short_draw, A/B 4160): {}, of them {} with other shaders, {} filled textures, {} asked for spec "
                                "answers ({} made), {} for a pipeline ({} by the longer look), {} without the base vertex, {} with fetch data; begun behind {} "
                                "long draws; given up:",
                                t.draws, t.shaders, t.fills, t.asked, t.made_answers, t.looked, t.second, t.base_less, t.fetches, t.begun);
  for (u32 i = 0; i < kShWhyCount; ++i)
    if (t.left[i])
      out += fmt::format(" {} {}", t.left[i], kLeft[i]);
  if (t.states_taken) {
    static constexpr const char *kWords[] = {"the blend", "the colour mask", "the depth test", "the stencil's", "the cull mode", "alpha to coverage or the clip",
                                             "the alpha test", "its reference"};
    static_assert(std::size(kWords) == std::size(t.state_words));
    out += fmt::format("; with words of the state set (banjo_renut_short_state, A/B 4163): {}, by what is another:", t.states_taken);
    for (u32 i = 0; i < std::size(kWords); ++i)
      out += fmt::format(" {} {}", t.state_words[i], kWords[i]);
    out += fmt::format(", {} nothing of these", t.states_same);
  }
  out += "; not begun:";
  for (u32 i = 0; i < std::size(kShortRefused); ++i)
    if (t.refused[i])
      out += fmt::format(" {} {}", t.refused[i], kShortRefused[i]);
  if (t.said_targets | t.said_bools)
    out += fmt::format("; said behind draws of the whole way: {} times the targets' words, {} the bools", t.said_targets, t.said_bools);
  out += fmt::format("; replays: {} open", t.replays[kShutNone]);
  for (u32 i = kShutNone + 1; i < kShutCount; ++i)
    if (t.replays[i])
      out += fmt::format(", {} shut: {}", t.replays[i], kShortShut[i]);
  if (t.checked || REXCVAR_GET(banjo_renut_fast_draw_verify))
    out += fmt::format("; verify: {} looked at, {} DIFFER", t.checked, t.differ);
  if (banjo::renut_gpu::record::StageVerify())
    out += fmt::format("; the stage's hash behind {} of them", t.hashed);
  return out;
}
