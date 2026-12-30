#!/usr/bin/env python3
"""Port 2129 (pgr3-nx's renut_fetch_quick): a draw's fetch section the short way leaves what the long way leaves.

So does banjo_renut_fetch_short's form in front of both (FetchSectionLocked).

The program's own FetchSectionLocked, FetchSectionLong, FetchSectionQuick, UploadVertexFetchData, its memo, the copies' tables, DescribeBoundFetches and
CheckBoundFetchEndians (render/draw.cpp) go through one row of random draws three times, the long way, with renut_fetch_quick and with banjo_renut_fetch_short in front: shaders that read by address
or by a bound input, three declarations, buffers of all sizes that end together or not, kicks, written pages, frames that reset the ring, a ring that runs out of its first
chunk, other lists and exports. The upload ring, the pages' proof and the fetch cache are stand-ins.

1. Behind every draw the block, its dirty and spared lines, the slots' track, the fetch record, the kept state, the memo's counts, the ring, the
   copies queued and the commands are the same in all three.
2. With the key most sections go the short way, by each of its three ends (the memo, every copy in place, some queued), and each reason to leave it is met.
3. Forms broken on purpose are noticed.

Run: python tools/tests/fetch_quick_test.py
"""
import pathlib
import re
import shutil
import subprocess
import sys
import tempfile
from concurrent.futures import ThreadPoolExecutor

ROOT = pathlib.Path(__file__).resolve().parents[2]
RENDER = ROOT / 'app/src/renut_engine/gpu/render'

CPP = r'''
#include <algorithm>
#include <atomic>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iterator>
#include <random>
#include <utility>
#include <vector>
#include "fetch_kept.h"
#include "fetch_words_rule.h"
#include "render_thread_rules.h"
using u8 = uint8_t; using u32 = uint32_t;
using namespace renut::gpu;
#define PLUME_DEKO3D 1
#define RGPU_INFO(...) ((void)0)
#define RGPU_WARN(...) ((void)0)
#define REXCVAR_GET(x) k_##x
#define RENUT_DRAW_SWITCH_LOCAL(id, value) (value)
constexpr bool k_renut_fetch_lead_guard = true, k_renut_fetch_contained_across_kicks = true, k_renut_fetch_quick = true, k_renut_fetch_bind_used_chunk = true,
               k_renut_fetch_upload_memo_verify = false, k_renut_fetch_lead_bytes = true, k_banjo_renut_fetch_cache_verify = false,
               k_banjo_renut_fetch_short = true, k_banjo_renut_fetch_short_verify = false;
namespace rex { template <class F> bool LatchedFlag(std::atomic<int8_t> &slot, F f) { if (!slot) slot = f() ? 2 : 1; return slot == 2; } }
namespace banjo::renut_gpu {
u32 g_ab_off_plain = 0;
bool StoreCardsOn() { return true; }
bool StoreCardsVerifyOn() { return false; }
void CountKickReuse(int, u32) {}
}
namespace render_thread { void KickCopiesWait(uint64_t) {} }
constexpr bool kChecked = false;  // banjo_renut_fetch_quick_fresh_verify, banjo_renut_fetch_short_verify
std::vector<uint64_t> g_log;  // the commands and the copies queued
void Log(uint64_t a, uint64_t b = 0) { g_log.push_back(a * 0x9E3779B97F4A7C15ull ^ b); }
namespace d3d {
constexpr u32 kFirstVertexFetchIndex = 78;
constexpr u32 StreamFetchIndex(u32 stream) { return 17 - stream; }
struct Device { u32 before[4]; u32 m_Constants[192]; u8 strides[16]; };
constexpr u32 kDeviceOffsetStreamStrides = offsetof(Device, strides);
}
namespace plume {
struct RenderBuffer { u32 id; };
struct RenderBufferReference { const RenderBuffer *ref = nullptr; uint64_t offset = 0; RenderBufferReference() = default; RenderBufferReference(const RenderBuffer *r, uint64_t o) : ref(r), offset(o) {} };
struct RenderCommandList {};
}
struct UploadAllocation {
  plume::RenderBufferReference ref; void *cpu = nullptr; uint64_t gpu_address = 0; u32 size = 0; uint64_t chunk_size = 0;
  explicit operator bool() const { return cpu != nullptr; }
};
// The ring: three chunks; a chunk that cannot hold an allocation sends it to the next, the last one refuses.
struct UploadRing {
  static constexpr u32 kChunks = 3; static constexpr uint64_t kMost = 16u << 20;
  static inline uint64_t s_bytes = kMost;
  static inline uint64_t s_resets = 1;
  static uint64_t Resets() { return s_resets; }
  plume::RenderBuffer buffer[kChunks] = {{1}, {2}, {3}};
  std::vector<u8> memory = std::vector<u8>(kChunks * kMost);
  size_t current = 0; uint64_t offset = 0;
  size_t CurrentChunk() const { return current; }
  const plume::RenderBuffer *CurrentBuffer() const { return &buffer[current]; }
  static uint64_t Up(uint64_t v, uint64_t a) { return (v + a - 1) & ~(a - 1); }
  bool FitsCurrent(uint64_t size, uint64_t a) const { return Up(offset, a) + size <= s_bytes; }
  UploadAllocation At(size_t c, uint64_t o, u32 size) { return {{&buffer[c], o}, memory.data() + c * kMost + o, 0x100000000ull * (c + 1) + o, size, s_bytes}; }
  UploadAllocation Allocate(uint64_t size, uint64_t a) {
    if (!FitsCurrent(size, a)) { if (current + 1 == kChunks) return {}; ++current, offset = 0; }
    const uint64_t o = Up(offset, a);
    offset = o + size;
    return At(current, o, u32(size));
  }
  UploadAllocation BindUsedChunk(const plume::RenderBuffer *b) { for (size_t c = 0; c <= current; ++c) if (&buffer[c] == b) return At(c, 0, 0); return {}; }
} g_ring;
namespace Video { UploadRing &UploadsLocked() { return g_ring; } }
struct VideoState { plume::RenderCommandList list, *command_list = &list; uint64_t list_generation = 1; };
// (The backend sends a range only when it is another than the list's last one: the same commands with and without banjo_renut_fetch_short.)
struct { uint64_t base, list; u32 size; } g_sent; VideoState *g_state; u32 g_binds;
namespace banjo::renut_gpu::record { void BindFetchData(plume::RenderCommandList *, uint64_t base, u32 size) {
  ++g_binds;
  if (g_sent.base == base && g_sent.size == size && g_sent.list == g_state->list_generation) return;
  g_sent = {base, g_state->list_generation, size}, Log(1, base ^ uint64_t(size) << 40); } }
struct GuestDevice {
  d3d::Device d{};
  const d3d::Device &dev() const { return d; }
  u32 VertexFetchWord(u32 i, u32 w) const { return d.m_Constants[i * 2 + w]; }
  u32 U8(u32 o) const { return reinterpret_cast<const u8 *>(&d)[o]; }
};
struct DrawCall { const u8 *up_vertices = nullptr; u32 up_vertex_count = 0, up_stride = 0; bool tessellation = false; };
constexpr u32 kUpEndian = 2, kMaxVertexStreams = 16, kMaxBoundFetches = 16, kVertexInputBoundFetch = 1, kMaxFetchCopyBytes = 32u << 20;
struct ShaderCacheEntry { u32 vertexInputOffset, vertexInputCount; };
struct ShaderVertexInput { u32 flags, usage, usageIndex; };
struct GuestVertexElement { u32 Usage, UsageIndex, Stream, Offset, Type; };
struct VertexDeclarationRecord { std::vector<GuestVertexElement> elements; uint64_t layout_hash; };
struct GroupSummary { bool bound_fetches; u32 memory_fetches; };
struct ShaderRecord { const ShaderCacheEntry *entry; uint64_t hash; GroupSummary summary; u32 bound_strides[16], fetch_strides[16]; };
const GroupSummary &DrawSummaryOf(const ShaderRecord &r) { return r.summary; }
u32 BoundDeclType(u32 t) { return t; }
ShaderVertexInput g_activeShaderVertexInputs[64];
bool StreamSourceMemoOn() { return true; }
bool BoundFetchEndianOn() { return true; }
struct StreamSource { u32 stride = 0, endian = 0; };
struct SharedConstants {  // (the fields the section touches, over 32 lines)
  u32 before[144]; u32 vertex_fetch_slots[96]; uint64_t vertex_fetch_data; u32 vertex_fetch_bytes, screen_space; u32 between[60]; u32 bound_fetch[16][4]; u32 behind[128];
};
SharedConstants g_draw_sc;
u32 g_sc_dirty, g_sc_spec_exempt;
uint64_t g_spec_lines_exempted;
struct DrawSharedTrack { u32 fetch_slots, bound_entries; bool ready = true; } g_draw_sc_track;
SharedConstants &DrawSharedLocked() { return g_draw_sc; }
struct PendingCopy { const u8 *src; u8 *dst; u32 size; };
std::vector<PendingCopy> g_copy_fills;
bool FetchContainedOn() { return true; } bool FetchContainedFirstOn() { return true; } bool FetchPoolSkipContainedOn() { return true; } bool FetchCacheSmallOnlyOn() { return false; }
bool FetchFamilyOn() { return false; } bool FetchCensusOn() { return false; } bool ReuseCensusOn() { return false; } bool FetchUploadMemoOn() { return true; }
// (banjo-nx's banjo_renut_fetch_kept, A/B 4251, comes before the memo in both ways: in every second run, by a stand-in below; its own test is
// fetch_kept_test.py.)
bool g_kept_on = false; u32 g_kept_asked = 0;
struct { u32 draws = 0, none = 0; } g_fetch_kept_quick; constexpr u32 kFetchKeptMost = 4; uint64_t g_stream_cache_frame = 1;
bool FetchKeptOn() { return g_kept_on; } constexpr bool FetchKeptVerifyOn() { return false; }
const plume::RenderBuffer *FetchPoolQuick(const GuestDevice &device, u32 mask, SharedConstants &sc, bool asked);
uint64_t g_fetch_pool_held_bytes = 0;
struct UploadAllocation; template <class... A> UploadAllocation FetchKeptVerify(A &&...);
bool FetchWordsKeptOn() { return true; } bool FetchWordsVerifyOn() { return false; } bool KickReuseOn() { return true; } bool IsDeko3DSw() { return true; }
bool FetchCacheOn(u32) { return true; }
bool g_cards_census = false, g_dump_fetch = false;
u32 g_pending_export_count = 0;
uint64_t g_export_generation = 1, g_flush_serial = 5, g_contained_earlier, g_fetch_bound_used, g_contained_draws, g_contained_bytes, g_contained_first, g_fetch_pool_skipped,
    g_fetch_cache_big_skipped, g_fetch_pool_differ, g_fetch_pool_draws, g_fetch_pool_bytes_used, g_fetch_kept_draws, g_fetch_same_kept, g_fetch_words_all, g_fetch_words_data,
    g_fetch_census_copies[8], g_fetch_census_part_ticks[8], g_fetch_census_vs;
u32 g_contained_phase_mask = 15;
constexpr u32 kFetchCacheMaxBytes = 512u << 10;
u32 g_cp_fetch_index = ~0u; struct { const u8 *src; u32 size, endian; } g_cp_fetch;
uint64_t CardTicks() { return 0; }
uint64_t PhysicalOf(const u8 *) { return 0; }
struct FetchCensusEntry { u32 size, copies; uint64_t vs, bytes; };
struct { FetchCensusEntry e; FetchCensusEntry &operator[](uint64_t) { return e; } } g_fetch_census;
void ReuseCensusFetch(const GuestDevice &, const DrawCall &, u32) {}
// The exports on their way: ranges, and the summary of the 32 KB pieces they lie in. (The real window's draws end elsewhere: here a buffer inside
// one leaves its name in the log, which a section that did not ask for it lacks.)
struct Export { u32 base, size; }; std::vector<Export> g_exports; uint64_t g_export_summary = 0;
bool PendingExportSlots(u32 base, u32 size) { for (const Export &e : g_exports) if (base < e.base + e.size && e.base < base + size) return true; return false; }
uint64_t ExportPieces(u32 a, u32 size) { uint64_t p = 0; if (size) for (u32 i = a >> 15, z = (a + size - 1) >> 15; i <= z; ++i) p |= 1ull << std::min(i, 63u); return p; }
bool ExportsNear(uint64_t pieces) { return (g_export_summary & pieces) != 0; }
bool FetchFromExportWindow(const GuestDevice &d, const DrawCall &, u32 index, u32 &, uint64_t &) {
  const u32 base = d.VertexFetchWord(index, 0) & ~3u, size = d.VertexFetchWord(index, 1) & 0x3FFFFFCu;
  for (const Export &e : g_exports) if (base < e.base + e.size && e.base < base + size) Log(77, uint64_t(index) << 40 ^ uint64_t(base) << 20 ^ e.base);
  return false;
}
// Guest memory: 256 pages, each with the interval it was last written in. (Its place is fixed: the copies' tables hash host addresses.)
constexpr u32 kPages = 256;
u8 g_guest_raw[kPages * 4096 + (1 << 20)];
const u8 *g_guest = g_guest_raw;
uint64_t g_written[kPages];
template <class T> T *GuestPhysicalPtr(u32 a) { return reinterpret_cast<T *>(g_guest + a); }
bool PagesClean(const u8 *p, size_t n, uint64_t proven) {
  for (size_t a = size_t(p - g_guest) / 4096, z = (size_t(p - g_guest) + n - 1) / 4096; a <= z; ++a) if (a >= kPages || g_written[a] > proven) return false;
  return true;
}
bool GuestBytesReadable(const u8 *p, size_t, bool = true) { return (size_t(p - g_guest) / 4096) % 9 != 4; }
// The fetch cache: small buffers whose pages were not written of late, each in the pool at a place of its own.
struct PoolCopy { u32 chunk; uint64_t offset; u8 *cpu; const plume::RenderBuffer *buffer; explicit operator bool() const { return buffer != nullptr; } };
struct FetchPoolEntry { PoolCopy copy; uint64_t base, chunk_bytes; const u8 *src = nullptr; u32 size = 0; uint64_t proven_flush = 0, hash = 0, last_used = 0; };
plume::RenderBuffer g_pool_buffer{9};
FetchPoolEntry KeptAt(const u8 *src, u32 size) {
  const uint64_t o = uint64_t(src - g_guest);
  const u32 chunk = u32(o >> 16) % 5 == 4;  // (two chunks; the copies hold what the guest's memory does)
  return {{chunk, o, const_cast<u8 *>(src), &g_pool_buffer}, 0x900000000ull + (uint64_t(chunk) << 28), 1u << 24, src, size};
}
const FetchPoolEntry *FetchPoolCopy(const u8 *src, u32 size) {
  static FetchPoolEntry e;
  if (size > 6000 || !PagesClean(src, size, g_flush_serial - 2)) return nullptr;
  e = KeptAt(src, size);
  return &e;
}
// The table's place for a buffer: its entry, proven in this interval or an earlier one, or written since; another buffer's; none.
FetchPoolEntry &FetchPoolFor(const u8 *src, u32 size) {
  static FetchPoolEntry at[8]; static u32 next = 0;
  FetchPoolEntry &e = at[next++ % 8];
  if (!size || size > 6000 || size_t(src - g_guest) >= kPages * 4096) return e = size / 32 % 2 ? KeptAt(src + 16, size) : FetchPoolEntry{};
  e = KeptAt(src, size), e.proven_flush = PagesClean(src, size, g_flush_serial - 2) ? g_flush_serial - (size / 16 % 2) : 1;
  return e;
}
bool CardsProve(const u8 *src, size_t size, uint64_t proven, uint64_t) { return proven != 1 && PagesClean(src, size, g_flush_serial - 2); }
const FetchPoolEntry *FetchFamilyCopy(const u8 *, u32, u32 &) { return nullptr; }
void FetchFamilyNote(const FetchPoolEntry *) {}
bool g_fetch_from_pool = false;
enum FdlBit : u32 { kFwVerify, kFwSpecLinesNarrow, kFwFetchSame, kFwFetchKept };
constexpr uint64_t FwBit(FdlBit b) { return uint64_t(1) << b; }
bool Fw(uint64_t w, FdlBit b) { return w >> b & 1; }
enum { kFieldFetch = 1, kFieldVertexFetch = 2, kFieldStreams = 4, kFieldDecl = 8 };
struct FastState {
  const ShaderRecord *vs = nullptr; bool fetch_kept = false; u32 fetch_kept_mask = 0; const void *fetch_kept_chunk = nullptr;
  uint64_t fetch_kept_flush = 0, fetch_kept_resets = 0, fetch_kept_list = 0, fetch_kept_export = 0; bool fetch_kept_pool = false; fetch_words::Kept fetch_kept_words; uint64_t fetch_kept_data = 0;
};
void FdlVerifyFetchBegin(SharedConstants &) {} template <class... A> void FdlVerifyFetchEnd(A...) {}
//PIECES
struct SwitchMade { SwitchMade lifecycle(int) const { return *this; } };
namespace rex::cvar { struct Lifecycle { static constexpr int kInitOnly = 0; }; }
#define REXCVAR_DEFINE_BOOL(name, value, ...) constexpr bool k_##name = value; const SwitchMade s_##name = SwitchMade()
//QUICK
// The kept copies of a draw, all or nothing, and nothing written without all of them (as the real one; asked at most once a draw).
const plume::RenderBuffer *FetchPoolQuick(const GuestDevice &device, u32 mask, SharedConstants &sc, bool) {
  ++g_kept_asked;
  FetchRecordCopy at[4]; PoolCopy kept[4]; u32 leads[4], n = 0;
  for (u32 bits = mask; bits; bits &= bits - 1, ++n) {
    if (n == 4) return nullptr;
    const u32 index = 64 + u32(std::countr_zero(bits)), w1 = device.VertexFetchWord(index, 1);
    const u8 *const src = GuestPhysicalPtr<const u8>(device.VertexFetchWord(index, 0) & ~3u);
    const fetch_kept::Range r = fetch_kept::RangeOf(device.VertexFetchWord(index, 0), w1, true, true, kMaxFetchCopyBytes, [src] { return GuestBytesReadable(src - 256, 256, true); });
    if (!r.guest || !r.size) return nullptr;
    const FetchPoolEntry *const e = FetchPoolCopy(src - r.lead, r.size);
    if (!e || (n && e->copy.chunk != kept[0].chunk)) return nullptr;
    for (const Export &x : g_exports) if (r.guest < x.base + x.size && x.base < r.guest + r.size - r.lead) return nullptr;
    at[n] = {index, src - r.lead, r.size, w1 & 3}, leads[n] = r.lead, kept[n] = e->copy;
  }
  if (!n) return nullptr;
  for (u32 i = 0; i < n; ++i) sc.vertex_fetch_slots[at[i].index] = (u32(kept[i].offset) + leads[i]) | at[i].endian, g_fetch_record.copies[i] = at[i];
  g_fetch_record.count = n, g_fetch_record.unusable = false;
  sc.vertex_fetch_data = 0x900000000ull + (uint64_t(kept[0].chunk) << 28), sc.vertex_fetch_bytes = 1u << 24, g_fetch_from_pool = true;
  ++g_fetch_pool_draws;
  return &g_pool_buffer;
}
uint64_t H(uint64_t h, const void *p, size_t n) { for (size_t i = 0; i < n; ++i) h = (h ^ static_cast<const u8 *>(p)[i]) * 0x100000001B3ull; return h; }
template <class T> uint64_t H(uint64_t h, const T &v) { return H(h, &v, sizeof(v)); }
struct Step { const char *names; uint64_t part[8]; };
const char *const kParts[] = {"the block", "the dirty lines", "the track", "the fetch record", "the kept state", "the ring", "the copies and commands", "the answer or the memo's counts"};
FetchQuickCounts g_sum;
u32 g_sections, g_told, g_beside_exports;  // (the second: the short way taken while an export elsewhere waits)
void Reset() {
  std::memset(&g_draw_sc, 0, sizeof(g_draw_sc)); g_sc_dirty = g_sc_spec_exempt = 0, g_draw_sc_track = {}, g_copy_fills.clear(), g_log.clear();
  for (FetchCopy &c : g_fetch_copies) c = {};
  for (ContainedEntry &c : g_contained_copies) c = {};
  for (FetchUploadMemo &m : g_fetch_upload_memo) m = {};
  g_fetch_record = {}, g_bound_fetch_plan = {}, g_fetch_quick = {}, g_fetch_copy_generation = 1, g_flush_serial = 5, UploadRing::s_resets = 1, g_export_generation = 1;
  g_ring.current = 0, g_ring.offset = 0, g_fetch_from_pool = false, g_fetch_memo_hits = g_fetch_memo_made = g_contained_draws = g_contained_bytes = g_contained_first = g_fetch_bound_used = g_fetch_pool_skipped = 0;
  g_spec_lines_exempted = g_fetch_pool_draws = g_fetch_kept_draws = 0;
  g_exports.clear(), g_export_summary = g_pending_export_count = 0;
  for (uint64_t &w : g_written) w = 1;
}
FetchShortSaid g_short_sum;
// 'way': 0 the long way, 1 with renut_fetch_quick, 2 with banjo_renut_fetch_short in front.
std::vector<Step> Run(u32 way, u32 seed) {
  const bool key = way != 0;
  Reset();
  g_fetch_short = {}, g_sent = {};
  // (banjo_renut_fetch_quick_fresh off in every third run)
  banjo::renut_gpu::g_ab_off_plain = !key ? 3300 : way == 2 && !(seed % 3 == 2 && seed % 2) ? 0 : seed % 3 == 2 ? 5221 : 5222;  // (each off half of the two)
  if (key && !banjo::renut_gpu::g_ab_off_plain)  // (port 2207's two in others)
    banjo::renut_gpu::g_ab_off_plain = seed % 9 == 3 ? 6100 : seed % 9 == 6 ? 6101 : 0;
  g_fetch_pool_held_bytes = seed / 8 % 2;
  g_kept_on = seed / 4 % 2;  // (exports come in every fourth run)
  FetchShortFrame();
  if (g_fetch_short.on != (key && g_kept_on && banjo::renut_gpu::g_ab_off_plain != 5222)) std::printf("the form in front is on where it should be off, or off\n"), std::exit(1);
  g_fetch_short.on &= way == 2;
  std::mt19937 r(seed * 77 + 5);
  std::vector<Step> out;
  VideoState s; FastState f;
  g_state = &s;
  VertexDeclarationRecord decl[3];
  ShaderCacheEntry entry[5]; ShaderRecord vs[5]{};
  for (u32 i = 0; i < 64; ++i) g_activeShaderVertexInputs[i] = {r() % 3 != 0, r() % 5, r() % 2};
  for (u32 i = 0; i < 3; ++i) { decl[i].layout_hash = r(); for (u32 e = 0, n = 4 + r() % 6; e < n; ++e) decl[i].elements.push_back({r() % 5, r() % 2, e * 3 / n + (r() % 16 == 0 ? 14 : 0), (r() % 12) * 4, r() & 0x3FFFFF}); }
  for (u32 i = 0; i < 5; ++i) {
    entry[i] = {i * 9, 1 + r() % 7};
    vs[i].entry = i == 4 ? nullptr : &entry[i], vs[i].hash = i, vs[i].summary = {i < 3, i == 1 ? 1u << 20 : i > 2 ? 0x15u << r() % 9 | 1u << 28 : 0u};
    // (Two runs of five as N&B's: no shader has bound inputs, one reads nothing.)
    if (seed % 5 > 2 && i < 3) vs[i].summary = {false, i == 0 ? 0u : i == 1 ? 1u << 20 : 1u << 28};
    if (i == 4 && seed % 3 == 0) vs[i].summary.memory_fetches = 0xF8000000u;  // (five: more than the memo has room for)
    for (u32 k = 0; k < 16; ++k) vs[i].bound_strides[k] = 4 * (1 + r() % 8), vs[i].fetch_strides[k] = 16;
  }
  GuestDevice d;
  const auto buffer = [&](u32 i) {
    // Ranges of a few big buffers that run to their end, from the draw's own offset; some small ones of their own; some of no bytes.
    const u32 kind = r() % (seed % 5 > 2 ? 18 : 40), b = r() % 4;
    u32 at = b * 0x20000 + 0x1000 + (r() % 200) * (r() % 6 ? 16 : 4), bytes = (b + 1) * 0x20000 - at;
    if (kind < 14) at = 0x90000 + (r() % 24) * 0x1400, bytes = 256 + (r() % 4) * 1200;
    if (kind == 14 && r() % 3 == 0) bytes = 0;
    if (kind == 15 && r() % 3 == 0) at = 0;
    if (kind == 16) at = (r() % 60) * 4, bytes = 640;  // (no room for the lead)
    d.d.m_Constants[(64 + i) * 2] = at | 3, d.d.m_Constants[(64 + i) * 2 + 1] = bytes | (r() % 9 ? 2 : r() % 4);
  };
  for (u32 i = 0; i < 32; ++i) buffer(i);
  for (u32 i = 0; i < 16; ++i) d.d.strides[i] = u8(r() % 3 ? 4 + r() % 4 : 0);
  uint64_t fw = 1ull << kFwSpecLinesNarrow | 1ull << kFwFetchSame | 1ull << kFwFetchKept;
  if (seed % 5 == 4) fw &= ~(1ull << kFwSpecLinesNarrow);
  UploadRing::s_bytes = seed % 4 == 3 ? 1u << 20 : UploadRing::kMost;
  u32 v = 0, c = 0, strides[16];
  std::vector<d3d::Device> before;  // (what a draw a while ago read)
  for (u32 n = 0; n < 700; ++n) {
    u32 fields = 0;
    for (u32 k = 0; k < 2; ++k)
      switch (r() % 12) {
      case 0: case 1: buffer(r() % 32); fields |= kFieldFetch; break;
      case 2: for (u32 i = 14; i < 32; ++i) if (r() % 3 == 0) buffer(i); fields |= kFieldVertexFetch; break;
      case 3: d.d.strides[r() % 16] = u8(r() % 8); fields |= kFieldStreams; break;
      case 4: if (r() % 3 == 0) c = r() % 3, fields |= kFieldDecl; break;
      case 5: if (r() % 2) v = r() % 5; break;
      case 6: { const u32 i = r() % 30; std::memcpy(&d.d.m_Constants[(64 + i + 2) * 2], &d.d.m_Constants[(64 + i) * 2], 8); // the same buffer twice, or its rest
        if (r() % 3) { u32 *const w = &d.d.m_Constants[(64 + i + 2) * 2]; const u32 on = (r() % 8) * 16; if ((w[1] & 0x3FFFFFC) > on + 64) w[0] += on, w[1] -= on; } fields |= kFieldFetch; break; }
      case 8: case 9: if (!before.empty()) d.d = before[before.size() - 1 - r() % std::min<size_t>(before.size(), 6)], fields |= 15; break;
      case 7: if (r() % 3 == 0) g_written[r() % kPages] = g_flush_serial; break;
      default: break;
      }
    const auto kick = [] { for (const PendingCopy &c : g_copy_fills) std::memcpy(c.dst, c.src, c.size); };
    if (r() % 24 == 0) kick(), ++g_flush_serial, ++g_fetch_copy_generation, g_copy_fills.clear();                       // a kick
    if (r() % 150 == 0) { kick(), ++UploadRing::s_resets, g_ring.current = 0, g_ring.offset = 0, ++g_flush_serial, ++g_fetch_copy_generation, ++s.list_generation, g_copy_fills.clear(); }
    if (r() % 90 == 0) ++s.list_generation;
    if (r() % 120 == 0) ++g_export_generation;
    if (seed % 4 == 1 && r() % 40 == 0) {                                                                          // exports come and are written back
      ++g_export_generation;
      if (g_exports.size() > 2) g_exports.clear(); else g_exports.push_back({(r() % 0xB000) * 16, 64 + (r() % 64) * 16});
      g_export_summary = 0, g_pending_export_count = u32(g_exports.size());
      for (const Export &e : g_exports) g_export_summary |= ExportPieces(e.base, e.size);
    }
    if (r() % 300 == 0) ++g_bound_fetch_gen;
    if (seed % 6 == 5 && r() % 60 == 0) g_ring.offset = std::max<u32>(g_ring.offset, UploadRing::s_bytes - r() % 0x21000);                       // (little room left)
    if (r() % 6 == 0) g_draw_sc.screen_space ^= 1, MarkShared(g_draw_sc, &g_draw_sc.screen_space, 4);
    if (r() % 3 == 0) g_sc_dirty = 0;                                                                              // a push
    if (r() % 40 == 0) MarkShared(g_draw_sc, &g_draw_sc.vertex_fetch_slots[64 + r() % 32], 4);
    const bool own_strides = r() % 9 == 0;
    for (u32 i = 0; i < 16; ++i) strides[i] = i % 3 ? 20 : 0;
    const DrawCall call{};
    if (r() % 3 == 0) before.push_back(d.d);
    const bool same_layout = !fields && !own_strides && f.vs == &vs[v];
    FetchDone done;
    // (what the fast path knows: no export writes into a buffer that this shader may read)
    done.no_exports = seed % 8 != 5;
    for (const Export &e : g_exports)
      for (u32 bits = vs[v].summary.memory_fetches | (vs[v].summary.bound_fetches ? 0xFFFFC000u : 0u); bits; bits &= bits - 1) {
        const u32 i = 64 + u32(std::countr_zero(bits)), base = d.VertexFetchWord(i, 0) & ~3u, size = d.VertexFetchWord(i, 1) & 0x3FFFFFCu;
        done.no_exports &= !(base < e.base + e.size && e.base < base + size);
      }
    g_log.clear();
    const size_t fills = g_copy_fills.size();
    const u32 quick_before = g_fetch_quick.draws;
    g_kept_asked = 0;
    const bool ok = FetchSectionLocked(f, s, d, call, vs[v], decl[c], own_strides ? strides : nullptr, fields, f.vs != &vs[v], same_layout, fw, done);
    if (g_kept_asked > 1) { std::printf("run %u, draw %u: the kept copies asked for twice\n", seed, n); std::exit(1); }
    f.vs = ok ? &vs[v] : nullptr;
    if (!ok) f.fetch_kept = false;
    ++g_sections;
    g_told += g_fetch_quick.draws != quick_before && done.no_exports && g_pending_export_count;
    g_beside_exports += g_pending_export_count && g_fetch_quick.draws != quick_before;
    for (size_t i = fills; i < g_copy_fills.size(); ++i) Log(uint64_t(g_copy_fills[i].src - g_guest) << 32 | g_copy_fills[i].size, uint64_t(g_copy_fills[i].dst - g_ring.memory.data()));
    Step st{};
    const uint64_t h = 0xCBF29CE484222325ull;
    const auto buf = [](const void *b) { return b ? static_cast<const plume::RenderBuffer *>(b)->id : 0u; };
    st.part[0] = H(h, g_draw_sc), st.part[1] = H(H(H(h, g_sc_dirty), g_sc_spec_exempt), g_spec_lines_exempted + g_fetch_short.spared), st.part[2] = H(h, g_draw_sc_track);
    if (done.mask && ok && !done.kept) {
      uint64_t x = H(H(h, g_fetch_record.count), g_fetch_record.unusable);
      for (u32 i = 0; i < g_fetch_record.count; ++i) { const FetchRecordCopy &k = g_fetch_record.copies[i]; x = H(H(H(H(x, k.index), k.src ? uint64_t(k.src - g_guest) : ~0ull), k.size), k.endian); }
      st.part[3] = x;
    }
    st.part[4] = H(H(H(H(H(H(H(H(H(h, f.fetch_kept), f.fetch_kept_mask), buf(f.fetch_kept_chunk)), f.fetch_kept_flush), f.fetch_kept_resets), f.fetch_kept_list), f.fetch_kept_export), f.fetch_kept_pool), f.fetch_kept_data);
    // (The strides belong to bound entries: of a shader without any they are not said again. They are asked only of the shader of the draw before,
    // whose section said them.)
    st.part[4] = H(H(H(st.part[4], f.fetch_kept_words.named), f.fetch_kept_words.word, f.fetch_kept_words.named ? 8 * size_t(std::popcount(f.fetch_kept_mask)) : 0), f.fetch_kept_words.stride, f.fetch_kept && f.fetch_kept_words.named && g_draw_sc_track.bound_entries ? size_t(std::popcount(f.fetch_kept_mask)) : 0);
    st.part[5] = H(H(h, g_ring.current), g_ring.offset);
    st.part[6] = H(H(h, g_log.size()), g_log.data(), g_log.size() * 8);
    st.part[7] = H(H(H(H(H(H(h, ok), done.mask), done.kept), g_fetch_memo_hits), g_fetch_memo_made), g_fetch_from_pool);
    st.part[7] = H(H(st.part[7], g_contained_draws), g_contained_bytes);
    out.push_back(st);
  }
  FetchShortFrame();
  if (way == 2) { uint64_t *a = &g_short_sum.kept, *b = &g_fetch_short_said.kept; for (u32 i = 0; i < sizeof(FetchShortSaid) / 8; ++i) a[i] += b[i]; }
  g_fetch_short_said = {};
  if (way == 1) { u32 *a = &g_sum.draws, *b = &g_fetch_quick.draws; for (u32 i = 0; i < sizeof(FetchQuickCounts) / 4; ++i) a[i] += b[i]; }
  return out;
}
int main() {
  g_guest = reinterpret_cast<const u8 *>((reinterpret_cast<uintptr_t>(g_guest_raw) + (1 << 20) - 1) & ~uintptr_t((1 << 20) - 1));
  for (u32 i = 0, x = 1; i < sizeof(g_guest_raw); ++i) g_guest_raw[i] = u8((x = x * 1664525 + 1013904223) >> 24);
  u32 sections = 0;
  for (u32 seed = 1; seed <= 400; ++seed) {
    g_bound_fetch_gen = 1;
    const std::vector<Step> with = Run(1, seed);
    g_bound_fetch_gen = 1;
    const std::vector<Step> without = Run(0, seed);
    if (g_fetch_quick.draws) { std::printf("the A/B's off half goes the short way\n"); return 1; }
    g_bound_fetch_gen = 1;
    const std::vector<Step> front = Run(2, seed);
    for (size_t i = 0; i < front.size(); ++i)
      for (u32 p = 0; p < 8u; ++p)
        if (front[i].part[p] != without[i].part[p]) { std::printf("in front: run %u, draw %zu: %s differ\n", seed, i, kParts[p]); return 1; }
    for (size_t i = 0; i < with.size(); ++i, ++sections)
      for (u32 p = 0; p < 8u; ++p)
        if (with[i].part[p] != without[i].part[p]) { std::printf("run %u, draw %zu: %s differ\n", seed, i, kParts[p]); return 1; }
  }
  const FetchQuickCounts &q = g_sum;
  const FetchShortSaid &t = g_short_sum;
  std::printf("in front %llu the draw before's, %llu read nothing, %llu from the cache, %llu not kept there, %llu bound already, %llu checked, %llu differ; ", (unsigned long long)t.kept,
              (unsigned long long)t.none, (unsigned long long)t.pooled, (unsigned long long)t.missed, (unsigned long long)t.bound_same, (unsigned long long)t.verified, (unsigned long long)t.differ);
  std::printf("%u sections the same; %u the short way (%u by the memo, %u with every copy in place, %u with some queued, %u from the cache); the long way for: another plan %u, other entries %u, "
              "the mask %u, a copy of no bytes %u, none inside a queued one %u, no room %u, an export near %u; %u queued with none before, %u told of exports, %u checked\n", sections, q.draws, q.memo, q.in_place, q.queued, q.pooled, q.plan, q.entries, q.mask, q.empty, q.none_inside, q.room, q.near_export, q.fresh, g_told, q.verified);
  return q.pooled > 2000 && q.memo > 5000 && q.in_place > 5000 && q.queued > 5000 && q.plan > 100 && q.entries > 100 && q.mask > 100 && q.empty > 100 && q.none_inside > 100 && q.room > 100 && q.near_export > 100 && g_beside_exports > 100 && q.fresh > 2000 && q.mask_none > 100 && g_told > 1000 && !q.differ && t.kept > 1000 && t.none > 1000 && t.pooled > 1000 && t.missed > 1000 && t.bound_same > 100 && !t.differ && (!kChecked || t.verified > 3000) && (!kChecked || q.verified > 2000) ? 0 : 2;
}
'''


def main():
    draw = (RENDER / 'draw.cpp').read_text(encoding='utf-8', errors='replace').replace('\r\n', '\n')
    clang = shutil.which('clang++') or 'C:/devkitPro/msys2/clang64/bin/clang++.exe'

    def cut(start, end, more='', text=draw):
        i = text.index(start)
        return text[i:text.index(end, i)] + more

    body = lambda start: cut(start, '\n}\n', '\n}\n')
    record = lambda start: cut(start, '\n};\n', '\n};\n')
    upload = body('UploadAllocation UploadVertexFetchData(const GuestDevice &device, const DrawCall &call, u32 mask,\n')
    # (Behind 'if (shared)' stand the draws with an export in a window: none here.)
    shared_end = '    return alloc;\n  }\n  sc.vertex_fetch_data = alloc.gpu_address;\n'
    assert upload.count(shared_end) == 1, 'UploadVertexFetchData has another end'
    upload = upload[:upload.index(shared_end)] + '    return alloc;\n  }\n  std::abort();\n}\n'
    pieces = '\n'.join([
        'template <size_t N>\n' + body('[[gnu::always_inline]] inline bool SameBytes('), record('struct FetchCopy {'), cut('constexpr u32 kFetchCopyBits', '\n\n', '\n'), body('FetchCopy &FetchCopyFor('),
        cut('constexpr u32 kContainedBits', '\nuint64_t', '\n'), record('struct FetchQuickCounts {'), 'FetchQuickCounts g_fetch_quick;\n', record('struct FetchShortSaid {'), 'FetchShortSaid g_fetch_short_said;\n', body('ContainedEntry &ContainedFor('),
        cut('bool ContainedStillHeld(const u8 *src, u32 size, uint64_t since, const u8 *host);', '\n', '\n'), body('u32 FetchContainedOffset(const u8 *src, u32 size, const plume::RenderBuffer *chunk) {'),
        body('[[gnu::always_inline]] inline void FetchContainedNoteAt('), body('void FetchContainedNote('), body('bool KickHeld('), body('bool FetchCopyHeld('), body('bool ContainedStillHeld(const u8 *src, u32 size, uint64_t since, const u8 *host) {'),
        body('constexpr u32 SharedLinesOf(size_t offset, size_t size) {'), cut('constexpr u32 kSpecSlotLines =', '\n', '\n'), cut('constexpr u32 kFetchBytesLine =', '\n', '\n'),
        body('inline void MarkShared('), 'template <typename T>\n' + body('[[gnu::always_inline]] inline void SetShared('), record('struct StreamShape {'), body('[[gnu::always_inline]] inline StreamShape StreamShapeOf('),
        record('struct FetchRecordCopy {'), record('struct FetchRecord {'), 'FetchRecord g_fetch_record;\n', record('struct alignas(64) BoundFetchPlan {'), 'BoundFetchPlan g_bound_fetch_plan;\nu32 g_bound_fetch_gen = 1;\n',
        'StreamSource StreamSourceMemo(const GuestDevice &, const DrawCall &, const ShaderRecord &, const u32 *, u32) { std::abort(); }\n',
        body('void CheckBoundFetchEndians('), body('[[gnu::noinline]] void BoundPlanMake('), body('u32 DescribeBoundFetches(const GuestDevice &device, const DrawCall &call, const ShaderRecord &vs,\n'),
        upload, cut('constexpr u32 kFetchMemoSlots', '\nrex::MadeAtStart', '\n'), 'FetchUploadMemo g_fetch_upload_memo[kFetchMemoEntries];\n', cut('uint64_t g_fetch_memo_hits', '\n', '\n'), body('UploadAllocation UploadVertexFetchDataMemo('),
        body('[[gnu::always_inline]] inline bool FetchIntervalStands('), cut('constexpr u32 kFetchFields', '\n', '\n'), body('[[gnu::always_inline]] inline fetch_words::Stands FetchWordsAsk('),
        body('[[gnu::always_inline]] inline bool FetchPlanStands('), record('struct FetchDone {'), 'template <class... A> void FetchWordsVerify(A &&...) {}\n'])
    quick = (cut('struct alignas(64) FetchShort {', '// tt_fetch_words_kept_verify:') +
             cut('#if defined(PLUME_DEKO3D)  // (the kept words and the bind', "// 'same_layout': the declaration and strides are the draw before's too.") + body('[[gnu::noinline]] bool FetchSectionLong(') +
             cut('[[gnu::cold, gnu::noinline]] void FetchShortVerify(', '// tabletennis-nx (2026-12-29): a draw over a target that holds a resolve').replace('#endif\n[[gnu::noinline]]', '[[gnu::noinline]]'))
    broken = {
        'real': None,
        'a stride not looked at': ('(e[2] ^ stride_words) |', ''),
        'another plan taken as it is': ('plan.entry != vs.entry || ', ''),
        'the memo of another list': (' && m.list == s.list_generation', ''),
        'the memo of another chunk': (' &&\n                    m.export_gen == g_export_generation && (m.pool || m.chunk == chunk)', ' &&\n                    m.export_gen == g_export_generation'),
        'no lead': ('        lead = kFetchLeadBytes;\n', '        lead = 0;\n'),
        'a lead before a page that cannot be read': ('GuestBytesReadable(src - kFetchLeadBytes, kFetchLeadBytes, true)', 'true'),
        'a later chunk': ('uploads.CurrentChunk() != 0 || ', ''),
        'a draw with nothing inside a queued copy': ('    if (!placed) {', '    if (false) {'),
        'an earlier kick\'s copy not asked for': ('      if (FetchCopyHeld(known, c[k].src, c[k].size, chunk)) {\n        at[k]', '      if (false) {\n        at[k]'),
        'a copy of the draw itself made twice': ('if (queued && FetchCopyHeld(known, ck.src, ck.size, chunk)) {', 'if (false) {'),
        'inside a copy of the draw itself not asked for': ('} else if (queued && (into =', '} else if (false && (into ='),
        'a copy queued and not noted': ('            FetchContainedNote(ck.src, ck.size, chunk, slot_at, dst);\n', '            ;\n'),
        # port 2207 (pgr3_fetch_ahead, pgr3_fetch_slot_marks)
        'a copy queued and not noted in its entry': ('            FetchContainedNoteAt(*a.contained[k], ck.src, ck.size, chunk, slot_at, dst);\n', '            ;\n'),
        'another copy\'s entry asked': ('FetchInsideAt(*a.contained[k], c[k].src', 'FetchInsideAt(*a.contained[0], c[k].src'),
        'a slot of the second line marked in the first': ('((changed >> 16) ? kFetchSlotLine80 : 0u)', '((changed >> 16) ? kFetchSlotLine64 : 0u)'),
        'a slot changed and not marked (at once)': ('      changed |= u32(slot != old_slots[k]) << (index[k] - 64);\n', ''),
        'another byte order\'s lines spared (at once)': ('      order |= (old_slots[k] ^ slot) & 3u;\n      endian |=', '      endian |='),
        'the byte order left out of the slot': ('= (slot_at + ck.lead) | ck.endian;', '= (slot_at + ck.lead);'),
        'an upload not kept': ('      m.flush = g_flush_serial;\n', ''),
        'the data\'s line marked each time': ('    sc.vertex_fetch_data = old_data;\n    SetShared(sc, sc.vertex_fetch_data, address - base);\n  } else if (old_data != 0) {\n    MarkShared(sc, &sc.vertex_fetch_data, sizeof(sc.vertex_fetch_data));\n  }\n  //',
                                              '    sc.vertex_fetch_data = address - base;\n    MarkShared(sc, &sc.vertex_fetch_data, 8);\n  }\n  //'),
        'a slot changed and not marked': ('      if (slot != old_slots[k])\n        MarkShared(sc, &slot, 4);\n', ''),
        'another byte order\'s lines spared': ('      order |= (old_slots[k] ^ slot) & 3u;\n      if (slot', '      if (slot'),
        'the cache not asked for behind an empty queue': ('      bool kept = !fresh || FetchCacheOn(banjo::renut_gpu::g_ab_off_plain);', '      bool kept = !fresh;'),
        'a copy the cache has taken for none': ('FetchPoolCopy(c[k].src, c[k].size) != nullptr;', 'FetchPoolCopy(c[k].src, c[k].size) == nullptr;'),
        'the check': (),
        'the check with a slot beside its place': ('        slot_at = u32(chunk_offset) + offset;\n', '        slot_at = u32(chunk_offset) + offset + 16;\n'),
        'an export near not asked for': ('    if (ExportsNear(pieces)) {', '    if (false) {'),
        'an export near the first buffer only': ('    for (u32 k = 0; k < n; ++k)\n      pieces |=', '    for (u32 k = 0; k < 1; ++k)\n      pieces |='),
        'the kept copies asked for behind the queued ones': ('  if (!done.pool_asked && FetchQuickKeptOn()) {\n', '  if (false) {\n'),
        'the long way not told that there are none': ('    done.pool_asked = true;\n    if (pooled', '    if (pooled'),
        'the slots before taken behind the cache\'s': ('    pooled = FetchPoolQuick(device, mask, sc, no_exports);\n', '    pooled = FetchPoolQuick(device, mask, sc, no_exports);\n    for (u32 k = 0; k < n; ++k)\n      old_slots[k] = sc.vertex_fetch_slots[index[k]];\n'),
        'a kept copy left for an export near': ('  if (g_pending_export_count && !pooled && !no_exports) {', '  if (g_pending_export_count && !no_exports) {'),
        'in front: the slots of the draw before left': ('order = FetchSlotsEmpty(sc, left);\n      g_draw', 'order = 0;\n      g_draw'),
        'in front: the slots left by a shader that reads nothing': ('const u32 order = FetchSlotsEmpty(sc, g_draw_sc_track.fetch_slots);', 'const u32 order = 0;'),
        'in front: the short way\'s slots left': ('left ? FetchSlotsEmpty(sc, left) : 0u;', '0u;'),
        'in front: the words not looked at': ('        differ |= now ^ f.fetch_kept_words.word[k];\n', ''),
        'in front: another mask\'s data': ('  if (mask == f.fetch_kept_mask && Fetch', '  if (Fetch'),
        'in front: data of an earlier interval': ('mask == f.fetch_kept_mask && FetchIntervalStands(f, s, call, fw)', 'mask == f.fetch_kept_mask && f.fetch_kept'),
        'in front: a range bound on another list': (' && q.bound_list == s.list_generation', ''),
        'in front: another range\'s binding': ('q.on && q.bound == base && ', 'q.on && '),
        'in front: a copy of another chunk': ('e.copy.chunk != kept[0]->copy.chunk', 'false'),
        'in front: a copy written since': ('if (!CardsProve(e.src, e.size, e.proven_flush, e.hash)) {', 'if (false) {'),
        'in front: a copy of another buffer': ('e.src != src - r.lead || e.size != r.size || !e.copy) {\n        all', '!e.copy) {\n        all'),
        'in front: an export near not asked for': ('  if ((done.no_exports || !g_pending_export_count) && u32(', '  if (u32('),
        'in front: the byte order left out': ('= (u32(e.copy.offset) + leads[k]) | endian[k];', '= u32(e.copy.offset) + leads[k];'),
        'in front: a slot changed and not marked': ('          slot = at;\n          MarkShared(sc, &slot, 4);\n', '          slot = at;\n'),
        'in front: another byte order\'s lines spared': ('          order |= slot ^ at;\n', ''),
        'in front: the record not made': ('      g_fetch_record.count = n;\n      g_fetch_record.unusable', '      g_fetch_record.unusable'),
        'in front: the kept words not made': ('        std::memcpy(&f.fetch_kept_words.word[k], constants + i * 8, 8);\n', ''),
        'in front: bound inputs taken for none': ('reads.bound_fetches || g_draw_sc_track.bound_entries', 'g_draw_sc_track.bound_entries'),
        'in front: entries of the draw before left': ('reads.bound_fetches || g_draw_sc_track.bound_entries', 'reads.bound_fetches'),
        'the check with a slot of the front beside its place': ('= (u32(e.copy.offset) + leads[k]) | endian[k];', '= (u32(e.copy.offset) + leads[k] + 16) | endian[k];'),
        'the check with data taken for the shader before\'s': ('  if (mask == f.fetch_kept_mask && Fetch', '  if (Fetch'),
        'the words not kept': ('  if (memo_on && FetchWordsKeptOn())\n', '  if (false)\n'),
    }

    def one(i, name, change, d):
        q = quick
        if change:
            if q.count(change[0]) != 1:
                return name, None, 'the text to break is there %d times' % q.count(change[0])
            q = q.replace(*change)
        cpp = CPP
        if name.startswith('the check'):
            q = q.replace('REXCVAR_GET(banjo_renut_fetch_quick_fresh_verify)', 'true')
            cpp = cpp.replace('kChecked = false', 'kChecked = true').replace('k_banjo_renut_fetch_short_verify = false', 'k_banjo_renut_fetch_short_verify = true')
        c, exe = pathlib.Path(d) / ('t%d.cpp' % i), pathlib.Path(d) / ('t%d.exe' % i)
        c.write_text(cpp.replace('//PIECES', pieces).replace('//QUICK', q), encoding='utf-8')
        r = subprocess.run([clang, '-std=c++20', '-O1', '-static', '-w', '-I', str(RENDER), str(c), '-o', str(exe)], capture_output=True, text=True)
        if r.returncode:
            return name, None, 'does not compile:\n' + r.stderr[:3000]
        r = subprocess.run([str(exe)], capture_output=True, text=True, timeout=200)
        return name, r.returncode, r.stdout.strip() or 'code %d' % r.returncode

    bad = 0
    with tempfile.TemporaryDirectory() as d, ThreadPoolExecutor(4) as pool:
        only = sys.argv[1:]  # (names of forms; none: all)
        for name, code, said in pool.map(lambda a: one(*a), [(i, n, c, d) for i, (n, c) in enumerate(broken.items()) if not only or n in only]):
            print(name + ':', said)
            if code is None or (code == 0) != (name in ('real', 'the check')):
                print('FAIL' if name == 'real' or code is None else 'FAIL: not noticed'); bad += 1
    print('ok' if not bad else '%d faults' % bad)
    return bad != 0


if __name__ == '__main__':
    sys.exit(main())
