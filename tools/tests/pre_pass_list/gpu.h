// A small GPU behind deko3d's calls (port 2173's test). The calls write words into the command memory plume gives them, next to those plume writes
// there itself; a submitted list runs in order: registers, constants, a depth, a stencil and colours of 64 by 32 pixels, the samples passed.
// A draw's pixels and its depth come out of everything its vertex shader is given: with a stale constant it lies elsewhere.
#pragma once
#include <deko3d.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <string>
#include <unordered_map>
#include <vector>
#include "plume_deko3d_words.h"
namespace gpu {
constexpr uint32_t kWide = 64, kHigh = 32, kPixels = kWide * kHigh, kWeight = 4;  // (samples a pixel counts for)
[[noreturn]] inline void Bad(const char *what, uint32_t a = 0, uint32_t b = 0) { printf("the stand-in GPU: %s (%08X %08X)\n", what, a, b); fflush(stdout); abort(); }
inline uint64_t Mix(uint64_t h, uint64_t v) { h = (h ^ v) * 0x9E3779B97F4A7C15ull; return h ^ h >> 29; }

// ---- memory
struct Block { std::vector<uint32_t> mem; uint64_t gpu; uint32_t size; };
inline std::vector<Block *> blocks;
inline uint64_t nextAt[3] = {0x1000000, 0x4000000000, 0x5000000000};  // (the test's, command memory, the pre-pass's: none moves another)
inline Block *Make(uint32_t size, int kind) {
    Block *b = new Block; b->mem.assign(size / 4 + 1, 0); b->gpu = nextAt[kind]; b->size = size; nextAt[kind] += (size + 0xFFFFFull) & ~0xFFFFFull; blocks.push_back(b); return b;
}
inline Block *B(DkMemBlock m) { return reinterpret_cast<Block *>(m); }
inline uint32_t *At(uint64_t a) { for (Block *b : blocks) if (a >= b->gpu && a < b->gpu + b->size) return &b->mem[(a - b->gpu) / 4]; return nullptr; }

// ---- recording: words of type 7 stand for the calls plume does not write itself
enum Op : uint32_t { kTargets, kShader, kRaster, kMsaa, kColor, kColorWrite, kBlend, kDepth, kStencil, kBias, kSampleMask, kBlendConst, kRestart, kTile, kDescriptors,
                     kStates, kClearColor, kClearDepth, kResolveDepth, kReport, kDispatch, kCopy, kLook, kOps };
struct Piece { std::vector<std::pair<const uint32_t *, const uint32_t *>> spans; bool aside = false; };
struct Cmd { uint8_t pad[112]; uint32_t *pos, *end; DkCmdBufAddMemFunc add; void *user; uint32_t *from; Piece piece; bool capture; };
static_assert(offsetof(Cmd, pos) == 112);
inline std::vector<Piece> pieces(1);
inline const Cmd *asideCmd = nullptr;  // (null: ask Aside)
inline bool (*Aside)(const Cmd *) = nullptr;
inline Cmd *C(DkCmdBuf c) { return reinterpret_cast<Cmd *>(c); }
inline void Close(Cmd *c) { if (c->pos != c->from) c->piece.spans.push_back({c->from, c->pos}); c->from = c->pos; }
inline uint32_t *Space(DkCmdBuf o, uint32_t n) { Cmd *c = C(o); if (c->pos + n >= c->end) { if (c->capture || !c->add) Bad("no room"); c->add(c->user, o, n * 4 + 4); if (c->pos + n >= c->end) Bad("still no room"); } return c->pos; }
inline void Put(DkCmdBuf o, uint32_t op, const void *data, uint32_t bytes) { const uint32_t n = (bytes + 3) / 4; uint32_t *w = Space(o, n + 1); w[0] = 7u << 29 | op << 16 | n; if (n) { w[n] = 0; memcpy(w + 1, data, bytes); } C(o)->pos = w + 1 + n; }
template <class... A> void Say(DkCmdBuf o, uint32_t op, A... a) { const uint32_t v[] = {uint32_t(a)..., 0}; Put(o, op, v, sizeof...(a) * 4); }
template <class F> void Words(DkCmdBuf o, uint32_t room, F f) { uint32_t *w = Space(o, room); C(o)->pos = f(w); }

// ---- running
struct Use { uint32_t ubo = 0, ssbo = 0; bool kills = false, early = false, depth = false; uint32_t channels = 0; };
inline Use uses[64];                      // by the shader's number: 0-15 vertex, 16-23 geometry, 24-63 pixel
struct Image { uint32_t color[4][kPixels] = {}; float depth[kPixels] = {}; uint8_t stencil[kPixels] = {}; uint32_t has = 15; };
inline std::map<uint32_t, Image> images;
struct Drawn { uint64_t name, vertex, whole; uint64_t part[12]; };  // (part: of what, to name what differs)
inline std::vector<Drawn> drawn, before;  // the view's draws, the asides'
inline std::vector<uint64_t> seen;        // what anything that looks finds
inline uint64_t shaded = 0;               // pixel shaders run
struct State {
    std::map<uint32_t, std::vector<uint32_t>> said;
    std::map<uint32_t, uint32_t> regs;
    uint32_t shader[5] = {~0u, ~0u, ~0u, ~0u, ~0u};
    uint32_t cb[4] = {}, driver[1024] = {}, at = 0;
    bool toDriver = false;
    struct { uint64_t a = 0; uint32_t n = 0; } ubo[5][32];
    std::unordered_map<uint64_t, uint32_t> constants;
    uint64_t samples = 0;
    uint32_t base = 0, idBase = 0, instance = 0, first = 0, prim = ~0u;  // the registers of a draw (banjo-nx, 2026-12-30: words::PlainDraws)
} now;
inline FILE *kept = nullptr;  // every word run is written here (tools/tests/plain_draws_test.py): a list's count, its words
inline uint32_t Constant(uint64_t a) { const auto i = now.constants.find(a); if (i != now.constants.end()) return i->second; const uint32_t *p = At(a); return p ? *p : 0u; }
inline uint32_t Reg(uint32_t m) { const auto i = now.regs.find(m); return i == now.regs.end() ? 0xD7D7D7D7u : i->second; }
inline float Real(uint32_t m) { const uint32_t v = Reg(m); float f; memcpy(&f, &v, 4); return f; }
template <class T> T Said(uint32_t op) { T t{}; const auto &v = now.said[op]; memcpy(static_cast<void *>(&t), v.data(), std::min(sizeof(t), v.size() * 4)); return t; }
inline uint64_t SaidHash(uint32_t op) { uint64_t h = op + 77; for (uint32_t v : now.said[op]) h = Mix(h, v); return h; }
inline uint64_t PictureHash(uint32_t id) {
    const Image &i = images[id]; uint64_t h = id;
    for (uint32_t c = 0; c < 4; c++) if (i.has >> c & 1) for (uint32_t v : i.color[c]) h = Mix(h, v);
    for (uint32_t p = 0; p < kPixels; p++) { uint32_t v; memcpy(&v, &i.depth[p], 4); h = Mix(h, uint64_t(v) << 8 | i.stencil[p]); }
    return h;
}
inline bool Compares(uint32_t op, float a, float b) { switch (op) { case DkCompareOp_Never: return false; case DkCompareOp_Less: return a < b; case DkCompareOp_Equal: return a == b; case DkCompareOp_Lequal: return a <= b; case DkCompareOp_Greater: return a > b; case DkCompareOp_NotEqual: return a != b; case DkCompareOp_Gequal: return a >= b; default: return true; } }
struct Rect { int x0 = 0, y0 = 0, x1 = int(kWide), y1 = int(kHigh); void Cut(int a, int b, int c, int d) { x0 = std::max(x0, a); y0 = std::max(y0, b); x1 = std::min(x1, c); y1 = std::min(y1, d); } };
inline Rect Scissor() { Rect r; r.Cut(Reg(0x381) & 0xFFFF, Reg(0x382) & 0xFFFF, Reg(0x381) >> 16, Reg(0x382) >> 16); return r; }

inline void Draw(bool aside, bool indexed, uint32_t prim, uint32_t count, uint32_t instances, uint32_t first, int32_t base, uint32_t firstInstance) {
    const auto &t = now.said[kTargets];
    if (t.empty()) Bad("a draw without targets");
    const uint32_t colours = t[0], vs = now.shader[0], gs = now.shader[3], ps = now.shader[4];
    if (vs >= 16) Bad("a draw without its vertex shader", vs);
    const uint64_t name = Mix(Mix(Mix(Mix(prim, count), first), indexed), uint64_t(instances) << 32 ^ uint32_t(base) ^ firstInstance);
    // Everything in front of the rasterizer.
    uint64_t v = Mix(name, vs);
    for (uint32_t m = 0x458; m < 0x478; m++) v = Mix(v, Reg(m));
    for (uint32_t s = 0; s < 16; s++) if (Reg(0x700 + 4 * s) & 0x1000) {
        const bool divided = Reg(0x620 + s) != 0;
        for (uint32_t m : {0x700 + 4 * s, 0x701 + 4 * s, 0x702 + 4 * s, 0x620 + s, 0x7C0 + 2 * s, 0x7C1 + 2 * s}) v = Mix(v, Reg(m));
        if (divided) v = Mix(v, Reg(0x703 + 4 * s));
    }
    if (indexed) for (uint32_t m : {0x5F2u, 0x5F3u, 0x5F6u}) v = Mix(v, Reg(m));
    if (indexed) v = Mix(v, SaidHash(kRestart));
    uint64_t c = 1;  // its constants
    for (uint32_t s = 0; s < 16; s++) {
        if (uses[vs].ubo >> s & 1) for (uint32_t k = 0; k < now.ubo[0][s].n / 4; k++) c = Mix(c, Constant(now.ubo[0][s].a + 4 * k));
        if (uses[vs].ssbo >> s & 1) for (uint32_t k = 0; k < 3; k++) c = Mix(c, now.driver[44 + 4 * s + k]);
    }
    v = Mix(v, c); v = Mix(v, SaidHash(kRaster)); v = Mix(v, SaidHash(kMsaa)); v = Mix(v, SaidHash(kSampleMask)); v = Mix(v, SaidHash(kBias));
    for (uint32_t m = 0x280; m < 0x286; m++) v = Mix(v, Reg(m));
    for (uint32_t m = 0x300; m < 0x304; m++) v = Mix(v, Reg(m));
    v = Mix(v, Reg(0x381)); v = Mix(v, Reg(0x382)); v = Mix(v, Reg(0x544));
    // Everything behind it.
    uint64_t w = v;
    if (gs != ~0u) for (uint32_t s = 0; s < 16; s++) if (uses[gs].ubo >> s & 1) for (uint32_t k = 0; k < now.ubo[3][s].n / 4; k++) w = Mix(w, Constant(now.ubo[3][s].a + 4 * k));
    uint64_t p = ps;
    if (ps != ~0u) {
        for (uint32_t s = 0; s < 16; s++) if (uses[ps].ubo >> s & 1) for (uint32_t k = 0; k < now.ubo[4][s].n / 4; k++) p = Mix(p, Constant(now.ubo[4][s].a + 4 * k));
        for (uint32_t s = 0; s < 16; s++) if (uses[ps].ssbo >> s & 1) for (uint32_t k = 0; k < 3; k++) p = Mix(p, now.driver[4 * 104 + 44 + 4 * s + k]);
    }
    w = Mix(Mix(w, p), gs);
    for (uint32_t op : {uint32_t(kTargets), uint32_t(kColor), uint32_t(kColorWrite), uint32_t(kBlend), uint32_t(kDepth), uint32_t(kStencil), uint32_t(kBlendConst), uint32_t(kTile), uint32_t(kStates)}) w = Mix(w, SaidHash(op));
    uint64_t inputs = 1, view = 1;
    for (uint32_t m = 0x458; m < 0x478; m++) inputs = Mix(inputs, Reg(m));
    for (uint32_t m : {0x280u, 0x281u, 0x282u, 0x283u, 0x284u, 0x285u, 0x300u, 0x301u, 0x302u, 0x303u, 0x381u, 0x382u, 0x544u}) view = Mix(view, Reg(m));
    (aside ? before : drawn).push_back({name, v, w, {vs, c, SaidHash(kRaster) ^ SaidHash(kMsaa) << 1, SaidHash(kBias), SaidHash(kSampleMask), inputs, view, p, SaidHash(kTargets), SaidHash(kColor) ^ SaidHash(kColorWrite) << 1 ^ SaidHash(kBlend) << 2, SaidHash(kDepth) ^ SaidHash(kStencil) << 1, SaidHash(kBlendConst) ^ SaidHash(kTile) << 1 ^ SaidHash(kStates) << 2}});
    // Its pixels: a box of its own; its depth: a few levels, so that many are equal, by the constants.
    const uint64_t h = Mix(Mix(name, vs), SaidHash(kRaster));
    const int wide = 6 + int(h >> 8 & 63), high = 4 + int(h >> 16 & 31);
    Rect r = Scissor(); const int x = int(h >> 24 & 63) - 16, y = int(h >> 32 & 31) - 8; r.Cut(x, y, x + wide, y + high);
    r.Cut(int(Reg(0x300) & 0xFFFF), int(Reg(0x301) & 0xFFFF), int((Reg(0x300) & 0xFFFF) + (Reg(0x300) >> 16)), int((Reg(0x301) & 0xFFFF) + (Reg(0x301) >> 16)));
    const auto bias = Said<std::array<float, 3>>(kBias);
    const float range = Real(0x282), nearZ = Real(0x285), z = nearZ + range * (float(1 + (v >> 20) % 24) / 32.0f) + bias[0] / 256.0f;
    const auto d = Said<DkDepthStencilState>(kDepth); const auto write = Said<DkColorWriteState>(kColorWrite); const auto color = Said<DkColorState>(kColor);
    const auto msaa = Said<DkMultisampleState>(kMsaa); const auto &st = now.said[kStencil];
    const bool kills = ps != ~0u && (uses[ps].kills || color.alphaCompareOp != DkCompareOp_Always || msaa.alphaToCoverageEnable), early = ps != ~0u && uses[ps].early;
    Image *const depth = t[1 + 8] != ~0u ? &images[t[1 + 8]] : nullptr;
    for (int py = r.y0; py < r.y1; py++) for (int px = r.x0; px < r.x1; px++) {
        const uint32_t at = py * kWide + px;
        const bool killed = kills && Mix(p, at) % 3 == 0;
        if (killed && !early) continue;
        float mine = z + float((px >> 3 ^ py >> 2) & 1) / 64.0f;
        if (ps != ~0u && uses[ps].depth) mine = float(Mix(p, at / 8) % 32) / 32.0f;
        const auto kept = [&](uint32_t op) { if (op == DkStencilOp_Replace && st.size() >= 3) depth->stencil[at] = uint8_t((depth->stencil[at] & ~st[0]) | (st[1] & st[0])); };
        if (depth && d.stencilTestEnable && st.size() >= 3 && !Compares(d.stencilFrontCompareOp, float(st[1] & st[2]), float(depth->stencil[at] & st[2]))) { kept(d.stencilFrontFailOp); continue; }
        if (depth && d.depthTestEnable && !Compares(d.depthCompareOp, mine, depth->depth[at])) { if (d.stencilTestEnable) kept(d.stencilFrontDepthFailOp); continue; }
        now.samples += kWeight;
        if (depth && d.stencilTestEnable) kept(d.stencilFrontPassOp);
        if (depth && d.depthTestEnable && d.depthWriteEnable) depth->depth[at] = mine;
        if (ps != ~0u) shaded++;
        if (killed || ps == ~0u) continue;
        for (uint32_t i = 0; i < colours; i++) if (t[1 + i] != ~0u) {
            Image &to = images[t[1 + i]];
            for (uint32_t k = 0; k < 4; k++) if (write.masks >> (4 * i + k) & 1 & to.has >> k) {
                const uint32_t value = uses[ps].channels >> (4 * i + k) & 1 ? uint32_t(Mix(Mix(p, name), at * 4 + k)) : 0xBADu;
                to.color[k][at] = color.blendEnableMask >> i & 1 ? to.color[k][at] * 31 + value : value;
            }
        }
    }
}
inline void Tell(uint32_t op, const uint32_t *v, uint32_t n) {
    const auto &t = now.said[kTargets];
    switch (op) {
    case kClearColor: { const uint32_t id = t.at(1 + v[0]); if (id == ~0u) return; Image &i = images[id]; const Rect r = Scissor(); for (int y = r.y0; y < r.y1; y++) for (int x = r.x0; x < r.x1; x++) for (uint32_t k = 0; k < 4; k++) if (v[1] >> k & 1) i.color[k][y * kWide + x] = v[2 + k]; return; }
    case kClearDepth: { const uint32_t id = t.at(1 + 8); if (id == ~0u) return; Image &i = images[id]; const Rect r = Scissor(); float z; memcpy(&z, &v[1], 4); for (int y = r.y0; y < r.y1; y++) for (int x = r.x0; x < r.x1; x++) { const uint32_t at = y * kWide + x; if (v[0]) i.depth[at] = z; i.stencil[at] = uint8_t((i.stencil[at] & ~v[2]) | (v[3] & v[2])); } return; }
    case kReport: { uint32_t *p = At(uint64_t(v[1]) << 32 | v[2]); if (!p) Bad("a report into nothing"); const uint64_t both[2] = {v[0] == DkCounter_SamplesPassed ? now.samples : 0, 1}; memcpy(p, both, 16); return; }
    case kDispatch: case kCopy: for (auto &i : images) seen.push_back(PictureHash(i.first)); return;  // (whatever it reads)
    case kLook: seen.push_back(PictureHash(v[0])); return;
    case kResolveDepth: return;
    case kShader: now.shader[v[0]] = v[1]; return;
    default: now.said[op].assign(v, v + n);
    }
}
// What deko3d's programs leave behind a draw (plain_draws_test.py runs the programs themselves).
inline void AfterProgram(bool indexed, uint32_t instances, uint32_t firstInstance) {
    if (!indexed && (now.base | now.idBase)) Bad("a draw of arrays with a base vertex left in the registers", now.base, now.idBase);
    if (!instances) return;
    if (indexed) now.base = now.idBase = 0;
    now.instance = firstInstance;
}
inline void Write(bool aside, uint32_t m, uint32_t v) {
    switch (m) {
    case 0x50D: now.base = v; return;
    case 0x446: now.idBase = v; return;
    case 0x50E: now.instance = v; return;
    case 0x5F7: now.first = v; return;
    case 0x586: if (now.prim != ~0u) Bad("a draw begun in another"); now.prim = v; return;
    case 0x585: if (now.prim == ~0u) Bad("an end of no draw"); now.prim = ~0u; return;
    case 0x5F8:
        if (now.prim == ~0u || now.base != now.idBase) Bad("a plain draw without its beginning, or with one base only", now.base, now.idBase);
        Draw(aside, true, now.prim, v, 1, now.first, int32_t(now.base), now.instance); return;
    }
    if (m == 0x8E0 || m == 0x8E1 || m == 0x8E2 || m == 0x8E3) { now.cb[m - 0x8E0] = v; now.toDriver = false; return; }
    if (m == 0x8E4) {
        if (now.toDriver) { if (now.at >= 1024) Bad("the driver's constants"); now.driver[now.at++] = v; return; }
        now.constants[(uint64_t(now.cb[1]) << 32 | now.cb[2]) + now.cb[3]] = v; now.cb[3] += 4; return;
    }
    if (m == 0xE06) { now.toDriver = true; now.at = v; return; }
    if (m >= 0x904 && m <= 0x924 && m % 8 == 4) { auto &u = now.ubo[(m - 0x904) / 8][(v >> 4) & 31]; (void)u; auto &to = now.ubo[(m - 0x904) / 8][((v >> 4) & 31) - 2]; to = {}; if (v & 1) { to.a = uint64_t(now.cb[1]) << 32 | now.cb[2]; to.n = now.cb[0]; } return; }
    if (m >= 0x810 && m <= 0x850 && m % 16 == 0) { now.shader[(m - 0x810) / 16] = ~0u; return; }
    now.regs[m] = v;
}
inline void Run(uint32_t id) {
    if (id >= pieces.size()) Bad("a list nobody made", id);
    const Piece &piece = pieces[id];
    if (kept) {
        uint32_t n = 0; for (const auto &[from, to] : piece.spans) n += uint32_t(to - from);
        fwrite(&n, 4, 1, kept); for (const auto &[from, to] : piece.spans) fwrite(from, 4, to - from, kept);
    }
    for (const auto &[from, to] : piece.spans) for (const uint32_t *w = from; w < to;) {
        const uint32_t h = *w++, type = h >> 29, n = h >> 16 & 0x1FFF, m = h & 0x1FFF, sub = h >> 13 & 7;
        if (type == 7) { Tell(n, w, h & 0xFFFF); w += h & 0xFFFF; }
        else if (type == 1 || type == 3) { for (uint32_t k = 0; k < n; k++) if (!sub) Write(piece.aside, type == 1 ? m + k : m, w[k]); w += n; }
        else if (type == 4) { if (!sub) Write(piece.aside, m, n); }
        else if (type == 5 && h == 0xA0050E00u) { Draw(piece.aside, false, w[0], w[1], w[2], w[3], 0, w[4]); AfterProgram(false, w[2], w[4]); w += 5; }
        else if (type == 5 && h == 0xA0060E02u) { Draw(piece.aside, true, w[0], w[1], w[2], w[3], int32_t(w[4]), w[5]); AfterProgram(true, w[2], w[5]); w += 6; }
        else Bad("words nobody knows", h, *w);
        if (w > to) Bad("a command cut in two", h);
    }
    if (now.base | now.idBase | uint32_t(now.prim != ~0u)) Bad("a list ends with a base vertex in the registers", now.base, now.idBase);
}
inline uint32_t Id(DkImageView const *v) { uint32_t id = ~0u; if (v && v->pImage) memcpy(&id, v->pImage, 4); return id; }
}  // namespace gpu

extern "C" {
void *dkMemBlockGetCpuAddr(DkMemBlock o) { return gpu::B(o)->mem.data(); }
DkGpuAddr dkMemBlockGetGpuAddr(DkMemBlock o) { return gpu::B(o)->gpu; }
uint32_t dkMemBlockGetSize(DkMemBlock o) { return gpu::B(o)->size; }
DkResult dkFenceWait(DkFence *, int64_t) { return DkResult_Success; }
DkCmdBuf dkCmdBufCreate(DkCmdBufMaker const *m) { auto *c = new gpu::Cmd{}; c->add = m->cbAddMem; c->user = m->userData; return reinterpret_cast<DkCmdBuf>(c); }
void dkCmdBufDestroy(DkCmdBuf o) { delete gpu::C(o); }
void dkCmdBufAddMemory(DkCmdBuf o, DkMemBlock m, uint32_t at, uint32_t size) { auto *c = gpu::C(o); gpu::Close(c); c->pos = c->from = &gpu::B(m)->mem[at / 4]; c->end = c->pos + size / 4; }
DkCmdList dkCmdBufFinishList(DkCmdBuf o) { auto *c = gpu::C(o); gpu::Close(c); if (c->piece.spans.empty()) return 0; c->piece.aside = gpu::Aside && gpu::Aside(c); gpu::pieces.push_back(c->piece); c->piece = {}; return DkCmdList(gpu::pieces.size() - 1); }
void dkCmdBufClear(DkCmdBuf o) { auto *c = gpu::C(o); c->pos = c->end = c->from = nullptr; c->piece = {}; }
void dkCmdBufBeginCaptureCmds(DkCmdBuf o, uint32_t *w, uint32_t n) { auto *c = gpu::C(o); if (c->pos) gpu::Bad("a capture in a list"); c->pos = c->from = w; c->end = w + n; c->capture = true; }
uint32_t dkCmdBufEndCaptureCmds(DkCmdBuf o) { auto *c = gpu::C(o); const uint32_t n = uint32_t(c->pos - c->from); c->pos = c->end = c->from = nullptr; c->capture = false; return n; }
void dkCmdBufReplayCmds(DkCmdBuf o, const uint32_t *w, uint32_t n) { gpu::Words(o, n, [&](uint32_t *to) { memcpy(to, w, n * 4); return to + n; }); }
void dkCmdBufWaitFence(DkCmdBuf, DkFence *) {}
void dkCmdBufSignalFence(DkCmdBuf, DkFence *, bool) {}
void dkCmdBufBarrier(DkCmdBuf o, DkBarrier m, uint32_t f) { gpu::Words(o, 16, [&](uint32_t *w) { return plume::words::Barrier(w, m, f); }); }
DkStage dkShaderGetStage(DkShader const *s) { uint32_t id; memcpy(&id, s, 4); return id < 16 ? DkStage_Vertex : id < 24 ? DkStage_Geometry : DkStage_Fragment; }
void dkCmdBufBindShaders(DkCmdBuf o, uint32_t mask, DkShader const *const s[], uint32_t n) {
    for (uint32_t i = 0; i < n; i++) { uint32_t id; memcpy(&id, s[i], 4); const uint32_t st = dkShaderGetStage(s[i]); if (!(mask >> st & 1)) continue; mask &= ~(1u << st); gpu::Say(o, gpu::kShader, st, id); }
    gpu::Words(o, 8, [&](uint32_t *w) { return plume::words::NoShaders(w, mask & 31u); });
}
void dkCmdBufBindUniformBuffers(DkCmdBuf o, DkStage st, uint32_t f, DkBufExtents const b[], uint32_t n) { for (uint32_t i = 0; i < n; i++) if (st != DkStage_Compute) gpu::Words(o, 5, [&](uint32_t *w) { return plume::words::BindUniform(w, st, f + i, b[i].addr, b[i].size); }); }
void dkCmdBufBindStorageBuffers(DkCmdBuf o, DkStage st, uint32_t f, DkBufExtents const b[], uint32_t n) { for (uint32_t i = 0; i < n; i++) if (st != DkStage_Compute) gpu::Words(o, 6, [&](uint32_t *w) { return plume::words::BindStorage(w, st, f + i, &b[i]); }); }
void dkCmdBufBindTextures(DkCmdBuf o, DkStage st, uint32_t f, DkResHandle const h[], uint32_t n) { if (st != DkStage_Compute) gpu::Words(o, n + 3, [&](uint32_t *w) { return plume::words::BindTextures(w, st, f, h, n); }); }
void dkCmdBufBindImages(DkCmdBuf, DkStage, uint32_t, DkResHandle const[], uint32_t) {}
void dkCmdBufBindImageDescriptorSet(DkCmdBuf, DkGpuAddr, uint32_t) {}
void dkCmdBufBindSamplerDescriptorSet(DkCmdBuf, DkGpuAddr, uint32_t) {}
void dkCmdBufBindRenderTargets(DkCmdBuf o, DkImageView const *const c[], uint32_t n, DkImageView const *d) { uint32_t v[10]; std::fill(v, v + 10, ~0u); v[0] = n; for (uint32_t i = 0; i < n; i++) v[1 + i] = gpu::Id(c[i]); v[9] = gpu::Id(d); gpu::Put(o, gpu::kTargets, v, sizeof(v)); }
void dkCmdBufBindRasterizerState(DkCmdBuf o, DkRasterizerState const *s) { gpu::Put(o, gpu::kRaster, s, sizeof(*s)); }
void dkCmdBufBindMultisampleState(DkCmdBuf o, DkMultisampleState const *s) { gpu::Put(o, gpu::kMsaa, s, sizeof(*s)); }
void dkCmdBufBindColorState(DkCmdBuf o, DkColorState const *s) { gpu::Put(o, gpu::kColor, s, sizeof(*s)); }
void dkCmdBufBindColorWriteState(DkCmdBuf o, DkColorWriteState const *s) { gpu::Put(o, gpu::kColorWrite, s, sizeof(*s)); }
void dkCmdBufBindBlendStates(DkCmdBuf o, uint32_t, DkBlendState const s[], uint32_t n) { gpu::Put(o, gpu::kBlend, s, sizeof(*s) * n); }
void dkCmdBufBindDepthStencilState(DkCmdBuf o, DkDepthStencilState const *s) { gpu::Put(o, gpu::kDepth, s, sizeof(*s)); }
void dkCmdBufBindVtxAttribState(DkCmdBuf o, DkVtxAttribState const a[], uint32_t n) { uint32_t s[36] = {}; memcpy(s, a, n * 4); gpu::Words(o, 40, [&](uint32_t *w) { return plume::words::VtxAttribs(w, s, 0, n, 32); }); }
void dkCmdBufBindVtxBufferState(DkCmdBuf o, DkVtxBufferState const b[], uint32_t n) { uint32_t s[32]; memcpy(s, b, n * 8); gpu::Words(o, 80, [&](uint32_t *w) { return plume::words::NoVtxBuffers(plume::words::VtxBuffers(w, s, n), n, 16); }); }
void dkCmdBufBindVtxBuffers(DkCmdBuf o, uint32_t f, DkBufExtents const b[], uint32_t n) { for (uint32_t i = 0; i < n; i++) gpu::Words(o, 6, [&](uint32_t *w) { return plume::words::BindVtxBuffer(w, f + i, b[i].addr, b[i].size); }); }
void dkCmdBufBindIdxBuffer(DkCmdBuf o, DkIdxFormat f, DkGpuAddr a) { gpu::Words(o, 4, [&](uint32_t *w) { return plume::words::BindIdxBuffer(w, f, a); }); }
void dkCmdBufSetViewports(DkCmdBuf o, uint32_t f, DkViewport const v[], uint32_t n) { for (uint32_t i = 0; i < n; i++) gpu::Words(o, 12, [&](uint32_t *w) { return plume::words::SetViewport(w, f + i, v[i].x, v[i].y, v[i].width, v[i].height, v[i].near, v[i].far, false); }); }
void dkCmdBufSetScissors(DkCmdBuf o, uint32_t f, DkScissor const v[], uint32_t n) { for (uint32_t i = 0; i < n; i++) gpu::Words(o, 3, [&](uint32_t *w) { return plume::words::SetScissor(w, f + i, v[i].x, v[i].y, v[i].width, v[i].height); }); }
void dkCmdBufSetDepthBias(DkCmdBuf o, float a, float b, float c) { const float v[3] = {a, b, c}; gpu::Put(o, gpu::kBias, v, 12); }
void dkCmdBufSetSampleMask(DkCmdBuf o, uint32_t m) { gpu::Say(o, gpu::kSampleMask, m); }
void dkCmdBufSetBlendConst(DkCmdBuf o, float a, float b, float c, float d) { const float v[4] = {a, b, c, d}; gpu::Put(o, gpu::kBlendConst, v, 16); }
void dkCmdBufSetStencil(DkCmdBuf o, DkFace, uint8_t mask, uint8_t ref, uint8_t read) { gpu::Say(o, gpu::kStencil, mask, ref, read); }
void dkCmdBufSetPrimitiveRestart(DkCmdBuf o, bool e, uint32_t i) { gpu::Say(o, gpu::kRestart, e, i); }
void dkCmdBufSetTileSize(DkCmdBuf o, uint32_t w, uint32_t h) { gpu::Say(o, gpu::kTile, w, h); }
void dkCmdBufTiledCacheOp(DkCmdBuf, DkTiledCacheOp) {}
void dkCmdBufClearColor(DkCmdBuf o, uint32_t t, uint32_t m, const void *d) { uint32_t v[6] = {t, m}; memcpy(v + 2, d, 16); gpu::Put(o, gpu::kClearColor, v, sizeof(v)); }
void dkCmdBufClearDepthStencil(DkCmdBuf o, bool d, float z, uint8_t m, uint8_t s) { uint32_t f; memcpy(&f, &z, 4); gpu::Say(o, gpu::kClearDepth, d, f, m, s); }
void dkCmdBufResolveDepthValues(DkCmdBuf o) { gpu::Say(o, gpu::kResolveDepth); }
void dkCmdBufDraw(DkCmdBuf o, DkPrimitive p, uint32_t a, uint32_t b, uint32_t c, uint32_t d) { gpu::Words(o, 7, [&](uint32_t *w) { return plume::words::Draw(w, p, a, b, c, d); }); }
void dkCmdBufDrawIndirect(DkCmdBuf, DkPrimitive, DkGpuAddr) { gpu::Bad("a draw with its numbers in memory"); }
void dkCmdBufDrawIndexed(DkCmdBuf o, DkPrimitive p, uint32_t a, uint32_t b, uint32_t c, int32_t d, uint32_t e) { gpu::Words(o, 8, [&](uint32_t *w) { return plume::words::DrawIndexed(w, p, a, b, c, d, e); }); }
void dkCmdBufDispatchCompute(DkCmdBuf o, uint32_t, uint32_t, uint32_t) { gpu::Say(o, gpu::kDispatch); }
void dkCmdBufPushConstants(DkCmdBuf o, DkGpuAddr a, uint32_t us, uint32_t at, uint32_t n, const void *d) { gpu::Words(o, n / 4 + 8, [&](uint32_t *w) { return plume::words::PushConstants(w, a, us, at, d, n / 4); }); }
void dkCmdBufCopyBuffer(DkCmdBuf o, DkGpuAddr, DkGpuAddr, uint32_t) { gpu::Say(o, gpu::kCopy); }
void dkCmdBufCopyImage(DkCmdBuf o, DkImageView const *, DkImageRect const *, DkImageView const *, DkImageRect const *, uint32_t) { gpu::Say(o, gpu::kCopy); }
void dkCmdBufBlitImage(DkCmdBuf o, DkImageView const *, DkImageRect const *, DkImageView const *, DkImageRect const *, uint32_t, uint32_t) { gpu::Say(o, gpu::kCopy); }
void dkCmdBufResolveImage(DkCmdBuf o, DkImageView const *, DkImageView const *) { gpu::Say(o, gpu::kCopy); }
void dkCmdBufCopyBufferToImage(DkCmdBuf o, DkCopyBuf const *, DkImageView const *, DkImageRect const *, uint32_t) { gpu::Say(o, gpu::kCopy); }
void dkCmdBufCopyImageToBuffer(DkCmdBuf o, DkImageView const *, DkImageRect const *, DkCopyBuf const *, uint32_t) { gpu::Say(o, gpu::kCopy); }
void dkCmdBufReportCounter(DkCmdBuf o, DkCounter t, DkGpuAddr a) { gpu::Say(o, gpu::kReport, t, a >> 32, a); }
bool dkQueueIsInErrorState(DkQueue) { return false; }
void dkQueueWaitFence(DkQueue, DkFence *) {}
void dkQueueSignalFence(DkQueue, DkFence *, bool) {}
void dkQueueSubmitCommands(DkQueue, DkCmdList l) { gpu::Run(uint32_t(l)); }
void dkQueueFlush(DkQueue) {}
void dkQueueWaitIdle(DkQueue) {}
int dkQueueAcquireImage(DkQueue, DkSwapchain) { return 0; }
void dkQueuePresentImage(DkQueue, DkSwapchain, int) {}
void dkImageLayoutInitialize(DkImageLayout *, DkImageLayoutMaker const *) {}
uint64_t dkImageLayoutGetSize(DkImageLayout const *) { return 4096; }
uint32_t dkImageLayoutGetAlignment(DkImageLayout const *) { return 512; }
void dkImageInitialize(DkImage *, DkImageLayout const *, DkMemBlock, uint32_t) {}
DkSwapchain dkSwapchainCreate(DkSwapchainMaker const *) { return nullptr; }
void dkSwapchainDestroy(DkSwapchain) {}
void dkSwapchainAcquireImage(DkSwapchain, int *s, DkFence *) { *s = -1; }
void dkSwapchainSetSwapInterval(DkSwapchain, uint32_t) {}
}
