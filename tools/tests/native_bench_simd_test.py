#!/usr/bin/env python3
"""Port 2125: the vector instructions of tools/native_bench/cycles.py's interpreter against simde's versions of the same ones (sdk/thirdparty/simde, arm/neon.h),
on values at the ends of each range and on any. simde follows ARM's descriptions and shares no line with the interpreter. Needs clang++ (PATH, or devkitPro's
clang64); without one it says so and tests nothing.
  python tools/tests/native_bench_simd_test.py
"""
import os
import re
import shutil
import subprocess
import sys
import tempfile
import types

HERE = os.path.dirname(os.path.abspath(__file__)); ROOT = os.path.dirname(os.path.dirname(HERE))
sys.path.insert(0, HERE)
from native_bench_cycles_test import C  # noqa: E402

CASES = 160
ARR = {'8b': ('', 8, 8), '16b': ('q', 8, 16), '4h': ('', 16, 4), '8h': ('q', 16, 8), '2s': ('', 32, 2), '4s': ('q', 32, 4), '1d': ('', 64, 1), '2d': ('q', 64, 2)}
WIDE = {'8h': ('8b', '16b'), '4s': ('4h', '8h'), '2d': ('2s', '4s')}          # a wide form, its narrow one (64 bits) and that one's upper half's register


def vt(s, arr): return f'simde_{"int" if s == "s" else "uint" if s == "u" else "float"}{ARR[arr][1]}x{ARR[arr][2]}_t'
def sfx(s, arr): return f'{s}{ARR[arr][1]}'


def forms():
    """(instruction with v0 the result, v1 .. v3 the operands; the C expression on d, x, y; the types of d, x, y)"""
    out = []
    add = lambda text, call, r, x, y=None, d=None: out.append((text, call, r, d or r, x, y))
    small = [a for a in ARR if a not in ('1d', '2d')]
    for s in 'su':
        for arr in ARR:
            q, b, n = ARR[arr]; t = vt(s, arr); f = sfx(s, arr)
            for op, c in (('qadd', 'vqadd'), ('qsub', 'vqsub'), ('hadd', 'vhadd'), ('rhadd', 'vrhadd'), ('hsub', 'vhsub'), ('abd', 'vabd')):
                if op[0] == 'q' or arr in small: add(f'{s}{op}\tv0.{arr}, v1.{arr}, v2.{arr}', f'simde_{c}{q}_{f}(x, y)', t, t, t)
            if arr in small: add(f'{s}aba\tv0.{arr}, v1.{arr}, v2.{arr}', f'simde_vaba{q}_{f}(d, x, y)', t, t, t)
            for op, c in (('shl', 'vshl'), ('rshl', 'vrshl'), ('qshl', 'vqshl'), ('qrshl', 'vqrshl')): 
                y = 'y' if b == 8 else f'simde_vshr{q}_n_s{b}(simde_vshl{q}_n_s{b}(y, {b - 8}), {b - 8})'      # (simde looks at more than the lowest byte)
                add(f'{s}{op}\tv0.{arr}, v1.{arr}, v2.{arr}', f'simde_{c}{q}_{f}(x, {y})', t, t, vt('s', arr))
            u = vt('u', arr)                                               # from here to the shifts: what the interpreter knew before port 2125
            if arr != '1d':
                for op, c in (('gt', 'vcgt'), ('ge', 'vcge')): add(f'cm{op if s == "s" else {"gt": "hi", "ge": "hs"}[op]}\tv0.{arr}, v1.{arr}, v2.{arr}', f'simde_{c}{q}_{f}(x, y)', u, t, t)
            if arr in small:
                for op in ('max', 'min'): add(f'{s}{op}\tv0.{arr}, v1.{arr}, v2.{arr}', f'simde_v{op}{q}_{f}(x, y)', t, t, t)
                if s == 'u':
                    for op, c in (('mul', 'vmul'), ('add', 'vadd'), ('sub', 'vsub')): add(f'{op}\tv0.{arr}, v1.{arr}, v2.{arr}', f'simde_{c}{q}_{f}(x, y)', t, t, t)
                    for op, c in (('mla', 'vmla'), ('mls', 'vmls')): add(f'{op}\tv0.{arr}, v1.{arr}, v2.{arr}', f'simde_{c}{q}_{f}(d, x, y)', t, t, t)
                    for op, c in (('cmeq', 'vceq'), ('cmtst', 'vtst')): add(f'{op}\tv0.{arr}, v1.{arr}, v2.{arr}', f'simde_{c}{q}_{f}(x, y)', t, t, t)
                    for op in ('umaxp', 'uminp', 'addp'): add(f'{op}\tv0.{arr}, v1.{arr}, v2.{arr}', f'simde_vp{op[-4:-1]}{q}_{f}(x, y)', t, t, t)
            for k in sorted({1, b // 2, b - 1, b}):
                add(f'{s}shr\tv0.{arr}, v1.{arr}, #{k}', f'simde_vshr{q}_n_{f}(x, {k})', t, t)
                if s == 'u' and k < b: add(f'shl\tv0.{arr}, v1.{arr}, #{k}', f'simde_vshl{q}_n_{f}(x, {k})', t, t)
                for op, c in (('sra', 'vsra'), ('rsra', 'vrsra')): add(f'{s}{op}\tv0.{arr}, v1.{arr}, #{k}', f'simde_{c}{q}_n_{f}(d, x, {k})', t, t)
                add(f'{s}rshr\tv0.{arr}, v1.{arr}, #{k}', f'simde_vrshr{q}_n_{f}(x, {k})', t, t)
                if s == 'u' and k < b: add(f'sli\tv0.{arr}, v1.{arr}, #{k}', f'simde_vsli{q}_n_{f}(d, x, {k})', t, t); add(f'sri\tv0.{arr}, v1.{arr}, #{k}', f'simde_vsri{q}_n_{f}(d, x, {k})', t, t)
            if arr in small:
                w = {8: 'h', 16: 's', 32: 'd'}[b]; wa = f'{n // 2}{w}'; W = f'simde_{"int" if s == "s" else "uint"}{2 * b}x{n // 2}_t'
                add(f'{s}addlp\tv0.{wa}, v1.{arr}', f'simde_vpaddl{q}_{f}(x)', W, t); add(f'{s}adalp\tv0.{wa}, v1.{arr}', f'simde_vpadal{q}_{f}(d, x)', W, t)
        for wide, (na, nq) in WIDE.items():
            W, N, H = vt(s, wide), vt(s, na), vt(s, nq); fn = sfx(s, na); fw = sfx(s, wide); b = ARR[na][1]
            for up, arr, T, h in (('', na, N, ''), ('2', nq, H, '_high')):
                for op, c in (('addw', 'vaddw'), ('subw', 'vsubw')): add(f'{s}{op}{up}\tv0.{wide}, v1.{wide}, v2.{arr}', f'simde_{c}{h}_{fn}(x, y)', W, W, T)
                for op, c in (('addl', 'vaddl'), ('subl', 'vsubl'), ('mull', 'vmull'), ('abdl', 'vabdl')): add(f'{s}{op}{up}\tv0.{wide}, v1.{arr}, v2.{arr}', f'simde_{c}{h}_{fn}(x, y)', W, T, T)
                for op, c in (('mlal', 'vmlal'), ('mlsl', 'vmlsl'), ('abal', 'vabal')): add(f'{s}{op}{up}\tv0.{wide}, v1.{arr}, v2.{arr}', f'simde_{c}{h}_{fn}(d, x, y)', W, T, T)
                for k in (1, b - 1): add(f'{s}shll{up}\tv0.{wide}, v1.{arr}, #{k}', f'simde_vshll{h}_n_{fn}(x, {k})', W, T)
                if wide != '8h':
                    for lane in (0, 128 // b - 1):
                        el = f'v2.{"h" if b == 16 else "s"}[{lane}]'
                        add(f'{s}mull{up}\tv0.{wide}, v1.{arr}, {el}', f'simde_vmull{h}_laneq_{fn}(x, y, {lane})', W, T, H)
                        for op, c in (('mlal', 'vmlal'), ('mlsl', 'vmlsl')): add(f'{s}{op}{up}\tv0.{wide}, v1.{arr}, {el}', f'simde_{c}{h}_laneq_{fn}(d, x, y, {lane})', W, T, H)
            for op, c, rs in ((f'{s}qxtn', 'vqmovn', s), ('sqxtun', 'vqmovun', 'u'), ('xtn', 'vmovn', 'u')):      # (known before port 2125)
                if op[0] != s and not (op == 'xtn' and s == 'u'): continue
                add(f'{op}\tv0.{na}, v1.{wide}', f'simde_{c}_{fw}(x)', vt(rs, na), W); add(f'{op}2\tv0.{nq}, v1.{wide}', f'simde_{c}_high_{fw}(d, x)', vt(rs, nq), W, None, vt(rs, na))
            if s == 'u':
                for op in ('addhn', 'subhn'): add(f'{op}\tv0.{na}, v1.{wide}, v2.{wide}', f'simde_v{op}_{fw}(x, y)', N, W, W); add(f'{op}2\tv0.{nq}, v1.{wide}, v2.{wide}', f'simde_v{op}_high_{fw}(d, x, y)', H, W, W, N)
            for k in sorted({1, b // 2, b}):
                if s == 'u': add(f'shrn\tv0.{na}, v1.{wide}, #{k}', f'simde_vshrn_n_{fw}(x, {k})', N, W); add(f'shrn2\tv0.{nq}, v1.{wide}, #{k}', f'simde_vshrn_high_n_{fw}(d, x, {k})', H, W, None, N)
                for op, c, rs in (('qshrn', 'vqshrn', s), ('qrshrn', 'vqrshrn', s), ('rshrn', 'vrshrn', s), ('qshrun', 'vqshrun', 'u'), ('qrshrun', 'vqrshrun', 'u')):
                    if op[-2] == 'u' and s == 'u': continue
                    name = op if op == 'rshrn' else s + op
                    add(f'{name}\tv0.{na}, v1.{wide}, #{k}', f'simde_{c}_n_{fw}(x, {k})', vt(rs, na), W)
                    add(f'{name}2\tv0.{nq}, v1.{wide}, #{k}', f'simde_{c}_high_n_{fw}(d, x, {k})', vt(rs, nq), W, None, vt(rs, na))
        for arr, r in (('8b', 'h'), ('16b', 'h'), ('4h', 's'), ('8h', 's'), ('4s', 'd')):
            q, b, n = ARR[arr]; add(f'{s}addlv\t{r}0, v1.{arr}', f'simde_vaddlv{q}_{sfx(s, arr)}(x)', f'{"int" if s == "s" else "uint"}{2 * b}_t', vt(s, arr))
        for arr in ('8b', '16b', '4h', '8h', '4s'):
            q, b, n = ARR[arr]
            for op in ('max', 'min'): add(f'{s}{op}v\t{"bhs"[[8, 16, 32].index(b)]}0, v1.{arr}', f'simde_v{op}v{q}_{sfx(s, arr)}(x)', f'{"int" if s == "s" else "uint"}{b}_t', vt(s, arr))
    for arr in ('4h', '8h', '2s', '4s'):
        q, b, n = ARR[arr]; t = vt('s', arr); f = sfx('s', arr); e = 'hs'[b == 32]; Q = f'simde_int{b}x{128 // b}_t'
        for op in ('sqdmulh', 'sqrdmulh'):
            c = 'v' + op[1:]; add(f'{op}\tv0.{arr}, v1.{arr}, v2.{arr}', f'simde_{c}{q}_{f}(x, y)', t, t, t); add(f'{op}\tv0.{arr}, v1.{arr}, v2.{e}[1]', f'simde_{c}{q}_laneq_{f}(x, y, 1)', t, t, Q)
    for arr in ARR:
        q, b, n = ARR[arr]; t = vt('s', arr); f = sfx('s', arr)
        for op in ('sqabs', 'sqneg', 'neg'): add(f'{op}\tv0.{arr}, v1.{arr}', f'simde_v{op.lstrip("s")}{q}_{f}(x)', t, t)
        if arr in small:
            for op in ('clz', 'cls'): add(f'{op}\tv0.{arr}, v1.{arr}', f'simde_v{op}{q}_{f}(x)', t, t)
        if b == 8: add(f'cnt\tv0.{arr}, v1.{arr}', f'simde_vcnt{q}_s8(x)', t, t)
        if b >= 32 and arr != '1d':
            F = vt('f', arr)
            for op, c in (('frintn', 'vrndn'), ('frintm', 'vrndm'), ('frintz', 'vrnd'), ('frintp', 'vrndp'), ('frinta', 'vrnda'), ('frinti', 'vrndi'), ('frintx', 'vrndx'), ('fsqrt', 'vsqrt')): add(f'{op}\tv0.{arr}, v1.{arr}', f'simde_{c}{q}_f{b}(x)', F, F)
    for r, T in (('s', 'int32_t'), ('h', 'int16_t')):                      # one lane alone
        for op in ('sqadd', 'sqsub'): add(f'{op}\t{r}0, {r}1, {r}2', f'simde_v{op[1:]}{r}_s{16 if r == "h" else 32}(x, y)', T, T, T)
    add('addp\td0, v1.2d', 'simde_vpaddd_s64(x)', 'int64_t', 'simde_int64x2_t')
    add('sshr\td0, d1, #18', 'simde_vshrd_n_s64(x, 18)', 'int64_t', 'int64_t'); add('cmge\td0, d1, #0', 'simde_vcgezd_s64(x)', 'uint64_t', 'int64_t'); add('cmeq\td0, d1, d2', 'simde_vceqd_s64(x, y)', 'uint64_t', 'int64_t', 'int64_t')
    for r, c in (('b', 8), ('h', 16), ('w', 32), ('x', 64)): add(f'crc32c{r}\tw0, w1, {"x" if r == "x" else "w"}2', f'crc<uint{c}_t>(x, y)', 'uint32_t', 'uint32_t', f'uint{c}_t')
    return out


CPP = r'''#include <cstdint>
#include <cstdio>
#include <cstring>
#include <cmath>
#include <simde/arm/neon.h>
#include <simde/x86/sse4.2.h>
extern "C" double roundeven(double v) { return std::nearbyint(v); }  // (MinGW's libm has none; the rounding mode is nearest, halves to even)
extern "C" float roundevenf(float v) { return std::nearbyintf(v); }
struct Q { uint64_t a, b; };
static uint64_t st = 0x9E3779B97F4A7C15ull;
static uint64_t Any() { st ^= st << 13; st ^= st >> 7; st ^= st << 17; return st; }
static uint64_t Word(int n) {  // half of them from the ends of the ranges, by lanes of 8 to 64 bits; floats among them
  static const uint64_t e8[] = {0, 1, 0x7F, 0x80, 0x81, 0xFF, 2, 0x40}, e16[] = {0, 1, 0x7FFF, 0x8000, 0x8001, 0xFFFF, 0x00FF, 0xFF00},
    e32[] = {0, 0x80000000, 0x7FFFFFFF, 0xFFFFFFFF, 0x3F000000, 0xBF000000, 0x40200000, 0x7F800000, 0xC0200000, 0x4B000001, 0x3EFFFFFF, 0xBFC00000, 0x80000001, 0x00800000};
  const uint64_t r = Any(); uint64_t v = 0;
  switch (n % 5) {
    case 0: for (int i = 0; i < 8; ++i) v |= e8[(r >> 3 * i) & 7] << 8 * i; return v;
    case 1: for (int i = 0; i < 4; ++i) v |= e16[(r >> 3 * i) & 7] << 16 * i; return v;
    case 2: return e32[r % 14] | e32[(r >> 20) % 14] << 32;
    case 3: { const double d[] = {0.5, -0.5, 1.5, 2.5, -2.5, 4503599627370497.5, -0.0, 1e300}; memcpy(&v, &d[r & 7], 8); return (r >> 8) % 3 ? v : (r >> 9) % 2 ? 0x8000000000000000ull : 0x7FFFFFFFFFFFFFFFull; }
    default: return r;
  }
}
template <class T> static T As(const Q& q) { T t; memcpy(&t, &q, sizeof(t)); return t; }
template <class T> static uint32_t crc(uint32_t c, T v) {  // the 360's games' own never use it; the runtime does
  if constexpr (sizeof(T) == 1) return simde_mm_crc32_u8(c, v); else if constexpr (sizeof(T) == 2) return simde_mm_crc32_u16(c, v);
  else if constexpr (sizeof(T) == 4) return simde_mm_crc32_u32(c, v); else return uint32_t(simde_mm_crc32_u64(c, v));
}
template <class R> static void Say(int f, const Q& d, const Q& x, const Q& y, const R& r) {
  Q o{0, 0}; memcpy(&o, &r, sizeof(r));
  std::printf("%d %016llx%016llx %016llx%016llx %016llx%016llx %016llx%016llx\n", f, (unsigned long long)d.b, (unsigned long long)d.a, (unsigned long long)x.b, (unsigned long long)x.a,
              (unsigned long long)y.b, (unsigned long long)y.a, (unsigned long long)o.b, (unsigned long long)o.a);
}
'''


def simde_slips(text, x, y):
    """the bits of the lanes where simde does not follow ARM's description (looked at one by one, 2026-12-29; HAND below has ARM's answers): the unsigned
    shifts to the right by the lane's width or more, and the doubled product of the lowest value with itself, which has to be held at the highest;
    in 8h it turns every result of 0x7FFF into 0x8000 (qrdmulh.h compares with INT16_MAX where it means the lowest value)"""
    m = re.match(r'(uqshl|uqrshl|sqr?dmulh)\tv0\.(\w+), v1\.\w+, v2\.(\w+)(?:\[1\])?', text)
    if not m: return 0
    b, n = ARR[m[2]][1:]; mk = (1 << b) - 1; low = 1 << b - 1; out = 0
    for i in range(n):
        p, q = x >> b * i & mk, y >> b * (1 if text[-1] == ']' else i) & mk
        if m[1] == 'sqrdmulh' and m[2] == '8h' and 2 * C.sx(p, 16) * C.sx(q, 16) + 0x8000 >> 16 == 0x7FFF: out |= mk << b * i
        if p == q == low if 'mulh' in m[1] else 128 <= (q & 255) <= 256 - b: out |= mk << b * i
    return out


HAND = [  # (0x8001 x 0x8000: 32767.5, cut to 0x7FFF)
    ('sqrdmulh\tv0.8h, v1.8h, v2.8h', 0x8001, 0x8000, 0x7FFF),
    # by ARM's description, worked out by hand: text, x, y, result
    ('sqrdmulh\tv0.4h, v1.4h, v2.4h', 0x8000_8000_7FFF_0001, 0x8000_7FFF_7FFF_4000, 0x7FFF_8001_7FFE_0001),
    ('sqdmulh\tv0.2s, v1.2s, v2.s[1]', 0x80000000_7FFFFFFF, 0x80000000_00000000, 0x7FFFFFFF_80000001),
    ('uqshl\tv0.2s, v1.2s, v2.2s', 0xFFFFFFFF_80000001, 0x000000E0_01FF0200, 0x00000000_80000001),       # by -32; by 0: only the lowest byte counts
    ('uqshl\tv0.8b, v1.8b, v2.8b', 0xFF_FF_FF_FF_01_01_01_00, 0x81_F8_F9_00_07_08_09_7F, 0x00_00_01_FF_80_FF_FF_00),
    ('uqrshl\tv0.4s, v1.4s, v2.4s', 0xFF0000FF_7FFFFFFF_80000000_FFFFFFFF, 0x000000E0_000000E0_000000E0_000000DF, 0x00000001_00000000_00000001_00000000),
    ('uqrshl\tv0.2d, v1.2d, v2.2d', 0x8000000000000000_FFFFFFFFFFFFFFFF, 0x00000000000000C0_00000000000000BF, 0x0000000000000001_0000000000000000),
]


def nan(v, z): return any((v >> i & (0x7FFFFFFF if z == 32 else 0x7FFFFFFFFFFFFFFF)) > (0x7F800000 if z == 32 else 0x7FF0000000000000) for i in range(0, 128, z))


def main():
    clang = shutil.which('clang++') or next((p for p in ('C:/devkitPro/msys2/clang64/bin/clang++.exe', '/opt/devkitpro/msys2/clang64/bin/clang++') if os.path.exists(p)), None)
    if not clang: print('native_bench_simd_test: no clang++ here, nothing tested'); return 0
    if not hasattr(C, 'where_of'): C.where_of = lambda *a: None
    fs = forms(); parts = 6
    with tempfile.TemporaryDirectory(prefix='simd_') as tmp:
        jobs = []
        for p in range(parts):
            body = CPP + 'int main() {\n  for (int i = 0; i < %d; ++i) {\n' % CASES
            for k in range(p, len(fs), parts):
                text, call, r, dt, xt, yt = fs[k]
                body += f'    {{ const Q D{{Word(i), Word(i / 5)}}, X{{Word(i + 1), Word(i / 5 + 1)}}, Y{{Word(i / 5 + i), Word(i / 7 + 3)}}; const auto d = As<{dt}>(D); const auto x = As<{xt}>(X); const auto y = As<{yt or xt}>(Y); (void)d; (void)y; const {r} o = {call}; Say({k}, D, X, Y, o); }}\n'
            src = f'{tmp}/t{p}.cpp'; open(src, 'w').write(body + '  }\n}\n')
            env = dict(os.environ, PATH=os.path.dirname(clang) + os.pathsep + os.environ.get('PATH', ''))
            jobs.append((subprocess.Popen([clang, '-std=c++20', '-O1', '-w', '-ffp-contract=off', '-I' + ROOT + '/sdk/thirdparty/simde', src, '-o', f'{tmp}/t{p}.exe', '-lm'], stderr=subprocess.PIPE, text=True, env=env), env))
        bad = {}; seen = set(); runs = 0; left_out = 0
        for text, x, y, want in HAND:
            c = C.Cpu(C.Mem(), {}); c.v[1], c.v[2] = x, y; c.step(0x100, text)
            if c.v[0] != want: bad.setdefault(text, []).append((0, x, y, c.v[0], want))
        for p, (j, env) in enumerate(jobs):
            err = j.communicate()[1]
            if j.returncode: print('\n'.join(l for l in err.splitlines() if 'error' in l)[:3000]); return 1
            for line in subprocess.run([f'{tmp}/t{p}.exe'], capture_output=True, text=True, env=env).stdout.splitlines():
                k, d, x, y, want = line.split(); k = int(k); d, x, y, want = (int(v, 16) for v in (d, x, y, want)); text = fs[k][0]; seen.add(k); runs += 1
                c = C.Cpu(C.Mem(), {}); c.v[0], c.v[1], c.v[2] = d, x, y
                if 'crc' in text: c.x[1], c.x[2] = x & 0xFFFFFFFF, y & C.M64
                c.step(0x100, text); got = c.x[0] if 'crc' in text else c.v[0]
                if re.match('frint|fsqrt', text):                          # which not-a-number comes out is no part of this
                    z = 32 if '.2s' in text or '.4s' in text else 64; mk = (1 << z) - 1
                    if all((got >> i & mk) == (want >> i & mk) or (nan(got >> i & mk, z) and nan(want >> i & mk, z)) for i in range(0, 128, z)): continue
                skip = simde_slips(text, x, y); left_out += bool(skip & (got ^ want))
                if (got ^ want) & ~skip: bad.setdefault(text, []).append((d, x, y, got, want))
        for text, l in bad.items(): print('WRONG', repr(text), len(l), 'of', CASES, 'e.g. d %032x x %032x y %032x got %032x want %032x' % l[0])
        print(f'{len(seen)} forms, {runs} runs, {len(bad)} forms wrong; in {left_out} runs simde slipped (simde_slips)'); assert len(seen) == len(fs)
    print('FAIL' if bad else 'PASS'); return bool(bad)


if __name__ == '__main__': sys.exit(main())
