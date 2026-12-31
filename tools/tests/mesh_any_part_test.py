"""renut_mesh_any_part (render/draw.cpp WholeGeometryLocked's short way, MeshProbeMake, MeshObjectHit, MeshObjectKeep and what they call, as they stand in the
file), run against a model of the game's memory: meshes drawn in parts (base vertex, first index, count) of buffers they share, in several passes, stores between two
draws, buffers rewritten each frame, index buffer headers written anew in place, copies dropped, few places in the table so that objects push each other out. Every
answer must be the one the draw's own keys give (the same records, the spans they hold, the bytes the memory held at some moment of the interval), and only for a
part inside its buffers. With the key, without it, and with both in one run (an A/B). Also counted: how many objects each way makes and proves.
And renut_mesh_same_buffers (MeshSameBuffers, g_mesh_last): on in most of the words with the key, with draws beside each other that differ in one thing alone.
Needs clang++ (C:/devkitPro/msys2/clang64/bin or the PATH)."""
import os, re, shutil, subprocess, sys, tempfile
R = os.path.normpath(os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..'))
S = open(os.path.join(R, 'app/src/renut_engine/gpu/render/draw.cpp'), encoding='utf-8').read()


def body(head, end=''):
    """the text from 'head' to the brace that closes it"""
    i = S.index(head)
    d = 0
    for k in range(S.index('{', i), len(S)):
        d += (S[k] == '{') - (S[k] == '}')
        if d == 0:
            return S[i:k + 1] + end + '\n'


def span(a, b):
    i = S.index(a)
    return S[i:S.index(b, i)]


code = (span('constexpr u32 kMeshSpansKept = 0x200u;', 'static_assert(sizeof(MeshObject) == 320') + body('struct MeshProbe {', ';') + body('enum MeshSwitch : uint64_t {', ';') +
        'inline ' + body('u32 MeshPartStep(') + 'inline ' + body('u32 MeshHashBegin(') + 'inline ' + body('bool MeshPartHeld(') +
        body('bool MeshProbeMake(') + 'template <class C>\n' + body('[[gnu::noinline]] bool ProveWrittenCopy(') + body('struct MeshBind {', ';') +
        'MeshBind g_mesh_binds[kMaxVertexStreams];\nbool g_mesh_binds_valid = false;\n' + body('inline void KeepSpan(') + body('[[gnu::noinline]] bool MeshObjectStands(') +
        body('bool MeshObjectHit(') + body('void MeshPagesKeep(') + body('void MeshObjectKeep(') +
        'inline ' + body('u32 MeshKeyStreams(') + 'inline ' + body('void AskNextMesh(') + body('[[gnu::noinline]] bool MeshPartsProve(') +
        body('[[gnu::cold, gnu::noinline]] void MeshAnyPartVerify(') + 'inline ' + body('void MeshDrawTake(') + 'inline ' + body('bool MeshSameBuffers(') + 'enum RangeAsk : u32 { kRangeDraws, kRangeWaiting, kRangeTried };\n' + '@LONG@' +
        body('bool WholeGeometryLocked(const GuestDevice &device, const DrawCall &call, const ShaderRecord &vs,'))
code = code.replace('::banjo::renut_gpu::g_draw_switches.w[::banjo::renut_gpu::kDwMesh]', 'g_mesh_word').replace('#if defined(__SWITCH__)', '#if 1')
code, taken = re.subn(r'MeshDrawTake\(\*last, call, base, g\);', 'MeshDrawTake(*last, call, base, g), ++same_taken;', code)
# few places: 128 sets of two
code, places = re.subn(r'draw_hash::Slot\(h, (?:14|\(ms & kMs16k\) \? 14 : 13)\)', 'draw_hash::Slot(h, kPlaceBits)', code)
ends = (span('constexpr u32 kDynamicEnds = 4;', 'uint64_t g_dynamic_noted_frame') + 'uint64_t g_dynamic_noted_frame = UINT64_MAX, g_dynamic_gated = 0, g_dynamic_noted = 0;\nusing dynamic_ends::FetchEnd;\n'
        'dynamic_ends::Live g_dynamic_live;\n' + body('struct MeshLast {', ';') + 'MeshLast g_mesh_last;\nstatic u32 same_taken;\n' + body('void NoteDynamicEnd(') + 'inline ' + body('bool DynamicEndsLive(') + body('inline bool DynamicEndGated(') +
        body('[[gnu::noinline]] void DynamicLiveMake(', '') + 'template <u32 kStreams>\ninline ' + body('bool DynamicEndsGate('))

HEAD = r'''
#include <algorithm>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <memory>
#include <random>
#include <vector>
typedef uint8_t u8; typedef uint16_t u16; typedef uint32_t u32; typedef int32_t i32; typedef int64_t i64;
#include "renut_engine/gpu/render/draw_hash.h"
#include "renut_engine/gpu/render/drop_stamps.h"
#include "renut_engine/gpu/render/dynamic_ends.h"
#include "renut_engine/gpu/render/mesh_pages.h"
#include "renut_engine/gpu/render/render_thread_rules.h"
#include "renut_engine/gpu/render/stream_cache_math.h"
using namespace renut::gpu;
namespace plume {
struct RenderBuffer {};
struct RenderBufferReference { const RenderBuffer *ref = nullptr; uint64_t offset = 0;
  RenderBufferReference() = default; RenderBufferReference(const RenderBuffer *r, uint64_t o) : ref(r), offset(o) {} };
enum class RenderFormat { R16_UINT, R32_UINT };
struct RenderIndexBufferView { RenderBufferReference buffer; u32 size = 0; RenderFormat format = RenderFormat::R16_UINT;
  RenderIndexBufferView() = default; RenderIndexBufferView(RenderBufferReference b, u32 s, RenderFormat f) : buffer(b), size(s), format(f) {} };
}
static std::mt19937 rnd(20261230);
static int bad = 0;
static bool Check(bool ok, const char *what) { if (!ok && ++bad <= 20) std::printf("WRONG: %s\n", what); return ok; }
struct be32 { u32 v = 0; operator u32() const { return __builtin_bswap32(v); } be32 &operator=(u32 x) { v = __builtin_bswap32(x); return *this; } };
namespace d3d {
struct IndexBuffer { struct { be32 Common; be32 rest[5]; } resource; be32 Address, Size; };
static_assert(sizeof(IndexBuffer) == 32);
constexpr u32 kFirstVertexFetchIndex = 0, kDeviceOffsetStreamSources = 12452, kDeviceOffsetStreamStrides = 12520, kDeviceOffsetIndexBuffer = 12428, kIndexBufferCommon32Bit = 0x80000000u;
constexpr u32 StreamFetchIndex(u32 stream) { return 95 - stream; }
static u32 IndexBufferEndian(u32 common) { return common & 3; }
struct Device { u8 front[1152]; u8 m_Constants[2048]; };
}
struct GuestDevice {
  const u8 *b;
  explicit GuestDevice(const u8 *p) : b(p) {}
  u32 U32(u32 at) const { u32 v; std::memcpy(&v, b + at, 4); return __builtin_bswap32(v); }
  u8 U8(u32 at) const { return b[at]; }
  const u8 *Bytes(u32 at) const { return b + at; }
  u32 VertexFetchWord(u32 index, u32 word) const { return U32(1152 + index * 8 + word * 4); }
};
// Guest pointers: index buffer objects by number.
static std::vector<std::unique_ptr<d3d::IndexBuffer>> headers;
template <class T> static T *GuestPtr(u32 va) { return va ? headers[va - 1].get() : nullptr; }

// The memory: 4,096 pages with a version each, the version each had when the interval began, and the interval of its last store.
constexpr u32 kPages = 4096;
static u32 version[kPages], began[kPages], written[kPages], g_page_serial_super[0x200];
static u8 g_groups[0x4000];
static const u8 *CardGroupBytes() { return g_groups; }
static uint64_t g_flush_serial = 100, g_stream_cache_frame = 50, g_stream_mark_flush = 100, g_mesh_word;
static u8 *const physical = reinterpret_cast<u8 *>(uintptr_t(1) << 33);
static const u8 *AddressPtr(u32 a) { return physical + a; }
static u32 PhysicalOf(const u8 *p) { return u32(p - physical); }
static void Store(u32 page) {
  ++version[page]; written[page] = u32(g_flush_serial); g_page_serial_super[page >> 8] = u32(g_flush_serial);
  g_groups[(0xA0000 + page) >> 6] = rnd() & 1;  // (the group says it, or the page's serial does)
}
static std::vector<u32> Versions(const u8 *guest, u32 bytes) { return {version + (PhysicalOf(guest) >> 12), version + ((PhysicalOf(guest) + bytes - 1) >> 12) + 1}; }
static bool Older(u32 first, u32 last, uint64_t proven) { for (u32 p = first; p <= last; ++p) if (written[p] >= proven) return false; return true; }
static bool PageSerialsOlder(u32 first, u32 last, u32 proven) { return Older(first, last, proven); }
static bool PagesCleanImpl(const u8 *guest, size_t bytes, uint64_t proven) {
  const u32 first = PhysicalOf(guest) >> 12, last = u32((PhysicalOf(guest) + bytes - 1) >> 12);
  return rnd() % 16 && Older(first ? first - 1 : 0, last, proven);
}
constexpr u32 kMeshStreams = 3, kMaxVertexStreams = 16, kTriangleFan = 5, kQuadList = 13, kMaxDrawIndices = 1u << 20, kWholeIndexPrimitive = 0x80000000u, kMeshEntries = 1u << 14, kPlaceBits = 8;
struct DrawCall { u32 primitive = 4; bool indexed = false; u32 start_vertex = 0, count = 0; i32 base_vertex = 0; u32 start_index = 0; bool tessellation = false; const u8 *up_vertices = nullptr, *up_indices = nullptr; };
enum { kCaseSkinOnce = 8 };
struct ShaderRecord { uint64_t hash; u32 bound_strides[16]; struct { bool known = true; u8 fast_case = 0; } draw_summary; };
struct HostVertexStream { bool used = false; u32 host_stride = 0; };
struct HostVertexLayout { u32 used_mask = 0; HostVertexStream streams[16]; };
struct Geometry { bool indexed = false, whole = false; u32 index_count = 0, first_index = 0, vertex_count = 0, first_vertex = 0, whole_base = 0, zero_stride_mask = 0; i32 base_vertex = 0; plume::RenderIndexBufferView index_view; };
struct PoolSpan { plume::RenderBuffer *buffer = nullptr; uint64_t offset = 0; explicit operator bool() const { return buffer != nullptr; }
  plume::RenderBufferReference Ref() const { return {buffer, offset}; } };
struct CachedStream { PoolSpan copy; u32 bytes = 0; uint64_t last_used = 0, proven_flush = UINT64_MAX; u32 seen = 0; };
struct CachedIndices : CachedStream {};
struct StreamKey { const u8 *guest = nullptr; uint64_t layout_hash = 0; u32 stream = 0, stride = 0, count = 0, endian = 0; auto operator<=>(const StreamKey &) const = default; };
struct IndexKey { const u8 *src = nullptr; u32 count = 0, primitive = 0, endian = 0; bool is32 = false; auto operator<=>(const IndexKey &) const = default; };
struct StreamSource { const u8 *data = nullptr; u32 stride = 0, vertex_count = 0, endian = 0; };
static std::map<StreamKey, CachedStream> g_stream_cache;
static std::map<IndexKey, CachedIndices> g_index_cache;
struct Span { StreamKey stream; IndexKey index; std::vector<u32> holds; bool alive = true; };
static std::map<uint64_t, Span> spans;
static plume::RenderBuffer pool_buffer;
static uint64_t next_offset = 0;
static uint64_t g_mesh_gen = 1;
static drop_stamps::Drops g_mesh_drops;
static void Drop(CachedStream &c) {
  if (!c.copy) return;
  spans.at(c.copy.offset).alive = false;
  ++g_mesh_gen, g_mesh_drops.Note(&c, u32(g_mesh_gen));
  c.copy = {}, c.seen = 0;
}
static bool DropStampsVerifyOn() { return true; }
static bool DropStampsVerify(const CachedStream *c, const plume::RenderBuffer *buffer, u32 offset, u32 bytes) {
  return Check(c->copy && c->copy.buffer == buffer && c->copy.offset == offset && c->bytes == bytes, "an object keeps a copy that went");
}
template <class C> static bool HashCopyRange(const u8 *guest, size_t bytes, C &c) {
  if (spans.at(c.copy.offset).holds != Versions(guest, u32(bytes))) { Drop(c); return false; }
  c.proven_flush = g_flush_serial;
  return true;
}
template <class C> static bool ProveCopyRange(const u8 *guest, size_t bytes, C &c) {
  if (!c.copy) return false;
  return c.proven_flush == g_flush_serial || HashCopyRange(guest, bytes, c);
}
namespace banjo::renut_gpu { static void CountCards(uint64_t, bool) {} }
template <class C> static bool PartClean(const u8 *guest, C bytes, uint64_t proven) { return PagesCleanImpl(guest, bytes, proven); }
static void PrefetchCards(const u8 *, size_t) {}
static bool g_cards_census = false;
static uint64_t CardTicks() { return 0; }
static uint64_t g_mesh_reprove_census_n, g_mesh_reprove_census_ticks, g_mesh_reproved_by_object, g_mesh_bind_hits, g_mesh_bind_verified, g_mesh_bind_differ;
namespace frame_objects { static void Used(const void *, size_t) {} }
#define RGPU_WARN(...) std::printf("%s\n", "WARNED: " #__VA_ARGS__)
static bool LogLimited(uint32_t &n, uint32_t most) { return n++ < most; }
static bool MeshNextOn() { return false; }
struct MeshObject;
static void MeshNextStep(MeshObject &) {}
static uint64_t g_mesh_stood, g_mesh_other_way, g_mesh_misses, g_mesh_stale, g_mesh_reproved, g_mesh_hits, g_mesh_kept;
template <size_t N> static bool SameBytes(const void *a, const void *b) { return !std::memcmp(a, b, N); }
struct { u32 mesh_apart = 0, mesh_far = 0, mesh_same = 0, any_part_verified = 0, any_part_differ = 0; } g_seldom;
struct { u32 mesh_hits = 0, mesh_proven = 0; } g_shared_marks;
struct { u32 waited = 0; } g_range_seldom;
struct RangeObject { u32 whole_wait = 0; };
struct { RangeObject *object = nullptr; } g_range_draw;
static u32 RangeWholeWait(u32, uint64_t) { return 0; }
enum { kWhyKind, kWhyStreamWritten, kWhyCount };
static u32 g_whole_why[kWhyCount], g_whole_why_last, g_pending;
static bool AnyPendingExports() { return g_pending; }
struct DrawResources;
static const DrawResources *g_draw_resources = nullptr;
namespace ask_ahead { struct Asks { u32 last_mesh = 0, next_meshes = 0, next_right = 0; } g_asks; static std::vector<const char *> asked; static void Line(const void *p) { asked.push_back(static_cast<const char *>(p)); } }
static bool WholeKindMiss(const DrawCall &, const ShaderRecord &) { return false; }
static u32 recorded_draws;
template <class... A> static bool GeometryObjectsQuick(const A &...);  // (port 2132: a recorded draw's)
// GetStreamSource and StreamShapeOf: the declaration's stride, else the device's, else the shader's; the vertices where the buffer object says (bit 8 of
// its address here: a page further on).
static u32 StrideOf(const ShaderRecord &vs, const u32 *strides, u32 byte, u32 stream) { return strides[stream] ? strides[stream] : byte ? byte : vs.bound_strides[stream]; }
static bool StripCutElsewhere(const GuestDevice &, const DrawCall &) { return false; }  // (port 2444: index_rules_test.cpp)
static StreamSource GetStreamSource(const GuestDevice &device, const DrawCall &, const ShaderRecord &vs, const u32 *strides, u32 stream) {
  const u32 at = d3d::kFirstVertexFetchIndex + d3d::StreamFetchIndex(stream), w0 = device.VertexFetchWord(at, 0), w1 = device.VertexFetchWord(at, 1);
  const u32 stride = StrideOf(vs, strides, device.U8(d3d::kDeviceOffsetStreamStrides + stream), stream);
  return {physical + (w0 & ~3u) + (device.U32(d3d::kDeviceOffsetStreamSources + stream * 4) >> 8 & 1u) * 4096u, stride, stride ? (w1 & 0x3FFFFFCu) / stride : 0u, w1 & 3u};
}
'''

LONG = r'''
// Port 2132's short way for a recorded draw: all that counts here is that it leaves its own buffers' spans.
template <class... A> static bool GeometryObjectsQuick(const A &...) {
  for (MeshBind &b : g_mesh_binds) b = {nullptr, ~0u, 1};
  g_mesh_binds_valid = true;
  ++recorded_draws;
  return true;
}
static u32 made, why_part, why_copy, g_gated_by_long;
static bool rewritten(u32 page) { return page < 1024; }
template <class C> static bool WholeCopy(C &c, const u8 *guest, u32 bytes, u32 host_bytes, const Span &of) {
  c.last_used = g_stream_cache_frame;
  if (c.copy) return ProveCopyRange(guest, bytes, c);
  if (rewritten(PhysicalOf(guest) >> 12) || ++c.seen < 3) return false;
  next_offset += 256;
  Span s = of;
  s.holds = Versions(guest, bytes);
  spans[next_offset] = s;
  c.copy = {&pool_buffer, next_offset}, c.bytes = host_bytes, c.proven_flush = g_flush_serial;
  return true;
}
// The long way, as WholeGeometryTry and WholeGeometryMake: the mesh's probe and object, else its keys.
static bool WholeGeometryLong(const GuestDevice &device, const DrawCall &call, const ShaderRecord &vs, const u32 *shader_strides, const HostVertexLayout &layout, uint64_t layout_hash,
                              Geometry &g, CachedStream *copies[kMaxVertexStreams]) {
  g_mesh_last.object = nullptr;  // (as WholeGeometryTry: sources() looks)
  if (call.tessellation || call.up_vertices || call.up_indices || !call.count || call.primitive == kTriangleFan || call.primitive == kQuadList) return false;
  const i64 base = call.indexed ? i64(call.base_vertex) : i64(call.start_vertex);
  if (base < 0) return false;
  if (DynamicEndsLive())
    for (u32 left = layout.used_mask; left; left &= left - 1) {
      const u32 at = d3d::kFirstVertexFetchIndex + d3d::StreamFetchIndex(u32(std::countr_zero(left)));
      if (DynamicEndGated(FetchEnd(device.VertexFetchWord(at, 0), device.VertexFetchWord(at, 1)))) { ++g_gated_by_long; return false; }
    }
  const auto *ib = call.indexed ? GuestPtr<const d3d::IndexBuffer>(device.U32(d3d::kDeviceOffsetIndexBuffer)) : nullptr;
  u32 ib_words[3] = {};
  if (ib) ib_words[0] = u32(ib->resource.Common), ib_words[1] = u32(ib->Address), ib_words[2] = u32(ib->Size);
  MeshProbe probe;
  const bool mesh = MeshProbeMake(device, call, vs, shader_strides, layout, layout_hash, u32(base), ib != nullptr, ib_words, layout.used_mask, probe, g_mesh_word);
  if (mesh && MeshObjectHit(call, probe, layout, layout_hash, vs, shader_strides, u32(base), g, copies, g_mesh_word)) return true;
  StreamKey keys[kMaxVertexStreams];
  u32 n = 0, streams[kMaxVertexStreams];
  for (u32 left = layout.used_mask; left; left &= left - 1) {
    const u32 stream = u32(std::countr_zero(left));
    const StreamSource src = GetStreamSource(device, call, vs, shader_strides, stream);
    if (!src.stride || !src.vertex_count || uint64_t(base) >= src.vertex_count) { ++why_part; return false; }
    streams[n] = stream, keys[n++] = {src.data, layout_hash, stream, src.stride, src.vertex_count, src.endian};
  }
  IndexKey index_key{};
  if (call.indexed) {
    const bool is32 = (ib_words[0] & d3d::kIndexBufferCommon32Bit) != 0;
    const u32 total = ib_words[2] / (is32 ? 4u : 2u);
    if (total > kMaxDrawIndices || call.count > total || call.start_index > total - call.count) { ++why_part; return false; }
    index_key = {AddressPtr(ib_words[1]), total, kWholeIndexPrimitive, d3d::IndexBufferEndian(ib_words[0]), is32};
  }
  for (u32 i = 0; i < n; ++i) {
    CachedStream &c = g_stream_cache[keys[i]];
    if (!WholeCopy(c, keys[i].guest, keys[i].count * keys[i].stride, keys[i].count * layout.streams[streams[i]].host_stride, Span{keys[i], {}, {}})) {
      ++why_copy;
      const u32 at = d3d::kFirstVertexFetchIndex + d3d::StreamFetchIndex(streams[i]);
      if (rewritten(PhysicalOf(keys[i].guest) >> 12) && rnd() % 2) NoteDynamicEnd(FetchEnd(device.VertexFetchWord(at, 0), device.VertexFetchWord(at, 1)));
      return false;
    }
    copies[streams[i]] = &c;
  }
  CachedIndices *ci = nullptr;
  if (call.indexed) {
    ci = &g_index_cache[index_key];
    const u32 bytes = index_key.count * (index_key.is32 ? 4u : 2u);
    if (!WholeCopy(*ci, index_key.src, bytes, bytes, Span{{}, index_key, {}})) { ++why_copy; return false; }
    g.indexed = true, g.index_count = call.count, g.first_index = call.start_index, g.base_vertex = call.base_vertex;
    g.index_view = {ci->copy.Ref(), ci->bytes, index_key.is32 ? plume::RenderFormat::R32_UINT : plume::RenderFormat::R16_UINT};
  } else {
    g.vertex_count = call.count, g.first_vertex = call.start_vertex;
  }
  g.whole_base = u32(base), g.whole = true;
  ++made;
  if (mesh) MeshObjectKeep(call, probe, layout, layout_hash, vs, shader_strides, u32(base), 0, keys, copies, ci, index_key, (g_mesh_word & kMsAnyPart) != 0);
  return true;
}
// The range objects: only that each part of a buffer has a hash of its own, the same at each of its draws.
typedef std::vector<uint64_t> PartKey;
static std::map<PartKey, u32> part_hashes[2];
static std::map<u32, PartKey> hash_parts[2];
static u32 range_asks, range_shared;
static bool RangeObjectFind(const DrawCall &call, const ShaderRecord &vs, const u32 *strides, const HostVertexLayout &layout, uint64_t, u32 base, const u32 (&words)[kMeshStreams][4], u32 n,
                            u32 h, const d3d::IndexBuffer *, RangeAsk) {
  const int way = (g_mesh_word & kMsAnyPart) != 0;
  PartKey key{uint64_t(&vs), uint64_t(&layout), uint64_t(base) << 32 | call.count, uint64_t(call.start_index) << 1 | call.indexed};
  for (u32 i = 0; i < n; ++i) key.push_back(uint64_t(words[i][0]) << 32 | words[i][1]), key.push_back(uint64_t(words[i][2]) << 32 | words[i][3]);
  if (way && call.indexed) key.push_back(g_ib_va);
  Check(part_hashes[way].try_emplace(key, h).first->second == h, "a part's range object by the same hash at each draw");
  range_shared += hash_parts[way].try_emplace(h, key).first->second != key;
  ++range_asks;
  return false;
}
'''

MAIN = r'''
int main(int argc, char **argv) {
  const bool mixed = !std::strcmp(argv[1], "mixed"), any = !std::strcmp(argv[1], "any");
  const uint64_t base_word = kMsQuick | kMsDynamic | kMsEndsQuick | kMsRangeObjects | kMsWholeWait | kMsReproveByObject | kMsBindWords | kMsTwoWay | kMs16k | kMsAskNext | kMsDropStamps | kMsGeoQuick | @EXTRA@;
  const auto word = [&](bool part) { return base_word | (rnd() % 8 ? kMsTwoPages : 0) | (rnd() % 8 ? kMsPartsHint : 0) | (rnd() % 8 ? kMsProveHere : 0) | (part ? kMsAnyPart | (rnd() % 2 ? kMsAnyPartVerify : 0) @PART@ : 0); };
  g_mesh_word = word(any || mixed);
  std::memset(g_groups, 1, sizeof(g_groups));
  HostVertexLayout layouts[4];
  for (int i = 0; i < 4; ++i)
    for (u32 s : {0u, u32(1 + i % 3), 5u})
      if (s == 0 || (s != 5u && i) || i > 2) layouts[i].used_mask |= 1u << s, layouts[i].streams[s] = {true, 16u + 4u * i};
  HostVertexLayout four = layouts[3];  // (one stream too many for an object)
  four.used_mask |= 1u << 11, four.streams[11] = {true, 12};
  ShaderRecord shaders[3] = {{11}, {12}, {13}};
  u32 strides[2][16] = {{}, {}};
  for (u32 s = 0; s < 16; ++s) {
    for (u32 i = 0; i < 3; ++i) shaders[i].bound_strides[s] = 12 + 8 * i;
    strides[1][s] = s % 2 ? 0u : 28u;
  }
  struct Mesh { u32 words[16][3]; u8 stride[16]; u32 ib; const HostVertexLayout *layout; int vs, strides; std::vector<DrawCall> parts; };
  const auto random_mesh = [&] {
    Mesh m{};
    m.layout = rnd() % 40 ? &layouts[rnd() % 4] : &four, m.vs = rnd() % 3, m.strides = rnd() % 8 == 0;
    const bool dynamic = rnd() % 8 == 0;
    u32 least = UINT32_MAX;
    for (u32 left = m.layout->used_mask; left; left &= left - 1) {
      const u32 s = u32(std::countr_zero(left));
      const u32 page = dynamic ? 2 + rnd() % 900 : 1100 + rnd() % 2800;
      m.stride[s] = rnd() % 6 ? u8(8 + 4 * (rnd() % 8)) : u8(0);
      m.words[s][0] = page * 4096 + (rnd() % 1024) * 4 + 3, m.words[s][1] = (1000 + (rnd() % 30000)) * 4 + rnd() % 4, m.words[s][2] = 0x4000 + rnd() % 100;
      least = std::min(least, (m.words[s][1] & ~3u) / StrideOf(shaders[m.vs], strides[m.strides], m.stride[s], s));
    }
    headers.push_back(std::make_unique<d3d::IndexBuffer>());
    m.ib = u32(headers.size());
    d3d::IndexBuffer &h = *headers.back();
    h.resource.Common = rnd() % 4 | (rnd() % 4 == 0 ? d3d::kIndexBufferCommon32Bit : 0u), h.Address = (1100 + rnd() % 2800) * 4096 + rnd() % 2048 * 2, h.Size = 2000 + 2 * (rnd() % 20000);
    const u32 total = h.Size / ((h.resource.Common & d3d::kIndexBufferCommon32Bit) ? 4u : 2u);
    const bool indexed = rnd() % 5 != 0;
    for (int i = 0, n = 1 + rnd() % 8; i < n; ++i) {
      DrawCall c;
      c.indexed = indexed, c.primitive = rnd() % 30 ? 4 : kQuadList;
      c.count = 3 + rnd() % 300;
      if (indexed) {
        c.base_vertex = rnd() % 2 ? 0 : i32(rnd() % least), c.start_index = rnd() % (total - c.count + 1);
        if (rnd() % 24 == 0) c.start_index = total - c.count + (rnd() % 3);      // the last that fits, or one too far
        if (rnd() % 40 == 0) c.count = total + (rnd() % 3) - 1, c.start_index = rnd() % 2;
        if (rnd() % 40 == 0) c.base_vertex = i32(least - 1 + rnd() % 3);
        if (rnd() % 60 == 0) c.base_vertex = -1 - i32(rnd() % 5);
        if (rnd() % 60 == 0) c.start_index = UINT32_MAX - rnd() % 4;
      } else {
        c.start_vertex = rnd() % least;
        if (rnd() % 24 == 0) c.start_vertex = least - 1 + rnd() % 3;
      }
      m.parts.push_back(c);
    }
    return m;
  };
  std::vector<Mesh> meshes;
  for (int i = 0; i < 120; ++i) meshes.push_back(random_mesh());
  for (int i = 0; i < 40; ++i) {  // the same vertices with other indices, the same buffers with another shader
    Mesh m = meshes[rnd() % 120], other = random_mesh();
    if (rnd() % 2) m.ib = other.ib; else m.vs = (m.vs + 1) % 3;
    meshes.push_back(m);
  }
  u8 device[12704] = {};
  const auto put = [&](u32 at, u32 v) { v = __builtin_bswap32(v); std::memcpy(device + at, &v, 4); };
  u32 drawn = 0, whole = 0, outside = 0, not_there = 0, kinds = 0;
  const auto draw = [&](const Mesh &m, const DrawCall &call) {
    for (u32 left = m.layout->used_mask; left; left &= left - 1) {
      const u32 s = u32(std::countr_zero(left)), at = d3d::kFirstVertexFetchIndex + d3d::StreamFetchIndex(s);
      put(1152 + at * 8, m.words[s][0]), put(1156 + at * 8, m.words[s][1]), put(d3d::kDeviceOffsetStreamSources + s * 4, m.words[s][2]);
      device[d3d::kDeviceOffsetStreamStrides + s] = m.stride[s];
    }
    put(d3d::kDeviceOffsetIndexBuffer, m.ib);
    g_ib_va = m.ib;
    const GuestDevice d(device);
    const uint64_t layout_hash = 1000 + (m.layout - layouts);
    Geometry g;
    CachedStream *copies[kMaxVertexStreams] = {};
    g_mesh_binds_valid = false;
    const u32 no_copy = why_copy, gated = u32(g_dynamic_gated) + g_gated_by_long;
    bool waits = false;  // a stream of a buffer noted lately
    for (u32 left = m.layout->used_mask; left && DynamicEndsLive(); left &= left - 1) {
      const u32 at = d3d::kFirstVertexFetchIndex + d3d::StreamFetchIndex(u32(std::countr_zero(left)));
      waits |= DynamicEndGated(FetchEnd(d.VertexFetchWord(at, 0), d.VertexFetchWord(at, 1)));
    }
    const bool got = WholeGeometryLocked(d, call, shaders[m.vs], strides[m.strides], *m.layout, layout_hash, g, copies);
    ++drawn;
    // What the draw's own keys say.
    const u32 base = call.indexed ? u32(call.base_vertex) : call.start_vertex;
    bool inside = i32(base) >= 0;
    for (u32 left = m.layout->used_mask; left; left &= left - 1) {
      const u32 s = u32(std::countr_zero(left));
      const StreamSource src = GetStreamSource(d, call, shaders[m.vs], strides[m.strides], s);
      inside &= base < src.vertex_count;
      if (!got) continue;
      const StreamKey key{src.data, layout_hash, s, src.stride, src.vertex_count, src.endian};
      const auto it = g_stream_cache.find(key);
      if (!Check(it != g_stream_cache.end() && copies[s] == &it->second && it->second.copy, "a stream's copy is its key's")) continue;
      const Span &sp = spans.at(it->second.copy.offset);
      Check(sp.alive && sp.stream == key, "a span let go, or another stream's");
      const u32 first = PhysicalOf(key.guest) >> 12;
      for (size_t p = 0; p < sp.holds.size(); ++p) Check(sp.holds[p] >= began[first + p] && sp.holds[p] <= version[first + p], "old vertices");
      if (g_mesh_binds_valid)
        Check(g_mesh_binds[s].buffer == it->second.copy.buffer && g_mesh_binds[s].offset == it->second.copy.offset && g_mesh_binds[s].bytes == it->second.bytes, "a bind is not its copy's span");
    }
    if (call.indexed) {
      const d3d::IndexBuffer &h = *headers[m.ib - 1];
      const bool is32 = (h.resource.Common & d3d::kIndexBufferCommon32Bit) != 0;
      const u32 total = h.Size / (is32 ? 4u : 2u);
      inside &= uint64_t(call.start_index) + call.count <= total;
      if (got) {
        const IndexKey key{AddressPtr(h.Address), total, kWholeIndexPrimitive, h.resource.Common & 3u, is32};
        const auto it = g_index_cache.find(key);
        if (Check(it != g_index_cache.end() && it->second.copy && g.index_view.buffer.ref == it->second.copy.buffer && g.index_view.buffer.offset == it->second.copy.offset &&
                  g.index_view.size == it->second.bytes && (g.index_view.format == plume::RenderFormat::R32_UINT) == is32, "the index view is its key's copy")) {
          const Span &sp = spans.at(it->second.copy.offset);
          Check(sp.alive && sp.index == key, "a span let go, or other indices");
          const u32 first = PhysicalOf(key.src) >> 12;
          for (size_t p = 0; p < sp.holds.size(); ++p) Check(sp.holds[p] >= began[first + p] && sp.holds[p] <= version[first + p], "old indices");
        }
        Check(g.indexed && g.index_count == call.count && g.first_index == call.start_index && g.base_vertex == call.base_vertex, "the draw's own part");
      }
    } else if (got) {
      Check(!g.indexed && g.vertex_count == call.count && g.first_vertex == call.start_vertex, "the draw's own vertices");
    }
    if (got) {
      Check(!waits, "a draw of a buffer rewritten each frame drawn whole");
      Check(inside, "a part outside its buffers drawn whole");
      Check(g.whole && g.whole_base == base, "the base vertex");
      ++whole;
    } else if (call.primitive == kQuadList) ++kinds;
    else if (!inside) ++outside;
    else { ++not_there; Check(why_copy != no_copy || u32(g_dynamic_gated) + g_gated_by_long != gated, "a draw refused though its copies are there"); }
    for (const char *a : ask_ahead::asked)
      Check(a >= reinterpret_cast<char *>(g_mesh_objects) && a < reinterpret_cast<char *>(g_mesh_objects + kMeshEntries), "asked for ahead outside the table");
    ask_ahead::asked.clear();
  };
  const auto kick = [&] { ++g_flush_serial; std::memcpy(began, version, sizeof(began)); if (rnd() % 4 == 0) std::memset(g_groups, 1, sizeof(g_groups)); };
  for (int frame = 0; frame < 4000; ++frame) {
    if (frame % 8 == 0) { g_mesh_word = word(any || (mixed && rnd() % 2)); @SWITCHED@ }
    ++g_stream_cache_frame;
    if (g_stream_cache_frame % 16 == 0) g_stream_mark_flush = g_flush_serial;
    for (u32 p = 2; p < 1000; ++p) Store(p);
    if (rnd() % 4 == 0) Store(1100 + rnd() % 2900);
    if (rnd() % 20 == 0) meshes[rnd() % meshes.size()] = random_mesh();
    if (rnd() % 30 == 0) { auto it = g_stream_cache.begin(); std::advance(it, rnd() % g_stream_cache.size()); Drop(it->second); }
    if (rnd() % 30 == 0 && g_index_cache.size()) { auto it = g_index_cache.begin(); std::advance(it, rnd() % g_index_cache.size()); Drop(it->second); }
    for (int pass = 0; pass < 3; ++pass) {
      for (const Mesh &m : meshes) {
        if (rnd() % 3) continue;
        for (const DrawCall &c : m.parts) {
          if (rnd() % 4 == 0) continue;
          draw(m, c);
          if (rnd() % 24 == 0) {  // the same draw but for one thing, and the draw itself again
            Mesh v = m;
            DrawCall w = c;
            const u32 s = u32(std::countr_zero(m.layout->used_mask));
            switch (rnd() % 10) {
            case 0: v.vs = (v.vs + 1) % 3; break;
            case 1: v.strides ^= 1; break;
            case 2: v.layout = &layouts[rnd() % 4]; break;
            case 3: v.words[s][0] += 4; break;
            case 4: v.words[s][1] -= 4; break;
            case 5: v.words[s][2] ^= 0x100; break;
            case 6: v.stride[s] += 4; break;
            case 7: v.ib = meshes[rnd() % meshes.size()].ib; break;
            case 8: w.indexed = !w.indexed; break;
            case 9: { d3d::IndexBuffer &h = *headers[m.ib - 1]; const u32 which = rnd() % 3; if (which == 0) h.Size = h.Size + 4; else if (which == 1) h.Address = h.Address + 2; else h.resource.Common = h.resource.Common ^ 1; }
            }
            if (w.indexed || !c.indexed) draw(v, w); else { w.start_vertex = u32(std::max(0, c.base_vertex)); draw(v, w); }
            draw(m, c);
          }
          if (rnd() % 16 == 0) {  // a recorded draw between two plain ones of the same mesh
            g_draw_resources = reinterpret_cast<const DrawResources *>(device);
            Geometry g;
            CachedStream *copies[kMaxVertexStreams] = {};
            WholeGeometryLocked(GuestDevice(device), c, shaders[m.vs], strides[m.strides], *m.layout, 1000 + (m.layout - layouts), g, copies);
            g_draw_resources = nullptr;
            draw(m, c);
          }
          if (rnd() % 200 == 0) Store(PhysicalOf(AddressPtr(m.words[0][0])) >> 12);  // another thread's store in the middle of the mesh
          if (rnd() % 400 == 0) kick();
          if (rnd() % 1500 == 0) {  // a copy let go within the interval, one of this mesh's
            const u32 s = u32(std::countr_zero(m.layout->used_mask));
            for (auto &[key, copy] : g_stream_cache)
              if (key.guest == physical + (m.words[s][0] & ~3u) && key.stream == s) Drop(copy);
          }
          if (rnd() % 800 == 0) {  // the game writes the index buffer object anew
            d3d::IndexBuffer &h = *headers[m.ib - 1];
            h.Address = (1100 + rnd() % 2800) * 4096, h.Size = 2000 + 2 * (rnd() % 20000), h.resource.Common = rnd() % 4;
          }
          if (rnd() % 800 == 0) NoteDynamicEnd(FetchEnd(m.words[0][0], m.words[0][1]));  // its buffer waits for its copy from here on
          if (rnd() % 1000 == 0) g_pending = !g_pending;
        }
      }
      if (rnd() % 4 == 0) g_pending = 0;
      kick();
    }
  }
  std::printf("%s: %u draws, %u whole (%u by the short way, %u of them of the object of the draw before), %u proven anew, %u made; not: %u outside their buffers, %u copies not there, %u kinds; "
              "%u gated; %u verified, %u differ; %u range objects asked for, %u hashes shared: %s\n", argv[1], drawn, whole, g_shared_marks.mesh_hits, g_seldom.mesh_same, g_shared_marks.mesh_proven, made, outside,
              not_there, kinds, u32(g_dynamic_gated), g_seldom.any_part_verified, g_seldom.any_part_differ, range_asks, range_shared, bad ? "FAILED" : "ok");
  Check(whole > drawn / 2 && g_shared_marks.mesh_hits > whole / 8 && outside > 1000 && g_dynamic_gated > 1000 && !g_seldom.any_part_differ && range_asks > 1000 && range_shared < 20 && recorded_draws > 10000, "enough of each");
  Check(!(any || mixed) || (g_seldom.mesh_same > 100000 && g_seldom.any_part_verified > 10000), "parts of the draw's before");
  @COUNTS@
  return bad != 0;
}
'''


def sources():
    bad = []
    if places != 2:
        bad.append('the table\'s place is made elsewhere too (%d)' % places)
    if S.count('kMeshAnyPart') < 6 or 'bit(kMsAnyPart, REXCVAR_GET(renut_mesh_any_part) && ab != 4700 && !(w & kMsSparse));' not in S:
        bad.append('renut_mesh_any_part\'s switch is not as it was')
    if S.count('MeshHashBegin(') != 3:
        bad.append('a mesh object\'s hash is begun elsewhere too, or not by MeshProbeMake and MeshKeyStreams both')
    if taken != 1 or not re.search(r'\nbool WholeGeometryTry\([^{]*\{[^;]*;[^\n]*\n  g_mesh_last\.object = nullptr;', S) or len(re.findall(r'\bWholeGeometryTry\((?!const)', S)) != 1:
        bad.append('the long way does not forget the last draw\'s object first')
    if len(re.findall(r'\bg_mesh_binds\[[^\]]*(?:\[i\])?\] = ', S)) != 3:
        bad.append('the spans are written elsewhere too')
    if len(re.findall(r'\bGeometryObjectsQuick\((?!const)', S)) != 1 or '{\n    g_mesh_last.object = nullptr;  // renut_mesh_same_buffers: its spans go into g_mesh_binds too\n    return GeometryObjectsQuick(' not in S:
        bad.append('a recorded draw does not forget the last draw\'s object first')
    if 'bit(kMsSameBuffers, (w & kMsAnyPart) && (w & kMsQuick) && REXCVAR_GET(renut_mesh_same_buffers) && ab != 4701);\n  g_mesh_last.object = nullptr;' not in S:
        bad.append('renut_mesh_same_buffers\' switch is not as it was')
    return bad


def main():
    wrong = sources()
    for b in wrong:
        print('WRONG:', b)
    if wrong:
        return 1
    cxx = shutil.which('clang++') or 'C:/devkitPro/msys2/clang64/bin/clang++.exe'
    if not os.path.exists(cxx):
        print('no host C++ compiler: skipped')
        return 0
    text = HEAD + ends + 'static u32 g_ib_va;\n' + code.replace('@LONG@', LONG).replace('struct MeshProbe {', 'MeshObject *g_mesh_objects = new MeshObject[kMeshEntries]();\nstruct MeshProbe {', 1) + MAIN
    text = text.replace('@EXTRA@', '0').replace('@PART@', '| (rnd() % 4 ? kMsSameBuffers : 0)').replace('@SWITCHED@', 'g_mesh_last.object = nullptr;').replace(
        '@COUNTS@', 'std::printf("  %u of them by the buffers of the draw before (renut_mesh_same_buffers)\\n", same_taken);\n'
        '  Check(any || mixed ? same_taken > 100000 : same_taken == 0, "draws of the same buffers");')
    with tempfile.TemporaryDirectory() as t:
        open(t + '/t.cpp', 'w', encoding='utf-8').write(text)
        exe = t + '/t.exe'
        env = dict(os.environ, PATH=os.path.dirname(cxx) + os.pathsep + os.environ['PATH'])
        if subprocess.run([cxx, '-std=c++20', '-O1', '-g', '-w', '-DRENUT_DRAW_HASH_TEST_CRC', '-I', os.path.join(R, 'app/src'), '-o', exe, t + '/t.cpp'], env=env).returncode:
            return 1
        return max(subprocess.run([exe, way], env=env).returncode for way in ('any', 'one', 'mixed'))


sys.exit(main())
