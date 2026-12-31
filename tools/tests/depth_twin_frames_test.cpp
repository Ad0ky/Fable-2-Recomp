// banjo-nx (2026-12-30): the lists of render/depth_twins.inl over many frames, by the program's own code: Ask, the lists' thread (Run, KeysOf), TwinsFrame,
// Take, Prove, Drop, Verify, ElementsOfPosition and the vertices' conversion are cut out of the sources (depth_twin_frames_test.py), the rest of the game is
// the little that stands here. Every conversion runs on a stack that somebody else has used: r38_chk, the first run on the console whose verify looked at
// something, called half of the lists another mesh, since a key's last bytes were what lay there.
//   depth_twin_frames_test [both] [MESHES]    both: with the second list for A/B 4343; MESHES: a file of a game's own meshes instead of made up ones
#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <memory>
#include <mutex>
#include <new>
#include <span>
#include <string>
#include <thread>
#include <unordered_map>
#include <utility>
#include <vector>

#include "renut_engine/gpu/render/depth_twin.h"
#include "renut_engine/gpu/render/index_ranges.h"
#include "renut_engine/gpu/render/mesh_pages.h"
#include "renut_engine/gpu/render/recorded_view_rule.h"
#include "renut_engine/gpu/render/view_bones.h"

using u8 = uint8_t;
using u16 = uint16_t;
using u32 = uint32_t;

static uint64_t g_bad = 0;
#define CHECK(x, ...)                                         \
  do {                                                        \
    if (!(x) && g_bad++ < 12) {                               \
      std::printf("WRONG (line %d) %s: ", __LINE__, #x);      \
      std::printf(__VA_ARGS__);                               \
      std::printf("\n");                                      \
    }                                                         \
  } while (0)
static uint32_t g_random = 12345;
static uint32_t Below(uint32_t n) { return (g_random = g_random * 1664525u + 1013904223u) / 7u % n; }

namespace fmt {  // (what the log says is counted, not read)
template <class... A>
std::string format(const char *text, const A &...) { return text; }
}
static int g_warned = 0;
#define RGPU_WARN(...) ((void)fmt::format(__VA_ARGS__), ++g_warned)
#define RGPU_INFO(...) ((void)fmt::format(__VA_ARGS__))
#define REXCVAR_GET(name) key_##name
constexpr bool key_renut_index_24bit = true, key_banjo_gpu3_depth_twins_verify = true;
constexpr int key_renut_vertex_chunk_kb = 16;
static int key_banjo_gpu3_depth_twins_mb = 6;
static bool g_both = false;
static const std::thread::id g_main = std::this_thread::get_id();
static std::atomic<const u8 *> g_held{nullptr};  // the vertices that the lists' thread is busy with

namespace plume {
enum class RenderFormat { UNKNOWN, R16_UINT, R32_UINT, R32G32B32_FLOAT };
struct RenderBuffer {
  std::vector<u8> memory;
  void *map() { return memory.data(); }
  void setName(const char *) {}
};
enum class RenderBufferFlag { INDEX };
struct RenderBufferDesc {
  u32 bytes = 0;
  static RenderBufferDesc UploadBuffer(u32 bytes, RenderBufferFlag) { return {bytes}; }
};
struct RenderBufferReference {
  const RenderBuffer *ref = nullptr;
  uint64_t offset = 0;
  RenderBufferReference() = default;
  RenderBufferReference(const RenderBuffer *r, uint64_t o) : ref(r), offset(o) {}
};
struct RenderIndexBufferView {
  RenderBufferReference buffer;
  u32 size = 0;
  RenderFormat format = RenderFormat::R16_UINT;
};
struct RenderDevice {
  std::unique_ptr<RenderBuffer> createBuffer(RenderBufferDesc desc) {
    auto made = std::make_unique<RenderBuffer>();
    made->memory.assign(desc.bytes, 0xCD);
    return made;
  }
};
}  // namespace plume
namespace d3d {
struct Device {
  struct { u32 DepthControl = 0; } m_ControlPacket;
};
}  // namespace d3d

// The stack as somebody else leaves it, 48 KB of it, other numbers each time.
[[gnu::noinline]] static void UseTheStack() {
  static std::atomic<uint32_t> seed{77};
  volatile uint32_t left[12 * 1024];
  uint32_t h = seed.fetch_add(0x9E3779B9u);
  for (uint32_t i = 0; i < std::size(left); ++i)
    left[i] = h = h * 1664525u + 1013904223u;
}
namespace banjo::renut_gpu {
u32 g_ab_off_plain = 0;
bool AbListed(u32) { return g_both; }
bool VertexHalvesOnePassOn() { return true; }
bool StoreCardsVerifyOn() { return false; }
void OnBackgroundThreadStart(const char *) {}
bool StartLongLivedThread(void (*run)(), size_t, bool) {
  std::thread(run).detach();
  return true;
}
}  // namespace banjo::renut_gpu

namespace renut::gpu {
#include "cut_format.inc"  // vertex_format.h: ElementConversion
struct HostVertexElement {  // (as vertex_format.h's, what is asked here)
  u32 guest_offset = 0, host_offset = 0, host_size = 0;
  plume::RenderFormat host_format = plume::RenderFormat::R32G32B32_FLOAT;
  ElementConversion conversion = ElementConversion::Copy32;
  bool swap_halves = false;
  u32 word_and = ~0u, word_or = 0;
  u8 usage = 0, usage_index = 0;
  u32 location = 0;
};
void ExpandElement(const HostVertexElement &, const u8 *, u32, u8 *, u32, u32) {}
void ExpandElementAs(const HostVertexElement &, const u8 *, u32, u8 *, u32, u32, u32) {}
void VerifyHalvesOnePass(std::span<const HostVertexElement>, u32, const u8 *, u32, u32, u32, u8 *) {}
namespace converted {
#include "cut_convert.inc"  // vertex_format.cpp: ConvertVertices and what it calls; format.cpp: SwapEndian
}
void ConvertVertices(const HostVertexElement *elements, u32 n, u32 host_stride, const u8 *guest, u32 stride, u32 count, u32 endian, u8 *host) {
  UseTheStack();
  converted::ConvertVertices(elements, n, host_stride, guest, stride, count, endian, host);
  static std::atomic<uint32_t> turn{0};
  if (std::this_thread::get_id() != g_main && turn++ % 7 == 0) {  // (the lists' thread has read the mesh, and takes some frames with it)
    g_held = guest;
    std::this_thread::sleep_for(std::chrono::milliseconds(8));
    g_held = nullptr;
  }
}
using converted::SwapEndian;
void MaskIndices24(u32 *indices, size_t count) {
  for (size_t i = 0; i < count; ++i)
    indices[i] = indices[i] == ~0u ? ~0u : indices[i] & 0xFFFFFFu;
}

// The game's memory, its pages and when each was written last.
constexpr u32 kPage = 4096, kPages = 16384, kFirstPage = 64;
u8 *const g_memory = static_cast<u8 *>(::operator new(size_t(kPages) * kPage, std::align_val_t(kPage)));
u32 g_page_serial[kFirstPage + kPages + 256] = {}, g_page_serial_super[(kFirstPage + kPages) / 256 + 2] = {};
uint64_t g_flush_serial = 100;
u32 PhysicalOf(const u8 *at) { return u32(at - g_memory) + kFirstPage * kPage; }
const u8 *CardGroupBytes() {
  static const std::vector<u8> all((0x100000 >> 6) + 64, 1);
  return all.data();
}
bool PageSerialsOlder(u32 first, u32 last, u32 proven) {
  for (u32 p = first; p <= last; ++p)
    if (g_page_serial[p] >= proven)
      return false;
  return true;
}
bool PagesClean(const u8 *at, size_t bytes, uint64_t proven) {
  const u32 offset = PhysicalOf(at);
  return PageSerialsOlder(offset / kPage, u32((offset + bytes - 1) / kPage), u32(proven));
}
void Written(const u8 *at, size_t bytes) {
  const u32 offset = PhysicalOf(at);
  for (u32 p = offset / kPage; p <= (offset + bytes - 1) / kPage; ++p) {
    g_page_serial[p] = u32(g_flush_serial);
    g_page_serial_super[p >> 8] = u32(g_flush_serial);
  }
}
namespace geometry_quick {
uint64_t PiecesOfPages(u32) { return 1; }
#include "cut_interval.inc"  // geometry_quick.h: Interval
}
bool ExportsNear(uint64_t) { return false; }
namespace native { bool g_occlusion_query_open = false; }
struct DrawResources {
  bool ib_valid = true;
  u32 ib[3] = {};
};
const DrawResources *g_draw_resources = nullptr;
struct ShaderRecord {
  uint64_t hash = 0;
  u32 shared_declaration = 0, applied_binding = 0;
};
struct HostSurface { u32 width = 768, height = 768; };
struct FastState {
  struct Key { u32 depth_control = 0; } key;
  const Key *kp = &key;
  Key kp_hot;
  struct { const HostSurface *depth = nullptr; } targets;
} g_fast;
FastState &Fast() { return g_fast; }
struct { plume::RenderDevice *device = nullptr; } g_state;
auto &State() { return g_state; }
plume::RenderBufferDesc CpuFilled(plume::RenderBufferDesc d) { return d; }
u32 g_frame = 0;
u32 TextureFrameLocked() { return g_frame; }
namespace range_cull {  // (its own tests; here no draw has any)
struct Of { u32 count = 0; };
struct Table { Of Find(u32) const { return {}; } } g_table;
struct State { bool full = false; u32 sweep = 0; uint64_t idle = 0; const Table *table = &g_table; } g_state;
void Drop(u32) {}
void Keep(u32, const std::vector<index_ranges::Range> &, bool) {}
}  // namespace range_cull
constexpr bool key_banjo_gpu7_index_ranges_verify = false;
#include "cut_twins.inc"  // depth_twins.inl: the namespace depth_twins
void depth_twins::MakeRanges(Job &, const Keys &, const std::vector<u32> &) {}

struct VertexDeclarationRecord {
  struct { struct { std::vector<HostVertexElement> elements; } streams[1]; } layout;
};
struct StreamSource { u32 stride = 0, endian = 2; };
namespace view_cull {
struct Box {
  u32 used = 0, version = 0;
  u8 tries = 0, state = 0, twin = 0;
  int of = -1;  // the mesh it is of
};
struct State {
  static constexpr u32 kBoxes = depth_twins::kBoxes;
  std::unique_ptr<Box[]> boxes = std::make_unique<Box[]>(kBoxes);
  u32 slot = 0;
  const position_program::Program *program = nullptr;
} g_cull;
std::unordered_map<u32, depth_twins::Job> g_range_jobs;
#include "cut_view.inc"  // view_cull.inl: ElementsOfPosition, AddTwinBlock, TwinsFrame, ReportDepthTwins
struct { const VertexDeclarationRecord *declaration = nullptr; } g_f;
struct Asked { bool wide; u32 order, count, key; const u8 *vertices, *indices; u32 vertex_bytes, index_bytes; } g_asked;
bool AskTwin(const u8 *, int, const Box &box, depth_twins::Job &j) {  // (as the program's, of what a mesh here has)
  j.wants_twin = true;
  j.slot = g_cull.slot;
  j.version = box.version + 1;
  j.wide = g_asked.wide, j.order = g_asked.order, j.key = g_asked.key;
  j.since = g_flush_serial;
  j.vertices = {g_asked.vertices, g_asked.vertex_bytes};
  j.indices = {g_asked.indices, g_asked.index_bytes};
  j.count = g_asked.count;
  j.may_order = true;
  return true;
}
void AskOfMesh(const Box &box, const HostVertexElement *position, const StreamSource &src, u32 lo, u32 count) {
  const State &s = g_cull;
  const auto &f = g_f;
  const u8 *const device_state = nullptr;
  const int call = 0;
#include "cut_ask.inc"  // view_cull.inl: Make's last part, a mesh's list asked for
}
}  // namespace view_cull
}  // namespace renut::gpu
using namespace renut::gpu;

struct Mesh {
  enum Kind { kPlain, kBones, kCopies } kind = kPlain;
  bool wide = false;
  u32 order = 1, count = 0, lo = 0, vertices = 0, stride = 0;
  u8 *index_at = nullptr, *vertex_at = nullptr;
  VertexDeclarationRecord declaration;
  position_program::Program program;
  u32 copies = 1;
  float scale[4] = {};
  ShaderRecord vs;
  u32 slot = 0, address = 0;
  u32 depth = 0x700036;
  bool written = false;  // since its box was made
};
static std::vector<Mesh> g_meshes;
static size_t g_used = 0, g_used_far = 0;
static u8 *Room(size_t bytes, size_t align = 64) {
  g_used = (g_used + align - 1) / align * align;
  u8 *const at = g_memory + g_used;
  g_used += bytes;
  if (g_used + g_used_far > size_t(kPages) * kPage)
    std::printf("the test's memory is too small\n"), std::exit(2);
  return at;
}
static u8 *RoomFar(size_t bytes) {  // megabytes from the vertices: the two have pages of their own (mesh_pages.h)
  g_used_far += (bytes + 63) / 64 * 64;
  return g_memory + size_t(kPages) * kPage - g_used_far;
}
static void PutIndex(const Mesh &m, u32 i, u32 v) {
  if (m.wide) {
    v = __builtin_bswap32(v);
    std::memcpy(m.index_at + i * 4, &v, 4);
  } else {
    const uint16_t w = m.order ? __builtin_bswap16(uint16_t(v)) : uint16_t(v);
    std::memcpy(m.index_at + i * 2, &w, 2);
  }
}
static u32 IndexAt(const Mesh &m, u32 i) {
  if (m.wide) {
    u32 v;
    std::memcpy(&v, m.index_at + i * 4, 4);
    return __builtin_bswap32(v);
  }
  uint16_t w;
  std::memcpy(&w, m.index_at + i * 2, 2);
  return m.order ? __builtin_bswap16(w) : w;
}
// What an index's vertex is told apart by, straight from the game's memory: the bytes that its position is made of, and nothing else.
static std::vector<u8> Truth(const Mesh &m, u32 index) {
  std::vector<u8> to;
  if (m.kind == Mesh::kCopies) {
    const u32 vertex = index / m.copies, copy = index % m.copies;
    to.push_back(u8(copy));
    const u8 *const at = m.vertex_at + (size_t(vertex) * m.program.copies.stride + m.program.copies.offset) * 4;
    to.insert(to.end(), at, at + (m.program.copies.format == 57 ? 12 : 8));
    to.resize(16);
    return to;
  }
  for (const HostVertexElement &e : m.declaration.layout.streams[0].elements) {
    if (e.usage != 0 && !m.program.skin.influences)
      continue;
    if (e.usage > 2)
      continue;
    const u8 *const at = m.vertex_at + size_t(index - m.lo) * m.stride + e.guest_offset;
    to.insert(to.end(), at, at + e.host_size);
  }
  return to;
}
struct Told {  // a mesh's truth, kept until its memory is written
  std::map<u32, std::vector<u8>> of;
  const std::vector<u8> &operator()(const Mesh &m, u32 i) {
    auto &to = of[i];
    if (to.empty())
      to = Truth(m, i);
    return to;
  }
};
static std::vector<std::array<u32, 3>> Triangles(const Mesh &m, const std::vector<u32> &list, std::map<std::vector<u8>, u32> &names, Told &told) {
  std::vector<std::array<u32, 3>> to;
  for (size_t t = 0; t + 3 <= list.size(); t += 3) {
    std::array<u32, 3> three;
    for (int c = 0; c < 3; ++c)
      three[c] = names.emplace(told(m, list[t + c]), u32(names.size())).first->second;
    if (three[0] != three[1] && three[1] != three[2] && three[2] != three[0])
      to.push_back(three);
  }
  return to;
}
static std::vector<u32> GameList(const Mesh &m) {
  std::vector<u32> to(m.count);
  for (u32 i = 0; i < m.count; ++i)
    to[i] = IndexAt(m, i);
  return to;
}
// What a list of this mesh has to come to: whether it is worth it, how many indices and how many runs of the shader fewer.
struct Due { bool worth = false; u32 count = 0, saved = 0; };
static Due DueOf(const Mesh &m) {
  const std::vector<u32> game = GameList(m);
  Told told;
  u32 bytes = 0;
  std::map<u32, std::vector<u8>> padded;
  for (const u32 i : game)
    if (auto &p = padded[i]; p.empty()) {
      p = told(m, i);
      p.resize((p.size() + 3) / 4 * 4);
      bytes = u32(p.size());
    }
  depth_twin::Lists lists;
  depth_twin::MakeLists(game, bytes, [&](u32 i) { return padded[i].data(); }, true, lists);
  return {lists.Worth(), u32(lists.by_same.size()), std::min(lists.now - lists.Best(), 65535u)};
}

static void PutFloat(u8 *at, float v) {
  const u32 w = __builtin_bswap32(std::bit_cast<u32>(v));
  std::memcpy(at, &w, 4);
}
static void MakeVertices(const Mesh &m, u32 seams, u32 side) {
  // A bent sheet, 'seams' vertices at each place: other normals and texture places, the same position.
  const u32 vertices = m.kind == Mesh::kCopies ? m.vertices / m.copies : m.vertices;
  const u32 stride = m.kind == Mesh::kCopies ? m.program.copies.stride * 4 : m.stride;
  for (u32 v = 0; v < vertices; ++v) {
    u8 *const at = m.vertex_at + size_t(v) * stride;
    const u32 place = v / seams, x = place % side, y = place / side;
    for (u32 b = 0; b < stride; ++b)
      at[b] = u8(Below(256));
    const float p[3] = {float(x) * 1.25f - 4, float(y) * 0.75f, float((x * 7 + y * 3) % 5)};
    if (m.kind == Mesh::kCopies) {
      if (m.program.copies.format == 57)
        for (u32 k = 0; k < 3; ++k)
          PutFloat(at + (m.program.copies.offset + k) * 4, p[k]);
      else
        for (u32 k = 0; k < 4; ++k)
          at[m.program.copies.offset * 4 + k * 2] = u8(0x40 + (k == 0 ? x : k == 1 ? y : 0) / 256), at[m.program.copies.offset * 4 + k * 2 + 1] = u8(k == 0 ? x : k == 1 ? y : 0);
      continue;
    }
    for (const HostVertexElement &e : m.declaration.layout.streams[0].elements) {
      if (e.usage == 0 && e.host_size == 12)
        for (u32 k = 0; k < 3; ++k)
          PutFloat(at + e.guest_offset + k * 4, p[k]);
      else if (e.usage == 0)  // four halves
        for (u32 k = 0; k < e.host_size / 2; ++k)
          at[e.guest_offset + k * 2] = 0x40, at[e.guest_offset + k * 2 + 1] = u8(k == 0 ? x : k == 1 ? y : 0);
      else if (e.usage == 1 || e.usage == 2)  // the weights, the bones' numbers: one seam in three has other ones
        for (u32 k = 0; k < e.host_size; ++k)
          at[e.guest_offset + k] = u8(k + x / 4 + (v % seams == 2 ? 9 : 0));
    }
  }
}
static void MadeUp(u32 meshes) {
  g_meshes.resize(meshes);
  for (u32 n = 0; n < meshes; ++n) {
    Mesh &m = g_meshes[n];
    const u32 side = 6 + Below(16), rows = 4 + Below(20), seams = 1 + Below(4);
    if (n % 8 == 7 && g_meshes[n - 1].kind == Mesh::kPlain) {  // one with the shader and the index buffer of the mesh before it, and vertices of its own
      m = g_meshes[n - 1];
      m.vertex_at = Room(size_t(m.vertices) * m.stride);
      MakeVertices(m, seams + 4, side);
      continue;
    }
    m.kind = n % 5 == 3 ? Mesh::kBones : n % 5 == 4 ? Mesh::kCopies : Mesh::kPlain;
    m.wide = n % 11 == 6;
    m.order = m.wide ? 2 : 1;
    const u32 places = side * (rows + 1);
    if (m.kind == Mesh::kCopies) {
      m.copies = 2 + Below(5);
      m.vertices = places * seams * m.copies;
      auto &c = m.program.copies;
      c.on = true, c.vertex_lane = 0, c.less_lane = 1, c.step_lane = 3, c.scale = 30, c.base = 40;
      c.format = Below(2) ? 57 : 32, c.stride = u8(5 + Below(5)), c.offset = u8(Below(3));
      m.scale[0] = 1.0f / float(m.copies), m.scale[1] = -float(m.copies), m.scale[2] = 0, m.scale[3] = 3;
      m.stride = c.stride * 4;
      m.vertex_at = Room(size_t(places * seams) * m.stride);
    } else {
      m.lo = Below(3) ? 0 : Below(300);
      m.vertices = places * seams;
      auto &of = m.declaration.layout.streams[0].elements;
      HostVertexElement p;
      p.host_size = n % 4 == 1 ? 8 : 12, p.swap_halves = n % 4 == 1;
      p.guest_offset = n % 3 == 2 ? 4 : 0;
      of.push_back(p);
      m.stride = p.guest_offset + p.host_size;
      if (m.kind == Mesh::kBones) {
        for (const u8 usage : {2, 1}) {
          HostVertexElement e;
          e.usage = usage, e.location = usage, e.host_size = 4, e.guest_offset = m.stride, m.stride += 4;
          of.push_back(e);
        }
        m.program.skin.influences = 2;
        for (int i = 0; i < 2; ++i)
          m.program.skin.influence[i].number = 2 << 4, m.program.skin.influence[i].weight = 1 << 4;
      }
      m.stride += n % 7 == 0 ? 0 : n % 7 == 1 && m.stride == 12 ? 4 : 4 * (1 + Below(5));  // (16 with the position's 12 first: as long as a key of old)
      HostVertexElement other;
      other.usage = 3, other.location = 3, other.host_size = 4, other.guest_offset = m.stride - 4;
      if (m.stride > of.back().guest_offset + of.back().host_size)
        of.push_back(other);
      m.vertex_at = Room(size_t(m.vertices) * m.stride);
    }
    const auto vertex = [&](u32 x, u32 y, u32 copy) {
      const u32 v = (y * side + x) * seams + Below(seams);
      return m.kind == Mesh::kCopies ? v * m.copies + copy : v + m.lo;
    };
    std::vector<u32> list;
    for (u32 copy = 0; copy < m.copies; ++copy)
      for (u32 y = 0; y < rows; ++y)
        for (u32 x = 0; x + 1 < side; ++x) {
          const u32 a = vertex(x, y, copy), b = vertex(x + 1, y, copy), c = vertex(x, y + 1, copy), d = vertex(x + 1, y + 1, copy);
          for (const u32 i : {a, b, c, Below(9) ? b : vertex(x + 1, y, copy), d, Below(30) ? c : d})
            list.push_back(i);
        }
    if (n % 9 == 5)  // one whose order is as good as it gets, so that its list stays in the game's
      list.resize(std::min<size_t>(list.size(), 96));
    if (n % 6 == 0)
      for (size_t t = list.size() / 3; t > 1; --t)  // (a list that nobody has put in order)
        for (int c = 0; c < 3; ++c) {
          static u32 other;
          if (!c)
            other = Below(u32(t));
          std::swap(list[(t - 1) * 3 + c], list[other * 3 + c]);
        }
    m.count = u32(list.size());
    m.vs.hash = 0x1234567800000000ull + n % 13;
    const size_t bytes = size_t(m.count) * (m.wide ? 4 : 2) + 64 * Below(40);
    m.index_at = n % 3 ? Room(bytes) : RoomFar(bytes);
    for (u32 i = 0; i < m.count; ++i)
      PutIndex(m, i, list[i]);
    MakeVertices(m, seams, side);
  }
}
// A game's own meshes: for each the words kind, wide, order, count, lo, vertices, stride, attributes; each attribute's usage, offset, bytes, halves; the
// indices' and the vertices' bytes. (Nothing of a game is kept with the sources.)
static void FromFile(const char *name) {
  std::FILE *const f = std::fopen(name, "rb");
  if (!f)
    std::printf("no %s\n", name), std::exit(2);
  u32 h[8];
  while (std::fread(h, 4, 8, f) == 8) {
    Mesh m;
    m.kind = Mesh::Kind(h[0]), m.wide = h[1], m.order = h[2], m.count = h[3], m.lo = h[4], m.vertices = h[5], m.stride = h[6];
    for (u32 i = 0; i < h[7]; ++i) {
      u32 e[4];
      if (std::fread(e, 4, 4, f) != 4)
        return;
      HostVertexElement to;
      to.usage = u8(e[0]), to.location = e[0], to.guest_offset = e[1], to.host_size = e[2], to.swap_halves = e[3];
      m.declaration.layout.streams[0].elements.push_back(to);
    }
    if (m.kind == Mesh::kBones) {
      m.program.skin.influences = 1;
      m.program.skin.influence[0].number = 2 << 4, m.program.skin.influence[0].weight = 1 << 4;
    }
    m.index_at = Room(size_t(m.count) * (m.wide ? 4 : 2));
    m.vertex_at = Room(size_t(m.vertices) * m.stride);
    if (std::fread(m.index_at, m.wide ? 4 : 2, m.count, f) != m.count || std::fread(m.vertex_at, m.stride, m.vertices, f) != m.vertices)
      return;
    m.vs.hash = 0x1234567800000000ull + g_meshes.size() % 13;
    g_meshes.push_back(std::move(m));
  }
  std::fclose(f);
}

static u32 KeyOfMesh(const Mesh &m) { return depth_twins::KeyOf(m.vs, m.address); }
// The box made anew, as view_cull.inl's Make does it, and its list asked for.
static void MakeBox(u32 n) {
  using namespace view_cull;
  Mesh &m = g_meshes[n];
  Box &box = g_cull.boxes[m.slot];
  if (box.of != int(n)) {
    Box fresh;
    fresh.version = box.version, fresh.of = int(n);
    box = fresh;
  }
  g_cull.slot = m.slot, g_cull.program = &m.program;
  m.written = false;
  box.used = g_frame;
  box.twin = 0;
  depth_twins::Drop(m.slot);
  box.state = 1;
  const u32 size = m.wide ? 4 : 2;
  const u32 vertex_bytes = m.kind == Mesh::kCopies ? m.vertices / m.copies * m.stride : m.vertices * m.stride;
  g_asked = {m.wide, m.order, m.count, KeyOfMesh(m), m.vertex_at, m.index_at, vertex_bytes, m.count * size};
  if (m.kind == Mesh::kCopies) {
    depth_twins::Job j;
    AskTwin(nullptr, 0, box, j);
    j.from = m.vertex_at, j.copies = m.program.copies;
    std::memcpy(j.scale, m.scale, 16);
    depth_twins::Ask(std::move(j));
  } else {
    g_f.declaration = &m.declaration;
    AskOfMesh(box, &m.declaration.layout.streams[0].elements[0], {m.stride, 2}, m.lo, m.vertices);
  }
  recorded_view::Changed(box.version);
}

struct Read {  // a list that the GPU reads some frames later
  uint64_t frame;
  const u8 *at;
  std::vector<u8> bytes;
};
static std::vector<Read> g_reads;
static uint64_t g_lists = 0, g_own = 0;
static plume::RenderBuffer g_games;
static d3d::Device g_device;
static void SetDepth(u32 key, u32 drawn, u32 device) {
  g_fast.key.depth_control = key, g_fast.kp_hot.depth_control = drawn, g_device.m_ControlPacket.DepthControl = device;
}
// A draw by the word its recording gave it; whether it took a list.
static bool Draw(u32 n, u32 word, bool look) {
  Mesh &m = g_meshes[n];
  const u32 size = m.wide ? 4 : 2;
  DrawResources res;
  res.ib[1] = m.address;
  g_draw_resources = &res;
  SetDepth(m.depth, m.depth, m.depth);
  plume::RenderIndexBufferView view;
  view.buffer = {&g_games, 0};
  view.format = m.wide ? plume::RenderFormat::R32_UINT : plume::RenderFormat::R16_UINT;
  u32 first = 0, count = m.count;
  depth_twins::g_draw_twin = word;
  depth_twins::g_draw_device = reinterpret_cast<const u8 *>(&g_device);
  depth_twins::Take(m.vs, view, first, count);
  depth_twins::g_draw_twin = 0;
  if (view.buffer.ref == &g_games) {
    CHECK(first == 0 && count == m.count, "mesh %u: the game's list was changed", n);
    ++g_own;
    return false;
  }
  ++g_lists;
  const u8 *const at = view.buffer.ref->memory.data() + view.buffer.offset + size_t(first) * size;
  CHECK((size_t(first) + count) * size <= view.buffer.ref->memory.size(), "mesh %u: past the block", n);
  g_reads.push_back({g_frame, at, {at, at + size_t(count) * size}});
  if (!look)
    return true;
  // What it draws, by the game's memory alone.
  std::vector<u32> made(count);
  for (u32 i = 0; i < count; ++i) {
    uint16_t narrow;
    if (m.wide)
      std::memcpy(&made[i], at + i * 4, 4);
    else
      std::memcpy(&narrow, at + i * 2, 2), made[i] = narrow;
  }
  const std::vector<u32> game = GameList(m);
  const std::vector<u32> names = [&] { auto s = game; std::sort(s.begin(), s.end()); return s; }();
  for (const u32 i : made)
    if (!std::binary_search(names.begin(), names.end(), i)) {
      CHECK(false, "mesh %u (kind %d): index %u is not of its list", n, m.kind, i);
      return true;
    }
  std::map<std::vector<u8>, u32> numbers;
  Told told;
  auto was = Triangles(m, game, numbers, told), is = Triangles(m, made, numbers, told);
  if (banjo::renut_gpu::g_ab_off_plain != 4343)
    std::sort(was.begin(), was.end()), std::sort(is.begin(), is.end());
  CHECK(was == is, "mesh %u (kind %d, %u indices): the list draws other triangles (%zu, %zu of the game's)", n, m.kind, count, is.size(), was.size());
  return true;
}
static void EndFrame() {
  for (const Read &r : g_reads)
    if (g_frame - r.frame >= 7)
      CHECK(std::memcmp(r.at, r.bytes.data(), r.bytes.size()) == 0, "a list was written over %llu frames after a draw of it", (unsigned long long)(g_frame - r.frame));
  std::erase_if(g_reads, [](const Read &r) { return g_frame - r.frame >= 7; });
  view_cull::TwinsFrame();
  // Every piece that is out is one box's.
  const depth_twins::State &t = depth_twins::g_state;
  if (g_frame % 8 == 0 && t.rest) {
    uint64_t live = 0, bytes = 0;
    std::map<uint64_t, u32> pieces;
    for (u32 slot = 0; slot < depth_twins::kBoxes; ++slot)
      if (const auto &p = t.rest[slot].piece) {
        ++live, bytes += p.bytes;
        pieces[uint64_t(p.block) << 32 | p.offset] = p.bytes;
        CHECK(t.twins[slot].was, "box %u has a piece and no list", slot);
      }
    CHECK(live == t.live && bytes == t.live_bytes, "%llu pieces with %llu bytes, the count says %llu with %llu", (unsigned long long)live, (unsigned long long)bytes,
          (unsigned long long)t.live, (unsigned long long)t.live_bytes);
    uint64_t end = 0;
    for (const auto &[at, n] : pieces) {
      CHECK(at >= end, "two lists share memory");
      end = at + n;
    }
  }
  ++g_frame;
  ++g_flush_serial;
}
static u32 WordOf(u32 n) {  // what a recording thread writes into the draw
  const view_cull::Box &box = view_cull::g_cull.boxes[g_meshes[n].slot];
  return box.of == int(n) && box.state == 1 && box.twin ? recorded_view::Twin(g_meshes[n].slot, box.version) : 0;
}
static void WriteTo(u32 n) {  // the game writes: another place for a vertex, or another vertex for a corner
  Mesh &m = g_meshes[n];
  m.written = true;
  if (Below(2)) {
    const u32 bytes = m.kind == Mesh::kCopies ? m.vertices / m.copies * m.stride : m.vertices * m.stride, at = Below(bytes / 4) * 4;
    m.vertex_at[at + 3] ^= 1 + Below(255);
    Written(m.vertex_at + at, 4);
  } else {
    const u32 i = Below(m.count);
    PutIndex(m, i, IndexAt(m, Below(m.count)));
    Written(m.index_at + i * (m.wide ? 4 : 2), 4);
  }
}

int main(int argc, char **argv) {
  const char *file = nullptr;
  for (int i = 1; i < argc; ++i)
    if (!std::strcmp(argv[i], "both"))
      g_both = true;
    else
      file = argv[i];
  static plume::RenderDevice device;
  renut::gpu::g_state.device = &device;
  static const HostSurface target;
  g_fast.targets.depth = &target;
  if (file) {
    FromFile(file);
    key_banjo_gpu3_depth_twins_mb = 32;
  } else {
    MadeUp(300);
  }
  const u32 meshes = u32(g_meshes.size());
  u32 alike = 0;
  for (u32 n = 0; n < meshes; ++n) {
    g_meshes[n].slot = file ? n : (n * 7 + 3) % (meshes * 4 / 5);  // (in one box of five two meshes take turns)
    g_meshes[n].address = PhysicalOf(g_meshes[n].index_at);
    if (n && g_meshes[n].index_at == g_meshes[n - 1].index_at)
      g_meshes[n].slot = g_meshes[n - 1].slot, ++alike;
  }
  Written(g_memory, g_used);
  Written(g_memory + size_t(kPages) * kPage - g_used_far, g_used_far);
  ++g_flush_serial;
  std::vector<std::vector<u32>> recorded(3, std::vector<u32>(meshes, 0));  // the words of the last frames: a recording may be drawn later
  u32 meanwhile = 0;
  const depth_twins::State &t = depth_twins::g_state;
  // The game goes on: boxes made and lost, meshes written, the lists' thread behind it all.
  const u32 frames = file ? 60 : 500;
  for (u32 frame = 0; frame < frames || (!file && meanwhile <= 100 && frame < 8000); ++frame) {  // (how often the thread is met at work hangs on this PC)
    banjo::renut_gpu::g_ab_off_plain = g_both && frame / 8 % 2 ? 4343 : 0;
    for (u32 n = 0; n < meshes; ++n)
      recorded[frame % 3][n] = WordOf(n);
    const std::vector<u32> &words = recorded[(frame + Below(3)) % 3];
    // The game writes to the mesh whose list is being made: read already, and it comes some frames later.
    if (const u8 *const held = g_held; held && !file)
      for (u32 n = 0; n < meshes; ++n)
        if (g_meshes[n].vertex_at == held && view_cull::g_cull.boxes[g_meshes[n].slot].of == int(n)) {
          ++meanwhile;
          WriteTo(n);
        }
    u32 budget = file ? 200 : 14;
    for (u32 draws = 0; draws < meshes; ++draws) {
      const u32 n = Below(meshes);
      const view_cull::Box &box = view_cull::g_cull.boxes[g_meshes[n].slot];
      if (words[n])
        Draw(n, words[n], Below(file ? 40 : 6) == 0);
      else if ((box.state != 1 || (box.of != int(n) && Below(20) == 0)) && budget)
        --budget, MakeBox(n);
    }
    if (!file && frame % 3 == 0)
      WriteTo(Below(meshes));
    EndFrame();
    if (frame % 4 == 0)
      std::this_thread::sleep_for(std::chrono::microseconds(500 + Below(3000)));
  }
  // And stands still: each mesh with a box of its own has the list that is its due, and no other.
  std::map<u32, u32> last;
  for (u32 n = 0; n < meshes; ++n)
    last[g_meshes[n].slot] = n;
  std::map<u32, Due> dues;
  for (const auto &[slot, n] : last)
    dues[n] = DueOf(g_meshes[n]);
  // (One that was not worth a list and was written then: nobody looks at the memory of a mesh without a list, so it may be worth one by now and has none
  // until its box is made anew. It is drawn by the game's list.)
  const auto unwatched = [&](u32 slot, u32 n) { return !view_cull::g_cull.boxes[slot].twin && g_meshes[n].written; };
  const auto settled = [&] {
    return std::all_of(last.begin(), last.end(), [&](const auto &of) {
      const view_cull::Box &box = view_cull::g_cull.boxes[of.first];
      return box.of == int(of.second) && box.state == 1 && (bool(box.twin) == dues[of.second].worth || unwatched(of.first, of.second));
    });
  };
  // (Until all of them are there: how soon the thread gets to its work hangs on what else this PC does. One that never comes is missed below.)
  const auto quiet = std::chrono::steady_clock::now();
  u32 waited = 0;
  for (u32 frame = 0; frame < 60 || waited < 3; ++frame) {
    waited += frame >= 59 && (waited || settled() || std::chrono::steady_clock::now() - quiet > std::chrono::seconds(20));
    banjo::renut_gpu::g_ab_off_plain = g_both && frame / 8 % 2 ? 4343 : 0;
    for (const auto &[slot, n] : last) {
      const view_cull::Box &box = view_cull::g_cull.boxes[slot];
      if (const u32 word = WordOf(n))
        Draw(n, word, waited == 1);
      else if (box.of != int(n) || box.state != 1)
        MakeBox(n);
    }
    EndFrame();
    std::this_thread::sleep_for(std::chrono::milliseconds(file ? 40 : 4));
  }
  u32 lists = 0, due = 0, not_seen = 0;
  for (const auto &[slot, n] : last) {
    const Due want = dues[n];
    const view_cull::Box &box = view_cull::g_cull.boxes[slot];
    const depth_twins::Twin &twin = t.twins[slot];
    if (want.worth && unwatched(slot, n)) {
      ++not_seen;
      continue;
    }
    due += want.worth;
    lists += box.twin;
    CHECK(box.of == int(n) && box.state == 1, "mesh %u has no box", n);
    CHECK(bool(box.twin) == want.worth, "mesh %u (kind %d, %u indices): a list %d, due %d", n, g_meshes[n].kind, g_meshes[n].count, box.twin, want.worth);
    if (box.twin && want.worth)
      CHECK(twin.count == want.count && twin.saved == want.saved && twin.was == g_meshes[n].count,
            "mesh %u (kind %d): %u indices, %u runs fewer; due are %u and %u", n, g_meshes[n].kind, twin.count, twin.saved, want.count, want.saved);
  }
  CHECK(t.refused == 0, "%llu found no room", (unsigned long long)t.refused);
  CHECK(t.differ == 0 && g_warned == 0, "the verify calls %llu of %llu lists another mesh", (unsigned long long)t.differ, (unsigned long long)t.compared);
  const uint64_t compared = t.compared, other = t.other_order;
  std::printf("%u meshes, %llu draws by a list, %llu by the game's (%llu something was another), %llu meshes written, %llu lists made, %u there of %u due, %llu KB; the verify: %llu "
              "looked at, %llu in another order, %llu another; runs a triangle %.3f, %.3f, %.3f\n",
              meshes, (unsigned long long)g_lists, (unsigned long long)g_own, (unsigned long long)t.others, (unsigned long long)t.written, (unsigned long long)t.made_count, lists, due,
              (unsigned long long)t.live_bytes >> 10, (unsigned long long)compared, (unsigned long long)other, (unsigned long long)t.differ,
              double(t.runs_now) / double(t.triangles), double(t.runs_same) / double(t.triangles), double(t.runs_order) / double(t.triangles));
  if (!file)
    CHECK(g_lists > 20000 && t.others > 20 && t.written > 40 && due > 100 && not_seen < 5 && alike > 10 && meanwhile > 100 && compared > 2000 && other > 1000 && other < compared, "too little was tried (%u, %u)", alike, meanwhile);

  // What the verify has to notice, and by which of its counts. 'by' (kp, kp_hot, the device): the draw's depth word there is another.
  using namespace depth_twin;
  depth_twins::State &s = depth_twins::g_state;
  banjo::renut_gpu::g_ab_off_plain = 0;
  uint32_t tried[kWrongKinds] = {}, in_order = 0;
  const auto look = [&](u32 n, u32 a, u32 b, u32 c) {  // the bits it raises at this draw
    Mesh &m = g_meshes[n];
    uint64_t before[kWrongKinds];
    std::copy(std::begin(s.wrong), std::end(s.wrong), before);
    const uint64_t compared = s.compared, differ = s.differ, others = s.other_order;
    const depth_twins::Twin &twin = s.twins[m.slot];
    SetDepth(a, b, c);
    depth_twins::g_draw_device = reinterpret_cast<const u8 *>(&g_device);
    depth_twins::Verify(twin, m.slot, twin.first);
    uint32_t bits = 0;
    for (u32 k = 0; k < kWrongKinds; ++k)
      bits |= uint32_t(s.wrong[k] != before[k]) << k;
    CHECK(s.compared == compared + 1 && s.differ == differ + (bits != 0), "mesh %u: looked at and not counted", n);
    return std::pair{bits, s.other_order != others};
  };
  for (const auto &[slot, n] : last) {
    Mesh &m = g_meshes[n];
    if (file || !view_cull::g_cull.boxes[slot].twin)
      continue;
    const depth_twins::Twin twin = s.twins[slot];
    const u32 size = m.wide ? 4 : 2, right = 0x700036, wrong[] = {0x700026, 0x700037, 0x700032, 0x700076};
    u8 *const at = s.shared->cpu[twin.block] + size_t(twin.first) * size;
    const auto [none, moved] = look(n, right, right, right);
    CHECK(none == 0, "mesh %u: bits %X for a list that is right", n, none);
    const u32 bad = wrong[Below(4)];
    const uint32_t one = moved ? 1 : 0;  // (a list in the game's order is right with any state)
    in_order += !moved;
    CHECK(look(n, bad, right, right).first == kWrongKey * one, "mesh %u: another depth word in the key", n);
    CHECK(look(n, right, bad, right).first == kWrongDrawn * one, "mesh %u: another depth word in the draw's copy", n);
    CHECK(look(n, right, right, bad).first == kWrongDevice * one, "mesh %u: another depth word of the device's", n);
    CHECK(look(n, bad, bad, bad).first == (kWrongKey | kWrongDrawn | kWrongDevice) * one, "mesh %u: another depth word everywhere", n);
    tried[4] += moved, tried[5] += moved, tried[6] += moved;
    // A corner changed about with its neighbour; an index that the mesh has not.
    const std::vector<u8> was(at, at + size_t(twin.count) * size);
    const u32 corner = Below(twin.count / 3) * 3;
    for (u32 b = 0; b < size; ++b)
      std::swap(at[corner * size + b], at[(corner + 1) * size + b]);
    CHECK(look(n, right, right, right).first == kWrongTriangles, "mesh %u: a triangle turned about", n);
    ++tried[3];
    std::copy(was.begin(), was.end(), at);
    const std::vector<u32> game = GameList(m);
    const u32 beyond = *std::max_element(game.begin(), game.end()) + 1;
    std::memcpy(at + corner * size, &beyond, size);
    CHECK(look(n, right, right, right).first == kWrongIndex, "mesh %u: an index that it has not", n);
    ++tried[2];
    std::copy(was.begin(), was.end(), at);
    // Its memory written, and no page says so: an index behind its vertices, a vertex moved.
    const u32 i = Below(m.count), index = IndexAt(m, i);
    PutIndex(m, i, m.wide ? 0xFFFFFFu : 0xFFFFu);
    CHECK(look(n, right, right, right).first == kWrongMemory, "mesh %u: an index behind its vertices", n);
    ++tried[0];
    PutIndex(m, i, index);
    // The draw of another count.
    auto &kept = s.kept.find(slot)->second;
    kept.count -= 3;
    CHECK(look(n, right, right, right).first & kWrongCount, "mesh %u: another number of indices", n);
    ++tried[1];
    kept.count += 3;
    CHECK(look(n, right, right, right).first == 0, "mesh %u: what was wrong is right again", n);
  }
  for (u32 k = 0; k < kWrongKinds && !file; ++k)
    CHECK(tried[k] > 60, "%u was hardly tried", k);
  if (!file)
    CHECK(in_order > 0 && g_warned > 0 && g_warned <= int(4 * kWrongKinds), "%u in the game's order, %d warnings", in_order, g_warned);
  std::printf("%s: %llu wrong\n", g_bad ? "FAILED" : "ok", (unsigned long long)g_bad);
  std::fflush(stdout);
  std::_Exit(g_bad != 0);  // (the lists' thread has no end)
}
