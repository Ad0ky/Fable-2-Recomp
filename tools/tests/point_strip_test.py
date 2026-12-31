#!/usr/bin/env python3
"""banjo-nx (2026-12-30, banjo_gpu1_point_strip, A/B 4324): point sprites as strips of four corners, an instance a point, without a geometry shader.

  1. The compiled programs (uam's final code, tools/nvir_equiv.py) of every listed vertex shader (tools/pointstrip_shaders.txt) on random points and
     constants, special values among them: today's vertex shader and then the renderer's own geometry shader (point_sprite_few_gs and
     point_sprite_gs, with and without the clip distance) against the strip's vertex shader at the vertices 0 to 3 of the point's instance: the
     position, the clip distance and every output its pixel shader may read, bit for bit; a point the geometry shader drops has its four corners
     in one place outside the view. The usual one gets the point's number as the vertex's, the strip as base instance + instance.
  2. Without constant 915 the listed shaders compile to the code they had before the pass, and the pass changes no other shader's text.
  3. plume_deko3d_point_strip.h itself: the strip pipeline's description and the numbers of its draw.
  4. The draw functions, cut out of plume_deko3d_commands.cpp (drawPrepared, drawIndexedPrepared's head, drawPointStrip, bindUsualPoints), over
     random draws: the points that reach the GPU are the ones asked for, by the strip or by the usual pipeline, with everything a draw needs
     before it, and no draw of a strip pipeline has another one's numbers.
Faults planted on purpose are found.

    python tools/tests/point_strip_test.py [--glsl out/deko3d_shaders/glsl_opt] [--uam uam.exe] [--dxc ..] [--spirv-cross ..] [--variants FILE]
Without the game's texts, uam or the two shader tools part 1 and 2 are left out, and said. --variants: lines "vs_HASH id=value,..." (a variants log's
constants): each of the listed shaders' is looked at too.
"""
import argparse
import os
import re
import shutil
import struct
import subprocess
import sys
import tempfile
from concurrent.futures import ThreadPoolExecutor

import numpy as np

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
sys.path.insert(0, os.path.dirname(HERE))
import deko3d_glsl  # noqa: E402
import deko3d_glsl_opt as opt  # noqa: E402
import deko3d_host_shader  # noqa: E402
import deko3d_variant_cache as cache  # noqa: E402
import nvir_equiv as nv  # noqa: E402

ROOT = os.path.dirname(os.path.dirname(HERE))
HOST = os.path.join(ROOT, 'app/src/renut_engine/gpu/shaders/host')
PLUME = os.path.join(ROOT, 'app/thirdparty/plume')
FEW_READS = 0x2010003  # what every particle's pixel shader of Nuts & Bolts reads at most: TEXCOORD0, TEXCOORD1, COLOR0, the point coordinate
VERTEX_ID, INSTANCE_ID, BASE_INSTANCE = 0x2fc, 0x2f8, 0x4
bad = 0


def check(ok, what):
    global bad
    if not ok:
        bad += 1
        print('FAILED:', what)
    return ok


class Point(nv.Inputs):
    """The random inputs of a point's vertex shader; its number goes in as the program asks for it."""

    def __init__(self, lanes, seed, corner=None):
        super().__init__(lanes, seed)
        r = np.random.default_rng(seed)
        self.base = np.where(r.random(lanes) < 0.5, 0, r.integers(0, 60000, lanes)).astype(np.uint32)
        self.number = r.integers(0, 5000, lanes).astype(np.uint32)
        self.corner = corner
        self.usable = r.random(lanes) < 0.7  # (the point state and the viewport as a draw has them; else anything)

    def word(self, space, addr, kind='const'):
        v = super().word(space, addr, kind)
        a = np.asarray(addr).astype(np.uint64)
        if space in ('va', 'a'):
            own = {VERTEX_ID: self.base + self.number if self.corner is None else np.full(self.lanes, self.corner, np.uint32),
                   INSTANCE_ID: np.zeros(self.lanes, np.uint32) if self.corner is None else self.number}
            for at, w in own.items():
                v = np.where(a == np.uint64(at), w, v).astype(np.uint32)
        elif space == 'c17' and self.corner is not None:  # (deko3d's own constants)
            v = np.where(a == np.uint64(BASE_INSTANCE), self.base, v).astype(np.uint32)
        elif space == 'c3':
            for k, f in enumerate((1.0, 1.0, 0.0, 256.0, 1280.0, 720.0)):
                w = np.float32(f).view(np.uint32)
                v = np.where((a == np.uint64(82 * 16 + 4 * k)) & self.usable, w, v).astype(np.uint32)
        return v


class Written(Point):
    """A geometry shader's inputs: what the vertex shader wrote."""

    def __init__(self, lanes, seed, outputs):
        super().__init__(lanes, seed)
        self.outputs = outputs

    def word(self, space, addr, kind='const'):
        if space not in ('va', 'a'):
            return super().word(space, addr, kind)
        at = int(np.asarray(addr).flat[0])
        if f'o{at:x}' not in self.outputs:
            raise RuntimeError(f'the geometry shader reads a[{at:#x}], which the vertex shader does not write')
        return self.outputs[f'o{at:x}']


class Geometry(nv.Run):
    """nv.Run with a geometry shader's operations; corners: [(which lanes, the outputs)] in the order of the emits."""

    def __init__(self, prog, inputs):
        super().__init__(prog, inputs)
        self.corners = []

    def step(self, ins, m):
        if ins.op == 'emit':
            self.corners.append((m.copy(), dict(self.out)))
            return True
        return ins.op in ('pfetch', 'restart') or (ins.op == 'rdsv' and self.write(ins.dsts[0], np.zeros(self.n, np.uint32), m) is None)


def geometry_program(ir):
    """nv.prepare of a geometry shader: a[vertex][at] is a[at] (one vertex a point), o[stream][at] is o[at]; the emits split its blocks' order."""
    return nv.prepare(re.sub(r'\b([ao])\[%r\d+\]\[(0x[0-9a-f]+)\]', r'\1[\2]', ir))


def patch_runner():
    """A geometry shader's own operations go to Geometry.step first."""
    usual = nv.Run.exec_alu

    def run(self, ins, m):
        return None if isinstance(self, Geometry) and self.step(ins, m) else usual(self, ins, m)
    nv.Run.exec_alu = run


def host_gs(args, tmp, stem):
    spv = os.path.join(tmp, stem + '.spv')
    subprocess.run([args.dxc, '-T', 'gs_6_0', '-E', 'main', '-HV', '2021', '-all-resources-bound', '-Wno-ignored-attributes', '-spirv',
                    '-fvk-use-dx-layout', '-DBANJO_DEKO3D', os.path.join(HOST, stem + '.hlsl'), '-Fo', spv], check=True, capture_output=True)
    text = subprocess.run([args.spirv_cross, spv, '--version', '460', '--vulkan-semantics', '--relax-nan-checks'], capture_output=True, text=True,
                          check=True).stdout
    return deko3d_glsl.convert(deko3d_host_shader.clip_inputs(text), 'geom', deko3d_glsl.DEFAULT_UBO_MAP)[0]


def variant(text, spec):
    return cache.variant_text(text, cache.variant_defines(cache.spec_defaults(text), spec))


def compare(usual_ir, gs, strip_ir, reads, lanes, seed):
    """(points looked at, with corners, values compared, wrong, the first)"""
    with np.errstate(all='ignore'):
        alive, out = nv.Run(nv.prepare(usual_ir), Point(lanes, seed)).run()
        g = Geometry(gs, Written(lanes, seed, out))
        g.run()
        strip = nv.prepare(strip_ir)
        corners = [nv.Run(strip, Point(lanes, seed, k)).run() for k in range(4)]
    drawn = g.corners[0][0] if g.corners else np.zeros(lanes, bool)
    compared, wrong, first = 0, 0, ''
    if len(g.corners) != 4 or any(not np.array_equal(m, drawn) for m, _ in g.corners):
        return lanes, 0, 0, 1, f'the geometry shader made {len(g.corners)} corners'
    names = [f'o{0x70 + 4 * k:x}' for k in range(4)] + [f'o{0x80 + 16 * l + 4 * k:x}' for l in range(32) if reads >> l & 1 for k in range(2 if l == 25 else 4)]
    if 'o2c0' in g.corners[0][1]:
        names.append('o2c0')
    for k, ((_, want), (lives, got)) in enumerate(zip(g.corners, corners)):
        if not np.array_equal(lives, alive):
            wrong, first = wrong + 1, first or f'corner {k}: ends elsewhere'
        for n in names:
            a = want.get(n)
            b = got.get(n)
            if a is None:
                continue  # (not in this geometry shader: its pixel shader does not read it)
            if b is None:
                wrong, first = wrong + 1, first or f'{n} is not written'
                continue
            fa, fb = nv.f32(a), nv.f32(b)
            differ = drawn & alive & ~((a == b) | (np.isnan(fa) & np.isnan(fb)))
            compared += int((drawn & alive).sum())
            if differ.any():
                i = int(np.nonzero(differ)[0][0])
                wrong, first = wrong + int(differ.sum()), first or f'corner {k}, {n}: {fa[i]!r} against {fb[i]!r} (seed {seed}, lane {i})'
    dead = alive & ~drawn
    for k in range(4):  # one place, outside
        for n, w in (('o70', 2.0), ('o74', 2.0), ('o78', 2.0), ('o7c', 1.0)):
            off = dead & (corners[k][1][n] != np.float32(w).view(np.uint32))
            if off.any():
                wrong, first = wrong + int(off.sum()), first or f'corner {k} of a dead point: {n}'
    return lanes, int((drawn & alive).sum()), compared, wrong, first


FAULTS = {
    'the corner of the other side': ('mix(-dk_ph, dk_ph,', 'mix(dk_ph, -dk_ph,'),
    'the rows the other way': ('(gl_VertexID & 2) == 0)', '(gl_VertexID & 2) != 0)'),
    'no smallest size': ('(max(dk_pz, vec2(dk_pr.z))', '((dk_pz)'),
    'no greatest size': ('bvec2(dk_pr.w > 0.0)', 'bvec2(false)'),
    "the state's size for all": ('vec2(dk_ps), bvec2(dk_ps > 0.0)', 'vec2(dk_ps), bvec2(false)'),
    'the size not by the depth': (' * dk_pp.w;', ';'),
    'dead points drawn': ('bvec4(dk_ps < 0.0)', 'bvec4(false)'),
    'the corner as the number': ('(gl_InstanceID + gl_BaseInstance) : gl_VertexID', 'gl_VertexID : gl_VertexID'),
    'no first point': ('(gl_InstanceID + gl_BaseInstance)', '(gl_InstanceID)'),
    'the coordinate turned': ('vec4(float(gl_VertexID & 1), float(gl_VertexID >> 1), 0.0, 0.0)', 'vec4(float(gl_VertexID >> 1), float(gl_VertexID & 1), 0.0, 0.0)'),
    'the size under the invariance': ('#if SPIRV_CROSS_CONSTANT_ID_915 == 0u\ninvariant gl_Position;\n#endif', 'invariant gl_Position;'),
    'the position not invariant': (') invariant out vec4 dk_position', ') out vec4 dk_position'),
}

PLUME_CPP = r'''
#include <cstdio>
#include <cstdint>
#include <random>
#include <string>
#include "strip.h"
using namespace plume;
int main() {
  std::mt19937 r(5); long wrong = 0, made = 0, kept = 0, draws = 0;
  for (int n = 0; n < 200000; ++n) {
    RenderInputSlot slots[4]; RenderSpecConstant constants[4];
    RenderGraphicsPipelineDesc d; const RenderShader *gs = reinterpret_cast<const RenderShader *>(8), *vs = reinterpret_cast<const RenderShader *>(16);
    d.geometryShader = r() % 8 ? gs : nullptr; d.vertexShader = vs; d.pixelShader = reinterpret_cast<const RenderShader *>(24);
    d.primitiveTopology = r() % 8 ? RenderPrimitiveTopology::POINT_LIST : RenderPrimitiveTopology::TRIANGLE_LIST;
    d.inputSlotsCount = r() % 5; d.specConstantsCount = r() % 5; d.depthBias = int(r() % 9); d.cullMode = r() % 2 ? RenderCullMode::NONE : RenderCullMode::BACK;
    bool instanced = false, asked = false;
    for (uint32_t i = 0; i < d.inputSlotsCount; ++i) {
      slots[i] = RenderInputSlot(r() % 16, r() % 64, r() % 12 ? RenderInputSlotClassification::PER_VERTEX_DATA : RenderInputSlotClassification::PER_INSTANCE_DATA);
      instanced |= slots[i].classification == RenderInputSlotClassification::PER_INSTANCE_DATA;
    }
    for (uint32_t i = 0; i < d.specConstantsCount; ++i) { constants[i] = RenderSpecConstant(r() % 12 ? 900 + r() % 15 : 915, r() % 3); asked |= constants[i].index == 915 && constants[i].value; }
    d.inputSlots = slots; d.specConstants = constants;
    const RenderGraphicsPipelineDesc before = d;
    Deko3DPointStripDesc s; const bool ok = s.Make(d);
    const bool want = d.geometryShader && d.primitiveTopology == RenderPrimitiveTopology::POINT_LIST && !instanced && !asked;
    bool good = ok == want && Deko3DPointStripDesc::Asked(d) == asked && d.geometryShader == before.geometryShader && d.inputSlots == slots;
    for (uint32_t i = 0; i < d.inputSlotsCount; ++i) good = good && (instanced || slots[i].classification == RenderInputSlotClassification::PER_VERTEX_DATA);
    if (ok) {
      ++made;
      const RenderGraphicsPipelineDesc &q = s.desc;
      good = good && !q.geometryShader && q.primitiveTopology == RenderPrimitiveTopology::TRIANGLE_STRIP && q.vertexShader == vs && q.pixelShader == d.pixelShader &&
             q.inputSlotsCount == d.inputSlotsCount && q.specConstantsCount == d.specConstantsCount + 1 && q.depthBias == d.depthBias && q.cullMode == d.cullMode &&
             Deko3DPointStripDesc::Asked(q) && q.inputSlots != slots;
      for (uint32_t i = 0; good && i < q.inputSlotsCount; ++i)
        good = q.inputSlots[i].index == slots[i].index && q.inputSlots[i].stride == slots[i].stride && q.inputSlots[i].classification == RenderInputSlotClassification::PER_INSTANCE_DATA;
      for (uint32_t i = 0; good && i < d.specConstantsCount; ++i) good = q.specConstants[i].index == constants[i].index && q.specConstants[i].value == constants[i].value;
      Deko3DPointStripDesc again; good = good && !again.Make(q);
    } else ++kept;
    // the draw: every point of [start, start + count) once, in order, four corners each
    const uint32_t count = r() % 7, start = r() % 100, instances = r() % 6 ? 1 : r() % 3, first = r() % 9 ? 0 : r() % 4;
    const Deko3DPointStripDraw w = Deko3DPointStripDraw::Of(count, instances, start, first);
    good = good && w.ok == (instances == 1 && first == 0);
    if (w.ok) { ++draws; good = good && w.vertexCount == 4 && w.startVertex == 0 && w.instanceCount == count && w.startInstance == start; }
    if (!good && !wrong++) printf("description %d differs\n", n);
  }
  printf("descriptions looked at 200000: strips made %ld, left %ld; draws %ld; wrong %ld\n", made, kept, draws, wrong);
  return wrong != 0 || !made || !kept || !draws;
}
'''


DRAW_CPP = r'''
#include <cstdio>
#include <cstdint>
#include <atomic>
#include <memory>
#include <random>
#include <string>
#include <vector>
#include "strip.h"
#define words own_words  // (the plain draws' bookkeeping is the real one; words:: below is this test's)
#include "plume_deko3d_words.h"
#undef words
using namespace plume;
using DkPrimitive = int; using DkCmdBuf = int;
struct Deko3DGraphicsPipeline { uint8_t valid = 0; int primitive = 0; bool boundTextures = false; std::unique_ptr<Deko3DGraphicsPipeline> usual; };
struct Drawn { const Deko3DGraphicsPipeline *p; int prim; uint32_t vertices, instances, start, first; bool ready; int how; };
static std::vector<Drawn> g_drawn;
struct Deko3DStats { std::atomic<uint64_t> pointStripDraws{0}, pointStripPoints{0}, pointStripUsual{0}; };
static Deko3DStats g_stats; static Deko3DStats &GetDeko3DStats() { return g_stats; }
static bool g_deko3dTrace = false; static struct { int lists = 0; } g_census;
struct PrePassDraw { int prim; uint32_t count, instances, start; int32_t base; uint32_t first; bool indexed; };
struct Deko3DCommandList {
  enum { kNextPlain, kNextDiscarded, kNextBehind, kNextIndirect, kNextCounts, kNextOver, kNextPrePass };
  enum { kDrawSame, kDrawNews, kDrawChecked };
  DkCmdBuf cmd = 0; const Deko3DGraphicsPipeline *graphicsPipeline = nullptr; uint8_t nextDraw = 0, restDraw = 0; uint32_t nextPrimitive = 0; int drawNews = kDrawNews;
  const void *condNext = nullptr; int indexAddress = 1; int done = 0; long settles = 0, settledStrips = 0;
  own_words::PlainDraws plain;
  static void bumpStat(std::atomic<uint64_t> &c) { c++; }
  void setPipeline(const Deko3DGraphicsPipeline *p) { graphicsPipeline = p; drawNews = kDrawNews; done = 0; }
  void countSettled() {} void checkSettled(const Deko3DGraphicsPipeline *) {}
  void flushDescriptorInvalidate() { done |= 1; } void bindGraphicsBuffers() { done |= 2; } void bindTextures() { done |= 4; } void flushBarriersForDraw() { done |= done & 2 ? 8 : 0; }
  uint32_t noteDraw(const Deko3DGraphicsPipeline *) { return nextDraw; }
  DkPrimitive takePrimitive() { const int k = nextPrimitive ? int(nextPrimitive) : graphicsPipeline->primitive; nextPrimitive = 0; return k; }
  void settleDraw(const Deko3DGraphicsPipeline *p) { ++settles; settledStrips += p->valid == kPipelinePointStrip; }
  bool ready() const { return (done & 11) == 11 && (!graphicsPipeline->boundTextures || done & 4); }
  void drawPrepared(uint32_t vertexCount, uint32_t instanceCount, uint32_t startVertex, uint32_t startInstance);
  void drawPointStrip(uint32_t vertexCount, uint32_t instanceCount, uint32_t startVertex, uint32_t startInstance);
  void drawIndexedPrepared(uint32_t indexCount);
  bool bindUsualPoints();
};
static Deko3DCommandList *g_list;
// What the 3D engine holds: the base vertex, which a draw of arrays counts its vertices from, and the base instance the draw before left.
static uint32_t g_base = 0, g_instance = 0; static long g_registers = 0;
static void restPlain(Deko3DCommandList *l) { uint32_t w[2]; if (l->plain.base) { l->plain.Rest(w); g_base = 0; } }
static void Note(int prim, uint32_t v, uint32_t n, uint32_t s, uint32_t f, int how) {
  if (how >= 0) { g_registers += g_base != 0; if (n) g_base = 0, g_instance = how ? 77 : f; }  // (a draw made elsewhere: whatever that left)
  g_drawn.push_back({g_list->graphicsPipeline, prim, v, n, s, f, g_list->ready(), how}); g_list->done = 0; }
static void dkCmdBufDraw(DkCmdBuf, int prim, uint32_t v, uint32_t n, uint32_t s, uint32_t f) { Note(prim, v, n, s, f, 0); }
static bool prePassDraw(Deko3DCommandList *, uint32_t next, const PrePassDraw &d) { if (d.count % 2) return false; Note(d.prim, d.count, d.instances, d.start, d.first, 100 + next); return true; }
static void drawOther(Deko3DCommandList *, DkPrimitive prim, uint32_t next, uint32_t v, uint32_t n, uint32_t s, uint32_t f) { Note(prim, v, n, s, f, 100 + next); }
namespace words { static uint32_t *Draw(uint32_t *w, int prim, uint32_t v, uint32_t n, uint32_t s, uint32_t f) { Note(prim, v, n, s, f, 0); return w; } static void Done(DkCmdBuf, uint32_t *) {} }
static uint32_t g_room[8]; static int g_turn = 0;
static uint32_t *ownRoom(Deko3DCommandList *, int) { return ++g_turn % 2 ? g_room : nullptr; }
@CUT@
int main() {
  std::mt19937 r(9); long wrong = 0, strips = 0, usual = 0, plain = 0, left = 0, indexed = 0;
  Deko3DGraphicsPipeline strip, other; strip.valid = kPipelinePointStrip; strip.primitive = 6; strip.boundTextures = true; strip.usual = std::make_unique<Deko3DGraphicsPipeline>();
  strip.usual->valid = kPipelineValid; strip.usual->primitive = 1; strip.usual->boundTextures = true; other.valid = kPipelineValid; other.primitive = 5;
  Deko3DCommandList cl; g_list = &cl; uint64_t points = 0;
  long own = 0; cl.plain.Begin(true);
  for (int i = 0; i < 300000; ++i) {
    if (r() % 2) {  // an indexed draw between them: written as registers where the bookkeeping says that the base instance is 0, else by deko3d's program
      uint32_t w[own_words::PlainDraws::kRoom]; const int32_t base = r() % 3 ? int32_t(r() % 900) : 0;
      if (cl.plain.Takes(1, 0)) { ++own; g_registers += g_instance != 0; cl.plain.Indexed(w, 4, 3, 0, base); g_base = uint32_t(base); }
      else { cl.plain.ProgramIndexed(1, 0); g_base = g_instance = 0; }
    }
    if (r() % 2 || !cl.graphicsPipeline) cl.setPipeline(r() % 3 ? &strip : &other);
    const Deko3DGraphicsPipeline *const bound = cl.graphicsPipeline;  // (the strip, the usual one a draw before put in its place, or another)
    const uint32_t count = r() % 9 ? 1 + r() % 300 : 0, instances = r() % 8 ? 1 : r() % 4, start = r() % 3 ? 0 : r() % 5000, first = r() % 9 ? 0 : r() % 3;
    cl.restDraw = r() % 6 ? 0 : Deko3DCommandList::kNextPrePass; cl.nextDraw = r() % 4 ? cl.restDraw : r() % 7; cl.nextPrimitive = r() % 12 ? 0 : 3; cl.condNext = r() % 10 ? nullptr : &cl;
    g_deko3dTrace = r() % 50 == 0; cl.done = 0; g_drawn.clear();
    const uint8_t asked = cl.nextDraw; const uint32_t prim = cl.nextPrimitive; const bool plainWay = !(asked || g_deko3dTrace || cl.condNext);
    if (r() % 15 == 0) {  // an indexed draw: never with the strip pipeline
      cl.drawIndexedPrepared(count); ++indexed;
      if ((g_drawn.size() != 1 || g_drawn[0].p != (bound == &strip ? strip.usual.get() : bound)) && !wrong++) printf("indexed draw %d differs\n", i);
      continue;
    }
    cl.drawPrepared(count, instances, start, first);
    bool good;
    if (bound == &strip && instances == 1 && first == 0 && !prim && asked != Deko3DCommandList::kNextIndirect) {  // the strip's
      if (!count) { good = g_drawn.empty(); ++left; }
      else {
        ++strips; points += count;
        good = g_drawn.size() == 1 && g_drawn[0].p == &strip && g_drawn[0].prim == 6 && g_drawn[0].vertices == 4 && g_drawn[0].instances == count && g_drawn[0].start == 0 && g_drawn[0].first == start;
      }
    } else {
      ++(bound == &strip ? usual : plain);
      const Deko3DGraphicsPipeline *const want = bound == &strip ? strip.usual.get() : bound;
      good = g_drawn.size() == 1 && g_drawn[0].p == want && g_drawn[0].prim == (prim ? int(prim) : want->primitive) && g_drawn[0].vertices == count && g_drawn[0].instances == instances && g_drawn[0].start == start && g_drawn[0].first == first;
    }
    if (!g_drawn.empty()) good = good && g_drawn[0].ready && g_drawn[0].how == (plainWay ? 0 : 100 + asked);
    if (!good && !wrong++) printf("draw %d differs\n", i);
  }
  const bool counted = g_stats.pointStripDraws == uint64_t(strips) && g_stats.pointStripPoints == points && cl.settledStrips == 0 && cl.settles;
  if (g_registers) printf("draws with another draw's base vertex or instance: %ld of %ld written as registers and those behind them\n", g_registers, own);
  printf("draws looked at: strips %ld, by the usual pipeline behind one %ld, other pipelines' %ld, of no points %ld, indexed %ld; wrong %ld%s\n", strips, usual, plain, left, indexed, wrong, counted ? "" : ", the counters too");
  return wrong != 0 || g_registers || !own || !counted || !strips || !usual || !plain || !left || !indexed;
}
'''


def draw_part(tmp, change=None):
    """(all right, what it printed)"""
    text = open(os.path.join(PLUME, 'plume_deko3d_commands.cpp'), encoding='utf-8').read()
    cut = []
    for name, end in (('bool Deko3DCommandList::bindUsualPoints() {', '\n    }\n'), ('void Deko3DCommandList::drawPointStrip(uint32_t vertexCount', '\n    }\n'),
                      ('void Deko3DCommandList::drawPrepared(uint32_t vertexCount', '\n    }\n'),
                      ('void Deko3DCommandList::drawIndexedPrepared(uint32_t indexCount', 'if (!p || !p->valid || !indexAddress)')):
        check(text.count(name) == 1, 'one ' + name)
        a = text.index(name)
        cut.append(text[a:text.index(end, a) + len(end)])
    # (the indexed draw's head alone: what it binds and draws after it is not the strip's)
    cut[3] = 'void Deko3DCommandList::drawIndexedPrepared(uint32_t indexCount) {' + cut[3][cut[3].index('{') + 1:] + ' return; Note(p->primitive, indexCount, 1, 0, 0, -1); }'
    code = '\n'.join(cut)
    if change:
        check(code.count(change[0]) == 1, f'the place of a fault is there once: {change[0]}')
        code = code.replace(*change)
    shutil.copyfile(os.path.join(PLUME, 'plume_deko3d_point_strip.h'), os.path.join(tmp, 'strip.h'))
    src, exe = os.path.join(tmp, 'draw.cpp'), os.path.join(tmp, 'draw.exe')
    open(src, 'w', encoding='utf-8').write(DRAW_CPP.replace('@CUT@', code))
    r = subprocess.run([shutil.which('clang++') or 'c++', '-std=c++20', '-O1', '-w', '-I' + tmp, '-I' + PLUME, src, '-o', exe], capture_output=True, text=True)
    if r.returncode:
        check(False, 'the draw functions compile: ' + r.stderr[:1500])
        return True, 'not compiled'
    r = subprocess.run([exe], capture_output=True, text=True)
    return r.returncode == 0, r.stdout.strip()


def plume_part(tmp, change=None):
    """(all right, what it printed)"""
    header = open(os.path.join(PLUME, 'plume_deko3d_point_strip.h'), encoding='utf-8').read()
    if change:
        check(header.count(change[0]) == 1, f'the place of a fault is there once: {change[0]}')
        header = header.replace(*change)
    open(os.path.join(tmp, 'strip.h'), 'w', encoding='utf-8').write(header)
    src, exe = os.path.join(tmp, 'strip.cpp'), os.path.join(tmp, 'strip.exe')
    open(src, 'w', encoding='utf-8').write(PLUME_CPP)
    r = subprocess.run([shutil.which('clang++') or 'c++', '-std=c++20', '-O1', '-w', '-I' + tmp, '-I' + PLUME, src, '-o', exe], capture_output=True, text=True)
    if r.returncode:
        check(False, 'the header compiles: ' + r.stderr[-1500:])
        return True, 'not compiled'
    r = subprocess.run([exe], capture_output=True, text=True)
    return r.returncode == 0, r.stdout.strip()


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--dxc', default=os.path.join(ROOT, 'app/thirdparty/reblue-XenosRecomp/thirdparty/dxc-bin/bin/x64/dxc.exe'))
    ap.add_argument('--spirv-cross', default=os.path.join(ROOT, 'out/deko3d_tools/spirv-cross-build/spirv-cross.exe'))
    ap.add_argument('--uam', default=nv.UAM)
    ap.add_argument('--glsl', default=os.path.join(ROOT, 'out/deko3d_shaders/glsl_opt'))
    ap.add_argument('--variants')
    ap.add_argument('--lanes', type=int, default=4096)
    ap.add_argument('--jobs', type=int, default=4)
    ap.add_argument('--plume-only', action='store_true', help='parts 3 and 4 alone')
    args = ap.parse_args()
    nv.UAM = cache.UAM = args.uam

    with tempfile.TemporaryDirectory() as tmp:
        ok, said = plume_part(tmp)
        check(ok, 'plume_deko3d_point_strip.h: ' + said)
        print(said)
        for change in (('s.classification = RenderInputSlotClassification::PER_INSTANCE_DATA;', ''), ('constants.emplace_back(kPointStripConstant, 1u);', ''),
                       ('{4, vertexCount, 0, startVertex,', '{4, vertexCount, startVertex, 0,'), ('instanceCount == 1 && startInstance == 0', 'true'),
                       ('desc.geometryShader = nullptr;', '')):
            check(not plume_part(tmp, change)[0], f'a fault in the header is found: {change[0]}')

        ok, said = draw_part(tmp)
        check(ok, 'the draw functions: ' + said)
        print(said)
        found = 0
        changes = ((' || nextDraw == kNextIndirect || nextPrimitive', ''), ('        if (!vertexCount)\n            return;\n', ''),
                   ('        const uint32_t next = noteDraw(p);\n        Deko3DStats', '        done = 0;\n        const uint32_t next = noteDraw(p);\n        Deko3DStats'),
                   ('d.vertexCount, d.instanceCount, d.startVertex, 0, d.startInstance, false', 'd.vertexCount, d.instanceCount, d.startInstance, 0, d.startVertex, false'),
                   ('drawOther(this, p->primitive, next, d.vertexCount, d.instanceCount', 'drawOther(this, p->primitive, next, vertexCount, instanceCount'),
                   ('valid == kPipelinePointStrip && !bindUsualPoints()', 'valid == kPipelineInvalid'), ('        setPipeline(usual);\n', ''),
                   ("        restPlain(this);  // (g7's plain draws: the strip's corner is the vertex' number, and the base vertex counts into it)\n", ''),
                   ('            plain.Forget();\n            if (nextDraw = restDraw; restDraw && prePassDraw(this, next, {p->primitive', '            if (nextDraw = restDraw; restDraw && prePassDraw(this, next, {p->primitive'),
                   ('plain.Program(d.instanceCount, d.startInstance);', ''))
        for change in changes:
            hit = not draw_part(tmp, change)[0]
            found += hit
            check(hit, f'a fault in the draw functions is found: {change[0][:70]}')
        print('faults planted in the draw functions %d, found %d' % (len(changes), found))

        names = sorted(opt._POINTSTRIP)
        if args.plume_only:
            print('(parts 3 and 4 alone: the compiled programs were NOT looked at)')
        elif not (os.path.isdir(args.glsl) and all(os.path.isfile(p) for p in (args.uam, args.dxc, args.spirv_cross))):
            print("(the game's texts, uam, dxc or spirv-cross are not at hand: the compiled programs were NOT looked at)")
        else:
            patch_runner()
            texts, others = {}, 0
            for f in os.listdir(args.glsl):
                if not f.startswith('vs_'):
                    continue
                text = open(os.path.join(args.glsl, f), encoding='utf-8').read()
                h = f[3:19]
                if h in names:
                    if 'SPIRV_CROSS_CONSTANT_ID_915' in text:  # (a folder made with the pass: the text before it is not there)
                        sys.exit(f'{f} has constant 915 already: --glsl wants the texts of before the pass')
                    texts[h] = (text, opt.pass_pointstrip(text, h))
                    check(texts[h][0] != texts[h][1], f'the pass acts on {h}')
                else:
                    others += 1
                    check(opt.pass_pointstrip(text, h) is text, f'the pass leaves {h}')
            print(f'vertex shaders listed {len(names)}, found {len(texts)}; others looked at {others}, their text the same')
            # no listed shader's result hangs on the point's number today (its attributes come by the divisor): one made to
            h = 'EF1990A414F89807' if 'EF1990A414F89807' in texts else sorted(texts)[0]
            own = re.sub(r'\n\}\s*$', '\n    out_var_TEXCOORD0.x = float(gl_VertexID);\n    out_var_TEXCOORD0.y = float(gl_InstanceID);\n}\n', texts[h][0])
            texts['by number'] = (own, opt.pass_pointstrip(own, h))
            specs = {h: [{}, {929: 0}, {904: 1, 929: 0, 932: 5, 1403: 1}, {904: 1, 932: 5, 1403: 1}] for h in texts}
            if args.variants:
                for line in open(args.variants, encoding='utf-8'):
                    s, _, p = line.strip().partition(' ')
                    if s.startswith('vs_') and s[3:] in specs:
                        spec = {int(a): int(b) for a, b in (x.split('=') for x in p.split(',') if x) if int(a) not in (905, 915)}
                        if spec not in specs[s[3:]]:
                            specs[s[3:]].append(spec)
            gs = {(few, clip): geometry_program(nv.ir_of(host_gs(args, tmp, f'point_sprite_{"few_" if few else ""}{"" if clip else "noclip_"}gs'), 'geom'))
                  for few in (True, False) for clip in (True, False)}

            numbered = []

            def one(job):
                h, spec, few, fault = job
                before, after = texts[h]
                if fault:
                    a, b = FAULTS[fault]
                    if after.count(a) != 1:
                        return job, None, f'the place of the fault is there {after.count(a)} times', True
                    after = after.replace(a, b)
                outs = cache.location_mask(before, cache.LOC_OUT_RE)
                reads = (FEW_READS if few else 0x7FFFFFF & ~(1 << 26)) & outs
                usual = nv.ir_of(variant(before, spec), 'vert')
                same = fault or code(variant(before, spec)) == code(variant(after, spec))
                numbered.append(f'a[{VERTEX_ID:#x}]' in usual)
                strip = nv.ir_of(variant(after, {**spec, 905: reads, 915: 1}), 'vert')
                tot = [0, 0, 0, 0]
                first = ''
                for seed in (1, 2):
                    *t, f = compare(usual, gs[few, spec.get(929, 1) != 0], strip, reads, args.lanes, seed)
                    tot = [x + y for x, y in zip(tot, t)]
                    first = first or f
                return job, tot, first, same

            def code(text):
                with tempfile.TemporaryDirectory(dir=tmp) as d:
                    src, out = os.path.join(d, 'v.glsl'), os.path.join(d, 'v.dksh')
                    open(src, 'w', encoding='utf-8', newline='\n').write(text)
                    subprocess.run([args.uam, '-s', 'vert', '-o', out, src], check=True, capture_output=True)
                    b = open(out, 'rb').read()
                    return b[struct.unpack_from('<I', b, 8)[0]:]

            jobs = [(h, s, few, None) for h in sorted(texts) for s in specs[h] for few in (True, False)]
            sums, unchanged = [0, 0, 0, 0], 0
            with ThreadPoolExecutor(args.jobs) as ex:
                for (h, spec, few, _), tot, first, same in ex.map(one, jobs):
                    check(same, f'{h} {spec}: other code without constant 915')
                    unchanged += bool(same)
                    check(tot and tot[1] and not tot[3], f'{h} {spec} {"few" if few else "all"}: {tot} {first}')
                    sums = [x + y for x, y in zip(sums, tot)]
                print('compiled programs: %d pairs of variants, the same code without the constant %d; points looked at %d, with corners %d, values compared %d, '
                      'different %d; programs that read the point\'s number %d' % (len(jobs), unchanged, *sums, sum(numbered)))
                check(sum(numbered) >= 8, 'programs that read the number are among them')
                found = dict.fromkeys(FAULTS, 0)
                pick = [h for h in ('5DFD59A19552C1F0', 'EF1990A414F89807', '24C11B6FE96BABD7') if h in texts] or sorted(texts)[:3]
                pick.append('by number')
                for (h, spec, few, fault), tot, first, _ in ex.map(one, [(h, specs[h][2], False, f) for h in pick for f in FAULTS]):
                    found[fault] += tot is not None and tot[3] > 0
                    check(tot is not None, f'{fault}: {first}')
                for fault, n in found.items():
                    check(n, f'the fault "{fault}" is found')
                print('faults planted %d, found %d' % (len(FAULTS), sum(n > 0 for n in found.values())))
    print('point_strip_test:', 'FAILED' if bad else 'all ok')
    return bad != 0


if __name__ == '__main__':
    sys.exit(main())
