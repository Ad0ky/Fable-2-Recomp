#!/usr/bin/env python3
"""codegen_batch9_picked_loads_test.py: idea 1194 (i1194d_short_arm_picked) and its fellows of batch9/rn.py take a load into a pick: the address they write
is a number, whatever way the text named the stack pointer (port 2135, from sasrt-nx: `REX_R1(l_r1.u32) - 424` is none on the Switch).

    python tools/tests/codegen_batch9_picked_loads_test.py            (a few seconds; the last part needs clang++ or g++)
"""
import importlib.util, os, re, shutil, subprocess, sys, tempfile, unittest

HERE = os.path.dirname(os.path.abspath(__file__))
TOOLS = os.environ.get('RENUT_TOOLS') or os.path.dirname(HERE)
RULES = os.environ.get('RENUT_B9_RULES') or os.path.join(TOOLS, 'batch9')
sys.dont_write_bytecode = True
sys.path[:0] = [TOOLS, RULES]
import codegen_batch8 as b8  # noqa: E402

spec = importlib.util.spec_from_file_location('rn', os.path.join(RULES, 'rn.py'))
rn = importlib.util.module_from_spec(spec)
rn.IDEAS, rn.HOT, rn.EVERY = {}, lambda root: [], lambda root: []
spec.loader.exec_module(rn)

CLANG = next((c for c in ('C:/devkitPro/msys2/clang64/bin/clang++.exe', shutil.which('clang++'), shutil.which('g++')) if c and os.path.isfile(c)), None)
FORMS = [(w, d) for w in ('REX_R1(l_r1.u32)', 'REX_R1P(l_r1.u32)', 'l_r1.u32', 'l_r31.u32') for d in (-424, -8, 0, 96, 5000)]
WRAPPER = next(l for l in b8._I310_NEW.split('\n') if l.startswith('struct RexR1U32')) + '\n'
MACROS = '#define REX_R1(x) (RexR1U32{(uint32_t)(x)})\n#define REX_R1P(x) (RexR1U32{(uint32_t)(x)})\n'


def address(form, d, env=None):
    e = rn.Emit('pk_', 'l_r1', {}, [])
    h = rn.WLOAD.fullmatch('REX_LOAD_D_U32(%s, %d)' % (form, d))
    e.load(h, env or {}, None)
    return re.fullmatch(r'const uint32_t \w+ = (.*);', e.out[-1]).group(1)


class TestPickedLoads(unittest.TestCase):
    def test_the_address_is_a_number(self):
        for form, d in FORMS:
            reg = re.search(r'l_r\d+\.u32', form).group(0)
            self.assertEqual(address(form, d), reg + ('' if not d else ' %s %d' % ('-+'[d > 0], abs(d))))

    @unittest.skipUnless(CLANG, 'no compiler')
    def test_it_compiles_with_the_switch_s_wrapper(self):
        def built(exprs, checks=''):
            with tempfile.TemporaryDirectory() as t:
                p = os.path.join(t, 'a.cpp'); x = os.path.join(t, 'a.exe')
                with open(p, 'w', encoding='utf-8') as f:
                    f.write('#include <cstdint>\nusing u32 = uint32_t;\n' + WRAPPER + MACROS + 'struct R { u32 u32_; };\n#define u32 u32_\nR l_r1{0x70001000}, l_r31{0x82001000};\n#undef u32\n'
                            'int main() {\n  int bad = 0;\n' + ''.join('  { const uint32_t v = %s; bad += v != (uint32_t)(%s); }\n' % (e.replace('.u32', '.u32_'), w) for e, w in exprs) + '  return bad;\n}\n')
                r = subprocess.run([CLANG, '-std=c++23', '-O1', '-static', p, '-o', x], capture_output=True, text=True)
                return r.returncode == 0 and subprocess.run([x]).returncode == 0
        value = lambda form, d: '0x%Xu + %d' % (0x82001000 if 'r31' in form else 0x70001000, d)
        self.assertTrue(built([(address(f, d), value(f, d)) for f, d in FORMS]))
        self.assertFalse(built([('REX_R1(l_r1.u32) - 424', value('l_r1', -424))]))   # the text before port 2135

    def test_a_whole_arm(self):
        body = ('template <class S> static inline void f_sub_82000000(PPCContext& __restrict ctx, uint8_t* base, [[maybe_unused]] S& s) {\n\tcr6.compare<int32_t>(l_r11.s32, 0, xer);\n'
                '\tif (cr6.eq) goto loc_82000010;\n\tl_r10.u64 = REX_LOAD_D_U32(REX_R1(l_r1.u32), -424);\nloc_82000010:\n\tctx.r3.u64 = l_r10.u64;\n\tctx.r4.u64 = l_r11.u64;\n\treturn;\n}\n')
        L = body.split('\n')
        taken = sum(rn.picked_skips(L, a, b, nm, par, (1, 1), known=True) for a, b, nm, par in rn.bodies(L))
        t = '\n'.join(L)
        self.assertEqual(taken, 1, t)
        self.assertIn('REX_PICK', t)
        self.assertIn('l_r1.u32 - 424', t)
        self.assertNotRegex(t, r'REX_R1P?\([^()]*\)\s*[-+]')


if __name__ == '__main__':
    unittest.main()
