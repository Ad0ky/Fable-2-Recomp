#!/usr/bin/env python3
"""renut_spec_by_codes (A/B 4302): a draw's kept spec answers found by a key of all they are made of.

The renderer's own code (render/spec_codes.h; SpecByCodes, SpecSlotCodes, SpecCodesKeep, SpecKeepMake, SpecKeepHolds and FastDrawLocked's place, cut
out of render/draw.cpp, with the pieces that spec_sizes_test.py cuts) runs over random draws: states that share a few shaders and differ in their
textures' words (plain, scaled, volume, stacked and cube ones), byte orders, bound fetches, scalars, targets, masks and instancing; textures
change their size, slots that no draw reads hold anything, a draw is now and then a steady one (the words of the lines written compared alone).

The place where the last frame had them (renut_spec_order, A/B 5210; render/spec_order.h) is asked first in half of the runs, by its name in half of
those (banjo_renut_named_answers, A/B 4311; named_answers_test.py has more of it).

1. Every draw's answers are the ones that would be made for its words, also where all names are alike (the names only say where to look).
2. A scene of 300 states of 40 pairs of shaders: made once and found in every frame behind it, also beside states that are others in each frame. In the order
   of the frame before: nearly all found there, with draws left out, put in and moved as well.
3. Forms broken on purpose are noticed.
4. In the source: every place that writes a slot's words past SlotWordsChanged says so; the old search is not asked as well.

Run: python tools/tests/spec_codes_test.py
"""
import pathlib
import re
import shutil
import subprocess
import sys
import tempfile

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent))
import spec_sizes_test as base  # noqa: E402

RENDER = base.RENDER


# render/named_answers.inl without its keys and its report (named_answers_test.py breaks it).
def names():
    text = (RENDER / 'named_answers.inl').read_text(encoding='utf-8').replace('\r\n', '\n')
    return (base.cut(text, '// Word for word what the state', 'void SpecNamesTurn() {') +
            base.cut(text, '// Every fetch by address has the byte order', 'std::string SpecNamesReport() {') +
            '''
void Names(u32 on) {  // (SpecNamesTurn; in front of a frame's first draw)
  if (on && !g_spec_codes) g_spec_codes = new SpecCodesTable;
  g_spec_state.on = on;
  if (on) g_spec_state.keeps = g_spec_codes->keeps - 1, g_spec_state.frame = TextureFrameLocked(), g_spec_order.Guess(uint16_t(g_frame));
}
''')

MAIN = r'''
struct ShaderRecord {}; struct FloatConstants {};
u32 g_frame = 1;
u32 TextureFrameLocked() { return g_frame; }
uint64_t g_spec_answers_seq = 0, g_spec_gen = 1;
bool g_verify = false, g_order = false;
inline bool SpecOrderOn() { return g_order; }
constexpr u32 kFastPipelines = 4096;
struct FastPipeline { int hot; } g_fast_pipelines[1];  // (asked for, not read)
struct Summary { u32 memory_fetches; };
Summary DrawSummaryOf(const ShaderCacheEntry &e) { return {e.vertexFetchMemoryMask}; }
SpecKeep *g_spec_cur = &g_spec_pool[0];
void SpecAnswersNumber(SpecKeep &sk, const ShaderCacheEntry *) { sk.answers_gen = ++g_spec_answers_seq; }  // (answers_by_content_test.py)
#define RGPU_WARN(...) ((void)0)
void SpecAnswersMake(SpecKeep &sk, const SpecAsk &a, const SharedConstants &sc, const ShaderRecord &, const FloatConstants &, bool) {
  SasrtSpecWords s = Make(sc, *a.ps_entry);
  for (u32 bits = a.vs_entry->textureFetchMask; bits; bits &= bits - 1) {  // (SasrtPlainFetchMask reads the vertex shader's too)
    const u32 r = u32(std::countr_zero(bits));
    s.w[0] = s.w[0] * 31 + (sc.texture_indices[0][r] & kSpecTextureBits), s.w[1] = s.w[1] * 31 + (sc.sampler_indices[r] & kSpecSamplerBits);
  }
  for (u32 bits = a.vs_entry->vertexFetchMemoryMask; bits; bits &= bits - 1) {
    const u32 i = u32(std::countr_zero(bits));
    s.w[4] = s.w[4] * 31 + (sc.vertex_fetch_slots[64 + i] & 3u) + i;
  }
  s.w[2] = s.w[2] * 31 + a.mask, s.w[3] = s.w[3] * 31 + a.per_instance;
  for (u32 i = 0; i < a.colors; ++i) s.w[5] = s.w[5] * 31 + (a.targets->colors[i] ? a.targets->colors[i]->color_info_word : 0u);
  sk.words = s;
  std::memset(&sk.fetch, 0, sizeof(sk.fetch));
  if (a.bound) bound_words::Words(sc.bound_fetch, sc.vertex_fetch_slots, g_bound_entries, BoundHowOf(a.ab), sk.fetch.bound, sk.fetch.types_hi);
}
//CODES
//NAMES
void Push() { g_spec_lines_seen |= g_sc_dirty & ~g_sc_spec_exempt; g_sc_dirty = 0; g_sc_spec_exempt = 0; }
struct State {
  const ShaderCacheEntry *vs, *ps;
  struct Tex { u32 word, dim, sampler; } tex[26];
  u32 orders[32], bound[4][4], mask, targets; bool per_instance, is_bound; float scale;
};
HostSurface g_surfaces[4] = {{3u << 16}, {5u << 16 | 2u << 20}, {0}, {7u << 16}};
Targets g_targets[3] = {{1, {&g_surfaces[0]}}, {2, {&g_surfaces[1], &g_surfaces[2]}}, {1, {&g_surfaces[3]}}};
uint64_t g_made = 0, g_wrong = 0, g_steady = 0;
uint64_t g_named = 0;
struct Held { const State *state = nullptr; uint64_t dims = 0; uint64_t gen = 0; SpecKeep *keep = nullptr; } g_held;
template <class R> void Draw(const State &s, R &r, bool junk) {
  SharedConstants &sc = g_draw_sc;
  const u32 texture_mask = s.vs->textureFetchMask | s.ps->textureFetchMask;
  for (u32 k = 0; k < 26; ++k)
    if (texture_mask >> k & 1) SetSlotWords(sc, k, s.tex[k].dim, s.tex[k].word, s.tex[k].sampler);
    else if (junk && r() % 8 == 0) SetSlotWords(sc, k, r() % 3, (r() & kSpecTextureBits) | r() % kSlots, (r() % 64) << 5);
    else SetSlotWords(sc, k, 3, 0, 0);
  for (u32 i = 0; i < 32; ++i)
    if (s.vs->vertexFetchMemoryMask >> i & 1) SetShared(sc, sc.vertex_fetch_slots[64 + i], u32(r() % 64) << 2 | s.orders[i]);
  SetShared(sc, sc.resolution_scale, s.scale);
  if (r() % 4 == 0) { const float size[2] = {float(r() % 5), 1.0f}; SetShared(sc, sc.viewport_size, size); }
  g_bound_entries = s.is_bound ? 15 : 0;
  for (u32 k = 0; k < 4; ++k)
    for (u32 j = 0; j < 4; ++j) SetShared(sc, sc.bound_fetch[k][j], s.is_bound ? s.bound[k][j] : 0u);
  const SpecAsk sk_ask{s.vs, s.ps, g_dims_epoch, &g_targets[s.targets], s.mask, g_targets[s.targets].color_count, 0, s.is_bound, s.per_instance};
  SpecKeep *sk_ptr = g_spec_cur;
  const bool sk_held = g_held.state == &s && g_held.dims == g_dims_epoch && g_held.gen == g_spec_gen && g_held.keep == sk_ptr && sk_ptr->valid;
  if (sk_held && r() % 3 == 0) {  // (a steady draw: SteadyRefillLocked's look, before the push)
    const u32 lines = g_spec_lines_seen | (g_sc_dirty & ~g_sc_spec_exempt);
    if (!(lines & kSpecLines) || SpecInputsCompare(*sk_ptr, sc, lines) == kSpecSame) {
      g_spec_lines_seen = lines & kSpecLines ? 0 : lines;
      g_sc_spec_exempt = g_sc_dirty = 0;
      ++g_steady;
      SpecKeep now; SpecAnswersMake(now, sk_ask, sc, {}, {}, false);
      g_wrong += std::memcmp(&now.words, &sk_ptr->words, sizeof(now.words)) != 0;
      return;
    }
  }
  Push();
  const bool sk_codes = true;
  const ShaderCacheEntry *const vs = s.vs;
  bool sk_hit = sk_held, sk_by_words = false;
//PLACE
  SpecKeep &sk = *sk_ptr;
  if (!sk_hit) {
    ++g_made, ++g_spec_gen;
    SpecKeepMake(sk, sk_ask, sc, {}, {}, false, true);
    SpecCodesKeep(sk, sc);
//TAKEN
    g_spec_lines_seen = 0;
  }
  (void)sk_by_words;
  g_held = {&s, g_dims_epoch, g_spec_gen, &sk};
  SpecKeep now; SpecAnswersMake(now, sk_ask, sc, {}, {}, false);
  g_wrong += std::memcmp(&now.words, &sk.words, sizeof(now.words)) != 0 || std::memcmp(&now.fetch, &sk.fetch, sizeof(now.fetch)) != 0;
}
template <class R> void Textures(State &s, R &r, bool plain) {
  for (auto &t : s.tex) {
    const u32 kind = plain ? 9 : r() % 12;
    t.dim = kind == 0 ? 1 : kind == 1 ? 2 : 0;
    const u32 bits = kind == 0 ? (r() % 2 ? 1u << 31 : 0u) | (r() % 4) << 29 : kind == 2 ? (1 + r() % 7) << 26 : r() % 3 ? 0u : (r() % 4) << 20 | (r() % 2) << 29;
    t.word = bits | (t.dim && r() % 4 == 0 ? kDefaultTextureWords[t.dim] : u32(3 + r() % (kSlots - 3)));
    t.sampler = (r() % 3 ? 0u : u32(r() % 4) << 13 | u32(r() % 3) << 5) | u32(r() % 4) << 20;
  }
}
void Begin() {
  std::memset(&g_draw_sc, 0, sizeof(g_draw_sc));
  g_sc_dirty = g_sc_spec_exempt = 0, g_spec_lines_seen = ~0u, g_shared_marks.scalars_seen = true, g_spec_scalars = {};
  g_slot_codes_moved = ~0u;
  delete g_spec_codes; g_spec_codes = nullptr;
  g_spec_cur = &g_spec_pool[0], g_spec_pool[0].valid = false, g_held = {};
  g_named += g_spec_state.named, g_spec_state = {};
}
int main(int argc, char **argv) {
  const bool alike = argc > 1;
  int bad = 0;
  std::mt19937 r(4302);
  g_switches = kSsDeko3D | kSsStackLayers | kSsTexelStepSize | kSsTexelStepRcp | kSsPreshaderRcp, g_table = 16384, g_model = true;
  uint64_t draws = 0;
  for (int run = 0; run < 60; ++run) {
    Begin();
    banjo::renut_gpu::g_ab_off_plain = run % 5 == 4 ? 1286 : 0;
    for (u32 s = 0; s < kSlots; ++s) SetDims(s, 1 + r() % 512, 1 + r() % 512, 1u << (r() % 4));
    if (run % 7 == 3) SetDims(kNullTexture3DSlot, 0, 0, 0);
    ShaderCacheEntry vs[3], ps[3];
    for (auto &e : vs) e.textureFetchMask = r() % 3 ? 0u : 1u << (16 + r() % 10), e.vertexFetchMemoryMask = r() & r() & r();
    for (auto &e : ps) e.textureFetchMask = r() % 6 == 0 ? r() & 0xFFFFu | 0xFFu : r() & r() & 0xFFFFu | 1u;
    g_verify = run % 6 == 5, g_order = run % 4 >= 2;
    Names(run % 8 < 6 ? 0 : run % 24 == 7 ? 2 : 1);
    std::vector<State> states(run % 3 ? 14 : 5);
    for (State &s : states) {
      if (&s != &states[0] && r() % 4) {  // another state but for one thing
        State &like = states[r() % (&s - &states[0])];
        s = like;
        State t = s; Textures(t, r, false);
        const u32 used = s.vs->textureFetchMask | s.ps->textureFetchMask;
        const u32 what = r() % 12, k = 31 - std::countl_zero(r() % 2 ? used : used & (r() | 1u << std::countr_zero(used)));
        if (what < 5) s.tex[k] = t.tex[k];
        else if (what == 5) s.orders[r() % 32] = r() % 4, s.orders[std::countr_zero(s.vs->vertexFetchMemoryMask | 1u << 31)] ^= 1u;
        else if (what == 6) s.scale += 1.0f;
        else if (what == 7) s.mask ^= 0xFFF8u;
        else if (what == 8) s.targets = (s.targets + 2) % 3;
        else if (what == 9) s.per_instance = !s.per_instance;
        else if (what == 10) s.bound[r() % 4][1] += 1;
        else {  // two scaled or stacked textures that differ in their size alone
          like.tex[k].dim = r() % 2, like.tex[k].word = (like.tex[k].dim ? 1u << 31 : (1 + r() % 7) << 26) | u32(3 + r() % (kSlots - 3));
          s.tex[k] = like.tex[k], s.tex[k].word ^= 1u + r() % 2;
          if (r() % 3 == 0) like.tex[k].dim = 0, like.tex[k].word = 1u << 20 | 5u, s.tex[k] = like.tex[k], s.tex[k].dim = 2;  // ... or a cube one with a 2D one's bits
        }
        continue;
      }
      s.vs = &vs[r() % 3], s.ps = &ps[r() % 3], s.mask = r() % 4 ? 0xFFFFu : 7u, s.targets = r() % 3, s.per_instance = r() % 5 == 0;
      s.is_bound = s.vs == &vs[2], s.scale = float(1 + r() % 3);
      Textures(s, r, r() % 2);
      for (u32 &o : s.orders) o = r() % 5 ? 2u : r() % 4;
      for (auto &b : s.bound) b[0] = 64 + r() % 3, b[1] = r() % 4, b[2] = 4 * (1 + r() % 3), b[3] = r() % 3;
    }
    for (u32 n = 0; n < 4000; ++n, ++draws) {
      if (r() % 40 == 0) { const u32 s = 1 + r() % (kSlots - 1); r() % 5 ? SetDims(s, 1 + r() % 512, 1 + r() % 512, 1u << (r() % 4)) : SetDims(s, 0, 0, 0); }
      State &s = states[r() % 3 ? r() % states.size() : (n / 3) % states.size()];
      if (r() % 60 == 0) { State &o = states[r() % states.size()]; State t = o; Textures(t, r, false); const u32 k = r() % 26; o.tex[k] = t.tex[k]; g_held = {}; }
      if (r() % 200 == 0) s.scale = float(1 + r() % 12), g_held = {};
      if (r() % 90 == 0) s.orders[r() % 32] = r() % 4, g_held = {};
      if (r() % 90 == 0) s.bound[r() % 4][1 + r() % 2] = r() % 9, g_held = {};
      if (n % 14 == 0) ++g_frame, Names(g_spec_state.on);
      Draw(s, r, true);
    }
  }
  banjo::renut_gpu::g_ab_off_plain = 0;
  std::printf("%llu draws (%llu steady), %llu made, %llu wrong", (unsigned long long)draws, (unsigned long long)g_steady, (unsigned long long)g_made, (unsigned long long)g_wrong);
  if (g_wrong) std::printf("; FAIL: answers that are not the draw's"), ++bad;
  std::printf("; the verify: %u looked at, %u differ", g_spec_codes_counts.verified, g_spec_codes_counts.differ);
  if (!g_spec_codes_counts.verified || g_spec_codes_counts.differ) std::printf("; FAIL: the verify finds faults"), ++bad;
  g_verify = false;
  std::printf("; %u found in order, %llu by their names (%u of them behind a look at the state; %u compared)", g_spec_codes_counts.in_order, (unsigned long long)(g_named + g_spec_names.renewed), g_spec_names.renewed, g_spec_names.verified);
  if (g_spec_names.differ) std::printf("; FAIL: a name says what is not so"), ++bad;
  if (g_spec_codes_counts.in_order < 4000) std::printf("; FAIL: hardly any found in order"), ++bad;
  if (g_steady < 1000 || g_made > draws / 2) std::printf("; FAIL: the draws say nothing"), ++bad;
  if (alike) { std::printf("\n"); return bad; }
  // The town: 300 states of 40 pairs of shaders in each frame, and 20 whose words are others in each.
  uint64_t most = 0, all = 0, over = 0, order_asked = 0, order_right = 0;
  for (int run = 0; run < 20; ++run) {
    Begin();
    std::vector<ShaderCacheEntry> vs(12), ps(20);
    for (auto &e : vs) e.textureFetchMask = 0, e.vertexFetchMemoryMask = 7;
    for (auto &e : ps) e.textureFetchMask = r() & r() & 0xFFFFu | 3u;
    std::vector<State> states(320);
    for (State &s : states) {
      const u32 pair = r() % 40;
      s.vs = &vs[pair % 12], s.ps = &ps[pair * 7 % 20], s.mask = 0xFFFFu, s.targets = r() % 8 == 0, s.per_instance = false, s.is_bound = false, s.scale = 1.0f;
      Textures(s, r, false);
      for (u32 &o : s.orders) o = 2;
    }
    g_spec_codes_counts = {};
    const uint64_t before = g_made;
    uint64_t first = 0;
    g_order = run % 2;
    std::vector<u32> order(1600);
    for (u32 n = 0; n < 1600; ++n) order[n] = n < 320 ? n : r() % 320;
    for (u32 f = 0; f < 12; ++f, ++g_frame) {
      for (u32 n = 0; n < 320; n += 16) states[n].scale = 2.0f + float(f + 1);  // (twenty of them)
      const uint32_t asked = g_spec_codes_counts.asked, right = g_spec_codes_counts.in_order;
      const u32 gap = r() % 1600, left_out = r() % 60;  // (a group that is not seen in this frame)
      for (u32 n = 0; n < 1600; ++n) {
        if (n >= gap && n < gap + left_out) continue;
        if (r() % 60 == 0) order[n] = r() % 320;
        if (r() % 80 == 0) Draw(states[r() % 320], r, false);  // (one more)
        Draw(states[order[n]], r, false);
      }
      if (g_order && f) order_asked += g_spec_codes_counts.asked - asked, order_right += g_spec_codes_counts.in_order - right;
      if (f == 0) first = g_made - before;
    }
    const uint64_t again = g_made - before - first;
    most = std::max(most, again), all += again, over += g_spec_codes_counts.over_live;
  }
  std::printf("; the town: %llu made in eleven frames behind the first (220 are others), at most %llu, %llu over ones of the last frame\n", (unsigned long long)all / 20, (unsigned long long)most, (unsigned long long)over);
  std::printf("in the order of the last frame: %llu of %llu\n", (unsigned long long)order_right, (unsigned long long)order_asked);
  // (By all twenty runs: which states share a place goes by where the shaders lie, another place in every process; now and then one run has 450.)
  if (all > 20 * 300 || g_wrong) std::printf("FAIL: states made again\n"), ++bad;
  if (order_asked < 100000 || order_right * 100 < order_asked * 76)  // (twenty states are at another place each time: two misses for each)
    std::printf("FAIL: the order is lost\n"), ++bad;
  return bad;
}
'''


def parts():
    draw = (RENDER / 'draw.cpp').read_text(encoding='utf-8', errors='replace').replace('\r\n', '\n')
    cut = base.cut
    pieces, block, keep = base.source(draw)
    body = lambda start: cut(draw, start, '\n}\n', '\n}\n')
    codes = (cut(draw, 'struct SpecCodesCounts {', '[[gnu::always_inline]] inline SpecKeep &SpecTableSlot(') +
             cut(draw, '// banjo-nx (2026-12-29, renut_spec_by_codes): the codes of the block\'s slots as its words are now.', 'std::string SpecCodesReport() {') +
             body('[[gnu::noinline]] void SpecKeepMake('))
    table = cut(draw, 'struct SpecCodesTable {', 'struct SpecCodesCounts {')
    place = cut(draw, '  if (sk_codes && (!sk_held || (g_spec_lines_seen & kSpecLines) != 0)) {', '\n  }\n', '\n  }\n')
    taken = '    if (g_spec_lines_seen & kSpecScalarLines)\n      g_shared_marks.scalars_seen = true;  // port 1878\n'

    return draw, body, pieces, block, keep, codes, table, place, taken


# The renderer's code in its frame, and the two headers. 'need': what is asked of the source.
def program(need):
    draw, body, pieces, block, keep, codes, table, place, taken = parts()
    cut = base.cut
    # 4. The source.
    need('the old search is asked beside the key', draw.count('const bool sk_search = sk_cacheable && !sk_codes;') == 1 and
         'bool sk_hit = sk_held || (sk_search && SpecKeepHolds(*sk_ptr, sk_ask));' in draw and
         len(re.findall(r'if \(!sk_hit && sk_search && ', draw)) == 3 and 'if (!sk_hit && sk_cacheable' not in draw)
    need('the answers made do not get their key', re.search(r'SpecKeepMake\(sk, sk_ask, sc,[^\n]*\n    if \(sk_codes\)\n      SpecCodesKeep\(sk, sc\);\n', draw))
    need('the slots of the block just made', 'g_slot_codes_moved = ~0u;' in body('[[gnu::cold, gnu::noinline]] void InitDrawSharedLocked() {'))
    for m in re.finditer(r'\n[^\n]*(?:SetShared\(sc, sc\.texture_indices|memcpy\(sc\.texture_indices)[^\n]*', draw):
        near = draw[max(0, m.start() - 700):m.end() + 300]
        need('a writer of the slots\' words that does not say so: ' + m.group(0).strip(), 'g_slot_codes_moved' in near or 'kDefaults.indices' in m.group(0))
    for what, start in (('forgotten answers are found', 'void ForgetSpecKeepLocked() {'), ('numbers begun again', '[[gnu::cold, gnu::noinline]] void SpecScalarsNumbersForget() {')):
        need(what, 'g_spec_codes' in body(start))

    text = base.CPP.split('struct Counts { u32 spec_words = 0; }')[0]
    for was, now in (('struct SpecAsk { const ShaderCacheEntry *vs_entry, *ps_entry; uint64_t dims; };\n',
                      'struct HostSurface { u32 color_info_word; }; struct Targets { u32 color_count; HostSurface *colors[4]; };\n' + cut(draw, 'struct SpecAsk {', '\n};\n', '\n};\n')),
                     (next(l for l in text.split('\n') if l.startswith('bool SpecKeepHolds(')), body('[[gnu::always_inline]] inline bool SpecKeepHolds(')),
                     (next(l for l in text.split('\n') if l.startswith('struct SpecCodesTable {')), table),
                     ('u32 BoundEntriesOf(const SharedConstants &) { return 0; }\n', ''),
                     (next(l for l in text.split('\n') if l.startswith('bool SpecBoundSame(')),
                      'u32 g_bound_entries = 0;\nu32 BoundEntriesOf(const SharedConstants &) { return g_bound_entries; }\nu32 BoundHowOf(int) { return 31; }\n'
                      'bool SpecBoundSame(const SpecKeep &k, const SharedConstants &sc) {\n  return bound_words::Same(sc.bound_fetch, sc.vertex_fetch_slots, '
                      'BoundEntriesOf(sc), k.bound_entries, BoundHowOf(0), 0, k.fetch.bound, k.fetch.types_hi);\n}'),
                     ('#include "spec_codes.h"\n', '#include "spec_codes.h"\n#include "spec_order.h"\n#include "state_numbers.h"\n#include "bound_words.h"\n')):
        assert text.count(was) == 1, was
        text = text.replace(was, now)
    ask = 'static const bool verify = REXCVAR_GET(renut_spec_by_codes_verify);'
    assert codes.count(ask) == 1
    need('the lines ahead are not those the comparison reads', '  __builtin_prefetch(&k, 1);\n' in codes and '  __builtin_prefetch(&k.code_order);\n}\n' in codes)
    codes = codes.replace(ask, 'const bool verify = g_verify;')
    names_code = names()
    whole = (text.replace('//BLOCK', block).replace('//KEEP', keep).replace('//PIECES', '\n'.join(pieces)) +
             MAIN.replace('//CODES', codes).replace('//NAMES', names_code).replace('//PLACE', place).replace('//TAKEN', taken))
    order_header = (RENDER / 'spec_order.h').read_text(encoding='utf-8').replace('\r\n', '\n')
    header = (RENDER / 'spec_codes.h').read_text(encoding='utf-8').replace('\r\n', '\n')
    numbers_header = (RENDER / 'state_numbers.h').read_text(encoding='utf-8').replace('\r\n', '\n')
    return whole, {'spec_codes.h': header, 'spec_order.h': order_header, 'state_numbers.h': numbers_header}


def main():
    clang = shutil.which('clang++') or 'C:/devkitPro/msys2/clang64/bin/clang++.exe'
    bad = 0

    def need(what, ok):
        nonlocal bad
        if not ok:
            print('FAIL:', what)
            bad += 1
    whole, headers = program(need)
    header, order_header = headers['spec_codes.h'], headers['spec_order.h']
    # The names all alike: what is compared decides alone.
    alike = (header.replace('return uint32_t(h >> 57);', 'return uint32_t(h >> 63);').replace('return uint32_t(h >> 25) | 1u;', 'return uint32_t(h >> 62 & 2u) | 1u;'))
    assert alike.count('>> 63') == 1 and alike.count('>> 62 & 2u') == 1
    held = '    if (SpecKeepHolds(k, a)) [[likely]] {'
    broken = {  # (what it is, in the code or in the header, was, now, how it is seen)
        'in order: the byte orders not compared': (0, ' || k.code_order != SpecOrderOf(sc, k.code_memory))\n    return false;', ')\n    return false;', 'not the'),
        'in order: the codes not compared': (0, 'other |= code ^ *kept++;', ';', 'not the'),
        'in order: the scalars not compared': (0, 'if (other != 0 || !SpecCodesScalars(k, sc))', 'if (other != 0)', 'not the'),
        'in order: the codes taken for all': (0, 'if ((all & spec_codes::kByWords) == 0 && !a.bound && few) [[likely]]', 'if (!a.bound && few)', 'not the'),
        'in order: bound fetches not compared': (0, '== 0 && !a.bound && few) [[likely]]', '== 0 && few)', 'not the'),
        'in order: the slots past the tenth not compared': (0, '== 0 && !a.bound && few) [[likely]]', '== 0 && !a.bound)', 'not the'),
        'in order: the targets not asked': (0, 'if (!SpecKeepHolds(k, a) || k.code_fetches != fetches', 'if (!k.valid || k.vs_entry != a.vs_entry || k.ps_entry != a.ps_entry || k.dims_epoch != a.dims', 'not the'),
        'the place lost behind draws left out': (2, 'for (const Name *p = read_; p < read_ + kNear && *p; ++p) {', 'for (const Name *p = read_; p < read_ + 1 && *p; ++p) {', 'the order is lost'),
        'the place never found again': (2, 'if (++lost_ >= kNear) {', 'if (false) {', 'the order is lost'),
        'the byte orders not compared': (0, ' | u32(k.code_order != order)', '', 'not the'),
        'the codes not compared': (0, 'd |= g_slot_code[std::countr_zero(bits)] ^ *kept++;', ';', 'not the'),
        'the scalars not compared': (0, ' && (k.scalars_no == m.scalars_no || SpecScalarsDiffer(k, sc, false) == 0)', '', 'not the'),
        'the codes taken for all': (0, 'if (same && words)', 'if (false)', 'not the'),
        'bound fetches not compared': (0, ' || a.bound || slots > kMost', ' || slots > kMost', 'not the'),
        'the slots past the tenth not compared': (0, ' || a.bound || slots > kMost', ' || a.bound', 'not the'),
        'the targets not asked': (0, held, '    if (k.valid && k.vs_entry == a.vs_entry && k.ps_entry == a.ps_entry && k.dims_epoch == a.dims) {', 'not the'),
        'a changed slot not noted': (0, '    g_slot_codes_moved |= u32(read != 0) << r;\n', '', 'not the'),
        'codes of the sizes of before': (0, '  if (g_slot_codes_dims != dims)  // (a slot has another size)\n', '  if (false)\n', 'the verify finds'),
        'the number of older scalars': (0, '    SpecScalarsNumber(now);\n  }\n  g_spec_lines_seen = 0;', '  }\n  g_spec_lines_seen = 0;', 'not the'),
        'whether a size fits left out': (1, ' | fits << 25', '', 'not the'),
        'a scaled texture by its code': (1, '(a >> 26 & 7u ? kByWords : 0u)', '0u', 'not the'),
        'a volume texture by its code': (1, 'return kByWords | rest | (b >> 20 & 0x3FFu);', 'return 1u << 28 | rest | (b >> 20 & 0x3FFu);', 'not the'),
        'a cube texture as a 2D one': (1, ' | 1u << 27 | rest | of_cube', ' | rest | of_cube', 'not the'),
        'the samplers left out': (1, '(sampler >> 5 & 0x7FFFu) << 10 | ', '', 'not the'),
        'the made ones without their key': (0, '    SpecCodesKeep(sk, sc);\n', '', 'made again'),
        'always the first place': (0, 'if (without > most) {', 'if (without > most && !i) {', 'made again'),
    }
    with tempfile.TemporaryDirectory() as d:
        def run(i, code, head, args, order=order_header):
            at = pathlib.Path(d) / str(i)
            at.mkdir()
            (at / 'spec_codes.h').write_text(head, encoding='utf-8')
            (at / 'spec_order.h').write_text(order, encoding='utf-8')
            (at / 't.cpp').write_text(code, encoding='utf-8')
            r = subprocess.run([clang, '-std=c++20', '-O1', '-static', '-w', '-I', str(at), '-I', str(RENDER), str(at / 't.cpp'), '-o', str(at / 't.exe')], capture_output=True, text=True)
            if r.returncode:
                print(r.stderr[:4000])
                sys.exit(1)
            r = subprocess.run([str(at / 't.exe')] + args, capture_output=True, text=True, timeout=200)
            return r.returncode, r.stdout.strip().replace('\n', '; ')
        for i, (name, head, args) in enumerate((('real', header, []), ('real, all names alike', alike, ['alike']))):
            code, said = run(i, whole, head, args)
            print(name + ':', said)
            bad += code != 0
        for i, (name, (where, was, now, sign)) in enumerate(broken.items()):
            text = order_header if where == 2 else alike if where else whole
            if text.count(was) != 1:
                print('FAIL: the text to break is gone:', name, text.count(was))
                bad += 1
                continue
            text = text.replace(was, now)
            named = sign in ('made again', 'the order is lost')
            code, said = run(10 + i, whole if where else text, text if where == 1 else header if named else alike, [] if named else ['alike'],
                             text if where == 2 else order_header)
            if any(x in said for x in ((sign,) if isinstance(sign, str) else sign)) and code:
                print('broken, noticed:', name, '(%s)' % said[said.index('in the order of'):][:60] if where == 2 else '')
            else:
                print('FAIL: broken and not noticed:', name, said)
                bad += 1
    print('ok' if not bad else '%d faults' % bad)
    return bad != 0


if __name__ == '__main__':
    sys.exit(main())
