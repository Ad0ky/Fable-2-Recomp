// banjo-nx (2026-12-30; part of render/draw.cpp, as view_cull.inl is): the tessellated water drawn without the patches that lie outside the
// view (banjo_gpu2_water_patches, A/B 4332). patch_cull.h has the rules and why no pixel can differ; here is what the draw at hand gives them.
//
// The shader reads its control points by address, by the patch's number (the first patch's plus the instance's). The patches to draw are copied
// one behind the other, as the game has them, into this frame's memory, the fetch slot names that copy, and the draw has as many instances:
// one draw as before, the same patches in the same order, at the level found from all of them (PrepareTessellation came before).
REXCVAR_DEFINE_BOOL(banjo_gpu2_water_patches, true, "Banjo/GPU",
                    "deko3d renderer: the game's tessellated water (vertex shader F09B139E) is drawn without the patches that lie wholly outside the "
                    "view: 96 % of its triangles in Showdown Town (0.78 ms of vertex work). The bound of the waves comes from the shader's own arithmetic. "
                    "The same pixels. In-run A/B 4332. false: all patches")
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);
REXCVAR_DEFINE_BOOL(banjo_gpu2_water_patches_verify, false, "Banjo/GPU",
                    "Test only, with banjo_gpu2_water_patches: the patches left out are drawn too, behind the others and on their own, and the GPU counts "
                    "the triangles of them left after clipping (none is the answer wanted; the 10 s line says of how many draws and patches). It has "
                    "a counter of its own: renut_view_cull_check may be on beside it. Costs what they cost")
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);
namespace water_patches {

inline bool On() {
  static constinit std::atomic<int8_t> slot{0};
  return ::rex::LatchedFlag(slot, [] { return REXCVAR_GET(banjo_gpu2_water_patches) && IsDeko3DSw(); }) && banjo::renut_gpu::g_ab_off_plain != 4332;
}
inline bool VerifyOn() {
  static constinit std::atomic<int8_t> slot{0};
  return ::rex::LatchedFlag(slot, [] { return bool(REXCVAR_GET(banjo_gpu2_water_patches_verify)); });
}

constexpr u32 kFewest = 32;     // patches: a smaller draw costs less than the look
constexpr u32 kMost = 0xFFFF;
enum Why : u32 { kForm, kFetchForm, kConstants, kTexture, kWritten, kScreen, kNearlyAll, kNoRoom, kWhyCount };
constexpr const char *kWhy[kWhyCount] = {"another form of draw", "control points of another form", "a literal among its constants",
                                         "a texture of another kind", "control points just written", "screen space", "nearly all in view", "no memory"};
struct Mesh {
  const u8 *data = nullptr;  // the first patch drawn
  u32 bytes = 0, count = 0, stride = 0, offsets[3] = {};
  u32 used = 0;              // the frame
  u32 tries = 0;             // how often its memory was found written
  bool made = false;
  uint64_t clean = 0;        // the flush interval its memory was last seen unwritten in
  patch_cull::Boxes boxes;
};
struct State {
  Mesh mesh[16];
  std::vector<uint16_t> kept;  // the numbers of the patches to draw, and with the verify the others behind them
  u32 count = 0, out = 0;      // how many of each
  const Mesh *of = nullptr;
  u32 index = 0, endian = 0;   // the fetch constant's
  uint64_t draws = 0, patches = 0, drawn = 0, none = 0, made = 0, why[kWhyCount] = {};
  // Of the last draw refused for its form, its control points or a texture: what it was.
  u32 form[4] = {}, texture[3] = {};
  uint64_t reported = 0;       // the frame of the last report
  uint64_t asked = 0;          // the check's draws since the start
};
State g_water;

inline bool Not(Why why) {
  ++g_water.why[why];
  return false;
}
// The host formats whose texels are 0 to 1 (0), or -1 to 1 (1); -1: any other.
inline int SignsOf(plume::RenderFormat format) {
  using F = plume::RenderFormat;
  switch (format) {
  case F::R8_UNORM: case F::R8G8_UNORM: case F::R8G8B8A8_UNORM: case F::R8G8B8A8_UNORM_SRGB: case F::B8G8R8A8_UNORM: case F::R16_UNORM: case F::R16G16_UNORM:
  case F::R16G16B16A16_UNORM: case F::R5G6B5_UNORM: case F::R5G5B5A1_UNORM: case F::R4G4B4A4_UNORM: case F::R10G10B10A2_UNORM: case F::BC1_UNORM: case F::BC1_UNORM_SRGB: case F::BC2_UNORM: case F::BC2_UNORM_SRGB:
  case F::BC3_UNORM: case F::BC3_UNORM_SRGB: case F::BC4_UNORM: case F::BC5_UNORM: return 0;
  case F::R8_SNORM: case F::R8G8_SNORM: case F::R8G8B8A8_SNORM: case F::R16_SNORM: case F::R16G16_SNORM: case F::R16G16B16A16_SNORM: case F::BC4_SNORM:
  case F::BC5_SNORM: return 1;
  default: return -1;
  }
}
// What the shader can get from the texture of slot 'r', component 'c': by the texture's own format and the words the shader itself has for it
// (BindingWords: the scale in bits 20-25 of its word, 2x - 1 in bits 13-15 of the sampler's). False: a texture this knows nothing of.
bool FetchedRange(const GuestDevice &device, const SharedConstants &sc, u32 r, u32 dim, u32 c, patch_cull::Range &range) {
  const u32 va = SlotTextureVa(device, r);
  const HostTexture *const t = va ? FindHostTextureLocked(va) : nullptr;
  // (Only one that is as the game's memory has it: nothing the GPU drew.)
  const u32 drawn = !t ? 1u : u32(t->render_target) << 1 | u32(t->resolves != 0) << 2 | u32(t->handed_from != nullptr) << 3 |
                                  u32(t->held_current) << 4 | u32(t->mua2_exp_offset != 0) << 5;
  const int signs = drawn ? -1 : SignsOf(t->host_format);
  const u32 word = sc.texture_indices[dim][r], sampler = sc.sampler_indices[r];
  const bool twice = c < 3 && ((sampler >> 13 >> c) & 1u);  // 2x - 1
  if (signs < 0 || (signs && twice)) {
    const u32 what[3] = {r, t ? u32(t->host_format) : 0u, drawn};
    std::copy(what, what + 3, g_water.texture);
    return false;
  }
  range = patch_cull::Fetched(signs || twice, int(i32(word << 6) >> 26));
  return true;
}
// The mesh's entry: its boxes made, of memory that is not written since. Null: none for now.
Mesh *MeshOf(const u8 *data, u32 bytes, u32 count, u32 stride, const u32 (&offsets)[3]) {
  State &s = g_water;
  const u32 frame = u32(TextureFrameLocked());
  Mesh *m = nullptr, *oldest = &s.mesh[0];
  for (Mesh &e : s.mesh) {
    if (e.data == data && e.count == count && e.stride == stride && std::equal(offsets, offsets + 3, e.offsets)) {
      m = &e;
      break;
    }
    if (frame - e.used > frame - oldest->used)
      oldest = &e;
  }
  if (!m) {
    m = oldest;
    m->data = data;
    m->bytes = bytes;
    m->count = count;
    m->stride = stride;
    std::memcpy(m->offsets, offsets, sizeof(m->offsets));
    m->tries = 0;
    m->made = false;
  }
  m->used = frame;
  if (m->made && PagesClean(data, bytes, m->clean)) [[likely]] {
    m->clean = g_flush_serial;
    return m;
  }
  if (m->made)
    ++m->tries;
  m->made = false;
  // (One that is written over and over: asked again every 64th frame, when it may have come to rest.)
  if (m->tries > 12 && (frame & 63))
    return nullptr;
  if (GuestReadablePrefix(data, bytes, false) != bytes || !PagesClean(data, bytes, g_flush_serial))
    return nullptr;
  patch_cull::MakeBoxes(m->boxes, data, count, stride, offsets);
  m->clean = g_flush_serial;
  m->made = true;
  ++s.made;
  return m;
}

// Whether the draw at hand is one of the water with patches outside the view: g_water then has the ones to draw. Its geometry is prepared, its
// textures' words and the places of its inputs are in 'sc'.
[[gnu::noinline]] bool ChooseLocked(const GuestDevice &device, const DrawCall &call, const ShaderRecord &vs, const FloatConstants &constants,
                                    bool screen_space, const SharedConstants &sc, u32 fetch_mask, u32 bound_entries, const Geometry &geometry,
                                    const u32 (&tessellation)[4]) {
  State &s = g_water;
  const u32 patches = geometry.instance_count;
  if (patches < kFewest)
    return false;
  const auto other_form = [&](Why why) {
    const u32 what[4] = {tessellation[0] | bound_entries << 8, fetch_mask, sc.bound_fetch[0][2], sc.bound_fetch[0][3]};
    std::copy(what, what + 4, s.form);
    return Not(why);
  };
  // A grid of triangles by its own index list; no control points of the caller's, no index list of the patches.
  if (tessellation[0] != 3 || !geometry.indexed || patches > kMost || call.up_vertices || call.up_indices || g_cp_fetch.src || bound_entries != 7u ||
      std::popcount(fetch_mask) != 1 || i32(tessellation[2]) < 0)
    return other_form(kForm);
  if (screen_space)
    return Not(kScreen);
  // Its three inputs: three floats each (57; x, y, z and a 1), of one stream, by the patch's number, the bytes of a word exchanged.
  constexpr u32 kThreeFloats = 57u | (0u | 1u << 3 | 2u << 6 | 5u << 9) << 10, kTypeBits = 0x3Fu | 0xFFFu << 10;
  const u32 index = sc.bound_fetch[0][0], stride = sc.bound_fetch[0][2] * 4;
  if (index < 64 || index > 95 || fetch_mask != 1u << (index - 64) || stride < 12 || stride > 256)
    return other_form(kFetchForm);
  const u32 w0 = device.VertexFetchWord(index, 0), w1 = device.VertexFetchWord(index, 1), size = w1 & 0x3FFFFFCu;
  u32 offsets[3], end = 0;
  for (u32 i = 0; i < 3; ++i) {
    const u32(&f)[4] = sc.bound_fetch[i];
    if (f[0] != index || f[2] * 4 != stride || (f[3] & kTypeBits) != kThreeFloats || ((f[3] >> 24) & 1u ? (f[3] >> 22) & 3u : w1 & 3u) != 2u ||
        f[1] * 4 + 12 > stride)
      return other_form(kFetchForm);
    offsets[i] = f[1] * 4;
    end = std::max(end, offsets[i] + 12);
  }
  const uint64_t first = uint64_t(tessellation[2]) * stride, bytes = uint64_t(patches) * stride;
  const u8 *const base = (w0 & ~3u) ? GuestPhysicalPtr<const u8>(w0 & ~3u) : nullptr;
  if (!base || first + bytes > std::min(size, kMaxFetchCopyBytes))
    return other_form(kFetchForm);
  // The constants as the draw's shader gets them.
  if (const ShaderCacheEntry *const e = vs.entry; e)
    for (u32 i = 0; i < e->literalCount; ++i)
      for (const u32 r : patch_cull::kRegisters)
        if (g_activeShaderLiterals[e->literalOffset + i].reg == r)
          return Not(kConstants);
  float value[std::size(patch_cull::kRegisters)][4];
  for (u32 k = 0; k < std::size(patch_cull::kRegisters); ++k)
    for (u32 i = 0; i < 4; ++i)
      value[k][i] = patch_cull::BigEndianFloat(constants.Register(patch_cull::kRegisters[k]) + i * 4);
  // The ranges of what it fetches.
  using namespace patch_cull;
  Waves waves;
  if (!FetchedRange(device, sc, kFetchSlot[kHeight], 1, 0, waves.height) || !FetchedRange(device, sc, kFetchSlot[kFlow], 0, 2, waves.flow_z) ||
      !FetchedRange(device, sc, kFetchSlot[kFlow], 0, 3, waves.flow_w) || !FetchedRange(device, sc, kFetchSlot[kShore], 0, 2, waves.shore) ||
      !FetchedRange(device, sc, kFetchSlot[kCurve], 0, 1, waves.curve))
    return Not(kTexture);
  waves.level = value[3][0];
  waves.height_scale = value[4][2];
  waves.curve_scale = value[4][0];
  // The control points: guest memory at rest, and none of an export that is still to be written there.
  u32 slot = 0;
  uint64_t offset = 0;
  if (FetchFromExportWindow(device, call, index, slot, offset))
    return Not(kWritten);
  Mesh *const m = MeshOf(base + first, u32(bytes), patches, stride, offsets);
  if (!m)
    return Not(kWritten);
  s.kept.resize(patches);
  const View view = ViewOf(value[0], value[1], value[2], Lift(waves), m->boxes);
  u32 n = Keep(view, m->boxes, s.kept.data());
  ++s.draws;
  s.patches += patches;
  if (n * 8 > patches * 7) {  // (the whole mesh has a copy that stays from frame to frame)
    s.drawn += patches;
    return Not(kNearlyAll);
  }
  if (!n) {  // none: the draw stays a draw, of one patch nobody sees
    s.kept[0] = 0;
    n = 1;
    ++s.none;
  }
  s.drawn += n;
  s.count = n;
  s.out = 0;
  if (VerifyOn()) [[unlikely]] {
    u32 at = 0;
    for (u32 p = 0; p < patches; ++p) {
      if (at < n && s.kept[at] == p)
        ++at;
      else
        s.kept[n + s.out++] = uint16_t(p);
    }
  }
  s.of = m;
  s.index = index;
  s.endian = w1 & 3u;
  return true;
}
// The chosen patches' control points into this frame's memory, and the words by which the shader finds them (as UploadVertexFetchData leaves them).
[[gnu::noinline]] UploadAllocation UploadLocked(SharedConstants &sc) {
  State &s = g_water;
  const u32 stride = s.of->stride, all = s.count + s.out;
  // (The shader reads four words at each input: the fourth of the last may lie behind the patch.)
  UploadAllocation alloc = Video::UploadsLocked().Allocate(all * stride + 16, 256);
  if (!alloc) {
    Not(kNoRoom);
    return alloc;
  }
  u8 *to = static_cast<u8 *>(alloc.cpu);
  const u8 *const from = s.of->data;
  for (u32 i = 0; i < all;) {  // (runs of neighbours at once)
    u32 n = 1;
    while (i + n < all && s.kept[i + n] == s.kept[i] + n)
      ++n;
    std::memcpy(to, from + size_t(s.kept[i]) * stride, size_t(n) * stride);
    to += size_t(n) * stride;
    i += n;
  }
  std::memset(to, 0, 16);
  const uint64_t at = alloc.ref.offset;
  sc.vertex_fetch_slots[s.index] = u32(at) | s.endian;
  alloc.ref.offset = 0;
  alloc.gpu_address = alloc.gpu_address ? alloc.gpu_address - at : 0;
  sc.vertex_fetch_data = alloc.gpu_address;
  sc.vertex_fetch_bytes = u32(std::min<uint64_t>(alloc.chunk_size, 0xFFFFFFF0ull));
  g_fetch_from_pool = false;
  g_fetch_record.count = 0;
  g_fetch_record.unusable = true;
  return alloc;
}
// The 10 s line.
std::string Report() {
  State &s = g_water;
  std::string why;
  for (u32 i = 0; i < kWhyCount; ++i)
    if (s.why[i])
      why += fmt::format("{} {} {}", why.empty() ? "; not taken:" : ",", s.why[i], kWhy[i]);
  if (s.why[kForm] || s.why[kFetchForm])
    why += fmt::format(" (kind and inputs {:X}, fetches {:08X}, words {}, type {:08X})", s.form[0], s.form[1], s.form[2], s.form[3]);
  if (s.why[kTexture])
    why += fmt::format(" (slot {}, format {}, {:X})", s.texture[0], s.texture[1], s.texture[2]);
  if (!s.draws && why.empty() && !(On() && VerifyOn()))
    return {};
  const uint64_t frame = TextureFrameLocked(), draws = s.draws;
  std::string out = fmt::format("water patches (banjo_gpu2_water_patches, A/B 4332): {} draws looked at in {} frames, {:.0f} patches each, {:.0f} of them "
                                "drawn; none in view {} times; boxes made {} times{}",
                                draws, frame - s.reported, draws ? double(s.patches) / draws : 0.0, draws ? double(s.drawn) / draws : 0.0, s.none, s.made, why);
#if defined(PLUME_DEKO3D)
  if (VerifyOn()) {
    plume::Deko3DCheckedCounts c;
    plume::Deko3DCheckedOwnDraws(c);
    if (!c.draws)
      out += fmt::format("; the GPU's check so far: 0 draws looked at, NOTHING IS COMPARED ({} drawn for it, {} without an answer)", s.asked, c.lost);
    else
      out += fmt::format("; the GPU's check so far: {} draws looked at of {}, {} patches left out and drawn for it, {} triangles left of them, in {} draws "
                         "(0 is right); of the patches in view {} triangles in {} draws{}; {} without an answer",
                         c.draws, s.asked, c.instances, c.triangles, c.wrong, c.otherTriangles, c.otherDraws,
                         c.otherTriangles ? "" : " (NONE: no water was ever in view, or the counter counts nothing)", c.lost);
  }
#endif
  s.reported = frame;
  s.draws = s.patches = s.drawn = s.none = s.made = 0;
  std::fill(std::begin(s.why), std::end(s.why), 0);
  return out;
}

}  // namespace water_patches
