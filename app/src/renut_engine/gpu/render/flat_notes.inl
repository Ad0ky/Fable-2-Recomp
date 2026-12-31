// Ports 2281 to 2283 (renut_lsfg_keep_2d; the user, 2026-12-30: "make lfsg not effect 2D UI elements or movies"): what render/flat_frame.cpp is told of
// draws, clears and resolves, and only while flat_frame::g_look asks (frames are being generated). Included by draw.cpp, behind view_cull.inl.

// Whether the w of a draw's positions is another at each vertex, by the vertex shader's own position program and its constants of the moment. false
// through 'known' where the program is not of the kind that can be read.
[[gnu::noinline]] static bool FlatWVaries(const u8 *device_state, const ReplayConstants *replay, const ShaderRecord &vs, bool &known) {
  const position_program::Program *const p = vs.view_program;
  known = !vs.export_only && p && *p;
  if (!known)
    return true;
  const FloatConstants constants = DrawFloatConstants(device_state, replay, false);
  const auto constant = [&](u32 r) {
    float v[4];
    const u8 *const at = constants.Register(r);
    for (u32 i = 0; i < 4; ++i) {
      const u32 word = __builtin_bswap32(view_cull::Raw(at, i * 4));
      std::memcpy(&v[i], &word, 4);
    }
    return view_box::V4{v[0], v[1], v[2], v[3]};
  };
  // (A part of w below this share of all that is added up in it is a rounding. Written so that a not-a-number varies.)
  constexpr float kRounding = 2e-7f;
  if (p->rows) {
    const view_box::V4 w = view_box::Row(constants.Register(p->row[2]), p->bytes);
    const float most = std::max({std::fabs(w[0]), std::fabs(w[1]), std::fabs(w[2])});
    return !(most <= kRounding * std::fabs(w[3]));
  }
  if (p->Put()) {
    known = false;
    return true;
  }
  view_box::detail::Value out[1];
  const view_box::Box box{{0.0f, 0.0f, 0.0f}, {1.0f, 1.0f, 1.0f}};
  (void)view_box::SidesPast(*p, box, constant, [](u32) { return false; }, nullptr, out);  // (none by a bool is kept: ViewProgramOf)
  const view_box::V4 w = out[0].lane[p->w & 3];
  const float size = out[0].size[p->w & 3];
  const float most = std::max({std::fabs(w[0]), std::fabs(w[1]), std::fabs(w[2])});
  return !(most <= kRounding * size);
}
// The passes that were recorded before the draw at hand left targets and a pipeline of their own.
[[gnu::cold, gnu::noinline]] static void FlatPassedLocked() { StripsPassedLocked(); }

// The 2D's alpha factors (plume_deko3d_cover.h) from here on in this list, or no more.
static void FlatCoverLocked(HostSurface *target, bool on, bool clear) {
#if defined(PLUME_DEKO3D)
  VideoState &s = State();
  if (!clear && g_bound.cover == u8(on)) [[likely]]
    return;
  if (clear) {
    Targets t;
    t.colors[t.color_count++] = target;
    t.width = target->width, t.height = target->height, t.scale = target->scale;
    if (!BindTargets(t))
      return;
  }
  banjo::renut_gpu::record::CoverIs(s.command_list, on ? plume::Deko3DCover::kGame : plume::Deko3DCover::kOff, clear);
  g_bound.cover = on;
  if (clear)
    FlatPassedLocked();
#else
  (void)target, (void)on, (void)clear;
#endif
}

// Before a draw, while flat_frame::g_look is not 0.
[[gnu::cold, gnu::noinline]] static void FlatNoteLocked(const u8 *device_state, const DrawCall &call, const ReplayConstants *replay) {
  const GuestDevice device(device_state);
  if (!device.valid())
    return;
  SplitWhenLongLocked();  // (the draw asks for it behind this: a list that ends there would take the mode with it)
  if (!Video::EnsureCommandListLocked())
    return;
  SyncBound(State());
  if ((flat_frame::g_look & flat_frame::kLookStrips) && g_smaa_strips.target)
    SmaaAfterStripsLocked(device_state);
  if (!(flat_frame::g_look & (flat_frame::kLookDraws | flat_frame::kLookCover)))
    return;
  const d3d::Device &dev = device.dev();
  const u32 colour_va = device.U32(d3d::kDeviceOffsetRenderTargets);
  const u32 mask = u32(dev.m_ValuesPacket.ColorMask) & 15u;
  const u32 ps_va = device.U32(d3d::kDeviceOffsetPixelShader);
  if (!colour_va || !mask || !ps_va)
    return flat_frame::PassedOverLocked(!colour_va ? "(no target)" : !mask ? "(no colour written)" : "(no pixel shader)");
  const bool colour = (mask & 7u) != 0;
  if (!colour && !flat_frame::CoverBegan())
    return flat_frame::PassedOverLocked("(alpha only)");
  HostSurface *const target = GetHostSurfaceLocked(colour_va);
  if (!target || target->depth || !target->width || !target->height)
    return flat_frame::PassedOverLocked("(no host target)");
  flat_frame::Draw draw;
  draw.target = target;
  const u32 depth_control = u32(dev.m_ControlPacket.DepthControl);
  // The depth test, on, and with another function than ALWAYS (bits 4 to 6).
  draw.look.depth_test = (depth_control & 2u) && ((depth_control >> 4) & 7u) != 7u && device.U32(d3d::kDeviceOffsetDepthStencil) != 0;
  if (colour && draw.look.depth_test && !flat_frame::CoverBegan() && flat_frame::SceneGoesOnLocked(*target)) [[likely]]
    return;
  const ShaderRecord *const vs = FindShaderLocked(device.U32(d3d::kDeviceOffsetVertexShader), RecordKind::VertexShader);
  const ShaderRecord *const ps = FindShaderLocked(ps_va, RecordKind::PixelShader);
  if (!vs || !ps)
    return flat_frame::PassedOverLocked(!vs ? "(vertex shader not known)" : "(pixel shader not known)");
  draw.colour = colour;
  const u32 blend = u32(dev.m_ControlPacket.BlendControl0);
  draw.blend = flat_cover::BlendOf(blend, mask);
  draw.look.screen_space = view_cull::ScreenSpace(dev);
  if (!draw.look.screen_space) {
    const float w = std::fabs(float(dev.m_ValuesPacket.VportXScale)) * 2.0f, h = std::fabs(float(dev.m_ValuesPacket.VportYScale)) * 2.0f;
    draw.own_view = flat_picture::OwnView(w, h, target->width, target->height);
    if (flat_frame::g_look & flat_frame::kLookDraws)
      draw.look.w_varies = FlatWVaries(device_state, replay, *vs, draw.look.known);
  } else {
    draw.look.known = true;
  }
  // The pictures it reads that the game drew.
  constexpr u32 kPlain = 0x00010001u;  // ONE, ZERO, ADD, twice: nothing is blended
  for (u32 slots = DrawSummaryOf(*ps).texture_fetches; slots; slots &= slots - 1) {
    const u32 slot = u32(__builtin_ctz(slots));
    if (slot >= d3d::kTextureFetchSlots)
      break;
    const u32 texture_va = device.U32(d3d::kDeviceOffsetTextures + slot * 4);
    const uint64_t page = flat_frame::PageOf(texture_va);
    if (!page)
      continue;
    const flat_picture::Note *const note = flat_frame::TextureLocked(page);
    const HostTexture *const texture = FindHostTextureLocked(texture_va);
    if (!note && !(texture && texture->gpu_written))
      continue;
    const u32 w = texture ? texture->width : target->width, h = texture ? texture->height : target->height;
    const bool covers = flat_picture::CoversLikeAPass(w, h, target->width, target->height, call.count);
    const bool copy = covers && ps->copies_fetch == int8_t(slot) && blend == kPlain && (mask & 7u) == 7u && !draw.own_view;
    if (note && note->cover && flat_frame::OfThisFrame(*note) && !copy)
      draw.samples_cover = true;
    if (!covers)
      continue;
    const bool scene = !note || flat_picture::HasScene(*note);
    if (!draw.look.pass || (scene && !draw.look.pass_scene))
      draw.under = note, draw.copy = copy;
    draw.look.pass = true;
    draw.look.pass_scene |= scene;
  }
  if (half_layers::g_scene && !(draw.look.known && draw.look.w_varies))
    half_layers::EndLocked();  // (the layers that wait are the scene's)
  const flat_frame::Act act = flat_frame::DrawLocked(draw);
  if (act.passed)
    FlatPassedLocked();
  FlatCoverLocked(target, act.on, act.clear);
}

// Before a resolve. (ResolveTargetsLocked's words.)
[[gnu::cold, gnu::noinline]] static void FlatResolveLocked(const u32 *targets, u32 flags, const ClearRect *source_rect, u32 dest_texture_va,
                                                           const d3d::TextureFetchConstant *dest_format, i32 dest_x, i32 dest_y, u32 dest_level,
                                                           u32 dest_slice) {
  if (!targets)
    return;
  const u32 source_va = (flags & 7u) < 4u ? targets[flags & 7u] : 0;
  HostSurface *const from = source_va ? GetHostSurfaceLocked(source_va) : nullptr;
  if (from && !from->depth && !dest_level && !dest_slice) {
    if (const uint64_t page = flat_frame::PageOf(dest_texture_va, dest_format)) {
      const HostTexture *const dest = FindHostTextureLocked(dest_texture_va);
      const i32 w = i32(std::min(from->width, dest ? dest->width : from->width)), h = i32(std::min(from->height, dest ? dest->height : from->height));
      const ClearRect r = source_rect ? *source_rect : ClearRect{0, 0, w, h};
      const bool whole = r.x2 - r.x1 >= w && r.y2 - r.y1 >= h && dest_x == 0 && dest_y == 0;
      const bool list = Video::EnsureCommandListLocked();
      if (list)
        SyncBound(State());
      if (flat_frame::ResolvedLocked(from, page, whole, list && !r.x1 && !r.y1))
        FlatPassedLocked();
    }
  }
  if (flags & 0x300u)
    flat_frame::ClearedLocked((flags & 0x100u) && from && !from->depth ? from : nullptr, true, (flags & 0x200u) != 0);
}
