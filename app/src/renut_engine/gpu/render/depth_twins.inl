// banjo-nx (2026-12-30, banjo_gpu3_depth_twins / A/B 4342, banjo_gpu3_depth_order / 4343; part of render/draw.cpp, as view_cull.inl is): a draw without a
// pixel shader takes other indices than the game's, by which the GPU runs its vertex shader less often: one vertex for all that give the same position,
// and the triangles in an order that suits the GPU's batches. depth_twin.h says why every pixel of the depth buffer is the same.
//
// - Lists are of a box's draw (view_cull.inl): its name says the shader, the buffers, the first index, the count and the base vertex. When a box is
//   made behind a draw that wrote depth alone, a thread of its own reads the mesh's memory once more and makes the list (Ask, Run).
// - The recording thread that finds the box puts its number and version into the draw's op (recorded_view_rule.h Twin). The replay takes the
//   list in EmitFastDraw, where the draw's index buffer is bound: from whole copies alone, whose vertices have the game's numbers.
// - It holds as long as nobody writes to the mesh: its pages are asked once an interval (as the copies' are). Written: the box is made anew.
// - Never: with a pixel shader, a stencil, another test than less or greater (with or without equal), colour targets, a query that counts, an export near the memory, or
//   a vertex shader that keeps something for the draws behind it (AskTwin).
REXCVAR_DEFINE_BOOL(banjo_gpu3_depth_twins, true, "Banjo/Enhancements",
                    "Renut's renderer (banjo-nx, 2026-12-30), with renut_view_cull and banjo_renut_view_cull_recorded: a draw without a pixel shader takes one "
                    "vertex for all that give the same position (a house's corner is there three times and more), so that the GPU runs its vertex shader "
                    "less often. The same triangles, the same depths. The lists are made once a mesh by a thread of their own. In-run A/B 4342. false: the "
                    "game's indices, as before. Its check (banjo_gpu3_depth_twins_verify) compared 120,961 lists on banjo-nx's console, and none was another")
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);
REXCVAR_DEFINE_BOOL(banjo_gpu3_depth_order, false, "Banjo/Enhancements",  // the base: off, see the text
                    "banjo_gpu3_depth_twins: and the triangles in an order that suits the GPU's batches of 32 vertices, only where depth is written and "
                    "the nearest (or the farthest) stays, which comes out the same in any order. In-run A/B 4343 (off: the same vertices alone). false: in the game's order. "
                    "Off in the base: 0.12 ms of the GPU for 0.31 ms of the main thread in Nuts & Bolts")
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);
REXCVAR_DEFINE_INT32(banjo_gpu3_depth_twins_mb, 6, "Banjo/Enhancements", "banjo_gpu3_depth_twins: the memory for the lists, in MB, taken one at a time as they are made")
    .range(1, 32)
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);
REXCVAR_DEFINE_BOOL(banjo_gpu3_depth_twins_verify, false, "Banjo/Diagnostics",
                    "banjo_gpu3_depth_twins: one draw in eight that takes a list reads the mesh again and compares the triangles by their vertices' positions; a list "
                    "that is another mesh is logged and counted (none is the answer wanted). Costs the main thread")
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);
namespace depth_twins {

constexpr u32 kBoxes = 1u << recorded_view::kBoxBits, kMostIndices = 65535, kBlocks = 32, kBlockBytes = 1u << 20;

// A box's list, what a draw reads of it: two a line. 'was' 0: none.
struct alignas(32) Twin {
  u32 version = 0;  // the box's
  u32 proven = 0;   // the interval its memory was last seen unwritten in (as GeometryAnswer's)
  u32 pages = 0, index_pages = 0;  // mesh_pages.h
  u32 first = 0;    // its first index in the block
  u32 key = 0;      // KeyOf
  uint16_t count = 0, was = 0, saved = 0;  // its indices, the game's, how many runs of the shader fewer
  u8 block = 0;
  u8 flags = 0;
};
static_assert(sizeof(Twin) == 32);
enum : u8 { kWide = 1, kBoth = 2 };  // 32 bit; the list in the game's order lies behind the other one (for A/B 4343)
struct Range {
  const u8 *at = nullptr;
  u32 bytes = 0;
};
struct Rest {
  depth_twin::Room::Piece piece;
  Range vertices, indices;
};
// What a list is made from, and what came of it.
struct Job {
  u32 slot = 0, version = 0, key = 0;
  uint64_t since = 0;
  Range vertices, indices;
  u32 count = 0, order = 0;  // the indices, the order of their bytes
  bool wide = false, may_order = false, both = false;
  // A declaration's vertices: 'count' from number 'lo' on, the first at vertices.at. Or those of copies: 'from' the buffer.
  HostVertexElement of[3];
  u32 key_bytes = 0;  // ... of a vertex as they lie (ElementsOfPosition: no byte between them)
  u32 of_count = 0, lo = 0, vertex_count = 0, stride = 0, vertex_order = 0;
  const u8 *from = nullptr;
  position_program::Copies copies;
  float scale[4] = {};
  u32 base_vertex = 0;
  depth_twin::Lists lists;
  depth_twin::Room::Piece piece;
  bool no_room = false;
  // banjo-nx (2026-12-30, range_cull.inl): whether it is to have a list of its own at all, and ranges: of that list if it gets one, else of the game's.
  bool wants_twin = false, wants_ranges = false;
  const position_program::Program *program = nullptr;  // (never freed)
  std::vector<index_ranges::Range> ranges;
  std::vector<u32> listed;  // for banjo_gpu7_index_ranges_verify: the list they are of
};
struct Shared {  // under the mutex; never freed (the thread has no end)
  std::mutex mutex;
  std::condition_variable wake;
  std::vector<Job> asked, made;
  depth_twin::Room room;
  u8 *cpu[kBlocks] = {};
};
struct State {
  std::unique_ptr<Twin[]> twins;
  std::unique_ptr<Rest[]> rest;
  Shared *shared = nullptr;
  std::unique_ptr<plume::RenderBuffer> blocks[kBlocks];
  u32 block_count = 0;
  bool full = false;  // a list found no room
  bool dead = false;  // no thread
  std::vector<Job> asked, made, waiting;  // this thread's: handed over once a frame; and those that wait for room
  std::vector<depth_twin::Room::Piece> given;
  std::vector<u32> lost;  // boxes whose memory was written
  std::unordered_map<u32, Job> kept;  // for the verify
  uint64_t frame = 0;
  u32 sweep = 0;
  // The log's.
  uint64_t taken = 0, indices = 0, saved = 0, not_held = 0, others = 0, near_export = 0, written = 0, made_count = 0, not_worth = 0, refused = 0, idle = 0, live = 0, live_bytes = 0,
           compared = 0, differ = 0, other_order = 0, wrong[depth_twin::kWrongKinds] = {}, runs_now = 0, runs_same = 0, runs_order = 0, triangles = 0;
};
State g_state;
u32 g_draw_twin = 0;  // the word of the draw that is being made, if it is a twin's (DrawTwinLocked)
const u8 *g_draw_device = nullptr;  // ... and its device's state, for the verify

inline u32 KeyOf(const ShaderRecord &vs, u32 index_address) {
  const u32 declaration = vs.shared_declaration ? vs.shared_declaration : vs.applied_binding | 0x80000000u;  // (view_cull.inl's DeclarationName without a declaration of the device's)
  uint64_t h = (vs.hash ^ index_address) * 0xFF51AFD7ED558CCDull;
  h = (h ^ h >> 32 ^ declaration) * 0xFF51AFD7ED558CCDull;
  return u32(h >> 32);
}

// The keys of a job's vertices: what each index's vertex is told apart by. False: the memory says something else by now.
struct Keys {
  std::vector<u32> indices;
  std::vector<u8> bytes;
  u32 lo = 0, stride = 0;
  const u8 *operator()(u32 index) const { return bytes.data() + size_t(index - lo) * stride; }
};
[[gnu::noinline]] bool KeysOf(const Job &j, Keys &k) {
  k.indices.resize(j.count);
  if (j.wide) {
    SwapEndian(j.order, j.indices.at, k.indices.data(), size_t(j.count) * 4);
    if (REXCVAR_GET(renut_index_24bit))
      MaskIndices24(k.indices.data(), k.indices.size());
  } else {
    const bool swap = j.order == 1 || j.order == 2;  // (as ReadIndices)
    for (u32 i = 0; i < j.count; ++i) {
      uint16_t v;
      std::memcpy(&v, j.indices.at + i * 2, 2);
      k.indices[i] = swap ? uint16_t(v >> 8 | v << 8) : v;
    }
  }
  u32 lo = ~0u, hi = 0;
  for (const u32 i : k.indices)
    lo = std::min(lo, i), hi = std::max(hi, i);
  if (hi == (j.wide ? 0xFFFFFFu : 0xFFFFu) || hi - lo > 65535)
    return false;
  if (j.from) {  // copies: the copy's first row, and the position
    k.stride = 16;
    k.lo = lo;
    k.bytes.assign(size_t(hi - lo + 1) * 16, 0);
    const u32 length = view_bones::PositionBytes(j.copies);
    for (const u32 i : k.indices) {
      u32 vertex = 0, row = 0;
      if (!view_bones::CopyOf(j.copies, j.scale, i + j.base_vertex, vertex, row))
        return false;
      const u8 *const at = j.from + (size_t(vertex) * j.copies.stride + j.copies.offset) * 4;
      if (at < j.vertices.at || at + length > j.vertices.at + j.vertices.bytes)
        return false;
      u8 *const key = &k.bytes[size_t(i - lo) * 16];
      std::memcpy(key, &row, 4);
      std::memcpy(key + 4, at, length);
    }
    return true;
  }
  if (lo < j.lo || hi - j.lo >= j.vertex_count)
    return false;
  k.stride = j.key_bytes;
  k.lo = j.lo;
  k.bytes.assign(size_t(j.vertex_count) * k.stride, 0);
  ConvertVertices(j.of, j.of_count, k.stride, j.vertices.at, j.stride, j.vertex_count, j.vertex_order, k.bytes.data());
  return true;
}
// banjo-nx (2026-12-30, range_cull.inl): the corners of a job's list as the rows take them, and the ranges of 'list' (view_cull.inl).
bool CornerOf(const Job &j, const Keys &keys, u32 index, float (&p)[3], u32 &row);
void MakeRanges(Job &j, const Keys &keys, const std::vector<u32> &list);
// The lists' thread. It reads memory that the game may be writing: what it makes then is dropped, since the pages say so before the first draw with it.
void Run() {
  banjo::renut_gpu::OnBackgroundThreadStart("depth twins");
  Shared &s = *g_state.shared;
  std::vector<Job> batch;
  std::vector<uint16_t> narrow;
  std::vector<u32> game;
  Keys keys;
  for (;;) {
    {
      std::unique_lock lock(s.mutex);
      s.wake.wait(lock, [&] { return !s.asked.empty(); });
      batch.swap(s.asked);
    }
    for (Job &j : batch) {
      j.no_room = false;
      j.lists = {};
      const bool read = KeysOf(j, keys);
      if (j.wants_ranges)
        game = read ? keys.indices : std::vector<u32>();
      if (read && j.wants_twin)
        depth_twin::MakeLists(std::move(keys.indices), keys.stride, keys, j.may_order, j.lists);
      if (j.lists.Worth()) {
        const u32 size = j.wide ? 4 : 2, count = u32(j.lists.by_same.size()), bytes = count * size;
        u8 *to = nullptr;
        {
          std::lock_guard lock(s.mutex);
          j.piece = s.room.Take(bytes * (j.both ? 2 : 1));
          j.no_room = !j.piece;
          if (j.piece)
            to = s.cpu[j.piece.block] + j.piece.offset;
        }
        const auto put = [&](const std::vector<u32> &list) {
          if (j.wide) {
            std::memcpy(to, list.data(), bytes);
          } else {
            narrow.assign(list.begin(), list.end());
            std::memcpy(to, narrow.data(), bytes);
          }
          to += bytes;
        };
        if (to) {
          put(j.lists.by_order);
          if (j.both)
            put(j.lists.by_same);
#if defined(__aarch64__)
          asm volatile("dsb sy" ::: "memory");  // (in memory before the main thread hears of it)
#endif
        }
      }
      if (j.wants_ranges)
        MakeRanges(j, keys, j.piece ? j.lists.by_order : game);
      std::lock_guard lock(s.mutex);
      s.made.push_back(std::move(j));
    }
    batch.clear();
  }
}
// The box's list goes, if it has one, and its ranges.
void Drop(u32 slot) {
  State &s = g_state;
  range_cull::Drop(slot);
  if (!s.twins)
    return;
  if (Rest &r = s.rest[slot]; r.piece) {
    s.live_bytes -= r.piece.bytes;
    --s.live;
    s.given.push_back(r.piece);
    r = {};
  }
  s.twins[slot] = {};
}
void Ask(Job &&job) {
  State &s = g_state;
  if (!s.shared) {
    s.twins = std::make_unique<Twin[]>(kBoxes);
    s.rest = std::make_unique<Rest[]>(kBoxes);
    s.shared = new Shared;
    if (!banjo::renut_gpu::StartLongLivedThread(Run, 128 << 10, true)) {
      RGPU_WARN("[renut] banjo_gpu3_depth_twins: no thread for the lists: none are made");
      s.dead = true;
    }
  }
  if (s.dead)
    return;
  job.both = job.may_order && banjo::renut_gpu::AbListed(4343);
  s.asked.push_back(std::move(job));
}

// What the verify looks at apart (depth_twin.h Wrong), in the log's words.
constexpr const char *kWrongNames[depth_twin::kWrongKinds] = {
    "the mesh's memory cannot be read as it was then", "the draw has another number of indices", "an index that the game's list has not",
    "other triangles",  "another order, and the pipeline's key does not allow one", "... the draw's own copy of the key does not", "... the device's depth word does not"};
std::string WrongWords() {
  std::string to;
  for (u32 k = 0; k < depth_twin::kWrongKinds && g_state.differ; ++k)
    to += fmt::format("{}{}: {}", k ? "; " : ": ", kWrongNames[k], g_state.wrong[k]);
  return to;
}
[[gnu::cold, gnu::noinline]] void Verify(const Twin &t, u32 slot, u32 first) {
  State &s = g_state;
  const auto kept = s.kept.find(slot);
  if (kept == s.kept.end())
    return;
  const Job &j = kept->second;
  const FastState &f = Fast();
  // The depth word as the pipeline's key has it, as the draw's own copy of the key's fields has it, and as the game's device has it at this draw.
  const u32 depth[3] = {f.kp->depth_control, f.kp_hot.depth_control, u32(reinterpret_cast<const d3d::Device *>(g_draw_device)->m_ControlPacket.DepthControl)};
  const bool in_order = !j.may_order || first != t.first;
  depth_twin::Look look;
  Keys keys;
  if (!KeysOf(j, keys)) {
    look.wrong = depth_twin::kWrongMemory;
  } else {
    const u8 *const at = s.shared->cpu[t.block] + size_t(first) * (j.wide ? 4 : 2);
    std::vector<u32> made(t.count);
    for (u32 i = 0; i < t.count; ++i) {
      uint16_t narrow = 0;
      if (j.wide)
        std::memcpy(&made[i], at + i * 4, 4);
      else
        std::memcpy(&narrow, at + i * 2, 2), made[i] = narrow;
    }
    look = depth_twin::LookAt(keys.indices, std::move(made), keys.stride, keys, in_order, depth);
  }
  if (t.was != j.count)
    look.wrong |= depth_twin::kWrongCount;
  ++s.compared;
  s.other_order += look.other_order;
  if (!look.wrong)
    return;
  ++s.differ;
  bool say = false;  // (the first four of each kind)
  for (u32 k = 0; k < depth_twin::kWrongKinds; ++k)
    if (look.wrong >> k & 1)
      say |= ++s.wrong[k] <= 4;
  if (!say)
    return;
  std::string what;
  for (u32 k = 0; k < depth_twin::kWrongKinds; ++k)
    if (look.wrong >> k & 1)
      what += fmt::format("{}{}", what.empty() ? "" : "; ", kWrongNames[k]);
  const HostSurface *const target = f.targets.depth;
  RGPU_WARN("[renut] banjo_gpu3_depth_twins_verify: the list of box {} ({} indices, {} of the game's, {}, {} bytes a vertex) is not its mesh: {}. Depth word {:X} by the key, {:X} by the "
            "draw, {:X} by the device; {}, into {}x{}",
            slot, t.count, t.was, j.from ? "copies" : j.of_count > 1 ? "bones" : "a mesh", keys.stride, what, depth[0], depth[1], depth[2],
            in_order ? "in the game's order" : "in any order", target ? target->width : 0u, target ? target->height : 0u);
}
// Whether the list's memory is as it was: asked once an interval. Written: the box is to be made anew (view_cull.inl TwinsFrame).
[[gnu::noinline]] bool Prove(Twin &t, u32 slot) {
  State &s = g_state;
  const auto older = [&](u32 first, u32 last) { return PageSerialsOlder(first, last, t.proven); };
  const auto stand = [&](u32 pages) { return mesh_pages::Stand(pages, CardGroupBytes(), g_page_serial_super, t.proven, older); };
  if (!t.pages || !stand(t.pages) || (t.index_pages && !stand(t.index_pages))) {
    const Rest &r = s.rest[slot];
    const uint64_t since = geometry_quick::Interval(t.proven, g_flush_serial);
    if (!PagesClean(r.vertices.at, r.vertices.bytes, since) || !PagesClean(r.indices.at, r.indices.bytes, since)) {
      ++s.written;
      t.was = 0;
      s.lost.push_back(slot);
      return false;
    }
  }
  t.proven = u32(g_flush_serial);
  return true;
}
// The draw's index buffer, first index and count become its list's, if that is this draw's and holds.
[[gnu::noinline]] void Take(const ShaderRecord &vs, plume::RenderIndexBufferView &view, u32 &first, u32 &count) {
  State &s = g_state;
  const u32 slot = recorded_view::BoxOf(g_draw_twin);
  Twin &t = s.twins[slot];
  const DrawResources *const res = g_draw_resources;
  const bool wide = view.format == plume::RenderFormat::R32_UINT;
  if (!recorded_view::SameVersion(g_draw_twin, t.version) || t.was != count || !res || !res->ib_valid || wide != ((t.flags & kWide) != 0) ||
      t.key != KeyOf(vs, res->ib[1] + (first << (wide ? 2 : 1))) || native::g_occlusion_query_open) [[unlikely]] {
    ++s.others;
    return;
  }
  if (t.proven != u32(g_flush_serial) && !Prove(t, slot)) [[unlikely]]
    return;
  if (ExportsNear(geometry_quick::PiecesOfPages(t.pages) | (t.index_pages ? geometry_quick::PiecesOfPages(t.index_pages) : 0))) [[unlikely]] {
    ++s.near_export;
    return;
  }
  ++s.taken;
  s.indices += t.count;
  s.saved += t.saved;
  first = t.first + ((t.flags & kBoth) && banjo::renut_gpu::g_ab_off_plain == 4343 ? t.count : 0u);
  count = t.count;
  view.buffer = plume::RenderBufferReference(s.blocks[t.block].get(), 0);
  static const bool verify = REXCVAR_GET(banjo_gpu3_depth_twins_verify);
  if (verify && s.taken % 8 == 0) [[unlikely]]
    Verify(t, slot, first);
}

}  // namespace depth_twins
