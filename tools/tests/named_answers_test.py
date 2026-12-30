#!/usr/bin/env python3
"""banjo-nx (2026-12-30, banjo_renut_named_answers, A/B 4311): a draw's spec answers and its pipeline by their name in the last frame's order.

The renderer's own code (render/named_answers.inl, spec_order.h, state_numbers.h, and SpecByCodes with all that spec_codes_test.py cuts out of
render/draw.cpp) runs over a town: passes with targets, masks and scalars of their own, 1,600 draws a frame in the same order with some left out, put in and
moved, slots whose type or sampler changes now and then, scaled and volume textures, other byte orders, bound fetches, sizes that move, answers made over,
all of them forgotten, the scalars' numbers and the states' numbers begun again.

1. Every draw's answers are the ones that would be made for its words, whatever the names say.
2. In a quiet town nearly every draw is answered by its name, and the state is looked at a few times for each change.
3. The verify finds nothing, and finds a name that lies.
4. Forms broken on purpose are noticed: each thing that a state or a name stands for left out.
5. The order alone (spec_order.h): places, pipelines and states come back as they were noted; a full list; the numbers alone (state_numbers.h).
6. In the source: the short form compares the named pipeline's entry whole, and says where it was when the name was wrong; the switch is looked at once a
   replay; A/B 4311 has its name and changes no kept answer.

Run: python tools/tests/named_answers_test.py
"""
import pathlib
import re
import shutil
import subprocess
import sys
import tempfile

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent))
import spec_codes_test as codes  # noqa: E402

RENDER = codes.RENDER

TOWN = r'''
uint64_t g_answered = 0, g_quiet = 0, g_quiet_named = 0, g_quiet_states = 0;
struct Pass { u32 mask, targets; float scale; };
// The scalars' numbers begin again while the draws do not ask by a name: the number that the state had stands for other scalars now.
template <class R> bool Numbers(R &r) {
  Begin();
  g_order = true, g_verify = false, kSpecScalarsMost = 40;
  static ShaderCacheEntry vs, ps;
  vs.textureFetchMask = 0, ps.textureFetchMask = 3;
  State s{};
  s.vs = &vs, s.ps = &ps, s.mask = 7, s.scale = 1.0f;
  Textures(s, r, true);
  for (auto &t : s.tex) t.word = 3;
  const uint64_t before = g_wrong;
  for (u32 f = 0; f < 3; ++f) ++g_frame, Names(1), Draw(s, r, false), g_held = {};
  const u32 number = g_shared_marks.scalars_no;
  ++g_frame, Names(0), Draw(s, r, false);
  do s.scale += 1.0f, g_held = {}, Draw(s, r, false);
  while (g_shared_marks.scalars_no != number);
  ++g_frame, Names(1), g_held = {}, Draw(s, r, false);
  return g_wrong == before;
}
int main(int argc, char **argv) {
  std::mt19937 r(4311);
  g_switches = kSsDeko3D | kSsStackLayers | kSsTexelStepSize | kSsTexelStepRcp | kSsPreshaderRcp, g_table = 16384, g_model = true;
  int bad = 0;
  uint64_t states = 0, asked = 0, verified = 0, differ = 0, forgotten = 0;
  if (!Numbers(r)) ++bad, std::printf("FAIL: older scalars by their number; answers that are not the draw's; "), g_wrong = 0;
  for (int run = 0; run < 24; ++run) {
    Begin();
    g_order = true, g_verify = false;
    const bool quiet = run % 3 == 0, verify = run % 6 == 5;
    kSpecScalarsMost = run % 4 == 1 ? 40 : 0xFFFF;
    for (u32 s = 0; s < kSlots; ++s) SetDims(s, 1 + r() % 512, 1 + r() % 512, 1u << (r() % 4));
    std::vector<ShaderCacheEntry> vs(12), ps(20);
    for (auto &e : vs) e.textureFetchMask = 0, e.vertexFetchMemoryMask = r() % 3 ? 1u << r() % 4 | 1u << r() % 8 : 0u;
    for (auto &e : ps) e.textureFetchMask = r() & r() & 0xFFFFu | 3u;
    Pass passes[5];
    for (u32 p = 0; p < 5; ++p) passes[p] = {p % 2 ? 0xFFFFu : 7u, p % 3, 1.0f + float(p / 2)};
    std::vector<State> kinds(360);
    for (State &s : kinds) {
      const u32 pair = r() % 60;
      s.vs = &vs[pair % 12], s.ps = &ps[pair * 7 % 20], s.per_instance = !quiet && r() % 40 == 0, s.is_bound = !quiet && s.vs == &vs[2];
      const Pass &p = passes[(&s - &kinds[0]) / 72];
      s.mask = p.mask, s.targets = p.targets, s.scale = p.scale;
      Textures(s, r, true);
      for (auto &t : s.tex) {  // (nearly all are plain ones with the same sampler's words)
        const bool plain = quiet ? r() % 200 != 0 : r() % 60 != 0;
        t.word = plain ? 3u + r() % 8 : t.word, t.sampler = plain ? 0u : t.sampler;
        if (!plain && !quiet && r() % 4) t.dim = r() % 2, t.word = (t.dim ? 1u << 31 : (1 + r() % 7) << 26) | u32(3 + r() % (kSlots - 3));
      }
      for (u32 &o : s.orders) o = !quiet && r() % 300 == 0 ? r() % 4 : 2;
      for (auto &b : s.bound) b[0] = 64 + r() % 3, b[1] = r() % 4, b[2] = 4 * (1 + r() % 3), b[3] = r() % 3;
    }
    std::vector<u32> order(1600);
    for (u32 n = 0; n < 1600; ++n) order[n] = n * 5 / 1600 * 72 + r() % 72;
    for (u32 f = 0; f < 14; ++f) {
      // (port 2218: once a frame, by the frame before's number too)
      if (run % 5 == 1) Names(verify ? 2 : 1), ++g_frame; else ++g_frame, Names(verify ? 2 : 1);
      const uint64_t named = g_spec_state.named + g_spec_names.renewed, looked = g_spec_names.states;
      const u32 gap = r() % 1600, left_out = quiet ? r() % 4 : r() % 60;
      uint64_t drawn = 0;
      for (u32 n = 0; n < 1600; ++n) {
        if (n >= gap && n < gap + left_out) continue;
        if (!quiet) {
          if (r() % 60 == 0) order[n] = r() % 360;
          if (r() % 80 == 0) Draw(kinds[r() % 360], r, false), ++drawn;  // (one more)
          State &s = kinds[r() % 360];
          if (r() % 100 == 0) { State t = s; Textures(t, r, false); const u32 k = r() % 26; s.tex[k] = t.tex[k]; g_held = {}; }
          if (r() % 300 == 0) s.scale = float(1 + r() % 12), g_held = {};
          if (r() % 100 == 0) { auto &b = s.bound[r() % 4]; b[1 + r() % 2] = r() % 9; g_held = {}; }
          if (r() % 40 == 0) {  // (a scaled or stacked texture for one of another size: the same code)
            auto &t = s.tex[std::countr_zero(s.ps->textureFetchMask & ~(r() % 4))];
            if (t.dim == 1 || t.word >> 26 & 7u) t.word = (t.word & ~0xFFFFFu) | u32(3 + r() % (kSlots - 3)), g_held = {};
          }
          if (r() % 300 == 0) s.mask = r() % 2 ? 0xFFFFu : r() % 8, g_held = {};
          if (r() % 300 == 0) s.targets = r() % 3, g_held = {};
          if (r() % 300 == 0) s.per_instance = !s.per_instance, g_held = {};
          if (r() % 200 == 0) { const u32 i = std::countr_zero(s.vs->vertexFetchMemoryMask | 1u << 31); s.orders[i] = r() % 4; g_held = {}; }
          if (r() % 4000 == 0) { const u32 s = 1 + r() % (kSlots - 1); r() % 5 ? SetDims(s, 1 + r() % 512, 1 + r() % 512, 1u << (r() % 4)) : SetDims(s, 0, 0, 0); }
          if (r() % 2000 == 0) g_surfaces[r() % 4].color_info_word ^= 1u << (16 + r() % 8), g_held = {};
          if (r() % 3000 == 0) { ++forgotten, ForgetSpecKeepLocked(); g_held = {}; }
          if (r() % 1500 == 0) {  // (a shader set up again where another was: another cache entry, or one with other fetches)
            ShaderCacheEntry &e = ps[r() % 20];
            for (State &o : kinds) if (o.ps == &e) o.ps = &ps[(&e - &ps[0] + 7) % 20];
            g_held = {};
          }
        }
        Draw(kinds[order[n]], r, false), ++drawn;
      }
      if (quiet && f > 1) g_quiet += drawn, g_quiet_named += g_spec_state.named + g_spec_names.renewed - named, g_quiet_states += g_spec_names.states - looked;
      asked += drawn;
    }
    g_answered += g_spec_state.named + g_spec_names.renewed;
    states += g_spec_names.states, verified += g_spec_names.verified, differ += g_spec_names.differ;
    g_spec_names = {};
    for (u32 i = 0; i < 4; ++i) g_surfaces[i].color_info_word = i * 0x30000u;
  }
  std::printf("%llu draws, %llu wrong; %llu by their name; in a quiet town %llu of %llu with %llu looks at the state; %llu states looked up, %u contents; %llu times all forgotten; the verify: %llu looked at, %llu differ",
              (unsigned long long)asked, (unsigned long long)g_wrong, (unsigned long long)g_answered, (unsigned long long)g_quiet_named, (unsigned long long)g_quiet, (unsigned long long)g_quiet_states,
              (unsigned long long)states, g_spec_states.Made(), (unsigned long long)forgotten, (unsigned long long)verified, (unsigned long long)differ);
  if (g_wrong) std::printf("; FAIL: answers that are not the draw's"), ++bad;
  if (differ) std::printf("; FAIL: the verify finds a name that lies"), ++bad;
  if (verified < 5000) std::printf("; FAIL: the verify looks at nothing"), ++bad;
  if (g_quiet_named * 100 < g_quiet * 93) std::printf("; FAIL: the names answer too little"), ++bad;
  if (g_quiet_states * 10 > g_quiet) std::printf("; FAIL: the state is looked up at every draw"), ++bad;
  std::printf("\n");
  return bad;
}
'''

ALONE = r'''
#include <cstdio>
#include <cstring>
#include <map>
#include <random>
#include <vector>
#include "spec_order.h"
#include "state_numbers.h"
using namespace renut::gpu;
SpecOrderLists g_lists;
constinit SpecOrder g_order(g_lists);
int main() {
  int bad = 0;
  std::mt19937 r(5);
  // What a frame notes is what the next one reads; a list too long ends; the names keep their parts apart.
  using O = SpecOrder;
  for (uint32_t count : {0u, 1u, 700u, O::kMost - 1, O::kMost, O::kMost + 1, O::kMost + 900}) {
    static uint16_t frame = 0;
    struct Note { uint32_t at, pipeline, state, made; };
    std::vector<Note> notes(count);
    g_order.Guess(++frame);
    for (Note &n : notes) {
      n = {uint32_t(r() % O::kPlaces), uint32_t(r() % O::kPipelines), uint32_t(1 + r() % O::kStates), uint32_t(1 + r() % 0xFFFFFF)};
      if (&n == &notes[0]) n = {O::kPlaces - 1, O::kPipelines - 1, O::kStates, 0xFFFFFF};
      g_order.Wrong(n.at), g_order.Holds(n.at, n.state, n.made), g_order.PipelineIs(n.pipeline);
      if (g_order.LastPipeline() != n.pipeline) { std::printf("FAIL: the pipeline just noted\n"); return 1; }
    }
    uint64_t name = g_order.Guess(++frame);
    for (uint32_t i = 0; i < std::min(count, O::kMost); ++i) {
      const Note &n = notes[i];
      if (!(O::At(name) == n.at && O::Pipeline(name) == n.pipeline && O::State(name) == n.state && O::Made(name) == n.made) && i + 1 < O::kMost) {
        std::printf("FAIL: place %u of %u is not what was noted\n", i, count);
        return 1;
      }
      if (name != g_order.Next()) { std::printf("FAIL: the next place\n"); return 1; }
      name = g_order.Right(name);
    }
    if (name) std::printf("FAIL: a list of %u does not end\n", count), ++bad;
    // Taken over by a frame that only said yes; then without their states.
    g_order.Guess(++frame);
    if (count && !O::State(g_order.Next())) std::printf("FAIL: a state lost with its place\n"), ++bad;
    g_order.ForgetStates();
    name = g_order.Next();
    if (count && (O::State(name) || O::At(name) != notes[0].at || O::Pipeline(name) != notes[0].pipeline)) std::printf("FAIL: the states forgotten\n"), ++bad;
    g_order.Guess(++frame);
    if (g_order.Next()) std::printf("FAIL: a frame that noted nothing\n"), ++bad;
  }
  // The numbers: never one for two contents, one for each as long as the table has it, also where the hashes are alike and where they begin again.
  static StateNumbers<8, 1000> numbers;
  std::vector<std::vector<uint32_t>> contents(200, std::vector<uint32_t>(8));
  for (auto &c : contents) for (uint32_t &w : c) w = r() % 3;
  std::map<std::vector<uint32_t>, uint32_t> given;
  std::map<uint32_t, std::vector<uint32_t>> of;
  uint64_t asked = 0, others = 0;
  for (uint16_t frame = 0; frame < 400; ++frame)
    for (uint32_t i = 0; i < 260; ++i, ++asked) {
      std::vector<uint32_t> &c = contents[i < 200 ? i : r() % 200];
      if (i % 50 == 49) c[r() % 8] = r();  // (a content that was not there before)
      uint32_t w[8];
      std::memcpy(w, c.data(), 32);
      bool again = false;
      const uint32_t number = numbers.Of(w, frame, again);
      if (again) of.clear(), given.clear();
      if (!number || number > 1000) { std::printf("FAIL: a number out of its bits\n"); return 1; }
      if (of.count(number) && of[number] != c) { std::printf("FAIL: one number for two contents\n"); return 1; }
      others += given.count(c) && given[c] != number;
      of[number] = c, given[c] = number;
    }
  std::printf("order and numbers alone: %llu asked, %u made, %llu with another number than before\n", (unsigned long long)asked, numbers.Made(), (unsigned long long)others);
  if (others * 50 > asked || numbers.Made() < 2000 || numbers.Made() * 5 > asked) std::printf("FAIL: the numbers do not stay\n"), ++bad;
  return bad;
}
'''


def main():
    clang = shutil.which('clang++') or 'C:/devkitPro/msys2/clang64/bin/clang++.exe'
    bad = 0

    def need(what, ok):
        nonlocal bad
        if not ok:
            print('FAIL:', what)
            bad += 1

    read = lambda name: (RENDER / name).read_text(encoding='utf-8', errors='replace').replace('\r\n', '\n')
    draw, short, names = read('draw.cpp'), read('short_draw.inl'), read('named_answers.inl')

    # 6. The source.
    look = codes.base.cut(short, '    const bool named = entries_changed && g_spec_state.on;', '    f.key_rs_epoch = f.rs_epoch;\n')
    at = [look.find(x) for x in ('pipeline_at = g_spec_order.LastPipeline();', 'FastPipeline *c = &g_fast_pipelines[pipeline_at];',
                                 'if (c->pipeline && c->rs_epoch == f.rs_epoch && c->vs == vs_entry && c->ps == ps_entry && c->layout_hash == layout_hash && c->misc == misc &&',
                                 'answers_no && AnswersNo(c->spec_gen) == answers_no && c->generation == g_fast_pipeline_generation &&',
                                 '(!c->provisional || c->prebuild_epoch == prebuild_epoch)) [[likely]] {', '} else {',
                                 'if (named)\n        pipeline_at = FastPipelineIndex(f.rs_epoch, vs_entry, ps_entry, layout_hash, misc);\n      c = &ShortPipelineOther(',
                                 'if (named)\n        g_spec_order.PipelineIs(u32(c - g_fast_pipelines));')]
    need('the entry that a name says is compared whole, else looked for by its key, and noted: %s' % at, -1 not in at and at == sorted(at))
    need('the answers are asked for by their name in both forms, and nowhere past it', len(re.findall(r'\bSpecNamed\(', draw)) == 1 and len(re.findall(r'\bSpecNamed\(', short)) == 1 and
         not re.search(r'= SpecByCodes\(', draw + short) and len(re.findall(r'\bSpecByCodes\((?:a|ask\(\)), sc, fetches, (?:found|other)\)', names)) == 2)
    need('the short form has its lines pushed in front of it', re.search(r'g_spec_lines_seen \|= g_sc_dirty & ~g_sc_spec_exempt;\n  g_sc_spec_exempt = 0;\n  if \(g_sc_dirty\)\n    PushSharedDirty\(\);\n', short) and
         'const u32 lines = std::exchange(g_sc_dirty, 0u);' in draw and 'SpecNamed(ask, sc, texture_mask, reads.memory_fetches, true, found)' in short and
         re.search(r'g\.bound_fetches = bound;', draw))
    need('the switch is looked at once a replay and once a frame (port 2218)', draw.count('SpecNamesTurn();') == 2 and all(
         'SpecNamesTurn();' in codes.base.cut(draw, f, '\n}\n') for f in ('ReplayWay ReplayWayLocked() {', 'void AdvanceStreamCacheFrameLocked() {')))
    need('a slot\'s code that changes says so where it is written', not re.search(r'g_slot_code\[[^\]]*\] = ', draw) and
         len(re.findall(r'std::exchange\(g_slot_code\[r\], code\) != code\)\n      g_spec_state\.number = 0;', draw)) == 1)
    gpu = RENDER.parent
    need('A/B 4311 has its name and changes no kept answer', 'case 4311:' in (gpu / 'banjo_renut_tuning.cpp').read_text(encoding='utf-8') and
         re.search(r'\{4310, 4311\}', (gpu / 'ab_kept.h').read_text(encoding='utf-8')) and 'g_ab_off_plain != 4311' in names)

    whole, headers = codes.program(need)
    whole = whole[:whole.index('int main(int argc, char **argv) {')].replace('constexpr u32 kSpecScalarsMost = ', 'u32 kSpecScalarsMost = ')
    forget = codes.base.cut(draw, 'void ForgetSpecKeepLocked() {', '\n}\n', '\n}\n')
    whole += 'void SteadyOffLocked() {}\n' + forget + TOWN
    broken = {  # (what it is, where: 0 the code, else the header; was, now, how it is seen)
        'a state without the codes': (0, '  std::memcpy(w.codes, g_slot_code, sizeof(w.codes));\n', ''),
        'a state without the scalars': (0, '  std::memcpy(w.scalars, g_spec_scalars.words[g_spec_scalars.last], sizeof(w.scalars));\n', ''),
        'a state without the colour mask': (0, '  w.mask = st.mask = a.mask;\n', '  st.mask = a.mask;\n'),
        'a state without the targets\' formats': (0, '    w.info[i] = st.info[i] = ', '    st.info[i] = '),
        'a state without the sizes': (0, '  std::memcpy(w.dims, &a.dims, sizeof(w.dims));\n', '', 'made over'),
        'the state\'s sizes not compared': (0, '(st.dims == a.dims) & ', '', 'made over'),
        'the scalars not compared': (0, '(st.scalars == SpecScalarsWord()) & ', ''),
        'the colour mask not compared': (0, ' & (st.mask == a.mask)', ''),
        'the targets\' formats not compared': (0, '    if (st.info[i] != (a.targets->colors[i] ? a.targets->colors[i]->color_info_word : 0u))\n      return false;\n', ''),
        'codes that say nothing of their change': (0, '    if (std::exchange(g_slot_code[r], code) != code)\n      g_spec_state.number = 0;', '    g_slot_code[r] = code;'),
        'changed slots not asked for': (0, 'if (st.number && !g_slot_codes_moved && ', 'if (st.number && '),
        'the scalars\' lines not asked for': (0, ' && !SpecScalarLinesWritten(pushed)', ''),
        'the scalars\' numbers begun again': (0, '= 0;\n  g_spec_state.number = 0;  // (banjo_renut_named_answers)\n}\n', '= 0;\n}\n'),
        'bound fetches with a state': (0, 'const bool usual = !a.bound && !a.per_instance;', 'const bool usual = !a.per_instance;'),
        'instanced draws with a state': (0, 'const bool usual = !a.bound && !a.per_instance;', 'const bool usual = !a.bound;'),
        'instanced draws by a name': (0, ' && !a.per_instance && !SpecScalar', ' && !SpecScalar'),
        'names for scaled and volume textures': (0, ' && !(fetches & g_spec_state_by_words)', ''),
        'the byte orders not asked for': (0, 'return (other & 3u) == 0;', 'return true;'),
        'the vertex shader not compared': (0, '(k.vs_entry == a.vs_entry) & ', ''),
        'the pixel shader not compared': (0, '(k.ps_entry == a.ps_entry) & ', ''),
        'the answers\' making not compared': (0, ' & (SpecOrder::MadeOf(k.answers_gen) == SpecOrder::Made(name))', ''),
        'the name\'s state not compared': (0, '  if (SpecOrder::State(name) != st.number) [[unlikely]]\n    return nullptr;\n', ''),
        'forgotten answers with their number': (0, ', g_spec_codes->keeps[i].answers_gen = 0;', ';'),
        'the states\' numbers begun again, the names kept': (0, '    g_spec_order.ForgetStates();\n', '    ;\n', 'few'),
        'two contents with one hash are one': ('state_numbers.h', 'hash_[p] == hash && Same(p, words))\n      place = p;\n    for', 'hash_[p] == hash)\n      place = p;\n    for', 'alike'),
        'a content is the one behind the last': ('state_numbers.h', 'if (Same(behind, words)) {', 'if (number_[behind]) {'),
        'no name says anything': (0, '    g_spec_order.Holds(', '    if (false) g_spec_order.Holds(', 'little'),
        'every ask looks the state up': (0, '  if (st.number && SpecStateStands(st, a))\n    return;\n', '', 'every'),
    }
    few = lambda t: t.replace('kStates = 0x1FFF;', 'kStates = 0xFF;')
    with tempfile.TemporaryDirectory() as d:
        def run(i, code, heads):
            where = pathlib.Path(d) / str(i)
            where.mkdir()
            for name, text in heads.items():
                (where / name).write_text(text, encoding='utf-8')
            (where / 't.cpp').write_text(code, encoding='utf-8')
            r = subprocess.run([clang, '-std=c++20', '-O1', '-static', '-w', '-I', str(where), '-I', str(RENDER), str(where / 't.cpp'), '-o', str(where / 't.exe')],
                               capture_output=True, text=True)
            if r.returncode:
                print(r.stderr[:4000])
                sys.exit(1)
            r = subprocess.run([str(where / 't.exe')], capture_output=True, text=True, timeout=200)
            return r.returncode, r.stdout.strip().replace('\n', '; ')

        heads = dict(headers)
        for name, code, use in (('the order and the numbers', ALONE, heads), ('the town', whole, heads),
                                ('the town, the states\' numbers begin again after 255', whole, dict(heads, **{'spec_order.h': few(heads['spec_order.h'])}))):
            result, said = run(name.replace(' ', '_').replace(',', '').replace('\'', ''), code, use)
            print(name + ':', said, flush=True)
            bad += result != 0
        for i, (name, (where, was, now, *more)) in enumerate(broken.items()):
            text = heads[where] if where else whole
            if text.count(was) != 1:
                print('FAIL: the text to break is gone:', name, text.count(was))
                bad += 1
                continue
            text = text.replace(was, now)
            use = dict(heads, **({where: text} if where else {}))
            if 'few' in more:
                use['spec_order.h'] = few(use['spec_order.h'])
            if 'alike' in more:
                use['state_numbers.h'] = use['state_numbers.h'].replace('return uint32_t(h);', 'return uint32_t(h) & 7u;')
            result, said = run(i, whole if where else text, use)
            sign = {'little': 'answer too little', 'every': 'looked up at every draw'}.get(more[0] if more else '', "not the draw's")
            if result and (sign in said or (not more or more[0] not in ('little', 'every')) and 'a name that lies' in said):
                print('broken, noticed:', name, flush=True)
            else:
                print('FAIL: broken and not noticed:', name, '|', said, flush=True)
                bad += 1
    print('ok' if not bad else '%d faults' % bad)
    return bad != 0


if __name__ == '__main__':
    sys.exit(main())
