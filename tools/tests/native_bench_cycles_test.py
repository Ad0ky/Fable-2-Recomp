#!/usr/bin/env python3
"""Port 2076 (tabletennis-nx, 2026-12-29): tools/native_bench/cycles.py without a game: its A64 interpreter on a few instructions, the function
table's place from the generated header, and a recording in the registers' old order (before port 1424) turned when it is read.
  python tools/tests/native_bench_cycles_test.py
"""
import bisect
import os
import re
import struct
import sys
import tempfile
import types
import unittest

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
SRC = open(ROOT + '/tools/native_bench/cycles.py', encoding='utf-8').read()
HEADER = '#define REX_IMAGE_BASE 0x82000000ull\n#define REX_IMAGE_SIZE 0x780000ull\n#define REX_CODE_BASE 0x820C0000ull\n#define REX_CODE_SIZE 0x4F07BCull\n'


def tool():
    """the module's text up to where it opens a program, with a bench that has none"""
    d = tempfile.mkdtemp(prefix='cycles_')
    open(d + '/pch.h', 'w').write(HEADER)
    nb = types.ModuleType('nb')
    nb.ROOT, nb.COPY_ELF, nb.A64, nb.CONFIG, nb.symbols = d, '', '', {'pch': 'pch.h', 'hooks': ''}, lambda elf: []
    keep, sys.modules['nb'] = sys.modules.get('nb'), nb
    try:
        m = types.ModuleType('cycles')
        text = SRC[:SRC.index("WITHOUT = sys.argv")]
        assert text.count('\nELF = Elf(nb.COPY_ELF)\n') == 1
        m.__file__ = ROOT + '/tools/native_bench/cycles.py'
        exec(compile(text.replace('\nELF = Elf(nb.COPY_ELF)\n', '\nELF = None\n'), 'cycles.py', 'exec'), m.__dict__)
    finally:
        if keep is None: del sys.modules['nb']
        else: sys.modules['nb'] = keep
    return m


C = tool()


class Interpreter(unittest.TestCase):
    def cpu(self):
        m = C.Mem()
        for a in (C.CTX, C.STACK + 0x80000): m.p[a >> 12] = bytearray(4096)
        return C.Cpu(m, {})

    def test_the_call_table_is_no_result(self):
        """two programs' function addresses differ, so the table the tool lays into the memory is left out where the results are compared"""
        loop = SRC[SRC.index("for i, p in a[0].m.p.items():"):]
        self.assertIn('if BASE + TABLE <= i << 12 < BASE + TABLE + 2 * TCODE: continue', loop[:loop.index('q = b[0].m.p.get(i)')])

    def test_place(self):
        self.assertEqual((C.TABLE, C.TCODE, C.CODE_BASE), (0x82780000, 0x4F07BC + 0x10000, 0x820C0000))
        self.assertEqual(C.HOOKS, set())

    def test_whole_numbers(self):
        c = self.cpu(); c.x[1] = C.CTX; c.x[2] = 0x11223344
        c.step(0x100, 'str\tw2, [x1, #24]')
        c.step(0x104, 'ldr\tw3, [x1, #24]')
        c.step(0x108, 'rev\tw4, w3')
        self.assertEqual(c.x[4], 0x44332211)
        c.step(0x10C, 'add\tx5, x3, w4, uxtw #1')
        self.assertEqual(c.x[5], 0x11223344 + 2 * 0x44332211)
        c.step(0x110, 'subs\tw6, w3, w3')
        self.assertEqual(c.step(0x114, 'b.eq\t200'), 0x200)
        self.assertEqual(c.step(0x114, 'b.ne\t200'), 0x118)
        self.assertEqual(c.step(0x118, 'cbz\tw6, 300'), 0x300)

    def test_a_cleared_memset(self):
        """pgr4-nx, 2026-12-29: the C library clears whole 64-byte lines with `dc zva` from 160 bytes on; priced as 32-byte stores, a native with a memset
        cost up to five times what it does (sub_8280F230: 214 % of its copy, 41 % right), and could be taken out for it"""
        C.where_of, C.READ_TP = lambda pc: 'memset', None          # (the program's symbols come later in the file)
        try:
            for value, size, zva in ((0, 5120, 79), (0, 160, 1), (0, 128, 0), (7, 5120, 0)):
                c = self.cpu(); buf = C.CTX + 0x100000
                for i in range(3): c.m.p[(buf >> 12) + i] = bytearray(b'\xAA' * 4096)
                c.x[0], c.x[1], c.x[2] = buf, value, size
                c.run(0x5000)
                self.assertEqual(sum('dc\tzva' in t for _, t in c.trace), zva, (value, size))
                self.assertEqual(c.m.r(buf + size - 1, 1), value)
                self.assertEqual(c.m.r(buf + size, 1), 0xAA)
                self.assertLess(len(c.trace), size // 16 + 40)
        finally: del C.where_of, C.READ_TP

    def test_forms_of_pgr4(self):
        """pgr4-nx, 2026-12-29: a table of neighbours written as a range, a number in bic / orr, narrowing with a limit, the high halves of a sum"""
        c = self.cpu(); num = lambda *w: sum(x << 32 * i for i, x in enumerate(w))
        c.v[31], c.v[0] = int.from_bytes(bytes(range(16)), 'little'), int.from_bytes(bytes(range(16, 32)), 'little'); c.v[2] = int.from_bytes(bytes([31, 0, 16, 32] * 4), 'little')
        c.step(0x100, 'tbl\tv3.16b, {v31.16b-v0.16b}, v2.16b')
        self.assertEqual(c.v[3].to_bytes(16, 'little'), bytes([31, 0, 16, 0] * 4))
        c.v[4] = num(0x80000001, 0xFFFFFFFF, 5, 0x80000000); c.step(0x104, 'bic\tv4.4s, #0x80, lsl #24')
        self.assertEqual(c.v[4], num(1, 0x7FFFFFFF, 5, 0))
        c.step(0x108, 'orr\tv4.4s, #0x2'); self.assertEqual(c.v[4], num(3, 0x7FFFFFFF, 7, 2))
        c.v[5] = 5 | (1 << 40) << 64; c.step(0x10C, 'uqxtn\tv6.2s, v5.2d'); self.assertEqual(c.v[6], num(5, 0xFFFFFFFF))
        c.step(0x110, 'uqxtn2\tv6.4s, v5.2d'); self.assertEqual(c.v[6], num(5, 0xFFFFFFFF, 5, 0xFFFFFFFF))
        c.v[7] = num(0xFFFFFFFE, 0x00012345, 0x80000000, 7); c.step(0x114, 'sqxtn\tv8.4h, v7.4s')
        self.assertEqual(c.v[8], 0xFFFE | 0x7FFF << 16 | 0x8000 << 32 | 7 << 48)
        c.step(0x118, 'sqxtun\tv8.4h, v7.4s'); self.assertEqual(c.v[8], 0 | 0xFFFF << 16 | 0 << 32 | 7 << 48)
        c.v[9], c.v[10] = num(0x0001FFFF, 0xFFFF0000, 0, 0x12340000), num(1, 0x00010000, 0xFFFF, 0x1111FFFF); c.step(0x11C, 'addhn\tv11.4h, v9.4s, v10.4s')
        self.assertEqual(c.v[11], 2 | 0 << 16 | 0 << 32 | 0x2345 << 48)
        c.v[12] = num(1, 0xFFFFFFFE); c.step(0x120, 'neg\tv13.2s, v12.2s'); self.assertEqual(c.v[13], num(0xFFFFFFFF, 2))

    def test_forms_of_two_programs(self):
        """port 2125: what native_bench_simd_test.py has no reference for: carries, exclusive loads and stores, lanes in memory, halves away from zero"""
        c = self.cpu(); c.x[1], c.x[2], c.x[3] = C.CTX, 0xFFFFFFFFFFFFFFFF, 1
        c.step(0x100, 'adds\tx4, x2, x3'); c.step(0x104, 'adc\tx5, x3, x3'); self.assertEqual((c.x[4], c.x[5]), (0, 3))
        c.step(0x108, 'subs\tx4, xzr, x3'); c.step(0x10C, 'sbc\tx5, x3, xzr'); self.assertEqual(c.x[5], 0)
        c.step(0x110, 'ngc\tx6, x3'); self.assertEqual(c.x[6], 0xFFFFFFFFFFFFFFFE)
        c.step(0x114, 'mneg\tw7, w3, w3'); self.assertEqual(c.x[7], 0xFFFFFFFF)
        c.step(0x118, 'smnegl\tx8, w2, w3'); self.assertEqual(c.x[8], 1)
        c.step(0x11C, 'stp\tx2, x3, [x1]'); c.step(0x120, 'ldxp\tx9, x10, [x1]'); self.assertEqual((c.x[9], c.x[10]), (c.x[2], 1))
        c.step(0x124, 'stlxp\tw11, x3, x2, [x1]'); c.step(0x128, 'ldaxrb\tw12, [x1]'); c.step(0x12C, 'ldr\tx13, [x1, #8]'); self.assertEqual((c.x[11], c.x[12], c.x[13]), (0, 1, c.x[2]))
        c.step(0x130, 'stxrh\tw14, w2, [x1]'); c.step(0x134, 'ldr\tx15, [x1]'); self.assertEqual((c.x[14], c.x[15]), (0, 0xFFFF))
        c.v[31], c.v[0] = 0x44444444_33333333_22222222_11111111, 0x88888888_77777777_66666666_55555555; c.x[16] = C.CTX + 64
        c.step(0x138, 'st2\t{v31.s-v0.s}[2], [x16], #8'); self.assertEqual(c.x[16], C.CTX + 72); self.assertEqual(c.m.r(C.CTX + 64, 8), 0x77777777_33333333)
        c.v[4] = c.v[5] = 0; c.x[16] = C.CTX + 64; c.step(0x13C, 'ld2\t{v4.s-v5.s}[1], [x16]'); self.assertEqual((c.v[4], c.v[5]), (0x33333333 << 32, 0x77777777 << 32))
        c.step(0x140, 'ld2r\t{v6.4s-v7.4s}, [x16]'); self.assertEqual((c.v[6], c.v[7]), (0x33333333 * 0x1_00000001_00000001_00000001, 0x77777777 * 0x1_00000001_00000001_00000001))
        half = lambda x: struct.unpack('<I', struct.pack('<f', x))[0]
        c.v[1] = half(2.5); c.step(0x144, 'frinta\ts2, s1'); c.step(0x148, 'frintn\ts3, s1'); c.step(0x14C, 'fcvtas\tw17, s1'); self.assertEqual((c.v[2], c.v[3], c.x[17]), (half(3.0), half(2.0), 3))
        c.v[1] = half(-2.5); c.step(0x150, 'fcvtas\tw17, s1'); self.assertEqual(c.x[17], 0xFFFFFFFD)
        c.v[1] = half(-1.0); c.step(0x154, 'fsqrt\ts2, s1'); self.assertGreater(c.v[2] & 0x7FFFFFFF, 0x7F800000)
        c.v[1] = 0x80000000; c.step(0x158, 'fsqrt\ts2, s1'); self.assertEqual(c.v[2], 0x80000000)
        with self.assertRaises(Exception): c.step(0x15C, 'usdot\tv0.4s, v1.16b, v2.16b')

    def test_vectors(self):
        c = self.cpu(); c.x[9] = 0x0123456789ABCDEF
        c.v[28] = 5
        c.step(0, 'fmov\tv28.d[1], x9')
        self.assertEqual(c.v[28], (0x0123456789ABCDEF << 64) | 5)
        c.step(4, 'fmov\tx10, v28.d[1]')
        self.assertEqual(c.x[10], 0x0123456789ABCDEF)
        f = lambda *x: int.from_bytes(struct.pack('<4f', *x), 'little')
        c.v[0], c.v[1], c.v[2] = f(1, 2, 3, 4), f(10, 20, 30, 40), f(1, 1, 1, 1)
        c.step(8, 'fmla\tv2.4s, v0.4s, v1.4s')
        self.assertEqual(c.v[2], f(11, 41, 91, 161))


class Recording(unittest.TestCase):
    def write(self, order, words):
        body = struct.pack('<33Q', *words) + bytes(4096 - 264)
        f = tempfile.NamedTemporaryFile(suffix='.bin', delete=False)
        f.write(struct.pack('<4I', 0x31435454, 4096, 1, order) + body + body + struct.pack('<2I', 0x82000, 0) + b'\1' * 4096 + b'\2' * 4096); f.close()
        self.addCleanup(os.remove, f.name)
        return f.name

    def test_orders(self):
        # now: r0 lr r1 r3 r4 .. r31 r2; before port 1424: r3 r0 r1 r2 r4 .. r31 lr
        rest = list(range(104, 132))
        now, pages = C.load(self.write(1, [100, 999, 101, 103, *rest, 102]))
        old, _ = C.load(self.write(0, [103, 100, 101, 102, *rest, 999]))
        self.assertEqual(now[:264], old[:264])
        self.assertEqual(pages[0x82000][:1], b'\1')  # the page as it was before the call

    def test_recorder_says_the_order(self):
        h = open(ROOT + '/tools/native_bench/game/tabletennis_capture.h', encoding='utf-8').read()
        self.assertEqual(int(re.search(r'kOrder = (\d+);', h)[1]), 1)
        self.assertIn('uint32_t(g.pages.size()), kOrder}', h)

    def test_a_helper_that_returns_a_vector(self):
        # pgr4-nx, 2026-12-29: `float __vector(4) banjo::hand::..` was cut at its first bracket, so the helper counted as a stand-in: the reverb's native was not run whole
        part = {'plain': C.plain, 'bisect': bisect, 'NATIVE': C.NATIVE}
        exec(SRC[SRC.index('def where_of(pc):'):SRC.index('def by_function(')], part)      # (it stands behind the part tool() loads)
        for name, run in {'float __vector(4) banjo::hand::rv::Load<1023u>(unsigned char const*, unsigned int)': True, 'unsigned int banjo::hand::rv::Next(unsigned int)': True,
                          'bool banjo::hand::n_82000000::Native<banjo::hot::Fast>(PPCContext&)': True, 'banjo::renut_gpu::KickOff(float __vector(4))': False,
                          'std::pair<unsigned int, float> banjo::hand::rv::Two(PPCContext&)': True, 'float __vector(4) const& tt::native::Row(int)': True, 'banjo::hot::Card(unsigned int)': True,
                          'void renut::Each<int, banjo::hand::rv::Line>(int)': False, 'banjo::hand::Init()': False, 'void banjo::hand::tt::Wire()': False, 'void banjo::hand::tt::Call_1()': True, 'sub_82000000': True, 'memcpy': False}.items():
            part['symbols'] = lambda: [(0x1000, 0x40, name)]
            self.assertEqual(bool(C.FOLLOW.match(part['where_of'](0x1010))), run, name)


if __name__ == '__main__':
    unittest.main()
