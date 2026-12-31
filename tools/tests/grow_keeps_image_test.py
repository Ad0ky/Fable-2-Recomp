# Port 2448 (render/surfaces.cpp GrownImage, MakeTargetLocked, GrowDepthToColourLocked): a target made larger keeps its picture.
#   python tools/tests/grow_keeps_image_test.py
# The three as they stand in surfaces.cpp, with stand-ins whose images hold pixels: what was in the target has to be in the larger one, and
# nothing may be copied where it can not be (another format, samples, the swap chain's image, a depth target on Direct3D 12). Then planted
# mistakes.
import os
import subprocess
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
CLANG = os.environ.get('CLANGXX', 'clang++')
TEXT = open(os.path.join(ROOT, 'app/src/renut_engine/gpu/render/surfaces.cpp'), encoding='utf-8').read().replace('\r\n', '\n')


def piece(start, end='\n}\n'):
    at = TEXT.index(start)
    return TEXT[at:TEXT.index(end, at) + len(end)]


PROGRAM = r'''
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <map>
#include <memory>
#include <optional>
#include <vector>
using u32 = uint32_t;
#define REXCVAR_GET(x) x
#define RGPU_INFO(...) ((void)0)
static bool renut_grow_keeps_image = true, g_deko = true;
static bool IsDeko3D() { return g_deko; }
struct RenderScale { uint32_t code = 0; uint32_t Size(uint32_t v) const { return v * (code + 1); } bool operator==(const RenderScale &) const = default; };
namespace d3d { struct SurfaceDesc { u32 SurfaceInfo = 0, ColorInfo = 0, Size = 0, Format = 0; }; }
namespace plume {
enum class RenderFormat { UNKNOWN, A, B };
struct RenderSampleCount { enum E { COUNT_1 = 1, COUNT_4 = 4 }; };
using RenderSampleCounts = RenderSampleCount::E;
enum class RenderTextureLayout { UNKNOWN, DEPTH_WRITE, COLOR_WRITE, COPY_SOURCE, COPY_DEST };
enum class RenderBarrierStage { COPY };
struct RenderTexture { uint32_t w = 0, h = 0; std::vector<int> px; RenderTextureLayout layout = RenderTextureLayout::UNKNOWN; };
struct RenderTextureBarrier { RenderTexture *t; RenderTextureLayout l; RenderTextureBarrier(RenderTexture *a, RenderTextureLayout b) : t(a), l(b) {} };
struct RenderBox { int32_t l, t, r, b; RenderBox(int32_t a, int32_t c, int32_t d, int32_t e) : l(a), t(c), r(d), b(e) {} };
struct RenderTextureCopyLocation { RenderTexture *t; static RenderTextureCopyLocation Subresource(RenderTexture *t, uint32_t = 0, uint32_t = 0) { return {t}; } };
}
static int bad = 0, copies = 0, settled = 0, dropped = 0;
static void Check(bool ok, const char *what) { if (!ok && bad++ < 12) std::printf("  %s\n", what); }
namespace plume {
struct RenderCommandList {
  void barriers(RenderBarrierStage, const RenderTextureBarrier &b) { b.t->layout = b.l; }
  void discardTexture(RenderTexture *t) { std::fill(t->px.begin(), t->px.end(), -1); }
  void copyTextureRegion(const RenderTextureCopyLocation &d, const RenderTextureCopyLocation &s, uint32_t, uint32_t, uint32_t, const RenderBox *b) {
    ++copies;
    Check(d.t->layout == RenderTextureLayout::COPY_DEST && s.t->layout == RenderTextureLayout::COPY_SOURCE, "a copy without its layouts");
    Check(uint32_t(b->r) <= std::min(s.t->w, d.t->w) && uint32_t(b->b) <= std::min(s.t->h, d.t->h), "a copy past an image");
    for (int32_t y = b->t; y < b->b; ++y)
      for (int32_t x = b->l; x < b->r; ++x)
        if (uint32_t(x) < std::min(s.t->w, d.t->w) && uint32_t(y) < std::min(s.t->h, d.t->h)) d.t->px[y * d.t->w + x] = s.t->px[y * s.t->w + x];
  }
};
}
struct HostSurface {
  u32 guest_va = 0, size_word = 0, info_word = 0, format_word = 0, color_info_word = 0;
  uint32_t width = 0, height = 0; RenderScale scale; bool depth = false, stencil_used = false, edram_wiped = false;
  plume::RenderFormat format = plume::RenderFormat::A; plume::RenderSampleCounts samples = plume::RenderSampleCount::COUNT_1;
  std::unique_ptr<plume::RenderTexture> texture; uint64_t generation = 0, writes = 0, table_key = 0, edram_wiped_generation = 0;
  int8_t swap_index = -1; HostSurface *restore_held = nullptr;
};
static std::map<uint64_t, std::unique_ptr<HostSurface>> g_targets;
static std::vector<std::unique_ptr<plume::RenderTexture>> g_retired;
static uint64_t g_sasrt_table_epoch = 0, g_next = 1;
static bool g_builds = true;
static plume::RenderFormat g_format = plume::RenderFormat::A;
static bool LogLimited(uint32_t &n, uint32_t most) { return n++ < most; }
static void LookupsChangedLocked() {}
static void TargetsChangedLocked() {}
static void TakeKeptEdramClearLocked(HostSurface *) {}  // port 2270: a clear kept for a target that is not made yet
static void DepthRestoreHeldEndLocked(HostSurface *s, bool forget) {
  if (!s->restore_held) return;
  s->restore_held = nullptr;
  if (forget) { ++dropped; return; }
  ++settled;
  std::fill(s->texture->px.begin(), s->texture->px.end(), 77);
}
static void RetireTarget(HostSurface &s) {
  DepthRestoreHeldEndLocked(&s, true);
  s.stencil_used = false;
  g_retired.push_back(std::move(s.texture));
}
static bool BuildTarget(HostSurface &s, const d3d::SurfaceDesc &d, uint32_t w, uint32_t h, RenderScale scale) {
  s.width = std::max(d.Size & 0xFFFF, w), s.height = std::max(d.Size >> 16, h), s.scale = scale, s.format = g_format, s.samples = plume::RenderSampleCount::COUNT_1, s.generation = g_next++;
  if (!g_builds) return false;
  s.texture = std::make_unique<plume::RenderTexture>();
  s.texture->w = scale.Size(s.width), s.texture->h = scale.Size(s.height);
  s.texture->px.assign(size_t(s.texture->w) * s.texture->h, 0);
  return true;
}
static void TransitionSurfaceLocked(HostSurface *s, plume::RenderTextureLayout l) { s->texture->layout = l; }
struct Video { static plume::RenderCommandList *CommandListLocked() { static plume::RenderCommandList c; return &c; } };
static HostSurface *FindHostSurfaceLocked(u32) { return g_targets.begin()->second.get(); }
@BODY@
static HostSurface &Target(bool depth, uint32_t w, uint32_t h, uint32_t scale) {
  g_targets.clear();
  g_retired.clear();
  auto &t = g_targets[5] = std::make_unique<HostSurface>();
  g_format = plume::RenderFormat::A;
  t->depth = depth, t->size_word = h << 16 | w;
  d3d::SurfaceDesc d; d.Size = t->size_word;
  BuildTarget(*t, d, 0, 0, RenderScale{scale});
  for (uint32_t i = 0; i < t->texture->px.size(); ++i) t->texture->px[i] = int(1000 + i);
  t->writes = 3;
  return *t;
}
static bool Kept(const HostSurface &s, uint32_t w, uint32_t h) {
  for (uint32_t y = 0; y < s.texture->h; ++y)
    for (uint32_t x = 0; x < s.texture->w; ++x) {
      const int v = s.texture->px[y * s.texture->w + x];
      if (x < w && y < h ? v != int(1000 + y * w + x) : v != -1) return false;
    }
  return true;
}
int main() {
  d3d::SurfaceDesc larger; larger.Size = 40u << 16 | 48u;
  for (int depth = 0; depth < 2; ++depth)
    for (uint32_t scale = 0; scale < 2; ++scale) {
      HostSurface &t = Target(depth, 32, 24, scale);
      t.stencil_used = depth, t.edram_wiped = true, t.edram_wiped_generation = t.generation;
      const uint32_t w = t.texture->w, h = t.texture->h;
      HostSurface *n = MakeTargetLocked(5, 0x1000, larger, 48, 40, RenderScale{scale});
      Check(n == &t && t.width == 48 && t.height == 40 && Kept(t, w, h), "the picture is lost");
      Check(t.stencil_used == bool(depth) && t.edram_wiped_generation == t.generation, "its stencil or its wipe is forgotten");
      Check(t.texture->layout == (depth ? plume::RenderTextureLayout::DEPTH_WRITE : plume::RenderTextureLayout::COLOR_WRITE), "not left as a target");
    }
  {  // wider and lower: the size keeps the larger of each side
    HostSurface &t = Target(false, 32, 24, 0);
    d3d::SurfaceDesc wide; wide.Size = 8u << 16 | 64u;
    MakeTargetLocked(5, 0x1000, wide, 64, 8, RenderScale{});
    Check(t.width == 64 && t.height == 24 && Kept(t, 32, 24), "a wider and lower surface");
  }
  {
    HostSurface &t = Target(true, 32, 24, 0);
    Check(GrowDepthToColourLocked(0x1000, &t, 48, 24) == &t && t.width == 48 && Kept(t, 32, 24), "a depth target grown to the colour target");
    HostSurface &u = Target(true, 32, 24, 0);
    HostSurface colour;
    u.restore_held = &colour, settled = dropped = 0;
    GrowDepthToColourLocked(0x1000, &u, 48, 24);
    Check(settled == 1 && !dropped && u.texture->px[0] == 77 && u.texture->px[40] == -1, "a restore that was still to come is lost");
  }
  // Nothing may be copied.
  const auto none = [&](const char *what, auto change, bool grown_depth = false) {
    HostSurface &t = Target(grown_depth, 32, 24, 0);
    copies = 0;
    change(t);
    MakeTargetLocked(5, 0x1000, larger, 48, 40, RenderScale{});
    Check(!copies, what);
    g_deko = g_builds = true, g_format = plume::RenderFormat::A;
  };
  none("copied into another format", [](HostSurface &) { g_format = plume::RenderFormat::B; });
  none("a multisampled one copied", [](HostSurface &t) { t.samples = plume::RenderSampleCount::COUNT_4; });
  none("nothing was ever written, copied all the same", [](HostSurface &t) { t.writes = 0; });
  none("copied out of the swap chain's image", [](HostSurface &t) { t.swap_index = 1; });
  none("a depth target copied in part on Direct3D 12", [](HostSurface &) { g_deko = false; }, true);
  none("copied into no image", [](HostSurface &) { g_builds = false; });
  return bad != 0;
}
'''
BODY = piece('struct GrownImage {', '\n};\n') + piece('[[gnu::noinline, gnu::cold]] static HostSurface *MakeTargetLocked(') + piece('HostSurface *GrowDepthToColourLocked(')


def run(body):
    with tempfile.TemporaryDirectory() as d:
        src, exe = os.path.join(d, 't.cpp'), os.path.join(d, 't.exe')
        open(src, 'w', encoding='utf-8').write(PROGRAM.replace('@BODY@', body))
        subprocess.run([CLANG, '-std=c++20', '-O1', '-static', '-w', src, '-o', exe], check=True)
        p = subprocess.run([exe], capture_output=True, text=True, timeout=60)
        return p.returncode, p.stdout


def main():
    failed = 0
    rc, out = run(BODY)
    print('surfaces.cpp: %s' % ('ok' if not rc else 'WRONG\n' + out))
    failed += rc != 0
    for what, a, b in [
        ('the copy at the wrong scale', 'width = from.scale.Size(from.width)', 'width = from.width'),
        ('a restore still to come dropped', 'DepthRestoreHeldEndLocked(&from, false);', ';'),
        ('another format', 'to.format != format || ', ''),
        ('a multisampled target', 'from.samples != plume::RenderSampleCount::COUNT_1 || ', ''),
        ('an empty one', '!from.writes || ', ''),
        ('the swap chain\'s image', ' || from.swap_index >= 0', ''),
        ('a depth target on Direct3D 12', 'from.depth && !IsDeko3D()', 'false'),
        ('left as a copy\'s destination', 'TransitionSurfaceLocked(&to, to.depth ?', '(void)(to.depth ?'),
        ('the wipe forgotten', 'to.edram_wiped_generation = to.generation;', ';'),
        ('the depth grown without it', 'grown.IntoLocked(*depth, cmd);', ''),
    ]:
        if BODY.count(a) != 1:
            print('planted, not placed:', what)
            failed += 1
            continue
        rc, _ = run(BODY.replace(a, b))
        print('  planted (%s): %s' % (what, 'found' if rc else 'NOT FOUND'))
        failed += rc == 0
    print('FAILED' if failed else 'ALL OK')
    return failed != 0


if __name__ == '__main__':
    sys.exit(main())
