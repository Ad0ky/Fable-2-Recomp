#!/usr/bin/env python3
"""pgr4-nx, host slice 1 (renut_oob_first): ssasr_oob_triangles asked before a draw's short ways gives every draw the count it had when it was asked
behind them, and shuts neither way for the draws it leaves whole.

The program's own code (render/draw.cpp OobTriangleCount, OobListWhole, DrawOobCut, DrawOobTriangles, OobCountFirst, DrawAnyLocked, DrawStateLocked;
render/oob_triangles.h) runs on a made-up memory: lists of 16 and 32 bits in either byte order, starts, counts and base vertices of all kinds,
vertex buffers that end before, at and behind the last triangle's vertices, buffers too small for the call, null and physical addresses, strips, calls
with vertices or indices of their own. Only what stands behind the question is made up: the state objects, the steady draw and the draw itself, which
note what they were given.
1. One draw: the count by the plain model (the last triangle, then the whole list, no memo), the way of before and the new one: the same.
2. A frame's draws, again and again, their lists written in between: the entry word of before, the new one and the halves of A/B 4501 and 4502 draw the
   same counts in the same order, return the same and count the same cuts for the log. By the word of before no draw goes a short way at the entry; by the
   new one every whole draw that may does; each of the two halves shuts one way alone.
3. The numbers of the A/B change no kept answer, and what is kept is not named by them.
4. The program broken in several ways must be noticed.

    python tools/tests/oob_first_test.py        (needs a host C++ compiler; skipped without)
"""
import os
import re
import shutil
import subprocess
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
GPU = ROOT + '/app/src/renut_engine/gpu/'

TEST = r'''
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <random>
#include <utility>
#include <vector>
#include "renut_engine/gpu/d3d/d3d.h"
#include "renut_engine/gpu/render/index_rules.h"
#include "renut_engine/gpu/render/oob_triangles.h"
#include "renut_engine/gpu/render/steady_draw_rule.h"
#define PLUME_DEKO3D 1
#define RGPU_INFO(...) ((void)0)
#define RGPU_WARN(...) ((void)++g_warned)
#define REXCVAR_GET(x) true
int g_fail = 0;
unsigned long long g_warned = 0;
void Check(bool ok, const char *what) {
  if (!ok && g_fail++ < 8)
    std::printf("WRONG %s\n", what);
}
namespace banjo::renut_gpu {
int g_ab_off_plain = 0;
enum : unsigned { kDwEntry, kDwCount };
struct { uint64_t w[kDwCount] = {}; } g_draw_switches;
}  // namespace banjo::renut_gpu
namespace renut::gpu::census { enum { kDrawState }; struct Scope { explicit Scope(int) {} }; }
namespace renut::gpu {
constexpr u32 kArena = 1u << 18;
alignas(64) u8 g_virtual[kArena], g_physical[kArena];
template <class T> T *GuestPtr(u32 a) { return a ? reinterpret_cast<T *>(g_virtual + (a & (kArena - 1))) : nullptr; }
template <class T> T *GuestPhysicalPtr(u32 a) { return reinterpret_cast<T *>(g_physical + (a & (kArena - 1))); }
struct GuestDevice {
  const u8 *p;
  explicit GuestDevice(const u8 *device) : p(device) {}
  u32 U32(u32 at) const { u32 w; std::memcpy(&w, p + at, 4); return __builtin_bswap32(w); }
  u8 U8(u32 at) const { return p[at]; }
};
@KEPT@
struct ReplayConstants {};
struct MadeGeometry {};
@CALL@
enum : u32 { kTriangleList = 4, kTriangleStrip = 6 };
@ADDRESS@
// The store cards: a list is clean since an interval when none of its bytes was written in it or later.
uint64_t g_flush_serial = 1;
std::vector<uint64_t> g_written(kArena * 2 / 4096 + 2);
size_t PageOf(const u8 *p) { return p >= g_physical && p < g_physical + kArena ? size_t(p - g_physical) / 4096 : kArena / 4096 + size_t(p - g_virtual) / 4096; }
bool PagesClean(const u8 *p, size_t bytes, uint64_t proven) {
  for (size_t k = PageOf(p); k <= PageOf(p + bytes - 1); ++k)
    if (g_written[k] >= proven) return false;
  return true;
}
namespace flat_frame { uint8_t g_look = 0; }  // (port 2281: no frames are generated here)
template <class D, class C, class R> void FlatNoteLocked(D, const C &, R) {}
namespace {
uint64_t g_oob_draws = 0, g_oob_dropped = 0, g_oob_empty = 0, g_oob_kept = 0, g_oob_memo_hits = 0;
void OobReport() {}
void OcclusionQueryDrawDroppedLocked() {}  // fable2-nx: a dropped draw's note for an open query (queued.h)
bool OobIndexIsOwn(const GuestDevice &d) { return !oob::IndexIsVertex(d.U32(d3d::kDeviceOffsetVertexShader) & 1, d.U32(d3d::kDeviceOffsetVertexShader) & 2); }  // port 2473
@COUNT@
@ENTRY@
uint64_t g_ew = 0;
uint64_t EntrySwitches() { return g_ew; }
// What stands behind the question.
constexpr int kSteadyNotMade = 255, kFtStateObjects = 0, kRestatePassed = 1;
struct FastState { uint64_t steady_seq = 0, seq = 0, steady_armed = 0, steady_ft = 1, surface_epoch = 0; int steady_restate = 0, steady_headers = 0; bool hooked = false, steady_split = false; u32 steady_primitive = 0; } g_fast_single;
struct { uint64_t seq = 0, packet_key = 0; u32 fields = 0; } g_chain_hint;
constexpr u32 kFieldsSteady = 0xFF, kFieldShaders = 0x100, kFieldDecl = 0x200;
bool Ft(uint64_t w, int b) { return (w >> b) & 1; }
struct { bool behind_pass = false; } g_state_objects;
struct { u32 want = 0; } g_state_head;
struct Drawn { u32 count, start; int way; };
std::vector<Drawn> g_drawn;
u32 g_counted = 0;
void SteadyRunCount() { ++g_counted; }
void RecheckUnlockedLocked() {}
void RecheckUnlockedRelaxedLocked() {}
u32 g_last_own_declaration = 0;
void NoteOwnDeclaration(u32, u32, u32, u32, uint64_t) {}
void AskDrawShaders(const u8 *) {}
bool StripsKeepStateOn() { return false; }
bool StatePrimitiveOn() { return true; }
bool StateTakenUpLocked(FastState &) { return false; }
bool SteadyFieldsLocked(FastState &f, u32 fields) { if (!(fields & ~kFieldsSteady)) return true; f.steady_seq = 0; return false; }
bool SteadyMakeLocked(FastState &, uint64_t) { return true; }
bool Taken(const DrawCall &call) { return (call.start_index * 7 + call.count) % 5 != 0; }  // (whether the way has this draw)
int RestateLocked(const u8 *, const DrawCall &call, const ReplayConstants *, const MadeGeometry *&) {
  if ((g_ew & (kEwMade | kEwBeforeObject)) != kEwMade || !Taken(call)) return 0;
  g_drawn.push_back({call.count, call.start_index, 1});
  g_fast_single.seq = g_fast_single.steady_seq = g_chain_hint.seq, g_fast_single.steady_primitive = call.primitive;
  return call.count % 11 ? 1 : -1;
}
int SteadyDrawLocked(const u8 *, const DrawCall &call, const ReplayConstants *, const MadeGeometry *&, const void *) {
  if (!Taken(call)) return 0;
  g_drawn.push_back({call.count, call.start_index, 2});
  g_fast_single.seq = g_fast_single.steady_seq = g_chain_hint.seq;
  return call.count % 11 ? 1 : -1;
}
bool DrawOneLocked(const u8 *, const DrawCall &call, const ReplayConstants *, uint64_t, const MadeGeometry * = nullptr) {
  g_drawn.push_back({call.count, call.start_index, 3});
  g_fast_single.seq = g_fast_single.steady_seq = g_chain_hint.seq, g_fast_single.steady_primitive = call.primitive;
  return call.count % 11 != 0;
}
bool DrawAnyNotedLocked(const u8 *, const DrawCall &, const ReplayConstants *, const MadeGeometry *) { return false; }
@CUT@
@ANY@
}  // namespace
@STATE@
}  // namespace renut::gpu
using namespace renut::gpu;

std::mt19937_64 rng(4500);
u32 R(u32 n) { return u32(rng() % n); }
struct List { u32 ib, address, entries; bool wide; };
std::vector<List> g_lists;
void Put32(u8 *p, u32 v) { v = __builtin_bswap32(v); std::memcpy(p, &v, 4); }
const u8 *Bytes(u32 address) { return address < 0x20000000u ? GuestPhysicalPtr<const u8>(address) : GuestPtr<const u8>(address); }
void Mark(const u8 *p, size_t bytes) { for (size_t k = PageOf(p); k <= PageOf(p + bytes - 1); ++k) g_written[k] = g_flush_serial; }
// A list of quads or loose triangles over 'live' vertices, its end dead at times, some with one triangle anywhere.
void Fill(const List &l) {
  u8 *const at = const_cast<u8 *>(Bytes(l.address));
  const u32 kind = R(5), swing = 1 + R(300);
  for (u32 i = 0; i < l.entries; ++i) {
    static constexpr u32 kQuad[6] = {0, 1, 2, 0, 2, 3};
    u32 v = kind < 3 ? i / 6 * 4 + kQuad[i % 6] : i / 3 + R(swing);
    if (kind == 1 && R(64) == 0) v = R(l.wide ? 1u << 20 : 65536);
    if (l.wide && R(4) == 0) v |= R(256) << 24;  // (the byte the 360 ignores)
    if (R(4096) == 0) v = ~0u;
    if (l.wide) Put32(at + i * 4, v);
    else at[i * 2] = u8(v >> 8), at[i * 2 + 1] = u8(v);
  }
  Mark(at, size_t(l.entries) * (l.wide ? 4 : 2));
}
void Lists() {
  std::memset(g_virtual, 0, sizeof(g_virtual));
  for (u8 &b : g_physical) b = u8(rng());
  g_lists.clear();
  for (u32 i = 0; i < 24; ++i) {
    List l{0x82000000u + 64 * (i + 1), 0, 0, R(5) == 0};
    l.entries = 1 + R(2000);
    l.address = (R(2) ? 0x82000000u : R(2) ? 0u : 0xA0000000u) + 8192 * (i + 1) + 4 * R(64);
    if (R(24) == 0) l.address = 0;
    u8 *const h = GuestPtr<u8>(l.ib);
    const u32 endian = R(10) == 0 ? R(4) : l.wide ? 2 : 1;
    Put32(h, (l.wide ? 0x80000000u : 0u) | endian << 29 | (R(1u << 29) & 0x1FFFFFFF));
    Put32(h + offsetof(d3d::IndexBuffer, Address), l.address);
    Put32(h + offsetof(d3d::IndexBuffer, Size), l.entries * (l.wide ? 4 : 2) + R(2));
    if (l.address) Fill(l);
    g_lists.push_back(l);
  }
}
struct Draw { DrawCall call; u32 ib, w1; u8 stride; u32 fields, vs; };
u8 g_call_bytes[64];
alignas(16) u8 g_device[16384];
Draw Make() {
  Draw d;
  const List &l = g_lists[R(u32(g_lists.size()))];
  d.ib = R(40) == 0 ? 0 : l.ib;
  d.call.indexed = R(12) != 0;
  d.call.primitive = R(4) == 0 ? kTriangleStrip : R(30) == 0 ? R(20) : kTriangleList;
  d.call.count = R(6) == 0 ? R(9) : 1 + R(R(2) ? l.entries : 300);
  d.call.start_index = R(3) == 0 ? 0 : R(l.entries + (R(8) == 0 ? 40 : 1));
  if (d.call.start_index + d.call.count > l.entries && R(8)) d.call.count = l.entries - std::min(l.entries, d.call.start_index);
  d.call.base_vertex = R(2) == 0 ? 0 : R(6) == 0 ? -int(R(400)) : R(20) == 0 ? int(rng()) : int(R(3000));
  if (R(40) == 0) d.call.up_indices = g_call_bytes;
  if (R(40) == 0) d.call.up_vertices = g_call_bytes;
  if (R(40) == 0) d.call.tessellation = true;
  d.stride = R(30) == 0 ? 0 : R(20) == 0 ? u8(1 + R(255)) : u8(3 + R(12));
  // The range ends about where the draw's last vertices are, or anywhere; its low two bits and those above it are other fields.
  u32 last = 0;
  const u32 end = d.call.start_index + d.call.count / 3 * 3;
  if (l.address && end && end <= l.entries) {
    const u8 *const p = Bytes(l.address) + size_t(end - 1) * (l.wide ? 4 : 2);
    last = l.wide ? (u32(p[1]) << 16 | p[2] << 8 | p[3]) : (u32(p[0]) << 8 | p[1]);
  }
  const int64_t vertices = R(8) == 0 ? int64_t(R(70000)) : int64_t(last) + d.call.base_vertex + int(R(9)) - 3;
  const int64_t size = R(40) == 0 ? 0 : std::clamp<int64_t>(vertices * d.stride * 4 + (R(2) ? 0 : int(R(9)) * 4 - 16), 0, 0x3FFFFFC);
  d.w1 = u32(size) & 0x3FFFFFCu;
  d.w1 |= R(4) | R(64) << 26;
  d.fields = R(5) == 0 ? 0x100 | R(256) : R(256);
  d.vs = 0x82000000u | (R(8) == 0 ? 1 + R(3) : 0);  // (port 2473: a shader with fetches by numbers of its own, by its last two bits here)
  return d;
}
void Bind(const Draw &d) {
  const u32 at = u32(offsetof(d3d::Device, m_Constants)) + (d3d::kFirstVertexFetchIndex + d3d::StreamFetchIndex(0)) * 8;
  Put32(g_device + at + 4, d.w1);
  Put32(g_device + d3d::kDeviceOffsetIndexBuffer, d.ib);
  g_device[d3d::kDeviceOffsetStreamStrides] = d.stride;
  Put32(g_device + d3d::kDeviceOffsetVertexShader, d.vs);
}
// The rule as it reads, with nothing kept (what the 360 would draw of the list, port 394).
bool g_last_past = false;  // whether the last triangle is one past the range, by the same rule
u32 Plain(const Draw &d) {
  const DrawCall &c = d.call;
  g_last_past = false;
  if (!c.indexed || c.up_indices || c.up_vertices || c.tessellation || c.primitive != 4 || c.count < 6 || !d.stride || !(d.w1 & 0x3FFFFFCu) || !d.ib) return c.count;
  const u8 *const h = GuestPtr<const u8>(d.ib);
  const auto word = [&](u32 at) { return u32(h[at]) << 24 | u32(h[at + 1]) << 16 | u32(h[at + 2]) << 8 | h[at + 3]; };
  const u32 common = word(0), address = word(24), bytes = word(28);
  const bool wide = common >> 31;
  if (uint64_t(c.start_index) + c.count > bytes / (wide ? 4 : 2) || (common >> 29 & 3) != (wide ? 2u : 1u)) return c.count;
  const u8 *const p = Bytes(address);
  const int64_t limit = (d.w1 & 0x3FFFFFCu) / (u32(d.stride) * 4);
  std::vector<bool> past(c.count / 3);
  for (u32 i = 0; i < c.count / 3 * 3; ++i) {
    const u8 *const q = p + size_t(c.start_index + i) * (wide ? 4 : 2);
    int64_t v = wide ? (q[1] << 16 | q[2] << 8 | q[3]) : (q[0] << 8 | q[1]);
    if (wide && v == 0xFFFFFF) v = 0xFFFFFFFF;
    v += c.base_vertex;
    if (v < 0 || v >= limit) past[i / 3] = true;
  }
  g_last_past = past.back();
  if (!past.back() || (d.vs & 3)) return c.count;
  const u32 first = u32(std::find(past.begin(), past.end(), true) - past.begin());
  return std::find(past.begin() + first, past.end(), false) == past.end() ? first * 3 : c.count;
}
struct Way { std::vector<Drawn> drawn; std::vector<bool> said; uint64_t counts[4]; };

int main() {
  // (that the three numbers change the name of nothing kept: gpu/ab_kept.h, ab_kept_test.py)
  uint64_t cuts = 0, empties = 0, lists = 0, quick = 0;
  for (int round = 0; round < 120; ++round) {
    Lists();
    for (int n = 0; n < 4000; ++n) {
      const Draw d = Make();
      Bind(d);
      const u32 want = Plain(d);
      const bool past = g_last_past;
      const u32 was = d.call.indexed && d.call.count >= 6 && !d.call.up_indices ? OobTriangleCount(g_device, d.call) : d.call.count;
      const u32 now = OobCountFirst(g_device, d.call, kEwMade | kEwOobFirst), kept = OobTriangleCount(g_device, d.call);
      Check(was == want, "the way of before is not the rule");
      Check(now == want && kept == want, "asked first: another count");
      Check(OobCountFirst(g_device, d.call, kEwMade | kEwOobFirst | kEwOobVerify) == want, "with the verify: another count");
      if (d.call.primitive == 4) ++lists, quick += OobListWhole(g_device, d.call);
      if (OobListWhole(g_device, d.call)) Check(want == d.call.count, "a list to be cut called whole");
      else if (const u8 *const h = GuestPtr<const u8>(d.ib); !(h[0] & 0x80) && (h[24] | h[25] | h[26] | h[27])) Check(past, "a list in its range sent to the long question");
      cuts += want != d.call.count, empties += !want && d.call.count;
    }
  }
  Check(g_warned == 0, "the verify finds a difference");
  Check(cuts > 20000 && empties > 1000 && quick * 2 > lists, "the draws are not of all kinds");
  // The frames.
  uint64_t ways[4][4] = {}, whole = 0;
  for (int game = 0; game < 40; ++game) {
    Lists();
    std::vector<Draw> frame;
    for (int n = 0; n < 300; ++n) frame.push_back(Make());
    const auto seed = rng();
    static constexpr uint64_t kWords[4] = {kEwMade | kEwOob, kEwMade | kEwOobFirst | kEwUnlockRelaxed, kEwMade | kEwOobFirst | kEwObjectsShut, kEwMade | kEwOobFirst | kEwSteadyShut};
    Way got[4];
    std::vector<u8> memory(g_virtual, g_virtual + kArena), physical(g_physical, g_physical + kArena);
    for (int w = 0; w < 4; ++w) {
      std::memcpy(g_virtual, memory.data(), kArena), std::memcpy(g_physical, physical.data(), kArena);
      g_flush_serial += 1000;  // (nothing kept for the word before stands)
      std::fill(g_written.begin(), g_written.end(), g_flush_serial);
      ++g_flush_serial;
      rng.seed(seed);
      g_ew = banjo::renut_gpu::g_draw_switches.w[banjo::renut_gpu::kDwEntry] = kWords[w];
      g_drawn.clear(), g_fast_single = {}, g_chain_hint = {};
      g_oob_draws = g_oob_dropped = g_oob_empty = g_oob_kept = 0;
      for (int k = 0; k < 4; ++k) {
        for (const Draw &d : frame) {
          if (R(40) == 0) { ++g_flush_serial; if (R(3) == 0) if (const List &l = g_lists[R(24)]; l.address) Fill(l); }
          Bind(d);
          g_chain_hint.seq += 1 + (R(30) == 0), g_chain_hint.fields = d.fields;
          const u32 want = Plain(d);
          const size_t before = g_drawn.size();
          g_fast_single.steady_armed = R(2);
          got[w].said.push_back(DrawStateLocked(g_device, d.call, nullptr));
          Check(g_drawn.size() == before + (want != 0 || want == d.call.count) && (g_drawn.size() == before || g_drawn.back().count == want), "a draw of the frame has another count");
          const int way = g_drawn.size() == before ? 0 : g_drawn.back().way;
          ++ways[w][way];
          Check(want == d.call.count || way == 0 || way == 3, "a cut draw goes a short way");
          whole += w == 0 && want == d.call.count;
        }
      }
      got[w].drawn = g_drawn;
      const uint64_t counts[4] = {g_oob_draws, g_oob_dropped, g_oob_empty, g_oob_kept};
      std::memcpy(got[w].counts, counts, sizeof(counts));
      Check(got[w].drawn.size() == got[0].drawn.size() && std::equal(got[w].drawn.begin(), got[w].drawn.end(), got[0].drawn.begin(),
            [](const Drawn &a, const Drawn &b) { return a.count == b.count && a.start == b.start; }), "the frames' draws differ");
      Check(got[w].said == got[0].said, "a draw's answer differs");
      Check(!std::memcmp(got[w].counts, got[0].counts, sizeof(counts)), "the cuts counted for the log differ");
    }
  }
  for (int w = 0; w < 4; ++w)
    std::printf("%s: %llu left out, %llu by a state's object, %llu steady at the entry, %llu the long way\n", w == 0 ? "asked behind" : w == 1 ? "asked first " : w == 2 ? "4501's off  " : "4502's off  ",
                (unsigned long long)ways[w][0], (unsigned long long)ways[w][1], (unsigned long long)ways[w][2], (unsigned long long)ways[w][3]);
  Check(!ways[0][1] && !ways[0][2] && ways[1][1] && ways[1][2] && !ways[2][1] && ways[2][2] && ways[3][1] && !ways[3][2], "a way is not open or shut as its word says");
  std::printf("%llu lists asked, %llu cut (%llu to nothing), %.1f %% whole by the quick look; %d wrong\n", (unsigned long long)lists, (unsigned long long)cuts,
              (unsigned long long)empties, 100.0 * double(quick) / double(lists), g_fail);
  return g_fail != 0;
}
'''

BROKEN = [
    ('a vertex at the range\'s end taken for one in it', 'rule', '* int64_t(stride) > int64_t(size)', '* int64_t(stride) > int64_t(size) + stride'),
    ('one vertex too many taken for past it', 'rule', '* int64_t(stride) > int64_t(size)', '* int64_t(stride) >= int64_t(size)'),
    ('a vertex below 0 not seen', 'rule', 'base + int64_t(low) < 0 ||', ''),
    ('the greatest index of two alone', 'rule', 'high = a > b ? (a > c ? a : c) : (b > c ? b : c)', 'high = a > b ? a : b'),
    ('the last indices for the last triangle', 'draw', 'size_t(call.count / 3 - 1) * 3) * 2', 'size_t(call.count - 3)) * 2'),
    ('a shader\'s own numbers taken for vertices', 'draw', '  if (past && OobIndexIsOwn(device))', '  if (false)'),
    ('a kept answer for a shader with its own numbers', 'draw', '  if (past && OobIndexIsOwn(device))', '  if (past && !memo_on && OobIndexIsOwn(device))'),
    ('fetches by address left out', 'rule', '!bound_fetches && memory_fetches == 0', '!bound_fetches'),
    ('the start left out', 'draw', '(size_t(call.start_index) + size_t(call.count / 3 - 1) * 3) * 2', '(size_t(call.count / 3 - 1) * 3) * 2'),
    ('the base vertex left out', 'draw', '__builtin_bswap16(last[2]), call.base_vertex, size', '__builtin_bswap16(last[2]), 0, size'),
    ('32-bit lists called whole', 'draw', '  if (common & d3d::kIndexBufferCommon32Bit) [[unlikely]]\n    return false;', '  if (common & d3d::kIndexBufferCommon32Bit) [[unlikely]]\n    return true;'),
    ('the cut draw drawn whole', 'draw', '  clamped.count = count;\n', ''),
    ('the cut draw drawn, and once more whole', 'draw', '      return DrawOobCut(device_state, call, replay, entry, count);', '      DrawOobCut(device_state, call, replay, entry, count);'),
    ('the lists not asked', 'draw', '(entry & kEwOobFirst) && call.primitive == kTriangleList', '(entry & kEwOobFirst) && call.primitive == kTriangleStrip'),
    ('a list the quick look leaves to the long one drawn whole', 'draw', '? call.count : OobTriangleCount(device_state, call);', '? call.count : call.count;'),
]


def between(text, start, end, more=0):
    assert text.count(start) == 1, (start, text.count(start))
    at = text.index(start)
    return text[at:text.index(end, at + len(start)) + more]


def program(draw, head):
    fn = lambda t, start: between(t, start, '\n}\n', 3)
    parts = {
        'CALL': between(head, 'struct DrawCall {', '\n};\n', 4),
        'ADDRESS': fn(draw, 'const u8 *AddressPtr(u32 address) {'),
        'COUNT': fn(draw, 'u32 OobTriangleCount(const u8 *device_state, const DrawCall &call) {') + fn(draw, '[[gnu::noinline]] bool OobListWhole('),
        'KEPT': 'inline int AbOfKept() { return 0; }',
        'ENTRY': between(draw, 'enum EntrySwitch : uint64_t {', '\n};\n', 4),
        'CUT': fn(draw, '[[gnu::cold, gnu::noinline]] bool DrawOobCut(') + fn(draw, '[[gnu::cold, gnu::noinline]] int DrawOobTriangles(') +
               fn(draw, '[[gnu::cold, gnu::noinline]] void OobFirstVerify(') + fn(draw, '[[gnu::always_inline]] inline u32 OobCountFirst('),
        'ANY': fn(draw, '[[gnu::noinline]] bool DrawAnyLocked('),
        # (port 2166: the entry's own part, and what stands behind it; renut_view_cull itself is not looked at here)
        'STATE': fn(draw, '[[gnu::always_inline]] inline bool DrawBehindEntryLocked(') + 'bool DrawSeenLocked(const u8 *, const DrawCall &, const ReplayConstants *, uint64_t) { std::abort(); }\n' +
                 fn(draw, '\nbool DrawStateLocked(const u8 *device_state'),
    }
    source = TEST
    for name, piece in parts.items():
        source = source.replace('@%s@' % name, piece)
    return source


def main():
    cxx = os.environ.get('CXX') or shutil.which('clang++') or \
        next((p for p in ('C:/devkitPro/msys2/clang64/bin/clang++.exe',) if os.path.exists(p)), None)
    if not cxx:
        print('SKIP: no host C++ compiler')
        return 0
    read = lambda p: open(GPU + p, encoding='utf-8').read()
    files, head = {'draw': read('render/draw.cpp'), 'rule': read('render/oob_triangles.h')}, read('render/draw.h')
    bad = 0
    # The switch word: one of the two bits at most, the new one unless its key or its A/B says otherwise; the halves of 4501 and 4502 with it alone.
    make = between(files['draw'], '[[gnu::cold, gnu::noinline]] uint64_t EntrySwitchesMake() {', '\n}\n')
    for want in ('oob = REXCVAR_GET(ssasr_oob_triangles), oob_first = oob && REXCVAR_GET(renut_oob_first) && ab != 4500;', 'bit(kEwOob, oob && !oob_first);',
                 'bit(kEwOobFirst, oob_first);', 'bit(kEwObjectsShut, oob_first && ab == 4501);', 'bit(kEwSteadyShut, oob_first && ab == 4502);'):
        if want not in make:
            print('WRONG the switch word is made another way: ' + want)
            bad += 1
    entry = between(files['draw'], '[[gnu::always_inline]] inline bool DrawBehindEntryLocked(', '\n}\n')
    if not 0 < entry.find('OobCountFirst(') < entry.find('RestateLocked(') < entry.find('SteadyDrawLocked('):
        print('WRONG the question does not stand before the short ways')
        bad += 1
    work = tempfile.mkdtemp(prefix='oob_first_')
    try:
        for i, (what, which, was, now) in enumerate([(None, None, None, None)] + BROKEN):
            f = dict(files)
            if what:
                assert f[which].count(was) == 1, (what, f[which].count(was))
                f[which] = f[which].replace(was, now)
            d = '%s/%d/renut_engine/gpu/render' % (work, i)
            os.makedirs(d)
            with open(d + '/oob_triangles.h', 'w', encoding='utf-8') as out:
                out.write(f['rule'])
            path, exe = '%s/%d/t.cpp' % (work, i), '%s/%d/t.exe' % (work, i)
            with open(path, 'w', encoding='utf-8') as out:
                out.write(program(f['draw'], head))
            done = subprocess.run([cxx, '-std=c++2b', '-O1', '-w', '-I', '%s/%d' % (work, i), '-I', ROOT + '/app/src', '-I', ROOT + '/sdk/include', path, '-o', exe,
                                   *(['-static'] if os.name == 'nt' else [])], capture_output=True, text=True)
            if done.returncode:
                print(done.stderr[:5000] + '\nWRONG does not compile (%s)' % (what or 'the program'))
                bad += 1
                break
            done = subprocess.run([exe], capture_output=True, text=True, timeout=300)
            if not what:
                print(done.stdout.strip())
                bad += done.returncode != 0
                if bad:
                    break
            elif done.returncode == 0:
                print('WRONG not noticed: ' + what)
                bad += 1
            else:
                print('noticed: %s (%s)' % (what, done.stdout.split('\n')[0].strip()))
    finally:
        shutil.rmtree(work, ignore_errors=True)
    print('FAILED' if bad else 'ok')
    return bad != 0


if __name__ == '__main__':
    sys.exit(main())
