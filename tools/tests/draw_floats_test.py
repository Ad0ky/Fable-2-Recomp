#!/usr/bin/env python3
"""Port 1880 (renut_floats_any_draw): a draw's float constants by the short way, whatever chain, recording or image the draw is of.

The program's own PushDrawFloats, PushGroupsRecorded, PushLiteralRuns, PushDrawFloatsLeft, PushFloatConstantsGroups, ResetConstantModel and
FloatConstants (render/draw.cpp, draw.h) go through one row of random draws three times: with the key, without it, and by the general push alone.
The draws are of two delta chains in turn, of recordings (whose groups lie where their ops wrote them, the rest is a running device's), of whole
images without a chain, with and without a pixel shader, with and without literals; new command lists begin between them.

Port 2206 (pgr3-nx, 2026-12-30): and once more by the chain's way of PushDrawFloats (renut_floats_chain_short: kFloatsChain, with its asks,
kFloatsAsk), which writes its commands behind the stream's cursor and keeps them below the chunk's hand-over (read back here after each draw; now
and then the hand-over is put close), and leaves every other draw to PushDrawFloatsLong, a pixel stage behind its vertex stage to PushPixelFloatsLong.

1. Every push (its buffer, its groups, their bytes, the literals; in the order of their buffer, one a stage), the models left behind and the chains' written groups are the
   same in all of them, draw by draw.
2. What the shaders of a draw read of the pushed buffers is what the draw's constants (or its shader's literals) are.
3. With the key only what the short way cannot know (no cache entry, a summary or literal runs not made) goes the general way.
4. Forms broken on purpose are noticed.

banjo-nx (2026-12-29): some recordings' groups go by their places (banjo_constants_where_recorded, with and without its check) and some shaders'
literals by theirs (banjo_literals_where_kept): PushGroupsAt here reads them there at once, and writes down the same pushes.
banjo-nx (2026-12-30): and a fourth time with renut_replayed_floats (PushReplayedFloats in front), whose verify form finds nothing.

Run: python tools/tests/draw_floats_test.py
"""
import concurrent.futures
import os
import pathlib
import shutil
import subprocess
import sys
import tempfile

ROOT = pathlib.Path(__file__).resolve().parents[2]
RENDER = ROOT / 'app/src/renut_engine/gpu/render'

CPP = r'''
#include <algorithm>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <iterator>
#include <memory>
#include <random>
#include <utility>
#include <vector>
using u8 = uint8_t; using u32 = uint32_t; using i32 = int32_t;
namespace d3d {
struct Constants { u8 VertexShaderF[4096], PixelShaderF[4096]; };
struct Device { u8 head[256]; Constants m_Constants; };
}
namespace plume { struct RenderCommandList {}; }
namespace recorded_view { constexpr unsigned kAsk = 0; }
namespace renut::gpu::census { enum { kPushConstants }; struct Scope { explicit Scope(int) {} }; }
constexpr u32 kConstantGroupBytes = 64, kFloatConstantsUboBytes = 4096;
struct Push { uint64_t ubo, groups; u32 offset; std::vector<u8> bytes; bool operator==(const Push &) const = default; };
std::vector<Push> g_log;
u8 g_gpu[2][4096];  // the pushed buffers as the GPU has them
constexpr uint64_t kUbo = 0x10000;
constexpr uint64_t kPushedFloatStride = 0x1000;
struct { uint64_t address = kUbo; } g_pushed_buffers;
#include "renut_engine/gpu/stage_pushes.h"
namespace banjo::renut_gpu {
int g_ab_off_plain = 0;
uint64_t g_bytes = 0;
void CountPushedConstants(uint64_t bytes, int) { g_bytes += bytes; }
bool PushConstantsVerifyOn() { return false; }
bool ConstNanFlushOn() { return true; }
namespace record {
plume::RenderCommandList g_list, *g_proxy = &g_list;
// (the chain's way's commands: written into a stream, read back behind each draw: ReadStream)
struct { u8 *wp = nullptr, *publish_at = nullptr; } g_emit;
constexpr uint16_t kEmitOpD3PushGroups = 61;
namespace detail {
//UNHANDED
template <typename Copy> void PushGroups(uint64_t ubo, uint64_t groups, u32 count, bool nan, Copy &&copy) {
  Push p{ubo | u32(nan), groups, 0, std::vector<u8>(count * 64)};
  if (count != u32(std::popcount(groups))) std::printf("a wrong count\n"), std::exit(3);
  u8 *to = p.bytes.data();
  for (uint64_t rest = groups; rest; to += 64) {
    const u32 g = u32(std::countl_zero(rest));
    rest &= ~(uint64_t(1) << 63 >> g);
    copy(g, to);
    std::memcpy(g_gpu[(ubo - kUbo) / kPushedFloatStride] + g * 64, to, 64);
  }
  g_log.push_back(std::move(p));
}
void PushUniform(uint64_t ubo, u32, u32 offset, const void *from, u32 bytes) {
  Push p{ubo, 0, offset, std::vector<u8>(bytes)};
  std::memcpy(p.bytes.data(), from, bytes);
  std::memcpy(g_gpu[(ubo - kUbo) / kPushedFloatStride] + offset, from, bytes);
  g_log.push_back(std::move(p));
}
u8 *PushUniformRawBegin(uint64_t, u32, u32, u32, bool) { std::exit(4); }
void PushUniformRawEnd() {}
}
void PushUniform(plume::RenderCommandList *, uint64_t ubo, u32 size, u32 offset, const void *from, u32 bytes) { detail::PushUniform(ubo, size, offset, from, bytes); }
}
}
bool StageSwapOn() { return true; }
bool ConstGroupsOn() { return true; }
bool LiteralGroupsKeptOn() { return true; }
bool ConstEmptyExitOn() { return true; }
bool DiagPushOn() { return false; }
bool g_diag_draw_no_ps = false, g_group_pointers_verify = false;
uint64_t g_group_pointer_reads = 0, g_group_pointer_differ = 0;
uint64_t g_const_group_pushes = 0, g_const_group_literal_pushes = 0, g_const_group_draws = 0, g_const_empty_exits = 0;
struct { u32 float_stages = 0, float_empty = 0, float_groups = 0; } g_shared_marks;
struct { u32 float_literals = 0, floats_left = 0, floats_verified = 0, floats_differ = 0; } g_seldom;
u32 g_replayed = 0, g_replayed_left = 0, g_checked = 0, g_wrong = 0;
bool g_recording_named = false, g_literals_kept = false;
bool LiteralsWhereKeptOn() { return g_literals_kept; }
uint64_t g_by_place = 0, g_literals_by_place = 0, g_literals_alone = 0;
struct UploadAllocation { u32 x = 0; };
struct ShaderCacheEntry { u32 floatConstants[8] = {}; u32 literalCount = 0; const void *runs = nullptr; };
//HEADER
//LITERALS
namespace banjo::renut_gpu::record::detail {
template <typename Where> void PushGroupsAt(uint64_t ubo, uint64_t groups, u32 count, bool nan, const LiteralRuns *literals, bool, Where &&where) {
  if (count)
    PushGroups(ubo, groups, count, nan, [&](u32 g, u8 *to) {
      if (const u8 *const place = where(g, to)) std::memcpy(to, place, 64), ++g_by_place;
    });
  if (!literals) return;
  ++(count ? g_literals_by_place : g_literals_alone);
  for (const LiteralRuns::Run &run : literals->runs())
    PushUniform(ubo, kFloatConstantsUboBytes, run.first * 16, literals->values() + run.value_word, run.count * 16);
}
u32 PushPlaces(uint64_t ubo, uint64_t groups, bool nan, const LiteralRuns *literals, const u8 *const *at) {
  for (uint64_t rest = groups; rest; rest &= rest - 1)
    if (!at[63 - std::countr_zero(rest)]) return 0;
  PushGroupsAt(ubo, groups, u32(std::popcount(groups)), nan, literals, false, [&](u32 g, u8 *) { return at[g]; });
  return u32(std::popcount(groups));
}
}
const LiteralRuns *LiteralRunsOf(const ShaderCacheEntry *e) { return static_cast<const LiteralRuns *>(e->runs); }
struct ShaderRecord {
  struct DrawSummary { const u32 *used = nullptr; uint64_t groups = 0; const void *literal_runs = nullptr; bool known = false, has_literals = false; u32 used_words[8] = {}; };
  const ShaderCacheEntry *entry = nullptr;
  DrawSummary draw_summary;
};
using GroupSummary = ShaderRecord::DrawSummary;
constexpr uint64_t UsedGroups(const u32 used[8]);
GroupSummary g_made;
const GroupSummary &DrawSummaryOf(const ShaderRecord &r) {
  if (r.draw_summary.known) return r.draw_summary;
  g_made = r.draw_summary, g_made.known = true;
  g_made.has_literals = r.entry && r.entry->literalCount;
  g_made.literal_runs = g_made.has_literals ? r.entry->runs : nullptr;
  return g_made;
}
const GroupSummary &SummaryOf(const u32 used[8]) { static GroupSummary g; g.used = used, g.groups = UsedGroups(used); return g; }
//UPLOAD
struct { ConstantUpload pushed_vs, pushed_ps; } g_bound;
void PushGroupsSwapped(plume::RenderCommandList *, const FloatConstants &, ConstantUpload &, uint64_t, u32, u32, bool, bool) {}
void DiagPushFloatNote(uint64_t, uint64_t, const GroupSummary &) {}
void VerifyConstantGroups(const FloatConstants &, const u32 *, ConstantUpload &, const LiteralRuns *, uint64_t) {}
void PushFloatConstantsRegisters(plume::RenderCommandList *, const FloatConstants &, const u32 *, ConstantUpload &, const ShaderCacheEntry *, uint64_t, const GroupSummary &) { std::exit(5); }
//PIECES
struct Shader { ShaderCacheEntry entry; ShaderRecord record; std::vector<u32> block; u32 values[256][4] = {}; bool literal[256] = {}; };
struct Chain { d3d::Device device; uint64_t vs_dirty = ~0ull, ps_dirty = ~0ull; uint64_t id; };
struct Recording { d3d::Device image; std::vector<std::unique_ptr<u8[]>> arena; const u8 *groups[128] = {}; ReplayConstants r; uint64_t vs_dirty, ps_dirty; bool live = false; };
struct Left { std::vector<Push> log; uint64_t words[24]; };
u32 g_left = 0, g_stages = 0, g_unknown = 0, g_chain_commands = 0;
alignas(64) u8 g_stream[16384];
// The commands the chain's way wrote, behind the cursor, as the stage would play them (PushGroups' log and the GPU's buffers).
void ReadStream() {
  for (const u8 *q = g_stream; q < banjo::renut_gpu::record::g_emit.wp;) {
    uint64_t head, tagged, groups;
    std::memcpy(&head, q, 8), std::memcpy(&tagged, q + 8, 8), std::memcpy(&groups, q + 16, 8);
    const u32 size = u32(head >> 32);
    if ((head & 0xFFFF) != 61 || size != 24 + 64 * u32(std::popcount(groups))) std::printf("a wrong command\n"), std::exit(7);
    Push p{tagged, groups, 0, std::vector<u8>(q + 24, q + size)};
    const u8 *from = q + 24;
    for (uint64_t rest = groups; rest; from += 64) {
      const u32 g = u32(std::countl_zero(rest));
      rest &= ~(uint64_t(1) << 63 >> g);
      std::memcpy(g_gpu[((tagged & ~1ull) - kUbo) / kPushedFloatStride] + g * 64, from, 64);
    }
    g_log.push_back(std::move(p));
    q += size, ++g_chain_commands;
  }
}
enum Way { kKey, kNoKey, kGeneral, kReplayed, kChain };
std::vector<Left> Run(u32 seed, Way way) {
  std::mt19937_64 rng(seed);
  const auto r = [&](u32 n) { return u32(rng() % n); };
  auto shaders = std::make_unique<Shader[]>(10);
  for (u32 i = 0; i < 10; ++i) {
    Shader &s = shaders[i];
    const u32 kind = r(8);
    for (u32 g = 0; kind && g < 64; ++g)
      if (kind == 1 || r(kind == 2 ? 3 : 12) == 0) s.entry.floatConstants[g / 8] |= (1 + r(15)) << (g % 8 * 4);
    std::vector<std::pair<u32, u32>> runs;
    if (r(2)) for (u32 at = r(40); at < 250 && runs.size() < 5; at += 2 + r(60)) { const u32 n = 1 + r(3); runs.push_back({at, n}); at += n; }
    if (!runs.empty()) {
      s.entry.literalCount = 1;
      const u32 head = u32(sizeof(LiteralRuns) + runs.size() * sizeof(LiteralRuns::Run));
      s.block.resize(head / 4 + 64);
      auto *const lr = new (s.block.data()) LiteralRuns{};
      lr->run_count = u32(runs.size()), lr->value_offset = head;
      for (const auto &run : runs) lr->value_bytes += run.second * 16;
      u32 word = 0;
      for (size_t k = 0; k < runs.size(); ++k) {
        reinterpret_cast<LiteralRuns::Run *>(lr + 1)[k] = {runs[k].first, runs[k].second, word};
        for (u32 q = runs[k].first; q < runs[k].first + runs[k].second; ++q) {
          lr->mask[q / 32] |= 1u << (q % 32), s.literal[q] = true;
          for (u32 c = 0; c < 4; ++c) s.values[q][c] = s.block[head / 4 + word++] = u32(rng());
        }
      }
      lr->groups = UsedGroups(lr->mask);
      s.entry.runs = lr;
    }
    s.record.entry = r(12) ? &s.entry : nullptr;
    GroupSummary &d = s.record.draw_summary;
    if (r(12)) d.known = true;
    d.used = s.record.entry ? (r(12) ? s.entry.floatConstants : nullptr) : nullptr;
    d.groups = UsedGroups(s.entry.floatConstants);
    d.has_literals = s.record.entry && s.entry.literalCount;
    d.literal_runs = d.has_literals && r(8) ? s.entry.runs : nullptr;
  }
  auto chains = std::make_unique<Chain[]>(2);
  for (u32 k = 0; k < 2; ++k) { chains[k].id = 1000 + k; for (u32 i = 0; i < sizeof(d3d::Device); ++i) reinterpret_cast<u8 *>(&chains[k].device)[i] = u8(rng()); }
  auto image = std::make_unique<d3d::Device>();
  auto rec = std::make_unique<Recording>();
  uint64_t ids = 1;
  std::memset(static_cast<void *>(&g_bound), 0x5A, sizeof(g_bound));
  std::memset(g_gpu, 0, sizeof(g_gpu));
  for (ConstantUpload *u : {&g_bound.pushed_vs, &g_bound.pushed_ps}) ::new (static_cast<void *>(static_cast<ConstantUploadHead *>(u))) ConstantUploadHead{};
  g_shared_marks = {}, g_seldom = {}, g_left = g_stages = g_unknown = 0;
  std::memset(g_stream, 0xEE, sizeof(g_stream));
  g_const_group_pushes = g_const_group_literal_pushes = g_const_group_draws = g_const_empty_exits = banjo::renut_gpu::g_bytes = 0;
  std::vector<Left> out;
  Shader *vs = &shaders[0], *ps = &shaders[1];
  u32 kind = 0;
  for (u32 n = 0; n < 500; ++n) {
    if (!r(40)) for (ConstantUpload *u : {&g_bound.pushed_vs, &g_bound.pushed_ps}) ::new (static_cast<void *>(static_cast<ConstantUploadHead *>(u))) ConstantUploadHead{};  // a new list
    if (!r(3)) vs = &shaders[r(5)];
    if (!r(3)) ps = r(6) ? &shaders[5 + r(5)] : nullptr;
    if (!r(4)) kind = r(6);
    const u8 *state;
    ReplayConstants own, *replay = nullptr;
    if (kind < 3) {  // a chain's draw
      Chain &c = chains[kind == 2];
      for (u32 k = r(4); k; --k) {
        const u32 g = r(128);
        for (u32 b = 0; b < 64; b += 1 + r(16)) reinterpret_cast<u8 *>(&c.device.m_Constants)[g * 64 + b] = u8(rng());
        (g < 64 ? c.vs_dirty : c.ps_dirty) |= uint64_t(1) << (63 - g % 64);
      }
      state = reinterpret_cast<const u8 *>(&c.device);
      own = {nullptr, ~0ull, ~0ull, &c.vs_dirty, &c.ps_dirty, c.id};
      if (!r(60)) c.id = ++ids + 5000, own.replay = c.id, c.vs_dirty = c.ps_dirty = ~0ull;
      if (!r(50)) own.replay = 0;       // no number: compared whole, its words left
      if (!r(50)) own.vs_dirty = nullptr;
      replay = &own;
    } else if (kind == 3) {  // a whole image, no chain
      for (u32 k = 0; k < 40; ++k) reinterpret_cast<u8 *>(image.get())[r(sizeof(d3d::Device))] = u8(rng());
      state = reinterpret_cast<const u8 *>(image.get());
    } else {  // a recording's: its sets, the running device behind them
      if (!rec->live || !r(12)) {
        rec->live = true, rec->arena.clear();
        std::fill(std::begin(rec->groups), std::end(rec->groups), nullptr);
        std::memcpy(&rec->image, &chains[1].device, sizeof(d3d::Device));
        rec->vs_dirty = rec->ps_dirty = ~0ull;
        rec->r = {r(4) ? reinterpret_cast<const u8 *>(&chains[0].device) : nullptr, 0, 0, &rec->vs_dirty, &rec->ps_dirty, ++ids + 9000, r(5) ? rec->groups : nullptr};
        const u32 stay = r(4);  // (0: copied as before)
        rec->r.groups_stay = rec->r.groups && stay ? u8(ReplayConstants::kStay | (stay == 1 ? ReplayConstants::kCheck : 0)) : u8(0);
        for (u32 k = 0; k < 2; ++k) (k ? chains[0].ps_dirty : chains[0].vs_dirty) |= 0;
      }
      for (u32 k = r(5); k; --k) {
        const u32 g = r(128);
        u8 *const at = reinterpret_cast<u8 *>(&rec->image.m_Constants) + g * 64;
        const bool pointed = rec->r.groups && r(6);
        auto bytes = std::make_unique<u8[]>(64);
        for (u32 b = 0; b < 64; ++b) bytes[b] = u8(rng());
        if (!pointed) std::memcpy(at, bytes.get(), 64);
        rec->groups[g] = pointed ? bytes.get() : nullptr;
        rec->arena.push_back(std::move(bytes));
        (g < 64 ? rec->r.vs_set : rec->r.ps_set) |= uint64_t(1) << (63 - g % 64);
        (g < 64 ? rec->vs_dirty : rec->ps_dirty) |= uint64_t(1) << (63 - g % 64);
      }
      state = reinterpret_cast<const u8 *>(&rec->image);
      replay = &rec->r;
    }
    // (The running device does not change within a recording: a chain that draws ends it.)
    if (kind < 2) rec->live = false;
    g_literals_kept = r(2);
    u32 stages = ps ? 3u : 1u;
    g_replayed += (way == kReplayed || (way == kChain && seed % 2 == 0)) && replay && replay->groups_stay == ReplayConstants::kStay;
    // (now and then the chunk's hand-over close: a command of the chain's way would reach it)
    banjo::renut_gpu::record::g_emit = {g_stream, g_stream + (r(10) ? sizeof(g_stream) : 24 + r(300))};
    const u8 *const publish_at = banjo::renut_gpu::record::g_emit.publish_at;
    if (way != kGeneral && (replay || way != kNoKey))
      stages &= PushFloatsOfDraw(state, replay, vs->record, ps ? &ps->record : nullptr,
                                 kFloatsNanFlush | (way == kNoKey ? 0u : u32(kFloatsAny)) | (way == kReplayed ? kFloatsReplayed | (seed % 4 ? 0u : u32(kFloatsVerify)) : 0u) |
                                     (way == kChain ? kFloatsChain | kFloatsAsk | (seed % 2 ? 0u : u32(kFloatsReplayed)) : 0u)) | (ps ? 0u : 2u);
    if (banjo::renut_gpu::record::g_emit.wp >= publish_at) std::printf("a command kept that hands the chunk over\n"), std::exit(8);
    ReadStream();
    g_stages += ps ? 2 : 1, g_left += u32(std::popcount(stages));
    for (const Shader *s : {vs, ps})
      if (s && (stages >> (s == ps) & 1) && s->record.entry && s->record.draw_summary.known && s->record.draw_summary.used == s->entry.floatConstants &&
          (!s->record.draw_summary.has_literals || s->record.draw_summary.literal_runs))
        ++g_unknown;
    if (stages)
      PushDrawFloatsLeft(banjo::renut_gpu::record::g_proxy, state, replay, vs->record, ps ? &ps->record : nullptr, stages, true);
    for (u32 stage = 0; stage < (ps ? 2u : 1u); ++stage) {  // what the shaders read
      const Shader &s = stage ? *ps : *vs;
      const FloatConstants c = DrawFloatConstants(state, replay, stage != 0);
      for (u32 q = 0; q < 256; ++q)
        if (s.record.entry && (s.entry.floatConstants[q / 32] >> (q % 32) & 1) &&
            std::memcmp(g_gpu[stage] + q * 16, s.literal[q] ? reinterpret_cast<const u8 *>(s.values[q]) : c.Register(q), 16)) {
          std::printf("run %u, draw %u, way %d: register %u of stage %u is not the draw's (kind %u)\n", seed, n, way, q, stage, kind);
          std::exit(1);
        }
    }
    Left l;
    l.log.swap(g_log);
    std::stable_sort(l.log.begin(), l.log.end(), [](const Push &a, const Push &b) { return (a.ubo & ~1ull) < (b.ubo & ~1ull); });  // a buffer a stage
    std::memset(l.words, 0, sizeof(l.words));
    u32 w = 0;
    for (const ConstantUpload *u : {&g_bound.pushed_vs, &g_bound.pushed_ps})
      l.words[w++] = u->pending, l.words[w++] = u->literal_groups, l.words[w++] = u->replay, l.words[w++] = u->literals ? u32(u->literals->literalCount) + 1 : 0,
      l.words[w++] = u->model;
    for (const Chain *c : {&chains[0], &chains[1]}) l.words[w++] = c->vs_dirty, l.words[w++] = c->ps_dirty;
    l.words[w++] = rec->live ? rec->vs_dirty : 0, l.words[w++] = rec->live ? rec->ps_dirty : 0;
    // (Not the log's counts of stages and of empty ones: a stage with runs not made yet is counted by both ways, one behind another's literals as empty
    // by the general way alone.)
    l.words[w++] = g_shared_marks.float_groups + g_const_group_pushes, l.words[w++] = g_seldom.float_literals + g_const_group_literal_pushes;
    l.words[w++] = banjo::renut_gpu::g_bytes;
    out.push_back(std::move(l));
  }
  g_replayed -= g_seldom.floats_left, g_replayed_left += g_seldom.floats_left, g_checked += g_seldom.floats_verified, g_wrong += g_seldom.floats_differ;
  return out;
}
int main() {
  u32 left[5] = {}, stages = 0, unknown = 0;
  size_t pushes = 0;
  for (u32 seed = 1; seed <= 300; ++seed) {
    std::vector<Left> l[5];
    for (Way way : {kGeneral, kNoKey, kKey, kReplayed, kChain}) {
      l[way] = Run(seed, way), left[way] += g_left;
      if (way == kKey) stages += g_stages, unknown += g_unknown;
    }
    for (Way way : {kNoKey, kKey, kReplayed, kChain})
      for (size_t i = 0; i < l[way].size(); ++i) {
        const bool log = l[way][i].log == l[kGeneral][i].log;
        if (!log || std::memcmp(l[way][i].words, l[kGeneral][i].words, sizeof(l[way][i].words))) {
          std::printf("run %u, draw %zu, way %d: the %s differ\n", seed, i, way, log ? "words left behind" : "pushes");
          return 1;
        }
        pushes += way == kKey ? l[way][i].log.size() : 0;
      }
  }
  if (g_wrong) { std::printf("the verify finds %u of %u stages different", g_wrong, g_checked); return 1; }
  std::printf("%u draws by the recorded draws' own way, %u left by it, %u stages checked; ", g_replayed, g_replayed_left, g_checked);
  if (g_replayed < 5000 || !g_replayed_left || !g_checked) return 2;
  if (!g_by_place || !g_literals_by_place || !g_literals_alone) { std::printf("nothing went by its place"); return 2; }
  std::printf("%llu groups and %llu + %llu shaders' literals by their places; ", (unsigned long long)g_by_place, (unsigned long long)g_literals_by_place,
              (unsigned long long)g_literals_alone);
  std::printf("%u stages, %zu pushes the same; the general way %u times with the key (none of them needlessly: %u), %u without, %u by the chain's way "
              "(its own commands %u)", stages, pushes, left[kKey], unknown, left[kNoKey], left[kChain], g_chain_commands);
  return unknown == 0 && left[kKey] < left[kNoKey] && left[kChain] == left[kKey] && pushes > 10000 && g_chain_commands > 4000 ? 0 : 2;
}
'''


def cut(text, start, end, more=''):
    i = text.index(start)
    return text[i:text.index(end, i)] + more


def main():
    draw = (RENDER / 'draw.cpp').read_text(encoding='utf-8', errors='replace').replace('\r\n', '\n')
    head = (RENDER / 'draw.h').read_text(encoding='utf-8', errors='replace').replace('\r\n', '\n')
    pushes = (RENDER.parent / 'stage_pushes.h').read_text(encoding='utf-8', errors='replace').replace('\r\n', '\n')
    clang = shutil.which('clang++') or 'C:/devkitPro/msys2/clang64/bin/clang++.exe'
    body = lambda start, text=draw: cut(text, start, '\n}\n', '\n}\n')
    struct = lambda start, text=draw: cut(text, start, '\n};\n', '\n};\n')
    header = struct('struct ReplayConstants {', head) + struct('struct FloatConstants {')
    literals = 'using std::uint32_t;\n' + struct('struct LiteralRuns {', pushes)
    record = (ROOT / 'app/src/renut_engine/gpu/banjo_renut_record.h').read_text(encoding='utf-8', errors='replace').replace('\r\n', '\n')
    unhanded = cut(record, 'template <typename Copy>\n[[gnu::always_inline]] inline uint8_t *PushGroupsUnhanded(', '\n}\n', '\n}\n')
    upload = struct('struct ConstantUploadHead {') + struct('struct alignas(64) ConstantUpload : ConstantUploadHead {')
    pieces = '\n'.join([
        body('FloatConstants DrawFloatConstants('), body('constexpr uint64_t UsedGroups('),
        'uint64_t RegisterGroupsCall(const u32 *m) { return UsedGroups(m); }\n', body('[[gnu::always_inline]] inline void CopyGroupRawOnly('),
        body('[[gnu::cold, gnu::noinline]] void ResetConstantModel('), body('[[gnu::noinline]] void PushFloatConstantsGroups('),
        body('[[gnu::always_inline]] inline void PushFloatConstants('), body('[[gnu::noinline]] u32 PushLiteralRuns('),
        'void PushGroupRuns(uint64_t, uint64_t, uint64_t, const u8 *, const u8 *, bool) { std::exit(6); }\n',
        cut(draw, 'enum FloatsHow : u32 {', '\n', '\n'), cut(draw, 'constexpr ReplayConstants kFloatsNoReplay;', '\n', '\n'),
        body('[[gnu::noinline]] void PushGroupsRecorded('), body('[[gnu::always_inline]] inline void PushGroupsWhereRecorded('),
        body('[[gnu::noinline]] void PushLiteralsWhereKept('),
        cut(draw, 'constexpr size_t kChainVsGroups', 'REXCVAR_DEFINE_BOOL(renut_floats_chain_short'),
        body('[[gnu::noinline]] u32 PushDrawFloats('),
        body('[[gnu::cold, gnu::noinline]] void VerifyReplayedFloats(').replace('RGPU_WARN(', '(void)('),
        body('template <bool kPixel>\n[[gnu::always_inline]] inline bool PushReplayedStage('),
        body('[[gnu::noinline]] u32 PushReplayedFloats('),
        body('[[gnu::always_inline]] inline u32 PushFloatsOfDraw('), body('[[gnu::noinline]] void PushDrawFloatsLeft(')])
    broken = {
        'real': None,
        'another chain taken for the last one': ('last.replay == chain && last.model == 1 && chain;', 'last.model == 1 && chain;'),
        'a new list\'s model not started over': ('      if (last.model != 1)\n        ResetConstantModel(last, 1);\n', ''),
        'the chain not kept behind a push': ('      last.pending = pending;\n      last.replay = chain;\n      *dirty = 0;', '      last.pending = pending;\n      *dirty = 0;'),
        'the chain not kept behind an empty one': ('        last.pending = pending;\n        last.replay = chain;\n        *dirty = 0;', '        last.pending = pending;\n        *dirty = 0;'),
        'a recording read from its image': ('at[g] ? at[g] : own', 'own'),
        'by place: the running device passed over': ('(mine ? own : running) + g', 'own + g'),
        'the literals behind the groups pushed again': ('          if (!behind)\n', ''),
        'the literals alone forgotten': ('            PushLiteralsWhereKept(ubo, put);', '            (void)put;'),
        'the running device passed over': ('const bool mine = !running || int64_t(set << g) < 0;', 'const bool mine = true;'),
        'the pixel shader\'s groups not its own': ('replay.groups + stage * 64', 'replay.groups'),
        'a chain without a number has its words cleared': ('if (!dirty || !chain) {', 'if (!dirty) {'),
        'recorded: another replay taken for the last one': ('last.replay != replay.replay || last.model != 1', 'last.model != 1'),
        # (Not broken here: 'last.model' (only A/B 486 changes it within a replay) and 'summary.known' (its groups are right in this world without it).)
        'recorded: a group of the running device taken for the recording\'s': ('(replay.running && (push & ~(kPixel ? replay.ps_set : replay.vs_set)))', 'false'),
        'recorded: the literals of the shader before left': ('    pending |= literal_groups;\n', ''),
        'recorded: literals not pushed over their group': ('(!same || (push & literal_groups))', '!same'),
        'recorded: runs not made yet passed over': ('  if (literals && !lr) [[unlikely]]  // (its runs are not made yet)\n    return false;\n', ''),
        'recorded: what an empty push leaves forgotten': ('      last.pending = pending;\n      dirty = 0;', '      dirty = 0;'),
        'recorded: the pushed groups left pending': ('  last.pending = pending & ~push;\n', '  last.pending = pending;\n'),
        'recorded: the pixel shader\'s places not its own': ('replay.groups + (kPixel ? 64 : 0)', 'replay.groups'),
        'recorded: the literals kept not named': ('    last.literals = literals;\n    last.literal_groups = literal_groups;', '    last.literals = literals;'),
        # port 2206: the chain's way taking what it must leave, or making it wrongly
        'the chain\'s way with a running device': ('|| given->groups || given->running)', '|| given->groups)'),
        'the chain\'s way with a recording\'s group pointers': ('|| given->groups || given->running)', '|| given->running)'),
        'the chain\'s way without a number': ('!given || !given->replay ||', '!given ||'),
        'the chain\'s way copying the next group': ('CopyGroupRawOnly(own + size_t(g) * kConstantGroupBytes, raw);', 'CopyGroupRawOnly(own + size_t(g + 1) * kConstantGroupBytes, raw);'),
        'the chain\'s way keeping a command that hands the chunk over': ('    if (end >= record::g_emit.publish_at) [[unlikely]]\n      return false;  // (it would hand the chunk over)\n', ''),
        'the chain\'s way not looking at the literals': ('if ((literals && !lr) || (lr && (!same_literals || (push & lr->groups)))) [[unlikely]]', 'if (literals && !lr) [[unlikely]]'),
        'the chain\'s way leaving its pushed groups pending': ('    pending &= ~push;\n  }\n  last.literals = literals;', '  }\n  last.literals = literals;'),
        'the chain\'s way losing the vertex stage\'s bytes': ('return PushPixelFloatsLong(device_state, replay, *ps, how, bytes);', 'return PushPixelFloatsLong(device_state, replay, *ps, how, 0);'),
        'the chain\'s way taking another chain\'s stage': ('if (!dirty || last.replay != replay.replay || last.model != 1 ||', 'if (!dirty || last.model != 1 ||'),
    }
    bad = 0
    with tempfile.TemporaryDirectory() as d:
        def run(i, name, change):  # (the text to print, whether it is as it should be)
            p = pieces
            if change:
                if p.count(change[0]) < 1:  # (two of them stand in the by-place form as well: broken in both)
                    return 'FAIL: the text to break is gone: ' + name, False
                p = p.replace(*change)
            c, exe = pathlib.Path(d) / ('t%d.cpp' % i), pathlib.Path(d) / ('t%d.exe' % i)
            c.write_text(CPP.replace('//HEADER', header).replace('//LITERALS', literals).replace('//UPLOAD', upload).replace('//PIECES', p)
                         .replace('//UNHANDED', unhanded), encoding='utf-8')
            r = subprocess.run([clang, '-std=c++20', '-O1', '-static', '-w', '-I', str(ROOT / 'app/src'), str(c), '-o', str(exe)], capture_output=True, text=True)
            if r.returncode:
                return name + ' does not compile:\n' + r.stderr[:4000], False
            r = subprocess.run([str(exe)], capture_output=True, text=True, timeout=300)
            good = (r.returncode == 0) == (name == 'real')
            return name + ': ' + (r.stdout.strip() or 'code %d' % r.returncode) + ('' if good else '\nFAIL' if name == 'real' else '\nFAIL: not noticed'), good
        with concurrent.futures.ThreadPoolExecutor(max(1, min(4, (os.cpu_count() or 2) // 2))) as pool:
            for text, good in pool.map(lambda a: run(*a), [(i, n, c) for i, (n, c) in enumerate(broken.items())]):
                print(text)
                bad += not good
    print('ok' if not bad else '%d faults' % bad)
    return bad != 0


if __name__ == '__main__':
    sys.exit(main())
