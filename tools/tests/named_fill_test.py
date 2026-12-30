#!/usr/bin/env python3
"""banjo-nx (renut_named_textures, 2026-12-30): a recorded draw's texture slots by the names of their objects, without the device's words.

The program's own RefillNamedTexturesLocked, NamedSlotAsked and VerifyNamedFill (render/draw.cpp) in object_fill_test.py's world, with
RefillObjectTexturesLocked behind them as in the program: one row of random draws goes this way and through FillTexturesLong. The objects are named by
address, header and fetch constant, as a recording makes them; the slots an op changes leave DrawResources::stood. Between the draws bytes,
headers, kinds, epochs, layouts, depth resolves and the draw's own target change; some draws read nothing (FastDrawLocked's skip_textures), some go
the full way, some the one before, some behind something that took the kept state away; a draw with nothing changed is not filled at all.
Some slots are empty (banjo_renut_empty_slots_named, A/B 4162): their fetch constant names nothing, or the slot's last texture still, or another one's
data; the address such a slot is answered by is the program's own SlotTextureVa's. In some draws they have no object, as in the A/B's off half.

1. Behind every draw the block's words and the effects of the slots it reads, the memo, the textures and the calls made (binds, content checks,
   transitions, in their order; the counters by their number) are the same in both.
2. The verify form finds nothing; it finds an object with another name than the device's words.
3. Forms broken on purpose are noticed.

Run: python tools/tests/named_fill_test.py
"""
import pathlib
import shutil
import subprocess
import sys
import tempfile

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent))
import object_fill_test as of  # noqa: E402

fb = of.fb


def main():
    draw = (fb.RENDER / 'draw.cpp').read_text(encoding='utf-8', errors='replace').replace('\r\n', '\n')
    if 'renut_named_textures, true' not in draw or 'case 4260:' not in (fb.RENDER.parent / 'banjo_renut_tuning.cpp').read_text(encoding='utf-8', errors='replace'):
        print('FAIL: the key is off by default or the A/B has no line')
        return 1
    body = lambda start: fb.cut(draw, start, '\n}\n', '\n}\n')
    taken = {}

    def spy(cmd, **kw):  # object_fill_test's own program text, as it puts it together (its first form)
        if '-o' in cmd and not taken:
            taken['text'] = pathlib.Path(next(a for a in cmd if a.endswith('.cpp'))).read_text(encoding='utf-8')
        raise StopIteration

    run, subprocess.run = subprocess.run, spy
    try:
        of.main()
    except StopIteration:
        pass
    finally:
        subprocess.run = run
    if 'text' not in taken:
        print('FAIL: object_fill_test.py gave no program')
        return 1
    text = taken['text']

    def change(text, was, now):
        if text.count(was) != 1:
            raise SystemExit('FAIL: the harness changed (%d): ' % text.count(was) + was[:90])
        return text.replace(was, now)

    text = change(text, 'uint64_t texture_frame = 0, texture_epoch = 0, depth_epoch', 'uint64_t named_at = 0, named_still = 0, named_deep = 0, named_fill = ~0ull; u32 named_slots = 0;\n'
                  '  uint64_t texture_frame = 0, texture_epoch = 0, depth_epoch')
    text = change(text, 'object_stood = 0, object_whole = 0;', 'object_stood = 0, object_whole = 0, named_fills = 0, named_whole = 0, named_slots = 0, named_back = 0, '
                  'named_again = 0, named_missed = 0, named_left = 0, named_verified = 0, named_differ = 0, named_empty = 0, named_owner = 0, empty_verified = 0, empty_differ = 0;')
    text = change(text, 'struct Step { std::vector<uint64_t> log; u32 counted[2];', '//NAMED\nstruct Step { std::vector<uint64_t> log; u32 counted[2];')
    # (a run in eight, one of those whose sets of the memo are crowded, as an object then knows more headers than the memo: three textures, each to and fro between its own bytes and an image, so that an object holds again with the words it had before one)
    text = change(text, 'case 2: g_world[i].kind = r() % kKinds;', 'case 2: g_world[i].kind = seed % 8 != 3 ? r() % kKinds : g_world[i].kind == kPlain ? (i ? kHanded : kDepth) : kPlain;')
    text = change(text, 'const u32 i = r() % 2 ? drawn : r() % kTextures;', 'const u32 i = r() % 2 ? drawn : r() % (seed % 8 != 3 ? kTextures : 3);')
    text = change(text, 'i = r() % 5 ? (s * 5 + n / 40) % kTextures : r() % kTextures,', 'i = seed % 8 == 3 ? r() % 3 : r() % 5 ? (s * 5 + n / 40) % kTextures : r() % kTextures,')
    # The empty slots: the program's own rule of their address, the bind of address 0 (the null texture, or a texture of the constant's data alone).
    text = change(text, 'bool IsTexture() const { return true; }', 'bool IsTexture() const { return dword[0] & 2u; } static TextureFetch FromHeader(const u32 *format);')
    text = change(text, 'template <class T> T *GuestPtr(u32 va) { return reinterpret_cast<T *>(&g_headers[IndexOf(va)]); }',
                  'extern "C" int printf(const char *, ...); extern "C" void exit(int);\n'
                  'template <class T> T *GuestPtr(u32 va) { if (!va) { printf("the header of no texture is read"); exit(4); } return reinterpret_cast<T *>(&g_headers[IndexOf(va)]); }\n'
                  '// (The data a header describes: its page, and in one of two headers another size than any fetch constant has.)\n'
                  'TextureFetch TextureFetch::FromHeader(const u32 *format) { TextureFetch f; for (u32 i = 0; i < kTextures; ++i) if (&g_headers[i].Format[0] == format) f.dword[1] = (0x40u + i * 3) << 12, '
                  'f.dword[2] = u32(std::popcount(format[2])) & 1u; return f; }\nHostTexture g_alone[kTextures][2];\nu32 g_last_in[26] = {};  // (the texture a slot had last, and 1)')
    va_of = (fb.cut(draw, 'u32 g_fetch_owner[d3d::kTextureFetchSlots] = {};', '\n', '\n').replace('d3d::kTextureFetchSlots', '26') + body('[[gnu::noinline]] u32 SlotTextureVaSlow(') +
             body('[[gnu::always_inline]] inline u32 SlotTextureVa(')).replace('device.U32(d3d::kDeviceOffsetTextures + r * 4)', 'device.va[r]')
    log = va_of.index('      static std::atomic<uint32_t> logged{0};\n')
    va_of = va_of[:log] + va_of[va_of.index('      return 0;\n', log):]
    text = change(text, 'u32 SlotTextureVa(const GuestDevice &d, u32 r) { return d.va[r]; }',
                  'namespace banjo::renut_gpu { bool FetchOverPointerOn() { return true; } bool FetchOwnerSameDataOn() { return true; } }\n' + va_of)
    text = change(text, '  World &w = g_world[IndexOf(va)];\n  if (w.refuse)', '  World &w = g_world[va ? IndexOf(va) : t.id / 2 - 500];\n  if (w.refuse && va)')
    text = change(text, '  const u32 i = IndexOf(va), v = fetch.dword[0] & 1u;\n', '''  if (!va) {
    *fx = {};
    if (!fetch.IsTexture()) {
      Log(8, fetch.dword[3]);
      const u32 dim = fetch.dword[5] >> 9 & 3u;
      return {dim, dim, 32 * (fetch.dword[3] & 7u)};
    }
    const u32 i = (fetch.BasePage() - 0x40u) / 3, v = fetch.dword[0] & 1u;
    HostTexture &t = g_alone[i][v];
    Log(9, t.id, g_world[i].bytes);
    fx->transition[0] = &t, fx->slot_texture = true, t.version = g_world[i].bytes, t.used_frame = t.checked_frame = g_texture_frame;
    if (t.layout != plume::RenderTextureLayout::SHADER_READ) TransitionTextureLocked(&t, plume::RenderTextureLayout::SHADER_READ);
    if (++t.binds % 5 == 3) BumpTexturePage(fetch.BasePage());
    return {0, 9000 + i * 2 + v, 32 * (fetch.dword[3] & 7u)};
  }
  const u32 i = IndexOf(va), v = fetch.dword[0] & 1u;
''')
    text = change(text, 'else g_headers[i].Format[r() % 6] ^= 1u << r() % 32,', 'else g_headers[i].Format[r() % 2 ? 2 : r() % 6] ^= 1u << r() % 32,')
    text = change(text, '    g_surfaces[i] = {.id = i}, g_images[i] = {.id = i};\n', '    g_surfaces[i] = {.id = i}, g_images[i] = {.id = i};\n    for (u32 v = 0; v < 2; ++v) g_alone[i][v] = {.id = 1000 + i * 2 + v};\n')
    text = change(text, '  g_draw_target = nullptr, g_fetch_3d_mask = 0;\n', '  g_draw_target = nullptr, g_fetch_3d_mask = 0;\n  std::memset(g_fetch_owner, 0, sizeof(g_fetch_owner)), std::memset(g_last_in, 0, sizeof(g_last_in));\n')
    text = change(text, '      drawn = i;\n', '''      if (empties && r() % 4 == 0) {  // left empty: its constant names nothing, what it named before, or a texture the slot never had
        const u32 how = r() % 8;
        if (how == 3) {  // (often the texture that the slot had: also behind a constant that named nothing)
          d.fetch[s] = {}, d.fetch[s].dword[0] = 2, d.fetch[s].dword[1] = page(r() % 4 && g_last_in[s] ? g_last_in[s] - 1 : i) << 12;
        } else if (how < 3 || !d.fetch[s].dword[1]) {
          d.fetch[s] = {};
          if (const u32 k = r() % 4; how) d.fetch[s].dword[0] = how & 1, d.fetch[s].dword[3] = k & 1, d.fetch[s].dword[5] = (k == 3 ? 2 : k >> 1) << 9;  // (four a set of the memo)
          ++g_empty_null;
        }
        g_empty_texture += d.fetch[s].IsTexture();
        if (d.fetch[s].IsTexture()) drawn = (d.fetch[s].BasePage() - 0x40u) / 3;  // (its texture's header is the next to be written anew)
        d.va[s] = 0;
        res.slot[s] = nullptr;
        if (unnamed) continue;
        for (const auto &p : pool) if (!p->va && !std::memcmp(p->fetch, d.fetch[s].dword, 24)) res.slot[s] = p.get();
        if (!res.slot[s]) {
          pool.push_back(std::make_unique<TextureObject>());
          res.slot[s] = pool.back().get();
          std::memcpy(res.slot[s]->fetch, d.fetch[s].dword, 24);
        }
        continue;
      }
      drawn = i, g_last_in[s] = i + 1;
''')
    text = change(text, '    u32 mask = 0;\n', '    u32 mask = 0;\n    const bool unnamed = r() % 12 == 0;  // (the A/B\'s off half)\n')
    text = change(text, '    res.mask = mask;\n', '    res.mask = 0;\n    for (u32 s = 0; s < 26; ++s) res.mask |= u32((mask >> s & 1) && res.slot[s]) << s;\n    const bool objects = res.mask == mask;\n')
    text = change(text, 'known = r() % 2, long_way = r() % 12 == 0;', 'known = r() % 2, long_way = r() % 12 == 0 || !objects;')
    # The recording: one object an address, header and fetch constant.
    text = change(text, '      if (!made[i][0] || std::memcmp(made[i][0]->header, g_headers[i].Format, 24)) {', '      if (!made[i][0] || std::memcmp(made[i][0]->header, g_headers[i].Format, 24) || std::memcmp(made[i][0]->fetch, d.fetch[s].dword, 24)) {')
    text = change(text, 'if (p->va == d.va[s] && !std::memcmp(p->header, g_headers[i].Format, 24)) o = p.get();',
                  'if (p->va == d.va[s] && !std::memcmp(p->header, g_headers[i].Format, 24) && !std::memcmp(p->fetch, d.fetch[s].dword, 24)) o = p.get();')
    text = change(text, '          std::memcpy(o->header, g_headers[i].Format, 24);\n', '          std::memcpy(o->header, g_headers[i].Format, 24);\n          std::memcpy(o->fetch, d.fetch[s].dword, 24);\n')
    # (An older one is of another header only.)
    text = change(text, 'res.slot[s] = made[i][1] && older && r() % 3 == 0 ?', 'res.slot[s] = made[i][1] && older && !std::memcmp(made[i][1]->fetch, d.fetch[s].dword, 24) && r() % 3 == 0 ?')
    text = change(text, '(key ? kFsObjectsQuick | kFsObjectsStacked | (seed % 5 ? kFsObjectsStood : 0) | (seed % 3 ? kFsObjectsFilter : 0) : 0) | (check ? kFsObjectsQuickVerify : 0);',
                  '(key ? kFsObjectsQuick | kFsObjectsStacked | kFsObjectsStood | kFsSamplers | kFsObjectsFilter | kFsObjectsNamed : 0) | (check ? kFsNamedVerify : 0);')
    # (the long way as RefillTexturesLocked leaves it: also where the ways by objects say no, for a slot read through tfetch3D beside an empty one)
    text = change(text, '      if (!key || long_way) {', '''      const auto fill_long = [&] {''')
    text = change(text, 'KeepSlotBytes(f, reinterpret_cast<const u8 *>(&d), s), f.texture_va[s] = d.va[s], f.texture_obj[s] = res.slot[s];\n', '''KeepSlotBytes(f, reinterpret_cast<const u8 *>(&d), s);
          const u32 va = SlotTextureVa(d, s);
          const bool by_object = objects && (d.va[s] || !EmptySlotAsked(0, d.fetch[s]));
          f.texture_va[s] = va, f.texture_obj[s] = by_object ? res.slot[s] : nullptr;
          if (!by_object) std::memcpy(f.texture_header[s], &SlotHeader(va)->Format, 24);
''')
    text = change(text, '        f.texture_frame = g_texture_frame, f.texture_epoch = g_texture_epoch, f.depth_epoch = g_depth_epoch, f.layout_epoch = g_layout_epoch;\n      } else if',
                  '        f.texture_frame = g_texture_frame, f.texture_epoch = g_texture_epoch, f.depth_epoch = g_depth_epoch, f.layout_epoch = g_layout_epoch;\n      };\n'
                  '      if (!key || long_way) {  // (in the run with the key: a draw RefillTexturesLocked fills, with what it leaves behind)\n        fill_long();\n      } else if')
    text = change(text, '        std::printf("refused\\n");\n', '''        bool empty = false;
        for (u32 bits = mask; bits; bits &= bits - 1) empty |= !d.va[std::countr_zero(bits)];
        if (empty && ((g_fetch_3d_mask & mask) || g_by_header) && !g_handover_targets) { ++g_empty_left; fill_long(); goto filled; }
        std::printf("refused\\n");\n''')
    text = change(text, '    Step s{};\n    for (const uint64_t e : g_log)', '    filled:\n    Step s{};\n    for (const uint64_t e : g_log)')
    # A draw that reads nothing in front of some; something that took the state away in front of others.
    text = change(text, '    if (plain) {  // the full way\'s fill, with effects of its own\n', '''    const bool skips = r() % 10 == 0, taken_away = r() % 60 == 0, unlisted = r() % 25 == 0;
    if (taken_away) {  // (what is kept is not to be believed: as if it were another's)
      f.textures_valid = f.tex_bytes_valid = false;
      for (BindEffects &fx : f.fx) fx = {};
    }
    if (skips && key) {
      f.named_slots = f.textures_valid ? f.named_slots : 0u;
      f.textures_valid = true, f.texture_mask = 0;
      KeepTextureBytes(f, 0);
      f.texture_frame = g_texture_frame, f.texture_epoch = g_texture_epoch, f.depth_epoch = g_depth_epoch, f.layout_epoch = g_layout_epoch;
    }
    const HostSurface *const target_before = std::exchange(g_target_last, g_draw_target);
    if (plain) {  // the full way's fill, with effects of its own
''')
    text = change(text, '      } else if (!RefillObjectTexturesLocked(f, reinterpret_cast<const u8 *>(&d), g_draw_sc, targets, mask, known ? same : ~0u, known) || g_handover_targets) {', '''      } else if (NamedFillLast(f) && !(mask & ~NamedSlotsStanding(f)) && f.texture_mask == mask && f.named_at == NamedNow() && f.named_deep == NamedDeep() &&
                 !(f.through_slots & mask) && target_before == g_draw_target && !(g_fetch_3d_mask & mask)) {  // (FastDrawLocked's kept textures)
        ++g_not_filled;
        for (u32 k = 0; k < f.fx_float_sampled; ++k) banjo::renut_gpu::CountDepthFloatSampled();
        for (u32 k = 0; k < f.fx_words_viewed; ++k) banjo::renut_gpu::CountDepthWords(true);
      } else if (const u32 before_same = f.tex_bytes_valid ? same : 0u;
                 !RefillRecordedTexturesLocked(f, reinterpret_cast<const u8 *>(&d), g_draw_sc, targets, mask, known && f.tex_bytes_valid ? before_same : ~0u, known && f.tex_bytes_valid) || g_handover_targets) {''')
    # (now and then an object by its header alone)
    text = change(text, '    static BindEffects other[26];\n', '''    static BindEffects other[26];
    if (g_by_header && !older && d.va[std::countr_zero(mask)]) {
      const u32 s = u32(std::countr_zero(mask));
      for (const auto &p : pool) if (p->va == d.va[s] && !p->fetch[0] && !std::memcmp(p->header, g_headers[IndexOf(d.va[s])].Format, 24)) res.slot[s] = p.get();
      if (n % 50 == 0 && res.slot[s]->fetch[0]) {
        pool.push_back(std::make_unique<TextureObject>());
        pool.back()->va = d.va[s];
        std::memcpy(pool.back()->header, g_headers[IndexOf(d.va[s])].Format, 24);
        res.slot[s] = pool.back().get();
      }
      res.stood &= ~(1u << s);
    }
''')
    text = change(text, '    s.sc = g_draw_sc;\n', '''    s.sc = g_draw_sc;
    {  // (a slot with words of its own is one of the track's: who takes the defaults for the rest is right)
      static SharedConstants defaults;
      defaults = g_draw_sc;
      for (u32 k = 0; k < 26; ++k)
        if (!((g_draw_sc_track.texture_slots >> k) & 1)) SetSlotDefaults(defaults, k);
      if (std::memcmp(&defaults, &g_draw_sc, sizeof(defaults))) ++g_wrong;
    }
    for (u32 k = 0; k < 32; ++k)  // (the slots the draw reads)
      if (!((mask >> k) & 1)) s.sc.texture_indices[0][k] = s.sc.texture_indices[1][k] = s.sc.texture_indices[2][k] = s.sc.sampler_indices[k] = 0;
''')
    text = change(text, '  f = {};\n  DrawResources res{};\n', '  f = {};\n  const bool empties = seed % 3 != 0;\n  g_target_last = nullptr, g_by_header = seed % 7 == 2;\n  DrawResources res{};\n')
    text = change(text, '           g_verified += g_seldom.object_verified, g_wrong += g_seldom.object_differ;\n', '''           g_verified += g_seldom.object_verified, g_wrong += g_seldom.object_differ + g_seldom.named_differ + g_seldom.empty_differ, g_empty_verified += g_seldom.empty_verified, g_empty += g_seldom.named_empty, g_owner += g_seldom.named_owner, g_names += g_seldom.named_verified,
           g_fills += g_seldom.named_fills, g_nothing += g_seldom.named_whole, g_named += g_seldom.named_slots, g_back += g_seldom.named_back, g_again += g_seldom.named_again,
           g_unanswered += g_seldom.named_missed, g_left_over += g_seldom.named_left;
''')
    end = text.index('  std::printf("%u draws with %llu calls the same; of')
    text = text[:end] + r'''  std::printf("%u draws with %llu calls the same; %u fills by names (%u of them nothing to fill), %u draws not filled, %u slots from their object (%u proven anew), "
              "%u found in the block from a draw before the last, %u without an answer, %u fills left to the way before; the verify looked at %u names and %u slots; empty slots: %u with a constant that names nothing, %u with a texture's, %u fills left to the long way, "
              "%u without an answer, %u of them with the slot's last texture, %u verified",
              draws, (unsigned long long)calls, g_fills, g_nothing, g_not_filled, g_named, g_again, g_back, g_unanswered, g_left_over, g_names, g_verified, g_empty_null, g_empty_texture, g_empty_left, g_empty, g_owner, g_empty_verified);
  return g_fills > 10000 && g_nothing > 1000 && g_not_filled > 50 && g_named > 10000 && g_back > 5000 && g_unanswered > 1000 && g_left_over > 100 && g_names > 1000 && g_verified > 1000 &&
                 g_empty_null > 10000 && g_empty_texture > 10000 && g_empty > 10000 && g_owner > 5000 && g_empty > g_owner + 1000 && g_empty_verified > 1000 ? 0 : 2;
}
'''
    world = lambda t: (t.replace('d3d::kDeviceOffsetTextures', 'offsetof(GuestDevice, va)').replace('kTextureFetchDeviceOffset', 'offsetof(GuestDevice, fetch)')
                       .replace('__builtin_bswap32(va)', 'va'))
    ours = world('constexpr u32 kDefaultTextureWords[3] = {kNullTextureSlot, kNullTexture3DSlot, kNullTextureCubeSlot};\n' + body('[[gnu::always_inline]] inline bool NamedFillLast(') +
                 body('[[gnu::cold, gnu::noinline]] void VerifyNames(') + body('[[gnu::cold, gnu::noinline]] void VerifyEmptySlots(') + body('[[gnu::cold, gnu::noinline]] void VerifyNamedFill(') +
                 fb.cut(draw, 'enum class NamedSlot : u8 {', '\n', '\n') + body('[[gnu::noinline]] NamedSlot NamedSlotAsked(') +
                 body('[[gnu::noinline]] bool RefillNamedTexturesLocked(') + body('[[gnu::always_inline]] inline bool RefillRecordedTexturesLocked('))
    ours = change(ours, 'banjo::renut_gpu::CountDepthFloatSampled(u32(std::popcount(n)));', 'for (u32 i = 0; i < u32(std::popcount(n)); ++i) banjo::renut_gpu::CountDepthFloatSampled();')
    ours = change(ours, 'banjo::renut_gpu::CountDepthWords(true, u32(std::popcount(n)));', 'for (u32 i = 0; i < u32(std::popcount(n)); ++i) banjo::renut_gpu::CountDepthWords(true);')
    ours += ('const HostSurface *g_target_last = nullptr;\nbool g_by_header = false;\n'
             'u32 g_names = 0, g_fills = 0, g_nothing = 0, g_named = 0, g_back = 0, g_again = 0, g_unanswered = 0, g_left_over = 0, g_not_filled = 0,\n    g_empty_null = 0, g_empty_texture = 0, g_empty_left = 0, g_empty = 0, g_owner = 0, g_empty_verified = 0;\n')
    broken = {
        'real': None,
        'a slot kept though an op named it': ('last & given.stood : 0u;', 'last : 0u;'),
        'kept over a bind': ('f.named_at == now ? last & given.stood', 'true ? last & given.stood'),
        'an object believed whatever moved': ('    if (o.named_at != now) {\n', '    if (!o.named_at) {\n'),
        'an object of another frame': ('o.named && o.frame == TextureFrameLocked() && ', 'o.named && '),
        'an object whose layout moved': (' && o.layout_epoch == g_layout_epoch &&\n', ' &&\n'),
        'an object whose bucket was raised': ('!g_texture_epoch_filter.MaybeRaised(o.page_bucket, o.va_bucket)', 'true'),
        'an image kept unasked': ('      if (!NamedImageStands(f, r)) [[unlikely]]\n', '      if (false)\n'),
        'an image kept over a depth resolve': ('    if (f.named_deep != deep) [[unlikely]]\n', '    if (false)\n'),
        'an image named again, kept over a depth resolve': ('\n      f.named_deep == NamedDeep() && NamedImageStands(f, r)) {', '\n      NamedImageStands(f, r)) {'),
        'an image under another header': ('SameBytes<24>(f.texture_header[r], &GuestPtr<const d3d::BaseTexture>(f.texture_va[r])->Format) && ', ''),
        'the draw\'s own target kept as a texture': (' && !(of && HandOverSourceIsDrawTarget(of));', ';'),
        'a kept image left in its layout': ('    if (f.named_at != NamedNow()) {\n', '    if (false) {\n'),
        'an object\'s texture left in its layout': ('refreshed, true)) {\n    if (o.layout_epoch != g_layout_epoch || refreshed) {\n', 'refreshed, true)) {\n    if (false) {\n'),
        'the slots behind a bind not asked': ('          bits |= behind;\n', ''),
        'the state of before a bind kept behind it': ('  const bool stays = !moved || (NamedStill() == still && deep_now == deep);\n', '  const bool stays = true;\n'),
        'another way\'s fill not noticed': ('f.named_fill == g_texture_fills && f.textures_valid', 'f.textures_valid'),
        'what took the state away not noticed': ('f.named_fill == g_texture_fills && f.textures_valid', 'f.named_fill == g_texture_fills'),
        'an object by its header alone believed': ('  if (!ObjectNamed(o)) [[unlikely]]\n    return NamedSlot::kNotNamed;\n', ''),
        'the slots answered not said to be': ('  g_slot_last_stale |= slots & ~known;', '  '),
        'the block\'s slots not said to be set': ('  g_draw_sc_track.texture_slots |= slots;\n', ''),
        'the effects of the slot before': ('o.sampler, true);\n    f.fx[r] = o.fx;\n', 'o.sampler, true);\n'),
        'a slot without its object kept': ('(known | slots) & ~lost;', '(known | slots);'),
        'what a kept slot goes through forgotten': ('  f.through_slots = through;\n', '  f.through_slots = 0;\n'),
        'the counters of kept slots lost': ('floats = f.float_slots & known', 'floats = 0'),
        'an answer for other fetch words taken for the name\'s': ('  o.named = other == 0 && ObjectNamed(o);\n', '  o.named = ObjectNamed(o);\n'),
        'a slot that remembers an object that kept nothing': ('    last.obj = ObjectKeeps(from.fx) ? obj : nullptr;\n', '    last.obj = obj;\n'),
        'the same by the memo\'s answer': ('        last.obj = ObjectKeeps(last.fx) ? obj : nullptr;\n', '        last.obj = obj;\n'),
        'an empty slot not called named': (' != 0 || !o.va;', ' != 0;'),
        'an empty slot taken for the slot\'s last texture': ('    if (o.answered_va) [[likely]]  // (an empty slot has none, and its last texture stays its last: SlotTextureVa)\n', ''),
        'an answer kept for an empty slot whose constant names a texture': (' || EmptySlotAsked(o.va, fetch))\n    return;', ')\n    return;'),
        'an empty slot whose constant names a texture said to stand': (' && !EmptySlotAsked(o.va, fetch);\n', ';\n'),
    }
    if '-f' in sys.argv:  # (only the real form and those whose name has the text behind it)
        broken = {k: v for k, v in broken.items() if k == 'real' or sys.argv[sys.argv.index('-f') + 1] in k}
    clang = shutil.which('clang++') or 'C:/devkitPro/msys2/clang64/bin/clang++.exe'
    bad = 0
    whole = text.replace('//NAMED', ours, 1)
    with tempfile.TemporaryDirectory() as d:
        for i, (name, change_) in enumerate(broken.items()):
            p = whole
            if change_:
                if p.count(change_[0]) != 1:
                    print('FAIL: the text to break is gone:', name, p.count(change_[0])); bad += 1
                    continue
                p = p.replace(*change_)
            c, exe = pathlib.Path(d) / ('t%d.cpp' % i), pathlib.Path(d) / ('t%d.exe' % i)
            c.write_text(p, encoding='utf-8')
            r = subprocess.run([clang, '-std=c++20', '-O1', '-static', '-w', '-I', str(fb.RENDER), str(c), '-o', str(exe)], capture_output=True, text=True)
            if r.returncode:
                print(name, 'does not compile:\n', r.stderr[:4000]); return 1
            r = subprocess.run([str(exe)], capture_output=True, text=True, timeout=300)
            print(name + ':', r.stdout.strip() or 'code %d' % r.returncode)
            if (r.returncode == 0) != (name == 'real'):
                print('FAIL' if name == 'real' else 'FAIL: not noticed'); bad += 1
                if name == 'real':
                    if '-k' in sys.argv:
                        pathlib.Path('named_fill_program.cpp').write_text(p, encoding='utf-8')
                    return 1
    print('ok' if not bad else '%d faults' % bad)
    return bad != 0


if __name__ == '__main__':
    sys.exit(main())
