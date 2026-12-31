// Port 2173's test (tools/tests/pre_pass_list_test.py): random frames through plume's command list file, compiled whole against a small GPU (gpu.h):
// once as they are, once with the pre-pass, once with its check. What the view's draws are drawn with, every picture anything looks at, what
// occlusion queries count and the pictures at a frame's end have to be the same.
#include <functional>
#include <malloc.h>
#include <new>
#include <array>
#include <random>
#include "gpu.h"
// banjo-nx (2026-12-30): fresh memory is full of one byte, of the environment's choice: what is read before it was written says the same in every run,
// and another thing with another byte. (Memory as the system gives it made plain_draws_test.py fail once in some hundred runs.)
static int FreshByte() { static const int byte = [] { const char *e = getenv("FRESH_BYTE"); return e ? atoi(e) : 0xA5; }(); return byte; }
void *operator new(size_t n) { void *const p = malloc(n ? n : 1); if (!p) abort(); return memset(p, FreshByte(), n); }
void *operator new(size_t n, std::align_val_t a) { void *const p = _aligned_malloc(n ? n : 1, size_t(a)); if (!p) abort(); return memset(p, FreshByte(), n); }
void *operator new[](size_t n) { return operator new(n); }
void *operator new[](size_t n, std::align_val_t a) { return operator new(n, a); }
void operator delete(void *p) noexcept { free(p); }
void operator delete[](void *p) noexcept { free(p); }
void operator delete(void *p, size_t) noexcept { free(p); }
void operator delete[](void *p, size_t) noexcept { free(p); }
void operator delete(void *p, std::align_val_t) noexcept { _aligned_free(p); }
void operator delete[](void *p, std::align_val_t) noexcept { _aligned_free(p); }
void operator delete(void *p, size_t, std::align_val_t) noexcept { _aligned_free(p); }
void operator delete[](void *p, size_t, std::align_val_t) noexcept { _aligned_free(p); }
#include PLUME_COMMANDS
namespace plume {
static std::string g_said;
void deko3dLog(const char *fmt, ...) { char line[512]; va_list a; va_start(a, fmt); vsnprintf(line, sizeof(line), fmt, a); va_end(a); g_said += line; g_said += '\n'; }
DkImageFormat toDkFormat(RenderFormat f) { return DkImageFormat(uint32_t(f) + 1); }
Deko3DStats g_deko3dStats; Deko3DOptions g_deko3dOptions; bool g_deko3dCounts = true;
void (*g_deko3dBeforeDestroyHook)(int) = nullptr;
std::atomic<int> g_deko3dProvisionalPipelines{0};
Deko3DGraphicsPipeline::Deko3DGraphicsPipeline() {}
Deko3DGraphicsPipeline::~Deko3DGraphicsPipeline() {}
Deko3DTexture::~Deko3DTexture() {}
std::unique_ptr<RenderTextureView> Deko3DTexture::createTextureView(const RenderTextureViewDesc &) const { return nullptr; }
void Deko3DTexture::setName(const std::string &) {}
DkImageView Deko3DTexture::defaultView() const { DkImageView v; dkImageViewDefaults(&v, &image); v.type = type; v.format = format; return v; }
Deko3DBuffer::Deko3DBuffer(Deko3DDevice *d, const RenderBufferDesc &desc) : device(d), desc(desc) {}
Deko3DBuffer::~Deko3DBuffer() {}
void *Deko3DBuffer::map(uint32_t, const RenderRange *) { return nullptr; }
void Deko3DBuffer::unmap(uint32_t, const RenderRange *) {}
std::unique_ptr<RenderBufferFormattedView> Deko3DBuffer::createBufferFormattedView(RenderFormat) { return nullptr; }
void Deko3DBuffer::setName(const std::string &) {}
uint64_t Deko3DBuffer::getDeviceAddress() const { return gpu; }
Deko3DDescriptorSet::Deko3DDescriptorSet(Deko3DDevice *d, const RenderDescriptorSetDesc &) { device = d; }
Deko3DDescriptorSet::~Deko3DDescriptorSet() {}
void Deko3DDescriptorSet::setBuffer(uint32_t, const RenderBuffer *, uint64_t, const RenderBufferStructuredView *, const RenderBufferFormattedView *) {}
void Deko3DDescriptorSet::setTexture(uint32_t, const RenderTexture *, RenderTextureLayout, const RenderTextureView *) {}
void Deko3DDescriptorSet::setSampler(uint32_t, const RenderSampler *) {}
void Deko3DDescriptorSet::setAccelerationStructure(uint32_t, const RenderAccelerationStructure *) {}
Deko3DQueryPool::Deko3DQueryPool(Deko3DDevice *d, uint32_t n) : device(d), results(n) {}
Deko3DQueryPool::~Deko3DQueryPool() {}
void Deko3DQueryPool::queryResults() {}
bool Deko3DQueryPool::queryResults(uint32_t) { return true; }
void Deko3DDevice::retire(const Deko3DImageAlloc &, DkMemBlock) {}  // (plume_deko3d_repeat.inl's check: no list here has it on)
DkMemBlock Deko3DDevice::makeBlock(uint32_t size, uint32_t, const char *what, bool) { return reinterpret_cast<DkMemBlock>(gpu::Make(size, !strcmp(what, "pre-pass") ? 2 : !strncmp(what, "command memory", 14) ? 1 : 0)); }
DkMemBlock Deko3DDevice::makeIsolatedBlock(uint32_t, uint32_t, const char *, const void **) { return nullptr; }
void Deko3DDevice::destroyBlock(DkMemBlock) {}
bool Deko3DDevice::findBuffer(DkGpuAddr a, DkGpuAddr &base, uint32_t &size, const uint8_t *&cpu) {
    for (gpu::Block *b : gpu::blocks) if (a >= b->gpu && a < b->gpu + b->size) { base = b->gpu; size = b->size; cpu = reinterpret_cast<const uint8_t *>(b->mem.data()); return true; }
    return false;
}
void Deko3DDevice::noteSubmission(const DkFence *) {}
void Deko3DDevice::checkGuards() {}
void Deko3DDevice::collectRetired() {}
#if __has_include("plume_deko3d_retire_rule.h")
void Deko3DDevice::listBegins(uint64_t &) {}  // port 2449
void Deko3DDevice::listGoes(uint64_t) {}
#endif
bool Deko3DTexelStepSize(uint32_t w, uint32_t h, uint32_t c, uint32_t hs, uint32_t out[2]) { out[0] = w * 3 + c; out[1] = h * 5 + hs; return true; }
uint32_t Deko3DRcpTableBits(uint32_t n) { return n * 2654435761u; }
#include PLUME_FACTS  // (plume_deko3d.cpp's givePrePassFacts, cut out of it)
}
extern "C" void RexSwitchPerfPresentQuiesce(NWindow *) {}
void mockCache(int, const void *, size_t) {}
using namespace plume;
using Rng = std::mt19937;
using Group = Deko3DPrePassGroup;
static uint64_t Content(const void *p, size_t n) { uint64_t h = 0xcbf29ce484222325ull; for (size_t i = 0; i < n; i++) h = (h ^ static_cast<const uint8_t *>(p)[i]) * 0x100000001b3ull; return h | 1; }

// What one run leaves, to be compared with another's.
struct Trace { std::vector<gpu::Drawn> drawn, before; std::vector<uint64_t> seen, counted; uint64_t shaded = 0, joined = 0, closes = 0, checked = 0, differ = 0, refused = 0, unmatched = 0; std::string said, why; };
static const char *const g_names[12] = {"vertex shader", "its constants", "raster, samples", "depth bias", "sample mask", "attributes", "viewport, scissor, clip", "pixel shader, its constants", "targets", "colour", "depth, stencil", "blend constant, tiles"};
static std::string Differs(const gpu::Drawn &a, const gpu::Drawn &b, int parts) { std::string s; for (int k = 0; k < parts; k++) if (a.part[k] != b.part[k]) s += std::string(" ") + g_names[k] + ";"; return s; }
enum Mode { kOff, kOn, kCheck };
static bool g_plain = false;  // (all three without it: the test itself is the same each time)
static int g_plainDraws = -1;  // Deko3DOptions::plainDraws (banjo-nx, 2026-12-30): 0, 1, 2: every other frame; -1: with every second seed's pre-pass

struct Item {  // a draw of the game's: the same in every frame but for its constants
    uint32_t pipeline, count, first, instances, seed, streams; int32_t base; bool indexed, moves, ownBias;
};

struct World {
    alignas(64) uint8_t deviceRoom[sizeof(Deko3DDevice)];
    Deko3DDevice *dev; Deko3DCommandQueue *queue;
    std::vector<std::unique_ptr<Deko3DTexture>> tex;
    std::vector<std::unique_ptr<Deko3DFramebuffer>> fb;
    std::vector<std::unique_ptr<Deko3DShaderVariant>> vs, gs, ps;
    std::vector<std::unique_ptr<Deko3DGraphicsPipeline>> gp;
    std::unique_ptr<Deko3DComputePipeline> compute;
    std::vector<std::unique_ptr<Deko3DBuffer>> buf;
    std::unique_ptr<Deko3DQueryPool> pool;
    Deko3DPipelineLayout layout;
    std::vector<std::unique_ptr<Deko3DCommandList>> list;
    std::vector<Item> items;
    uint64_t floats[2], shared;  // the buffers constants are pushed into
    alignas(16) uint32_t sharedWords[512] = {};

    std::unique_ptr<Deko3DShaderVariant> Shader(uint32_t id, uint32_t inputs, uint32_t facts) {
        auto v = std::make_unique<Deko3DShaderVariant>(); memset(static_cast<void *>(&v->shader), 0, sizeof(v->shader)); memcpy(static_cast<void *>(&v->shader), &id, 4);
        v->vsInputs = inputs; v->preFacts = uint16_t(facts); v->valid = true; Deko3DGiveShaderWords(nullptr, *v); return v;
    }
    void Build(Rng &r, bool tame) {  // tame: most of its draws are as a game's large ones
        const auto one = [&](uint32_t in) { return r() % (tame ? in * 6 : in) == 0; };
        memset(deviceRoom, 0, sizeof(deviceRoom)); dev = reinterpret_cast<Deko3DDevice *>(deviceRoom);  // (only fields of it are used)
        new (&dev->descriptorEpoch) std::atomic<uint64_t>(1); new (&dev->codeEpoch) std::atomic<uint64_t>(1);
        dev->pushAddr = 0x5000; dev->texSizeAddr = 0x6000; dev->zeroAddr = 0x7000; dev->queue = reinterpret_cast<DkQueue>(uintptr_t(16));
        queue = new Deko3DCommandQueue(dev, RenderCommandListType::DIRECT);
        const RenderFormat formats[] = {RenderFormat::D32_FLOAT, RenderFormat::D32_FLOAT, RenderFormat::R8G8B8A8_UNORM, RenderFormat::R11G11B10_FLOAT, RenderFormat::R16G16B16A16_FLOAT, RenderFormat::R32_FLOAT};
        const uint32_t has[] = {15, 15, 15, 7, 15, 1};
        for (uint32_t i = 0; i < 6; i++) {
            auto t = std::make_unique<Deko3DTexture>(dev); const uint32_t id = 100 + i; memcpy(static_cast<void *>(&t->image), &id, 4);
            t->type = DkImageType_2D; t->format = toDkFormat(formats[i]); t->valid = true; t->compressed = i % 2;
            t->desc.width = gpu::kWide; t->desc.height = gpu::kHigh; t->desc.depth = t->desc.mipLevels = t->desc.arraySize = 1; t->desc.format = formats[i];
            t->desc.flags = i < 2 ? RenderTextureFlag::DEPTH_TARGET : RenderTextureFlag::RENDER_TARGET; t->desc.multisampling.sampleCount = RenderSampleCount::COUNT_1;
            gpu::images[id].has = has[i]; tex.push_back(std::move(t));
        }
        const std::vector<int> targets[] = {{2, -1, 0}, {3, -1, 0}, {2, 4, 0}, {-1, -1, 1}, {4, -1, 1}, {2, -1, -1}, {5, 3, 1}};
        for (const auto &t : targets) {
            auto f = std::make_unique<Deko3DFramebuffer>(); f->serial = fb.size() + 1;
            for (int c = 0; c < 2; c++) if (t[c] >= 0) { f->colorTextures[c] = tex[t[c]].get(); f->colors[c] = tex[t[c]]->defaultView(); f->colorCount = c + 1; }
            if (t[2] >= 0) { f->depthTexture = tex[t[2]].get(); f->depth = tex[t[2]]->defaultView(); f->hasDepth = true; f->depthCompressed = tex[t[2]]->compressed; }
            f->width = gpu::kWide; f->height = gpu::kHigh; f->measure(); fb.push_back(std::move(f));
        }
        for (uint32_t i = 0; i < 8; i++) { gpu::uses[i] = {}; gpu::uses[i].ubo = 1 | (r() % 2 ? 4 : 0) | (r() % 3 ? 0 : 8) | (r() % 3 ? 0 : 1u << 5); gpu::uses[i].ssbo = r() % 2 ? 1u << 15 : r() % 2 ? 1u << 3 : 0; vs.push_back(Shader(i, r() | 1, i == 7 ? Group::kStores : 0)); }
        gpu::uses[16] = {}; gpu::uses[16].ubo = 1; gs.push_back(Shader(16, ~0u, Group::kStores));
        for (uint32_t i = 0; i < 12; i++) {
            gpu::Use &u = gpu::uses[24 + i]; u = {}; u.ubo = 2 | (r() % 2 ? 4 : 0); u.ssbo = r() % 3 ? 0 : 1u << 3;
            const uint32_t some[] = {0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFu, 0x77u, 0xF7u, 0x7Fu, 0x33u}; u.channels = some[tame && r() % 4 ? 0 : r() % 7]; u.kills = one(4); u.early = r() % 5 == 0; u.depth = one(9);
            ps.push_back(Shader(24 + i, u.channels, (u.kills ? Group::kKills : 0) | (u.early ? Group::kEarlyTests : 0) | (u.depth ? Group::kNoJoin : 0) | (i == 11 ? Group::kStores : 0)));
        }
        Deko3DShader vertex; vertex.usage = {}; vertex.usage.texturesUnknown = false;
        for (uint32_t i = 0; i < 26; i++) {
            auto p = std::make_unique<Deko3DGraphicsPipeline>(); const uint32_t kind = tame && r() % 4 ? 0 : r() % 16;
            p->type = Deko3DPipeline::Type::Graphics; p->valid = i != 25; p->textures = p->boundTextures = p->texturesUnknown = false; p->noUserClip = r() % 3 != 0; p->dynamicDepthBias = r() % 3 == 0;
            const DkPrimitive prims[] = {DkPrimitive_Triangles, DkPrimitive_Triangles, DkPrimitive_TriangleStrip}; p->primitive = prims[r() % 3];
            const uint32_t v = one(12) ? 7 : r() % 7, x = one(16) ? 11 : r() % 11; const bool geometry = kind == 15, pixel = kind != 14;
            p->stageShaders[0] = &vs[v]->shader; p->stageShaders[1] = geometry ? &gs[0]->shader : nullptr; p->stageShaders[2] = pixel ? &ps[x]->shader : nullptr;
            for (int s = 0; s < 3; s++) if (p->stageShaders[s]) p->shaders[p->shaderCount++] = p->stageShaders[s];
            p->uboSlots = uint64_t(gpu::uses[v].ubo) | (geometry ? uint64_t(gpu::uses[16].ubo) << 16 : 0) | (pixel ? uint64_t(gpu::uses[24 + x].ubo) << 32 : 0);
            p->ssboSlots = uint64_t(gpu::uses[v].ssbo) | (pixel ? uint64_t(gpu::uses[24 + x].ssbo) << 32 : 0);
            for (auto [at, n] : {std::pair<void *, size_t>{&p->rasterizer, sizeof(p->rasterizer)}, {&p->multisample, sizeof(p->multisample)}, {&p->color, sizeof(p->color)}, {&p->depthStencil, sizeof(p->depthStencil)}, {p->blend, sizeof(p->blend)}, {p->attribs, sizeof(p->attribs)}, {p->vtxBuffers, sizeof(p->vtxBuffers)}}) memset(at, 0, n);  // (their unused bits)
            dkRasterizerStateDefaults(&p->rasterizer); p->rasterizer.cullMode = DkFace(r() % 3); p->rasterizer.depthBiasEnableMask = r() % 2 ? 7 : 0;
            dkMultisampleStateDefaults(&p->multisample); p->multisample.alphaToCoverageEnable = kind == 13;
            dkColorStateDefaults(&p->color); p->color.blendEnableMask = kind == 12 || kind == 11 ? 3 : 0; p->color.alphaCompareOp = kind == 10 ? DkCompareOp_Greater : DkCompareOp_Always;
            const uint32_t masks[] = {0xFFu, 0xFFu, 0xFFu, 0x77u, 0xF7u, 0x70u, 0u}; p->colorWrite.masks = masks[tame && r() % 5 ? 0 : r() % 7];
            dkDepthStencilStateDefaults(&p->depthStencil); auto &d = p->depthStencil;
            const DkCompareOp ops[] = {DkCompareOp_Lequal, DkCompareOp_Lequal, DkCompareOp_Lequal, DkCompareOp_Lequal, DkCompareOp_Less, DkCompareOp_Equal, DkCompareOp_Gequal, DkCompareOp_Always};
            d.depthTestEnable = !one(16); d.depthWriteEnable = kind != 12 && !one(12); d.depthCompareOp = ops[one(1) ? r() % 8 : one(1) ? 4 : 0];
            d.stencilTestEnable = p->stencilEnabled = one(9); const bool writes = r() % 2;
            d.stencilFrontCompareOp = d.stencilBackCompareOp = r() % 2 ? DkCompareOp_Always : DkCompareOp_Equal; d.stencilFrontFailOp = d.stencilBackFailOp = d.stencilFrontDepthFailOp = d.stencilBackDepthFailOp = DkStencilOp_Keep;
            d.stencilFrontPassOp = d.stencilBackPassOp = writes ? DkStencilOp_Replace : DkStencilOp_Keep;
            p->stencilReadMask = 0xFF; p->stencilWriteMask = uint8_t(writes ? 0xFF : 0); p->stencilReference = uint8_t(r() % 3); p->writesDepthStencil = d.depthWriteEnable || writes;
            p->blendCount = 2; dkBlendStateDefaults(&p->blend[0]); dkBlendStateDefaults(&p->blend[1]); p->blendWordsMask = 0;
            p->depthBias = float(r() % 3); p->depthBiasClamp = 0; p->slopeScaledDepthBias = float(r() % 2);
            p->attribCount = 1 + r() % 5; p->fetchedAttribs = r(); p->vtxBufferCount = 1 + r() % 3;
            for (uint32_t a = 0; a < p->attribCount; a++) { p->attribs[a] = {}; p->attribs[a].bufferId = r() % p->vtxBufferCount; p->attribs[a].offset = 4 * a; }
            for (uint32_t b = 0; b < p->vtxBufferCount; b++) p->vtxBuffers[b] = {4 * (1 + r() % 8), r() % 4 == 0};
            const auto hash = [&](int g, const auto &s) { p->groupHash[g] = Content(&s, sizeof(s)); };
            hash(0, p->rasterizer); hash(1, p->multisample); hash(2, p->color); hash(3, p->colorWrite); hash(5, p->depthStencil); p->groupHash[4] = 1;
            p->groupHash[6] = 1ull << 42 | p->stencilWriteMask << 8 | p->stencilReference << 1 | 1; p->groupHash[7] = 1ull << 43 | uint32_t(p->depthBias) << 8 | uint32_t(p->slopeScaledDepthBias) << 4 | 1;
            p->groupHash[8] = Content(p->attribs, sizeof(p->attribs[0]) * p->attribCount) ^ Content(p->vtxBuffers, sizeof(p->vtxBuffers[0]) * p->vtxBufferCount) << 1 | 1;
            uint64_t h = 7; for (uint64_t g : p->groupHash) h = (h ^ g) * 1099511628211ull;
            p->stateHash = h; p->name = "p" + std::to_string(i);
            p->summarise(); vertex.usage.texturesUnknown = one(12); givePrePassFacts(*p, &vertex); Deko3DGiveStateNumbers(nullptr, *p); gp.push_back(std::move(p));
        }
        compute = std::make_unique<Deko3DComputePipeline>(); compute->type = Deko3DPipeline::Type::Compute; compute->shader = &vs[0]->shader; compute->valid = true; compute->textures = compute->texturesUnknown = false;
        for (uint32_t i = 0; i < 4; i++) { auto b = std::make_unique<Deko3DBuffer>(dev, RenderBufferDesc{}); b->desc.size = 65536; b->block = dev->makeBlock(65536, 0, ""); b->gpu = dkMemBlockGetGpuAddr(b->block); b->cpu = static_cast<uint8_t *>(dkMemBlockGetCpuAddr(b->block)); for (size_t k = 0; k < 65536; k += 4) { const uint32_t w = r(); memcpy(b->cpu + k, &w, 4); } buf.push_back(std::move(b)); }
        for (uint64_t *a : {&floats[0], &floats[1], &shared}) *a = dkMemBlockGetGpuAddr(dev->makeBlock(8192, 0, "constants"));
        pool = std::make_unique<Deko3DQueryPool>(dev, 64); pool->block = dev->makeBlock(4096, 0, ""); pool->gpu = dkMemBlockGetGpuAddr(pool->block); pool->reports = static_cast<const volatile uint64_t *>(dkMemBlockGetCpuAddr(pool->block));
        for (int i = 0; i < 3; i++) list.push_back(std::make_unique<Deko3DCommandList>(queue));
        { RenderPushConstantRange g; g.offset = 0; g.size = 64; layout.pushRanges.push_back(g); }
        const uint32_t n = 20 + r() % 60;
        for (uint32_t i = 0; i < n; i++) items.push_back({r() % 25, 3 + r() % (r() % 3 ? 40 : 600), i * 700, r() % 10 ? 1u : 2u, r(), r() % 5, int32_t(r() % 3), r() % 4 != 0, r() % 3 == 0, r() % 2 == 0});
    }
};

static void Frames(uint32_t seed, Mode mode, uint32_t frames, bool halves, Trace &out) {
    Rng made(seed); gpu::nextAt[0] = 0x1000000; gpu::nextAt[1] = 0x4000000000; gpu::nextAt[2] = 0x5000000000;
    gpu::blocks.clear(); gpu::pieces.assign(1, {}); gpu::images.clear(); gpu::now = {}; gpu::now.said[gpu::kSampleMask] = {0xFFFF}; gpu::drawn.clear(); gpu::before.clear(); gpu::seen.clear(); gpu::shaded = 0;
    g_prePass = nullptr; g_prePassLate = false; g_said.clear(); g_ownWordsProven = true; g_linesOf64 = true; g_prePassHeld = nullptr;
    for (std::atomic<uint64_t> *c : {&g_deko3dPrePass.draws, &g_deko3dPrePass.checked, &g_deko3dPrePass.differ, &g_deko3dPrePass.refused}) *c = 0;
    for (auto &c : g_deko3dPrePass.closes) c = 0;
    Deko3DOptions o; o.mergeBarriers = o.leanBarriers = o.depthCompression = o.depthResolve = o.stripRestart = o.bindlessTracked = o.trackedImageInvalidate = o.trackedTargetWait = o.trackedReadWait = o.sameTargetsKept = true;
    o.leanBarrierSkip = o.preciseDepthResolve = o.vsInputMask = o.srgbRegisterKept = o.blendWordsNeeded = o.dataOnlyInvalidate = o.sunkClears = o.ownWords = o.stateWords = true; o.settledDraws = uint8_t(made() % 2); o.cachedCommands = made() % 2; o.commandSpares = false;
    o.depthResolveLazy = made() % 2; if (g_plain) mode = kOff; o.prePass = o.prePassOn = mode != kOff; o.prePassCheck = mode == kCheck; const float least[] = {0.02f, 0.2f, 1.0f, 4.0f}; o.prePassLeast = least[made() % 4];
    o.plainDraws = g_plainDraws < 0 ? seed / 2 % 2 && mode != kOff : g_plainDraws != 0;
    g_deko3dOptions = o; g_deko3dAblate = 0; g_deko3dTrace = false; Deko3DSetVertexBufferDedupe(true); Deko3DSetTextureSkip(true);
    static World *w; w = new World; w->Build(made, seed % 2);  // (kept: the marks' epochs run on)

    gpu::Aside = [](const gpu::Cmd *c) { for (auto &l : w->list) if (l->prePass && l->prePass->aside && gpu::C(l->prePass->aside->cmd) == c) return true; return false; };
    uint32_t at = 0; Deko3DCommandList *l = nullptr; RenderCommandList *cl = nullptr;
    uint32_t bound = 0, pipeline = 0;
    const auto begin = [&](Rng &r) {  // (as the renderer: everything is said again in a new list)
        l = w->list[at].get(); at = (at + 1) % 3; cl = l; cl->begin(); cl->setGraphicsPipelineLayout(&w->layout); Deko3DSetSharedWords(cl, w->sharedWords, 2048);
        cl->setFramebuffer(w->fb[bound].get()); const RenderViewport v(float(r() % 3), 0.0f, float(gpu::kWide), float(gpu::kHigh), 0.0f, 1.0f); cl->setViewports(&v, 1); const RenderRect q(0, 0, gpu::kWide, gpu::kHigh); cl->setScissors(&q, 1);
        for (uint32_t s : {0u, 1u}) Deko3DBindUniform(cl, s, w->floats[s], 4352); Deko3DBindUniform(cl, 2, w->shared, 2048); Deko3DBindUniform(cl, 3, w->buf[1]->gpu + 512, 512); Deko3DBindUniform(cl, 5, w->dev->pushAddr, 256);
        Deko3DBindStorage(cl, 3, w->buf[2]->gpu, 256); Deko3DBindFetchData(cl, w->buf[3]->gpu, 4096);
        RenderIndexBufferView i; i.buffer = RenderBufferReference(w->buf[0].get(), 0); i.format = RenderFormat::R16_UINT; cl->setIndexBuffer(&i);
        RenderVertexBufferView s[3]; RenderInputSlot is[3]; for (int k = 0; k < 3; k++) { s[k].buffer = RenderBufferReference(w->buf[k].get(), 256); s[k].size = 4096; is[k].index = k; is[k].stride = 16; } cl->setVertexBuffers(0, s, 3, is);
        cl->setPipeline(w->gp[pipeline].get()); if (r() % 2) cl->setDepthBias(0.0f, 0.0f, 0.0f);
    };
    const auto submit = [&] { cl->end(); const RenderCommandList *subs[1] = {cl}; w->queue->executeCommandLists(subs, 1, nullptr, 0, nullptr, 0, nullptr); };
    const auto look = [&](uint32_t t) { l->flushBarriers(); gpu::Say(l->cmd, gpu::kLook, 100 + t); };
    const auto push = [&](Rng &r, uint64_t address, uint32_t size, uint32_t offset, const uint32_t *v, uint32_t bytes) {
        const uint32_t how = r() % 3;
        if (how == 0) Deko3DPushUniform(cl, address, size, offset, v, bytes);
        else if (how == 1) Deko3DPushUniformSwapped(cl, address, size, offset, v, bytes, r() % 2);
        else { alignas(16) uint32_t whole[256] = {}; memcpy(whole, v, bytes); const uint8_t *from[16]; const uint32_t n = std::max(1u, bytes / 64); for (uint32_t k = 0; k < n; k++) from[k] = reinterpret_cast<const uint8_t *>(whole + 16 * k); Deko3DPushUniformGathered(cl, address, size, offset / 64 * 64, from, n, false); }
    };
    std::vector<uint64_t> asked(64);
    const uint32_t calm = seed % 4 == 0 ? 90 : seed % 4 == 1 ? 3000 : 700;  // (how seldom something comes between the draws)
    const uint32_t late = seed % 3 ? 0 : 18;  // (the first push into a buffer that draws in front have read already)
    for (uint32_t frame = 0; frame < frames; frame++) {
        Rng r(seed * 1000 + frame / 3 % 4);  // (a frame is much like the one before it, and now and then another)
        Rng motion(seed * 1000 + frame);
        if (halves) g_deko3dOptions.prePassOn = mode != kOff && frame / 6 % 2 == 0;
        if (g_plainDraws == 2) g_deko3dOptions.plainDraws = frame % 2;
        bound = r() % w->fb.size(); begin(r);
        const uint32_t views = 1 + r() % 4;
        bool query = false; uint32_t queries = 0; std::vector<uint32_t> used;
        for (uint32_t view = 0; view < views; view++) {
            if (view && r() % 4) { bound = r() % 3 ? r() % 3 : r() % uint32_t(w->fb.size()); cl->setFramebuffer(w->fb[bound].get()); }
            const Deko3DFramebuffer *const f = w->fb[bound].get();
            if (r() % 4) { if (f->hasDepth) cl->clearDepthStencil(true, true, 1.0f, 0, nullptr, 0); for (uint32_t c = 0; c < f->colorCount; c++) if (r() % 2) cl->clearColor(c, RenderColor(0.1f, 0.2f, 0.3f, 1), nullptr, 0); }
            const uint32_t from = r() % w->items.size(), count = r() % (w->items.size() + 20);
            for (uint32_t k = 0; k < count; k++) {
                const Item &i = w->items[(from + k) % w->items.size()];
                switch (r() % calm) {
                case 0: { RenderTextureBarrier b; const uint32_t t = r() % 6; b.texture = w->tex[t].get(); b.layout = r() % 2 ? RenderTextureLayout::SHADER_READ : t < 2 ? RenderTextureLayout::DEPTH_WRITE : RenderTextureLayout::COLOR_WRITE; const bool reads = b.layout == RenderTextureLayout::SHADER_READ; cl->barriers(RenderBarrierStage::GRAPHICS, nullptr, 0, &b, 1); if (reads) look(t); break; }
                case 1: { RenderBufferBarrier b; b.buffer = w->buf[r() % 4].get(); cl->barriers(RenderBarrierStage::GRAPHICS, &b, 1, nullptr, 0); break; }
                case 2: cl->setPipeline(w->compute.get()); cl->dispatch(1, 1, 1); pipeline = ~0u; break;
                case 3: { const bool same = r() % 2; if (!same) bound = r() % w->fb.size(); cl->setFramebuffer(w->fb[bound].get()); break; }
                case 4: { const RenderRect q(4, 4, 40, 20); if (w->fb[bound]->hasDepth) cl->clearDepthStencil(true, r() % 2, 1.0f, 0, r() % 2 ? &q : nullptr, r() % 2); break; }
                case 5: if (w->fb[bound]->colorCount && w->fb[bound]->colorTextures[0]) cl->clearColor(0, RenderColor(0.5f, 0, 0, 1), nullptr, 0); break;
                case 6: cl->copyTexture(w->tex[2].get(), w->tex[4].get()); break;
                case 7: if (query) { Deko3DReportCounter(cl, w->pool.get(), queries * 2 + 1, DkCounter_SamplesPassed); query = false; queries++; } else if (queries < 30) { Deko3DReportCounter(cl, w->pool.get(), queries * 2, DkCounter_SamplesPassed); query = true; } break;
                case 8: { submit(); begin(r); break; }  // a kick
                case 9: Deko3DBufferWait(cl, uint32_t(DkInvalidateFlags_Image), true); break;
                case 10: case 11: { const int x = int(r() % 20), y = int(r() % 8); const RenderRect q(x, y, x + 44, y + 24); cl->setScissors(&q, 1); break; }
                case 12: { const RenderViewport v(float(r() % 12), float(r() % 4), 50.0f, r() % 3 ? 28.0f : -28.0f, 0.0f, r() % 2 ? 1.0f : 0.5f); cl->setViewports(&v, 1); break; }
                case 13: { RenderViewport v[2]; for (auto &x : v) x = RenderViewport(0.0f, 0.0f, float(gpu::kWide), float(gpu::kHigh), 0.0f, 1.0f); cl->setViewports(v, 1 + r() % 2); break; }
                case 14: { RenderIndexBufferView v; v.buffer = RenderBufferReference(w->buf[r() % 2].get(), 64 * (r() % 4)); v.format = r() % 2 ? RenderFormat::R16_UINT : RenderFormat::R32_UINT; cl->setIndexBuffer(&v); break; }
                case 15: Deko3DSetSampleMask(cl, r() % 2 ? 0xFFFFu : 0x1u); break;
                case 16: w->dev->codeEpoch++; break;
                case 17: Deko3DBindFetchData(cl, w->buf[3]->gpu + 256 * (r() % 4), 2048); break;
                case 18: Deko3DBindUniform(cl, 0, r() % 2 ? w->floats[0] : w->buf[1]->gpu + 1024, 4352); break;
                case 19: Deko3DBindUniform(cl, 3, r() % 3 ? w->buf[1]->gpu + 512 : w->shared + 256, 512); break;
                case 20: cl->writeTimestamp(w->pool.get(), 63); break;
                case 21: { const float c[4] = {1, 0, 0, 1}; Deko3DSetBlendConstant(cl, c); break; }
                case 22: { const uint32_t v[8] = {r(), r()}; cl->setGraphicsPushConstants(0, v, 0, 32); break; }
                case 23: Deko3DDiscardNextDraw(cl); break;
                case 24: Deko3DFlushL2(cl); break;
                case 25: cl->discardTexture(w->tex[r() % 6].get()); break;
                case 26: { const uint32_t v[8] = {motion(), 2, 3, 4}; Deko3DPushUniform(cl, w->buf[1]->gpu + 1024, 4352, 16 * (r() % 8), v, 32); break; }  // into memory that is not a kept buffer's (nor zero)
                default: break;
                }
                if (pipeline != i.pipeline) { cl->setPipeline(w->gp[i.pipeline].get()); pipeline = i.pipeline; if (w->gp[pipeline]->dynamicDepthBias && i.ownBias) cl->setDepthBias(float(i.seed % 4), 0.0f, 0.0f); }
                // Its constants: some words of the vertex shader's, now and then the pixel shader's and those of both.
                { Rng own(i.seed + (i.moves ? motion() % 3 : 0)); uint32_t v[128]; for (auto &x : v) x = own(); const uint32_t offset = 64 * (own() % 60), bytes = 64 * (1 + own() % 4);
                  push(r, w->floats[0], 4352, 0, v, 64); if (own() % 3 == 0) push(r, w->floats[0], 4352, offset, v + 16, bytes); if (own() % 2) push(r, w->floats[1], 4352, 0, v, 128); if (frame >= late && own() % 4 == 0) push(r, w->shared, 2048, 16 * (own() % 90), v + 32, 16 * (1 + own() % 5)); }
                if (i.streams != 4) { RenderVertexBufferView s; RenderInputSlot is; s.buffer = RenderBufferReference(w->buf[i.streams].get(), 128 * (i.seed % 16)); s.size = 2048; is.index = i.streams % 3; is.stride = 16; cl->setVertexBuffers(i.streams % 3, &s, 1, &is); }
                const uint32_t firstInstance = i.seed % 29 == 0 ? 2 : 0; const int32_t base = i.seed % 5 == 0 ? i.base * 70000 - 9 : i.base;
                if (i.indexed) cl->drawIndexedInstanced(i.count, i.instances, i.first, base, firstInstance); else cl->drawInstanced(i.count, i.instances, i.first, firstInstance);
            }
        }
        if (query) Deko3DReportCounter(cl, w->pool.get(), queries * 2 + 1, DkCounter_SamplesPassed), queries++;
        submit(); Deko3DPrePassFrameEnds();
        for (uint32_t q = 0; q < queries; q++) out.counted.push_back(w->pool->reports[(q * 2 + 1) * 2] - w->pool->reports[q * 4]);
        for (auto &i : gpu::images) out.seen.push_back(gpu::PictureHash(i.first));
        // Each draw in front is one of the frame's, with the same in front of the rasterizer.
        for (const gpu::Drawn &b : gpu::before) { bool found = false; for (const gpu::Drawn &d : gpu::drawn) found |= d.name == b.name && d.vertex == b.vertex; if (!found && !out.unmatched++) { out.why = " frame " + std::to_string(frame); for (const gpu::Drawn &d : gpu::drawn) if (d.name == b.name) out.why += " (" + Differs(d, b, 7) + ")"; } }
        out.drawn.insert(out.drawn.end(), gpu::drawn.begin(), gpu::drawn.end()); out.before.insert(out.before.end(), gpu::before.begin(), gpu::before.end()); gpu::drawn.clear(); gpu::before.clear();
        out.seen.insert(out.seen.end(), gpu::seen.begin(), gpu::seen.end()); gpu::seen.clear(); gpu::pieces.assign(1, {});
    }
    out.shaded = gpu::shaded; out.joined = g_deko3dPrePass.draws; out.checked = g_deko3dPrePass.checked; out.differ = g_deko3dPrePass.differ; out.refused = g_deko3dPrePass.refused; out.said = g_said;
    for (auto &c : g_deko3dPrePass.closes) out.closes += c;
}

int main(int argc, char **argv) {
    const uint32_t first = argc > 1 ? atoi(argv[1]) : 1, last = argc > 2 ? atoi(argv[2]) : 20, frames = 36; g_plain = argc > 3;
    if (argc > 6) {  // SEED SEED - PLAIN MODE FILE: one seed's words (plain_draws_test.py)
        g_plain = false; g_plainDraws = atoi(argv[4]); gpu::kept = fopen(argv[6], "wb"); Trace t; Frames(first, Mode(atoi(argv[5])), 12, false, t); fclose(gpu::kept);
        const Deko3DStats &s = GetDeko3DStats();
        printf("%llu %llu %llu %llu %llu\n", (unsigned long long)t.drawn.size(), (unsigned long long)s.plainDraws, (unsigned long long)s.plainBases, (unsigned long long)s.plainInstanced, (unsigned long long)s.plainUnknown);
        return 0;
    }
    uint64_t draws = 0, joined = 0, shaded[2] = {}, checked = 0, refused = 0, looks = 0, closes = 0; int wrong = 0;
    for (uint32_t seed = first; seed <= last && wrong < 5; seed++) {
        Trace t[3]; for (int m = 0; m < 3; m++) Frames(seed, Mode(m), frames, seed % 3 == 0, t[m]);
        const auto bad = [&](const char *what, uint64_t a = 0, uint64_t b = 0) { if (wrong++ < 5) printf("seed %u: %s (%llu, %llu)\n", seed, what, (unsigned long long)a, (unsigned long long)b); };
        for (int m = 1; m < 3; m++) {
            const char *const how = m == 1 ? "with the pre-pass" : "with its check"; std::string s;
            if (t[m].drawn.size() != t[0].drawn.size()) bad((s = how + std::string(": another number of draws")).c_str(), t[0].drawn.size(), t[m].drawn.size());
            else for (size_t i = 0; i < t[0].drawn.size(); i++) if (t[0].drawn[i].whole != t[m].drawn[i].whole || t[0].drawn[i].name != t[m].drawn[i].name) {
                s = how + std::string(": a draw of the view has another state (") + std::string(t[0].drawn[i].name != t[m].drawn[i].name ? "itself" : "") + ":" + Differs(t[0].drawn[i], t[m].drawn[i], 12) + ")";
                bad(s.c_str(), i, t[0].drawn.size()); break;
            }
            if (t[m].seen != t[0].seen) bad((s = how + std::string(": another picture")).c_str());
            if (t[m].counted != t[0].counted) bad((s = how + std::string(": an occlusion query counts others")).c_str());
            if (t[m].unmatched) bad((s = how + std::string(": a draw in front is none of the view's") + t[m].why).c_str(), t[m].unmatched, t[m].before.size());
            if (t[m].before.size() != t[m].joined) bad((s = how + std::string(": draws in front that are not counted")).c_str(), t[m].before.size(), t[m].joined);
            if (t[m].differ) bad((s = how + std::string(": its own check finds a difference: ") + t[m].said.substr(0, 300)).c_str(), t[m].differ, t[m].checked);
            if (t[m].said.find("off from here on") != std::string::npos) bad((s = how + std::string(": it turned itself off: ") + t[m].said.substr(0, 200)).c_str());
        }
        draws += t[0].drawn.size(); joined += t[1].joined; shaded[0] += t[0].shaded; shaded[1] += t[1].shaded; checked += t[2].checked; refused += t[1].refused; looks += t[0].seen.size(); closes += t[1].closes;
    }
    printf("%llu draws, %llu of them drawn in front too (%llu refused, %llu groups closed), %llu looks; %llu pixels shaded, %llu with it; %llu draws checked\n", (unsigned long long)draws, (unsigned long long)joined,
           (unsigned long long)refused, (unsigned long long)closes, (unsigned long long)looks, (unsigned long long)shaded[0], (unsigned long long)shaded[1], (unsigned long long)checked);
    if (!wrong && last - first >= 9 && (joined < draws / 100 || shaded[1] >= shaded[0] || checked < 1000)) { printf("this proves too little\n"); wrong = 1; }
    return wrong != 0;
}
