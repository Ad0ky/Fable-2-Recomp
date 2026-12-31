#!/usr/bin/env python3
"""banjo-nx (2026-12-30, banjo_gpu1_point_gs / _vs, A/B 4321 and 4322): the point sprites' geometry shader with only what the particles read.

  1. The usual and the short geometry shader, compiled (DXC, SPIRV-Cross: --dxc, --spirv-cross; without them this part is left out, and said) and run
     on the same points: the corners' number, positions, clip distance and every output a pixel shader may read when the short one is picked, bit
     for bit. Dead points among them: size negative, 0, -0, NaN; behind the camera; positions NaN and infinite. What the vertex shader does not
     write for the short one (constant 905) holds rubbish in its run.
  2. The program's own choice (PointFewFits and its place in render/pipeline.cpp), the locations plume reads from a shader's text, the constant 905
     and the A/B's bind (plume_deko3d_twins.h), cut out of the sources, over random shaders: whenever the short one is picked, what the pixel shader
     reads is written, and what the short one reads is written by the vertex shader.
  3. With the game's shaders at hand (--glsl DIR): the particles' four pixel shaders fit, and in every point vertex shader the constant 905's bit N
     guards the output at location N and nothing else.
Faults planted on purpose are found.

    python tools/tests/point_few_gs_test.py [--dxc dxc.exe] [--spirv-cross spirv-cross.exe] [--glsl out/deko3d_shaders/glsl_opt]
"""
import argparse
import os
import re
import shutil
import subprocess
import sys
import tempfile

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from point_lean_gs_test import HOST, RECOMP, ROOT, glsl_of, location, read, SWITCHES  # noqa: E402

PARTICLES = {'D6B4E8659C9D8E72': 0x2010003, '259A13A4BD596E4D': 0x2010003, 'BCCF4C70ED637E58': 0x2000003, '2D06D48B239EB5AC': 0x2000003}
POINT_VS = ('5DFD59A19552C1F0', '1F81473E0BED2AF5', 'EF1990A414F89807', 'BBBFC82A960F5D3B')
ON = dict.fromkeys(SWITCHES, 0)
bad = 0


def check(ok, what):
    global bad
    if not ok:
        bad += 1
        print('FAILED:', what)
    return ok


def piece(text, start, end):
    a = text.index(start)
    return text[a:text.index(end, a) + len(end)]


HEAD = r'''
#include <algorithm>
#include <atomic>
#include <bit>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <random>
#include <string>
#include <vector>
struct vec2 { float x, y; vec2() : x(0), y(0) {} explicit vec2(float a) : x(a), y(a) {} vec2(float a, float b) : x(a), y(b) {} };
struct vec4 { float x, y, z, w; vec4() : x(0), y(0), z(0), w(0) {} explicit vec4(float a) : x(a), y(a), z(a), w(a) {}
  vec4(float a, float b, float c, float d) : x(a), y(b), z(c), w(d) {} vec2 xy() const { return {x, y}; } };
inline vec2 operator+(vec2 a, vec2 b) { return {a.x + b.x, a.y + b.y}; }
inline vec2 operator*(vec2 a, vec2 b) { return {a.x * b.x, a.y * b.y}; }
inline vec2 operator/(vec2 a, vec2 b) { return {a.x / b.x, a.y / b.y}; }
inline vec2 operator*(vec2 a, float b) { return {a.x * b, a.y * b}; }
inline float nmin(float a, float b) { return std::isnan(a) ? b : std::isnan(b) ? a : a < b ? a : b; }
inline float nmax(float a, float b) { return std::isnan(a) ? b : std::isnan(b) ? a : a > b ? a : b; }
inline vec2 spvNMin(vec2 a, vec2 b) { return {nmin(a.x, b.x), nmin(a.y, b.y)}; }
inline vec2 spvNMax(vec2 a, vec2 b) { return {nmax(a.x, b.x), nmax(a.y, b.y)}; }
struct Corner { uint32_t position[4], clip, at[32][4]; };
struct Point { vec4 position; float clip; vec4 at[32]; };
struct Shared { vec4 v[84]; } g_BanjoShared;
struct GlIn { vec4 gl_Position; float gl_ClipDistance[1]; } gl_in[1];
inline uint32_t bits(float f) { uint32_t u; memcpy(&u, &f, 4); return u; }
inline void put(uint32_t (&o)[4], const vec4 &v) { o[0] = bits(v.x); o[1] = bits(v.y); o[2] = bits(v.z); o[3] = bits(v.w); }
inline void put(uint32_t (&o)[4], const vec2 &v) { o[0] = bits(v.x); o[1] = bits(v.y); o[2] = o[3] = 0; }
inline void put(uint32_t (&o)[4], float v) { o[0] = bits(v); o[1] = o[2] = o[3] = 0; }
inline void take(vec4 &o, const vec4 &v) { o = v; }
inline void take(vec2 &o, const vec4 &v) { o = v.xy(); }
inline void take(float &o, const vec4 &v) { o = v.x; }
'''


def as_cpp(glsl, name):
    """SPIRV-Cross's text of a point geometry shader as a C++ namespace: run(point) -> corners; kIn, kOut: its locations."""
    ins, outs, decl = [], [], []
    for m in re.finditer(r'^layout\(location = (\d+)\) (in|out) (\w+) (\w+)((?:\[\d+\])*);$', glsl, re.M):
        loc, way, kind, var, dims = int(m.group(1)), m.group(2), m.group(3), m.group(4), re.findall(r'\d+', m.group(5))
        decl.append(f'static {kind} {var}{m.group(5)};')
        array = dims[1:] if way == 'in' else dims
        for k in range(int(array[0]) if array else 1):
            (ins if way == 'in' else outs).append((loc + k, var + ('[0]' if way == 'in' else '') + (f'[{k}]' if array else '')))
    body = glsl[glsl.index('void main()'):].replace('void main()', 'static void shader()')
    # whole arrays are copied element by element (C++ has no assignment of them)
    arrays = {m.group(1): m.group(2) for m in re.finditer(r'^static \w+ (out_\w+)\[(\d+)\];$', '\n'.join(decl), re.M)}
    body = re.sub(r'^(\s*)(out_\w+) = ([^;{}]+);$',
                  lambda m: m.group(0) if m.group(2) not in arrays else f'{m.group(1)}for (int k = 0; k < {arrays[m.group(2)]}; ++k) {m.group(2)}[k] = {m.group(3)}[k];',
                  body, flags=re.M)
    body = re.sub(r'(?<=[\w\]])\.xy\b', '.xy()', body)
    body = re.sub(r'(\d\.\d+)(?![\df])', r'\1f', body)
    return (f'namespace {name} {{\n' + '\n'.join(decl) + '\nstatic vec4 gl_Position; static float gl_ClipDistance[1]; static std::vector<Corner> *corners;\n'
            f'constexpr uint32_t kIn = {sum(1 << l for l, _ in ins)}u, kOut = {sum(1 << l for l, _ in outs)}u;\n'
            'static void EmitVertex() { Corner c{}; put(c.position, gl_Position); c.clip = bits(gl_ClipDistance[0]);\n' +
            ''.join(f'  put(c.at[{l}], {v});\n' for l, v in outs) + '  corners->push_back(c); }\n' + body +
            '\nstatic std::vector<Corner> run(const Point &p) { std::vector<Corner> out; corners = &out; gl_in[0].gl_Position = p.position; '
            'gl_in[0].gl_ClipDistance[0] = p.clip; gl_ClipDistance[0] = 0;\n' +
            ''.join(f'  take({v}, p.at[{l}]);\n' for l, v in ins) + '  shader(); return out; }\n}\n')


RUN = r'''
template <class U, class F> static long compare(const char *what, U usual, F few, uint32_t in, uint32_t reads, long n, long *alive) {
  std::mt19937 r(7);
  const float odd[] = {0.0f, -0.0f, 1.0f, -1.0f, NAN, INFINITY, -INFINITY, 1e-40f, -1e-40f, 3e38f, -3e38f, 0.5f, 64.0f, -64.0f};
  auto f = [&]() { return r() % 4 ? std::uniform_real_distribution<float>(-8, 200)(r) : odd[r() % std::size(odd)]; };
  long wrong = 0; *alive = 0;
  for (long i = 0; i < n; ++i) {
    for (int k = 82; k < 84; ++k) g_BanjoShared.v[k] = {f(), f(), f(), f()};
    if (i % 3) { g_BanjoShared.v[82] = {1, 1, 0, 256}; g_BanjoShared.v[83] = {1280, 720, 0, 0}; }
    Point p; p.position = {f(), f(), f(), i % 5 ? std::abs(f()) : f()}; p.clip = f();
    for (vec4 &v : p.at) v = {f(), f(), f(), f()};
    if (i % 4 == 0) p.at[26].x = -1.0f;  // a dead one, as XenosRecomp writes it
    const std::vector<Corner> a = usual(p);
    for (int l = 0; l < 32; ++l) if (!(in >> l & 1)) p.at[l] = {NAN, -7777.0f, 1e30f, NAN};  // not written for the short one
    const std::vector<Corner> b = few(p);
    *alive += !a.empty();
    bool same = a.size() == b.size();
    for (size_t c = 0; same && c < a.size(); ++c) {
      same = !memcmp(a[c].position, b[c].position, 16) && a[c].clip == b[c].clip;
      for (int l = 0; l < 27; ++l) if (reads >> l & 1) same = same && !memcmp(a[c].at[l], b[c].at[l], 16);
    }
    if (!same && !wrong++) printf("%s: point %ld differs\n", what, i);
  }
  return wrong;
}
int main(int, char **argv) {
  const long n = atol(argv[1]); long wrong = 0, alive = 0;
  const uint32_t reads[] = {@READS@};
  static_assert((few::kOut & @MOST@u) == @MOST@u && few::kIn == @IN@u && few_noclip::kIn == @IN@u && few_noclip::kOut == few::kOut);
  for (const uint32_t m : reads) {
    wrong += compare("with the clip distance", usual::run, few::run, few::kIn, m, n, &alive);
    printf("points looked at %ld (%ld with corners), read %07x, differ %ld\n", n, alive, m, wrong);
    wrong += compare("without it", usual_noclip::run, few_noclip::run, few::kIn, m, n, &alive);
    printf("points looked at %ld (%ld with corners), read %07x, no clip distance, differ %ld\n", n, alive, m, wrong);
  }
  return wrong != 0;
}
'''

RULES = r'''
#include <random>
#include <vector>
#include <functional>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <algorithm>
#include <string>
#include "renut_interpolators.h"
#include "twins.h"
enum DkStage { DkStage_Vertex, DkStage_Geometry, DkStage_Fragment };
struct Usage { uint32_t inputMask = 0, outputMask = 0; };
struct Shader { DkStage stage; Usage usage; };
static void Scan(Shader *shader, const std::string &text) {
@SCAN@
}
@FITS@
struct RenderShader { uint32_t in = 0, out = 0; };
namespace plume {
uint32_t Deko3DShaderInputMask(const RenderShader *s) { return s ? s->in : 0; }
uint32_t Deko3DShaderOutputMask(const RenderShader *s) { return s ? s->out : 0; }
}
struct Ptr { RenderShader *p = nullptr; RenderShader *get() const { return p; } explicit operator bool() const { return p; } };
struct Desc { const RenderShader *vertexShader, *pixelShader, *geometryShader = nullptr; };
struct Key { bool point_sprite; uint32_t samples; };
struct S { Ptr point_sprite_gs, point_sprite_noclip_gs, point_sprite_lean_gs, point_sprite_lean_noclip_gs, point_sprite_few_gs, point_sprite_few_noclip_gs; };
static void Choose(Desc &desc, const Key &key, const S &s, bool gs_no_clip) {
@CHOICE@
}
struct DkShader { int id; };
struct Variant { DkShader shader; const Variant *usual = nullptr; };
int main() {
  std::mt19937 r(3);
  // the locations of a text: random declarations against what was declared
  long texts = 0;
  for (int i = 0; i < 4000; ++i) {
    std::string t = "#version 460\n"; uint32_t in = 0, out = 0; Shader s{r() % 3 == 0 ? DkStage_Vertex : r() % 2 ? DkStage_Geometry : DkStage_Fragment, {}};
    for (int k = int(r() % 9); k--;) {
      const int loc = int(r() % 27); const bool o = r() % 2; int n = 1;
      t += "layout(location = " + std::to_string(loc) + ") " + (r() % 5 ? "" : "centroid ") + (o ? "out" : "in") + " vec4 v" + std::to_string(k);
      if (s.stage == DkStage_Geometry && !o) { t += "[1]"; if (r() % 2) { n = 2 + int(r() % 15); t += "[" + std::to_string(n) + "]"; } }
      t += ";\n";
      for (int l = loc; l < loc + n && l < 32; ++l) (o ? out : in) |= 1u << l;
    }
    Scan(&s, t);
    if (s.usage.inputMask != in || s.usage.outputMask != out) return printf("a text's locations: %x %x, wanted %x %x\n%s", s.usage.inputMask, s.usage.outputMask, in, out, t.c_str()), 1;
    ++texts;
  }
  // the choice
  const uint32_t few_in = @IN@u, few_out = @OUT@u, lean_out = 1u << RENUT_LOCATION_FOG0 | 1u << RENUT_LOCATION_POINTCOORD, all = (1u << 27) - 1;
  RenderShader gs[6]; long picked = 0, could = 0;
  for (int i = 0; i < 2000000; ++i) {
    RenderShader vs{0, r() % 2 ? all : r() & all}, ps{r() % 2 ? r() & r() & r() & all : r() & few_out, 1};
    if (r() % 3) vs.out |= few_in;
    const bool lean = r() % 4, few = r() % 4, noclip = r() % 2, has_noclip = r() % 8, point = r() % 8, nops = r() % 16 == 0;
    S s; s.point_sprite_gs.p = &gs[0]; if (has_noclip) s.point_sprite_noclip_gs.p = &gs[1];
    if (lean) { s.point_sprite_lean_gs.p = &gs[2]; if (has_noclip) s.point_sprite_lean_noclip_gs.p = &gs[3]; }
    if (few) { s.point_sprite_few_gs.p = &gs[4]; if (has_noclip) s.point_sprite_few_noclip_gs.p = &gs[5]; }
    const Key key{point, r() % 4 ? 1u : 4u};
    Desc d{&vs, nops ? nullptr : &ps};
    if (point) d.geometryShader = noclip && s.point_sprite_noclip_gs ? s.point_sprite_noclip_gs.get() : s.point_sprite_gs.get();
    const bool plain_noclip = d.geometryShader == &gs[1];
    Choose(d, key, s, noclip);
    const int g = d.geometryShader ? int(d.geometryShader - gs) : -1;
    const uint32_t reads = nops ? 0 : ps.in;
    if ((g < 0) != !point) return puts("a geometry shader for a draw without points, or none for one with"), 1;
    if (g >= 4) {
      ++picked;
      if (reads & ~few_out) return printf("the pixel shader reads %x, the short one writes %x\n", reads, few_out), 1;
      if (few_in & ~vs.out) return printf("the short one reads %x, the vertex shader writes %x\n", few_in, vs.out), 1;
      if (key.samples != 1) return puts("a multisampled pass got the short one"), 1;
    }
    if ((g == 2 || g == 3) && reads & ~lean_out) return puts("port 1148's: more read than written"), 1;
    if (g >= 0 && (g & 1) != plain_noclip) return puts("the other clip form"), 1;
    if (point && few && g < 2 && !(reads & ~few_out) && !(few_in & ~vs.out) && key.samples == 1) return puts("the short one would have done"), 1;
    could += point && few;
  }
  // the bind
  long binds = 0;
  for (int which = 0; which < 8; ++which)
    for (int have = 0; have < 32; ++have) {
      Variant v[3] = {{{0}}, {{1}}, {{2}}}, u[2] = {{{10}}, {{11}}};
      if (have & 1) v[0].usual = &u[0];
      if (have & 2) v[1].usual = &u[1];
      const DkShader *want[3] = {&v[0].shader, have & 4 ? nullptr : &v[1].shader, have & 8 ? nullptr : &v[2].shader};
      const bool taken = plume::Deko3DTakeUsual(want, uint32_t(which), [](const DkShader *s) { return reinterpret_cast<const Variant *>(s); });
      const bool geometry = which & 2, vertex = which & 6;
      const int vs = vertex && have & 1 ? 10 : 0, g = have & 4 ? -1 : geometry && have & 2 ? 11 : 1;
      if (want[0]->id != vs || (want[1] ? want[1]->id : -1) != g || (want[2] ? want[2]->id : -1) != (have & 8 ? -1 : 2) || taken != (vs == 10 || g == 11))
        return printf("bind: which %d, have %d\n", which, have), 1;
      // never the usual geometry shader behind a vertex shader that writes less for the short one
      if (g == 11 && have & 1 && vs != 10) return puts("the usual one reads what is not written"), 1;
      ++binds;
    }
  printf("texts %ld, pipelines 2000000 (%ld points with a short one there, picked %ld), binds %ld\n", texts, could, picked, binds);
  return 0;
}
'''


def build(tmp, name, src, extra=()):
    path = os.path.join(tmp, name + '.cpp')
    open(path, 'w', encoding='utf-8').write(src)
    cxx = shutil.which('clang++') or shutil.which('g++') or sys.exit('no C++ compiler')
    r = subprocess.run([cxx, '-std=c++20', '-O1', '-ffp-contract=off', '-w', *extra, path, '-o', os.path.join(tmp, name + '.exe')], capture_output=True, text=True)
    if r.returncode:
        sys.exit(f'{name} does not compile:\n{r.stderr[:3000]}')
    return os.path.join(tmp, name + '.exe')


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--dxc', default=os.path.join(ROOT, 'app/thirdparty/reblue-XenosRecomp/thirdparty/dxc-bin/bin/x64/dxc.exe'))
    ap.add_argument('--spirv-cross', default=os.path.join(ROOT, 'out/deko3d_tools/spirv-cross-build/spirv-cross.exe'))
    ap.add_argument('--glsl', default=os.path.join(ROOT, 'out/deko3d_shaders/glsl_opt'))
    args = ap.parse_args()
    pipeline = read(os.path.join(ROOT, 'app/src/renut_engine/gpu/render/pipeline.cpp'))
    plume = read(os.path.join(ROOT, 'app/thirdparty/plume/plume_deko3d.cpp'))
    pointcoord = location('RENUT_LOCATION_POINTCOORD', ON)
    few_in = 1 << 0 | 1 << 1 | 1 << 16 | 1 << pointcoord + 1
    few_out = 1 << 0 | 1 << 1 | 1 << 16 | 1 << pointcoord
    scan = piece(plume, '            const char *key = "\\nlayout(location = ";', 'shader->usage.outputMask |= 1u << loc;\n            }\n')
    fits = piece(pipeline, 'constexpr uint32_t kPointFewReads', '\n}\n')
    # fable2-nx: without the GPU's own point sprites (point_native), which take no geometry shader.
    choice = piece(pipeline.replace(' && !point_native', ''), '  if (key.point_sprite && s.point_sprite_lean_gs &&', '      desc.geometryShader = s.point_sprite_few_noclip_gs.get();\n  }\n')
    check('usual->usage' not in plume and 'const bool few = stages[1] && stages[1]->usual;' in plume and
          'mask = stages[1]->usage.inputMask & outs;' in plume, "the constant 905 is made of what the short one's text reads")
    rules = RULES.replace('@IN@', str(few_in)).replace('@OUT@', str(few_out))
    faults = [('the size not asked for', 'fits', '(kPointFewReads | size)) == (kPointFewReads | size)', 'kPointFewReads) == kPointFewReads'),
              ('the fog let through', 'fits', '1u << RENUT_LOCATION_POINTCOORD)', '7u << (RENUT_LOCATION_POINTCOORD - 2))'),
              ('multisampled passes too', 'choice', 'key.samples <= 1 && ', ''),
              ('the clip forms mixed up', 'choice', 'desc.geometryShader = s.point_sprite_few_gs.get();', 'desc.geometryShader = s.point_sprite_few_noclip_gs ? s.point_sprite_few_noclip_gs.get() : s.point_sprite_few_gs.get();'),
              ('an array counted as one location', 'scan', 'k-- > 1;', 'k-- > 99;'),
              ('the vertex shader left as it is with the usual geometry shader', 'twins', 'uint32_t(kTwinUsualGeometry | kTwinUsualVertex)', 'uint32_t(kTwinUsualVertex)')]
    twins = read(os.path.join(ROOT, 'app/thirdparty/plume/plume_deko3d_twins.h'))
    with tempfile.TemporaryDirectory() as tmp:
        shutil.copy(os.path.join(RECOMP, 'renut_interpolators.h'), tmp)

        def rules_run(name, **changed):
            parts = {'scan': scan, 'fits': fits, 'choice': choice, 'twins': twins, **changed}
            open(os.path.join(tmp, 'twins.h'), 'w', encoding='utf-8').write(parts['twins'])
            exe = build(tmp, name, rules.replace('@SCAN@', parts['scan']).replace('@FITS@', parts['fits']).replace('@CHOICE@', parts['choice']), ['-I', tmp])
            return subprocess.run([exe], capture_output=True, text=True)
        r = rules_run('rules')
        check(r.returncode == 0, 'the choice:\n' + r.stdout)
        print(r.stdout.strip())
        found = 0
        for i, (what, part, old, new) in enumerate(faults):
            text = {'scan': scan, 'fits': fits, 'choice': choice, 'twins': twins}[part]
            if check(old in text, f'fault "{what}": its place is gone'):
                found += check(rules_run(f'fault{i}', **{part: text.replace(old, new)}).returncode != 0, f'fault not found: {what}')
        if not (os.path.isfile(args.dxc) and os.path.isfile(args.spirv_cross)):
            print('(no DXC or SPIRV-Cross: the shaders were not run)')
        else:
            t = {n: glsl_of(args, tmp, f'point_sprite_{n}gs', ON) for n in ('', 'noclip_', 'few_', 'few_noclip_')}

            def shaders_run(name, few, few_noclip):
                src = HEAD + as_cpp(t[''], 'usual') + as_cpp(t['noclip_'], 'usual_noclip') + as_cpp(few, 'few') + as_cpp(few_noclip, 'few_noclip') + RUN
                src = src.replace('@READS@', ', '.join(str(m) for m in sorted(set(PARTICLES.values())) + [few_out])).replace('@MOST@', str(few_out)).replace('@IN@', str(few_in))
                return subprocess.run([build(tmp, name, src), '300000'], capture_output=True, text=True)
            r = shaders_run('shaders', t['few_'], t['few_noclip_'])
            check(r.returncode == 0, 'the two shaders:')
            print(r.stdout.strip())
            shader_faults = [('a corner with another coordinate', 'out_var_TEXCOORD1 = in_var_TEXCOORD1[0];', 'out_var_TEXCOORD1 = in_var_TEXCOORD0[0];'),
                             ('a dead point drawn', 'in_var_POINTSIZE[0] < 0.0', 'in_var_POINTSIZE[0] < -2.0'),
                             ('a size of 0 as it is', 'in_var_POINTSIZE[0] > 0.0', 'in_var_POINTSIZE[0] >= 0.0'),
                             ('the color forgotten', 'out_var_COLOR0 = in_var_COLOR0[0];', '')]
            for i, (what, old, new) in enumerate(shader_faults):
                if check(old in t['few_'], f'fault "{what}": its place is gone'):
                    found += check(shaders_run(f'shaderfault{i}', t['few_'].replace(old, new), t['few_noclip_']).returncode != 0, f'fault not found: {what}')
            faults += shader_faults
        print(f'planted faults found: {found} of {len(faults)}')
    if not os.path.isdir(args.glsl):
        print("(the game's shaders are not here: --glsl)")
    else:
        for ps, wanted in PARTICLES.items():
            text = read(os.path.join(args.glsl, f'ps_{ps}.glsl'))
            mask = sum(1 << int(n) for n in set(re.findall(r'^layout\(location = (\d+)\) (?:centroid |sample |noperspective |flat )?in ', text, re.M)))
            check(mask == wanted and not mask & ~few_out, f'ps_{ps} reads {mask:x}')
        for vs in POINT_VS:
            text = read(os.path.join(args.glsl, f'vs_{vs}.glsl'))
            outs = {m.group(2): int(m.group(1)) for m in re.finditer(r'^layout\(location = (\d+)\) out \w+ (\w+);', text, re.M)}
            guarded = re.findall(r'^\s*if \(\(g_banjoVsOutputs & (\d+)u\) != 0u\) \{ (\w+) = ([^;]*); \}$', text, re.M)
            check(len(guarded) == len(outs) == 27 and all(int(b) == 1 << outs[v] for b, v, _ in guarded), f'vs_{vs}: the outputs behind the constant 905')
            check(text.count('g_banjoVsOutputs') == 28 and all(len(re.findall(r'\b' + v + r'\b', text)) == 2 for v in outs), f'vs_{vs}: named elsewhere too')
            check(few_in & ~sum(1 << l for l in outs.values()) == 0, f'vs_{vs}: does not write what the short one reads')
        print(f"the game's shaders: {len(PARTICLES)} pixel, {len(POINT_VS)} vertex shaders looked at")
    # the tool that fills the cache makes the vertex shader the running game asks for
    sys.path.insert(0, os.path.join(ROOT, 'tools'))
    import deko3d_variant_cache as tool
    check((tool.POINT_FEW_IN, tool.POINT_FEW_OUT) == (few_in, few_out) and
          tool.POINT_LEAN_OUT == 1 << location('RENUT_LOCATION_FOG0', ON) | 1 << pointcoord, "tools/deko3d_variant_cache.py's locations")
    # (port 2221: only when it is asked to, and the game has the same default)
    ultimate = read(os.path.join(ROOT, 'app', 'src', 'renut_engine', 'gpu', 'ultimate.cpp'))
    check(tool.POINT_FEW_VS is False and 'REXCVAR_DEFINE_BOOL(banjo_gpu1_point_vs, false,' in ultimate, "banjo_gpu1_point_vs's default, here and in the tool")
    vs = '#define SPIRV_CROSS_CONSTANT_ID_905 1\n' + ''.join(f'layout(location = {i}) out vec4 o{i};\n' for i in range(27))
    ps = lambda mask: ''.join(f'layout(location = {i}) in vec4 i{i};\n' for i in range(27) if mask >> i & 1)
    made = lambda gs, mask, present=True, v=vs: tool.stage_spec('vs', {tool.FLAG_GS: gs, tool.FLAG_TESS: 1}, v, ps(mask) if present else None, present).get(905)
    check(all(made(tool.GS_POINT, m) is None for m in PARTICLES.values()), 'the constant 905 without --point-vs')
    tool.POINT_FEW_VS = True
    check(all(made(tool.GS_POINT, m) == few_in for m in PARTICLES.values()) and made(tool.GS_RECT, 0x2010003) is None and
          made(tool.GS_POINT, 0x2010007) is None and made(tool.GS_POINT, tool.POINT_LEAN_OUT) is None and made(tool.GS_POINT, 0, False) is None and
          made(tool.GS_POINT, 0x2010003, v=vs.replace('location = 26)', 'location = 27)')) is None, "the tool's constant 905")
    print('point_few_gs_test:', 'FAILED' if bad else 'ok')
    sys.exit(bad != 0)


if __name__ == '__main__':
    main()
