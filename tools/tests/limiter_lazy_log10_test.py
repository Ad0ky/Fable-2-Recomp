#!/usr/bin/env python3
"""tools/limiter_lazy_log10.py on a cut-down copy of the XAudio limiter (the statements as the last steps of post_codegen.py leave them, 2026-12-29):
the one place is found in every form seen so far, a second run changes nothing, an unknown form changes nothing and is said loudly, and post_codegen.py
says it again as its last word. Then, with a C++ compiler, the rewritten loop and the loop as it was run on the same made-up samples: the same registers,
the same words in the dead frame, and far fewer calls.
  python tools/tests/limiter_lazy_log10_test.py"""
import os
import re
import shutil
import subprocess
import sys
import tempfile

TOOLS = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, TOOLS)
import limiter_lazy_log10 as l  # noqa: E402

PARAMS = ('PPCContext& __restrict REX_CTX_NAME, uint8_t* base, [[maybe_unused]] S& s, PPCRegister& l_f1, PPCRegister& l_f3, PPCRegister& l_f4, '
          'PPCRegister& l_f13, PPCRegister& l_r1, PPCRegister& l_r9, u32& rex_card_run')
COPY = '''namespace banjo::hot::n_82B6A678 {

template <class S>
BANJO_HOT_ROOT_SPEC static void f_sub_82B6A678(PPCContext& __restrict REX_CTX_NAME, uint8_t* base, [[maybe_unused]] S& s);
template <class S>
[[gnu::always_inline]] static inline void f_rex_log10(PARAMS);

template <class S>
BANJO_HOT_ROOT_SPEC static void f_sub_82B6A678(PPCContext& __restrict REX_CTX_NAME, uint8_t* base, [[maybe_unused]] S& s) {
	u32 rex_card_run = 0;
	PPCRegister l_f1 = ctx.f1;
	PPCRegister l_f3 = ctx.f3;
	PPCRegister l_f4 = ctx.f4;
	PPCRegister l_f13 = ctx.f13;
	PPCRegister l_r1 = ctx.r1;
	PPCRegister l_r9 = ctx.r9;
	REX_FUNC_PROLOGUE();
	PPCCRRegister cr6{};
	PPCRegister r27{};
	PPCRegister r28{};
	PPCRegister r31{};
	PPCRegister f0{};
	PPCRegister f27{};
	PPCRegister f29{};
	f29.f64 = 20.0;
	r31.u64 = 0;
	l_r1.u64 = l_r1.u64 - 192;
	r27.s64 = 0;
loc_82B6A6EC:
	r28.s64 = 0;
loc_82B6A6F4:
	f27.f64 = Next(ctx);
	if (s.Stopped()) return;
	l_f1.f64 = f27.f64;
	{ f_rex_log10(ctx, base, s, l_f1, l_f3, l_f4, l_f13, l_r1, l_r9, rex_card_run); if (s.Stopped()) return; }
	ctx.fpscr.disableFlushMode();
	l_f13.f64 = double(float(l_f1.f64));
	f0.f64 = double(REX_LOAD_D_F32(REX_RQZ(r31), 12));
	REX_COMPARE_FLOATS(cr6, f27.f64, f0.f64);
	l_f13.f64 = REX_FMULS_L(l_f13.f64, f29.f64);
	if (__builtin_expect_with_probability(!cr6.gt, 1, 0.700)) goto loc_82B6A758;
	Pow(ctx, base, l_f1, l_f3, l_f4, l_f13);
loc_82B6A758:
	l_f13.f64 = 1.0;
	r28.s64 = r28.s64 + 1;
	cr6.compare<int32_t>(r28.s32, 16);
	if (cr6.lt) goto loc_82B6A6F4;
	r27.u64 = r27.s64 + 1;
	cr6.compare<int32_t>(r27.s32, 3);
	if (cr6.lt) goto loc_82B6A6EC;
	ctx.f1 = l_f1; ctx.f3 = l_f3; ctx.f4 = l_f4;
loc_82B6A7D0:
	l_r1.s64 = l_r1.s64 + 192;
	{ REX_CARD_FLUSH(); return; }
}

template <class S>
[[gnu::always_inline]] static inline void f_rex_log10(PARAMS) {
	++ctx.calls;
	const double x = l_f1.f64;
	std::memcpy(base + l_r1.u32 - 80, &x, 8);
	if (x == 1.0) { l_f1.f64 = 0.0; return; }
	l_r9.u64 = std::bit_cast<uint64_t>(x) >> 48;
	if ((l_r9.u32 & 0x7FF0u) == 0x7FF0u || !(x > 0.0)) { l_f1.f64 = -x; return; }
	l_f3.f64 = x * 3; l_f4.f64 = x * 4; l_f13.f64 = x * 13;
	std::memcpy(base + l_r1.u32 - 112, &l_f3.f64, 8);
	l_f1.f64 = std::log10(x);
	return;
}
}  // namespace banjo::hot::n_82B6A678
'''.replace('PARAMS', PARAMS)
RUN = r'''
#include <bit>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <random>
using u32 = uint32_t;
struct PPCRegister { union { uint64_t u64 = 0; int64_t s64; uint32_t u32; int32_t s32; double f64; }; };
struct PPCCRRegister { bool lt = false, gt = false, eq = false; template <class T> void compare(T a, T b) { lt = a < b, gt = a > b, eq = a == b; } };
struct Fpscr { void disableFlushMode() {} };
struct PPCContext { PPCRegister f1, f3, f4, f13, r1, r9; Fpscr fpscr; const double* in; long calls; };
struct Fast { static constexpr bool Stopped() { return false; } };
static double Next(PPCContext& c) { return double(float(*c.in++)); }
static float limit;
#define REX_CTX_NAME ctx
#define BANJO_HOT_ROOT_SPEC
#define REX_FUNC_PROLOGUE()
#define REX_CARD_FLUSH()
#define REX_RQZ(r) (r).u32
#define REX_LOAD_D_F32(r, d) limit
#define REX_COMPARE_FLOATS(cr, a, b) (cr).compare<double>(a, b)
#define REX_FMULS_L(a, b) double(float((a) * (b)))
// It reads what log10 made and leaves something of its own behind.
static void Pow(PPCContext&, uint8_t* base, PPCRegister& f1, PPCRegister& f3, PPCRegister& f4, PPCRegister& f13) {
  f4.f64 = f1.f64 + f13.f64;
  f1.f64 = f3.f64 * 0.5;
  std::memcpy(base + 4096 - 192 - 112, &f4.f64, 8);
}
#include "lazy.h"
#undef BANJO_LAZY_LOG10_ON
#define BANJO_LAZY_LOG10_ON 0
#define n_82B6A678 n_plain
#include "lazy.h"
int main() {
  std::mt19937 g(5);
  const double odd[] = {0.0, 1.0, INFINITY, NAN, -1.0, 1e-40, 0.5, 2.0};
  long calls[2] = {}, bad = 0;
  for (int run = 0; run < 20000; ++run) {
    limit = std::array{0.0f, 0.5f, 1.0f, 1e30f, -2.0f, float(NAN)}[g() % 6];
    double in[48];
    const uint32_t kind = g() % 4;
    for (double& v : in) v = kind == 0 ? odd[g() % 8] : kind == 1 ? 0.0 : g() % 6 ? (g() % 1000) / 700.0 : odd[g() % 8];
    PPCContext c[2] = {};
    static uint8_t m[2][8192];
    for (int k = 0; k < 2; ++k) {
      std::memset(m[k], run & 255, sizeof(m[k]));
      c[k].f1.f64 = 7, c[k].f3.f64 = 8, c[k].f4.f64 = 9, c[k].r1.u64 = 4096, c[k].in = in;
      Fast s;
      if (k) banjo::hot::n_plain::f_sub_82B6A678(c[k], m[k], s);
      else banjo::hot::n_82B6A678_lazy::f_sub_82B6A678(c[k], m[k], s);
      calls[k] += c[k].calls;
    }
    if (std::memcmp(m[0], m[1], sizeof(m[0])) || c[0].f1.u64 != c[1].f1.u64 || c[0].f3.u64 != c[1].f3.u64 || c[0].f4.u64 != c[1].f4.u64) ++bad;
  }
  std::printf("%ld runs differ, %ld of %ld calls made\n", bad, calls[0], calls[1]);
  return bad || calls[0] >= calls[1] ? 1 : 0;
}
'''
failures = 0


def check(what, ok):
    global failures
    if not ok:
        failures += 1
        print('FAIL: ' + what)


def tool(folder, text):
    path = os.path.join(folder, l.FILE)
    with open(path, 'w', encoding='utf-8', newline='\n') as f:
        f.write(text)
    said = subprocess.run([sys.executable, os.path.join(TOOLS, 'limiter_lazy_log10.py'), '--hot', folder], capture_output=True, text=True)
    return open(path, encoding='utf-8').read(), said.stdout, said.returncode


def main():
    d = tempfile.mkdtemp(prefix='limiter_')
    try:
        new, said, code = tool(d, COPY)
        check('the place is found: ' + said, new != COPY and '1 place' in said and 'WARNING' not in said and code == 0)
        check('one skip, two replays', new.count('lz.Skip(f27.f64);') == 1 and new.count(' LazyReplay(ctx, base, s, z_l_f1,') == 2)
        check('the replay stands in front of the write-back', re.search(r'goto loc_82B6A6EC;\n\tif \(lz\.Any\(\)\) .*\n\tctx\.f1 = l_f1;', new))
        check('nothing to say', l.left_alone(d) is None)
        again, said, _ = tool(d, new)
        check('a second run changes nothing', again == new and 'already done' in said)
        # The forms the steps before the last ones leave.
        early = (COPY.replace('REX_RQZ(r31)', 'r31.u32').replace('REX_COMPARE_FLOATS(cr6, f27.f64, f0.f64)', 'cr6.compare(f27.f64, f0.f64)')
                 .replace('__builtin_expect_with_probability(!cr6.gt, 1, 0.700)', '!cr6.gt').replace('REX_CTX_NAME', 'ctx'))
        check('the earlier forms', '1 place' in tool(d, early)[1])
        # What it does not know.
        for what, a, b in (('another call', 's, l_f1, l_f3, l_f4, l_f13, l_r1, l_r9, rex_card_run); if', 's); if'),
                           ('another compare', 'REX_COMPARE_FLOATS(cr6, f27.f64, f0.f64);', 'REX_COMPARE_FLOATS(cr6, f26.f64, f0.f64);'),
                           ('a statement between', '\tctx.fpscr.disableFlushMode();\n', '\tctx.fpscr.disableFlushMode();\n\tf0.f64 = l_f1.f64;\n'),
                           ('another way out', '\tl_f13.f64 = 1.0;\n', '\tl_f13.f64 = 1.0;\n\tif (cr6.eq) return;\n'),
                           ('no loop end', 'goto loc_82B6A6EC;', 'goto loc_82B6A6E0;')):
            check('the fixture has it: ' + what, a in COPY)
            text = COPY.replace(a, b)
            left, said, code = tool(d, text)
            check('left alone and said loudly: %s: %s' % (what, said), left == text and code == 0 and 'WARNING' in said and '0 places' in said)
            check('... and once more at the end: ' + what, 'WARNING' in (l.left_alone(d) or ''))
        os.remove(os.path.join(d, l.FILE))
        check('a game without the limiter', l.left_alone(d) is None)
        post = open(os.path.join(TOOLS, 'post_codegen.py'), encoding='utf-8').read()
        steps = re.findall(r"run\(tool\('(\w+)\.py'\)", post)
        steps.remove('register_table')  # (port 2630: it writes the list of the functions, no function)
        check('the last step that writes', steps.index('limiter_lazy_log10') == len(steps) - 2 and steps[-1] == 'check_inlined_args')
        check('post_codegen.py says it at the end', post.index('limiter_lazy_log10.left_alone(') > post.index("print('post_codegen: optimised codegen steps done')"))
        cxx = shutil.which('clang++') or shutil.which('g++')
        if not cxx:
            print('limiter_lazy_log10_test: no C++ compiler in PATH: the loops not run')
        else:
            open(os.path.join(d, 'lazy.h'), 'w', encoding='utf-8').write(new)
            run = RUN.replace('#include <bit>', '#include <array>\n#include <bit>', 1).replace(
                '#include "lazy.h"\n', '#define n_82B6A678 n_82B6A678_lazy\n#include "lazy.h"\n#undef n_82B6A678\n', 1)
            open(os.path.join(d, 't.cpp'), 'w', encoding='utf-8').write(run)
            exe = os.path.join(d, 't.exe')
            made = subprocess.run([cxx, '-std=c++23', '-O2', '-ffp-contract=off', '-w', '-o', exe, os.path.join(d, 't.cpp')], capture_output=True, text=True)
            check('it compiles: ' + made.stderr[:1500], made.returncode == 0)
            if made.returncode == 0:
                ran = subprocess.run([exe], capture_output=True, text=True)
                check('the same as with every call: ' + ran.stdout, ran.returncode == 0)
                print('limiter_lazy_log10_test: ' + ran.stdout.strip())
    finally:
        shutil.rmtree(d, ignore_errors=True)
    print('limiter_lazy_log10_test: %s' % ('OK' if not failures else '%d failures' % failures))
    return 1 if failures else 0


if __name__ == '__main__':
    sys.exit(main())
