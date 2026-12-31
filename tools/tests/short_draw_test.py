#!/usr/bin/env python3
"""banjo-nx (2026-12-30, banjo_renut_short_draw, A/B 4160): the usual replayed draw's short form (render/short_draw.inl ShortDrawLocked) does to every
piece of state what FastDrawLocked<true> does.

1. The program's text: every device field, every switch that is not one of the usual ones, every word of FastState, of the shared block, of g_bound
   and every global that FastDrawLocked reads or writes is handled by the short form or stands in a list below with the reason. A word added to the
   long form and not to the short one is found here.
2. Its order: nothing is given up behind the first thing recorded; what ends a run says so (SteadyOffLocked, SteadyPassedLocked), and the
   switch, the A/B number and the verify are there.
3. The program's own expressions, compiled from both functions: which pending exports are asked for and the flags left behind it (with what a draw
   is told of them, banjo_renut_exports_told, A/B 5220, on and off: the slots, the counts and the verify's question too), whether the textures are
   filled and with what, the pipeline's number of the rest (misc), for every field and state. Then the short form's export part broken on purpose.
4. The 10 s line, compiled: it is there with nothing drawn, with what shut the form, what refused its draws and that a verify looked at nothing.

    python tools/tests/short_draw_test.py        (part 3 needs a host C++ compiler; skipped without)
"""
import concurrent.futures
import os
import re
import shutil
import subprocess
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
GPU = ROOT + '/app/src/renut_engine/gpu/'
bad = []


def check(ok, what):
    print('%-118s %s' % (what[:118], 'ok' if ok else 'WRONG'))
    if not ok:
        bad.append(what)


def read(name):
    return open(GPU + name, encoding='utf-8').read().replace('\r\n', '\n')


def plain(text):
    return re.sub(r'//[^\n]*', '', text)


def between(text, start, end, more=0):
    i = text.index(start)
    return text[i:text.index(end, i) + more]


draw = read('render/draw.cpp')
short = read('render/short_draw.inl')
long_form = plain(between(draw, 'template <bool kUsual>\n[[gnu::noinline]] int FastDrawLocked(', '\n}\n', 3))
code = plain(short)
short_form = plain(between(short, '[[gnu::noinline]] int ShortDrawLocked(', '\n}\n', 3))
make = plain(between(short, '[[gnu::noinline]] void ShortMakeLocked(', '\n}\n', 3))

STEADY = "a steady draw's: none stands behind a recorded draw with texture objects (steady_seq is 0, ShortMakeLocked asks)"
SAME = 'the same for the whole pass'
COUNT = 'a count of the report (ShortFoldLocked adds the short draws where the report needs them)'
HOST_PACKET = 'host packets are off (kFwUsualOff)'
SEARCH = "the search of before renut_spec_by_codes, which the short form needs (ShortSwitches)"

# What the long form has and the short one does not name, and why.
FIELDS = {'kFieldUnread': 'no draw reads those chunks'}
SWITCHES = {
    'kFtAskAhead': 'the pipeline entry is asked for ahead at every draw with other shaders (a prefetch)',
    'kFtTwoLines': 'prefetches',
    'kFtFloatsAny': 'only of a draw without a replay',
    'kFtFloatsAsk': 'only of a chain\'s draw (port 2206): a recording\'s groups are not asked for',
    'kFtFloatsAskEarly': 'only of a chain\'s draw (port 2206)',
    'kFtKeptHeadersShort': 'the kept slots\' guest headers (port 2205): a recorded draw compares its texture objects',
    'kFtOwnLinesAhead': 'prefetches (port 2205)',
    'kFtSteady': STEADY,
    'kFtSteadyFetch': STEADY,
    'kFwHandOverReadOnly': 'no target holds a hand-over (handed_none_gen)',
}
STATE = {
    'hooked': 'such a shader goes to the long form',
    'profile_label': 'the GPU profile times no list with a short draw', 'shaders_fast': 'asked in ShortMakeLocked',
    'targets_name': SAME,
}
SHARED = {name: SAME + ' (the viewport)' for name in ('depth_remap', 'pixel_origin', 'screen_offset', 'screen_scale', 'screen_space', 'viewport_size')}
SHARED['pad_1352'] = SAME + ' (the targets)'
GLOBALS = {
    'g_draw_cube_mask': 'always 0 with the cube twin off (ShortSwitches)', 'g_handover_targets': 'set by the fills', 'g_uip.draw_ok': 'no interface target',
    'g_held_fetch_slots_zero': 'false behind the long form, true only by DrawStateLocked', 'g_trace_draws': 'kFwUsualOff', 'g_packet_hits': HOST_PACKET,
    'g_last_draw_fast': 'a census', 'g_last_draw_fields': 'a census', 'g_last_draw_kind': 'a census',
}
GLOBALS.update({name: SEARCH for name in ('g_spec_bound_only', 'g_spec_from_keeps', 'g_spec_from_table', 'g_spec_table_made', 'g_spec_uses')})
GLOBALS.update({name: COUNT for name in ('g_fast_parts.viewport_kept', 'g_fast_parts.viewport_made', 'g_pipeline_asked', 'g_pipeline_asked_wrong',
                                         'g_target_words_same', 'g_tex_fields_by_bytes', 'g_tex_fields_narrowed')})


def found(pattern, text):
    return sorted(set(re.findall(pattern, text)))


def listed(kind, names, reasons, handled):
    left = [n for n in names if not handled(n) and n not in reasons and not n.startswith('steady_') and not n.startswith('g_fast_seldom.')]
    check(not left, 'every %s of the long form is handled or has a reason%s' % (kind, ': not ' + ', '.join(left) if left else ''))
    stale = [n for n in reasons if n not in names]
    check(not stale, 'no reason for a %s that the long form has no more%s' % (kind, ': ' + ', '.join(stale) if stale else ''))


usual = set(re.findall(r'k(?:Fw|Ft)\w+', between(draw, 'constexpr uint64_t kFwUsualOn =', 'static_assert((kFtUsualOn')))
listed('device field', found(r'\bkField[A-Z0-9]\w*', long_form), FIELDS, lambda n: re.search(r'\b%s\b' % n, short_form))
listed('switch', [n for n in found(r'\bkF[wt][A-Z]\w+', long_form) if n not in usual], SWITCHES, lambda n: re.search(r'\b%s\b' % n, code))
stores = sorted(set(found(r'\bf\.(\w+)(?:\[[^\]]*\])? = [^=]', long_form) + found(r'memcpy\(f\.(\w+)', long_form)))
listed('word of the kept state', stores, STATE, lambda n: re.search(r'\bf\.%s\b[^;=(]*(?:= )(?!=)' % n, code) or 'memcpy(f.%s' % n in code)
listed('word of the shared block', found(r'SetShared\(sc, sc\.(\w+)', long_form), SHARED, lambda n: 'sc.' + n in code)
listed('word of what is bound', found(r'g_bound\.(\w+)', long_form), {}, lambda n: 'g_bound.' + n in code)
written = sorted(set(found(r'\b(g_\w+(?:\.\w+)*) (?:=|\|=|&=|\+=) ', long_form) + found(r'(?:\+\+|--)(g_\w+(?:\.\w+)*)', long_form)))
listed('global written', written, GLOBALS, lambda n: re.search(r'\b%s\b' % re.escape(n), code))
# The kept words that the short form changes with other shaders are kept for the next one, and by the next draw of either form.
for name in ('vs', 'ps', 'host_vs', 'host_ps', 'declaration', 'shader_strides', 'declaration_from_va', 'draw_texture_mask'):
    check(re.search(r'\n    f\.%s = ' % name, short_form), 'f.%s is left behind a draw with other shaders' % name)

# 2. The order.
at = short_form.index('SetBaseVertex(')
begun = short_form.index('plume::RenderCommandList *const cmd = s.command_list;')
check(begun < at and not re.search(r'ShortLeft|ShortRanges|return 0', short_form[begun:]), 'nothing is given up behind the first thing recorded')
check(not re.search(r'PushDrawFloats|PushFloatsOfDraw|PushSharedDirty|SetPipeline|EmitFastDraw|FetchSectionLocked|BindZeroStream|MeshStreamsNew|\+\+s\.list_draws', short_form[:begun]),
      'nothing is recorded in front of it')
order = ['FindShaderLocked(', 'WholeGeometryLocked(', 'SameBytes<sizeof(m.bound)>', 'Line64Differs(', 'AnyPendingExports()', 'RefillRecordedTexturesLocked(',
         'SetBaseVertex(', 'FetchSectionLocked(', 'PushFloatsOfDraw(', 'PushSharedDirty()', 'SpecNamed(', 'ShortAlphaLocked(', 'detail::SetPipeline(',
         'ShortExtras(', 'SetDrawDepthBias(', 'ShortBlend(', 'BindZeroStream(', 'NoteFastWrites(', 'VertexTextureBarrierLocked()', 'EmitFastDraw(', 'f.seq = ']
places = [short_form.index(x) for x in order]
check(places == sorted(places), "the long form's order")
for name, body in (('SteadyOffLocked', between(draw, 'void SteadyOffLocked() {', '}\n')),
                   ('SteadyPassedLocked', between(draw, 'void SteadyPassedLocked() {', '\n}\n'))):
    text = plain(body)
    check('g_short.seq = 0' in text and 'return' not in text[:text.index('g_short.seq = 0')], name + ' ends a run of short draws')
check('c.settled = false;' in plain(between(draw, '[[gnu::noinline]] void FastPipelineMake(', '\n}\n')), 'a pipeline made again is asked whether it is a stand-in')
check(all(x in make for x in ('g_occlusion_query_open', 'fsr3::g_live', 'g_uip.active', 'gpu_profile::Timed()', 'g_early_depth_listed >= 0', 'AnyLeft()',
                              'g_surface_epoch', 'g_framebuffer_epoch', 'g_layout_epoch', 'g_handed_gen', 'viewport_tiles', 'viewport_predication',
                              'upload_replay_set', 'pushed_shared_valid', 'memexport_address', 'record::g_proxy')), 'what no field and no epoch names is asked behind a long draw')
check('SteadyOffLocked();' in plain(between(draw, 'g_bound.memexport = nullptr;  // port 1603', 'return buffer.get();')), 'an export buffer made again ends a run')
query = read('d3d/hooks/state.cpp')
check('SteadyOffLocked();' in query, "a query's begin and end end a run")
check('case 4160:' in read('banjo_renut_tuning.cpp') and re.search(r'\{4160, 416\d\}', read('ab_kept.h')) and 'ab == 4160' in short, 'A/B 4160 has its name and changes no kept answer')
check(re.search(r'REXCVAR_DEFINE_BOOL\(banjo_renut_short_draw, true,', short), 'the switch is on by default')
check('fetched.no_exports = ' in long_form and re.search(r'done\.no_exports = true;\s*if \(!FetchSectionLocked\(', short_form),
      'the buffers read by address were asked for, and the fetch section is told so (A/B 5221)')
check('InlineOps(' not in make and 'InlineOps(' not in short_form, "the stage's verify (InlineOps) refuses no short draw")
hashed = plain(between(short, '[[gnu::cold, gnu::noinline]] bool ShortCheckedLocked(', '\n}\n'))
check(0 < hashed.find('ShortHashedLocked();') < hashed.find('ShortVerifyLocked(') and 'return ShortStageCheckedLocked(' in hashed,
      "a checked short draw has the stage's hash behind it, before its own verify touches the block")
check('VerifyNote(kVfShort, what' in short and 'ShortVerifyLocked(device_state, call, replay, way);' in short, 'banjo_renut_fast_draw_verify looks at the short draws')

# (p4's two ways, A/B 4260 and 4261: the fill, the objects' look and the floats of both forms are the same calls.)
for name in ('RefillRecordedTexturesLocked(f, device_state, sc,', 'PushFloatsOfDraw(device_state,'):
    check(name in long_form and name in short_form, name.split('(')[0] + ' is what both forms call')
line = 'f.named_slots = f.textures_valid ? f.named_slots : 0u;'
check(all(0 <= x.find(line) < x.find('f.textures_valid = true;', x.find(line)) for x in (long_form, code)), 'a draw that samples nothing takes the names away behind what took the textures')
# (Small calls: the long form's questions of a call that may cover its target, all of them, and no other of its count.)
covers = plain(between(short, '[[gnu::noinline]] bool ShortCovers(', '\n}\n', 3))
check(long_form.count('CoverShapeOf(call') == 3 and long_form.count('CoverShapeOf(call, true)') == 2 and 'if (!unhanded && ' in long_form and
      all(x in covers for x in ('CoverShapeOf(call, true) >= 0', 'Fw(fw, kFwCopyDraws) && ps.unseen', 'Fw(fw, kFwUnread) && ps.unread_ask')) and
      'call.count <= u32(kCoverMost) && device_ps && ShortCovers(' in short_form and 'call.count' not in long_form,
      'a call that may cover its target is asked what the long form asks of it')
# (banjo_gpu3_depth_twins: other indices for a draw without a pixel shader alone, whichever form draws it.)
check('fw, ft, draw_streams, ps ? nullptr : vs);' in short_form and 'fw, ft, draw_streams, ps || fsr3_moves ? nullptr : vs);' in long_form,
      'both forms tell the draw command that there is no pixel shader')
# (A pixel shader that comes or goes within a pass: what the long form asks of whether the draw has one.)
asks = sorted(set(re.sub(r'\s+', ' ', x) for x in re.findall(r'(?:!ps\b|(?<![\w.])ps(?: \?| &&| \|\|| != nullptr))[^;,{)]*', long_form)))
known = sorted(['!ps ? alpha_test_func : PipelineAlphaFuncTested(ps', 'ps && (spec_words.w[35] & 80u', 'ps && first && first->samples == plume::RenderSampleCount::COUNT_1',
         'ps != nullptr', 'ps ? 0u : 2u', 'ps ? BoolSpecMaskAny(ps', 'ps ? DrawSummaryOf(*ps', 'ps ? ps->entry : nullptr', 'ps || !Fw(fw', 'ps || fsr3_moves ? nullptr : vs',
         'ps ? ps->hash : 0'])  # fable2-nx (2026-12-30): the GPU crumbs' label (fable2_gpu_crumbs; a diag, no draw answer)
check(asks == known, 'what the long form asks of whether a draw has a pixel shader is known here' + ('' if asks == known else ': ' + ' | '.join(sorted(set(asks) ^ set(known)))))
check('!kWords && m.alpha_to_mask && (ps == nullptr) != (f.depth_only || !f.ps)' in short_form and 'm.alpha_to_mask = ((u32(dev.m_ControlPacket.ColorControl) >> 4) & 1) && banjo::renut_gpu::AlphaToMaskTestOn();' in make,
      "a pixel shader that comes or goes: not where the alpha test is alpha to coverage's")
check('f.depth_only' not in re.sub(r'!kWords && !entries_changed \? f\.depth_only :|entries_changed \|= depth_only != f\.depth_only;|f\.depth_only \|\| !f\.ps|f\.depth_only = depth_only;', '', short_form), "the draw before's depth-only answer is not taken for this draw's")
# (What a draw of the whole way leaves unsaid.)
say = plain(between(short, '[[gnu::noinline]] void ShortWordsSay(', '\n}\n', 3))
store = plain(between(draw, 'void StoreFastStateLocked(', '\n}\n', 3))
check(all(x + ' = false;' in store for x in ('f.target_words_valid', 'f.bools_read', 'f.rs_sig_valid', 'f.rs_valid')) and
      'f.valid && seq && f.seq == seq' in make and 'f.bools_read = SameBytes<32>(now, g_draw_sc.booleans);' in say and 'VerifyPacketTargets(' in say,
      'the words that a whole draw leaves unsaid are looked up for the kept state of this very draw')
# 3. The same answers, by the program's own expressions.
FLAGS = r'''
#include <cstdint>
#include <cstdio>
#include <random>
#include <bit>
using u32 = uint32_t; using u8 = uint8_t;
@FIELDS@
constexpr u32 kTex = kFieldFetch | kFieldTexWords;
struct GroupSummary { u32 memory_fetches, bound_fetches; };
struct ShaderRecord { GroupSummary draw_summary; };
struct VertexDeclarationRecord { int n; };
struct F {
  uint64_t export_generation; const VertexDeclarationRecord *declaration; bool export_none, export_streams_ok, export_fetch_ok, export_index_ok, export_textures_ok;
  bool textures_valid, tex_bytes_valid, depth_only; uint64_t named_fill; u8 texture_obj[32]; u32 named_slots, texture_mask, tex_bytes_mask, draw_texture_mask, key_misc, alpha_test_func;
};
using FastState = F;
struct Call { bool indexed; const void *up_vertices = nullptr; u32 primitive; };
using DrawCall = Call; using GuestDevice = int;
uint64_t g_export_generation = 7;
// What a draw is told of the exports: the program's own words and rule.
struct DrawSlotExtents { u32 clear, zone; };
const DrawSlotExtents *g_draw_slot_extents = nullptr;
struct { u32 number = 5; } g_export_zone;
@TOLD@
u32 g_verify_mask = 0, g_verified = 0;
void ExportsToldVerify(const GuestDevice &, const DrawCall &, const ShaderRecord &, const VertexDeclarationRecord &, u32 mask, bool buffers) {
  g_verify_mask = mask, g_verified += buffers ? 1 : 0x100;
}
const GroupSummary &DrawSummaryOf(const ShaderRecord &r) { return r.draw_summary; }
u32 g_same = 0; bool g_chunks = false;
struct Chain { u32 changed; };
// The fill by names (renut_named_textures): the program's own two questions.
struct { u32 stood; u8 slot[32]; } g_resources, *g_draw_resources = &g_resources;
uint64_t g_texture_fills = 9;
enum : uint64_t { kFsNamedVerify = 1 };
uint64_t g_fill_switches = 0;
uint64_t FillSwitches() { return g_fill_switches; }
u32 g_names_looked = 0;
void VerifyNames(const FastState &, const u8 *, u32 slots) { g_names_looked |= slots; }
@NAMED@
namespace steady { bool ChunksChanged(u32, u32) { return g_chunks; } }
u32 SlotChunksOf(const F &, u32) { return 0; }
u32 SlotsWithBytesSame(const F &, const u8 *, u32 mask) { return g_same & mask; }
struct Out { u32 ask, slots; bool fill; u32 same; bool known; F f; };
bool AnyPendingExports() { return true; }
namespace d3d { constexpr u32 kTextureFetchSlots = 26; }
uint64_t g_tex_fields_narrowed, g_tex_fields_by_bytes;
constexpr uint64_t fw = 0; enum { kFwTexSlotChunks }; constexpr bool Fw(uint64_t, int) { return true; }
Out Long(F f, Call call, u32 fields, bool entries_changed, const VertexDeclarationRecord *declaration, u32 texture_mask, bool epochs, const ShaderRecord *vs) {
  const bool whole = true; const void *const made = nullptr; const GuestDevice device = 0;  // (the short form's draws: whole buffers of its own)
  const bool targets_changed = false, depth_only = f.depth_only; const u32 forced_fields = 0; const Chain chain{}; const u8 *device_state = nullptr;
@LONG_FILL@
  const bool textures_inputs = tex_fields || ((fields & kFieldVertexFetch) && (texture_mask >> d3d::kTextureFetchSlots)) || entries_changed ||
                               depth_only != f.depth_only || targets_changed || !f.textures_valid || f.texture_mask != texture_mask || epochs;
@LONG_ASK@
  const u32 ask = export_asks | u32(export_slots != 0) << 3, slots = export_slots;
  const bool export_streams = false;
@LONG_KEEP@
  return {ask, slots, textures_inputs, bytes_known ? same_bytes : ~0u, bytes_known, f};
}
enum : u32 { kAskStreams = 1, kAskFetch = 2, kAskIndex = 4, kAskTextures = 8 };
enum : u32 { kMovedNothing, kMovedTextures, kMovedMore };
u32 g_ask, g_slots, g_others;
bool g_fill_asked;  // (before the look at the objects)
bool ShortExportReads(const GuestDevice &, const DrawCall &, const ShaderRecord &, const VertexDeclarationRecord &, u32 mask, u32 ask) {
  g_slots = ask & kAskTextures ? mask : 0u;
  g_ask = g_slots ? ask : ask & ~u32(kAskTextures);  // (no slots: no question)
  return false;
}
@SHORT_NEAR@
Out Short(F f, Call call, u32 fields, bool entries_changed, const VertexDeclarationRecord *declaration, u32 texture_mask, bool epochs, const ShaderRecord *vs) {
  const GuestDevice device = 0;
  const u32 moved = epochs ? kMovedTextures : kMovedNothing; const Chain chain{}; const u8 *device_state = nullptr;
  g_ask = g_slots = 0;
@SHORT@
  g_others = others;
  return {g_ask, g_slots, fill, same_bytes, bytes_known, f};
}
u32 LongMisc(u32 primitive, u32 key_alpha_func, int ab_off) {
  const bool early_depth = false, late_depth = false; constexpr u32 kFastMiscLateDepthTest = 1u << 31;
  const Call call{true, nullptr, primitive}; const struct { bool per_instance; } geometry{false};
@LONG_MISC@
  return misc;
}
u32 ShortMisc(u32 key_misc, u32 primitive, u32 key_alpha_func) {
  F f{}; f.key_misc = key_misc; const Call call{true, nullptr, primitive};
@SHORT_MISC@
  return misc;
}
int main() {
  std::mt19937 rng(4160);
  uint64_t looked = 0, fills = 0, asks = 0, nothing = 0, told_slots = 0, verified = 0, by_name = 0, by_object = 0;
  const u32 kPass = @PASS@;
  for (u32 n = 0; n < 4000000; ++n) {
    const u32 r = rng(), q = rng(), z = rng();
    F f{};
    f.export_generation = r & 1 ? 7 : 6;
    VertexDeclarationRecord a, b;
    f.declaration = &a;
    f.export_streams_ok = r >> 1 & 7, f.export_fetch_ok = r >> 4 & 7, f.export_index_ok = r >> 7 & 7, f.export_textures_ok = r >> 10 & 7;
    f.textures_valid = r >> 13 & 7, f.tex_bytes_valid = r >> 16 & 7;
    const u32 mask = z & (z >> 8) & 0x3FFFFFF;
    f.draw_texture_mask = mask;
    f.texture_mask = (r >> 19 & 3) ? mask : mask ^ 5;
    f.tex_bytes_mask = (r >> 21 & 3) ? mask : mask & 0xF0F;
    f.depth_only = r >> 23 & 1;
    g_same = (r >> 24 & 3) ? ~0u : rng();
    g_chunks = r >> 26 & 1;
    // The last fill by names or not; of its slots, those that an op has named since.
    f.named_fill = r >> 27 & 1 ? 9 : 8;
    const u32 nm = rng();
    f.named_slots = nm & 3 ? mask | u32(rng()) : u32(rng());
    g_resources.stood = nm >> 2 & 3 ? ~0u : u32(rng()) | u32(rng());
    g_fill_switches = nm >> 4 & 1;
    // (One draw of eight with another object in a slot.)
    const u32 other_obj = nm >> 5 & 7 ? 32 : nm >> 8 & 31;
    for (u32 r = 0; r < 32; ++r) f.texture_obj[r] = u8(r), g_resources.slot[r] = u8(r == other_obj ? 99 : r);
    const u32 fields = q & 0x3FFFF & ~kPass;
    Call call{(q >> 18 & 7) != 0, nullptr, 4};
    const bool other = q >> 21 & 1, epochs = (q >> 22 & 7) == 0;
    const VertexDeclarationRecord *declaration = q >> 25 & 3 ? &a : &b;
    // Told or not, by a recording that looked at this number or another, or none; shaders with buffers read by address, by a stream's constant.
    const u32 t = rng();
    const ShaderRecord vs{{t & 3 ? 0u : 1u + (t >> 2 & 7), t >> 5 & 7 ? 0u : 2u}};
    const DrawSlotExtents extents{t >> 8 & 3 ? mask | u32(rng()) : u32(rng()), t >> 10 & 7 ? 5u : t >> 13 & 1 ? 4u : 0u};
    g_draw_slot_extents = t >> 14 & 7 ? &extents : nullptr;
    ExportsTold told[2];
    u32 questions[2], masks[2], names[2];
    Out out[2];
    for (int k = 0; k < 2; ++k) {
      g_exports_told = {};
      g_exports_told.on = t >> 17 & 3, g_exports_told.verify = (t >> 19 & 7) == 0;
      g_verify_mask = g_verified = g_names_looked = 0;
      out[k] = k ? Short(f, call, fields, other, declaration, mask, epochs, &vs) : Long(f, call, fields, other, declaration, mask, epochs, &vs);
      told[k] = g_exports_told, questions[k] = g_verified, masks[k] = g_verify_mask, names[k] = g_names_looked;
    }
    // (The names are looked at where nothing is filled: a fill has its own look. And a slot whose object is not asked for stands.)
    if (!out[0].fill && names[0] != names[1]) {
      printf("WRONG the names looked at: %X and %X\n", names[0], names[1]);
      return 1;
    }
    by_name += !out[0].fill && f.named_fill == 9 && (fields & kTex);
    if (!out[1].fill && g_others != (f.named_fill == 9 ? mask & ~(f.named_slots & g_resources.stood) : mask)) {
      printf("WRONG the slots whose objects are asked for: %X\n", g_others);
      return 1;
    }
    // Another object in a slot that may have one: the short form fills (the long one looks at the headers first, and fills then).
    if (!g_fill_asked && other_obj < 32 && (g_others >> other_obj & 1)) {
      if (!out[1].fill || out[0].fill) {
        puts("WRONG a slot with another object is not filled");
        return 1;
      }
      ++by_object;
      continue;
    }
    const Out &l = out[0], &s = out[1];
    if (told[0].buffers != told[1].buffers || told[0].others != told[1].others || told[0].slots != told[1].slots || questions[0] != questions[1] ||
        masks[0] != masks[1]) {
      printf("WRONG what a draw was told: buffers %u and %u, others %u and %u, slots %u and %u, the verify's %X %X and %X %X\n", told[0].buffers, told[1].buffers,
             told[0].others, told[1].others, told[0].slots, told[1].slots, questions[0], masks[0], questions[1], masks[1]);
      return 1;
    }
    // (a fill's bytes are read only where there is a fill; the slots kept by their bytes are the same then)
    const bool same = l.ask == s.ask && l.slots == s.slots && l.fill == s.fill && (!l.fill || (l.known == s.known && l.same == s.same)) &&
                      l.f.export_generation == s.f.export_generation && l.f.export_none == s.f.export_none &&
                      l.f.export_streams_ok == s.f.export_streams_ok && l.f.export_fetch_ok == s.f.export_fetch_ok &&
                      l.f.export_index_ok == s.f.export_index_ok && l.f.export_textures_ok == s.f.export_textures_ok;
    if (!same) {
      printf("WRONG fields %05X: asked %X and %X, slots %X and %X, filled %d and %d, bytes %X and %X, or the flags left\n", fields, l.ask, s.ask, l.slots,
             s.slots, l.fill, s.fill, l.same, s.same);
      return 1;
    }
    ++looked, fills += l.fill, asks += l.ask != 0, nothing += told[0].on && !l.ask, told_slots += told[0].slots != 0, verified += questions[0] != 0;
  }
  for (u32 primitive = 1; primitive < 64; ++primitive)
    for (u32 alpha = 0; alpha < 8; ++alpha)
      for (u32 was = 0; was < 8; ++was)
        for (int ab : {0, 1, 4103, 65535})
          if (LongMisc(primitive, alpha, ab) != ShortMisc(LongMisc(5, was, ab), primitive, alpha)) {
            puts("WRONG the pipeline's number of the rest");
            return 1;
          }
  if (fills * 10 < looked || asks * 10 < looked || fills == looked || nothing * 10 < looked || told_slots * 20 < looked || verified * 20 < looked || by_name * 50 < looked || by_object * 2000 < looked) {
    puts("WRONG the draws are too much alike");
    return 1;
  }
  printf("%llu draws (%llu told all): the same exports asked for, counts, flags left and slots filled; the same numbers\n", (unsigned long long)looked,
         (unsigned long long)nothing);
}
'''


def pieces():
    names = sorted(set(re.findall(r'\bkField[A-Z0-9]\w*', long_form)))
    values = ''.join('constexpr u32 %s = 1u << %d;\n' % (n, i) for i, n in enumerate(names))  # (which bit is which does not matter here)
    fill = between(long_form, 'const u32 tex_field_bits = ', 'const bool textures_inputs')
    ask = between(long_form, 'const bool exports_pending = ', 'uint64_t steady_sub_t1')
    keep = between(long_form, 'if (exports_pending) [[unlikely]] {', '\n  }\n', 5)
    both = between(short_form, 'bool fill = entries_changed', 'SharedConstants &sc = g_draw_sc;')
    both = re.sub(r'return ShortLeftMade\([^;]*;', 'return {};', both)
    both = both.replace('if (!fill) {', 'g_fill_asked = fill;\n  if (!fill) {', 1)
    told = plain(between(draw, 'struct ExportsTold {', 'ExportsTold g_exports_told;\n', len('ExportsTold g_exports_told;\n'))) + \
        plain(between(draw, '[[gnu::always_inline]] inline u32 TexturesNearExports(', '\n}\n', 3))
    near = plain(between(short, '[[gnu::noinline]] bool ShortExportsNear(', '\n}\n', 3))
    named = ''.join(plain(between(draw, '[[gnu::always_inline]] inline %s(' % n, '}\n', 2)) for n in ('bool NamedFillLast', 'u32 NamedSlotsStanding'))
    return {'NAMED': named, 'TOLD': told, 'SHORT_NEAR': near, 'FIELDS': values, 'LONG_FILL': fill, 'LONG_ASK': ask, 'LONG_KEEP': keep, 'SHORT': both,
            'LONG_MISC': between(long_form, 'const u32 misc = call.primitive', ';', 1), 'SHORT_MISC': between(short_form, 'const u32 misc = ', ';', 1),
            'PASS': between(short_form, 'constexpr u32 kPass = ', ';')[len('constexpr u32 kPass = '):]}


BROKEN = (  # (what, where, the text, the text instead)
    ('another object in a slot not filled', 'SHORT', 'fill = differ != 0;', ''),
    ('a slot that an op has named taken for the last fill\'s', 'SHORT', 'fill |= others != 0;', ''),
    ('the names not looked at under their verify', 'SHORT', 'VerifyNames(f, device_state, texture_mask);', ';'),
    ('the objects of slots that stand asked for, or of others not', 'SHORT', 'named ? texture_mask & ~NamedSlotsStanding(f) : texture_mask', 'texture_mask'),
    ('a slot near an export not asked for', 'SHORT', 'TexturesNearExports(texture_mask) | reads.memory_fetches', 'reads.memory_fetches'),
    ('a buffer read by address not asked for', 'SHORT', '| reads.memory_fetches | reads.bound_fetches', '| reads.bound_fetches'),
    ('the verify not asked', 'SHORT', '| u32(g_exports_told.verify)', ''),
    ('a draw told all not counted', 'SHORT', '++g_exports_told.buffers;', ';'),
    ('told in 5220\'s off half', 'SHORT', 'if (g_exports_told.on)', 'if (true)'),
    ('the index buffer\'s flag', 'SHORT', 'f.export_index_ok = call.indexed ||', 'f.export_index_ok ='),
    ('an older answer kept behind another export', 'SHORT_NEAR', 'stale = moved || entries_changed', 'stale = entries_changed'),
    ('a stream constant\'s draw told', 'SHORT_NEAR', 'told_buffers = !summary.bound_fetches', 'told_buffers = true'),
    ('the slots not counted', 'SHORT_NEAR', 'g_exports_told.slots += u32(std::popcount(slots));', ''),
)


def compiled():
    cxx = os.environ.get('CXX') or shutil.which('clang++') or shutil.which('g++') or \
        next((p for p in ('C:/devkitPro/msys2/clang64/bin/clang++.exe', 'C:/Program Files/LLVM/bin/clang++.exe') if os.path.exists(p)), None)
    if not cxx:
        print('SKIP part 3: no host C++ compiler')
        return

    def run(parts):
        source = FLAGS
        for name, piece in parts.items():
            source = source.replace('@%s@' % name, piece)
        work = tempfile.mkdtemp(prefix='short_draw_')
        try:
            path, exe = work + '/test.cpp', work + '/test.exe'
            with open(path, 'w', encoding='utf-8') as out:
                out.write(source)
            done = subprocess.run([cxx, '-std=c++20', '-O1', '-w', path, '-o', exe, *(['-static'] if os.name == 'nt' else [])], capture_output=True, text=True)
            if done.returncode:
                return None, done.stderr[:5000]
            done = subprocess.run([exe], capture_output=True, text=True)
            return done.returncode, done.stdout.strip() or 'exit code %d' % done.returncode
        finally:
            shutil.rmtree(work, ignore_errors=True)

    parts = pieces()
    code, said = run(parts)
    if code is None:
        print(said)
        return check(False, "the two forms' expressions compile")
    check(code == 0, said)
    # (Each broken form is a program of its own: four at a time.)
    pool = concurrent.futures.ThreadPoolExecutor(4)
    results = {what: pool.submit(run, dict(parts, **{where: parts[where].replace(text, instead)}))
               for what, where, text, instead in BROKEN if parts[where].count(text) == 1}
    for what, where, text, instead in BROKEN:
        if parts[where].count(text) != 1:
            check(False, 'the text to break is gone: ' + what)
            continue
        code, said = results[what].result()
        check(code == 1 and said.startswith('WRONG'), 'noticed: ' + what + ('' if code == 1 else ' (%s)' % said[:60]))


REPORT = r'''
#include <cstdint>
#include <cstdio>
#include <iterator>
#include <string>
#include <utility>
using u32 = uint32_t; using u8 = uint8_t;
namespace fmt {
std::string S(const char *s) { return s; }
std::string S(uint64_t n) { return std::to_string(n); }
template <class... A> std::string format(const char *f, A... a) {
  const std::string values[] = {S(a)..., ""};
  std::string out;
  size_t n = 0;
  for (; *f; ++f)
    if (f[0] == '{' && f[1] == '}') out += n < sizeof...(A) ? values[n] : "MISSING", ++n, ++f;
    else out += *f;
  return n == sizeof...(A) ? out : "ANOTHER NUMBER OF VALUES";
}
}
@WHY@
@TOTALS@
@SHUT@
@REFUSED@
bool banjo_renut_fast_draw_verify = false, g_stage = false;
#define REXCVAR_GET(x) x
namespace banjo::renut_gpu::record { bool StageVerify() { return g_stage; } }
@REPORT@
int main() {
  int bad = 0;
  auto look = [&](const char *what, const std::string &line, const char *text, bool there = true) {
    if ((line.find(text) != std::string::npos) != there && bad++ < 4) printf("WRONG %s: %s\n", what, line.c_str());
  };
  std::string line = ShortReport();
  look("nothing at all", line, "short draws (banjo_renut_short_draw, A/B 4160): 0, ");
  look("nothing at all", line, "replays: 0 open");
  look("no verify", line, "verify", false);
  look("no state's words", line, "words of the state", false);
  g_short_totals.states_taken = 700, g_short_totals.states_same = 41;
  for (u32 i = 0; i < 8; ++i) g_short_totals.state_words[i] = 501 + i;
  g_short_totals.left[kShStateDepth] = 91, g_short_totals.left[kShStateView] = 92;
  line = ShortReport();
  look("the state's words", line, "with words of the state set (banjo_renut_short_state, A/B 4163): 700, by what is another: 501 the blend 502 the colour mask 503 the "
       "depth test 504 the stencil's 505 the cull mode 506 alpha to coverage or the clip 507 the alpha test 508 its reference, 41 nothing of these");
  look("the state's reasons", line, "91 a depth target that the state's words may drop");
  look("the state's reasons", line, "92 the viewport");
  banjo_renut_fast_draw_verify = g_stage = true;
  g_short_totals.refused[7] = 630000, g_short_totals.replays[kShutNone] = 900;
  line = ShortReport();
  look("all refused", line, "not begun: 630000 no recorder");
  look("all refused", line, "replays: 900 open");
  look("all refused", line, "verify: 0 looked at, 0 DIFFER");
  look("all refused", line, "the stage's hash behind 0 of them");
  for (u32 i = 1; i < kShutCount; ++i) {
    g_short_totals.replays[i] = 70 + i;
    line = ShortReport();
    look("shut", line, (std::to_string(70 + i) + " shut: " + kShortShut[i]).c_str());
  }
  look("the counts begin anew", ShortReport(), " shut: ", false);
  printf(bad ? "%d wrong\n" : "the 10 s line always speaks: nothing drawn, all refused, every reason to be shut, a verify that looked at nothing\n", bad);
  return bad != 0;
}
'''


def report():
    parts = {'WHY': between(draw, 'enum ShortWhy : u32 {', '};\n', 3), 'TOTALS': between(short, 'struct ShortTotals {', '} g_short_totals;\n', 18),
             'SHUT': between(short, 'enum ShortShut : u8 {', '\nstatic_assert('), 'REFUSED': between(short, 'constexpr const char *kShortRefused[] = {', '};\n', 3),
             'REPORT': between(short, 'std::string ShortReport() {', '\n}\n', 3)}
    source = REPORT
    for name, piece in parts.items():
        source = source.replace('@%s@' % name, piece)
    built = build(source)
    if built is not None:
        check(built[0] == 0, built[1])


def build(source):
    cxx = os.environ.get('CXX') or shutil.which('clang++') or shutil.which('g++') or 'C:/devkitPro/msys2/clang64/bin/clang++.exe'
    if not (os.path.exists(cxx) or shutil.which(cxx)):
        print('SKIP part 4: no host C++ compiler')
        return None
    work = tempfile.mkdtemp(prefix='short_draw_')
    try:
        path, exe = work + '/test.cpp', work + '/test.exe'
        with open(path, 'w', encoding='utf-8') as out:
            out.write(source)
        done = subprocess.run([cxx, '-std=c++20', '-O1', '-w', path, '-o', exe, *(['-static'] if os.name == 'nt' else [])], capture_output=True, text=True)
        if done.returncode:
            return 1, done.stderr[:3000]
        done = subprocess.run([exe], capture_output=True, text=True)
        return done.returncode, done.stdout.strip() or 'exit code %d' % done.returncode
    finally:
        shutil.rmtree(work, ignore_errors=True)


compiled()
report()
print('%d wrong' % len(bad) if bad else 'all ok')
sys.exit(1 if bad else 0)
