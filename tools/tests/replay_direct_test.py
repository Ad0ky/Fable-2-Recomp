#!/usr/bin/env python3
"""banjo-nx (2026-12-29, banjo_renut_replay_direct, A/B 4103): the draws of a replayed command buffer without the general entries.

The program's own DrawStateLocked, DrawAnyLocked and DrawOneLocked and, beside them, ReplayWayLocked and DrawReplayedLocked (render/draw.cpp) are
compiled with stand-ins for what they call, which write down each call, its arguments and what the kept state is then, and run on random
draws: kept states of every kind, fields, switches, unlocked textures, declarations of the game's own, split lists, steady draws that take,
refuse or refuse with their geometry made. Checked: the same calls in the same order with the same arguments, the same answer and the
same kept state behind each draw; the direct way is off with every switch it does not know. Forms broken on purpose are noticed.
(Left out of the comparison: prefetches, and a second question to SteadyMakeLocked that has said no.)
Port 2166 and banjo_renut_view_cull_recorded (A/B 4110): whether the view sees the draw is asked at the same place, or not at all where its
recording says that it is to be drawn. Behind the single draws, whole runs of ops through ReplayLean's own lines (guest/command_buffers.cpp): with
draws left out between drawn ones, by their recording or by the replay, each drawn one has the number behind the drawn one before it and the
fields of all ops between, and the short form is asked for where it would be without the others.

    python tools/tests/replay_direct_test.py [draw.cpp]        (needs a host C++ compiler; skipped without)
"""
import concurrent.futures
import os
import re
import shutil
import subprocess
import sys
import tempfile
from concurrent.futures import ThreadPoolExecutor

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
DRAW = ROOT + '/app/src/renut_engine/gpu/render/draw.cpp'
SHORT = ROOT + '/app/src/renut_engine/gpu/render/short_draw.inl'
CULL = ROOT + '/app/src/renut_engine/gpu/render/view_cull.inl'
LEAN = ROOT + '/app/src/renut_engine/gpu/guest/command_buffers.cpp'

HEAD = r'''
#include <algorithm>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <iterator>
#include <random>
#include <string>
#include <vector>
#include "renut_engine/gpu/render/recorded_view_rule.h"
#define PLUME_DEKO3D 1
#define REXCVAR_GET(x) g_key_##x
using u8 = uint8_t;
using u32 = uint32_t;
bool g_key_banjo_renut_replay_direct = true, g_key_banjo_renut_view_cull_recorded = true, g_key_banjo_renut_view_cull_recorded_verify = false,
     g_key_renut_view_cull_check = false;
namespace rex { template <typename F> bool LatchedFlag(std::atomic<int8_t> &, F ask) { return ask(); } }
namespace banjo::renut_gpu {
int g_ab_off_plain = 0;
enum { kDwEntry, kDwFastDraw, kDwFastDrawTail, kDwCount };
struct { uint64_t w[kDwCount]; } g_draw_switches;
bool MemoryLow();
}
std::string g_trace;
void Say(const char *what, uint64_t a = 0, uint64_t b = 0, uint64_t c = 0) {
  char line[160];
  snprintf(line, sizeof(line), "%s %llx %llx %llx;", what, (unsigned long long)a, (unsigned long long)b, (unsigned long long)c);
  g_trace += line;
}
bool banjo::renut_gpu::MemoryLow() { Say("memory"); return false; }
namespace d3d { constexpr u32 kDeviceOffsetRenderTargets = 0; }
namespace native { bool g_occlusion_query_open = false; }
namespace renut::gpu::census { enum { kDrawState }; bool On() { return false; } struct Scope { explicit Scope(int) {} }; }
struct DrawCall { u32 own_declaration = 0, primitive = 4, count = 9; bool indexed = false; const void *up_indices = nullptr; };
struct ReplayConstants { int n = 0; u32 view = 0; };
namespace recorded_view = renut::gpu::recorded_view;  // (the program's: recorded_view_rule.h)
bool BoneCountWanted() { return false; }
bool TwinCountWanted() { return false; }
// The other indices of a draw that writes depth alone (depth_twins.inl): here only what the draws find of the word they go by.
namespace depth_twins {
struct Twin { u32 w[8]; };
Twin g_table[1 << recorded_view::kBoxBits];
struct State { Twin *twins = g_table; } g_state;
u32 g_draw_twin = 0;
const u8 *g_draw_device = nullptr;
}
u32 g_twin_found = 0;  // ... by a draw that was made
bool g_twin_device = true;  // ... and the device's state that it finds is its own
// The pieces of a draw that its recording cut (range_cull.inl, banjo_gpu7_index_ranges): likewise.
namespace range_cull {
enum { kNotFast = 8, kNotCount };
struct { uint64_t not_taken[kNotCount] = {}; } g_state;
const recorded_view::Cut *g_draw = nullptr;
}
const recorded_view::Cut *g_cut_found = nullptr;
struct { bool stand = true, takes = true; u32 asked = 0, view = 0; const recorded_view::Cut *cut = nullptr; } g_parts;
void FindCut() { if (range_cull::g_draw) { g_cut_found = range_cull::g_draw; if (g_parts.takes) range_cull::g_draw = nullptr; } }
struct MadeGeometry { int n = 0; };
struct Restate;
struct ReplayWay { uint64_t fw = 0, ft = 0; bool direct = false, split = false, split_gate = false, unlock_relaxed = false, small = false, check = false, view_cull = false; u8 views = 0; };
struct Packets { struct { u32 ModeControl = 3, DepthControl = 0; } m_ControlPacket; } g_packets;
struct GuestDevice {
  const u8 *at;
  explicit GuestDevice(const u8 *a) : at(a) {}
  bool valid() const { return at != nullptr; }
  const Packets &dev() const { return g_packets; }
  u32 U32(u32) const { return 0; }
};
enum : u32 { kFieldShaders = 1, kFieldDecl = 2, kFieldOther = 4, kFieldSteady = 8, kFieldAlone = 16 };
constexpr u32 kFieldsSteady = kFieldSteady | kFieldAlone, kFieldsShaders = kFieldShaders | kFieldDecl;
enum { kRestateAsk = 0, kRestatePassed = 3, kSteadyNotMade = 254 };
enum { kFtUsual, kFtStateObjects, kFtSteadyShaders, kFtStateRecorded };
bool Ft(uint64_t w, u32 b) { return w >> b & 1; }
// (banjo-nx, 2026-12-30: the short form in front, short_draw.inl. Its own test is short_draw_test.py: here only what stands around it.)
enum { kFwVerify };
bool g_fast_verify = false;  // (banjo_renut_fast_draw_verify: three of four short, the others the general way)
bool Fw(uint64_t, u32) { return g_fast_verify; }
enum { kShutEntry = 9, kShutDirect = 10 };
struct { uint64_t seq = 0; u8 shut = 0; bool states = false; u32 draws = 0, replays[11] = {}; } g_short;
// (banjo_deko3d_command_stage_verify: the short draws go the usual way through a cold one, with a hash behind each.)
bool g_stage = false;
u32 g_hashed = 0;
namespace banjo::renut_gpu::record { bool StageVerify() { return g_stage; } }
void ShortHashedLocked() { ++g_hashed; }
void FastPipelineTagsTurn() {}
void SpecNamesTurn() {}
const u8 *g_short_device = nullptr;
u32 g_shut = 1, g_short_kept = 0;
u32 ShortSwitches(uint64_t, uint64_t) { return g_shut; }
bool g_states = false;  // (banjo_renut_short_state)
bool ShortStatesOn() { return g_states; }
void ShortMakeLocked(const ReplayWay &);
struct FastState {
  uint64_t seq = 0;
  uint64_t steady_seq = 0, steady_armed = 0, steady_ft = 0, surface_epoch = 7;
  u8 steady_restate = 0, steady_headers = 0, steady_primitive = 4;
  bool steady_split = false, steady_recorded = false, hooked = false;
  uint64_t steady_others = 0;
} g_fast_single;
struct ChainHint { uint64_t seq = 0; u32 fields = 0; uint64_t packet_key = 0, changed[2] = {}; bool census_material_changed = false, census_material_met = false; } g_chain_hint;
// (The runs of ops: the draws leave their numbers in the kept state, as the program's do.)
bool g_run = false;
constexpr u32 kFieldTargets = 4, kFieldsAll = 31;
void ShortMakeLocked(const ReplayWay &) { ++g_short_kept; if (g_run) g_short.seq = g_fast_single.seq == g_chain_hint.seq ? g_chain_hint.seq : 0; }
namespace steady { bool Follows(uint64_t kept, uint64_t now) { return kept && now == kept + 1; } }
const void *g_draw_resources = &g_chain_hint;
bool g_exports = false;
bool AnyPendingExports() { return g_exports; }
struct { bool behind_pass = false; } g_state_objects;
struct { bool want = false; } g_state_head;
struct { const void *target = nullptr; } g_smaa_strips;
namespace flat_frame { uint8_t g_look = 0; }  // (port 2281: no frames are generated here)
template <class D, class C, class R> void FlatNoteLocked(D, const C &, R) {}
struct { u32 target_va = 0, face = 0; uint64_t draws_skipped = 0; } g_cube_half;
bool g_cube_key = false;
bool Pgr3CubeHalfOn() { return g_cube_key; }
bool Pgr3CubeFaceSkipped(u32) { return false; }
u32 g_last_own_declaration = 0;
struct { std::atomic<u32> notes{0}; u32 seen = 0; } g_unlock_notes;
u32 g_looked = 0;  // by which of the two (a draw that goes back to the general entry looks twice)
void LookAtUnlocked() {
  if (const u32 now = g_unlock_notes.notes.load(); now != g_unlock_notes.seen) { g_unlock_notes.seen = now; Say("recheck", now); }
}
void RecheckUnlockedLocked() { g_looked |= 1; LookAtUnlocked(); }
void RecheckUnlockedRelaxedLocked() { g_looked |= 2; LookAtUnlocked(); }
u32 OobCountFirst(const u8 *, const DrawCall &call, uint64_t) { return call.count; }
bool DrawOobCut(const u8 *, const DrawCall &, const ReplayConstants *, uint64_t, u32) { return true; }
constexpr u32 kTriangleList = 4;
void NoteOwnDeclaration(u32 now, u32 &last, u32 field, u32 &fields, uint64_t &) { Say("own", now, last); if (now != last) fields |= field; last = now; }
// What this draw's calls answer.
struct { int steady = 0, shaders = 0, fast = 1; bool made = false, make = true, inner = true; u32 list_draws = 0; size_t chunk = 0;
         int small = 0; bool small_made = false;
         bool outside = false, checked = false;  // (port 2166: the view sees nothing of it; renut_view_cull_check: drawn all the same)
         bool left_out = false;  // (banjo_renut_view_cull_recorded: the replay finds nothing against what the recording found)
         int restate = 0; bool others = false, want = false, behind = false, taken = true; } g_answers;
const MadeGeometry g_made;
uint64_t Kept() { const FastState &f = g_fast_single; return f.steady_seq | f.steady_armed << 8 | uint64_t(f.steady_restate) << 16 | uint64_t(f.steady_split) << 24; }
void SteadyRunCount() { Say("run", g_fast_single.steady_armed); g_fast_single.steady_armed = 0; }
bool SteadyMakeLocked(FastState &f, uint64_t ew) { if (!g_answers.make) return false; Say("make", ew); f.steady_headers = 1; return true; }
int SteadyDrawLocked(const u8 *d, const DrawCall &c, const ReplayConstants *r, const MadeGeometry *&made, const Restate *) {
  Say("steady", uint64_t(d), uint64_t(&c) ^ uint64_t(r), Kept());
  if (!g_answers.steady && g_answers.made) made = &g_made;
  if (g_answers.steady) g_fast_single.steady_seq = g_chain_hint.seq;
  return g_answers.steady;
}
int RestateLocked(const u8 *d, const DrawCall &c, const ReplayConstants *r, const MadeGeometry *&made) {
  Say("restate", uint64_t(d), uint64_t(&c) ^ uint64_t(r), Kept());
  Say("restate's", uint64_t(made));
  g_state_head.want = !g_answers.restate && g_answers.want;
  g_state_objects.behind_pass = g_answers.behind;
  if (!g_answers.restate && g_answers.made) made = &g_made;
  if (g_answers.restate) g_fast_single.steady_seq = g_chain_hint.seq;
  return g_answers.restate;
}
bool StateTakenUpLocked(FastState &f) { Say("taken up"); f.steady_restate = kRestateAsk; if (g_answers.taken) f.steady_seq = g_chain_hint.seq - 1; return g_answers.taken; }
bool StripsKeepStateOn() { return true; }
bool StatePrimitiveOn() { return true; }
bool SteadyFieldsLocked(FastState &f, u32 fields) { if (!(fields & ~kFieldsSteady)) return true; f.steady_seq = 0; ++f.steady_others; return false; }
void AskDrawShaders(const u8 *) {}
bool DrawAnyNotedLocked(const u8 *d, const DrawCall &c, const ReplayConstants *r, const MadeGeometry *made) { Say("noted", uint64_t(d), uint64_t(&c) ^ uint64_t(r), Kept()); Say("noted's", uint64_t(made), g_fast_single.surface_epoch); return true; }
template <bool kUsual> int FastDrawLocked(const u8 *d, const DrawCall &c, const ReplayConstants *r, const MadeGeometry *made, uint64_t fw, uint64_t ft) {
  g_twin_found |= depth_twins::g_draw_twin;
  g_twin_device &= !depth_twins::g_draw_twin || depth_twins::g_draw_device == d;
  FindCut();
  Say(kUsual ? "fast" : "fast, any", uint64_t(d), uint64_t(&c) ^ uint64_t(r), Kept());
  Say("fast's", uint64_t(made), fw, ft);
  if (g_run) g_fast_single.seq = g_chain_hint.seq;
  g_fast_single.steady_seq = g_answers.fast && !g_run ? g_chain_hint.seq : 0;
  g_fast_single.steady_headers = kSteadyNotMade;
  return g_answers.fast;
}
bool DrawStateLockedInner(const u8 *d, const DrawCall &c, const ReplayConstants *r) { Say("inner", uint64_t(d), uint64_t(&c) ^ uint64_t(r), Kept()); return g_answers.inner; }
void SteadyVerifyEnd(int, uint64_t) {}
uint64_t TextureFrameLocked() { return 9; }
namespace view_cull {
struct State {
  static constexpr u32 kNone = ~0u;
  uint64_t total = 0, last_raw = 0, changed[2] = {};
  u32 fields = 0, pending = 0, last = 0;
  bool wanted = false, checked = false, proven = false;
  uint64_t reported = 0;
} g_cull;
void Report(uint64_t) {}
bool Outside(const u8 *d, const DrawCall &c, const ReplayConstants *r) {
  Say("outside", uint64_t(d), uint64_t(&c) ^ uint64_t(r));
  g_cull.checked = g_answers.checked && !g_answers.outside;
  return g_answers.outside && !(g_run && (g_chain_hint.fields & kFieldTargets));  // (a pass's first draw is made whatever it shows)
}
void After(const u8 *d, const DrawCall &c, const ReplayConstants *, bool drawn) { Say("after", drawn, uint64_t(d), uint64_t(&c)); }
void Compare(u32 view, const DrawCall &) { Say("compare", view, g_cull.proven); g_cull.proven = false; }
bool LeftOutAsRecorded(const u8 *, const DrawCall &, const ReplayConstants &, u32, bool first) { return g_answers.left_out && !first; }
void InPart(const u8 *, const DrawCall &, const ReplayConstants &replay, const recorded_view::Cut &cut) {
  ++g_parts.asked, g_parts.view = replay.view, g_parts.cut = &cut;
  if (g_parts.stand) range_cull::g_draw = &cut;
}
// (Take, Skipped and Seen are the program's: view_cull.inl.)
'''

HEAD_BEHIND = r'''
}  // view_cull
int ShortDrawLocked(const u8 *d, const DrawCall &c, const ReplayConstants &r, const ReplayWay &, const MadeGeometry *&made) {
  g_twin_found |= depth_twins::g_draw_twin;
  g_twin_device &= !depth_twins::g_draw_twin || depth_twins::g_draw_device == d;
  FindCut();
  Say("short", uint64_t(d), uint64_t(&c) ^ uint64_t(&r));
  if (!g_answers.small && g_answers.small_made) made = &g_made;
  g_short.draws += g_answers.small > 0;
  if (g_run && g_answers.small > 0) g_fast_single.seq = g_short.seq = g_chain_hint.seq;
  return g_answers.small;
}
void ShortVerifyLocked(const u8 *, const DrawCall &, const ReplayConstants &, const ReplayWay &) { Say("verified"); }
// ReplayLean's part around a draw.
struct { uint64_t seq_last = 100; } g_draw_side;
uint64_t NextChainSeq() { return ++g_draw_side.seq_last; }
void PlainToChain(uint64_t plain, uint64_t (&to)[2]) { to[0] = plain, to[1] = plain << 1; }
void ApplyBindingLocked(u32) { Say("binding"); }
struct Op { u32 fields = 0; uint64_t plain = 0; struct { u32 other = 0, binding = 0; } call; };
bool HalfLayerDrawLocked(const u8 *, const DrawCall &) { return false; }
void NoteAnyTwin(const u8 *, const DrawCall &, const ReplayConstants *) {}
void SmaaAfterStripsLocked(const u8 *) { Say("strips"); }
bool SasrtCullBothLocked(const u8 *, const DrawCall &) { return true; }
bool SasrtInertDrawLocked(const u8 *) { return true; }
struct { const void *texture = nullptr; } g_alpha_texel_open; void AlphaTexelBackLocked() {}  // (banjo_gpu4_alpha_from_texel: alpha_texel_test.py)
void InertDrawSkipped(const u8 *) { Say("inert"); }
int DrawOobTriangles(const u8 *, const DrawCall &, const ReplayConstants *, uint64_t) { return 1; }
struct { u32 list_draws = 0; } g_list;
auto &State() { g_list.list_draws = g_answers.list_draws; return g_list; }
struct UploadRing { static bool PastFirst() { Say("past the first"); return g_answers.chunk > 6; } };
struct Uploads { size_t CurrentChunk() const { return g_answers.chunk; } };
struct Video { static Uploads UploadsLocked() { return {}; } };
size_t g_split_chunks = 12;
uint32_t g_split_draws = 0;
void SplitLongFrameLocked(bool draws) { Say("split", draws); g_fast_single.steady_seq = 0; }
'''

MAIN = r'''
// A run of ops, as ReplayLean takes them: which draws are drawn, by which form, with which number, fields and chunks.
template <typename Wrong> void RunsOfOps(std::mt19937 &rng, bool verify, Wrong wrong) {
  auto below = [&](u32 n) { return u32(rng() % n); };
  auto &w = banjo::renut_gpu::g_draw_switches.w;
  uint64_t between_shorts = 0, told_behind = 0, verified = 0, in_parts = 0;
  view_cull::g_cull = {};  // (its count goes on from run to run, as in a frame)
  for (int turn = 0; turn < 30000; ++turn) {
    const bool cull = below(6) != 0;
    const int ab = below(5) ? 0 : below(2) ? 4110 : 1310;
    w[banjo::renut_gpu::kDwEntry] = 1 | (cull ? kEwViewCull : 0) | (below(2) ? kEwSplit : 0);
    w[banjo::renut_gpu::kDwFastDraw] = 1, w[banjo::renut_gpu::kDwFastDrawTail] = (uint64_t(1 + below(100)) << 8) | 1;
    banjo::renut_gpu::g_ab_off_plain = ab;
    g_cube_key = false, g_exports = false, g_shut = 0, g_stage = below(3) == 0, g_fast_verify = below(4) == 0, g_last_own_declaration = 0, g_split_draws = 0;
    g_unlock_notes.notes = 0, g_unlock_notes.seen = 0;
    g_fast_single = {}, g_chain_hint = {}, g_short = {};
    g_answers = {};
    g_run = true;
    view_cull::g_cull.checked = view_cull::g_cull.wanted = false;
    const ReplayWay way = ReplayWayLocked();
    if (!way.direct && !way.small)
      wrong("a run not taken the direct way");
    const u8 state[4] = {};
    DrawCall call;
    ReplayConstants constants;
    struct { int n; } resources;
    struct { std::vector<recorded_view::Cut> cuts; } buffer;
    uint64_t hint_last = 0, hint_plain = 0;
    u32 hint_fields = 0;
    // What the drawn draws are to find.
    uint64_t want_plain = 0, last_drawn = 0;
    u32 want_fields = 0, left_out = 0;
    bool open = false, any = false, last_short = false;
    std::vector<Op> ops(2 + below(12));
    for (Op &each : ops) {
      Op *const op = &each;
      const bool gap = below(15) == 0;  // (a draw of others between: the replay's chain ends)
      if (gap) ++g_draw_side.seq_last;
      op->fields = below(8) ? rng() & 11 : rng() & 15, op->plain = rng() & 0xFFFF;
      // The recording's word, whether the replay finds something against it, and the replay's own look.
      op->call.other = below(3), op->call.other = op->call.other == 2 ? 0x80000001u : op->call.other;
      const bool parts = below(4) == 0;  // (cut by its recording: to be drawn, by the word beside the pieces)
      if (parts) {
        op->call.other = recorded_view::InParts(u32(buffer.cuts.size()));
        buffer.cuts.emplace_back().view = below(2) ? 1 : recorded_view::Twin(below(8192), below(1 << 17));
      }
      g_parts = {below(4) != 0, below(4) != 0}, g_cut_found = nullptr;
      const uint64_t not_taken = range_cull::g_state.not_taken[range_cull::kNotFast];
      g_answers.left_out = below(4) != 0, g_answers.outside = below(3) == 0;
      const bool in_half = cull && ab != 1310, recorded = in_half && ab != 4110;
      const bool first = !hint_last || gap || ((want_fields | op->fields) & kFieldTargets);
      want_fields |= op->fields, want_plain |= op->plain;
      if (gap || !any) want_fields = kFieldsAll, want_plain = ~0ull;
      any = true;
      const bool out = recorded && !verify && op->call.other > 1 && !parts && g_answers.left_out && !first;
      const bool asked = in_half && (!recorded || verify || (op->call.other != 1 && !parts));
      const bool drawn = !out && !(asked && g_answers.outside && !(want_fields & kFieldTargets));
      // (Under banjo_renut_fast_draw_verify one short draw in four goes the general way.)
      g_answers.small = 1, g_answers.fast = 1;
      hint_plain |= op->plain, hint_fields |= op->fields;
      g_trace.clear();
      for (int once = 0; once < 1; ++once) {
LEAN_LINES
      }
      const bool drew = g_trace.find("short ") != std::string::npos || g_trace.find("fast ") != std::string::npos;
      const recorded_view::Cut *const own = parts && recorded ? &buffer.cuts.back() : nullptr;
      if (g_parts.asked != (own != nullptr) || (own && (g_parts.cut != own || g_parts.view != own->view)) || g_cut_found != (own && g_parts.stand && drawn ? own : nullptr))
        wrong("a run: the pieces of a draw not asked for, or another's, or its word", g_trace);
      if (range_cull::g_draw || range_cull::g_state.not_taken[range_cull::kNotFast] - not_taken != (own && g_parts.stand && !(drawn && g_parts.takes)))
        wrong("a run: pieces that no draw took left for the next, or not counted", g_trace);
      in_parts += g_cut_found && g_parts.takes;
      if (drew != drawn)
        wrong("a run: a draw left out that is to be drawn, or drawn that is not", g_trace);
      if (!drawn) {
        ++left_out;
        continue;
      }
      const bool all = want_plain == ~0ull;
      if (g_chain_hint.fields != want_fields || g_chain_hint.changed[0] != want_plain || g_chain_hint.changed[1] != (all ? ~0ull : want_plain << 1))
        wrong("a run: a drawn draw without the fields and chunks of those left out before it", g_trace);
      const bool shorted = g_trace.find("short ") != std::string::npos, follows = g_chain_hint.seq == last_drawn + 1;
      if (open && !gap && !all && !follows)
        wrong("a run: the number of a drawn draw is not the one behind the drawn one before", g_trace);
      if (shorted != (open && follows) && !(g_fast_verify && !shorted && open && follows))
        wrong("a run: the short form not asked where it may be, or where it may not", g_trace);
      if (all && follows && open)
        wrong("a run: a draw behind another's taken for one right behind", g_trace);
      between_shorts += shorted && last_short && left_out, told_behind += left_out && recorded && !asked, verified += g_trace.find("verified ") != std::string::npos;
      open = g_short.seq == g_chain_hint.seq && g_fast_single.seq == g_chain_hint.seq;
      if (!open)
        wrong("a run: no short draw could follow this one", g_trace);
      last_drawn = g_chain_hint.seq, last_short = shorted, left_out = 0, want_fields = 0, want_plain = 0;
    }
  }
  g_run = g_fast_verify = false;
  if (in_parts < 2000 || between_shorts < 2000 || (told_behind < 2000) != verify || verified < 2000)
    wrong("(hardly a draw left out between two short ones: this test shows nothing)");
  printf("runs of ops: %llu short draws behind another with draws left out between, %llu told by their recording behind such, %llu looked at by the fast draws' verify, %llu drawn in pieces\n",
         (unsigned long long)between_shorts, (unsigned long long)told_behind, (unsigned long long)verified, (unsigned long long)in_parts);
}
int main(int argc, char **) {
  std::mt19937 rng(4103);
  auto below = [&](u32 n) { return u32(rng() % n); };
  auto &w = banjo::renut_gpu::g_draw_switches.w;
  int bad = 0;
  uint64_t kinds[8] = {}, ways[2] = {}, shorts[3] = {}, views[3] = {}, hashed = 0, twins = 0;
  // (The verify's process: every draw is asked as well.)
  const bool verify = argc > 1;
  g_key_banjo_renut_view_cull_recorded_verify = verify;
  auto wrong = [&](const char *what, const std::string &a = {}, const std::string &b = {}) {
    if (bad++ < 6) printf("WRONG %s\n  %s\n  %s\n", what, a.c_str(), b.c_str());
  };
  for (int i = 0; i < 400000; ++i) {
    FastState f;
    const uint64_t seq = 40 + below(100);
    f.steady_seq = below(5) == 0 ? 0 : below(6) == 0 ? seq - 2 : seq - 1;
    f.steady_armed = below(3) ? 0 : 1 + below(90);
    f.steady_ft = below(16);
    f.steady_restate = u8(below(4));
    f.steady_headers = below(3) ? kSteadyNotMade : u8(below(5));
    f.steady_primitive = u8(below(8) ? 4 : 5);
    f.steady_split = below(6) == 0;
    f.steady_recorded = below(2);
    f.hooked = below(10) == 0;
    // (What the draw finds once the numbers of the draws left out before it are off, view_cull::Take.)
    const ChainHint hint = {seq, u32(below(4) ? rng() & 27 : rng() & 31), 0, {rng() & 255, rng() & 255}};
    g_exports = below(4) == 0;
    g_unlock_notes.notes = below(9) == 0;
    g_answers = {int(below(3)) - 1, int(below(3)) - 1, int(below(3)) - 1, below(4) == 0, below(4) != 0, below(2) != 0, below(200), size_t(below(14)),
                 int(below(3)) - 1, below(4) == 0, below(4) == 0, below(6) == 0, false, int(below(3)) - 1, below(2) != 0, below(3) == 0, below(4) == 0, below(4) != 0};
    // The short form's run: behind a draw that left no steady state (ShortMakeLocked), or over, or shut.
    g_shut = below(2);
    g_short = {};
    f.seq = seq - 1 - below(2);
    if (!g_shut && below(3)) {
      g_short.seq = seq - 1 - (below(8) == 0);
      if (g_short.seq == seq - 1 && f.seq == g_short.seq)
        f.steady_seq = 0, f.steady_armed = 0, f.steady_restate = kRestateAsk;
    }
    g_split_draws = below(5) == 0 ? 64 + below(100) : 0;
    g_split_chunks = below(6) == 0 ? ~size_t(0) : 12;
    DrawCall call;
    call.own_declaration = below(12) == 0;
    call.indexed = below(2);
    const u32 last_own = below(12) == 0;
    const uint64_t ew = 1 | (below(5) ? kEwSplit : 0) | (below(2) ? kEwSplitGate : 0) | (below(2) ? kEwUnlockRelaxed : 0) | (below(2) ? kEwViewCull : 0), rare = below(8) == 0 ? uint64_t(2) << below(14) : 0;
    w[banjo::renut_gpu::kDwEntry] = ew | rare;
    w[banjo::renut_gpu::kDwFastDraw] = 1 + below(100);
    w[banjo::renut_gpu::kDwFastDrawTail] = (uint64_t(1 + below(100)) << 8) | (below(30) != 0);
    g_cube_key = below(40) == 0;
    const int ab = banjo::renut_gpu::g_ab_off_plain = below(30) == 0 ? 4103 : below(8) == 0 ? 4110 : below(12) == 0 ? 1310 : below(6) == 0 ? 4342 : 0;
    const bool usual = !(rare & ~uint64_t(kEwSplit | kEwSplitGate | kEwUnlockRelaxed)) && (w[banjo::renut_gpu::kDwFastDrawTail] & 1) && !g_cube_key && ab != 4103;
    g_stage = below(2), g_states = below(2);
    const ReplayWay way = ReplayWayLocked();
    if (ab != 4103 && g_short.states != g_states)
      wrong("whether a draw with words of the state set may be short, not asked for this replay");
    u32 counted = 0;
    for (const u32 n : g_short.replays) counted += n;
    if (counted != 1 || g_short.replays[g_short.shut] != 1 || way.small != (g_short.shut == 0) || way.check != (way.small && g_stage))
      wrong("a replay not counted under what shuts the short form, or its check");
    ++ways[way.direct];
    if (way.direct != usual)
      wrong("the direct way beside a switch it does not know, or not taken");
    if (!way.direct)
      continue;
    const u8 state[4] = {};
    ReplayConstants replay;
    const auto run = g_short;
    if (way.view_cull != ((ew & kEwViewCull) != 0))
      wrong("the view not asked");
    if (way.views != (way.view_cull && ab != 4110 && ab != 1310 ? verify ? 2 : 1 : 0))
      wrong("the recordings' words gone by when they may not be, or not");
    // What its recording said of it (A/B 4110); told that it is to be drawn: no look. (Not for a declaration of the game's own: the general entries'.)
    replay.view = !way.views ? 0 : below(3) == 0 ? 0 : below(4) == 0 ? 0x80000005u : below(3) ? 1 : recorded_view::Twin(below(8192), below(1 << 17));
    // (One with other indices for it is to be drawn as one told so is; what draws it finds the word, but not in A/B 4342's off half.)
    const bool twin = recorded_view::IsTwin(replay.view), told = (replay.view == 1 || twin) && !verify && !(call.own_declaration | last_own), cull = way.view_cull && ab != 1310;
    if (told || !cull)
      g_answers.outside = g_answers.checked = false;
    const bool in_view = !g_answers.outside && !g_answers.checked;
    // Draws left out before it: their numbers, and of the last one the changes, or none (a gap).
    view_cull::State before;
    ChainHint raw = hint;
    if (way.view_cull) {
      before.total = below(3) ? below(900) : 0;
      before.pending = below(3) == 0;
      const bool behind = before.pending && below(4);
      raw.seq = seq + before.total + behind;
      before.last_raw = behind ? raw.seq - 1 : raw.seq - 2 - below(5);
      if (behind) {
        before.fields = hint.fields & rng(), before.changed[0] = hint.changed[0] & rng(), before.changed[1] = hint.changed[1] & rng();
        raw.fields &= ~before.fields | rng(), raw.changed[0] &= ~before.changed[0] | rng(), raw.changed[1] &= ~before.changed[1] | rng();
      }
    }
    ChainHint hints[2];
    view_cull::State culls[2];
    std::string traces[2];
    FastState ends[2];
    bool answers[2];
    u32 own[2], seen[2], looked[2];
    for (int k = 0; k < 2; ++k) {
      g_fast_single = f, g_chain_hint = raw, view_cull::g_cull = before, g_short = run, g_short.shut = u8(g_shut), g_short_kept = 0, g_last_own_declaration = last_own, g_unlock_notes.seen = 0, g_looked = 0, g_hashed = 0, g_twin_found = 0, g_twin_device = true, depth_twins::g_draw_device = nullptr;
      g_trace.clear();
      answers[k] = k ? DrawReplayedLocked(state, call, replay, way) : DrawStateLocked(state, call, &replay);
      traces[k] = g_trace, ends[k] = g_fast_single, own[k] = g_last_own_declaration, seen[k] = g_unlock_notes.seen, looked[k] = g_looked, hints[k] = g_chain_hint, culls[k] = view_cull::g_cull;
    }
    const FastState &a = ends[0], &b = ends[1];
    // The numbers: the same behind both ways, and what the draw found.
    for (int k = 0; k < 2; ++k)
      if (hints[k].seq != hint.seq || ((hints[k].fields ^ hint.fields) & ~u32(kFieldDecl)) || hints[k].changed[0] != hint.changed[0] || hints[k].changed[1] != hint.changed[1] ||
          culls[k].pending != u32(g_answers.outside) || culls[k].total != raw.seq - hint.seq ||
          (g_answers.outside && (culls[k].last_raw != raw.seq || culls[k].fields != hints[k].fields || culls[k].changed[0] != hint.changed[0] || culls[k].changed[1] != hint.changed[1])))
        wrong(k ? "the numbers behind the draw" : "the numbers behind the draw, the general way");
    ++views[told ? 0 : g_answers.outside ? 1 : 2];
    // Told by its recording: the look is the only thing missing. Under the verify the two are compared, once.
    if (told) {
      const size_t look = traces[0].find("outside ");
      if (way.view_cull && (look == std::string::npos || traces[1].find("outside ") != std::string::npos))
        wrong("a draw its recording has looked at", traces[0], traces[1]);
      else
        traces[0].erase(look, traces[0].find(';', look) + 1 - look);
    }
    const size_t compared = traces[1].find("compare ");
    if ((compared != std::string::npos) != (way.views == 2 && !(call.own_declaration | last_own)))
      wrong("the verify's comparison", traces[1]);
    if (twin && compared != std::string::npos && traces[1].compare(compared, 10, "compare 1 ") != 0)
      wrong("the verify asked of another word than that it is to be drawn", traces[1]);
    const bool made_fast = traces[1].find("short ") != std::string::npos || traces[1].find("fast ") != std::string::npos;
    if (depth_twins::g_draw_twin || g_twin_found != (twin && ab != 4342 && made_fast && !(call.own_declaration | last_own) ? replay.view : 0u))
      wrong("the word of other indices not found by its draw, or by another, or left standing", traces[1]);
    if (!g_twin_device)
      wrong("another device's state than the draw's for the lists' verify", traces[1]);
    twins += g_twin_found != 0;
    if (compared != std::string::npos)
      traces[1].erase(compared, traces[1].find(';', compared) + 1 - compared);
    // The short form: asked for a draw right behind the kept one and no other; in front of it all that the general entries do in front of the fast
    // draw; drawn by it, nothing behind it; given up by it, the fast draw as ever, with its geometry when that was made.
    // (What the view's question notes behind a draw is taken out: there in both, or in neither.)
    size_t noted[2];
    for (int k = 0; k < 2; ++k)
      if (noted[k] = traces[k].find("after "); noted[k] != std::string::npos)
        traces[k].erase(noted[k]);
    if (told)  // (what it notes is that a box is to be made, and none was asked for)
      noted[0] = noted[1];
    if ((noted[0] == std::string::npos) != (noted[1] == std::string::npos) || (noted[1] != std::string::npos) != (way.view_cull && !g_answers.outside && !told) &&
        !(call.own_declaration | last_own))
      wrong("a draw the view was asked for, and nothing noted behind it", traces[0], traces[1]);
    const size_t shorted = traces[1].find("short "), fasted = traces[1].find("fast ");
    if ((shorted != std::string::npos) != (!g_shut && run.seq == hint.seq - 1 && f.seq == run.seq && in_view && !(call.own_declaration | last_own)))
      wrong("the short form asked for another draw, or not for its own", traces[1]);
    // (Behind a try of the steady ways the draw may go back to the general entries, which make no short form ready: the next one is.)
    const bool tried = steady::Follows(f.steady_seq, hint.seq) || traces[1].find("restate ") != std::string::npos;
    const u32 ready = fasted != std::string::npos && !g_shut && in_view && !(call.own_declaration | last_own) && g_answers.fast > 0;
    if (g_answers.outside && !(call.own_declaration | last_own) && (!answers[0] || !answers[1] || f.seq != b.seq || g_short.seq != run.seq || b.steady_seq != f.steady_seq))
      wrong("a draw left out", traces[0], traces[1]);
    if (g_short_kept > ready || (g_short_kept != ready && !tried))
      wrong("the short form not made ready behind a drawn draw, or behind another", traces[1]);
    if (g_hashed != (g_stage && shorted != std::string::npos && g_answers.small > 0))
      wrong("a short draw without the stage's hash, or another draw with it", traces[1]);
    hashed += g_hashed;
    if (shorted != std::string::npos) {
      ++shorts[g_answers.small + 1];
      if (g_answers.small) {
        if (traces[1].substr(0, shorted) != traces[0].substr(0, traces[0].find("fast ")) || traces[1].find(';', shorted) + 1 != traces[1].size() ||
            answers[1] != (g_answers.small > 0))
          wrong("a short draw's surroundings", traces[0], traces[1]);
        continue;
      }
      traces[1].erase(shorted, traces[1].find(';', shorted) + 1 - shorted);
      if (g_answers.small_made) {
        char was[40], now[40];
        snprintf(was, sizeof(was), "fast's %llx ", (unsigned long long)&g_made), snprintf(now, sizeof(now), "fast's 0 ");
        if (const size_t at = traces[1].find(was); at != std::string::npos)
          traces[1].replace(at, strlen(was), now);
        else
          wrong("the geometry made by the short form forgotten", traces[1]);
      }
    }
    if (traces[0] != traces[1])
      wrong("other calls:", traces[0], traces[1]);
    if (answers[0] != answers[1] || own[0] != own[1] || seen[0] != seen[1] || looked[0] != looked[1])
      wrong("another answer", traces[0], traces[1]);
    if (a.steady_seq != b.steady_seq || a.steady_armed != b.steady_armed || a.steady_restate != b.steady_restate ||
        a.steady_headers != b.steady_headers || a.surface_epoch != b.surface_epoch || a.steady_others != b.steady_others)
      wrong("another kept state behind the draw", traces[0], traces[1]);
    const char *names[8] = {"steady ", "taken up ", "fast ", "inner ", "split ", "own ", "restate ", "noted "};
    for (int n = 0; n < 8; ++n)
      kinds[n] += traces[1].find(names[n]) != std::string::npos;
  }
  for (const uint64_t n : kinds)
    if (n < 2000) wrong("(a kind of draw hardly came: this test shows nothing)");
  for (int n = verify; n < 3; ++n)  // (under the verify none goes by its recording)
    if (views[n] < 2000) wrong("(hardly a draw left out, or told to be drawn: this test shows nothing)");
  for (const uint64_t n : shorts)
    if (n < 2000) wrong("(hardly a short draw: this test shows nothing)");
  if (twins < 2000) wrong("(hardly a draw with other indices: this test shows nothing)");
  if (hashed < 2000) wrong("(hardly a short draw under the stage's verify: this test shows nothing)");
  RunsOfOps(rng, verify, wrong);
  printf("%llu draws the direct way (steady %llu, a state taken up again %llu, fast %llu, whole %llu, split %llu, own declaration %llu, from its state's object %llu, noted %llu)\n",
         (unsigned long long)ways[1], (unsigned long long)kinds[0], (unsigned long long)kinds[1], (unsigned long long)kinds[2],
         (unsigned long long)kinds[3], (unsigned long long)kinds[4], (unsigned long long)kinds[5],
         (unsigned long long)kinds[6], (unsigned long long)kinds[7]);
  printf(bad ? "FAILED: %d\n" : "OK\n", bad);
  return bad != 0;
}
'''


def between(text, a, b, last=True):
    at = text.index(a)
    return text[at:text.index(b, at)] + (b if last else '')


def build_and_run(cxx, parts):
    env = dict(os.environ, PATH=os.path.dirname(cxx) + os.pathsep + os.environ.get('PATH', ''))
    with tempfile.TemporaryDirectory() as d:
        open(d + '/test.cpp', 'w', encoding='utf-8').write('\n'.join(parts))
        r = subprocess.run([cxx, '-std=c++20', '-O1', '-w', '-static', '-I', ROOT + '/app/src', '-o', d + '/test.exe', d + '/test.cpp'], capture_output=True, text=True, env=env)
        if r.returncode:
            return -1, 'does not compile:\n' + r.stderr[:3000]
        said = []
        for args in [], ['verify']:  # (a key is read once: banjo_renut_view_cull_recorded_verify in a process of its own)
            p = subprocess.run([d + '/test.exe'] + args, capture_output=True, text=True, timeout=120, env=env)
            said.append(p.stdout.strip() or 'ended with %d' % p.returncode)
            if p.returncode:
                return p.returncode, '\n'.join(said)
        return 0, '\n'.join(said)


def main():
    source = open(sys.argv[1] if len(sys.argv) > 1 else DRAW, encoding='utf-8').read().replace('\r\n', '\n')
    if 'banjo_renut_replay_direct, true' not in source:
        print('FAILED: the key is off by default')
        return 1
    cxx = os.environ.get('CXX') or shutil.which('clang++') or shutil.which('g++') or 'C:/devkitPro/msys2/clang64/bin/clang++.exe'
    if not (os.path.exists(cxx) or shutil.which(cxx)):
        print('SKIP: no host C++ compiler')
        return 0
    old = [between(source, 'enum EntrySwitch : uint64_t {', '\n};\n'),
           'uint64_t EntrySwitches() { return ::banjo::renut_gpu::g_draw_switches.w[0]; }\nuint64_t FdlWord() { return ::banjo::renut_gpu::g_draw_switches.w[1]; }\n'
           'uint64_t FdlTailWord() { return ::banjo::renut_gpu::g_draw_switches.w[2]; }\n',
           between(source, 'inline void SplitWhenLongLocked() {', '\n}\n'),
           between(source, 'inline bool DrawWholeLocked(', '\n}\n'), between(source, 'inline bool DrawOneLocked(', '\n}\n'),
           between(source, 'bool DrawAnyLocked(const u8 *device_state, const DrawCall &call, const ReplayConstants *replay, const MadeGeometry *made) {', '\n}\n'),
           between(source, '[[gnu::always_inline]] inline bool DrawBehindEntryLocked(', '\n}\n'), between(source, 'struct ViewCullTurn {', '\n};\n'),
           between(source, '[[gnu::noinline]] bool DrawSeenLocked(', '\n}\n'),
           between(source, 'bool DrawStateLocked(const u8 *device_state, const DrawCall &call, const ReplayConstants *replay) {', '\n}\n')]
    short, cull, lean = (open(f, encoding='utf-8').read().replace('\r\n', '\n') for f in (SHORT, CULL, LEAN))
    head = [HEAD, between(cull, 'inline void Take(uint64_t &raw) {\n', '\n}\n').replace('{\n', '{\n  Say("take");\n', 1),
            between(cull, 'inline void Skipped(uint64_t raw) {\n', '\n}\n').replace('{\n', '{\n  Say("skipped");\n', 1),
            between(cull, 'inline void Seen() {', '\n}\n'), HEAD_BEHIND]
    lines = between(lean, '    constants.view = way.views ?', '    g_draw_slot_extents = (extents.mask', False) + between(lean, '    if (cut) [[unlikely]]', '      DrawStateLocked(state, call, &constants);\n')
    new = [between(source, 'ReplayWay ReplayWayLocked() {', '\n}\n'), between(short, '[[gnu::noinline]] bool ShortNotLocked(', '\n}\n'),
           between(short, 'bool ShortStageCheckedLocked(', ';'), between(short, '[[gnu::cold, gnu::noinline]] bool ShortCheckedLocked(', '\n}\n'),
           between(source, '[[gnu::always_inline]] inline bool DrawReplayedSeenLocked(', '\n}\n'),
           between(source, '[[gnu::cold, gnu::noinline]] bool ShortStageCheckedLocked(', '\n}\n'),
           between(source, '[[gnu::noinline]] static bool DrawReplayedAskedLocked(', '\n}\n'), between(source, '[[gnu::noinline]] static bool DrawTwinLocked(', '\n}\n'),
           between(source, 'bool DrawReplayedLocked(', '\n}\n'),
           between(source, 'bool LeftOutAsRecordedLocked(', '\n}\n'), between(source, '[[gnu::noinline]] bool DrawInPartsLocked(', '\n}\n'),
           '//@@', lines]  # (ReplayLean's lines around a draw: into the runs of ops)
    forms = [
        (None, '', ''),
        ('the textures unlocked not looked at', '    RecheckUnlockedRelaxedLocked();\n', '    ;\n'),
        ('the other look at them', 'way.unlock_relaxed = (ew & kEwUnlockRelaxed) != 0;', ''),
        ('a declaration of the game\'s own not noted', '(call.own_declaration | g_last_own_declaration) != 0', 'false'),
        ('other fields drawn as steady', '(fields & ~kFieldsSteady) != 0', 'false'),
        ('another primitive drawn as steady', 'call.primitive != f.steady_primitive && StatePrimitiveOn()', 'false'),
        ('a state behind a pass not taken up', 'f.steady_restate == kRestatePassed && StateTakenUpLocked(f)', 'false'),
        ('no object noted', '    if (g_state_head.want)\n', '    if (false)\n'),
        ('the targets of a pass kept', '      f.surface_epoch = 0;  // (as DrawStateLocked)\n', '      ;\n'),
        ('a split list drawn steady at once', 'if (f.steady_split) [[unlikely]]  //', 'if (false)  //'),
        ('the made geometry forgotten', 'if (made) [[unlikely]] {', 'if (false) {'),
        ('the kept state left standing', '  f.steady_seq = 0;  // (as DrawOneLocked)\n', ''),
        ('the run not counted', '  if (f.steady_armed)\n    SteadyRunCount();\n', ''),
        ('no split before a fast draw', 'UploadRing::PastFirst()))  // (as DrawOneLocked', 'UploadRing::PastFirst()) && false)  // (as DrawOneLocked'),
        ('the ring not asked before a split', '(!way.split_gate || UploadRing::PastFirst()))  // (as', 'true)  // (as'),
        ('a refused draw taken for drawn', '  if (!fast) [[unlikely]]\n    return DrawStateLockedInner(device_state, call, &replay);\n', ''),
        ('a short draw behind another one', ' && g_short.seq == f.seq) [[likely]]', ') [[likely]]'),
        ('a short draw with its switches shut', 'way.small = g_short.shut == 0;', 'way.small = true;'),
        ('no split before a short draw', 'if (way.split && (!way.split_gate || UploadRing::PastFirst())) [[unlikely]]', 'if (false)'),
        ('the short form\'s geometry forgotten', 'return ShortNotLocked(device_state, call, replay, way, made);', 'return ShortNotLocked(device_state, call, replay, way, nullptr);'),
        ('the stage\'s hash forgotten', 'before)\n    ShortHashedLocked();\n', 'before)\n    ;\n'),
        ('the state\'s switch asked for no replay', '  g_short.states = ShortStatesOn();\n', ''),
        ('a replay not counted', '  ++g_short.replays[g_short.shut];\n', ''),
        ('a rare switch not seen', '(ew & ~uint64_t(kEwSplit | kEwSplitGate | kEwUnlockRelaxed | kEwViewCull)) == kEwMade', 'true'),
        ('the view not asked of a replayed draw', 'if (way.view_cull) {', 'if (false) {'),
        ('the view not asked where the recording said nothing', 'replay.view != recorded_view::kDrawn', 'replay.view > recorded_view::kDrawn'),
        ('the verify going by the recording', ' || way.views > 1) [[unlikely]]', ') [[unlikely]]'),
        ('the numbers of the draws left out before it not taken off', '    view_cull::Seen();\n  }\n', '  }\n'),
        ('... before one with other indices', '    view_cull::Seen();\n    drawn', '    drawn'),
        ('other indices in the half without them', ' && banjo::renut_gpu::g_ab_off_plain != 4342', ''),
        ('the lists\' verify without the draw\'s device', '    depth_twins::g_draw_device = device_state;\n', ''),
        ('the word of other indices left standing', '  depth_twins::g_draw_twin = 0;\n', ''),
        ('the view asked of a draw with other indices', 'recorded_view::IsTwin(replay.view) ? DrawTwinLocked(device_state, call, replay, way) : ', ''),
        ('the verify asked of the word of other indices', 'recorded_view::IsTwin(replay.view) ? recorded_view::kDrawn : replay.view', 'replay.view'),
        ('the recordings\' words gone by in the half without them', ' && ab != 4110', ''),
        ('the numbers of the draws left out taken off twice (the fast draws\' verify)',
         'DrawBehindEntryLocked(device_state, call, &replay, EntrySwitches()))\n    return false;', 'DrawStateLocked(device_state, call, &replay))\n    return false;'),
        ('what a draw left out by its recording changed not kept for the next', '        continue;\n', '        { hint_fields = 0, hint_plain = 0; continue; }\n'),
        ('a pass\'s first draw left out', ' || (hint_fields & kFieldTargets), way)', ', way)'),
        ('a draw behind others\' left out', 'hint_last != g_draw_side.seq_last || ', ''),
        ('pieces that a draw did not take left for the next', 'std::exchange(range_cull::g_draw, nullptr)', 'range_cull::g_draw'),
        ('the pieces not asked for', '  view_cull::InPart(device_state, call, replay, cut);\n', ''),
        ('a cut draw asked about like one its recording said nothing of', 'constants.view = cut->view;', 'constants.view = recorded_view::kAsk;'),
        ('another draw\'s pieces', 'recorded_view::PlaceOf(constants.view)', 'recorded_view::PlaceOf(constants.view) / 2'),
        ('pieces in the half without the recordings\' words', 'recorded_view::IsInParts(constants.view)', 'recorded_view::IsInParts(op->call.other)')]
    text = '\n'.join(new)
    bad = 0

    def form(name, was, now):
        program, around = (text.replace(was, now) if name else text).split('//@@')
        return build_and_run(cxx, head + old + [program, MAIN.replace('LEAN_LINES', around)])

    # (Each form is a program of its own: four at a time.)
    pool = concurrent.futures.ThreadPoolExecutor(4)
    results = {name: pool.submit(form, name, was, now) for name, was, now in forms if not name or text.count(was) == 1}
    for name, was, now in forms:
        if name and text.count(was) != 1:
            print('FAILED: the text to break is gone:', name)
            bad = 1
            continue
        code, said = results[name].result()
        if not name:
            print(said)
            if code:
                return 1
        else:
            print('%s: %s' % (name, 'noticed' if code > 0 else 'NOT NOTICED ' + said))
            bad |= code <= 0
    return int(bad)


if __name__ == '__main__':
    sys.exit(main())
