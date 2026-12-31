#!/usr/bin/env python3
"""Ports 2337 to 2339 (Sonic Unleashed's deko3d port, 2026-12-30): the faster forms of CMAA2's and SMAA's shaders write the bits of the forms before them.

Both forms are compiled by the PC tool of uam, and the code that it makes for the Switch is run over whole pictures (tools/nvir_equiv.py's Maxwell arithmetic, with
textures that are pictures, a group's shared memory and its barrier). Then the same with faults put in, which must be seen.
  - 2337: cmaa2_edges_gathered_cs against cmaa2_edges_shared_cs: every word of the picture of edges and of the buffer (here a gather gives the texels themselves, as
    a PC's GPU does for 8-bit and 16-bit float pictures; for 10-bit ones it does not, and render/cmaa2.cpp does not take this form there);
  - 2338: smaa_weights_both_ps, smaa_weights_high_both_ps against smaa_weights_ps, smaa_weights_high_ps: the weights;
  - 2339: smaa_edge_short_ps against smaa_edge_quad_rows_ps: the edges, the copy and the mask.
The pictures: 8-bit, 10-bit and 16-bit float ones (negative values, infinities, NaN), sizes that are no multiple of a group, a block or a quad, and up to 4096. Every point
read and every gather must lie at least a quarter of a texel from where it would take another texel: nearer, a GPU's rounding would decide.

    python tools/tests/aa_fast_forms_test.py [BASE] [--count]    BASE: a tree with the built tools (default: this one); --count: instructions that run
"""
import os
import re
import subprocess
import sys
import tempfile

import numpy as np

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
sys.path.insert(0, os.path.join(ROOT, 'tools'))
import deko3d_host_shader as hs  # noqa: E402
import nvir_equiv as ne  # noqa: E402

ARGS = [a for a in sys.argv[1:] if not a.startswith('--')]
BASE = os.path.abspath(ARGS[0]) if ARGS else ROOT
EXE = '.exe' if os.name == 'nt' else ''
UAM, CROSS = (os.path.join(BASE, 'out', 'deko3d_tools', d, n + EXE) for d, n in (('uam-build', 'uam'), ('spirv-cross-build', 'spirv-cross')))
DXC = os.path.join(BASE, 'app', 'thirdparty', 'reblue-XenosRecomp', 'thirdparty', 'dxc-bin', 'bin', 'x64', 'dxc.exe')
HOST = os.path.join(ROOT, 'app', 'src', 'renut_engine', 'gpu', 'shaders', 'host')
SMAA = os.path.join(ROOT, 'app', 'thirdparty', 'smaa')
bad = []


def check(ok, what):
    if not ok:
        bad.append(what)
        print('FAIL:', what)


# ---- The shaders as the build makes them ----
def source(stem):
    p = os.path.join(HOST, stem + '.deko3d.glsl')
    return open(p if os.path.isfile(p) else os.path.join(HOST, stem + '.hlsl'), encoding='utf-8').read().replace('\r\n', '\n')


def program(stem, text=None):
    text = source(stem) if text is None else text
    kind = stem[-2:]
    if text.startswith('#version'):
        glsl = hs.with_includes(text, HOST)
    else:
        with tempfile.TemporaryDirectory() as t:
            src, spv, out = (os.path.join(t, n) for n in ('a.hlsl', 'a.spv', 'a.glsl'))
            open(src, 'w', encoding='utf-8', newline='\n').write(text)
            for cmd in ([DXC, '-T', kind + '_6_0', '-E', 'main', '-HV', '2021', '-all-resources-bound', '-Wno-ignored-attributes', '-spirv', '-fvk-use-dx-layout', '-DBANJO_DEKO3D', '-I', HOST, src, '-Fo', spv],
                        [CROSS, spv, '--version', '460', '--vulkan-semantics', '--relax-nan-checks', '--output', out]):
                r = subprocess.run(cmd, capture_output=True, text=True)
                if r.returncode:
                    raise RuntimeError(stem + ': ' + (r.stdout + r.stderr)[-800:])
            glsl, _ = hs.deko3d_glsl.convert(open(out, encoding='utf-8').read(), hs.STAGES[kind][0], hs.deko3d_glsl.DEFAULT_UBO_MAP)
        glsl = hs.bind_push_textures(glsl, stem)
    return ne.prepare(ne.ir_of(hs.small_text(glsl), hs.STAGES[kind][0], uam=UAM))


# ---- The code over a picture ----
class Texture:
    def __init__(self, texels, linear=False):
        self.texels, self.linear = np.asarray(texels, np.float32), linear
        self.h, self.w = self.texels.shape[:2]

    def at(self, x, y):
        return self.texels[np.clip(y, 0, self.h - 1), np.clip(x, 0, self.w - 1)]


class Lanes(ne.Inputs):
    def __init__(self, lanes, consts, values):
        self.lanes, self.consts, self.values = lanes, consts, values

    def word(self, space, addr, kind='const'):
        if space == 'a':
            space = 'a%x' % int(addr[0])
        if space in self.values:
            return self.values[space]
        a = int(np.asarray(addr).flat[0])
        if (space, a) not in self.consts:
            raise RuntimeError('a word that no one gave: %s[%#x]' % (space, a))
        return np.full(self.lanes, self.consts[space, a], np.uint32)


class PictureRun(ne.Run):
    rounds = 24  # (the high preset's searches: 16)
    GROUP = 32   # lanes that run together: a compute group, or 8 x 4 pixels

    def __init__(self, prog, inputs, textures, shared=0):
        super().__init__(prog, inputs)
        self.textures, self.nearest = textures, 1.0
        self.memory = np.full((self.n // self.GROUP, shared), 0x7FC0BEEF, np.uint32)  # (what no thread wrote is a NaN)
        self.pending = self.memory.copy()
        self.buffer, self.image = {}, {}
        self.ran = np.zeros(self.n // self.GROUP, np.int64)  # instructions, of each group
        self.read_ = self.ran.copy()                         # of them, of the texture unit
        self.costs = {b: (sum(i.op not in ('phi', 'join', 'nop') for i in v['ins']), sum(i.tex is not None for i in v['ins'])) for b, v in prog['bbs'].items()}

    def barrier(self):
        self.memory = self.pending.copy()

    def exec_bb(self, b, mask, via):
        some = mask.reshape(-1, self.GROUP).any(axis=1)
        self.ran += some * self.costs[b][0]
        self.read_ += some * self.costs[b][1]
        return super().exec_bb(b, mask, via)

    def near(self, f, m):  # how far the lanes' places are from the next texel
        f = np.minimum(f, 1.0 - f)[m]
        if f.size:
            self.nearest = min(self.nearest, float(f.min()))

    def fetch(self, ins, m):
        t = self.textures[int(ins.tex[1][2:])]
        c = [self.read(s, as_float=False) for s in ins.srcs]
        x, y = (ne.f32(v).astype(np.float64) * n for v, n in zip(c, (t.w, t.h)))
        dx = dy = np.zeros(self.n, np.int64)
        if len(c) > 2:  # texels: four bits each, with a sign
            dx, dy = ((((c[2] >> np.uint32(k)) & np.uint32(15)).astype(np.int64) ^ 8) - 8 for k in (0, 4))
        if ins.op == 'texgather':
            x, y = x - 0.5, y - 0.5
            i, j = np.floor(x), np.floor(y)
            self.near(x - i, m), self.near(y - j, m)
            i, j, k = i.astype(np.int64) + dx, j.astype(np.int64) + dy, 'rgba'.index(ins.tex[3])
            return [t.at(i + p, j + q)[:, k] for p, q in ((0, 1), (1, 1), (1, 0), (0, 0))]
        if ins.op != 'tex':
            raise RuntimeError('a fetch of another kind: ' + ins.text)
        if not t.linear:
            i, j = np.floor(x), np.floor(y)
            self.near(x - i, m), self.near(y - j, m)
            v = t.at(i.astype(np.int64) + dx, j.astype(np.int64) + dy)
        else:  # (eight bits of a weight)
            x, y = (np.floor((v - 0.5) * 256.0 + 0.5) / 256.0 for v in (x, y))
            i, j = np.floor(x), np.floor(y)
            a, b = (x - i)[:, None], (y - j)[:, None]
            i, j = i.astype(np.int64) + dx, j.astype(np.int64) + dy
            v = ((t.at(i, j) * (1 - a) + t.at(i + 1, j) * a) * (1 - b) + (t.at(i, j + 1) * (1 - a) + t.at(i + 1, j + 1) * a) * b).astype(np.float32)
        mask = next(x for x in ins.tex if re.fullmatch('[r_][g_][b_][a_]', x))
        return [v[:, k] for k in range(4) if mask[k] != '_']

    def place(self, s):
        k = re.match(r'([gs])\[(?:(%r\d+d?)\+)?(0x[0-9a-fA-F]+|\d+)\]$', s[0])
        at = np.full(self.n, int(k.group(3), 0), np.uint32)
        return k.group(1), at + self.read((k.group(2), ()), as_float=False) if k.group(2) else at

    def exec_alu(self, ins, m):
        if ins.tex is not None:
            for d, v in zip(ins.dsts, self.fetch(ins, m), strict=True):
                self.write(d, ne.bits_of(v), m)
        elif ins.op == 'sustp':
            x, y, v = (self.read(s, as_float=False)[m] for s in ((ins.dsts[0], ()), ins.srcs[0], ins.srcs[1]))
            self.image.update(zip(zip(x.tolist(), y.tolist()), v.tolist()))
        elif ins.op == 'st':
            (space, at), v = self.place(ins.srcs[0]), self.read(ins.srcs[1], as_float=False)
            if space == 'g':
                self.buffer.update(zip(at[m].tolist(), v[m].tolist()))
                return
            group = (np.arange(self.n) // self.GROUP)[m]
            if (at[m] % 4).any() or (at[m] // 4 >= self.memory.shape[1]).any():
                raise RuntimeError('a store behind the shared memory')
            self.pending[group, at[m] // 4] = v[m]
        elif ins.op == 'ld' and ins.srcs[0][0].startswith('s['):
            _, at = self.place(ins.srcs[0])
            if (at[m] % 4).any() or (at[m] // 4 >= self.memory.shape[1]).any():
                raise RuntimeError('a load behind the shared memory')
            self.write(ins.dsts[0], self.memory[np.arange(self.n) // self.GROUP, np.minimum(at // 4, self.memory.shape[1] - 1)], m)
        else:
            super().exec_alu(ins, m)


# ---- The pictures ----
def formats(c, kind, r):
    c = np.clip(c, 0, 1)
    if kind == 'rgba8':
        return (np.rint(c * 255) / np.float32(255)).astype(np.float32)
    if kind == 'rgb10':
        n = np.array([1023, 1023, 1023, 3], np.float32)
        return (np.rint(c * n) / n).astype(np.float32)
    v = (c * 1.5 - 0.1).astype(np.float16)
    odd = np.array([np.nan, np.inf, -np.inf, -0.0, 65504, -65504, 6e-8, -4.0], np.float16)
    at = r.random(v.shape) < 0.01
    v[at] = odd[r.integers(0, len(odd), at.sum())]
    return v.astype(np.float32)


def picture(w, h, kind, seed, what='mixed'):
    r = np.random.default_rng(seed)
    y, x = np.mgrid[0:h, 0:w].astype(np.float32)
    c = np.zeros((h, w, 4), np.float32) + r.random(4).astype(np.float32) * 0.5
    c += (x * 0.0007 + y * 0.0004)[..., None] * r.random(4).astype(np.float32)
    if what == 'noise':
        c = r.random((h, w, 4)).astype(np.float32)
    elif what == 'mixed':
        for _ in range(14):  # sides of areas, and thin lines, in all slopes and of every length
            slope, stands, thick = (r.random() - 0.5) * (0.2 if r.random() < 0.5 else 3), r.random() < 0.5, 1e9 if r.random() < 0.4 else 1 + r.random() * 5
            d = x - r.random() * w - slope * (y - r.random() * h) if stands else y - r.random() * h - slope * (x - r.random() * w)
            c[(d > 0) & (d < thick)] = r.random(4)
        some = r.random((h, w)) < 0.02
        c[some] = r.random((int(some.sum()), 4))
        band = (y // 8) % 5 == 1  # letters
        c[band & (r.random((h, w)) < 0.4)] = 0.9
    c[..., 3] = r.random((h, w))
    return formats(c, kind, r)


bits = lambda *v: [int(x) for x in np.array(v, np.float32).view(np.uint32)]
same = lambda a, b: np.array_equal(a, b)


# ---- 2337 ----
def cmaa2_words(w, h, room):  # (render/cmaa2_rules.h, ConstantsOf; cmaa2_test.py runs that itself)
    across, down = (w + 3) // 4, (h + 3) // 4
    cells = (across + 1) * (down + 1)
    ew, eh = (room[0] + 3) // 4 + 2, (room[1] + 3) // 4 + 2
    x, y = w & 3, h & 3
    words = bits(4 / np.float32(w), 4 / np.float32(h), 1 / np.float32(w), 1 / np.float32(h), 1 / np.float32(ew), 1 / np.float32(eh), 0.07, 0.10, across if x else 1e9, down if y else 1e9, 0, 0)
    words += [cells * 4, cells * 2, cells * 12, cells * 16]
    words += [0xFFFF | 0x11110000 * ((1 << x) - 1) if x else 0xFFFFFFFF, 0xFFFF0000 | ((1 << 4 * y) - 1) if y else 0xFFFFFFFF, across + 1, down + 1]
    return {('c1', 4 * i): v for i, v in enumerate(words)} | {('c17', 0x140): 0x100000}, across + 2, down + 2, ew, eh


def edges_of(prog, texels, shared, room=None):
    h, w = texels.shape[:2]
    consts, across, down, ew, eh = cmaa2_words(w, h, room or (w, h))
    gx, gy = (across + 7) // 8, (down + 3) // 4
    n = gx * gy * 32
    i, group = np.arange(n) % 32, np.arange(n) // 32
    local = (i % 8 | (i // 8) << 16).astype(np.uint32)
    run = PictureRun(prog, Lanes(n, consts, {'sv[CTAID:0]': local, 'sv[NTID:0]': (group % gx).astype(np.uint32), 'sv[NTID:1]': (group // gx).astype(np.uint32)}), {40: Texture(texels)}, shared)
    run.run()
    out = np.full((eh, ew), 0xDEADBEEF, np.uint32)
    for (x, y), v in run.image.items():
        if x < ew and y < eh:
            out[y, x] = v
    return out, run


def shared_words(text):
    wide = int(re.search(r'^#define ACROSS_GROUP (\d+)$', text, re.M)[1])
    return int(re.search(r'^shared float bright\[(\d+) \* ACROSS_GROUP\];', text, re.M)[1]) * wide


# ---- SMAA: the pixels by tiles of 8 x 4, in them by quads; those beside the picture too, whose neighbours' steps read them ----
def pixels(w, h):
    tw, th = (w + 7) // 8, (h + 3) // 4
    i = np.arange(tw * th * 32)
    tile, q, k = i // 32, i % 32 // 4, i % 4
    return tile % tw * 8 + q % 4 * 2 + k % 2, tile // tw * 4 + q // 4 * 2 + k // 2


def smaa_run(prog, w, h, textures, push, jitter, only=None):
    x, y = pixels(w, h)
    if only is not None:  # (whole tiles, for the counts; the pixels that the mask lets through, in tiles of their own, where no lane looks at its neighbour)
        at = np.nonzero((x < w) & (y < h) & only[np.minimum(y, h - 1), np.minimum(x, w - 1)])[0]
        at = np.concatenate([at, at[:1].repeat(-len(at) % 32)])
        x, y = x[at], y[at]
    values = {'a70': x + 0.5, 'a74': y + 0.5, 'a7c': np.ones(len(x)), 'a80': (x + 0.5) / w, 'a84': (y + 0.5) / h}
    values = {k: ne.bits_of(v) for k, v in values.items()}
    r = np.random.default_rng(jitter)
    for k in ('a80', 'a84'):  # (an interpolated number is a few of its last steps off)
        values[k] = (values[k].astype(np.int64) + r.integers(-2, 3, len(x))).astype(np.uint32)
    run = PictureRun(prog, Lanes(len(x), {('c6', 4 * i): v for i, v in enumerate(push)}, values), {420 + i: t for i, t in enumerate(textures)})
    alive, out = run.run()
    inside = (x < w) & (y < h)
    if not alive[inside].all():
        raise RuntimeError('a loop without end')
    order = np.argsort((y * w + x)[inside], kind='stable')
    return {k: v[inside][order] for k, v in out.items()}, run


def smaa_edges(prog, texels, threshold, short, jitter=1):
    h, w = texels.shape[:2]
    twice = 2 if short else 1
    out, run = smaa_run(prog, w, h, [Texture(texels)], bits(1 / np.float32(w), 1 / np.float32(h), w * twice, h * twice) + [5, 6] + bits(threshold, 0), jitter)
    return np.stack([out['$r%d' % k] for k in (0, 1, 4, 5, 6, 7, 9)], 1), run


SEARCH = np.array([int(v, 16) for v in re.findall(r'0x([0-9a-fA-F]{2})\b', open(os.path.join(SMAA, 'SearchTex.h'), encoding='utf-8').read().split('searchTexBytes')[1])], np.float32).reshape(16, 64, 1) / 255
AREA = np.random.default_rng(7).random((560, 160, 4)).astype(np.float32)  # (noise: every place in it has a value of its own)


def smaa_weights(prog, edges, jitter=1, whole=False):
    h, w = edges.shape[:2]
    out, run = smaa_run(prog, w, h, [Texture(edges, True), Texture(AREA, True), Texture(np.repeat(SEARCH, 4, 2), True)], bits(1 / np.float32(w), 1 / np.float32(h), w, h) + [5, 4, 0, 0], jitter,
                        None if whole else (edges[..., :2] != 0).any(2))
    return np.stack([out['$r%d' % k] for k in range(4)], 1), run


def edge_picture(w, h, seed):  # long lines, short ones, corners, noise, and all of it up to the border
    r = np.random.default_rng(seed)
    e = np.zeros((h, w, 4), np.float32)
    e[..., 3] = 1
    for _ in range(w * h // 150):
        x, y, n, k = int(r.integers(0, w)), int(r.integers(0, h)), int(r.integers(1, 70)), int(r.integers(0, 2))
        if k:
            e[y, x:x + n, 1] = 1
        else:
            e[y:y + n, x, 0] = 1
    some = r.random((h, w)) < 0.02
    e[some, :2] = r.integers(0, 2, (int(some.sum()), 2))
    e[h // 3, :, 1] = e[:, w // 3, 0] = 1  # from border to border
    return e


def wiring():  # (2337's: cmaa2_test.py)
    gpu = lambda *p: open(os.path.join(ROOT, 'app', 'src', 'renut_engine', 'gpu', *p), encoding='utf-8').read().replace('\r\n', '\n')
    cpp, cmake, tuning = gpu('render', 'smaa.cpp'), gpu('gpu.cmake'), gpu('banjo_renut_tuning.cpp')
    bound = re.search(r'set\(RENUT_DEKO3D_BOUND_HOST_SHADERS([^)]*)\)', cmake)[1].split()
    for stem in ('smaa_weights_both_ps', 'smaa_weights_high_both_ps', 'smaa_edge_short_ps'):
        check(stem in bound and 'renut_host_shader(${TARGET} %s ps_6_0' % stem in cmake, stem + ': built, its textures bound')
        check('RENUT_HOST_SHADER(%s)' % stem in cpp and all('#include "host_shaders/%s.%s.h"' % (stem, k) in cpp for k in ('spirv', 'deko3d', 'dxil')), stem + ': used')
    for key, number, on in (('renut_smaa_both_ends', 2338, 'true'), ('renut_smaa_edges_short', 2339, 'false')):  # (2339: no gain on the Switch)
        check('REXCVAR_DEFINE_BOOL(%s, %s,' % (key, on) in cpp and 'REXCVAR_GET(%s) && banjo::renut_gpu::g_ab_off_plain != %d)' % (key, number) in cpp and 'case %d: return "SMAA' % number in tuning, key + ', its A/B')
    check('m.edge_rows = !verify && m.edge_ps;' in cpp and re.search(r'if \(m\.edge_rows && REXCVAR_GET\(renut_smaa_edges_short\)', cpp), 'the short edges only for the three-sample pass (uam patch 17)')
    check(re.search(r'UtilityPush edge_push = edge;.*?edge_push\.translate\[0\] \*= 2\.0f, edge_push\.translate\[1\] \*= 2\.0f;.*?edge_pipeline, edge_push, 1,', cpp, re.S) and 'UtilityPush check_edge = edge;' in cpp,
          'twice the size for the short pass, and for it alone')
    check('m.check_weights_pipeline[i] = MakePipeline(s, m.weights_ps[i].get()' in cpp, "banjo_renut_diag_smaa_compare_s compares with SMAA's own weights")
    check(cpp.count('Deko3DPipelineValid(f.pipeline.get())') == 1, 'a pipeline whose shaders did not load: the pass before it')


def main():
    wiring()
    for tool in (UAM, CROSS, DXC):
        if not os.path.isfile(tool):
            print('aa_fast_forms_test: %s; the shaders skipped (no %s)' % ('%d WRONG' % len(bad) if bad else 'ok', os.path.basename(tool)))
            return bool(bad)
    count = '--count' in sys.argv
    FAULT = 0.25  # (of a texel)

    # ---- 2337 ----
    old, new = source('cmaa2_edges_shared_cs'), source('cmaa2_edges_gathered_cs')
    before, after = program('cmaa2_edges_shared_cs'), program('cmaa2_edges_gathered_cs')
    sizes = [(16, 16, None), (17, 19, None), (30, 21, (64, 64)), (64, 48, None), (99, 70, None), (322, 181, (400, 225)), (4096, 18, None), (18, 4096, None), (4093, 35, (4096, 64))]
    words = 0
    for n, (w, h, room) in enumerate(sizes):
        for kind in ('rgba8', 'rgba16f'):
            for what in ('mixed', 'noise')[:2 if w * h < 100000 else 1]:
                p = picture(w, h, kind, n * 10 + len(kind), what)
                (a, ra), (b, rb) = edges_of(before, p, shared_words(old), room), edges_of(after, p, shared_words(new), room)
                words += a.size
                check(same(a, b) and ra.buffer == rb.buffer and len(ra.buffer) == 9, 'CMAA2 %dx%d %s %s: %d words differ' % (w, h, kind, what, (a != b).sum()))
                check(min(ra.nearest, rb.nearest) > FAULT, 'CMAA2 %dx%d: a place %.3f of a texel from the next' % (w, h, min(ra.nearest, rb.nearest)))
    print('2337: %d words of edges the same' % words)
    small = [picture(99, 70, k, 5, t) for k in ('rgba8', 'rgba16f') for t in ('mixed', 'noise')]
    want = [edges_of(before, p, shared_words(old))[0] for p in small]
    faults = [('bright[to] = c.w', 'bright[to] = c.x'), ('* 241 >> 12', '* 240 >> 12'), ('ivec2(32, 16) - 4)', 'ivec2(32, 16) - 3)'), ('y)) * 2.0) *', 'y)) * 2.0 + 0.5) *'),
              ('barrier();\n', '\n'), ('r4 = q4;', ''), ('g1 = h1;', ''), ('NONE(w4, p4, p5', 'NONE(w4, p4, p4'), ('BELOW(256.0)\n', 'BELOW(255.0)\n'), ('c = g * 0.587 + r * 0.299', 'c = r * 0.587 + g * 0.299'),
              ('step <= max', 'step < max'), ('n5 = bright[from + at * ACROSS_GROUP + 5]', 'n5 = bright[from + at * ACROSS_GROUP + 4]'), ('LOAD(0) m1 = n1;', 'LOAD(0) m1 = n2;')]
    zero = [np.zeros((24, 24, 4), np.float32)]  # (a step of nothing beside nothing: 'step < max' needs an edge that is exactly as high as asked)
    for a, b in faults:
        check(new.count(a) == 1, 'the fault\'s text "%s"' % a)
        prog, seen = program('cmaa2_edges_gathered_cs', new.replace(a, b)), False
        for p, v in zip(small, want):
            try:
                out, run = edges_of(prog, p, shared_words(new))
                seen = seen or not same(out, v) or run.nearest < FAULT
            except RuntimeError:
                seen = True
        if a == 'step <= max':  # an equal step: with the threshold at 0 a flat picture is all edges or none
            seen = (edges_flat(prog, zero[0], shared_words(new)) != edges_flat(after, zero[0], shared_words(new))).any()
        check(seen, 'the fault "%s" -> "%s" is not seen' % (a, b))
    print('2337: %d faults seen' % len(faults))

    # ---- 2338 ----
    for a, b in (('smaa_weights_ps', 'smaa_weights_both_ps'), ('smaa_weights_high_ps', 'smaa_weights_high_both_ps')):
        before, after, some = program(a), program(b), 0
        for n, (w, h) in enumerate(((16, 16), (97, 61), (321, 181), (4096, 20), (20, 4096))):
            for e in [edge_picture(w, h, n)] + ([edge_picture(w, h, 50 + n)] if w * h < 10000 else []):
                (x, rx), (y, _) = smaa_weights(before, e, n, w < 100), smaa_weights(after, e, n, w < 100)
                some += int((x != 0).any(1).sum())
                check(same(x, y), '%s %dx%d: %d pixels differ' % (b, w, h, (x != y).any(1).sum()))
        check(some > 40000, b + ': pixels with weights')
        print('2338: %s: the same weights, %d pixels with some' % (b, some))
        text = source('smaa_weights_both_ps')
        e = [edge_picture(97, 61, 3), edge_picture(180, 90, 4)]
        want = [smaa_weights(before, p)[0] for p in e]
        faults = [('back = select(more, backNext, back)', 'back = backNext'), ('forth = select(moreForth, forthNext, forth)', 'forth = forthNext'), ('while (or(more, moreForth))', 'while (more)'),
                  ('while (or(more, moreForth))', 'while (moreForth)'), ('eForth, 0.5)', 'eForth, 0.0)'), ('forthNext < ends.y', 'forthNext < ends.y - 2.0 * size'), ('backNext > ends.x', 'backNext > ends.x + 2.0 * size'),
                  ('eBack.x == 0.0', 'eBack.x < 0.5'), ('offset[1].y)).r;', 'offset[0].y)).r;'), ('int2(0, 1)).g', 'int2(1, 0)).g'), ('back = offset[1].y', 'back = offset[1].w')]
        for x, y in faults:
            check(text.count(x) == 1, 'the fault\'s text "%s"' % x)
            prog = program(b, ('#define SMAA_PRESET_HIGH\n' if 'high' in b else '') + text.replace(x, y))
            check(any(not same(smaa_weights(prog, p)[0], v) for p, v in zip(e, want)), '%s: the fault "%s" -> "%s" is not seen' % (b, x, y))
        print('2338: %d faults seen' % len(faults))

    # ---- 2339 ----
    before, after, text, some, all_ = program('smaa_edge_quad_rows_ps'), program('smaa_edge_short_ps'), source('smaa_edge_short_ps'), 0, 0
    for n, (w, h) in enumerate(((16, 16), (17, 19), (99, 70), (322, 181), (4096, 18), (18, 4096), (4095, 33), (8191, 9))):
        for kind in ('rgba8', 'rgb10', 'rgba16f'):
            for what in ('mixed', 'noise')[:2 if w * h < 100000 else 1]:
                p = picture(w, h, kind, n * 10 + len(kind), what)
                for threshold in (0.1, 0.05) if w < 100 else (0.1,):
                    (a, ra), (b, rb) = smaa_edges(before, p, threshold, False, 1), smaa_edges(after, p, threshold, True, 2)
                    some, all_ = some + int((a[:, :2] != 0).any(1).sum()), all_ + len(a)
                    nan = np.isnan(ne.f32(a)) & np.isnan(ne.f32(b))
                    check(((a == b) | nan).all(), 'SMAA edges %dx%d %s %s: %d pixels differ' % (w, h, kind, what, (~((a == b) | nan)).any(1).sum()))
                    check(min(ra.nearest, rb.nearest) > FAULT, 'SMAA edges %dx%d: a place %.3f of a texel from the next' % (w, h, min(ra.nearest, rb.nearest)))
    print('2339: the same edges, copy and mask of %d pixels, %d with an edge' % (all_, some))
    p = [picture(99, 70, k, 5, t) for k in ('rgba8', 'rgba16f') for t in ('mixed', 'noise')]
    grey = np.zeros((40, 40, 4), np.float32)
    grey[10:, :, :3] += np.float32(0.5)  # a step of exactly the threshold
    exact = float(ne.f32(np.array([luma(grey[20, 20])], np.uint32))[0])
    want = [smaa_edges(before, q, 0.1, False)[0] for q in p] + [smaa_edges(before, grey, exact, False)[0]]
    faults = [('whole = 50331648.0', 'whole = 25165824.0'), ('if (most >= g_Push.param0)', 'if (most > g_Push.param0)'), ('output.depth = 0.5;', 'output.depth = 1.0;'), ('select(oddX, inX, outX)', 'select(oddX, outX, inX)'),
              ('oddY = outside.y > uv.y', 'oddY = outside.y < uv.y'), ('edges *= step(most,', 'edges *= step(0.5 * most,'), ('max(after.x, after.y) >=', 'after.x >='), ('uv.x - texel.x, uv.y', 'uv.x + texel.x, uv.y'),
              ('most = max(most, max(', 'most = max(0.0, max(')]
    for x, y in faults:
        check(text.count(x) == 1, 'the fault\'s text "%s"' % x)
        prog = program('smaa_edge_short_ps', text.replace(x, y))
        seen = any(not same(smaa_edges(prog, q, 0.1, True)[0], v) for q, v in zip(p, want)) or not same(smaa_edges(prog, grey, exact, True)[0], want[-1])
        check(seen, 'the fault "%s" -> "%s" is not seen' % (x, y))
    print('2339: %d faults seen' % len(faults))

    if count:
        told(program)
    print('aa_fast_forms_test: %s' % ('%d WRONG' % len(bad) if bad else 'ok'))
    return bool(bad)


def luma(c):
    r = ne.Run({'order': [], 'bbs': {}}, Lanes(1, {}, {}))
    for i in ('mul dnz f32 %r1 %r10 f0x3e59b3d0', 'mad dnz f32 %r2 %r11 f0x3f371759 %r1', 'mad dnz f32 %r3 %r12 f0x3d93dd98 %r2'):
        r.reg.update({'%%r1%d' % k: ne.bits_of(np.array([c[k]], np.float32)) for k in range(3)})
        r.exec_alu(ne.parse_ins(i), np.ones(1, bool))
    return int(r.reg['%r3'][0])


def edges_flat(prog, p, shared):  # the threshold at 0
    global cmaa2_words
    keep = cmaa2_words

    def none(w, h, room):
        consts, *rest = keep(w, h, room)
        return (consts | {('c1', 0x18): 0}, *rest)
    cmaa2_words = none
    try:
        return edges_of(prog, p, shared)[0]
    finally:
        cmaa2_words = keep


def told(program):  # what runs: instructions and reads of a group of 32 pixels, by the picture
    flat, few, many = picture(640, 360, 'rgba8', 1, 'flat'), picture(640, 360, 'rgba8', 2), picture(640, 360, 'rgba8', 3, 'noise')
    for name, forms in (('SMAA edges', (('smaa_edge_quad_rows_ps', False), ('smaa_edge_short_ps', True))),):
        for what, p in (('flat', flat), ('mixed', few), ('noise', many)):
            r = [smaa_edges(program(f), p, 0.1, s) for f, s in forms]
            print('  %s, %s (%.0f %% of the pixels with an edge): %s' % (name, what, 100 * (r[0][0][:, :2] != 0).any(1).mean(), ' against '.join('%.0f instructions, %.1f reads' % (x.ran.mean(), x.read_.mean()) for _, x in r[::-1])))
    e = edge_picture(640, 360, 4)
    for high in ('', 'high_'):
        r = [smaa_weights(program('smaa_weights_%sps' % (high + b)), e, whole=False)[1] for b in ('both_', '')]
        print('  SMAA weights, %s: %s' % (high or 'medium', ' against '.join('%.0f instructions, %.1f reads' % (x.ran.mean(), x.read_.mean()) for x in r)))


if __name__ == '__main__':
    sys.exit(main())
