"""banjo-nx (2026-12-30, banjo_renut_skin_fast): a vertex shader that skins once a frame may take the fast path, and only it.

    python tools/tests/skin_fast_test.py

The program's own ShadersMissWhy, compiled and asked for every pair of shaders' cases; and in the program's text: who may ask for such a shader,
that the skin mode is set behind the streams and in front of the draw, and that nothing which knows no skin mode goes on from such a draw. Then
each of these broken on purpose, which must be noticed."""
import os
import re
import subprocess
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
GPU = ROOT + '/app/src/renut_engine/gpu/render/'
DRAW = open(GPU + 'draw.cpp', encoding='utf-8').read()
OBJECTS = open(GPU + 'state_objects.inl', encoding='utf-8').read()

HEAD = r'''
#include <cstdint>
#include <cstdio>
#include <initializer_list>
using u8 = uint8_t; using u32 = uint32_t;
struct Filters { bool Empty() const { return true; } };
struct Summary { u8 fast_case; };
struct ShaderRecord { Summary draw_summary; Filters fetch_filters; };
const Summary &DrawSummaryOf(const ShaderRecord &r) { return r.draw_summary; }
enum { kFastExports, kFastSpecial, kFastWhyCount };
enum { kFwFetchFilters };
bool Fw(uint64_t, int) { return false; }
bool g_on = true;
bool SkinFastOn() { return g_on; }
'''
MAIN = r'''
int main() {
  int bad = 0;
  // The cases a record can have (ShaderFastCase): a vertex shader's skin mark comes with 'never', a pixel shader has no such mark.
  for (u32 v : {0u, 1u, u32(kCaseNever | kCaseSkinOnce), 1u | kCaseNever | kCaseSkinOnce})
    for (u32 p = 0; p < 9; ++p)  // 8: none
      for (int on = 0; on < 2; ++on)
        for (int skins = 0; skins < 2; ++skins) {
          g_on = on;
          const ShaderRecord vs{{u8(v)}, {}}, ps{{u8(p & 7)}, {}};
          const u32 pc = p == 8 ? 0 : p;
          u32 cases = 99;
          const u32 why = ShadersMissWhy(vs, p == 8 ? nullptr : &ps, 0, cases, skins);
          const bool exports = (v | pc) & kCaseExports, fur = pc & kCaseNever, once = v & kCaseSkinOnce;
          const u32 want = exports ? kFastExports : fur || (once && !(skins && on)) ? kFastSpecial : kFastWhyCount;
          if (why != want || cases != (v | pc))
            std::printf("vertex %u, pixel %u, on %d, skins %d: %u, not %u\n", v, p, on, skins, why, want), ++bad;
        }
  return bad != 0;
}
'''


def between(text, start, end):
    a = text.index(start)
    return text[a:text.index(end, a)]


def rule(draw, folder):
    source = HEAD + between(draw, 'enum : uint8_t { kCaseExports', '\n') + '\n' + \
        between(draw, '[[gnu::always_inline]] inline u32 ShadersMissWhy(', '\n}\n') + '\n}\n' + MAIN
    path = os.path.join(folder, 't.cpp')
    open(path, 'w', encoding='utf-8').write(source)
    made = subprocess.run(['clang++', '-std=c++20', '-O1', '-Wno-attributes', path, '-o', path + '.exe'], capture_output=True, text=True)
    if made.returncode:
        sys.exit('the rule does not compile: ' + made.stderr[:600])
    ran = subprocess.run([path + '.exe'], capture_output=True, text=True)
    return ran.stdout.splitlines()[:4] if ran.returncode else []


def text(draw, objects):
    wrong = []

    def want(holds, what):
        if not holds:
            wrong.append(what)

    asked = re.findall(r'ShadersMissWhy\((?!const)[^;]*?cases(, true)?\)', draw)
    want(len(asked) == 2 and asked.count(', true') == 2, 'the fast draw and the kept state behind a whole draw ask for such a shader')
    note = between(objects, 'void StateObjectNoteLocked() {', 'return StateUnmadeFor(kUmDraw);')
    want('|| f.steady_seq == 0 ||' in note, "a state's object is made of such a draw (it leaves no steady state)")
    fast = draw[draw.index('const bool skins = !whole'):]
    before = draw[:draw.index('const bool skins = !whole')]
    want(before.rstrip().endswith('return -1;') and before.rindex('BindStreams(device, call') > before.rindex('int32_t whole_place'),
         'the skin mode is not behind the streams')
    step, emit, can = fast.index('SkinFastLocked(s, cmd'), fast.index('EmitFastDraw(cmd'), fast.index('const bool can =')
    want(step < emit < can, 'the skin mode is not in front of the draw')
    want(re.search(r'&&\s*!skins$', fast[can:fast.index(';', can)]) is not None, 'a steady draw may follow a draw with a skin mode')
    want('if (!current && !hooked && !skins)' in fast, "a host packet keeps such a draw's shaders")
    whole = between(draw, 'bool WholeGeometryLocked(const GuestDevice', 'return WholeKindMiss(call, vs);')
    want('(summary.fast_case & kCaseSkinOnce)' in whole, 'such a draw may be a whole one, whose streams go with the draw')
    # The step asks what the whole way's asks.
    helper = between(draw, 'void SkinFastLocked(', '\n}\n')
    for part in ('!banjo::renut_gpu::SkinOnceOn()', 'key.reserved & 4u', 'geometry.instance_count != 1', 'geometry.per_instance', '!window'):
        want(part in helper, 'the step does not ask ' + part)
    want(0 < helper.index('SetShared(sc, sc.pad_1352[0]') < helper.find('skin = true') < helper.index('PushSharedConstants(cmd, sc)'),
         'the mode is not pushed, or not put back')
    want('if (g_draw_sc_track.skin)' in between(draw, 'void PutBackSharedLocked(', '\n}\n'), 'the mode is not put back')
    return wrong


def main():
    with tempfile.TemporaryDirectory() as d:
        wrong = rule(DRAW, d) + text(DRAW, OBJECTS)
        for w in wrong:
            print('WRONG', w)

        def broken(name, draw, objects=OBJECTS):
            assert draw != DRAW or objects != OBJECTS, name
            if rule(draw, d) or text(draw, objects):
                print('noticed:', name)
            else:
                wrong.append(name)
                print('NOT NOTICED:', name)

        broken("the fur's own pixel shaders taken too", DRAW.replace(
            ' || (device_ps && (DrawSummaryOf(*device_ps).fast_case & kCaseNever))', ''))
        broken('taken for a caller that knows no skin mode', DRAW.replace('if (!skins || !(cases & kCaseSkinOnce)', 'if (!(cases & kCaseSkinOnce)'))
        broken('the key not asked', DRAW.replace(' || !SkinFastOn())', ')'))
        broken('a steady draw behind it', DRAW.replace('&& !tex_objects &&\n                   !skins;', '&& !tex_objects;'))
        broken("a state's object of it", DRAW, OBJECTS.replace('|| f.steady_seq == 0 ||', '||'))
        broken('not put back', DRAW.replace('    g_draw_sc_track.skin = true;\n', ''))
    print('ok' if not wrong else 'WRONG: %d' % len(wrong))
    return bool(wrong)


sys.exit(main())
