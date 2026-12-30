#!/usr/bin/env python3
"""banjo-nx (renut_object_fill_short, 2026-12-29): a recorded draw's texture slots kept, or answered by their objects, in a short way.

The program's own RefillObjectTexturesLocked, FillObjectMissed, TextureObjectHolds, StoreTextureObject and the long way behind them (render/draw.cpp)
in fill_binds_test.py's world: one row of random draws goes through the short way and through FillTexturesLong, as before. The draws carry an object
a texture and header, as a recording makes them (now and then one made before the header was changed); bytes, headers, kinds, epochs, layouts, the
depth resolves and the draw's own target change between the draws; now and then a draw without objects goes the long way. Some draws read a slot
through tfetch3D (renut_object_fill_stacked): its fetch words are the stacked ones then, and the bind gives another table's word. The replay's part
is played too (renut_object_slots_stood): the slots whose words or object a draw changes, and some it does not, leave DrawResources::stood.

1. Behind every draw the block's words, the slots' effects, the memo, the textures and the calls made (binds, content checks, transitions, counters,
   in their order; the counters by their number) are the same in both. Where the textures crowd in the memo's sets only the words and the effects are.
2. The verify form finds nothing.
3. Forms broken on purpose are noticed.

Run: python tools/tests/object_fill_test.py
"""
import pathlib
import shutil
import subprocess
import sys
import tempfile

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent))
import fill_binds_test as fb  # noqa: E402

TAIL = r'''
struct Step { std::vector<uint64_t> log; u32 counted[2]; SharedConstants sc; u32 effects[26]; uint64_t memo; };
u32 Hash(const BindEffects &f) {
  u32 h = f.float_sampled | f.words_viewed << 1 | f.depth_source << 2 | f.slot_texture << 3;
  for (const HostTexture *t : f.transition) h = h * 131 + (t ? t->id + 1 : 0);
  return h * 131 + (f.handover_surface ? f.handover_surface->id + 1 : 0) * 7 + (f.handover_image ? f.handover_image->id + 1 : 0);
}
u32 g_kept = 0, g_kept_through = 0, g_object_slots = 0, g_missed = 0, g_verified = 0, g_wrong = 0, g_stacked = 0, g_stacked_long = 0, g_stood = 0, g_whole = 0;
std::vector<Step> Run(bool key, u32 seed, bool check) {
  std::mt19937 r(seed);
  g_log.clear();
  for (u32 i = 0; i < kTextures; ++i) {
    g_world[i] = {u32(r() % 3 ? 0 : r() % kKinds), 1, 0, u32(r() % 8 == 0)};
    g_headers[i] = {};
    for (u32 &w : g_headers[i].Format) w = r();
    for (u32 v = 0; v < 2; ++v) g_host[i][v] = {.id = i * 2 + v};
    g_surfaces[i] = {.id = i}, g_images[i] = {.id = i};
  }
  for (TextureSlotMemo &m : g_texture_slot_memo) m = {};
  for (SlotLast &l : g_slot_last) l = {};
  std::memset(g_texture_page_epochs, 0, sizeof(g_texture_page_epochs)), std::memset(g_texture_va_epochs, 0, sizeof(g_texture_va_epochs));
  g_texture_bind_gen = g_texture_epoch = g_layout_epoch = g_depth_epoch = 1, g_texture_frame = 5, g_texture_epoch_filter = {};
  g_fill_marks = {}, g_seldom = {}, g_draw_sc_track = {}, g_texture_fills = 0, g_fill_last_mask = ~0u;
  g_draw_target = nullptr, g_fetch_3d_mask = 0;
  for (u32 s = 0; s < 32; ++s) SetSlotDefaults(g_draw_sc, s);
  ask_ahead::g_crowded = seed % 4 == 3;
  g_switches = kFsMade | kFsMemos | kFsObjects | kFsRefresh | kFsLastSkip | kFsQuick | kFsPassSkip | kFsFilter | kFsCards | kFsBinds | kFsThrough |
               (key ? kFsObjectsQuick | kFsObjectsStacked | (seed % 5 ? kFsObjectsStood : 0) | (seed % 3 ? kFsObjectsFilter : 0) : 0) | (check ? kFsObjectsQuickVerify : 0);
  static std::vector<std::unique_ptr<TextureObject>> pool;
  pool.clear();
  TextureObject *made[kTextures][2] = {};  // the last made, and the one before
  std::vector<Step> out;
  // Runs with older objects: one answers with what it holds, whatever the header says now (the recording's texture: banjo_renut_resource_objects counts
  // that in its verify), and what it holds is the last fetch words it was asked with; so those runs have one fetch constant a texture and no crowded sets.
  const bool older = seed % 4 == 1;
  u32 drawn = 0, words_made = 0;
  std::pair<std::remove_reference_t<decltype(g_headers[0])>, u32> former[kTextures];
  for (auto &h : former) h.second = ~0u;
  static FastState f;
  f = {};
  DrawResources res{};
  static GuestDevice d;
  d = {};
  for (u32 n = 0; n < 700; ++n) {
    const auto page = [](u32 i) { return 0x40u + i * 3; };
    if (r() % 24 == 0) {  // a frame's end
      ++g_texture_frame, g_texture_epoch_filter.NextFrame(), ++g_depth_epoch, g_draw_target = nullptr;
      for (u32 i = 0; i < kTextures; ++i) if (g_world[i].kind == kAliased && r() % 2) BumpTexturePage(page(i));
    }
    for (u32 c = r() % 3 ? 0 : r() % 3; c; --c) {
      const u32 i = r() % 2 ? drawn : r() % kTextures;  // (often one the draw before had)
      switch (r() % 9) {
      case 0: ++g_world[i].bytes; break;
      case 1: {  // written anew, or back to what it was before
        const auto now = std::make_pair(g_headers[i], g_world[i].seen_words);
        if (r() % 2 && former[i].second != ~0u) g_headers[i] = former[i].first, g_world[i].seen_words = former[i].second;
        else g_headers[i].Format[r() % 6] ^= 1u << r() % 32, g_world[i].seen_words = ++words_made;
        former[i] = now;
        break;
      }
      case 2: g_world[i].kind = r() % kKinds; ++g_texture_epoch; BumpTexturePage(page(i)); break;
      case 3: BumpTextureVa((i + 1) * 64); break;
      case 4: {
        const u32 what = r() % 4;
        (what < 2 ? g_host[i][what].layout : what == 2 ? g_surfaces[i].layout : g_images[i].layout) = plume::RenderTextureLayout::COLOR_WRITE;
        ++g_layout_epoch;
        break;
      }
      case 5: ++g_depth_epoch; if (g_world[i].kind == kDepth) g_world[i].seen_words = ++words_made; break;
      case 6: g_draw_target = r() % 2 ? &g_surfaces[i] : nullptr; break;
      case 7: g_world[i].refuse = g_world[i].kind == kPlain; ++g_world[i].bytes; break;
      case 8: ++g_texture_epoch; break;
      }
    }
    const GuestDevice before = d;
    const DrawResources given = res;
    u32 mask = 0;
    for (u32 c = 1 + r() % 6; c; --c) mask |= 1u << r() % 8;
    for (u32 bits = mask; bits; bits &= bits - 1) {
      const u32 s = u32(std::countr_zero(bits)), i = r() % 5 ? (s * 5 + n / 40) % kTextures : r() % kTextures, v = !older && r() % 9 == 0;
      drawn = i;
      d.va[s] = (i + 1) * 64;
      d.fetch[s] = {};
      d.fetch[s].dword[0] = 2 | v, d.fetch[s].dword[1] = page(i) << 12, d.fetch[s].dword[3] = v * 3;
      if (!made[i][0] || std::memcmp(made[i][0]->header, g_headers[i].Format, 24)) {  // the recording's look: a new one for a new header
        TextureObject *o = nullptr;  // (one an address and header)
        for (const auto &p : pool) if (p->va == d.va[s] && !std::memcmp(p->header, g_headers[i].Format, 24)) o = p.get();
        if (!o) {
          pool.push_back(std::make_unique<TextureObject>());
          o = pool.back().get();
          o->va = d.va[s];
          std::memcpy(o->header, g_headers[i].Format, 24);
        }
        made[i][1] = std::exchange(made[i][0], o);
      }
      res.slot[s] = made[i][1] && older && r() % 3 == 0 ? made[i][1] : made[i][0];
    }
    res.mask = mask;
    u32 named = r() % 4 ? 0 : r() & r() & 0xFF;  // the op's slots
    for (u32 s = 0; s < 26; ++s)
      named |= u32(d.va[s] != before.va[s] || std::memcmp(&d.fetch[s], &before.fetch[s], 24) || res.slot[s] != given.slot[s]) << s;
    res.stood &= ~named;
    if (r() % 40 == 0) res.stood = 0;  // (an op that is no draw)
    if (!older && r() % 4 == 0) g_fetch_3d_mask = r() % 2 ? 0 : r() & r() & 0xFF;  // (the shaders of the draws from here on)
    if (g_fetch_3d_mask & mask) ++(key ? g_stacked : g_stacked_long);
    const bool plain = r() % 9 == 0, known = r() % 2, long_way = r() % 12 == 0;
    static BindEffects other[26];
    if (plain) {  // the full way's fill, with effects of its own
      g_draw_resources = nullptr;
      bool all = false;
      FillTexturesLong(d, mask, g_draw_sc, other, &all, d.fetch, nullptr, nullptr, 0);
      f.textures_valid = f.tex_bytes_valid = false;
    } else {
      g_draw_resources = &res;
      const Targets targets;
      u32 same = 0;
      for (u32 bits = mask & f.tex_bytes_mask; bits; bits &= bits - 1)
        same |= u32(SlotBytesSame(f, reinterpret_cast<const u8 *>(&d), u32(std::countr_zero(bits)))) << std::countr_zero(bits);
      if (!key || long_way) {  // (in the run with the key: a draw RefillTexturesLocked fills, with what it leaves behind)
        bool all = false;
        const uint64_t gen = g_texture_bind_gen;
        FillTexturesLong(d, mask, g_draw_sc, f.fx, &all, d.fetch, nullptr, nullptr, 0);
        f.textures_valid = all, f.object_headers = 0, f.texture_bind_gen = g_texture_bind_gen == gen ? gen : 0;
        for (u32 bits = mask; bits; bits &= bits - 1) {
          const u32 s = u32(std::countr_zero(bits));
          KeepSlotBytes(f, reinterpret_cast<const u8 *>(&d), s), f.texture_va[s] = d.va[s], f.texture_obj[s] = res.slot[s];
        }
        KeepTextureBytes(f, mask);
        res.stood = 0;
        f.texture_frame = g_texture_frame, f.texture_epoch = g_texture_epoch, f.depth_epoch = g_depth_epoch, f.layout_epoch = g_layout_epoch;
      } else if (!RefillObjectTexturesLocked(f, reinterpret_cast<const u8 *>(&d), g_draw_sc, targets, mask, known ? same : ~0u, known) || g_handover_targets) {
        std::printf("refused\n");
        std::exit(3);
      }
    }
    Step s{};
    for (const uint64_t e : g_log) {  // (what is only counted: by its number)
      if (e >> 56 == 1 || e >> 56 == 2) ++s.counted[(e >> 56) - 1];
      else s.log.push_back(e);
    }
    g_log.clear();
    s.sc = g_draw_sc;
    for (u32 k = 0; k < 26; ++k) s.effects[k] = (mask >> k) & 1 ? Hash(plain ? other[k] : f.fx[k]) : 0;
    for (u32 i = 0; i < kTextures; ++i)
      for (u32 v = 0; v < 4; ++v) {
        TextureFetch t{};
        t.dword[0] = 2 | (v & 1), t.dword[1] = page(i) << 12 | (v >> 1) << 10;
        const TextureSlotMemo *const set = TextureMemoSet4((i + 1) * 64, t);
        uint64_t sum = 0;  // (not the order in the set)
        for (u32 w = 0; w < 4; ++w) {
          const TextureSlotMemo &m = set[w];
          uint64_t h = 1;
          for (const uint64_t x : {uint64_t(m.va), uint64_t(m.dim) << 32 | m.index, uint64_t(m.sampler), uint64_t(Hash(m.fx)),
                                   uint64_t(m.header[0]) << 32 | m.header[5], uint64_t(m.device[0]) << 32 | m.device[3]})
            h = (h ^ x) * 0x100000001B3ull;
          sum += h;
        }
        s.memo = (s.memo ^ sum ^ g_host[i][v & 1].used_frame ^ g_host[i][v & 1].checked_frame << 20 ^ uint64_t(g_host[i][v & 1].version) << 40) * 0x100000001B3ull;
      }
    out.push_back(std::move(s));
  }
  if (key) g_stood += g_seldom.object_stood, g_whole += g_seldom.object_whole;
  if (key) g_kept += g_seldom.object_kept, g_kept_through += g_seldom.object_through, g_object_slots += g_seldom.object_slots, g_missed += g_seldom.object_missed,
           g_verified += g_seldom.object_verified, g_wrong += g_seldom.object_differ;
  return out;
}
int main() {
  uint64_t calls = 0;
  u32 draws = 0;
  for (u32 seed = 1; seed <= 400; ++seed) {
    if (seed % 16 == 5) {
      Run(true, seed, true);
      if (g_wrong) { std::printf("run %u: the verify finds %u slots different", seed, g_wrong); return 1; }
    }
    const std::vector<Step> with = Run(true, seed, false), without = Run(false, seed, false);
    for (size_t i = 0; i < with.size(); ++i) {
      const Step &a = with[i], &b = without[i];
      const bool crowded = seed % 4 == 3;
      const char *const what = std::memcmp(&a.sc, &b.sc, sizeof(a.sc)) ? "the block's words" : !crowded && std::memcmp(a.counted, b.counted, sizeof(a.counted)) ? "the counters" : std::memcmp(a.effects, b.effects, sizeof(a.effects)) ? "the effects"
                               : !crowded && a.log != b.log ? "the calls" : !crowded && a.memo != b.memo ? "the memo or the textures" : nullptr;
      if (what) {
        std::printf("run %u, draw %zu: %s differ (%zu calls, not %zu)", seed, i, what, a.log.size(), b.log.size());
        for (const std::vector<uint64_t> *l : {&a.log, &b.log}) { for (size_t k = 0; k < l->size() && k < 12; ++k) std::printf(" %llX", (unsigned long long)(*l)[k]); std::printf(";"); }
        return 1;
      }
      calls += a.log.size(), ++draws;
    }
  }
  std::printf("%u draws with %llu calls the same; of %u slots %u kept (%u through a depth resolve or an image, %u by the mask, %u fills whole), %u without an object's answer; the verify looked at %u; %u draws read through tfetch3D",
              draws, (unsigned long long)calls, g_object_slots, g_kept, g_kept_through, g_stood, g_whole, g_missed, g_verified, g_stacked);
  return g_stacked > 10000 && g_stood > 10000 && g_whole > 1000 && g_kept > 10000 && g_kept_through > 1000 && g_missed > 1000 && g_verified > 1000 ? 0 : 2;
}
'''

# What the harness lacks: the objects are the program's own here, the device is asked by its bytes, and the fast draw's state.
OBJECTS = r'''
uint64_t g_tex_obj_stored = 0;
//OBJECT
struct DrawResources { TextureObject *slot[26]; u32 mask; mutable u32 stood; };
const DrawResources *g_draw_resources = nullptr;
//HOLDS
'''
STATE = r'''
struct Targets {};
const Targets *g_handover_targets = nullptr;
struct FastState {
  bool textures_valid = false, tex_bytes_valid = false;
  u32 tex_bytes_mask = 0, tex_3d_mask = 0, tex_cube_mask = 0, texture_mask = 0, fx_float_sampled = 0, fx_words_viewed = 0, object_headers = 0,
      through_slots = 0, float_slots = 0, words_slots = 0, tex_word_bytes[26] = {};
  uint64_t texture_frame = 0, texture_epoch = 0, depth_epoch = 0, layout_epoch = 0, texture_bind_gen = 0;
  u32 tex_bytes[26][7] = {}, texture_va[26] = {}, texture_header[26][6] = {};
  TextureObject *texture_obj[26] = {};
  BindEffects fx[32] = {};
};
void SlotBytes(const u8 *d, u32 r, u32 (&to)[7]) { const auto &g = *reinterpret_cast<const GuestDevice *>(d); std::memcpy(to, g.fetch[r].dword, 24), to[6] = g.va[r]; }
void KeepSlotBytes(FastState &f, const u8 *d, u32 r) { SlotBytes(d, r, f.tex_bytes[r]), f.tex_word_bytes[r] = f.tex_bytes[r][6]; }
bool SlotBytesSame(const FastState &f, const u8 *d, u32 r) { u32 now[7]; SlotBytes(d, r, now); return !std::memcmp(now, f.tex_bytes[r], 28); }
void KeepTextureBytes(FastState &f, u32 mask) { f.tex_bytes_mask = mask, f.tex_3d_mask = g_fetch_3d_mask & mask, f.tex_bytes_valid = true; }
#define RGPU_WARN(...) (void)0
'''


def main():
    draw = (fb.RENDER / 'draw.cpp').read_text(encoding='utf-8', errors='replace').replace('\r\n', '\n')
    if 'renut_object_fill_short, true' not in draw or 'case 4300:' not in (fb.RENDER.parent / 'banjo_renut_tuning.cpp').read_text(encoding='utf-8', errors='replace'):
        print('FAIL: the key is off by default or the A/B has no line')
        return 1
    body = lambda start: fb.cut(draw, start, '\n}\n', '\n}\n')
    taken = {}

    def spy(cmd, **kw):  # fill_binds_test's own program text, as it puts it together (its first form)
        if '-o' in cmd and not taken:
            taken['text'] = pathlib.Path(next(a for a in cmd if a.endswith('.cpp'))).read_text(encoding='utf-8')
        raise StopIteration

    run, subprocess.run = subprocess.run, spy
    try:
        fb.main()
    except StopIteration:
        pass
    finally:
        subprocess.run = run
    text = taken['text']

    def change(text, was, now):
        if text.count(was) != 1:
            raise SystemExit('FAIL: the harness changed: ' + was[:70])
        return text.replace(was, now)

    text = text[:text.index('struct Step { ')]
    text = change(text, '#include <bit>', '#include <algorithm>\n#include <bit>\n#include <cstdlib>\n#include <memory>')
    # (with what an object named by its fetch constant keeps besides, renut_named_textures: named_fill_test.py; this world's words are not swapped)
    named = fb.cut(draw, '[[gnu::always_inline]] inline uint64_t NamedStill()', 'inline void StoreTextureObject(')
    store = named + body('inline void StoreTextureObject(').replace('__builtin_bswap32(o.fetch[i])', 'o.fetch[i]')
    a = text.index('struct TextureObject { u32 va')
    b = text.index('void VerifyTextureObject(...)')
    text = (text[:a] + OBJECTS.replace('//OBJECT', fb.cut(draw, 'struct alignas(64) TextureObject {', '\n};\n', '\n};\n'))
            .replace('//HOLDS', store[len(named):store.index(' {\n', len(named))] + ';\nbool TextureObjectHolds(TextureObject &, const TextureFetch &, u32, bool &, bool filter = false);\n') + text[b:])
    text = change(text, 'struct GuestDevice { u32 va[26];', 'struct GuestDevice; const GuestDevice *g_device = nullptr;\nstruct GuestDevice { GuestDevice() = default; '
                  'explicit GuestDevice(const u8 *p) { *this = *reinterpret_cast<const GuestDevice *>(p); g_device = reinterpret_cast<const GuestDevice *>(p); } u32 va[26];')
    text = change(text, '{ TextureFetch f; std::memcpy(f.dword, d.fetch[r], 24); return f; }', '{ return g_device->fetch[r]; }')
    text = change(text, 'fill_differ = 0, fill_through = 0;', 'fill_differ = 0, fill_through = 0, object_fills = 0, object_slots = 0, object_kept = 0, object_through = 0, '
                  'object_missed = 0, object_verified = 0, object_differ = 0, object_stacked = 0, object_stood = 0, object_whole = 0;')
    holds = change(body('[[gnu::always_inline]] inline bool TextureObjectHolds('), '[[gnu::always_inline]] inline bool', 'bool').replace('bool filter = false)', 'bool filter)')
    ours = (holds + body('[[gnu::cold, gnu::noinline]] void VerifySlotsStood(') + store + body('[[gnu::noinline]] void FillObjectMissed(') + body('[[gnu::cold, gnu::noinline]] void VerifyObjectFill(') +
            body('[[gnu::noinline]] bool RefillObjectTexturesLocked('))
    broken = {
        'real': None,
        'another object kept': ('if (f.texture_obj[r] == objects[r]) {', 'if (true) {'),
        'other fetch words kept': (' || (!bytes_known && !SlotBytesSame(f, device_state, r))', ''),
        'kept over a bind': ('f.texture_bind_gen != g_texture_bind_gen || ', ''),
        'kept into the next frame': (' && f.texture_frame == TextureFrameLocked()\n', '\n'),
        'a slot read as another kind kept': ('((g_fetch_3d_mask ^ f.tex_3d_mask) | f.tex_cube_mask)', '(f.tex_cube_mask)'),
        'a slot read through tfetch3D not stacked': ('        SampleAsStacked(fetch, r);\n', '        ;\n'),
        'an object held by a filter of two frames, older than those': ('(o.frame == TextureFrameLocked() || o.frame + 1 == TextureFrameLocked())', 'true'),
        'an object held whatever was raised': ('!g_texture_epoch_filter.MaybeRaised(TextureEpochBucket(fetch.BasePage()), TextureEpochBucket(va))', 'true'),
        'an image kept over a new texture epoch': ('f.texture_epoch == g_texture_epoch && ', ''),
        'an image kept over a depth resolve': ('f.depth_epoch == g_depth_epoch &&\n', '\n'),
        'an image kept under another header': ('SameBytes<24>(f.texture_header[r], &GuestPtr<const d3d::BaseTexture>(f.texture_va[r])->Format) &&', ''),
        'a header no fill of this way kept believed': ('!((f.object_headers >> r) & 1) || ', ''),
        'the draw\'s own target kept as a texture': ('           !(fx.handover_surface && HandOverSourceIsDrawTarget(fx.handover_surface));\n', '           true;\n'),
        'a kept image left in its layout': ('        if (fx.handover_surface)\n          TransitionSurfaceLocked(fx.handover_surface, plume::RenderTextureLayout::SHADER_READ);\n', ''),
        'a kept texture left in its layout': ('    if (layouts_moved)\n      for (HostTexture *t : fx.transition)', '    if (false)\n      for (HostTexture *t : fx.transition)'),
        'an object\'s texture left in its layout': ('if (o.layout_epoch != g_layout_epoch || refreshed) {', 'if (false) {'),
        'the slots answered not said to be': ('  g_slot_last_stale |= slots & ~keep & ~bound;\n', ''),
        'the slots of the draw before left in': ('    SlotsBackToDefaults(g_draw_sc, gone);\n', '    ;\n'),
        'an object kept that has another header': ('  f.texture_obj[r] = of_object ? &o : nullptr;', '  f.texture_obj[r] = &o;'),
        'a memo entry of another header': ('SameBytes<24>(m->header, &header->Format) &&', 'true &&'),
        'an object answered anew, a slot of the long way left with its old words': ('        l.obj = nullptr;\n', '        ;\n'),
        'the counters of kept slots left out': ('  if (keep & float_slots)\n', '  if (false)\n'),
        'kept by the mask over a bind': ('f.texture_bind_gen == g_texture_bind_gen && f.layout_epoch', 'f.layout_epoch'),
        'kept by the mask while a layout moved': (' && f.layout_epoch == g_layout_epoch ? may', ' ? may'),
        'the slots behind a bind not asked': ('          behind && (g_texture_bind_gen', '          false && (g_texture_bind_gen'),
        'an image kept by the mask unasked': ('    if (!image_stands(r)) [[unlikely]]\n', '    if (false)\n'),
        'a slot without its object kept by the mask': ('!f.texture_obj[r] || !f.tex_word_bytes[r]', '!f.tex_word_bytes[r]'),
        'what a kept slot goes through forgotten': ('  f.through_slots = through_slots;\n', '  f.through_slots = 0;\n'),
        'the counters of the slots kept by the mask lost': ('float_slots = f.float_slots & stood', 'float_slots = 0'),
    }
    clang = shutil.which('clang++') or 'C:/devkitPro/msys2/clang64/bin/clang++.exe'
    bad = 0
    with tempfile.TemporaryDirectory() as d:
        for i, (name, change_) in enumerate(broken.items()):
            p = ours
            if change_:
                if p.count(change_[0]) != 1:
                    print('FAIL: the text to break is gone:', name, p.count(change_[0])); bad += 1
                    continue
                p = p.replace(*change_)
            c, exe = pathlib.Path(d) / ('t%d.cpp' % i), pathlib.Path(d) / ('t%d.exe' % i)
            c.write_text(text + STATE + p + TAIL, encoding='utf-8')
            r = subprocess.run([clang, '-std=c++20', '-O1', '-static', '-w', '-I', str(fb.RENDER), str(c), '-o', str(exe)], capture_output=True, text=True)
            if r.returncode:
                print(name, 'does not compile:\n', r.stderr[:4000]); return 1
            r = subprocess.run([str(exe)], capture_output=True, text=True, timeout=200)
            print(name + ':', r.stdout.strip() or 'code %d' % r.returncode)
            if (r.returncode == 0) != (name == 'real'):
                print('FAIL' if name == 'real' else 'FAIL: not noticed'); bad += 1
                if name == 'real':
                    return 1
    print('ok' if not bad else '%d faults' % bad)
    return bad != 0


if __name__ == '__main__':
    sys.exit(main())
