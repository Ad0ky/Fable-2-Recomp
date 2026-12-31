# Port 2451 (gpu/d3d/hooks/adopted_shaders.h; shader.cpp AdoptGuestShaderLocked): shader objects the game copied itself, taken up at their
# first draw.
#   python tools/tests/adopted_shaders_test.py
# Made-up vertex shader containers (flow pairs, arithmetic, vertex and texture fetches at random places), bound as D3DVertexShader_Bind binds
# them (every vertex fetch patched, flag 0x40): the bound copy must give the shader it was made from, another shader never, and two shaders
# that differ in their vertex fetches alone neither. Broken containers must be left alone (run with the address sanitizer where there is one).
# Then the watch over a made-up memory. Then planted mistakes, and the places in the sources the rule rests on.
import os
import subprocess
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
GPU = os.path.join(ROOT, 'app/src/renut_engine/gpu')
CLANG = os.environ.get('CLANGXX', 'clang++')
MAIN = r'''
#include <cstdio>
#include <map>
#include <random>
#include <string>
#include "rule.h"
using namespace renut::gpu::adopted_shaders;
static int bad = 0;
static void Check(bool ok, const char *what) { if (!ok && bad++ < 6) std::printf("  %s\n", what); }
using Bytes = std::vector<uint8_t>;
static void Put(Bytes &b, size_t at, uint32_t w) { for (int i = 0; i < 4; ++i) b[at + i] = uint8_t(w >> (24 - 8 * i)); }
static uint64_t Hash(const Bytes &b) { uint64_t h = 1469598103934665603ull; for (uint8_t c : b) h = (h ^ c) * 1099511628211ull; return h | 1; }
struct Shader { Bytes bytes; size_t code; std::vector<uint32_t> fetches; };  // fetches: the instructions that are vertex fetches
static Shader Make(std::mt19937 &rng) {
  Shader s;
  const bool old = rng() % 6 == 0;
  const uint32_t head = 0x24 + 4 * (rng() % 20), literals = old ? 0 : 16 * (rng() % 4);
  const uint32_t pairs = 1 + rng() % 4, first = pairs, most = pairs * 2 * 6;
  const uint32_t words = (first + most) * 3;
  s.bytes.assign(head + literals + words * 4, 0);
  for (size_t i = 0x24; i < s.bytes.size(); ++i) s.bytes[i] = uint8_t(rng());
  s.code = head + literals;
  Put(s.bytes, 0, (old ? 0x102A0E00u : 0x102A1100u) | 1);
  Put(s.bytes, 4, head); Put(s.bytes, 8, literals + words * 4);
  Put(s.bytes, 0x18, 0x20); Put(s.bytes, 0x20, literals);
  uint32_t at = first;
  for (uint32_t p = 0; p < pairs; ++p) {
    uint32_t flow[2][2];
    for (auto &f : flow) {
      static const uint32_t kExec[] = {1, 2, 3, 4, 5, 6, 13, 14};
      const bool exec = rng() % 5 != 0;
      const uint32_t count = exec ? rng() % 7 : 0;
      uint32_t sequence = 0;
      for (uint32_t i = 0; i < count; ++i) {
        const uint32_t kind = rng() % 4;  // 0, 1 arithmetic; 2 a vertex fetch; 3 a texture fetch
        const uint32_t w = kind == 2 ? rng() & ~0x1Fu : kind == 3 ? (rng() & ~0x1Fu) | 1 : rng() & (rng() % 2 ? ~0u : ~0x1Fu);
        Put(s.bytes, s.code + (at + i) * 12, w);
        sequence |= (kind >= 2 ? 1u : 0u) << (i * 2) | (rng() % 2) << (i * 2 + 1);
        if (kind == 2) s.fetches.push_back(at + i);
      }
      f[0] = exec ? at | count << 12 | sequence << 16 : 0;
      f[1] = (exec ? kExec[rng() % 8] : 0) << 12 | (rng() & 0xFFF);
      at += count;
    }
    Put(s.bytes, s.code + p * 12, flow[0][0]);
    Put(s.bytes, s.code + p * 12 + 4, flow[0][1] | flow[1][0] << 16);
    Put(s.bytes, s.code + p * 12 + 8, flow[1][0] >> 16 | flow[1][1] << 16);
  }
  return s;
}
static Bytes Bind(const Shader &s, std::mt19937 &rng) {
  Bytes b = s.bytes;
  for (uint32_t i : s.fetches) for (int k = 0; k < 3; ++k) Put(b, s.code + i * 12 + k * 4, k ? rng() : rng() & ~0x1Fu);
  b[3] |= 0x40;
  return b;
}
static uint64_t Unbound(Bytes b) { return UnbindContainer(b.data(), b.size()) ? Hash(b) : 0; }
int main() {
  std::mt19937 rng(11);
  Originals originals;
  std::vector<Shader> all;
  for (int i = 0; i < 3000; ++i) {
    all.push_back(Make(rng));
    const uint64_t h = Hash(all.back().bytes);
    Check(originals.New(h) && !originals.New(h), "a shader noted twice, or not at all");
    originals.Note(Unbound(all.back().bytes), h);
  }
  int found = 0;
  for (const Shader &s : all) {
    const Bytes b = Bind(s, rng);
    const uint64_t got = originals.Find(Unbound(b));
    Check(got == Hash(s.bytes), "a bound copy does not give the shader it was made from");
    found += got != 0 && !s.fetches.empty();
    Bytes other = b;  // something that a bind does not touch: another shader
    size_t at; bool fetch;
    do { at = rng() % other.size(); fetch = false; for (uint32_t i : s.fetches) fetch |= at >= s.code + i * 12 && at < s.code + i * 12 + 12; } while (fetch || at < 0x24);
    other[at] ^= 1 << rng() % 8;
    Check(originals.Find(Unbound(other)) != Hash(s.bytes), "another shader taken for this one");
  }
  Check(found > 1500, "hardly a shader with vertex fetches");
  const Shader *with = nullptr;
  for (const Shader &s : all) if (!s.fetches.empty()) with = &s;
  Shader twin = *with;
  Put(twin.bytes, twin.code + twin.fetches[0] * 12 + 4, rng());
  originals.Note(Unbound(twin.bytes), Hash(twin.bytes));
  Check(originals.Find(Unbound(Bind(*with, rng))) == 0, "two shaders that a bound copy could be of, and one is taken");
  for (int i = 0; i < 60000; ++i) {  // broken ones: in a block of just their size
    Bytes b = all[rng() % all.size()].bytes;
    static const uint32_t kOdd[] = {0, 1, 3, 0x23, 0x7FFFFFFF, 0x80000000, 0xFFFFFFFC, 0xFFFFFFFD, 0xFFFFFFFF};
    for (int k = 1 + rng() % 3; k; --k) Put(b, 4 * (rng() % 9), rng() % 2 ? kOdd[rng() % 9] : rng() % 4096);
    if (rng() % 3 == 0) Put(b, 0, 0x102A1101);
    if (rng() % 3 == 0) b.resize(rng() % b.size());
    b.shrink_to_fit();
    const Bytes was = b;
    if (!UnbindContainer(b.data(), b.size())) Check(b == was, "a container that cannot be read was changed");
  }
  // The watch: 40 addresses, objects that come, go and change; an address may be used for another object only until the watch has looked.
  struct Object { uint64_t brief = 0, whole = 0; };
  std::map<uint32_t, Object> memory, taken;
  Watch watch;
  uint32_t whole_looks = 0, most_whole = 0; uint64_t late = 0; std::map<uint32_t, int> stale;
  for (int frame = 0; frame < 40000; ++frame) {
    for (int k = rng() % 3; k; --k) {
      const uint32_t va = 0x1000 * (1 + rng() % 40);
      Object &o = memory[va];
      switch (rng() % 4) {
        case 0: o = {}; break;
        case 1: o.whole = rng() | 1; break;  // (the code alone: the brief look cannot see it)
        default: o = {rng() | 1u, rng() | 1u};
      }
    }
    for (auto &[va, o] : memory) if (o.brief && !taken.count(va) && rng() % 8 == 0) { taken[va] = o; watch.Add(va, false, {o.brief, o.whole}); }
    if (rng() % 50 == 0 && !taken.empty()) { const uint32_t va = taken.begin()->first; watch.Remove(va); taken.erase(va); }  // (registered)
    whole_looks = 0;
    std::vector<uint32_t> gone;
    watch.Check([&](uint32_t va, bool) { return memory[va].brief; }, [&](uint32_t va, bool) { ++whole_looks; return memory[va].brief ? memory[va].whole : 0; },
                [&](uint32_t va) { gone.push_back(va); });
    most_whole = std::max(most_whole, whole_looks);
    for (uint32_t va : gone) { Check(taken.count(va) && (memory[va].brief != taken[va].brief || memory[va].whole != taken[va].whole), "a shader let go that is still there"); taken.erase(va); stale.erase(va); }
    for (auto &[va, o] : taken) {
      Check(memory[va].brief == o.brief, "a shader kept whose object is another");
      if (memory[va].whole != o.whole) late = std::max<uint64_t>(late, ++stale[va]); else stale.erase(va);
    }
    Check(watch.size() == taken.size() && watch.empty() == taken.empty(), "watched and taken differ");
  }
  Check(most_whole <= 1, "more than one whole look a frame");
  Check(late < 200, "a changed shader is seen too late");
  Asked asked;
  Check(asked.Again(0x82001000, 5) && !asked.Again(0x82001000, 5) && asked.Again(0x82001000, 6), "asked again in the same frame, or never again");
  std::printf("%d bound copies found, a changed code seen after %llu frames at most\n", found, (unsigned long long)late);
  return bad != 0;
}
'''
MUTANTS = [  # (the first four: reads past the end, seen by the address sanitizer)
    ('uint64_t(shader_offset) + 4 > virtual_size', 'shader_offset + 4 > virtual_size'),
    ('uint64_t(virtual_size) + physical_size > size', 'virtual_size + physical_size > size'),
    ('if (code_offset >= physical_size)', 'if (false)'),
    ('if (instruction + 3 > words)', 'if (false)'),
    ('  bytes[3] &= uint8_t(~kBoundFlag);\n', ''),
    ('(word(instruction) & 0x1F) == 0', '(word(instruction) & 0x1F) <= 1'),
    ('sequence >>= 2', 'sequence >>= 1'),
    ('(sequence & 1) && ', ''),
    ('{w1 >> 16 | w2 << 16, w2 >> 16}', '{w1 >> 16, w2 >> 16}'),
    ('opcode == 13 || opcode == 14', 'opcode == 13'),
    ('      it->second = 0;', '      ;'),
    ('brief(p.va, p.pixel) != p.looks.brief || ', ''),
    (' || (i == turn_ && whole(p.va, p.pixel) != p.looks.whole)', ''),
    ('    turn_ = (turn_ + 1) % at_.size();\n', ''),
    ('      Remove(va);\n      gone(va);', '      gone(va);'),
    ('l.va == va && l.frame == frame', 'l.va == va'),
]


def run(header, sanitize):
    with tempfile.TemporaryDirectory() as d:
        open(os.path.join(d, 'rule.h'), 'w', encoding='utf-8', newline='\n').write(header)
        open(os.path.join(d, 'main.cpp'), 'w', encoding='utf-8', newline='\n').write(MAIN)
        exe = os.path.join(d, 'a.exe')
        flags = ['-fsanitize=address'] if sanitize else ['-static']
        made = subprocess.run([CLANG, '-std=c++20', '-O1', *flags, '-I' + d, os.path.join(d, 'main.cpp'), '-o', exe], capture_output=True, text=True)
        if made.returncode:
            return None, made.stderr[-1500:]
        try:
            r = subprocess.run([exe], capture_output=True, text=True, timeout=60)
        except subprocess.TimeoutExpired:
            return 1, 'no end'
        return r.returncode, r.stdout + r.stderr[-600:]


def main():
    text = lambda *p: open(os.path.join(GPU, *p), encoding='utf-8', newline='').read().replace('\r\n', '\n')
    header, shader, draw, surfaces = text('d3d/hooks/adopted_shaders.h'), text('d3d/hooks/shader.cpp'), text('render/draw.cpp'), text('render/surfaces.cpp')
    sanitize = run(header, True)[0] is not None
    code, out = run(header, sanitize)
    print(out.strip(), '' if sanitize else '(no address sanitizer here)')
    if code != 0:
        sys.exit('adopted_shaders_test: FAILED')
    for what, ok in (
        ('a registration ends the watch over its address', '    if (!here)\n      g_adopted.Remove(shader_va);' in shader),
        ('the draw looks no more than once a frame', '!asked.Again(shader_va, TextureFrameLocked())' in shader),
        ('the memory is asked for before it is read', shader.count('g_shader_readable(') == 3),
        ('both shaders of the draw', draw.count(', &GuestBytesReadable)') == 2 and draw.count('RecordKind::PixelShader, &GuestBytesReadable)') == 1),  # fable2-nx: its own AdoptGuestShaderLocked (2026-11-17) goes first
        ('watched once a frame', surfaces.count('  CheckAdoptedShadersLocked();') == 1),
    ):
        if not ok:
            sys.exit('adopted_shaders_test: the sources have changed: ' + what)
    missed = 0
    for i, (a, b) in enumerate(MUTANTS):
        assert header.count(a) == 1, (i, a, header.count(a))
        code, out = run(header.replace(a, b), sanitize and i < 4)
        if not code and (sanitize or i >= 4):
            missed += 1
            print('planted mistake %d not found: %s %s' % (i, a.strip(), out if code is None else ''))
    if missed:
        sys.exit('adopted_shaders_test: FAILED')
    print('adopted_shaders_test: ok, %d planted mistakes found' % len(MUTANTS))


main()
