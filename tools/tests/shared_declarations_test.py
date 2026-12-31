"""renut_shared_declarations (2026-12-29, A/B 4304): shaders drawn without a vertex declaration set share one copy of the same declaration and strides.

The real code (the list and the two places that give a shader its number, d3d/hooks/shader.cpp; the draw's look, render/draw.cpp) against shaders
bound, bound again and never bound, in any order: what a draw gets says the same elements and strides as the shader's own, and two shaders get the same
address exactly when theirs say the same. The layout's hash stands in for the real one: it leaves out where the elements lie. The verify has to be
silent. Broken forms have to be noticed."""
import os
import re
import subprocess
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
GPU = ROOT + '/app/src/renut_engine/gpu/'

HEAD = r'''
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <deque>
#include <iterator>
#include <map>
#include <memory>
#include <mutex>
#include <random>
#include <vector>
using u8 = uint8_t; using u16 = uint16_t; using u32 = uint32_t; using u64 = uint64_t;
namespace d3d { constexpr u32 kMaxStreams = 16, kFirstVertexFetchIndex = 80, kDeviceOffsetVertexDeclaration = 4; }
struct GuestVertexElement { u16 Stream, Offset; u32 Type; u8 Method, Usage, UsageIndex, pad; };
struct VertexDeclarationRecord { u32 self_va = 0; u64 layout_hash = 0, look_mark = 0; u32 elements_id = 0; std::vector<GuestVertexElement> elements; };
struct ShaderCacheEntry { u32 vertexInputCount, vertexInputOffset; };
struct ShaderVertexInput { u32 fetchIndex, format, flags, offsetDwords, strideDwords; u8 usage, usageIndex; };
struct ShaderRecord {
  u64 hash = 0; const ShaderCacheEntry *entry = nullptr;
  bool fetch_declaration_built = false; uint8_t shared_declaration = 0;
  std::shared_ptr<VertexDeclarationRecord> bound_declaration; std::unique_ptr<VertexDeclarationRecord> fetch_declaration;
  u32 bound_strides[16] = {}, applied_binding = 0, fetch_strides[16] = {};
};
enum class RecordKind { VertexShader, VertexDeclaration };
struct RecordedBinding { u32 shader_va = 0; std::shared_ptr<VertexDeclarationRecord> declaration; u32 strides[16] = {}; };
std::mutex g_bindings_mutex;
std::deque<RecordedBinding> g_bindings;
struct Ptr { template <class T> const RecordedBinding *load(T) { return nullptr; } } g_binding_ptrs[1];
constexpr u32 kBindingPtrs = 1;
bool BindingsLockFree() { return false; }
std::map<u32, ShaderRecord *> g_shaders;
ShaderRecord *FindShaderLocked(u32 va, RecordKind) { return g_shaders[va]; }
void InvalidateFastDrawForRecordLocked(const void *) {}
// (One record for shader objects with the same shader, A/B 4101: none here, each object has its own.)
struct { ShaderRecord *Find(u32, bool) { return nullptr; } ShaderRecord *Own(u32, bool *other) { *other = false; return nullptr; } } g_guest_shaders;
constexpr bool g_shared_records = true;
void ForgetShader(u32) {}
void NoteRecordedShader(u32) {}  // banjo-nx (2026-12-30): recorded_shaders_test.py
std::vector<ShaderVertexInput> g_inputs;
const ShaderVertexInput *g_activeShaderVertexInputs = nullptr;
constexpr u32 kDeclTypeUnused = 0;
u32 FetchDeclType(u32 format, u32, u32) { return format; }
void BuildDeclarationLayout(VertexDeclarationRecord &d) {  // (as the real hash: not where an element lies, nor how it is read)
  d.layout_hash = 7;
  for (const auto &e : d.elements) d.layout_hash = d.layout_hash * 31 + e.Type;
  u32 id = 1;
  for (const auto &e : d.elements) id = id * 131 + e.Offset * 7 + e.Type * 3 + e.Stream;
  d.elements_id = id;
}
int g_warned = 0;
#define RGPU_WARN(...) (void)++g_warned
#define REXCVAR_DEFINE_BOOL(...) struct Unused {}; Unused{}
bool g_on = true;
inline bool SharedDeclarationsOn() { return g_on; }
struct SharedDeclaration;
struct GuestDevice { u32 declaration; u32 U32(u32) const { return declaration; } };
struct DrawCall { u32 own_declaration = 0; };
inline const VertexDeclarationRecord *ReadStreamsOf(const VertexDeclarationRecord *d, ShaderRecord &, const DrawCall &) { return d; }  // (port 2447: read_streams_test.py)
struct Video { static u32 GuestDevice() { return 1; } };
constexpr u32 kDeviceDeclarationOffset = 100000;
VertexDeclarationRecord g_set, *g_last_declaration = nullptr; u32 g_last_declaration_va = 0;
template <class T> T *FindRecord(u32, RecordKind) { return &g_set; }
const VertexDeclarationRecord *DeviceDeclarationLocked(const GuestDevice &) { return &g_set; }
const VertexDeclarationRecord *AdoptGuestDeclarationLocked(u32) { return nullptr; }  // fable2-nx (2026-12-30): one no hook saw (none here)
const VertexDeclarationRecord *OwnDeclaration(u32, u32) { return &g_set; }
bool S4ep2MergeShaderInputsOn() { return false; }
const VertexDeclarationRecord *DeclarationWithShaderInputsLocked(const VertexDeclarationRecord *d, ShaderRecord &) { return d; }
const VertexDeclarationRecord &NoDeclaration() { static VertexDeclarationRecord none; return none; }
'''

MAIN = r'''
bool Same(const VertexDeclarationRecord &a, const VertexDeclarationRecord &b) {
  return a.elements.size() == b.elements.size() && !std::memcmp(a.elements.data(), b.elements.data(), a.elements.size() * sizeof(GuestVertexElement));
}
int main(int argc, char **) {
  const bool full = argc > 1;  // (more kinds than the list has room for)
  std::mt19937 rng(full ? 5 : 3);
  // The inputs of six shaders' contents: 1 and 2 differ in an offset alone, 3 and 4 in a stride alone, 5 has none.
  std::vector<ShaderCacheEntry> entries;
  for (u32 e = 0; e < 6; ++e) {
    entries.push_back({e == 5 ? 0u : 2u, u32(g_inputs.size())});
    if (e == 5) break;
    g_inputs.push_back({95, 5, 0, 0, e == 3 ? 6u : 8u, 0, 0});
    g_inputs.push_back({95, 6, 0, e == 2 ? 4u : 3u, e == 3 ? 6u : 8u, 1, 0});
  }
  g_activeShaderVertexInputs = g_inputs.data();
  // The formats the game binds.
  std::vector<VertexDeclarationRecord> formats(full ? 90 : 5);
  for (u32 i = 0; i < formats.size(); ++i) {
    formats[i].elements = {{0, 0, 5, 0, 0, 0, 0}, {u16(i == 1), u16(i >= 2 ? 12 + 4 * i : 12), 6, 0, 1, 0, 0}};
    BuildDeclarationLayout(formats[i]);
  }
  std::vector<std::unique_ptr<ShaderRecord>> shaders;
  int bad = 0;
  uint64_t shared = 0, own = 0, together = 0;
  const auto what = [](ShaderRecord &s, const VertexDeclarationRecord *&d, const u32 *&strides) {  // the shader's own, from its fields
    d = s.bound_declaration ? s.bound_declaration.get() : ShaderFetchDeclarationLocked(s);
    strides = s.bound_declaration ? s.bound_strides : s.fetch_strides;
  };
  for (int step = 0; step < 20000 && bad < 5; ++step) {
    if (shaders.size() < 400 && (step % 4 == 0)) {
      auto s = std::make_unique<ShaderRecord>();
      s->hash = shaders.size() + 1;
      s->entry = &entries[rng() % entries.size()];
      g_shaders[u32(shaders.size() + 1)] = s.get();
      shaders.push_back(std::move(s));
    }
    const u32 at = rng() % shaders.size();
    ShaderRecord &s = *shaders[at];
    const u32 dice = rng() % 16;
    if (dice < 3) {  // a bind, also of a shader drawn before
      RecordedBinding b;
      b.shader_va = at + 1;
      b.declaration = std::make_shared<VertexDeclarationRecord>(formats[rng() % formats.size()]);
      b.strides[0] = 24 + 4 * (rng() % (full ? 5 : 2));
      b.strides[1] = 8;
      g_bindings.push_back(b);
      ApplyBindingLocked(u32(g_bindings.size()));
    } else if (dice == 3) {
      ShaderFetchDeclarationLocked(s);  // (another asks for its fetches', bound or not)
    }
    g_on = rng() % 8 != 0;  // the A/B
    const GuestDevice device{dice == 4 ? 9u : 0u};
    const DrawCall call;
    const u32 *strides, *own_strides;
    bool from_va;
    const VertexDeclarationRecord *own_declaration, *d = step & 1 ? DrawDeclarationLocked<true>(device, call, s, strides, from_va)
                                                                  : DrawDeclarationLocked<false>(device, call, s, strides, from_va);
    if (device.declaration) {
      if (d != &g_set || strides || !from_va) { std::printf("step %d: the declaration set is not the draw's\n", step); ++bad; }
      continue;
    }
    what(s, own_declaration, own_strides);
    if (!own_declaration) {
      if (d != &NoDeclaration() || strides) { std::printf("step %d: a shader without a declaration got one\n", step); ++bad; }
      continue;
    }
    if (from_va || !strides || !Same(*d, *own_declaration) || std::memcmp(strides, own_strides, 64)) {
      std::printf("step %d: another declaration or strides than the shader's own\n", step); ++bad;
      continue;
    }
    if (d == own_declaration) { ++own; if (g_on && !full) { std::printf("step %d: its own, and there is room\n", step); ++bad; } continue; }
    ++shared;
    if (!g_on) { std::printf("step %d: shared with the key off\n", step); ++bad; }
    // Another shader's: the same address exactly when the same.
    ShaderRecord &o = *shaders[rng() % shaders.size()];
    const VertexDeclarationRecord *od; const u32 *os;
    what(o, od, os);
    if (od && o.shared_declaration) {
      const u32 *gs; const VertexDeclarationRecord *gd = DrawDeclarationLocked<true>(device, call, o, gs, from_va);
      const bool same = Same(*od, *own_declaration) && !std::memcmp(os, own_strides, 64);
      together += same;
      if (g_on && ((gd == d && gs == strides) != same)) { std::printf("step %d: two shaders %s\n", step, same ? "with the same get two" : "with others get one"); ++bad; }
    }
  }
  if (g_warned) { std::printf("the verify spoke %d times\n", g_warned); ++bad; }
  if (!together || (full ? g_shared_declarations.count != 256 || !g_shared_declarations.left_out || !own : g_shared_declarations.count > 40)) {
    std::printf("the test does not reach what it is for: %u kept, %u left out\n", g_shared_declarations.count, g_shared_declarations.left_out); ++bad;
  }
  std::printf("%u kinds for %u shaders, %u left out; draws: %llu with a shared one, %llu with their own; %d wrong\n", g_shared_declarations.count - 1,
              g_shared_declarations.records, g_shared_declarations.left_out, (unsigned long long)shared, (unsigned long long)own, bad);
  return bad != 0;
}
'''


def read(path):
    return open(path, encoding='utf-8').read().replace('\r\n', '\n')


def function(text, head):
    a = text.index(head)
    i = text.index('{', text.index(')', a))
    depth = 0
    for j in range(i, len(text)):
        depth += {'{': 1, '}': -1}.get(text[j], 0)
        if not depth:
            return text[a:j + 1] + '\n'
    raise ValueError(head)


def pieces():
    hooks, draw, records = read(GPU + 'd3d/hooks/shader.cpp'), read(GPU + 'render/draw.cpp'), read(GPU + 'guest/resources.h')
    a = records.index('struct SharedDeclaration {')
    text = records[a:records.index('extern SharedDeclarations g_shared_declarations;')] + 'SharedDeclarations g_shared_declarations;\n'
    text += function(hooks, '[[gnu::cold, gnu::noinline]] static uint8_t SharedDeclarationNumber(')
    text += function(hooks, 'const VertexDeclarationRecord *ShaderFetchDeclarationLocked(ShaderRecord &vs)')
    text += function(hooks, 'void ApplyBindingLocked(u32 id)')
    text += function(draw, '[[gnu::noinline]] const VertexDeclarationRecord *ShaderDeclarationLocked(')
    text += function(draw, '[[gnu::cold, gnu::noinline]] void SharedDeclarationVerify(')
    a = draw.index('template <bool kUsual>\n[[gnu::always_inline]] inline const VertexDeclarationRecord *DrawDeclarationLocked(')
    text += 'template <bool kUsual>\n' + function(draw[a + len('template <bool kUsual>\n'):], '[[gnu::always_inline]] inline const VertexDeclarationRecord *DrawDeclarationLocked(')
    return text


BROKEN = [
    ('the strides not compared', "        std::memcmp(g.of[i].strides, strides, sizeof(strides)) == 0 &&\n", ''),
    ('the elements not compared', "std::memcmp(d.elements.data(), declaration.elements.data(), d.elements.size() * sizeof(GuestVertexElement)) == 0", 'true'),
    ('a bind leaves the number', '  shader->shared_declaration = SharedDeclarationNumber(*shader->bound_declaration, shader->bound_strides);', ''),
    ('the fetches\' before the bound one', '  if (!vs.bound_declaration)  // (a bound one goes first)\n', ''),
    ('a full list answers', '    ++g.left_out;\n    return 0;\n', '    ++g.left_out;\n    return 1;\n'),
    ('the key not asked', 'if (vs.shared_declaration && SharedDeclarationsOn()) [[likely]]', 'if (vs.shared_declaration)'),
    ('the shader\'s own strides beside the shared declaration', '    shader_strides = shared.strides;\n', '    shader_strides = vs.fetch_strides;\n'),
    ('the bind\'s strides, not the shader\'s', 'SharedDeclarationNumber(*shader->bound_declaration, shader->bound_strides)',
     'SharedDeclarationNumber(*shader->bound_declaration, shader->fetch_strides)'),
]


def run(text, name, d):
    src, exe = os.path.join(d, name + '.cpp'), os.path.join(d, name + '.exe')
    open(src, 'w', encoding='utf-8').write(HEAD + text + MAIN)
    c = subprocess.run(['clang++', '-std=c++20', '-O1', '-Wno-invalid-offsetof', src, '-o', exe], capture_output=True, text=True)
    if c.returncode:
        return None, c.stderr[:3000]
    out, bad = '', 0
    for args in ([], ['full']):
        try:
            r = subprocess.run([exe] + args, capture_output=True, text=True, timeout=60)
        except subprocess.TimeoutExpired:
            return 1, out + 'too long'
        out, bad = out + r.stdout, bad | r.returncode
    return bad, out


def main():
    text, failed = pieces(), 0
    draw = read(GPU + 'render/draw.cpp')
    # Whoever takes the shader's own declaration for a draw goes through the look (the record's own pointer: only these functions).
    others = re.sub(r'//[^\n]*', '', draw)
    for head in ('[[gnu::noinline]] const VertexDeclarationRecord *ShaderDeclarationLocked(', '[[gnu::cold, gnu::noinline]] void SharedDeclarationVerify('):
        others = others.replace(re.sub(r'//[^\n]*', '', function(draw, head)), '')
    if len(re.findall(r'bound_declaration', others)) != 2 or 'ShaderFetchDeclarationLocked(' in others:  # (AskMeshObject; the record's own asked ahead)
        print('another place of draw.cpp takes a shader\'s own declaration')
        failed = 1
    with tempfile.TemporaryDirectory() as d:
        bad, out = run(text, 'right', d)
        print(out.strip())
        failed |= bad is None or bad != 0
        for i, (name, old, new) in enumerate(BROKEN):
            if text.count(old) != 1:
                print('broken form "%s": its text is there %d times' % (name, text.count(old)))
                failed = 1
                continue
            bad, out = run(text.replace(old, new), 'broken%d' % i, d)
            if not bad:
                print('broken form "%s" is not noticed%s' % (name, ': ' + out if bad is None else ''))
                failed = 1
    print('%d broken forms tried' % len(BROKEN))
    print('FAILED' if failed else 'ok')
    return failed


if __name__ == '__main__':
    sys.exit(main())
