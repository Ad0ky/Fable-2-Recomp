"""banjo_gpu4_convert_ahead and banjo_gpu4_convert_pools (banjo-nx, 2026-12-30, GPU time): the exported vertex streams of all draws, converted at the
first draw that reads one.

The renderer's own memo, conversion and guess (cut out of render/draw.cpp, with render/convert_ahead_rule.h) run against a model of the GPU that makes
every dispatch at once and remembers what no wait has settled yet. A game of particle pools exports to some of them each frame, draws them in pieces and
twice, most of them as rings with a gap that is never drawn, changes layouts, exports in the middle of a frame and over a window again, completes slots, and switches the key in between. Every draw's
converted vertices are compared with those of the newest export over its buffer, converted for it alone; reading or writing over anything not
waited for is an error.

  python tools/tests/convert_ahead_test.py [--mutants [--from N] [--to M]]"""
import sys

import handover_share_test as h

WORLD = r'''
#include <algorithm>
#include <bit>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <initializer_list>
#include <memory>
#include <new>
#include <random>
#include <string>
#include <vector>
#include "convert_ahead_rule.h"
#define PLUME_DEKO3D 1
using u8 = uint8_t; using u32 = uint32_t;
static int failures = 0;
#define CHECK(c, ...) do { if (!(c)) { if (++failures <= 6) { std::printf("line %d: %s: ", __LINE__, #c); std::printf(__VA_ARGS__); std::printf("\n"); } } } while (0)
#define RGPU_WARN(...) ((void)0)
#define REXCVAR_GET(x) (g_key_##x)
#define REXCVAR_DEFINE_BOOL(name, ...) static int g_def_##name = Ignore
struct IgnoreCvar { IgnoreCvar &lifecycle(int) { return *this; } operator int() const { return 0; } };
static IgnoreCvar Ignore;
static bool g_key_banjo_gpu4_convert_ahead = true, g_key_banjo_gpu4_convert_pools = true, g_key_banjo_gpu4_convert_ahead_verify = VERIFY, g_key_banjo_renut_diag_no_stream_convert = false, g_key_banjo_renut_convert_reuse = true;
constexpr u32 kFramesInFlight = 2, kMaxVertexStreams = 16, kStreamConvertMaxElements = 8, kStreamConvertTotalElements = 16, kStreamConvertBuffers = 3;
static std::mt19937 rng(4422);
static bool Chance(int n) { return rng() % n == 0; }
static uint64_t g_frame = 10, g_waits = 0, g_switches = 0;
static uint64_t TextureFrameLocked() { return g_frame; }
namespace banjo::renut_gpu { static int g_ab_off_plain = 0; static void NoteWorkloadStreamConvert(u32) {} }
namespace plume {
struct RenderBuffer {
  std::vector<u8> bytes; int id = 0;
  void *map(int, const struct RenderRange *) { return bytes.data(); }
  void unmap() {}
};
struct RenderRange { uint64_t a, b; RenderRange(uint64_t x, uint64_t y) : a(x), b(y) {} };
struct RenderBufferReference { const RenderBuffer *ref = nullptr; uint64_t offset = 0; RenderBufferReference() = default; RenderBufferReference(const RenderBuffer *r, uint64_t o = 0) : ref(r), offset(o) {} };
enum class RenderBufferAccess { READ, WRITE };
struct RenderBufferBarrier { RenderBuffer *buffer = nullptr; RenderBufferAccess a{}; RenderBufferBarrier() = default; RenderBufferBarrier(RenderBuffer *b, RenderBufferAccess x) : buffer(b), a(x) {} };
enum class RenderBarrierStage { COMPUTE, GRAPHICS, COPY };
enum class RenderBufferFlag { HOST_CACHED, VERTEX };
struct RenderBufferDesc { static int ReadbackBuffer(int, RenderBufferFlag) { return 0; } static int DefaultBuffer(int, int) { return 0; } };
constexpr u32 Deko3DGlobalDataInvalidate = 1;
}
static int operator|(int a, plume::RenderBufferFlag) { return a; }
static int StorageBufferFlags() { return 0; }
constexpr u32 DkInvalidateFlags_Image = 2;
struct StreamConvertPush { u32 source, source_offset, dest_offset, vertices, guest_stride_words, host_stride_words, element_count, pad, elements[2 * kStreamConvertMaxElements]; };
// What the GPU has written and no wait has settled.
struct Flying { const plume::RenderBuffer *buffer; uint64_t from, to; };
static std::vector<Flying> g_flying;
static void Settle() { g_flying.clear(); ++g_waits; }
static void Touch(const plume::RenderBuffer *b, uint64_t from, uint64_t to, bool write) {
  CHECK(from <= to && to <= b->bytes.size(), "past the buffer's end: %llu of %zu", (unsigned long long)to, b->bytes.size());
  for (const Flying &f : g_flying) CHECK(f.buffer != b || to <= f.from || f.to <= from, "%s not waited for", write ? "written over what is" : "read what is");
  if (write) g_flying.push_back({b, from, to});
}
static u32 Word(const u8 *p) { u32 w; std::memcpy(&w, p, 4); return w; }
// stream_convert_cs, as far as it matters here: every host word of an element from its guest words, its layout and its type.
static void ConvertVertex(const u8 *guest, u8 *host, const u32 *elements, u32 count) {
  for (u32 e = 0; e < count; ++e) {
    const u32 from = (elements[2 * e] & 0xFF) * 4, to = ((elements[2 * e] >> 8) & 0xFF) * 4, words = (elements[2 * e] >> 19) & 7;
    for (u32 w = 0; w < words; ++w) { const u32 v = Word(guest + from + 4 * w) * 0x9E3779B1u ^ elements[2 * e + 1] ^ (elements[2 * e] >> 16 & 7); std::memcpy(host + to + 4 * w, &v, 4); }
  }
}
static bool InsideWindow(u32 slot, uint64_t from, uint64_t to);
struct Set { const plume::RenderBuffer *at[3]; void setBuffer(u32 i, const plume::RenderBuffer *b) { at[i] = b; } };
static uint64_t g_dispatches = 0, g_converted = 0;
struct Commands {
  StreamConvertPush push; const Set *set = nullptr; bool compute = false, part = false; u32 last_dest = 0;
  template <typename... T> void barriers(T &&...) { Settle(); }
  void setComputePipelineLayout(int *) {}
  void setPipeline(int *) { compute = true; ++g_switches; }
  void setComputeDescriptorSet(Set *s, int) { set = s; }
  void setComputePushConstants(int, const StreamConvertPush *p, int, size_t) { push = *p; }
  void dispatch(u32 x, u32, u32) {
    CHECK(compute && x == (push.vertices * push.element_count + 63) / 64, "a dispatch of %u groups", x);
    ++g_dispatches; g_converted += push.vertices;
    const plume::RenderBuffer *from = set->at[push.source]; plume::RenderBuffer *to = const_cast<plume::RenderBuffer *>(set->at[2]);
    Touch(from, push.source_offset, push.source_offset + uint64_t(push.vertices) * push.guest_stride_words * 4, false);
    CHECK(InsideWindow(push.source, push.source_offset, push.source_offset + uint64_t(push.vertices) * push.guest_stride_words * 4), "read past its window");
    // (More than eight elements: a second dispatch into the same vertices, other words of them.)
    if (!(part && last_dest == push.dest_offset)) Touch(to, push.dest_offset, push.dest_offset + uint64_t(push.vertices) * push.host_stride_words * 4, true);
    part = push.element_count == kStreamConvertMaxElements; last_dest = push.dest_offset;
    for (u32 v = 0; v < push.vertices; ++v)
      ConvertVertex(from->bytes.data() + push.source_offset + v * push.guest_stride_words * 4, to->bytes.data() + push.dest_offset + v * push.host_stride_words * 4, push.elements, push.element_count);
  }
  void copyBufferRegion(plume::RenderBufferReference to, plume::RenderBufferReference from, uint64_t size) {
    Touch(from.ref, from.offset, from.offset + size, false);
    std::memcpy(const_cast<plume::RenderBuffer *>(to.ref)->bytes.data() + to.offset, from.ref->bytes.data() + from.offset, size);
  }
};
namespace plume { using RenderCommandList = Commands; }
struct VideoState {
  std::unique_ptr<int> stream_convert_pipeline = std::make_unique<int>(1), stream_convert_layout = std::make_unique<int>(1);
  std::unique_ptr<Set> stream_convert_set; const plume::RenderBuffer *stream_convert_set_buffers[3] = {};
  std::unique_ptr<plume::RenderBuffer> memexport_buffer[2], exported_streams[2]; uint64_t exported_streams_capacity[2] = {}, exported_streams_used[2] = {};
  u32 frame = 0; Commands *command_list = nullptr;
};
static VideoState g_state; static Commands g_commands;
static VideoState &State() { return g_state; }
static std::vector<std::unique_ptr<plume::RenderBuffer>> g_retired[2];  // alive until the slot's work is done
static int g_ids = 0;
static bool EnsureBuffer(std::unique_ptr<plume::RenderBuffer> &b, uint64_t &capacity, uint64_t size, int, const char *) {
  if (b && capacity >= size) return true;
  if (b) g_retired[g_state.frame].push_back(std::move(b));
  b = std::make_unique<plume::RenderBuffer>(); b->id = ++g_ids; capacity = size; b->bytes.resize(capacity);
  for (u8 &x : b->bytes) x = u8(rng());
  return true;
}
struct Video { template <typename T> static void RetireLocked(T &&t) { auto gone = std::move(t); } };
namespace detail { static std::unique_ptr<Set> CreateStreamConvertSet(VideoState &) { return std::make_unique<Set>(); } }
static struct { const void *pipeline, *framebuffer; } g_bound;
namespace gpu_profile { static u32 Label(const char *) { return 0; } static void Mark(VideoState &, u32) {} }
namespace sasrt::gpu_round { enum K { kConvertMemoKeep, kConvertLead, kConvertLeadData, kConvertTail, kConvertTailNoImage }; static bool g_on[5] = {true, true, true, true, true}; static bool On(K k) { return g_on[k]; } static void Count(K) {} }
static uint64_t g_buffer_waits = 0;
namespace banjo::renut_gpu::record { static uint64_t BufferWaits(Commands *) { return g_buffer_waits; } static void BufferWait(Commands *, u32, bool counts) { Settle(); g_buffer_waits += counts; } }
static struct { Commands *cmd = nullptr; uint64_t waits = 0; } g_sasrt_export_write;
static bool IsDeko3DSw() { return true; } static bool SasrtExpNoChainWaits() { return false; } static int SasrtOrderEvery() { return 0; } static void SasrtOrderToken(const std::string &) {}
struct Targets { u32 width, height; }; static const Targets *g_handover_targets = nullptr;
namespace fmt { template <typename... T> std::string format(T &&...) { return {}; } }
// The draw as the conversion asks about it: a few streams, each a piece of a pool in a layout.
struct Pool { u32 base, size, stride, gap; std::vector<u8> newest; };
struct Layout { u32 host_stride, count, elements[2 * kStreamConvertTotalElements]; };
struct Reads { const Pool *pool; const Layout *layout; u32 shift; };  // (from the pool's byte 'shift' on)
struct GuestDevice { Reads reads[kMaxVertexStreams]; u32 VertexFetchWord(u32 f, u32 w) const { const Reads &r = reads[f - 64]; return w ? (r.pool->size - r.shift) | 2u : (r.pool->base + r.shift) | 3u; } };
struct DrawCall {}; struct ShaderRecord {};
struct VertexDeclarationRecord { struct { u32 used_mask = 0; } layout; };
struct Geometry { u32 first_vertex, vertex_range; };
struct GpuStreams { plume::RenderBufferReference ref[kMaxVertexStreams]; u32 bytes[kMaxVertexStreams] = {}; };
namespace d3d { constexpr u32 kFirstVertexFetchIndex = 64; static u32 StreamFetchIndex(u32 s) { return s; } }
constexpr u32 kExportAnswerFetch = 0;
static uint64_t g_export_generation = 1, g_sasrt_export_rebuilds = 0, g_sasrt_window_rewrites = 0;
'''

BETWEEN = r'''
static bool InsideWindow(u32 slot, uint64_t from, uint64_t to) { for (const PendingExport &p : g_exports[slot].pending) if (from >= p.offset && to <= p.offset + p.size) return true; return false; }
static bool AnyPendingExports() { return !g_exports[0].pending.empty() || !g_exports[1].pending.empty(); }
static u32 PendingExportSlotsMemo(u32, u32 base, u32 size) { u32 m = 0; for (u32 s = 0; s < 2; ++s) for (const PendingExport &p : g_exports[s].pending) if (base < p.base + p.size && p.base < base + size) m |= 1u << s; return m; }
bool FindExportedStream(const GuestDevice &device, const DrawCall &, const ShaderRecord &, const u32 *, const VertexDeclarationRecord &, u32 stream, ExportedStream &out) {
  const Reads &r = device.reads[stream];
  if (!FindExportWindow(r.pool->base + r.shift, r.pool->size - r.shift, out.slot, out.offset)) return false;
  out.stride = r.pool->stride; out.host_stride = r.layout->host_stride; out.vertex_count = (r.pool->size - r.shift) / r.pool->stride; out.element_count = r.layout->count;
  std::memcpy(out.elements, r.layout->elements, sizeof(out.elements));
  return true;
}
'''

MAIN = r'''
static std::vector<Pool> g_pools; static std::vector<std::vector<Layout>> g_layouts;
static bool g_calm = false;  // (Town: no draw reads a pool another way)
static uint64_t g_draws = 0, g_streams = 0, g_inside = 0, g_own_missing = 0;
static void Export(Pool &p, bool in_place) {
  VideoState &s = g_state; SlotExports &slot = g_exports[s.frame];
  PendingExport *window = nullptr;
  if (in_place) for (PendingExport &w : slot.pending) if (w.base == p.base) window = &w;
  for (int i = 0, n = 1 + rng() % 5; i < n; ++i) { const u32 at = rng() % (p.size / 4) * 4; const u32 v = rng(); std::memcpy(p.newest.data() + at, &v, 4); }
  uint64_t offset;
  if (window) { offset = window->offset; ++g_sasrt_window_rewrites; }
  else { offset = slot.used; slot.pending.push_back({.base = p.base, .size = p.size, .offset = offset, .owned = p.size}); slot.used += (p.size + 255u) & ~255u; }
  CHECK(slot.used <= s.memexport_buffer[s.frame]->bytes.size(), "the test's own buffer is too small");
  Settle(); ++g_buffer_waits;  // (its seed's barriers)
  Touch(s.memexport_buffer[s.frame].get(), offset, offset + p.size, true);
  std::memcpy(s.memexport_buffer[s.frame]->bytes.data() + offset, p.newest.data(), p.size);
  g_sasrt_export_write = {&g_commands, g_buffer_waits};
  ++g_export_generation;
}
static void Complete(u32 slot) {
  if (ConvertAheadCheckedLocked(slot)) ConvertAheadCheckDoneLocked(slot);
  if (g_exports[slot].pending.empty()) return;
  g_exports[slot].pending.clear(); g_exports[slot].used = 0; ++g_sasrt_export_rebuilds; ++g_export_generation;
}
static void Draw(const std::vector<int> &pools, u32 first, u32 count) {
  GuestDevice device{}; VertexDeclarationRecord d; std::vector<const Layout *> layouts;
  for (size_t i = 0; i < pools.size(); ++i) { const u32 at = u32(i) * 3 % kMaxVertexStreams; device.reads[at] = {&g_pools[pools[i]], &g_layouts[pools[i]][!g_calm && Chance(12) ? 1 : 0], !g_calm && Chance(25) ? 4 + 4 * (rng() % 3) : 0}; d.layout.used_mask |= 1u << at; }
  static GpuStreams out; out = GpuStreams{};
  g_commands.compute = false;
  const uint64_t batches = g_convert_ahead_counts.batches, alone = g_convert_ahead_counts.alone;
  CHECK(ConvertExportedStreamsLocked(g_state, device, {}, {}, nullptr, d, {first, count}, out), "no memory");
  ++g_draws;
  g_own_missing += g_convert_ahead_counts.batches != batches && g_convert_ahead_counts.alone != alone;
  for (u32 left = d.layout.used_mask; left; left &= left - 1) {
    const u32 at = u32(std::countr_zero(left)); const Pool &p = *device.reads[at].pool; const Layout &l = *device.reads[at].layout; const u32 shift = device.reads[at].shift;
    u32 slot; uint64_t offset; const u32 all = (p.size - shift) / p.stride;
    if (!FindExportWindow(p.base, p.size, slot, offset) || first >= all) { CHECK(!out.bytes[at], "vertices from nowhere"); continue; }
    const u32 n = std::min(count, all - first);
    CHECK(out.bytes[at] == n * l.host_stride && out.ref[at].ref, "%u bytes, not %u vertices of %u", out.bytes[at], n, l.host_stride);
    if (!out.ref[at].ref) continue;
    Touch(out.ref[at].ref, out.ref[at].offset, out.ref[at].offset + out.bytes[at], false);
    g_inside += out.ref[at].offset % 256 != 0;
    std::vector<u8> want(l.host_stride), got(l.host_stride);
    for (u32 v = 0; v < n; ++v) {
      std::fill(want.begin(), want.end(), 0); std::fill(got.begin(), got.end(), 0);
      ConvertVertex(p.newest.data() + shift + size_t(first + v) * p.stride, want.data(), l.elements, l.count);
      const u8 *has = out.ref[at].ref->bytes.data() + out.ref[at].offset + size_t(v) * l.host_stride;
      for (u32 e = 0; e < l.count; ++e) { const u32 to = (l.elements[2 * e] >> 8 & 0xFF) * 4, bytes = (l.elements[2 * e] >> 19 & 7) * 4; std::memcpy(got.data() + to, has + to, bytes); }
      if (want != got) { CHECK(false, "vertex %u of a draw from %u", v, first); break; }
    }
    ++g_streams;
  }
}
static void Pool_(int i) {
  const bool as_before = i && !g_calm && Chance(3);  // (the same layout as the pool before it: only the window tells them apart)
  Pool p; p.stride = as_before ? g_pools[i - 1].stride : (4 + rng() % 12) * 4; p.base = 0x10000u + u32(i) * 0x8000u; p.size = p.stride * (20 + rng() % 200);
  p.gap = Chance(4) ? 0 : p.size / p.stride / (Chance(6) ? 2 : 20) + 1;  // (as the game: 250 of 5,250; one in six more than half)
  p.newest.resize(p.size); for (u8 &x : p.newest) x = u8(rng());
  std::vector<Layout> two(2);
  for (Layout &l : two) {  // (the second: the same bytes read another way)
    l = {}; l.count = 1 + rng() % (Chance(6) ? 12 : 5); u32 to = 0;
    for (u32 e = 0; e < l.count; ++e) { const u32 words = 1 + rng() % 4, from = rng() % (p.stride / 4 - words + 1); l.elements[2 * e] = from | to << 8 | (rng() % 4) << 16 | words << 19; l.elements[2 * e + 1] = rng() & 0x3FFFFF; to += words; }
    l.host_stride = to * 4;
  }
  if (const u32 as = rng() % 3) { two[1] = two[0]; if (as == 1) two[1].elements[1] ^= 1; else two[1].host_stride += VERIFY ? 0 : 4; }  // (all the same but one element's type, or the host stride: the program's own has no gaps, and the verify compares whole vertices)
  if (as_before) two = g_layouts[i - 1];
  g_pools.push_back(std::move(p)); g_layouts.push_back(std::move(two));
}
// The list by itself: what it must keep apart, and how much of it.
static void Lists_() {
  using S = renut::gpu::convert_ahead::Stream<4>; using L = renut::gpu::convert_ahead::List<4>;
  static L l; const S a{100, 640, 16, 32, 1, {1, 2, 0, 0}, 10, 20, 0}; S b = a;
  l.Read(a); b.first = 5, b.end = 12; l.Read(b);
  CHECK(l.count == 1 && l.at[0].first == 5 && l.at[0].end == 20 && l.at[0].read == 17, "one stream's draws");
  CHECK(renut::gpu::convert_ahead::Worth(l.at[0], false) && renut::gpu::convert_ahead::Worth(l.at[0], true), "all of it read"); b.first = 30, b.end = 31; l.Read(b);
  CHECK(!renut::gpu::convert_ahead::Worth(l.at[0], false) && renut::gpu::convert_ahead::Worth(l.at[0], true), "a hole in it");
  b.first = 40, b.end = 41; l.Read(b); CHECK(renut::gpu::convert_ahead::Worth(l.at[0], true), "19 of 36 read"); b.first = 43, b.end = 44; l.Read(b);
  CHECK(l.at[0].read == 20 && renut::gpu::convert_ahead::Worth(l.at[0], true), "20 of 39 read"); b.first = 46, b.end = 47; l.Read(b);
  CHECK(l.at[0].read == 21 && l.at[0].end - l.at[0].first == 42 && renut::gpu::convert_ahead::Worth(l.at[0], true), "half read"); b.first = 49, b.end = 50; l.Read(b);
  CHECK(!renut::gpu::convert_ahead::Worth(l.at[0], true), "22 of 45 read");
  b = a; b.elements[1] = 3; l.Read(b); CHECK(l.count == 2, "another type");
  b = a; b.element_count = 2; l.Read(b); CHECK(l.count == 3, "one element more");
  for (u32 i = 0; i < 40; ++i) { b = a; b.base = 1000 + i; l.Read(b); }
  CHECK(l.count == L::kMost && l.at[L::kMost - 1].base == 1000 + L::kMost - 4, "a list that is full keeps what it has");
}
// Showdown Town as the console's log has it (sasrt_gpu_diag_export_order): eight pools exported before the scene, each then drawn as a ring in two pieces
// with a gap that nobody draws. Sizes a tenth of the game's. Per frame of a kind of half: how many streams of draws were found, waits and dispatches.
static void Town() {
  static const u32 kLive[8] = {500, 500, 500, 100, 100, 62, 14, 10}, kGap[8] = {25, 25, 25, 5, 5, 3, 2, 1};
  g_pools.clear(); g_layouts.clear(); g_calm = true;
  for (int i = 0; i < 8; ++i) { Pool_(i); Pool &p = g_pools[i]; p.stride = 64; p.base = 0x100000u + u32(i) * 0x10000u; p.gap = kGap[i]; p.size = p.stride * (kLive[i] + kGap[i]); p.newest.assign(p.size, u8(i)); }
  for (int kind = 0; kind < 3; ++kind) {
    banjo::renut_gpu::g_ab_off_plain = kind == 0 ? 0 : kind == 1 ? 4422 : 4425;
    uint64_t waits = 0, dispatches = 0, found = 0, asked = 0;
    for (u32 f = 0; f < 23; ++f) {
      VideoState &s = g_state; ++g_frame; s.frame ^= 1;
      Settle(); Complete(s.frame); g_retired[s.frame].clear(); s.exported_streams_used[s.frame] = 0;
      for (Pool &p : g_pools) Export(p, false);
      const ConvertAheadCounts c = g_convert_ahead_counts; const uint64_t w = g_waits, d = g_dispatches;
      for (int i = 0; i < 8; ++i) { const u32 cut = 1 + (g_frame * 7 + i) % (kLive[i] - 1); Draw({i}, 0, cut); Draw({i}, cut + kGap[i], kLive[i] - cut); }
      if (f < 3) continue;  // (the first frame of a kind has nothing to go by)
      waits += g_waits - w; dispatches += g_dispatches - d; found += g_convert_ahead_counts.answers - c.answers; asked += 16;
      if (ConvertAheadCheckedLocked(s.frame)) ConvertAheadCheckCopyLocked(s);
    }
    std::printf("  town, %s: %.2f waits, %.2f dispatches a frame, %.1f %% of the draws' streams found\n", kind == 0 ? "all at the first" : kind == 1 ? "each at its draw" : "A/B 4425 off", waits / 20.0, dispatches / 20.0, 100.0 * double(found) / double(asked));
    if (VERIFY) continue;
    if (kind == 0) CHECK(found == asked && waits == 2 * 20, "the town's pools are not all converted in one go");
    if (kind == 1) CHECK(!found && waits >= 16 * 20, "the town without the key");
    if (kind == 2) CHECK(found * 8 == asked, "the console found one pool of eight: 12.7 to 14.3 %%");
  }
}
int main() {
  Lists_();
  for (int i = 0; i < 30; ++i) Pool_(i);
  for (auto &b : g_state.memexport_buffer) { b = std::make_unique<plume::RenderBuffer>(); b->id = ++g_ids; b->bytes.resize(4 << 20); }
  g_state.command_list = &g_commands;
  uint64_t waits[3] = {}, dispatches[3] = {}, converted[3] = {}, answers[3] = {}, asked[3] = {}, frames = FRAMES;
  std::vector<int> live = {0, 1, 2, 3, 4};
  for (uint64_t f = 0; f < frames; ++f) {
    g_frame += Chance(40) ? 2 : 1;
    static const int kOff[] = {0, 4422, 4425};
    if (f % 16 == 0) banjo::renut_gpu::g_ab_off_plain = kOff[f / 16 % 3];
    if (f % 200 == 199) for (bool &on : sasrt::gpu_round::g_on) on = !Chance(4);
    const int off = int(f / 16 % 3);
    VideoState &s = g_state;
    s.frame ^= 1;
    Settle(); Complete(s.frame); g_retired[s.frame].clear(); s.exported_streams_used[s.frame] = 0;
    if (Chance(30)) Complete(s.frame ^ 1);
    if (Chance(60)) { live.clear(); for (int i = 0, n = 1 + rng() % (Chance(5) ? 28 : 7); i < n; ++i) live.push_back(int(rng() % g_pools.size())); }
    const uint64_t w0 = g_waits, d0 = g_dispatches, c0 = g_converted, a0 = g_convert_ahead_counts.answers, l0 = g_convert_ahead_counts.alone;
    uint64_t exported = 0;
    for (int p : live) if (!Chance(5)) Export(g_pools[p], false), ++exported;
    const int tiles = f / 48 % 4 == 0 ? 2 : 1;  // (the game's two tiles are drawn in one mostly: banjo_renut_tile_twin_merge)
    for (int tile = 0; tile < tiles; ++tile)
      for (size_t i = 0; i < live.size(); ++i) {
        const Pool &p = g_pools[live[i]]; const u32 all = p.size / p.stride, ring = u32(f * 7) % (all - p.gap);
        if (Chance(80)) Export(g_pools[live[rng() % live.size()]], Chance(2)), ++exported;
        std::vector<int> streams{live[i]};
        if (Chance(10)) streams.push_back(live[rng() % live.size()]);
        if (Chance(20)) { Draw(streams, 0, 3); Draw(streams, all - 3, 3); continue; }  // the two ends alone
        if (ring) Draw(streams, 0, ring);
        Draw(streams, ring + p.gap, all - ring - p.gap + (Chance(9) ? 5 : 0));
        if (Chance(50)) Draw(streams, all + rng() % 3, 4);
        if (Chance(150)) { Settle(); Complete(s.frame ^ 1); }
      }
    if (Chance(200)) { Settle(); Complete(s.frame); }  // (a draw that must wait for the frame's own exports)
    waits[off] += g_waits - w0 - exported; dispatches[off] += g_dispatches - d0; converted[off] += g_converted - c0; answers[off] += g_convert_ahead_counts.answers - a0; asked[off] += g_convert_ahead_counts.answers + g_convert_ahead_counts.alone - a0 - l0;
    if (ConvertAheadCheckedLocked(s.frame)) ConvertAheadCheckCopyLocked(s);
  }
  const ConvertAheadCounts &c = g_convert_ahead_counts;
  std::printf("%llu frames, %llu draws, %llu converted streams compared, %llu of them from the middle of a longer one\n", (unsigned long long)frames, (unsigned long long)g_draws, (unsigned long long)g_streams, (unsigned long long)g_inside);
  static const char *kWay[] = {"all at the first", "each at its draw", "without a gap at the first (A/B 4425 off)"};
  for (int off = 0; off < 3; ++off)
    std::printf("  %s: %.2f waits, %.2f dispatches, %.0f vertices converted a frame; %.0f %% found\n", kWay[off], double(waits[off]) / (frames / 3), double(dispatches[off]) / (frames / 3), double(converted[off]) / (frames / 3), 100.0 * double(answers[off]) / double(asked[off] ? asked[off] : 1));
  std::printf("  left out: %llu with too much unread, %llu without a window\n", (unsigned long long)c.holes, (unsigned long long)c.gone);
  std::printf("  %llu batches of %llu streams, %llu read by no draw; %llu of %llu streams of draws found there; verify: %llu compared, %llu differ\n", (unsigned long long)c.batches, (unsigned long long)c.streams, (unsigned long long)c.unread, (unsigned long long)c.answers, (unsigned long long)(c.answers + c.alone), (unsigned long long)c.checked, (unsigned long long)c.differ);
  CHECK(g_inside > g_streams / 20 && c.batches > frames / 4 && c.unread > 0 && c.alone > 0, "too little looked at");
  CHECK(!c.differ && (!VERIFY || c.checked > frames), "the verify");
  if (!VERIFY) CHECK(waits[0] * 2 < waits[1] && waits[0] * 4 < waits[2] * 3 && converted[0] < converted[1] * 3 / 2, "nothing saved");
  CHECK(c.holes && c.gone && !answers[1], "a reason never seen");
  CHECK(g_own_missing * 10 < c.batches, "%llu batches without the draw's own stream", (unsigned long long)g_own_missing);
  CHECK(answers[0] * 10 > asked[0] * 7 && answers[0] * asked[2] * 10 > answers[2] * asked[0] * 12, "the guess is seldom right, or as often without the pools");
  Town();
  return failures != 0;
}
'''

MUTANTS = [
    ('rule', 'return skip < count && want', 'return want'),
    ('rule', '  if (bytes % stride)\n    return false;\n', ''),
    ('rule', 'want <= count - skip', 'want <= count'),
    ('rule', 'a.element_count == s.element_count &&', 'a.element_count >= 0 &&'),
    ('rule', '          std::memcmp(a.elements, s.elements, sizeof(uint32_t) * std::min(2 * s.element_count, kWords)) == 0', '          true'),
    ('rule', 'a.end = std::max(a.end, s.end);', ''),
    ('rule', '    if (count == kMost)\n      return;\n', '    if (count == kMost)\n      --count;\n'),
    ('rule', 's.end - s.first <= (holes ? 2 * s.read : s.read)', 'true'),
    ('rule', '(holes ? 2 * s.read : s.read)', 's.read'),
    ('rule', '(holes ? 2 * s.read : s.read)', '2 * s.read'),
    ('rule', '(holes ? 2 * s.read : s.read)', '(holes ? s.read + s.read / 2 : s.read)'),
    ('draw', 'if (e.slot != job.src.slot || e.stride', 'if (e.stride'),
    ('draw', '|| e.host_stride != job.src.host_stride || e.element_count', '|| e.element_count'),
    ('draw', '    if (std::memcmp(e.elements, job.src.elements, sizeof(e.elements)) == 0)\n      return &e;', '    return &e;'),
    ('draw', 'hit->dest_offset + uint64_t(skip) * job.src.host_stride', 'hit->dest_offset'),
    ('draw', 'job.count = p.end - p.first;\n    total', 'job.count = p.end;\n    total'),
    ('draw', '    total += (uint64_t(job.count) * p.host_stride + 255u) & ~uint64_t(255);\n    g_convert', '    total += uint64_t(job.count) * p.stride;\n    g_convert'),
    ('draw', 'ConvertAheadCountUnread(memo);\n    memo.ahead = false;\n    memo.count = memo.next = 0;', 'ConvertAheadCountUnread(memo);\n    memo.ahead = false;'),
    ('draw', '        if (!hit && !memo.ahead) {\n          memo.ahead = true;', '        if (!hit) {'),
    ('draw', '  list.Read(now);\n', ''),
    ('draw', '  const bool holes = ConvertPoolsOn();', '  const bool holes = false;'),
    ('draw', ' && banjo::renut_gpu::g_ab_off_plain != 4425;', ';'),
    ('draw', '    memo.ahead = false;\n', ''),
    ('draw', '!FindExportWindow(p.base, p.size, job.src.slot, job.src.offset)) {', '!FindExportWindow(p.base, p.size - 4, job.src.slot, job.src.offset) || (job.src.slot ^= 1, false)) {'),
]


# fable2-nx (2026-12-31): what Fable's export guard (fable2_export_owned_part) names; no heap block here: an export's bytes are all its own.
FABLE2 = '''#include "fable2_export_owner_rule.h"
#define RGPU_INFO(...) ((void)0)
static bool LogLimited(uint32_t &n, uint32_t most) { return n++ < most; }
static bool ExportOwnedPartOn() { return false; }
template <typename T> static T *GuestPhysicalPtr(u32) { return nullptr; }'''


def run(draw, rule, frames=6000, verify=False):
    convert = h.between(draw, 'struct ConvertMemo {', '// Stands in for a null vertex declaration: the vertex shader fetches its data')
    parts = ['constexpr int FRAMES = %d;\n#define VERIFY %s\n' % (frames, 'true' if verify else 'false'), WORLD, 'namespace rex::cvar { struct Lifecycle { static constexpr int kInitOnly = 0; }; }\nnamespace renut::gpu {}\nusing namespace renut::gpu;\n',
             FABLE2, h.between(draw, 'struct PendingExport {', '// Port 408 (2026-11-30; Fable 2 NX'),
             h.function(draw, 'bool FindExportWindow('), h.between(draw, 'struct ExportedStream {', '// Whether a draw can read vertex stream'),
             BETWEEN, convert, MAIN]
    return h.program('\n'.join(parts), {'convert_ahead_rule.h': rule, 'fable2_export_owner_rule.h': h.read('fable2_export_owner_rule.h')})


def text_checks(draw):
    """The two draw paths convert before they bind; the checks' copies are made at the list's end and looked at once its slot is done."""
    bad = []
    if draw.count('if (!ConvertExportedStreamsLocked(') != 2:
        bad.append('ConvertExportedStreamsLocked: %d calls, not the two draw paths' % draw.count('if (!ConvertExportedStreamsLocked('))
    flush, done = h.function(draw, 'void FlushExportReadbacksLocked('), h.function(draw, 'void CompleteMemExportsLocked(uint32_t slot)')
    if flush.find('ConvertAheadCheckCopyLocked(State());') < 0 or flush.find('ConvertAheadCheckCopyLocked(State());') > flush.find('if (g_deferred_readbacks.empty())'):
        bad.append('FlushExportReadbacksLocked: the check comes behind its early return')
    if done.find('ConvertAheadCheckDoneLocked(slot);') < 0 or done.find('ConvertAheadCheckDoneLocked(slot);') > done.find('if (exports.pending.empty())'):
        bad.append('CompleteMemExportsLocked: the check comes behind its early return')
    report = h.function(draw, 'std::string ConvertReuseReport()')
    if '+ ahead_line;' not in report or 'ahead.answers' not in report:
        bad.append('ConvertReuseReport: the hit rate is not in the 10 s line')
    return bad


def main():
    draw, rule = h.read('draw.cpp'), h.read('convert_ahead_rule.h')
    bad = text_checks(draw)
    for verify in (False, True):
        status, out = run(draw, rule, verify=verify)
        bad += [out.strip()] if status else []
        print(out.strip())
    if bad:
        print('\n'.join(bad))
        sys.exit('convert_ahead_test: failed')
    if '--mutants' in sys.argv:
        unseen = 0
        first = int(sys.argv[sys.argv.index('--from') + 1]) if '--from' in sys.argv else 0
        last = int(sys.argv[sys.argv.index('--to') + 1]) if '--to' in sys.argv else len(MUTANTS)
        for i, (where, a, b) in list(enumerate(MUTANTS))[first:last]:
            s = {'draw': draw, 'rule': rule}
            if s[where].count(a) != 1:
                sys.exit('mutant %d: %d places' % (i, s[where].count(a)))
            s[where] = s[where].replace(a, b)
            status, out = run(s['draw'], s['rule'])
            print('mutant %d: %s' % (i, 'does not compile: ' + out[:300] if status == 2 else 'seen' if status else 'NOT SEEN'), flush=True)
            unseen += status in (0, 2)
        if unseen:
            sys.exit('%d mutants not seen' % unseen)
    print('convert_ahead_test: ok')


if __name__ == '__main__':
    main()
