#!/usr/bin/env python3
"""banjo_gpu2_repeat_resolves (A/B 4331): a copy that only repeats an earlier one is left out by the GPU, and no texel differs.

The program's own code: plume_deko3d_repeat_copies.h (the rules), plume_deko3d_repeat.inl (what the command list does), plume_deko3d_words.h (the
command words) and drawOther of plume_deko3d_commands.cpp. Around it a stand-in for deko3d that keeps the commands as words, and a GPU that runs
them later: its counts reach memory only when it is idle, or later still, or at once; a condition holds for draws and clears until it is
taken back.

1. Random lists (targets bound, draws of which many are hidden, copies of several forms, clears, uploads, other draws into a copy's target, copies
   that are not made or made otherwise than said), recorded twice: as they are, and with the copies spoken of. After every command all
   textures hold the same texels. Copies are left out, and none whose source was drawn into.
2. The game's own case (two resolves, two draws that nobody sees, the same two resolves, and once more): left out; with samples passed they are made.
3. The check (banjo_gpu2_repeat_resolves_verify) compares what it says it does, and notices a source that changed without a sample.
4. The places of plume_deko3d_commands.cpp that write a texture without a draw, bind targets, begin or end a list tell the rules.
5. The same broken on purpose is noticed.

    python tools/tests/repeat_copies_test.py        (needs a host C++ compiler; skipped without)
"""
import os
import re
import shutil
import subprocess
import sys
import tempfile
from concurrent.futures import ThreadPoolExecutor

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
PLUME = os.path.join(ROOT, 'app', 'thirdparty', 'plume')


def read(name):
    return open(os.path.join(PLUME, name), encoding='utf-8').read().replace('\r\n', '\n')


def function(source, start):
    a = source.index(start)
    a = source.rindex('\n', 0, a) + 1
    return source[a:source.index('\n    }\n', a) + 7]


STAND_IN = r'''
#include <algorithm>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <functional>
#include <memory>
#include <random>
#include <string>
#include <vector>
#include "plume_deko3d_words.h"
#include "plume_deko3d_repeat_copies.h"

using DkGpuAddr = uint64_t;
struct DkImageView { const void *image; };
struct DkImageRect { uint32_t x, y, z, width, height, depth; };
struct DkCopyBuf { DkGpuAddr addr; uint32_t rowLength, imageHeight; };
struct DkScissor { uint32_t x, y, width, height; bool operator==(const DkScissor &) const = default; };
struct DkViewport { float x, y, width, height, near, far; };
struct DkDrawIndirectData { uint32_t a[4]; };
enum DkPrimitive : uint32_t { DkPrimitive_Triangles = 4 };
enum DkImageType { DkImageType_2D = 2, DkImageType_2DMS = 5 };
enum DkCounter { DkCounter_Timestamp = 0, DkCounter_SamplesPassed = 2 };
enum DkBarrier { DkBarrier_None, DkBarrier_Tiles, DkBarrier_Fragments, DkBarrier_Primitives, DkBarrier_Full };
enum { DkInvalidateFlags_Image = 1, DkInvalidateFlags_L2Cache = 16, DkMemBlockFlags_CpuUncached = 1, DkMemBlockFlags_GpuUncached = 2 };
constexpr uint32_t DK_MEMBLOCK_ALIGNMENT = 0x1000;

// ---- the GPU
struct Texture;
struct Targets { std::vector<Texture *> colours; Texture *depth = nullptr; };
constexpr int kTexels = 6;
struct Memory {  // blocks: the CPU's bytes are the GPU's
  std::vector<uint8_t> bytes; uint64_t at;
};
using DkMemBlock = Memory *;
std::vector<std::unique_ptr<Memory>> g_memory;
uint64_t g_next_address = 0x500000000ull;
void *dkMemBlockGetCpuAddr(DkMemBlock b) { return b->bytes.data(); }
DkGpuAddr dkMemBlockGetGpuAddr(DkMemBlock b) { return b->at; }
uint8_t *AtAddress(uint64_t a) {
  for (auto &m : g_memory) if (a >= m->at && a < m->at + m->bytes.size()) return m->bytes.data() + (a - m->at);
  std::printf("WRONG an address nobody owns\n"); std::exit(1);
}
struct DrawPar { uint32_t primitive, vertices, instances, first_vertex, first_instance; };
struct CmdBuf {  // words::kPosAt and kEndAt: the write position and the end
  char before[112]; uint32_t *pos, *end;
  uint32_t words[1 << 16];
  std::vector<std::function<void()>> calls;
};
using DkCmdBuf = CmdBuf *;
static_assert(offsetof(CmdBuf, pos) == plume::words::kPosAt && offsetof(CmdBuf, end) == plume::words::kEndAt);
constexpr uint32_t kCall = 0xDEAD0000u, kMark = 0xDEAE0000u;
void Put(DkCmdBuf c, std::function<void()> f) { *c->pos++ = kCall | uint32_t(c->calls.size()); c->calls.push_back(std::move(f)); }
int g_fail = 0;
bool g_quiet = false;
void Check(bool ok, const char *what) { if (!ok && g_fail++ < 6 && !g_quiet) std::printf("WRONG %s\n", what); }

struct Gpu {
  uint64_t samples = 0, time = 0;
  bool on = true;  // the condition as last read
  struct Late { uint64_t at, value, time; };
  std::vector<Late> late;  // counts not written yet
  uint32_t lateness = 0;   // of ten: written neither at once nor when idle
  std::mt19937 rng{1};
  std::function<void(const DrawPar &)> draw;
  void Write(const Late &l) { std::memcpy(AtAddress(l.at), &l.value, 8); std::memcpy(AtAddress(l.at + 8), &l.time, 8); }
  void Arrive(bool idle) {
    std::vector<Late> still;
    for (const Late &l : late) { if (idle ? rng() % 10 >= lateness : rng() % 10 == 0) Write(l); else still.push_back(l); }
    late = still;
  }
  void Report(uint64_t at) { late.push_back({at, samples, ++time}); }
  void Condition(uint64_t at, uint32_t mode) {
    Arrive(false);
    if (mode == 1) { on = true; return; }
    uint64_t a, b;
    std::memcpy(&a, AtAddress(at), 8); std::memcpy(&b, AtAddress(at + 16), 8);
    on = mode == 3 ? a == b : mode == 4 ? a != b : mode == 2 ? a != 0 : false;
  }
  void Run(CmdBuf &c, const std::function<void(uint32_t)> &mark) {
    uint64_t address = 0;
    for (const uint32_t *w = c.words; w < c.pos;) {
      const uint32_t h = *w++;
      if ((h & 0xFFFF0000u) == kCall) { c.calls[h & 0xFFFF](); continue; }
      if ((h & 0xFFFF0000u) == kMark) { mark(h & 0xFFFF); continue; }
      if (h == plume::words::Each(0x554, 3)) { address = uint64_t(w[0]) << 32 | w[1]; Condition(address, w[2]); w += 3; continue; }
      if ((h & 0xE000FFFFu) == plume::words::Value(0x556, 0)) { Condition(address, h >> 16 & 0x1FFF); continue; }
      if (h == plume::words::Value(0xE06, 0)) continue;
      if (h == plume::words::Once(0xE00, 5)) { draw({w[0], w[1], w[2], w[3], w[4]}); w += 5; continue; }
      std::printf("WRONG word %08X\n", h); std::exit(1);
    }
    for (const Late &l : late) Write(l);  // (a list has run when the CPU looks at it again)
    late.clear();
  }
} g_gpu;

namespace plume {
enum class RenderFormat { UNKNOWN, WORDS };
constexpr uint32_t RenderFormatSize(RenderFormat) { return 8; }
struct RenderTextureFlag { static constexpr uint32_t RENDER_TARGET = 1, DEPTH_TARGET = 2, STORAGE = 4, UNORDERED_ACCESS = 8; };
struct RenderTexture { virtual ~RenderTexture() = default; };
struct RenderCommandList { virtual ~RenderCommandList() = default; };
}
struct Texture : plume::RenderTexture { uint64_t texel[kTexels] = {}; };

namespace plume {
struct Deko3DTexture : Texture {
  struct { uint32_t width = kTexels, height = 1, flags = 1; RenderFormat format = RenderFormat::WORDS; } desc;
  DkImageType type = DkImageType_2D;
  bool valid = true;
  const Deko3DTexture *aliasOf = nullptr;
  std::unique_ptr<Deko3DTexture> rowAlias;
  uint32_t serial = 0;
  DkImageView defaultView() const { return {this}; }
};
struct Deko3DFramebuffer { uint32_t colorCount = 0; const Deko3DTexture *colorTextures[8] = {}; const Deko3DTexture *depthTexture = nullptr; bool hasDepth = false; };
struct Deko3DGraphicsPipeline { int number; };
struct Deko3DPipelineLayout { struct Range { uint32_t offset, size; }; std::vector<Range> pushRanges; };
struct Deko3DOptions { bool mergeBarriers = true, tiledCache = false; uint32_t tiledPasses = 0; } g_options;
const Deko3DOptions &Deko3DGetOptions() { return g_options; }
uint32_t g_deko3dAblate = 0, g_deko3dTrace = 0;
enum { Deko3DWhyBuffer = 32 };
constexpr uint32_t alignUp(uint32_t v, uint32_t a) { return (v + a - 1) & ~(a - 1); }
struct Deko3DImageAlloc {};
struct Deko3DDevice {
  int blocks = 0;
  DkMemBlock makeBlock(uint32_t size, uint32_t, const char *) {
    blocks++;
    g_memory.push_back(std::make_unique<Memory>(Memory{std::vector<uint8_t>(size, uint8_t(0xA5)), g_next_address}));
    g_next_address += size + 0x10000;
    return g_memory.back().get();
  }
  void retire(const Deko3DImageAlloc &, DkMemBlock) {}
};
@STATS@
struct Deko3DCommandList : RenderCommandList {
  Deko3DDevice *device = nullptr;
  DkCmdBuf cmd = nullptr;
  const Deko3DFramebuffer *framebuffer = nullptr;
  const Deko3DGraphicsPipeline *graphicsPipeline = nullptr;
  const Deko3DPipelineLayout *graphicsLayout = nullptr;
  uint32_t pushWords[64] = {};
  uint32_t viewportCount = 0, scissorCount = 0;
  uint16_t viewportsFlipped = 0;
  DkViewport viewports[16]{};
  DkScissor scissors[16]{};
  bool open = false;
  void *prePass = nullptr;
  const Deko3DTexture *condNext = nullptr;
  DkMemBlock condBlock = nullptr;
  uint64_t nextIndirect = 0;
  enum : uint8_t { kOwn = 1 };
  uint8_t ownWords = kOwn;
  enum : uint8_t { kDrawNews, kDrawSettled };
  uint8_t drawNews = 0, nextDraw = 0, restDraw = 0;
  bool markOver = false;
  enum NextDraw : uint8_t { @NEXT@ };
  DkBarrier pending = DkBarrier_None;
  void holdBarrier(DkBarrier mode, uint32_t, uint32_t) { pending = std::max(pending, mode); }
  void flushBarriers() { if (pending != DkBarrier_None) emitBarrier(pending, 0); }
  void emitBarrier(DkBarrier mode, uint32_t) {
    if (mode >= DkBarrier_Primitives) Put(cmd, [] { g_gpu.Arrive(true); });
    pending = DkBarrier_None;
  }
  template <class Draw> bool drawCounting(Draw &&, uint32_t, uint32_t) { return false; }
  template <class Draw> bool drawOver(Draw &&, uint32_t, uint32_t, uint32_t) { return false; }
  int32_t condEntry(uint32_t, uint32_t, uint32_t, uint32_t) { return -1; }
  void condMade(int32_t) {}
@MEMBERS@
  // ---- what plume_deko3d_commands.cpp does around it (that it calls the rules where this does: the test's part 4)
  void begin(CmdBuf &c) {
    cmd = &c; c.pos = c.words; c.end = c.words + sizeof(c.words) / 4; c.calls.clear();
    open = true; framebuffer = nullptr; nextDraw = kNextPlain; pending = DkBarrier_None;
    repeats.clear(); repeatAny = false;
    if (repeatUsed) repeatRead();
  }
  void end() { repeats.clear(); repeatAny = false; flushBarriers(); open = false; }
  void setFramebuffer(const Deko3DFramebuffer *f) {
    framebuffer = f;
    if (!f) return;
    if (repeatAny) repeatTargets(f);
    flushBarriers();
  }
  void clearTargets(uint64_t value) {
    flushBarriers();
    if (repeatAny) repeatCleared();
    const Deko3DFramebuffer *f = framebuffer;
    Put(cmd, [f, value] {
      if (!g_gpu.on) return;
      for (uint32_t i = 0; i < f->colorCount; i++) for (uint64_t &t : const_cast<Deko3DTexture *>(f->colorTextures[i])->texel) t = value;
      if (f->hasDepth) for (uint64_t &t : const_cast<Deko3DTexture *>(f->depthTexture)->texel) t = value + 1;
    });
  }
  void copyInto(const Deko3DTexture *t, uint64_t value) {
    if (repeatAny) repeatWritten(t);
    flushBarriers();
    Put(cmd, [t, value] { const_cast<Deko3DTexture *>(t)->texel[value % kTexels] = value; });
  }
  void drawInstanced(uint32_t vertices, uint32_t instances, uint32_t first, uint32_t first_instance);
  void drawIndexed(uint32_t indices);
};
static void censusDraw(Deko3DCommandList *, uint32_t, int) {}
static void censusAfter(Deko3DCommandList *) {}
static void writeDepthTest(Deko3DCommandList *, bool) {}
static void writeRasterizer(DkCmdBuf, bool) {}
static void Deko3DTraceToken(const char *) {}
static uint32_t *ownRoom(const Deko3DCommandList *l, uint32_t n) { return l->ownWords & Deko3DCommandList::kOwn ? words::Room(l->cmd, n) : nullptr; }
}
void dkCmdBufDraw(DkCmdBuf c, uint32_t p, uint32_t v, uint32_t i, uint32_t fv, uint32_t fi) { c->pos = plume::words::Draw(c->pos, p, v, i, fv, fi); }
void dkCmdBufDrawIndirect(DkCmdBuf, uint32_t, uint64_t) {}
void dkCmdBufReportCounter(DkCmdBuf c, DkCounter, uint64_t at) { if (at & 15) Check(false, "a report's place"); Put(c, [at] { g_gpu.Report(at); }); }
void dkCmdBufCopyImageToBuffer(DkCmdBuf c, const DkImageView *v, const DkImageRect *r, const DkCopyBuf *to, uint32_t) {
  const auto *t = static_cast<const plume::Deko3DTexture *>(v->image);
  Check(r->width == uint32_t(kTexels) && r->height == 1, "all of the texture read back");
  Put(c, [t, at = to->addr] { std::memcpy(AtAddress(at), t->texel, sizeof(t->texel)); });
}

namespace plume {
@OTHER@
  void Deko3DCommandList::drawInstanced(uint32_t vertices, uint32_t instances, uint32_t first, uint32_t first_instance) {
    flushBarriers();
    const uint32_t next = std::exchange(nextDraw, uint8_t(kNextPlain));  // noteDraw
    if (next) return drawOther(this, DkPrimitive_Triangles, next, vertices, instances, first, first_instance);
    dkCmdBufDraw(cmd, DkPrimitive_Triangles, vertices, instances, first, first_instance);
  }
  void Deko3DCommandList::drawIndexed(uint32_t indices) {  // (its own path: it knows nothing of a copy)
    flushBarriers();
    nextDraw = kNextPlain;
    dkCmdBufDraw(cmd, DkPrimitive_Triangles, indices, 1, 0, 0);
  }
@INL@
}
'''

PROGRAM = r'''
using namespace plume;
// What a draw does: 'seed' of the scene's draws says which texels it reaches; a copy's texels are a function of its source's and of its state.
struct Bound { const Deko3DFramebuffer *targets = nullptr; const Deko3DTexture *source = nullptr; uint64_t way = 0; uint32_t left = 0, right = kTexels; uint64_t seed = 0; bool unseen = false; };
Bound g_bound;
uint64_t Mix(uint64_t a, uint64_t b) { a ^= b * 0x9E3779B97F4A7C15ull; a ^= a >> 29; a *= 0xBF58476D1CE4E5B9ull; return a ^ a >> 32; }
int g_unseen_writes = 0;  // (part 3: a write that no sample tells of)
void DrawOne(const DrawPar &p) {
  if (!g_gpu.on) return;
  const Deko3DFramebuffer *f = g_bound.targets;
  for (uint32_t x = 0; x < uint32_t(kTexels); x++) {
    if (g_bound.source) {
      if (x < g_bound.left || x >= g_bound.right) continue;
      for (uint32_t i = 0; i < f->colorCount; i++)
        const_cast<Deko3DTexture *>(f->colorTextures[i])->texel[x] = Mix(g_bound.source->texel[x], g_bound.way + p.vertices * 7 + p.first_vertex);
    } else {
      const uint64_t r = Mix(g_bound.seed, x);
      if (g_bound.unseen || r % 3) continue;
      for (uint32_t i = 0; i < f->colorCount; i++) const_cast<Deko3DTexture *>(f->colorTextures[i])->texel[x] = Mix(r, 11 + i);
      if (f->hasDepth) const_cast<Deko3DTexture *>(f->depthTexture)->texel[x] = Mix(r, 7);
    }
    g_gpu.samples++;
  }
  if (g_unseen_writes && !g_bound.source && f->colorCount) const_cast<Deko3DTexture *>(f->colorTextures[0])->texel[0]++;
}

struct World {
  Deko3DTexture t[10];  // 0-1 a scene's colour and depth, 2 another target, 3-6 copies' targets, 7 of several samples, 8 written by shaders, 9 an alias
  Deko3DFramebuffer scene, other, both, single[10], pair;
  Deko3DPipelineLayout layout{{{0, 32}}}, longer{{{0, 96}}};
  Deko3DGraphicsPipeline pipelines[3]{{1}, {2}, {3}};
  Deko3DDevice device;
  Deko3DCommandList lists[2];
  std::unique_ptr<CmdBuf> buffers[2]{std::make_unique<CmdBuf>(), std::make_unique<CmdBuf>()};
  World() {
    for (int i = 0; i < 10; i++) {
      t[i].serial = 100 + i;
      for (int x = 0; x < kTexels; x++) t[i].texel[x] = Mix(i, x);
      single[i].colorCount = 1; single[i].colorTextures[0] = &t[i];
    }
    t[7].type = DkImageType_2DMS; t[8].desc.flags |= RenderTextureFlag::STORAGE; t[9].aliasOf = &t[0];
    scene.colorCount = 1; scene.colorTextures[0] = &t[0]; scene.depthTexture = &t[1]; scene.hasDepth = true;
    other.colorCount = 1; other.colorTextures[0] = &t[2];
    pair.colorCount = 2; pair.colorTextures[0] = &t[3]; pair.colorTextures[1] = &t[4];
    for (auto &l : lists) l.device = &device;
  }
};
struct Op { int kind; uint32_t a = 0, b = 0, c = 0; uint64_t seed = 0; };
enum { kScene, kOther, kDraw, kHidden, kCopy, kClear, kUpload, kDrawTarget, kNoCopy, kTwoDraws, kIndexed, kPair, kManyWindows, kKinds };

// A resolve as the renderer draws one. 'form': its state (the scissor, the constants, the pipeline, the viewport).
void Copy(Deko3DCommandList &l, World &w, uint32_t from, uint32_t to, uint32_t form, bool spoken, int how) {
  if (spoken) Deko3DRepeatCopyNext(&l, &w.t[from], &w.t[to]);
  l.holdBarrier(DkBarrier_Fragments, 0, 0);
  if (how != kNoCopy) {
    const Deko3DFramebuffer *f = how == kPair ? &w.pair : &w.single[to];
    l.setFramebuffer(f);
    l.viewportCount = 1;
    l.viewports[0] = {0, 0, form == 4 ? 5.0f : 6.0f, 1, 0, 1};
    l.scissorCount = 1;
    l.scissors[0] = form == 1 ? DkScissor{1, 0, 3, 1} : DkScissor{0, 0, uint32_t(kTexels), 1};
    l.graphicsLayout = form == 5 ? &w.longer : &w.layout;
    l.graphicsPipeline = &w.pipelines[form == 2];
    l.pushWords[5] = form == 3 ? 9 : 1;
    l.pushWords[40] = uint32_t(w.device.blocks) + form;  // (behind the layout's own: nothing the copy reads)
    Bound b;
    b.targets = f; b.source = &w.t[from];
    b.way = uint64_t(form == 2) << 20 | l.pushWords[5] | uint64_t(form == 4) << 24 | uint64_t(form == 5) << 25;
    b.left = l.scissors[0].x; b.right = l.scissors[0].x + l.scissors[0].width;
    Put(l.cmd, [b] { g_bound = b; });
    if (how == kIndexed) l.drawIndexed(3 + form);
    else l.drawInstanced(3, 1, form == 6 ? 3 : 0, 0);
    if (how == kTwoDraws) {
      b.source = &w.t[2];
      Put(l.cmd, [b] { g_bound = b; });
      l.drawInstanced(3, 1, 0, 0);
    }
  }
  if (spoken) Deko3DRepeatCopyNext(&l, nullptr, nullptr);
}

void Play(Deko3DCommandList &l, World &w, const Op &o, bool spoken) {
  switch (o.kind) {
  case kScene: l.setFramebuffer(&w.scene); break;
  case kOther: l.setFramebuffer(&w.other); break;
  case kDraw: case kHidden:
    if (l.framebuffer != &w.scene && l.framebuffer != &w.other) l.setFramebuffer(&w.scene);  // (the renderer binds a draw's targets behind a pass of its own)
    Put(l.cmd, [b = Bound{l.framebuffer, nullptr, 0, 0, kTexels, o.seed, o.kind == kHidden}] { g_bound = b; });
    if (o.a) l.drawIndexed(o.c); else l.drawInstanced(o.c, 1, 0, 0);
    break;
  case kCopy: case kNoCopy: case kTwoDraws: case kIndexed: case kPair: Copy(l, w, o.a, o.b, o.c, spoken, o.kind); break;
  case kClear: if (l.framebuffer) l.clearTargets(o.seed); break;
  case kUpload: l.copyInto(&w.t[o.b], o.seed); break;
  case kDrawTarget:
    l.setFramebuffer(&w.single[o.b]);
    Put(l.cmd, [b = Bound{&w.single[o.b], nullptr, 0, 0, kTexels, o.seed, false}] { g_bound = b; });
    l.drawInstanced(3, 1, 0, 0);
    break;
  case kManyWindows:  // more than a list has room for
    for (int i = 0; i < 40; i++) {
      Copy(l, w, 0, 3, 0, spoken, kCopy);
      l.setFramebuffer(&w.scene);
      Put(l.cmd, [b = Bound{&w.scene, nullptr, 0, 0, kTexels, o.seed + i, i % 3 != 0}] { g_bound = b; });
      l.drawInstanced(3, 1, 0, 0);
    }
    break;
  }
  *l.cmd->pos++ = kMark | 1;
}

std::vector<Op> Random(std::mt19937_64 &rng, uint32_t length) {
  std::vector<Op> ops;
  uint32_t from = 0, to = 3, form = 0;
  for (uint32_t i = 0; i < length; i++) {
    const uint32_t r = uint32_t(rng() % 100);
    Op o{kCopy, uint32_t(rng() % 4 == 0), 0, uint32_t(3 + rng() % 3), rng()};
    if (r < 12) o.kind = kScene;
    else if (r < 16) o.kind = kOther;
    else if (r < 22) o.kind = kDraw;
    else if (r < 48) o.kind = kHidden;
    else if (r < 88) {
      o.kind = r < 82 ? kCopy : r < 84 ? kNoCopy : r < 85 ? kTwoDraws : r < 86 ? kIndexed : r < 87 ? kPair : kCopy;
      if (rng() % 3 == 0) from = uint32_t(rng() % 20 == 0 ? 7 + rng() % 3 : rng() % 8 == 0 ? 3 + rng() % 4 : rng() % 3);
      if (rng() % 3 == 0) to = uint32_t(rng() % 25 == 0 ? 8 : 3 + rng() % 4);
      if (rng() % 6 == 0) form = uint32_t(rng() % 3 ? 0 : rng() % 7);
      if (from == to) to = to == 6 ? 3 : to + 1;
      if (o.kind == kPair) to = 3;
      if (from == to || (o.kind == kPair && from == 4)) from = 0;
      o.a = from; o.b = to; o.c = form;
    }
    else if (r < 91) o.kind = kClear;
    else if (r < 95) { o.kind = kUpload; o.b = uint32_t(rng() % 7); }
    else if (r < 99) { o.kind = kDrawTarget; o.b = uint32_t(3 + rng() % 4); }
    else o.kind = rng() % 8 ? kScene : kManyWindows;
    ops.push_back(o);
  }
  return ops;
}

struct Seen { std::vector<std::vector<uint64_t>> texels; };
void RunList(World &w, uint32_t which, const std::vector<Op> &ops, bool spoken, Seen &seen) {
  Deko3DCommandList &l = w.lists[which];
  l.begin(*w.buffers[which]);
  for (const Op &o : ops) Play(l, w, o, spoken);
  l.end();
  g_gpu.on = true;
  g_gpu.draw = DrawOne;
  g_gpu.Run(*w.buffers[which], [&](uint32_t) {
    std::vector<uint64_t> all;
    for (const Deko3DTexture &t : w.t) all.insert(all.end(), t.texel, t.texel + kTexels);
    seen.texels.push_back(all);
    Check(g_gpu.on, "a condition is left on behind a command");
  });
}
Deko3DRepeatStats Stats() { Deko3DRepeatStats s; Deko3DRepeatCopyStats(s); return s; }
Deko3DRepeatStats Since(const Deko3DRepeatStats &a) { Deko3DRepeatStats s = Stats(); for (uint32_t k = 0; k < Deko3DRepeatStats::kCount; k++) s.n[k] -= a.n[k]; return s; }

int main(int argc, char **argv) {
  const int cases = argc > 1 ? std::atoi(argv[1]) : 20000;
  g_quiet = argc > 2;
  using S = Deko3DRepeatStats;
  std::mt19937_64 rng(4331);
  uint64_t compared = 0, differ = 0;
  const S start = Stats();
  for (int c = 0; c < cases; c++) {
    World plain, spoken;
    for (auto &l : spoken.lists) l.ownWords = c % 50 != 49;
    g_options.mergeBarriers = c % 5 != 4;
    const int lists = 2 + int(rng() % 5);
    for (int k = 0; k < lists; k++) {
      const std::vector<Op> ops = Random(rng, 8 + uint32_t(rng() % 50));
      Seen a, b;
      const uint64_t counter = rng() % 3 ? g_gpu.samples : rng() % 4;  // (as if it had been set back: old counts may be the same again)
      g_gpu.lateness = 0; g_gpu.samples = counter;
      RunList(plain, k & 1, ops, false, a);
      g_gpu.lateness = c % 3 == 0 ? 5 : 0; g_gpu.samples = counter;
      RunList(spoken, k & 1, ops, true, b);
      Check(a.texels.size() == ops.size() && b.texels.size() == ops.size(), "every command run");
      compared += ops.size();
      bool same = a.texels == b.texels;
      differ += !same;
      if (!same && differ <= 3 && !g_quiet) std::printf("case %d list %d differs\n", c, k);
    }
    for (auto &l : spoken.lists) { l.begin(*spoken.buffers[0]); l.end(); }  // (the last windows read)
    g_memory.clear();
  }
  const S all = Since(start);
  Check(differ == 0, "all textures the same after every command");
  Check(all.n[S::kWrong] == 0, "no copy left out although samples passed");
  Check(all.n[S::kLeftOut] > uint64_t(cases) / 4 && all.n[S::kAsked] > all.n[S::kNothing] + uint64_t(cases) / 20 && all.n[S::kLeftOut] < all.n[S::kNothing],
        "copies left out, copies made for what was drawn, copies made because the count came late");

  // 2. The game's own case.
  const auto game = [&](bool seen, uint32_t lists, S &got) {
    World w;
    g_options.mergeBarriers = true; g_gpu.lateness = 0;
    const S before = Stats();
    for (uint32_t k = 0; k < lists; k++) {
      Seen s;
      RunList(w, k & 1, {{kScene}, {kDraw, 0, 0, 5, 77 + k}, {kDraw, 1, 0, 5, 99 + k}, {kCopy, 1, 3}, {kCopy, 0, 4}, {kScene}, {kHidden, 0, 0, 50}, {seen ? kDraw : kHidden, 1, 0, 60, 4},
                         {kCopy, 1, 3}, {kCopy, 0, 4}, {kScene}, {kHidden, 0, 0, 5}, {kCopy, 1, 3}, {kCopy, 0, 4}, {kScene}, {kDraw, 0, 0, 5, 3 * k}}, true, s);
    }
    for (auto &l : w.lists) { l.begin(*w.buffers[0]); l.end(); }
    got = Since(before);
    return w.device.blocks;
  };
  S hidden, seen;
  Check(game(false, 10, hidden) == 2, "one page a list");
  game(true, 10, seen);
  Check(hidden.n[S::kAsked] == 40 && hidden.n[S::kNothing] == 40 && hidden.n[S::kLeftOut] == 40 && hidden.n[S::kWindows] == 30, "nothing in between: the later two pairs left out in each list");
  Check(seen.n[S::kAsked] == 40 && seen.n[S::kNothing] == 20 && seen.n[S::kLeftOut] == 20, "something in between: that pair made, the one behind it left out");

  // 3. The check.
  Deko3DSetRepeatCopyCheck(true);
  S checked, noticed;
  game(false, 100, checked);
  g_unseen_writes = 1;
  game(false, 100, noticed);
  g_unseen_writes = 0;
  Deko3DSetRepeatCopyCheck(false);
  Check(checked.n[S::kCompared] >= 20 && checked.n[S::kDiffer] == 0 && checked.n[S::kChecked] >= checked.n[S::kCompared] && checked.n[S::kFlat] == 0, "the check compares and finds nothing");
  Check(checked.n[S::kLeftOut] > 100, "the other copies are left out with the check on");
  Check(noticed.n[S::kDiffer] > 5, "the check notices a source written without a sample");

  if (!g_quiet)
    std::printf("%d cases, the textures looked at after %llu commands, %llu lists differ; %llu windows, %llu copies left to the counts, %llu of them with nothing "
                "drawn, %llu left out, %llu wrongly; the check: %llu compared, %llu differ, with a write unseen %llu\n", cases, (unsigned long long)compared,
                (unsigned long long)differ, (unsigned long long)all.n[S::kWindows], (unsigned long long)all.n[S::kAsked], (unsigned long long)all.n[S::kNothing],
                (unsigned long long)all.n[S::kLeftOut], (unsigned long long)all.n[S::kWrong], (unsigned long long)checked.n[S::kCompared],
                (unsigned long long)checked.n[S::kDiffer], (unsigned long long)noticed.n[S::kDiffer]);
  return g_fail ? 1 : 0;
}
'''


def members(header):
    """The class's fields and functions for this, and the statistics, as plume_deko3d.h declares them."""
    a = header.index('        bool repeatAny = false;\n')
    b = header.index('uint32_t startInstance);\n', header.index('bool repeatDraw(', a)) + len('uint32_t startInstance);\n')
    return header[a:b]


def build(files):
    header = files['plume_deko3d.h']
    stats = header[header.index('    struct Deko3DRepeatStats {'):header.index('    void Deko3DSetRepeatCopyCheck(bool on);\n')] + '    void Deko3DSetRepeatCopyCheck(bool on);\n'
    names = re.search(r'enum NextDraw : uint8_t \{ (kNextPlain[^}]*?) \};', header).group(1)
    text = STAND_IN.replace('@STATS@', stats).replace('@MEMBERS@', members(header)).replace('@NEXT@', names)
    text = text.replace('@OTHER@', function(files['plume_deko3d_commands.cpp'], 'static void drawOther(')).replace('@INL@', files['plume_deko3d_repeat.inl'])
    return text + PROGRAM


def hooks(commands):
    """Part 4: what is missing in plume_deko3d_commands.cpp."""
    wrong = []

    def inside(name, *parts):
        body = function(commands, name)
        at = -1
        for part in parts:
            to = body.find(part, at + 1)
            if to < 0:
                return wrong.append('%s: %s' % (name, part))
            at = to
    inside('void Deko3DCommandList::setFramebuffer(', 'framebuffer = f;', 'if (repeatAny) [[unlikely]]\n            repeatTargets(f);', 'o.sameTargetsKept', 'bindTargets(f);')
    inside('void Deko3DCommandList::clearScissor(', 'if (repeatAny) [[unlikely]]\n            repeatCleared();')
    inside('void Deko3DCommandList::clearColorNow(', 'clearScissor(', 'dkCmdBufClearColorFloat(')
    inside('void Deko3DCommandList::coverIs(', 'clearScissor(', 'dkCmdBufClearColorFloat(')  # port 2283
    inside('void Deko3DCommandList::clearDepthStencilNow(', 'clearScissor(', 'dkCmdBufClearDepthStencil(')
    inside('void Deko3DCommandList::sendSunkAlone(', 'if (repeatAny) [[unlikely]]\n            repeatWritten(t);', 'dkCmdBufBindRenderTargets(', 'dkCmdBufClear')
    inside('bool Deko3DCommandList::useTextures(', 'if (repeatAny) [[unlikely]]\n            repeatWritten(d);')
    inside('void Deko3DCommandList::discardTexture(', 'if (repeatAny) [[unlikely]]\n            repeatWritten(t);', 'dkCmdBufBindRenderTargets(')
    inside('void Deko3DCommandList::begin()', 'repeats.clear();', 'repeatAny = false;', 'if (repeatUsed)\n            repeatRead();')
    inside('void Deko3DCommandList::end()', 'repeats.clear();', 'repeatAny = false;', 'dkCmdBufFinishList(')
    inside('Deko3DCommandList::~Deko3DCommandList()', 'dkQueueWaitIdle(', 'repeatBlock, repeatCheckBlock')
    for name in ('copyTextureRegion', 'copyTexture', 'resolveTexture', 'resolveTextureLayer', 'resolveTextureRegion', 'blitScaled'):
        inside('void Deko3DCommandList::%s(' % name, 'useTextures(')
    # Every other place that writes an image: known, and each of them one of the above, a decompression (no texel changes), the poison of port 1174
    # (its key and this one are not used together: DrawHandedResolveLocked returns before) or the start's own tests.
    known = {'dkCmdBufCopyBufferToImage(': 1, 'dkCmdBufCopyImage(': 2, 'dkCmdBufResolveImage(': 1, 'dkCmdBufBlitImage(': 2, 'dkCmdBufClearColorFloat(': 6,
             'dkCmdBufClearDepthStencil(': 4}
    code = re.sub(r'//[^\n]*', '', commands)
    for call, count in known.items():
        if code.count(call) != count:
            wrong.append('%s: %d places, %d known' % (call, code.count(call), count))
    return wrong


# (file, what is there, what is there instead)
FAULTS = [
    ('plume_deko3d_repeat_copies.h', 'if (ids[i] != to) {', 'if (false) {'),
    ('plume_deko3d_repeat_copies.h', 'if (copies[i].to == id || (sources && copies[i].from == id))', 'if (copies[i].to == id)'),
    ('plume_deko3d_repeat_copies.h', 'return c && c->way == way;', 'return c != nullptr;'),
    ('plume_deko3d_repeat_copies.h', '        if (again && counted)', '        if (false)'),
    ('plume_deko3d_repeat_copies.h', '        before.drop(to, false);\n        if (made.count', '        if (made.count'),
    ('plume_deko3d_repeat_copies.h', '            made.count = 0;\n            counted = false;', '            made.count = 0;'),
    ('plume_deko3d_repeat_copies.h', 'reports[2 * k] = k & 1 ? ~uint64_t(0) : 0;', 'reports[2 * k] = 0;'),
    ('plume_deko3d_repeat_copies.h', 'if (copies[i].from == from && copies[i].to == to)', 'if (copies[i].to == to)'),
    ('plume_deko3d_repeat_copies.h', '        before.drop(t, true);\n    }', '    }'),
    ('plume_deko3d_words.h', 'w[3] = 4;\n        return w + 4;', 'w[3] = 3;\n        return w + 4;'),
    ('plume_deko3d_words.h', '*w = Value(0x556, 1);', '*w = Value(0x556, 4);'),
    ('plume_deko3d_repeat.inl', 'words::DrawIfDiffer(w, repeatAddress(this, 0))', 'words::DrawIfDiffer(w, repeatAddress(this, 1))'),
    ('plume_deko3d_repeat.inl', '                reportRepeat(this, 0);\n', ''),
    ('plume_deko3d_repeat.inl', '            reportRepeat(cl, 1);\n', '            reportRepeat(cl, 0);\n'),
    ('plume_deko3d_repeat.inl', 'cl->holdBarrier(DkBarrier_Primitives, 0, Deko3DWhyBuffer);', ''),
    ('plume_deko3d_repeat.inl', 'f->colorCount != 1 ||', ''),
    ('plume_deko3d_repeat.inl', '        nextDraw = kNextRepeat;  // (a second', '        // (a second'),
    ('plume_deko3d_repeat.inl', '            if (cl->repeats.to)\n                cl->repeats.clear();\n', ''),
    ('plume_deko3d_repeat.inl', '            repeats.clear();  // (as in Deko3DRepeatCopyNext)\n', '            repeats.none();\n'),
    ('plume_deko3d_repeat.inl', '        memcpy(way.push, ', '        if (false) memcpy(way.push, '),
    ('plume_deko3d_repeat.inl', '        memcpy(way.scissor, scissor, sizeof(scissor));\n', ''),
    ('plume_deko3d_repeat.inl', '        memcpy(way.viewport, viewport, sizeof(viewport));\n', ''),
    ('plume_deko3d_repeat.inl', 'return repeatBlock && repeatUsed < RepeatWindows;', 'return repeatBlock && (repeatUsed < RepeatWindows || (repeatUsed = 1));'),
    ('plume_deko3d_repeat.inl', 'if (f && f->hasDepth)\n            repeatWritten(f->depthTexture);', ''),
    ('plume_deko3d_repeat.inl', '            Deko3DResetRepeats(repeatReports(this, w));\n        }\n        repeatUsed = 0;', '        }\n        repeatUsed = 0;'),
    ('plume_deko3d_repeat.inl', '                repeatReadBack(this, t, 0);\n', ''),
    ('plume_deko3d_commands.cpp', 'next != Deko3DCommandList::kNextRepeat || !cl->repeatDraw(prim,', 'next == Deko3DCommandList::kNextRepeat || !cl->repeatDraw(prim,'),
]
HOOK_FAULTS = [
    ('        if (repeatAny) [[unlikely]]\n            repeatTargets(f);\n', ''),
    ('        if (repeatAny) [[unlikely]]\n            repeatCleared();\n', ''),
    ('        if (repeatAny) [[unlikely]]\n            repeatWritten(d);\n', ''),
    ('        if (repeatAny) [[unlikely]]\n            repeatWritten(t);\n        const bool depth', '        const bool depth'),
    ('        if (repeatAny) [[unlikely]]\n            repeatWritten(t);\n        if (g_deko3dTrace)', '        if (g_deko3dTrace)'),
    ('        repeats.clear();  // (plume_deko3d_repeat.inl)\n', ''),
]


def main():
    clang = next((c for c in ('C:/devkitPro/msys2/clang64/bin/clang++.exe', shutil.which('clang++'), shutil.which('g++')) if c and os.path.exists(c)), None)
    if not clang:
        print('SKIPPED: no host C++ compiler')
        return 0
    files = {n: read(n) for n in ('plume_deko3d.h', 'plume_deko3d_commands.cpp', 'plume_deko3d_words.h', 'plume_deko3d_repeat_copies.h', 'plume_deko3d_repeat.inl')}
    env = dict(os.environ, PATH=os.path.dirname(clang) + os.pathsep + os.environ['PATH'])
    ok = True
    with tempfile.TemporaryDirectory() as tmp:
        def run(number, files, cases, quiet):
            """(compiled, the test's answer)"""
            folder = os.path.join(tmp, str(number))
            os.mkdir(folder)
            for name in ('plume_deko3d_words.h', 'plume_deko3d_repeat_copies.h'):
                open(os.path.join(folder, name), 'w', encoding='utf-8').write(files[name])
            source, program = os.path.join(folder, 'test.cpp'), os.path.join(folder, 'test.exe')
            open(source, 'w', encoding='utf-8').write(build(files))
            made = subprocess.run([clang, '-std=c++2b', '-O1', '-w', '-I', folder, '-I', PLUME, source, '-o', program], capture_output=True, text=True, env=env)
            if made.returncode:
                return False, made.stderr[:3000]
            try:
                done = subprocess.run([program, str(cases)] + (['quiet'] if quiet else []), capture_output=True, text=True, env=env, timeout=600)
            except subprocess.TimeoutExpired:
                return True, None
            return True, (done.returncode, done.stdout)
        compiled, answer = run('as it is', files, 20000, False)
        if not compiled or answer is None:
            print('WRONG: does not compile:\n%s' % answer)
            return 1
        print(answer[1].rstrip())
        ok = answer[0] == 0
        missing = hooks(files['plume_deko3d_commands.cpp'])
        for m in missing:
            print('WRONG: plume_deko3d_commands.cpp,', m)
        ok = ok and not missing

        def broken(k):
            name, was, instead = FAULTS[k]
            if files[name].count(was) != 1:
                return 'WRONG: fault %d is not in %s once' % (k, name)
            compiled, answer = run('fault %d' % k, dict(files, **{name: files[name].replace(was, instead)}), 4000, True)
            if not compiled:
                return 'WRONG: fault %d does not compile:\n%s' % (k, answer)
            return '' if answer is None or answer[0] else 'WRONG: not noticed: %s: %r' % (name, was)
        with ThreadPoolExecutor(4) as pool:
            for said in pool.map(broken, range(len(FAULTS))):
                if said:
                    print(said)
                    ok = False
        commands = files['plume_deko3d_commands.cpp']
        for was, instead in HOOK_FAULTS:
            if commands.count(was) != 1:
                print('WRONG: not there once: %r' % was)
                ok = False
            elif not hooks(commands.replace(was, instead)):
                print('WRONG: not noticed: %r' % was)
                ok = False
    print('%d faults planted%s' % (len(FAULTS) + len(HOOK_FAULTS), ', all noticed' if ok else ''))
    print('ALL OK' if ok else 'FAILED')
    return 0 if ok else 1


if __name__ == '__main__':
    sys.exit(main())
