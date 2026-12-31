#!/usr/bin/env python3
"""Port 2512 (nier-nx, LoLrD; 2026-12-30): tools/denormal_loads.py on made-up functions: which loads (and, with --stores, which stores) get the forms that keep a
word that is no normal single, that a second run and --restore change nothing they should not, and the script machine's test (an
integer 1 read with lfs, compared with 0.0) compiled with the real rex/ppc/diet_ops.h in the one flush mode. Planted mistakes in the
tool have to be found.
    python tools/tests/denormal_loads_test.py
"""
import contextlib
import io
import os
import re
import subprocess
import sys
import tempfile
import types

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
TOOLS = os.path.join(ROOT, 'tools')
sys.path.insert(0, TOOLS)
import denormal_loads as real  # noqa: E402

CXX = os.path.join(os.environ.get('LLVM_BIN', r'C:\devkitPro\msys2\clang64\bin'), 'clang++.exe')


def lfs(f, d, r='r3', form='whole'):
    text = '\t// lfs %s,%d(%s)\n' % (f, d, r)
    if form == 'whole':
        return text + '\tctx.%s.f64 = double(REX_LOAD_D_F32(ctx.%s.u32, %d));\n' % (f, r, d)
    if form == 'vector':
        return text + '\tctx.%s.f64 = REX_LOAD_D_F64ANY(ctx.%s.u32, %d);\n' % (f, r, d)
    if form == 'temp':
        return text + '\ttemp.u32 = REX_LOAD_D_U32(ctx.%s.u32, %d);\n\tctx.%s.f64 = double(temp.f32);\n' % (r, d, f)
    if form == 'any':
        return text + '\ttemp.u32 = REX_LOAD_D_U32(ctx.%s.u32, %d);\n\tctx.%s.f64 = rex::ppc::SingleToDoubleAnyMode(temp.u32);\n' % (r, d, f)
    return text + '\tfb%s.u32 = REX_LOAD_D_U32(ctx.%s.u32, %d);\n\tctx.%s.f64 = rex::ppc::SingleToDoublePure(fb%s.u32);\n' % (f[1:], r, d, f, f[1:])


def const(f, bits):
    return '\t// lfs %s,16(r11)\n\ttemp.u32 = REX_RO_U32(0x82000010, 0x%08X);\n\tctx.%s.f64 = double(temp.f32);\n' % (f, bits, f)


def stfs(f, d, r='r4', form='temp'):
    text = '\t// stfs %s,%d(%s)\n' % (f, d, r)
    if form == 'vector':
        return text + '\tREX_STORE_D_F32ANY(ctx.%s.u32, %d, ctx.%s.f64);\n' % (r, d, f)
    return text + '\ttemp.f32 = float(ctx.%s.f64);\n\tREX_STORE_D_U32(ctx.%s.u32, %d, temp.u32);\n' % (f, r, d)


def fcmpu(a, b):
    return '\t// fcmpu cr6,%s,%s\n\tctx.cr6.compare(ctx.%s.f64, ctx.%s.f64);\n' % (a, b, a, b)


def op(text, code):
    return '\t// %s\n\t%s\n' % (text, code)


FADD = op('fadds f0,f0,f1', 'ctx.f0.f64 = REX_FADDS(ctx.f0.f64, ctx.f1.f64);')
CALL = op('bl 0x82002000', 'ctx.lr = 0x82001010;\n\tsub_82002000(ctx, base);')
BLR = '\t// blr \n\treturn;\n'
# name -> (the body, the loads that must keep the value by their displacement, the stores by theirs)
CASES = {
    'the script test': (lfs('f0', 0) + const('f13', 0) + fcmpu('f0', 'f13') + BLR, {0}, set()),
    'its other forms': (lfs('f0', 0, form='vector') + lfs('f1', 4, form='temp') + fcmpu('f0', 'f1') + lfs('f2', 8, form='any') + const('f13', 0x80000000) + fcmpu('f13', 'f2') + BLR, {0, 4, 8}, set()),
    'a normal constant': (lfs('f0', 0) + const('f13', 0x3F800000) + fcmpu('f0', 'f13') + fcmpu('f13', 'f0') + BLR, set(), set()),
    'an infinity': (lfs('f0', 0) + const('f13', 0xFF800000) + fcmpu('f0', 'f13') + BLR, set(), set()),
    'a tiny constant': (lfs('f0', 0) + op('lfs f13,16(r11)', 'temp.u32 = REX_RO_U32(0x82000010, REX_RO_TINY32(0x00000001u));\n\tctx.f13.f64 = double(temp.f32);') + fcmpu('f0', 'f13') + BLR, {0}, set()),
    'one constant of two': (const('f13', 0x3F800000) + op('beq cr6,0x82001100', 'if (ctx.cr6.eq) goto loc_82001100;') + const('f13', 0) + 'loc_82001100:\n' + lfs('f0', 0) + fcmpu('f0', 'f13') + BLR, {0}, set()),
    'only arithmetic': (lfs('f0', 0) + lfs('f1', 4) + FADD + const('f13', 0) + fcmpu('f0', 'f13') + BLR, set(), set()),
    'moves and signs': (lfs('f0', 0) + op('fmr f2,f0', 'ctx.f2.f64 = ctx.f0.f64;') + op('fabs f3,f2', 'ctx.f3.u64 = ctx.f2.u64 & 0x7FFFFFFFFFFFFFFF;') + op('fneg f4,f3', 'ctx.f4.u64 = ctx.f3.u64 ^ 0x8000000000000000;') +
                        const('f13', 0) + fcmpu('f4', 'f13') + BLR, {0}, set()),
    'fsel': (lfs('f1', 0) + lfs('f2', 4) + lfs('f3', 8) + op('fsel f0,f1,f2,f3', 'ctx.f0.f64 = rex::ppc::GeZeroAnyMode(ctx.f1.f64) ? ctx.f2.f64 : ctx.f3.f64;') + BLR, {0}, set()),
    'what fsel chose': (lfs('f1', 0) + lfs('f2', 4) + lfs('f3', 8) + op('fsel f0,f1,f2,f3', 'ctx.f0.f64 = rex::ppc::GeZeroAnyMode(ctx.f1.f64) ? ctx.f2.f64 : ctx.f3.f64;') + const('f13', 0) + fcmpu('f0', 'f13') + BLR, {0, 4, 8}, set()),
    'over a label': (lfs('f0', 0) + op('beq cr6,0x82001100', 'if (ctx.cr6.eq) goto loc_82001100;') + lfs('f0', 4) + 'loc_82001100:\n' + const('f13', 0) + fcmpu('f0', 'f13') + BLR, {0, 4}, set()),
    'around a loop': (lfs('f0', 0) + 'loc_82001080:\n' + const('f13', 0) + fcmpu('f0', 'f13') + lfs('f0', 4) + op('bne cr6,0x82001080', 'if (!ctx.cr6.eq) goto loc_82001080;') + lfs('f0', 8) + BLR, {0, 4}, set()),
    'a call takes it': (lfs('f0', 0) + lfs('f31', 4) + CALL + const('f13', 0) + fcmpu('f0', 'f13') + fcmpu('f31', 'f13') + BLR, {4}, set()),
    'copied by a store': (lfs('f0', 0) + op('beq cr6,0x82001100', 'if (ctx.cr6.eq) goto loc_82001100;') + 'loc_82001100:\n' + stfs('f0', 20) + BLR, {0}, {20}),
    'copied, the vector form': (lfs('f0', 0, form='vector') + 'loc_82001100:\n' + stfs('f0', 20, form='vector') + BLR, {0}, {20}),
    'a pair of the generator': (lfs('f0', 0, form='pure') + stfs('f0', 20) + BLR, {0}, {20}),
    'a sum is stored': (lfs('f0', 0) + lfs('f1', 4) + FADD + stfs('f0', 20) + BLR, set(), set()),
    'a constant is stored': (const('f0', 0x3F800000) + stfs('f0', 20) + BLR, set(), set()),
    'temp in use': (op('lfs f0,0(r3)', 'ctx.f0.f64 = double(REX_LOAD_D_F32(ctx.r3.u32, 0));\n\tctx.r5.u64 = temp.u32;') + const('f13', 0) + fcmpu('f0', 'f13') + BLR, set(), set()),
}
HEAD = 'DEFINE_REX_FUNC(sub_82001000) {\n\tREX_FUNC_PROLOGUE();\n%s'
LOAD = re.compile(r'^\ttemp\.u32 = REX_LOAD_D_U32\(ctx\.r3\.u32, (\d+)\);\n\tctx\.f\d+\.f64 = rex::ppc::SingleToDoublePure\(temp\.u32\);$', re.M)
PAIR = re.compile(r'^\tfb\d+\.u32 = REX_LOAD_D_U32\(ctx\.r3\.u32, (\d+)\);$', re.M)
STORE = re.compile(r'^\ttemp\.u32 = rex::ppc::DoubleToSingleKept\(ctx\.f\d+\.f64\);\n\tREX_STORE_D_U32\(ctx\.r4\.u32, (\d+), temp\.u32\);$', re.M)


def function(body, temp=True):
    return HEAD % ('\tPPCRegister temp{};\n' if temp else '') + body + '}\n'


def failures(tool):
    """what does not hold for this tool (a module), by name"""
    bad = []
    for name, (body, loads, stores) in CASES.items():
        for temp in (True, False):
            if not temp and 'temp' in body:
                continue
            text = function(body, temp)
            try:
                new = '\n'.join(tool.rewrite(text.split('\n'), True))
            except Exception as e:  # noqa: BLE001  (a planted mistake may break the tool: found too)
                bad.append('%s: %r' % (name, e))
                continue
            got = {int(d) for d in LOAD.findall(new)} | {int(d) for d in PAIR.findall(new)}, {int(d) for d in STORE.findall(new)}
            if got != (loads, stores):
                bad.append('%s: loads %s, stores %s; wanted %s and %s' % (name, sorted(got[0]), sorted(got[1]), sorted(loads), sorted(stores)))
            if len(re.findall(r'^\tPPCRegister temp\{\};$', new, re.M)) != (1 if temp or 'temp.' in new else 0):
                bad.append('%s: the declaration of temp' % name)
            if [l for l in new.split('\n') if l.startswith('\t//') or l.startswith('loc_')] != [l for l in text.split('\n') if l.startswith('\t//') or l.startswith('loc_')]:
                bad.append('%s: the guest code changed' % name)
            if '\n'.join(tool.rewrite(new.split('\n'), True)) != new:
                bad.append('%s: a second run changes the text' % name)
            if name == 'only arithmetic' and 'Pure' in '\n'.join(tool.rewrite(new.replace('double(temp.f32)', 'rex::ppc::SingleToDoublePure(temp.u32)').split('\n'))):
                bad.append('%s: an earlier run\'s form that is not wanted any more stays' % name)
            only = '\n'.join(tool.rewrite(text.split('\n')))
            if STORE.search(only) or {int(d) for d in LOAD.findall(only)} != (set() if stores else loads):
                bad.append('%s: without --stores' % name)
            lines = new.split('\n')
            tool.restore(lines)
            back = '\n'.join(lines)
            if 'DoubleToSingleKept' in back or LOAD.search(back):
                bad.append('%s: --restore leaves some' % name)
    return bad


PLANTED = (
    ('a loop is not gone around again', 'if new != states[s]:', 'if states[s] is None:'),
    ('a call keeps every register', "if node.call or node.use == lds.ALL:", 'if False:'),
    ('a normal constant is not seen', 'return bool(sites) and all(', 'return False and all('),
    ('zero counts as a normal constant', '0x00800000 <= (kinds[s] & 0x7FFFFFFF)', '0 <= (kinds[s] & 0x7FFFFFFF)'),
    ('one normal constant is enough', 'return bool(sites) and all(', 'return bool(sites) and any('),
    ('moves are not followed', 'elif mn in COPIES and', 'elif False and'),
    ("fsel's results are not followed", "elif mn == 'fsel' and len(ops) == 4 and None", "elif False and None"),
    ("fsel's test is not looked at", "exact |= states[n][freg(ops[1])]\n        elif stores", "pass\n        elif stores"),
    ('only the first operand', 'else b)', 'else set())'),
    ('arithmetic hands it on', "        else:\n            out[dest] = unknown\n        return tuple(out)", '        return tuple(out)'),
    ('the store alone', '                exact |= sites\n', ''),
    ('the load alone', '                keep.add(n)\n', ''),
    ('temp taken while it is used', 'if m and not temp_free(body, k):', 'if False:'),
    ('temp not declared', "if uses_temp and not any(", 'if False and not any('),
    ('the old forms stay', "counts['before'] += restore(lines)\n    out, i", 'out, i'),
)

PROGRAM = r'''
#include <rex/ppc/diet_ops.h>
#include <cstdio>
#include <cstring>
#include <limits>
#include <initializer_list>
using u32 = uint32_t; using u64 = uint64_t;
union PPCRegister { u32 u32_; struct { uint32_t u32; }; struct { float f32; }; double f64; uint64_t u64; };
struct Cr { bool lt, gt, eq, un; void compare(double a, double b) { lt = a < b; gt = a > b; eq = a == b; un = !(a == a) || !(b == b); } };
struct Ctx { PPCRegister r3, r4, r11, f0, f13; Cr cr6; };
static u32 Load(const uint8_t* p) { u32 v; std::memcpy(&v, p, 4); return __builtin_bswap32(v); }
#define DEFINE_REX_FUNC(name) [[gnu::noinline]] static void name(Ctx& ctx, uint8_t* base)
#define REX_FUNC_PROLOGUE() ((void)0)
#define REX_LOAD_D_U32(r, d) Load(base + (r) + (d))
#define REX_LOAD_D_F32(r, d) std::bit_cast<float>(Load(base + (r) + (d)))
#define REX_STORE_D_U32(r, d, v) do { const u32 v_ = __builtin_bswap32(v); std::memcpy(base + (r) + (d), &v_, 4); } while (0)
#define REX_RO_U32(at, bits) u32(bits)
%s
int main() {
#if defined(REX_FPCR_ONE_MODE)
  simde_mm_setcsr(simde_mm_getcsr() | 0x8040);  // the one flush mode: denormals read and written as zero
#endif
  // The words of the test: true and false as whole numbers, the edges of the denormals, ordinary numbers, infinity, a NaN
  int compares = 0, copies = 0;
  for (u32 word : {0u, 1u, 2u, 0x80000001u, 0x007FFFFFu, 0x807FFFFFu, 0x00800000u, 0x80000000u, 0x3F800000u, 0xBF800000u, 0x7F800000u, 0x7FC00001u}) {
    alignas(8) uint8_t memory[64] = {};
    volatile u32 seen = word;
    Ctx ctx{};
    ctx.r4.u32 = 16;
    const u32 in = __builtin_bswap32(seen);
    std::memcpy(memory, &in, 4);
    sub_82001000(ctx, memory);
    const bool nan = (word & 0x7FFFFFFF) > 0x7F800000, zero = !(word << 1), negative = word >> 31;
    const bool good = ctx.cr6.eq == zero && ctx.cr6.un == nan && ctx.cr6.lt == (!nan && !zero && negative) &&
                      ctx.cr6.gt == (!nan && !zero && !negative);
    compares += !good;
    copies += Load(memory + 36) != word;
  }
  std::printf("%%d compares, %%d copies wrong\n", compares, copies);
}
'''


def compiled(folder, body, *flags):
    src, exe = os.path.join(folder, 't.cpp'), os.path.join(folder, 't.exe')
    open(src, 'w').write(PROGRAM % body)
    subprocess.run([CXX, '-std=c++23', '-O2', '-msse4.1', '-static', '-I' + os.path.join(ROOT, 'sdk', 'include'), '-I' + os.path.join(ROOT, 'sdk', 'thirdparty', 'simde'),
                    *flags, src, '-o', exe], check=True, env=dict(os.environ, PATH=os.path.dirname(CXX) + os.pathsep + os.environ['PATH']))
    return subprocess.run([exe], capture_output=True, text=True, check=True).stdout.strip()


def main():
    bad = 0

    def check(ok, what):
        nonlocal bad
        bad += not ok
        print(('ok   ' if ok else 'FAIL ') + what)

    found = failures(real)
    check(not found, '%d functions: the right loads and stores, a second run, with and without --stores, --restore%s' % (len(CASES), ''.join('\n     ' + f for f in found)))
    source = open(real.__file__, encoding='utf-8').read()
    for what, old, new in PLANTED:
        assert source.count(old) >= 1, what
        mod = types.ModuleType('planted')
        mod.__file__ = real.__file__
        exec(compile(source.replace(old, new), 'planted', 'exec'), mod.__dict__)
        check(bool(failures(mod)), 'planted, found: ' + what)

    # the test, then the copy; the compiler must not see both conversions (it drops the two together, and the word stays)
    body = CASES['the script test'][0].replace(BLR, '') + 'loc_82001100:\n\t__asm__ __volatile__("" : : : "memory");\n' + stfs('f0', 20) + BLR
    before = function(body)
    with tempfile.TemporaryDirectory() as d:
        path = os.path.join(d, 'x_recomp.0.cpp')
        def step(*args):
            with contextlib.redirect_stdout(io.StringIO()) as out:
                sys.argv = ['denormal_loads.py', '--gen', d, *args]
                real.main()
            return out.getvalue()
        open(path, 'w', newline='\n').write(before)
        said = step('--check')
        check(open(path).read() == before and '1 loads and 0 stores' in said, '--check says it and writes nothing')
        step()
        compares = open(path, newline='').read()
        step('--stores')
        after = open(path, newline='').read()
        check(compares != before and after != compares and all('SingleToDoublePure(temp.u32)' in t and '\r' not in t for t in (compares, after)), 'the file is written')
        check('taken back' in step('--restore') and 'SingleToDoublePure' not in open(path).read(), '--restore')
        if os.path.exists(CXX):
            one = '-DREX_FPCR_ONE_MODE'
            plain = compiled(d, before, one)
            right = '0 compares, 0 copies wrong'
            check(compiled(d, before, one) == '5 compares, 5 copies wrong', 'the fault: in the one flush mode the plain forms take a 1 for false and copy a zero')
            check(compiled(d, compares, one) == '0 compares, 5 copies wrong', 'the one flush mode with the port: every word compares as on the 360')
            check(compiled(d, after, one) == right, 'with --stores every word is copied too')
            check(compiled(d, before) == compiled(d, compares) == compiled(d, after) == right, 'a build with two modes (the PC): right before and after')
        else:
            print('SKIPPED: no %s' % CXX)
    print('%d failed' % bad if bad else 'all ok')
    sys.exit(bad != 0)


if __name__ == '__main__':
    main()
