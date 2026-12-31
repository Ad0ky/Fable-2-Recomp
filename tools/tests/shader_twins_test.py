#!/usr/bin/env python3
"""banjo-nx (2026-12-30, banjo_gpu1_other_cache, A/B 4320; plume_deko3d_twins.h): a second DKSH cache's code for every shader. The program's own
functions (cut out of plume and the renderer) with stand-ins for deko3d: which variants get a twin, which shaders a bind takes in either half, what
is counted; the second cache read by index, by a walk, as version 1 and 2 cut short; faults planted on purpose are found.

    python tools/tests/shader_twins_test.py
"""
import os
import re
import shutil
import struct
import subprocess
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
PLUME = os.path.join(ROOT, 'app', 'thirdparty', 'plume')
read = lambda *p: open(os.path.join(ROOT, *p), encoding='utf-8').read().replace('\r\n', '\n')


def piece(text, start, end):
    a = text.index(start)
    return text[a:text.index(end, a) + len(end)]


commands = read('app', 'thirdparty', 'plume', 'plume_deko3d_commands.cpp')
device = read('app', 'thirdparty', 'plume', 'plume_deko3d.cpp')
renderer = read('app', 'src', 'renut_engine', 'gpu', 'banjo_renut_deko3d.cpp')
twins_h = read('app', 'thirdparty', 'plume', 'plume_deko3d_twins.h')

TAKE = piece(commands, '    [[gnu::noinline, gnu::cold]] const Deko3DGraphicsPipeline *Deko3DCommandList::takeTwins', '\n    }\n')
GIVE = piece(device, '    [[gnu::cold, gnu::noinline]] void Deko3DDevice::giveTwin', '\n    }\n')
SET = piece(device, '    void Deko3DSetTwins(uint32_t which, bool on)', '\n    }\n')
# (Port 2480's reads that are tried again have their own test, dksh_card_read_test.py.)
READ = 'static bool CardRead(FILE *f, long at, void *out, size_t size, int = 0) {\n' \
    '  return std::fseek(f, at, SEEK_SET) == 0 && std::fread(out, 1, size, f) == size;\n}\n' + piece(renderer, 'constexpr size_t kRecordHead = 12;', '\n}\n') + piece(renderer, 'bool RecordHeadIs(', '\n}\n') + \
    piece(renderer, 'bool ReadRecord(FILE *f', '\n}\n') + piece(renderer, 'bool RecordMagicOk(', '\n}\n') + \
    piece(renderer, 'struct CacheIndexHead {', 'constexpr uint64_t kIndexAtMask = 0xFFFFFFFFFFull;\n') + \
    piece(renderer, 'bool ReadCacheHead(', '\n}\n') + piece(renderer, 'long ReadCacheIndex(', '\n}\n') + \
    piece(renderer, 'long WalkCacheRecords(', '\n}\n') + piece(renderer, 'void WriteCacheIndex(', '\n}\n')
OTHER = piece(renderer, 'DkshCache g_other_cache;', '  plume::Deko3DSetTwins(plume::kTwinOtherCode, true);\n}\n')

SRC = r'''
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>
#include "twins.h"
struct DkShader { uint32_t w[32]; };
struct Deko3DShaderVariant {
  uint32_t vsInputs = ~0u; bool valid = false; uint32_t words = 0;
  DkShader shader{};
  const Deko3DShaderVariant *twin = nullptr;
  plume::Deko3DTwin twinKind = plume::Deko3DTwin::None;
  const Deko3DShaderVariant *usual = nullptr;
  static const Deko3DShaderVariant *of(const DkShader *s) { return reinterpret_cast<const Deko3DShaderVariant *>(reinterpret_cast<const char *>(s) - offsetof(Deko3DShaderVariant, shader)); }
};
struct Deko3DStats { std::atomic<uint64_t> twinsOther{0}, twinsSame{0}, twinsMissing{0}, twinBytes{0}, twinBindsOther{0}, twinBindsSame{0}, twinBindsMissing{0}, twinBindsOwn{0}, usualBinds{0}, pointStripUsual{0}; };
namespace plume {
using Deko3DShaderCacheLookup = std::function<bool(uint64_t, std::vector<uint8_t> &)>;
uint32_t g_deko3dTwins = 0;
static Deko3DShaderCacheLookup g_twinLookup;
void SetDeko3DTwinCache(Deko3DShaderCacheLookup l) { g_twinLookup = std::move(l); }
Deko3DStats g_deko3dStats;
Deko3DStats &GetDeko3DStats() { return g_deko3dStats; }
@SET@
const DkShader *const kUnknown = reinterpret_cast<const DkShader *>(uintptr_t(1));
struct Deko3DGraphicsPipeline { const DkShader *stageShaders[3] = {}; std::unique_ptr<Deko3DGraphicsPipeline> usual; };
static int g_given = 0;
void Deko3DGiveShaderWords(int, Deko3DShaderVariant &v) { v.words = v.shader.w[0]; ++g_given; }
struct Deko3DDevice {
  int dk = 0; std::mutex variantMutex; std::vector<std::unique_ptr<Deko3DShaderVariant>> twins; bool refuse = false;
  bool loadCode(const std::vector<uint8_t> &d, DkShader &s, const char *, Deko3DShaderVariant *) { if (refuse) return false; memcpy(&s.w[0], d.data() + 60, 4); return true; }
  void giveTwin(uint64_t key, const std::vector<uint8_t> &dksh, const char *what, Deko3DShaderVariant &variant);
};
@GIVE@
struct Deko3DCommandList {
  const Deko3DGraphicsPipeline *graphicsPipeline = nullptr; const DkShader *boundShaders[3] = {kUnknown, kUnknown, kUnknown};
  static void bumpStat(std::atomic<uint64_t> &c) { c++; }
  const Deko3DGraphicsPipeline *takeTwins(const Deko3DGraphicsPipeline *p, const DkShader *(&want)[3]);
  // the head of setPipeline, its text checked by the test
  bool bind(const Deko3DGraphicsPipeline *p) {
    const DkShader *want[3] = {p->stageShaders[0], p->stageShaders[1], p->stageShaders[2]};
    if (g_deko3dTwins) p = takeTwins(p, want);
    if (p == graphicsPipeline && want[0] == boundShaders[0] && want[1] == boundShaders[1] && want[2] == boundShaders[2]) return false;
    graphicsPipeline = p;
    for (int i = 0; i < 3; i++) boundShaders[i] = want[i];
    return true;
  }
};
@TAKE@
}  // namespace plume
// ---- the renderer's side
#define REXCVAR_GET(x) g_##x
static std::string g_banjo_gpu1_other_cache; static bool g_renut_dksh_record_check = true;
#define REXLOG_INFO(...) (void)0
#define REXLOG_WARN(...) ++g_warned
static int g_warned = 0;
static bool g_listed = true; static bool AbListed(int target) { return target == 4320 && g_listed; }
constexpr uint32_t kDkshMagic = 0x48534B44u, kZstdMagic = 0xFD2FB528u, kCacheMaxDict = 4u << 20;
constexpr char kCacheTag[16] = "uam110-sw8-bnx7";
struct ZSTD_DDict {}; static ZSTD_DDict g_dict; static ZSTD_DDict *ZSTD_createDDict(const void *, size_t) { return &g_dict; }
struct DkshUnpacked { uint64_t bytes = 0, ns = 0; };
struct DkshCache { std::mutex mutex, file_mutex; FILE *file = nullptr; std::unordered_map<uint64_t, std::pair<long, uint32_t>> index; long end = 0, records_at = 24; ZSTD_DDict *dict = nullptr; std::string path; };

struct Path { std::string s; std::string string() const { return s; } };
static Path DekoFile(const std::string &n) { return {n}; }
@READ@
static bool DkshOfRecord(std::vector<uint8_t> &d, ZSTD_DDict *dict, DkshUnpacked &) { uint32_t m; memcpy(&m, d.data(), 4); return m == kDkshMagic || (m == kZstdMagic && dict); }
@OTHER@
// How many variants the choice asks for with and without taking the twins.
static int Looks(const DkShader *s, bool take) { const DkShader *want[3] = {s, s, s}; int n = 0; plume::Deko3DTakeTwins(want, [&](const DkShader *x) { ++n; return Deko3DShaderVariant::of(x); }, take); return n; }
static int failed = 0;
static void Check(const char *what, bool ok) { std::printf("%s %s\n", ok ? "ok   " : "FAIL ", what); failed += !ok; }
static std::vector<uint8_t> Body(uint32_t mark, uint32_t size = 256) { std::vector<uint8_t> b(size, uint8_t(size)); memcpy(b.data(), &kDkshMagic, 4); memcpy(b.data() + 60, &mark, 4); return b; }
static void Put(FILE *f, uint64_t key, const std::vector<uint8_t> &b) { const uint32_t n = uint32_t(b.size()); fwrite(&key, 8, 1, f); fwrite(&n, 4, 1, f); fwrite(b.data(), 1, n, f); }
int main() {
  using namespace plume;
  // The file: shader k has code 1000 + k in the second cache; 3 and 13 the first cache's own, 5 and 15 are not there; the last record is cut short.
  for (int version = 1; version <= 2; ++version) {
    FILE *f = fopen("other.bin", "wb"); char head[24] = {'B', 'D', 'K', 'C', char(version), 0, 0, 0}; memcpy(head + 8, kCacheTag, 16); fwrite(head, 1, 24, f);
    if (version == 2) { const uint32_t n = 64; const std::vector<uint8_t> d(64, 7); fwrite(&n, 4, 1, f); fwrite(d.data(), 1, 64, f); }
    for (uint64_t k = 1; k <= 20; ++k) if (k != 5 && k != 15) Put(f, k, Body(k == 3 || k == 13 ? uint32_t(k) : uint32_t(1000 + k), 256 + 4 * uint32_t(k)));
    const uint64_t half = 99; fwrite(&half, 8, 1, f); fclose(f); remove("other.bin.idx");
    for (int start = 0; start < 2; ++start) {  // by the walk, then by the index it wrote
      g_other_cache.index.clear(); g_other_cache.dict = nullptr; g_other_cache.records_at = 24; g_twinLookup = nullptr; g_deko3dTwins = 0; g_banjo_gpu1_other_cache = "other.bin";
      LoadOtherCache();
      FILE *x = fopen("other.bin.idx", "rb"); Check("the index is written", x != nullptr); if (x) fclose(x);
      Check("18 variants", g_other_cache.index.size() == 18); Check("the binds take twins", g_deko3dTwins == 1);
      std::vector<uint8_t> d; bool right = true;
      for (uint64_t k = 1; k <= 20; ++k) { const bool there = OtherCacheLookup(k, d); uint32_t m = 0; if (there) memcpy(&m, d.data() + 60, 4); right &= k == 5 || k == 15 ? !there : there && d.size() == 256 + 4 * k && m == (k == 3 || k == 13 ? k : 1000 + k); }
      Check("each record is its key's", right);
      uint64_t asked = 0; const uint64_t only = g_other_cache_only;  // a first cache with the even keys: the others are the second one's
      const auto both = OrOtherCache([&](uint64_t k, std::vector<uint8_t> &o) { ++asked; if (k % 2) return false; o = Body(uint32_t(50 + k)); return true; });
      bool falls = true;
      for (uint64_t k = 1; k <= 22; ++k) { d.clear(); const bool there = both(k, d); uint32_t m = 0; if (there) memcpy(&m, d.data() + 60, 4); const bool second = k <= 20 && k != 5 && k != 15;
        falls &= OtherCacheHas(k) == second && there == (k % 2 == 0 || second) && (!there || m == (k % 2 == 0 ? 50 + k : k == 3 || k == 13 ? k : 1000 + k)); }
      Check("what the first cache lacks is the second one's", falls && asked == 22 && g_other_cache_only == only + 8); fclose(g_other_cache.file); g_other_cache.file = fopen("other.bin", "rb");
    }
  }
  Deko3DDevice dev; std::vector<std::unique_ptr<Deko3DShaderVariant>> first(21); Deko3DStats &st = GetDeko3DStats();
  for (uint64_t k = 1; k <= 20; ++k) { first[k] = std::make_unique<Deko3DShaderVariant>(); first[k]->shader.w[0] = uint32_t(k); first[k]->valid = true; dev.refuse = k == 7; dev.giveTwin(k, Body(uint32_t(k), 256 + 4 * uint32_t(k)), "", *first[k]); }
  Check("15 twins, 2 the same, 3 missing", st.twinsOther == 15 && st.twinsSame == 2 && st.twinsMissing == 3 && dev.twins.size() == 15 && g_given == 15);
  // Every pair of a vertex and a pixel shader, with and without a geometry shader, in both halves, against what each half has to draw with.
  bool on = true, off = true; uint64_t n = 0, want_own = 0, looked = 0, want_other = 0, want_same = 0, want_missing = 0;
  Deko3DCommandList list; std::vector<std::unique_ptr<Deko3DGraphicsPipeline>> kept;
  const auto code = [](uint64_t k, bool half) { return uint32_t(half && k != 3 && k != 13 && k != 5 && k != 15 && k != 7 ? 1000 + k : k); };
  const auto lost = [](uint64_t k) { return k == 5 || k == 15 || k == 7; };
  for (uint64_t v = 1; v <= 20; ++v) for (uint64_t p = 0; p <= 20; ++p) for (uint64_t g : {uint64_t(0), uint64_t(1 + (v * 7 + p) % 20)}) {
    auto pipe = std::make_unique<Deko3DGraphicsPipeline>(); pipe->stageShaders[0] = &first[v]->shader; pipe->stageShaders[1] = g ? &first[g]->shader : nullptr; pipe->stageShaders[2] = p ? &first[p]->shader : nullptr;
    for (const bool half : {true, false, true}) {
      Deko3DSetTwins(kTwinOwnCode, !half); Deko3DSetTwins(kTwinOtherCode, half); const bool bound = list.bind(pipe.get()); const uint64_t ks[3] = {v, g, p};
      for (int i = 0; i < 3; ++i) { const DkShader *s = list.boundShaders[i]; const bool ok = ks[i] ? s && s->w[0] == code(ks[i], half) && (!half || Deko3DShaderVariant::of(s)->words == (s->w[0] > 1000 ? s->w[0] : 0)) : !s; (half ? on : off) &= ok; }
      if (half && bound) { const bool miss = lost(v) || (g && lost(g)) || (p && lost(p)); const bool other = code(v, true) != v || (g && code(g, true) != g) || (p && code(p, true) != p); miss ? ++want_missing : other ? ++want_other : ++want_same; }
      if (!half && bound) { ++want_own; for (const uint64_t k : ks) looked += k != 0; }
      const bool again = list.bind(pipe.get()); on &= !again; ++n;
    }
    kept.push_back(std::move(pipe));
  }
  Check("the on half draws with the second cache's code", on); Check("the off half with the first one's", off);
  Check("what was compared is counted", st.twinBindsOther == want_other && st.twinBindsSame == want_same && st.twinBindsMissing == want_missing);
  std::printf("%llu binds; other code %llu, the same %llu, a stage missing %llu\n", (unsigned long long)n, (unsigned long long)want_other, (unsigned long long)want_same, (unsigned long long)want_missing);
  Check("the off half's binds are counted as its own, and it looks at each stage's twin as the on half does", st.twinBindsOwn == want_own && want_own && Looks(&first[1]->shader, true) == Looks(&first[1]->shader, false) && Looks(&first[1]->shader, false) == 3);
  Deko3DSetTwins(kTwinOwnCode, false);
  Check("all three kinds seen", want_other && want_same && want_missing);
  // The two choices together (A/B 4320 with 4321 / 4322): the usual shaders in a point pipeline's place, then their code in either cache.
  { Deko3DGraphicsPipeline few; few.stageShaders[0] = &first[1]->shader; few.stageShaders[1] = &first[2]->shader; few.stageShaders[2] = &first[4]->shader;
    first[1]->usual = first[6].get(); first[2]->usual = first[8].get(); bool right = true; const uint64_t before = st.usualBinds; uint64_t taken = 0;
    for (int m = 0; m < 24; ++m) { const uint32_t which = uint32_t(m * 5) % 8; for (const uint32_t b : {1u, 2u, 4u}) Deko3DSetTwins(b, which & b);
      list.graphicsPipeline = nullptr; list.bind(&few); const uint64_t v = which & 6 ? 6 : 1, g = which & 2 ? 8 : 2; taken += (which & 6) != 0;
      right &= g_deko3dTwins == which && list.boundShaders[0]->w[0] == code(v, which & 1) && list.boundShaders[1]->w[0] == code(g, which & 1) && list.boundShaders[2]->w[0] == code(4, which & 1); }
    Check("the usual shaders with either cache's code", right && st.usualBinds == before + taken);
    for (const uint32_t b : {1u, 2u, 4u}) Deko3DSetTwins(b, false); }
  // A/B 4324: the usual pipeline behind a point strip, alone and with the other choices; one without a pipeline behind it stays.
  { auto behind = std::make_unique<Deko3DGraphicsPipeline>(); behind->stageShaders[0] = &first[1]->shader; behind->stageShaders[1] = &first[2]->shader; behind->stageShaders[2] = &first[4]->shader;
    Deko3DGraphicsPipeline strip, plain; strip.stageShaders[0] = &first[9]->shader; strip.stageShaders[2] = plain.stageShaders[2] = &first[4]->shader; plain.stageShaders[0] = &first[10]->shader;
    const Deko3DGraphicsPipeline *const b0 = behind.get(); strip.usual = std::move(behind); bool right = true; const uint64_t before = st.pointStripUsual; uint64_t taken = 0;
    for (int m = 0; m < 96; ++m) { const uint32_t which = uint32_t(m * 5) % 32 & ~8u; for (const uint32_t b : {1u, 2u, 4u, 16u}) Deko3DSetTwins(b, which & b);
      list.graphicsPipeline = nullptr; list.bind(&strip); const bool back = which & 16; taken += back; const uint64_t v = !back ? 9 : which & 6 ? 6 : 1, g = !back ? 0 : which & 2 ? 8 : 2;
      right &= g_deko3dTwins == which && list.graphicsPipeline == (back ? b0 : &strip) && list.boundShaders[0]->w[0] == code(v, which & 1) && (g ? list.boundShaders[1]->w[0] == code(g, which & 1) : !list.boundShaders[1]) && list.boundShaders[2]->w[0] == code(4, which & 1);
      right &= !list.bind(&strip); list.bind(&plain); right &= list.graphicsPipeline == &plain && list.boundShaders[0]->w[0] == code(10, which & 1) && !list.boundShaders[1]; }
    Check("the usual pipeline behind a point strip", right && taken && st.pointStripUsual == before + taken);
    for (const uint32_t b : {1u, 2u, 4u, 16u}) Deko3DSetTwins(b, false); }
  fclose(g_other_cache.file);
  // 4320 not among the A/B's targets: the second cache's code at loading, nothing at the binds.
  for (const bool listed : {false, true}) {
    g_listed = listed; g_other_cache.index.clear(); g_other_cache.file = nullptr; g_twinLookup = nullptr; g_deko3dTwins = 0; g_banjo_gpu1_other_cache = "other.bin"; LoadOtherCache();
    Check(listed ? "4320 timed: the binds choose" : "4320 not timed: the binds look up nothing", g_deko3dTwins == (listed ? 1u : 0u) && bool(g_twinLookup) == listed);
    Deko3DSetTwins(kTwinOtherCode, true); Deko3DSetTwins(kTwinOwnCode, false); Check("asked for all the same", g_deko3dTwins == (listed ? 1u : 0u));
    uint64_t asked = 0, second = 0; const uint64_t only = g_other_cache_only, taken = g_other_cache_taken; std::vector<uint8_t> d; bool right = true;
    const auto both = OrOtherCache([&](uint64_t k, std::vector<uint8_t> &o) { ++asked; if (k % 2) return false; o = Body(uint32_t(50 + k)); return true; });
    for (uint64_t k = 1; k <= 22; ++k) { d.clear(); const bool there = both(k, d), has = k <= 20 && k != 5 && k != 15; uint32_t m = 0; if (there) memcpy(&m, d.data() + 60, 4); second += has;
      const uint32_t others = uint32_t(k == 3 || k == 13 ? k : 1000 + k); right &= there == (k % 2 == 0 || has) && (!there || m == (listed ? k % 2 == 0 ? uint32_t(50 + k) : others : has ? others : uint32_t(50 + k))); }
    Check(listed ? "4320 timed: the first cache's code first" : "4320 not timed: the second cache's code where it has some, else the first one's",
          right && (listed ? asked == 22 && g_other_cache_only == only + 8 && g_other_cache_taken == taken : asked == 22 - second && g_other_cache_only == only && g_other_cache_taken == taken + second && second == 18));
    fclose(g_other_cache.file); g_other_cache.file = nullptr; }
  g_listed = true; g_twinLookup = nullptr; g_deko3dTwins = 0; g_banjo_gpu1_other_cache = "no such file"; LoadOtherCache(); Deko3DSetTwins(kTwinOtherCode, true);
  Check("a cache that is not there changes nothing", g_deko3dTwins == 0 && g_warned == 1);
  return failed != 0;
}
'''


def build(take=TAKE, give=GIVE, other=OTHER, header=twins_h):
    tmp = tempfile.mkdtemp()
    try:
        open(os.path.join(tmp, 'twins.h'), 'w').write(header)
        src = SRC.replace('@TAKE@', take).replace('@GIVE@', give).replace('@OTHER@', other).replace('@SET@', SET).replace('@READ@', READ)
        open(os.path.join(tmp, 't.cpp'), 'w').write(src)
        cxx = shutil.which('clang++') or 'C:/devkitPro/msys2/clang64/bin/clang++.exe'
        exe = os.path.join(tmp, 't.exe')
        r = subprocess.run([cxx, '-std=c++20', '-O1', '-Wno-invalid-offsetof', '-o', exe, os.path.join(tmp, 't.cpp')], capture_output=True, text=True)
        if r.returncode:
            return 2, r.stderr[:3000]
        r = subprocess.run([exe], cwd=tmp, capture_output=True, text=True, timeout=60)
        return r.returncode, r.stdout
    finally:
        shutil.rmtree(tmp, ignore_errors=True)


def main():
    code, out = build()
    print(out)
    bad = code != 0
    head = piece(commands, '    void Deko3DCommandList::setPipeline(const RenderPipeline *pipeline) {', 'graphicsPipeline = p;')
    order = head.index('takeTwins(p, want)') < head.index('if (p == before &&')
    print('ok    the twins are taken before the bind is found made' if order else 'FAIL  the twins are taken too late')
    calls = piece(commands, 'void Deko3DCommandList::setPipelineByCalls(', '        if (vertexInput) {')
    own = 'p->shaders' in re.sub(r'//.*', '', calls)
    print('FAIL  a list\'s first bind by calls takes the pipeline\'s own shaders' if own else 'ok    a list\'s first bind by calls takes the wanted shaders')
    bad |= not order or own
    faults = [
        ('the usual pipeline with the strip\'s shaders', dict(take=TAKE.replace('            std::copy_n(p->stageShaders, 3, want);\n', ''))),
        ('the strip pipeline in the off half', dict(take=TAKE.replace('which & kTwinUsualPoints && p->usual', 'false'))),
        ('a missing twin taken for a found one', dict(give=GIVE.replace('variant.twinKind = Deko3DTwin::Missing;\n            g_deko3dStats.twinsMissing++;\n            return;\n        }\n        if (other', 'variant.twinKind = Deko3DTwin::Same;\n            g_deko3dStats.twinsMissing++;\n            return;\n        }\n        if (other'))),
        ('the off half takes the twins too', dict(header=twins_h.replace('Deko3DTwin::Other && take)', 'Deko3DTwin::Other)'))),
        ('the off half goes past them', dict(take=TAKE.replace('other || which & kTwinOwnCode ?', 'other ?'))),
        ('the vertex shader alone changed', dict(header=twins_h.replace('for (const Shader *&s : want) {', 'for (const Shader *&s : want) {\n            if (&s != &want[0]) continue;'))),
        ('its words not caught', dict(give=GIVE.replace('Deko3DGiveShaderWords(dk, *twin);', ''))),
        ('a bind made again counted', dict(take=TAKE.replace('if (p == graphicsPipeline &&', 'if (false &&'))),
        ('a missing stage not said', dict(header=twins_h.replace('kinds & (1u << uint32_t(Deko3DTwin::Missing) | 1u << uint32_t(Deko3DTwin::None))', 'false'))),
        ('the usual shaders taken after their twins', dict(take=TAKE.replace('        const bool usual = Deko3DTakeUsual(want, which, variantOf);\n', '').replace(
            'Deko3DTwin::None;\n        if (p == ', 'Deko3DTwin::None;\n        const bool usual = Deko3DTakeUsual(want, which, variantOf);\n        if (p == '))),
        ('the second cache asked first', dict(other=OTHER.replace('    if (first(key, dksh))\n      return true;\n', '').replace('    return there;\n', '    return there || first(key, dksh);\n'))),
        ('the second cache not taken at loading', dict(other=OTHER.replace('    if (g_other_cache_first && OtherCacheLookup(key, dksh)) {', '    if (false) {'))),
        ('the binds still asked', dict(other=OTHER.replace('  if (g_other_cache_first)\n    return;\n', ''))),
        ('the choice at the binds never', dict(other=OTHER.replace('g_other_cache_first = !AbListed(4320);', 'g_other_cache_first = true;'))),
        ('the dictionary not skipped', dict(other=OTHER.replace('c.records_at = long(sizeof(head)) + 4 + long(dict_size);', ''))),
    ]
    for name, change in faults:
        assert all(v != dict(take=TAKE, give=GIVE, other=OTHER, header=twins_h)[k] for k, v in change.items()), name
        code, out = build(**change)
        found = code not in (0, 2)  # (1: a check said so; else it crashed: 2 is a fault that does not compile)
        bad |= not found
        print(('ok    found: ' if found else 'FAIL  not found: ') + name + ('' if code != 2 else ' (does not compile)\n' + out))
    print('shader_twins_test:', 'FAILED' if bad else f'all ok, {len(faults)} of {len(faults)} faults found')
    return bad


if __name__ == '__main__':
    sys.exit(main())
