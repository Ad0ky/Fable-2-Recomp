#!/usr/bin/env python3
"""Port 2358 (renut_clear_alias_repeat): a clear's other views on the same EDRAM that hold it already are not cleared again. The renderer's own
ClearAliasTargets (render/draw.cpp) over random draws, clears, resolves left in an image, new images and the renderer's own passes, once with
the key and once without: every target's image, the order the targets were bound in, what is drawn into and what is known of the depth's
Zcull data have to be the same after each step, and a fifth of the views' clears or more gone.
  python tools/tests/clear_alias_repeat_test.py        (with the faults planted: each must be seen)"""
import os
import subprocess
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
CLANG = 'C:/devkitPro/msys2/clang64/bin/clang++.exe'
DRAW = open(os.path.join(ROOT, 'app', 'src', 'renut_engine', 'gpu', 'render', 'draw.cpp'), encoding='utf-8').read().replace('\r\n', '\n')


def between(source, start, end):
    a = source.index(start)
    return source[a:source.index(end, a)]


PRELUDE = r"""
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <random>
#include <utility>
#include <vector>
#include "renut_engine/gpu/render/zcull_clear_rule.h"
using u32 = uint32_t; using namespace renut::gpu;
#define REXCVAR_GET(n) FLAGS_##n
#define REXCVAR_DEFINE_BOOL(name, value, ...) static bool FLAGS_##name = value; static Lifecycle life_##name = Lifecycle()
struct Lifecycle { Lifecycle lifecycle(int) { return *this; } }; namespace rex::cvar { struct Lifecycle { static constexpr int kInitOnly = 0; }; }
struct HostSurface;
namespace plume {
struct RenderColor { float c[4]; RenderColor(float r, float g, float b, float a) : c{r, g, b, a} {} };
struct RenderRect { int32_t left, top, right, bottom; RenderRect(int32_t l, int32_t t, int32_t r, int32_t b) : left(l), top(t), right(r), bottom(b) {} };
struct RenderFramebuffer { HostSurface *of[2]; };
struct RenderCommandList { RenderFramebuffer *drawn = nullptr; void setFramebuffer(RenderFramebuffer *f) { drawn = f; } void clearColor(uint32_t i, const RenderColor &c, const RenderRect *r, uint32_t); };
}
struct RenderScale {};
struct HostSurface { int32_t width, height; bool depth; int id; uint64_t generation, writes, bound_serial, write_seq, clear_generation, clear_writes, synced_writes, carry_cleared_frame; int handed; bool clear_known; float clear_color[4]; RenderScale scale;
  HostSurface *synced_view; std::vector<uint64_t> image; };
struct Targets { HostSurface *colors[4] = {}; uint32_t color_count = 0; HostSurface *depth = nullptr; uint32_t width = 0, height = 0; RenderScale scale; };
namespace banjo::renut_gpu { static int g_ab_off_plain = 0; }
static struct { plume::RenderFramebuffer *framebuffer = nullptr; } g_bound; static struct { uint64_t bind_serial = 0; } g_pass_state;
struct Stats { plume::RenderCommandList list, *command_list = &list; }; static Stats &State() { static Stats s; return s; }
static bool g_declines;  // (renut_clear_takes_handover off: the bind draws the resolve out)
static uint64_t g_alias_clears[2], g_generation, g_ops, g_sent; static ZcullKept g_zcull_kept; static struct { uint32_t strip_count = 0; } g_clear_from;
static bool ClearRepeatOn() { return true; } static bool AsuraClearAliases32bppOn() { return false; } static bool Mua2ScaledFixed16(const HostSurface *s) { return s->id == 3; } static bool EdramCarryOn() { return false; }
static uint64_t TextureFrameLocked() { return 0; } static plume::RenderRect ScaleRect(plume::RenderRect r, RenderScale) { return r; } static void NoteSiblingClear(HostSurface &, const plume::RenderRect &) {}
static int Edram32Kind(const HostSurface *) { return -1; } static uint32_t PackEdram32(int, const float *) { return 0; } static void UnpackEdram32(int, uint32_t, float *) {} static uint32_t PackEdramDepthStencilWord(...) { return 0; }
static void DepthColorAliasesLocked(const HostSurface *, std::vector<HostSurface *> &out) { out.clear(); }
void plume::RenderCommandList::clearColor(uint32_t i, const RenderColor &c, const RenderRect *r, uint32_t) {
  ++g_sent; HostSurface *s = drawn->of[i]; uint32_t bits[4]; std::memcpy(bits, c.c, 16);
  if (r->left <= 0 && r->top <= 0 && r->right >= s->width && r->bottom >= s->height) s->image.clear(); else s->image.push_back(uint64_t(r->right) << 32 | uint32_t(r->bottom)), s->image.push_back(uint64_t(r->left) << 32 | uint32_t(r->top));
  for (uint32_t b : bits) s->image.push_back(b); }
static void HandOverBeforeColorClearLocked(HostSurface *s, const plume::RenderRect &r, bool, bool) {
  if (r.right < s->width || r.bottom < s->height || g_declines) return;
  s->handed = 0; s->generation = ++g_generation; s->image.assign(1, ++g_ops << 40); }  // (the texture took the image: another one now)
static bool BindTargets(const Targets &t) {
  static std::map<std::pair<HostSurface *, HostSurface *>, plume::RenderFramebuffer> made;
  for (uint32_t i = 0; i < t.color_count; ++i) if (t.colors[i]->handed) t.colors[i]->handed = 0;  // (the resolve is drawn out: the image stays)
  plume::RenderFramebuffer &f = made[{t.colors[0], t.depth}]; f.of[0] = t.colors[0]; f.of[1] = t.depth;
  g_zcull_kept.Bound(g_bound.framebuffer != nullptr, t.depth, t.depth ? t.depth->generation : 0);
  if (g_bound.framebuffer != &f) { for (uint32_t i = 0; i < t.color_count; ++i) t.colors[i]->bound_serial = g_pass_state.bind_serial + 1; ++g_pass_state.bind_serial; State().command_list->setFramebuffer(&f); g_bound.framebuffer = &f; }
  return true; }
"""

MAIN = r"""
static std::vector<std::vector<uint64_t>> Run(uint64_t seed, bool on) {
  std::mt19937_64 r(seed); banjo::renut_gpu::g_ab_off_plain = on ? 0 : 2358;
  static HostSurface all[7]; const int32_t w[] = {1280, 1280, 640, 1280, 1280, 1280, 1280}, h[] = {720, 720, 720, 720, 800, 720, 720};
  g_generation = g_ops = 0; g_bound.framebuffer = nullptr; g_pass_state.bind_serial = 0; g_zcull_kept = {}; State().list.drawn = nullptr;
  for (int i = 0; i < 7; ++i) { all[i] = {}; all[i].width = w[i]; all[i].height = h[i]; all[i].id = i; all[i].depth = i > 4; all[i].generation = ++g_generation; all[i].image = {++g_ops << 40}; }
  std::vector<std::vector<uint64_t>> out; float colour[4] = {}; const bool whole_too = seed % 2; g_declines = seed % 3 == 0;
  for (int step = 0; step < 120; ++step) {
    HostSurface &s = all[r() % 5], &d = all[5 + r() % 2]; Targets t; t.colors[t.color_count++] = &s; if (r() % 2) t.depth = &d; t.width = s.width; t.height = s.height;
    switch (r() % 14) {
    case 0: case 1: { BindTargets(t); HostSurface *into = State().list.drawn->of[0]; into->image.push_back(++g_ops << 40); ++s.writes; if (into != &s) into->image.push_back(~0ull); break; }  // a draw
    case 2: s.handed = 1; break;
    case 3: if (r() % 3 == 0) { s.generation = ++g_generation; s.handed = 0; s.image.assign(1, ++g_ops << 40); } break;  // built again
    case 4: g_bound.framebuffer = nullptr; if (r() % 2) { ++s.writes; s.image.push_back(++g_ops << 40); } break;            // a pass of the renderer's
    case 5: if (t.depth) { BindTargets(t); g_zcull_kept.Cleared(&d, d.generation); } break;
    default: {
      if (r() % 5 == 0) for (float &c : colour) c = r() % 3 ? 0.0f : r() % 2 ? -0.0f : 0.5f;
      plume::RenderRect rect(0, 0, s.width, s.height); if (r() % 5 == 0) rect = plume::RenderRect(r() % 200, 0, 300 + r() % 900, 300 + r() % 400);
      const bool whole = !rect.left && rect.right >= s.width && rect.bottom >= s.height;
      if (s.handed) HandOverBeforeColorClearLocked(&s, rect, true, false);
      BindTargets(t); State().list.clearColor(0, plume::RenderColor(colour[0], colour[1], colour[2], colour[3]), &rect, 1); --g_sent;
      ++s.writes; s.clear_known = whole; s.clear_generation = s.generation; s.clear_writes = s.writes; std::memcpy(s.clear_color, colour, 16);
      if (Mua2ScaledFixed16(&s)) { s.clear_known = false; }  // (its own clear is scaled; here only its views' are)
      std::vector<std::pair<HostSurface *, HostSurface *>> views; std::vector<HostSurface *> found;
      for (HostSurface &a : all) if (&a != &s && !a.depth && (whole_too || a.id != 4)) views.emplace_back(&a, &s);
      ClearAliasTargets(t, 0xF, rect, colour, 1.0f, 0, views, found);
    } }
    std::vector<uint64_t> now;
    for (HostSurface &a : all) { now.push_back(a.image.size()); now.insert(now.end(), a.image.begin(), a.image.end()); now.push_back(a.handed); now.push_back(a.writes); now.push_back(g_zcull_kept.Stands(&a, a.generation)); }
    now.push_back(g_bound.framebuffer != nullptr);
    if (const plume::RenderFramebuffer *f = BoundFramebuffer(); f && !f->of[0]) { std::printf("the pre-pass would read what is no framebuffer\n"); std::exit(1); }
    for (HostSurface &a : all) { uint64_t later = 0; for (HostSurface &b : all) later += b.bound_serial > a.bound_serial; now.push_back(later); now.push_back(a.bound_serial == g_pass_state.bind_serial); }  // (the order; the numbers may differ)
    out.push_back(std::move(now));
  }
  return out;
}
int main() {
  uint64_t sent[2] = {};
  for (uint64_t seed = 1; seed <= 4000; ++seed) {
    g_sent = 0; const auto a = Run(seed, false); sent[0] += g_sent; g_sent = 0; const auto b = Run(seed, true); sent[1] += g_sent;
    for (size_t i = 0; i < a.size(); ++i) if (a[i] != b[i]) { size_t k = 0; while (k < a[i].size() && k < b[i].size() && a[i][k] == b[i][k]) ++k; std::printf("run %llu, step %zu: differs at word %zu of %zu\n", (unsigned long long)seed, i, k, a[i].size()); return 1; }
  }
  std::printf("%llu clears of other views, %llu with the key; the same images, order and Zcull data\n", (unsigned long long)sent[0], (unsigned long long)sent[1]);
  return sent[1] * 5 > sent[0] * 4;
}
"""


def program(draw):
    code = between(draw, 'alignas(16) static char g_view_left_out[16];', 'bool ViewCullWanted() {')
    code += between(draw, 'REXCVAR_DEFINE_BOOL(renut_clear_alias_repeat,', 'inline bool IntoSwapImageOn() {')
    with tempfile.TemporaryDirectory() as tmp:
        path, exe = os.path.join(tmp, 'views.cpp'), os.path.join(tmp, 'views.exe')
        open(path, 'w', encoding='utf-8').write(PRELUDE + code + MAIN)
        env = dict(os.environ, PATH=os.path.dirname(CLANG) + os.pathsep + os.environ['PATH'])
        r = subprocess.run([CLANG, '-std=c++20', '-O1', '-static', '-w', '-I', os.path.join(ROOT, 'app', 'src'), path, '-o', exe], capture_output=True, text=True, env=env)
        if r.returncode:
            sys.exit('clear_alias_repeat_test: does not compile:\n' + r.stderr[:3500])
        r = subprocess.run([exe], capture_output=True, text=True, env=env, timeout=100)
        return r.returncode, r.stdout.strip()


FAULTS = {
    'a view that a resolve was left in': ('return !view->handed && view->clear_known', 'return view->clear_known'),
    'a view with another image': ('view->clear_generation == view->generation && ', ''),
    'a view drawn into since': ('view->clear_writes == view->writes &&\n', 'true &&\n'),
    'another colour': (' &&\n         std::memcmp(view->clear_color, color, sizeof(view->clear_color)) == 0', ''),
    'a clear of a part': ('const bool follows = repeat_on && whole(alias);', 'const bool follows = repeat_on;'),
    'the order of the binds': ('      alias->bound_serial = ++g_pass_state.bind_serial;  // the place', '      // the place'),
    'the target taken as still bound': ('      g_bound.framebuffer = ViewLeftOut();\n', ''),
    'a pass of the renderer\'s in its place': ('      g_bound.framebuffer = ViewLeftOut();\n', '      g_bound.framebuffer = nullptr;\n'),
    'the pre-pass given the place holder': ('(g_view_left_out) ? nullptr : g_bound.framebuffer;', '(g_view_left_out) ? g_bound.framebuffer : g_bound.framebuffer;'),
    'the view\'s writes not followed': ('      alias->clear_writes = alias->writes;\n', '      alias->clear_writes = alias->writes + 1;\n'),
}


def main():
    status, out = program(DRAW)
    print(out)
    if status:
        sys.exit('clear_alias_repeat_test: failed')
    for what, (old, new) in FAULTS.items():
        if DRAW.count(old) != 1:
            sys.exit('clear_alias_repeat_test: %s: %d places' % (what, DRAW.count(old)))
        status, out = program(DRAW.replace(old, new))
        print('planted (%s): %s' % (what, out.split('\n')[0] if status else 'NOT SEEN'))
        if not status:
            sys.exit('clear_alias_repeat_test: failed')
    print('clear_alias_repeat_test: ok')


if __name__ == '__main__':
    main()
