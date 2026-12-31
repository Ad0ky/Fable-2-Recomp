#!/usr/bin/env python3
"""Port 2235 (fh2-recompiled's d26098999, 2026-12-30): the C runtime's setjmp and longjmp found by their shape. The code generator's own
findJumpHalf and findJumpPair (sdk/src/codegen/phase_validate.cpp) and jump_pair_shape.h, compiled with stand-in types, over made-up images;
then planted mistakes, each of which must be found.
    python tools/tests/jump_pair_shape_test.py [image.bin ...]     (dumps of images: prints what is found in each, base 0x82000000)
"""
import os
import re
import subprocess
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
CXX = os.path.join(os.environ.get('LLVM_BIN', r'C:\devkitPro\msys2\clang64\bin'), 'clang++.exe')


def read(*parts):
    with open(os.path.join(ROOT, *parts), encoding='utf-8') as f:
        return f.read()


shape = read('sdk', 'src', 'codegen', 'jump_pair_shape.h').replace('#pragma once', '')
validate = read('sdk', 'src', 'codegen', 'phase_validate.cpp')
finders = validate[validate.index('std::vector<uint32_t> findJumpHalf('):validate.index('VoidResult validateGraph(')]
phase = validate[validate.index('VoidResult Validate('):]
assert phase.index('findJumpPair(ctx);') < phase.index('return validateGraph(ctx);')
config = read('sdk', 'src', 'codegen', 'config.cpp')
assert re.search(r'cfg\.jumpPairByShape, toml\["jump_pair_by_shape"\]\.value_or\(true\)', config)
assert 'bool jumpPairByShape = true;' in read('sdk', 'include', 'rex', 'codegen', 'config.h')

PROGRAM = r'''
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>
#include <map>
#include <memory>
#include <random>
#include <string>
#include <vector>
SHAPE
namespace rex::codegen {
int g_warned = 0, g_told = 0;
#define REXCODEGEN_WARN(...) (++g_warned)
#define REXCODEGEN_INFO(...) (++g_told)
template <class T> T load_and_swap(const uint8_t* p) { return T(p[0]) << 24 | T(p[1]) << 16 | T(p[2]) << 8 | p[3]; }
struct SectionView { uint32_t baseAddress, size; const uint8_t* data; bool executable; };
struct Binary { std::vector<SectionView> s; const std::vector<SectionView>& sections() const { return s; } };
struct FunctionNode { uint32_t base_, size_; uint32_t base() const { return base_; } };
struct Graph {
  std::vector<FunctionNode> f;
  const FunctionNode* getFunctionContaining(uint32_t a) const {
    for (const auto& n : f) if (a >= n.base_ && a < n.base_ + n.size_) return &n;
    return nullptr;
  }
};
struct RecompilerConfig { uint32_t longJmpAddress = 0, setJmpAddress = 0; bool jumpPairByShape = true; };
struct CodegenContext { Binary b; Graph graph; RecompilerConfig c; Binary& binary() { return b; } RecompilerConfig& Config() { return c; } };
FINDERS
}  // namespace rex::codegen
using namespace rex::codegen;

struct Image {
  std::vector<uint8_t> bytes;
  CodegenContext ctx;
  uint32_t Here() const { return 0x82000000u + uint32_t(bytes.size()); }
  void Word(uint32_t w) { for (int s = 24; s >= 0; s -= 8) bytes.push_back(uint8_t(w >> s)); }
  // A function of 'lead' other words, the saves (or loads) and an end; 'wrong': the word of the 37 that is another one.
  uint32_t Add(bool loads, uint32_t lead, uint32_t ra, int wrong = -1, uint32_t bias = 0, bool known = true) {
    const uint32_t entry = Here();
    for (uint32_t i = 0; i < lead; ++i) Word(0x60000000u);
    for (uint32_t k = 0; k < 18; ++k) Word(((loads ? 50u : 54u) << 26 | (14 + k) << 21 | ra << 16 | ((8 * k + bias) & 0xFFFF)) ^ (wrong == int(k) ? 8u : 0u));
    for (uint32_t k = 0; k < 19; ++k) Word(((loads ? 58u : 62u) << 26 | (13 + k) << 21 | ra << 16 | ((152 + 8 * k + bias) & 0xFFFF)) ^ (wrong == int(18 + k) ? 1u : 0u));
    Word(0x4E800020u);
    if (known) ctx.graph.f.push_back({entry, Here() - entry});
    return entry;
  }
  void Find(bool executable = true) {
    ctx.b.s = {{0x82000000u, uint32_t(bytes.size()), bytes.data(), executable}};
    g_warned = g_told = 0;
    findJumpPair(ctx);
  }
};
int bad = 0;
void Check(bool ok, const char* what) { if (!ok) { ++bad; std::printf("wrong: %s\n", what); } }

int main(int argc, char** argv) {
  if (argc > 1) {  // dumps: each match is taken for the start of its function
    for (int i = 1; i < argc; ++i) {
      std::ifstream f(argv[i], std::ios::binary);
      const std::string all((std::istreambuf_iterator<char>(f)), {});
      Image m;
      m.bytes.assign(all.begin(), all.end());
      for (uint32_t a = 0; a < m.bytes.size(); a += 4) m.ctx.graph.f.push_back({0x82000000u + a, 4});
      std::printf("%s:", argv[i]);
      for (bool loads : {false, true})
        for (uint32_t at = 0; at + 4 * 37 <= m.bytes.size(); at += 4)
          if (rex::codegen::detail::IsJumpShape([&](uint32_t k) { return load_and_swap<uint32_t>(m.bytes.data() + at + 4 * k); }, loads))
            std::printf(" %s at %08X", loads ? "longjmp" : "setjmp", 0x82000000u + at);
      std::printf("\n");
    }
    return 0;
  }
  {
    Image m;
    for (int i = 0; i < 40; ++i) m.Word(0x7C0802A6u);
    const uint32_t l = m.Add(true, 15, 7), s = m.Add(false, 7, 3);
    m.Find();
    Check(m.ctx.c.setJmpAddress == s && m.ctx.c.longJmpAddress == l && !g_warned && g_told == 1, "the pair, by its entries");
    Image off = m;
    off.ctx.c = {};
    off.ctx.c.jumpPairByShape = false;
    off.Find();
    Check(!off.ctx.c.setJmpAddress && !off.ctx.c.longJmpAddress && !g_told, "the switch");
    Image named = m;
    named.ctx.c = {l, s};
    named.Find();
    Check(named.ctx.c.setJmpAddress == s && !g_warned && !g_told, "named right in the config: nothing said");
    named.ctx.c = {l + 0x40, s};
    named.Find();
    Check(named.ctx.c.longJmpAddress == l + 0x40 && g_warned == 1, "named otherwise: the config's is used, and said");
    named.ctx.c = {0, s};
    named.Find();
    Check(named.ctx.c.longJmpAddress == l && named.ctx.c.setJmpAddress == s, "the half the config leaves out");
    Image data = m;
    data.ctx.c = {};
    data.Find(false);
    Check(!data.ctx.c.setJmpAddress, "data is not code");
    Image two = m;
    two.ctx.c = {};
    two.Add(false, 7, 3);
    two.Find();
    Check(!two.ctx.c.setJmpAddress && !two.ctx.c.longJmpAddress && g_warned, "two setjmps: none taken, and said");
  }
  {
    Image m;
    m.Add(false, 7, 3);
    m.Find();
    Check(!m.ctx.c.setJmpAddress && !m.ctx.c.longJmpAddress && g_warned == 1 && !g_told, "a setjmp alone: not taken, and said");
  }
  for (int wrong = 0; wrong < 37; ++wrong) {
    Image m;
    m.Add(true, 15, 7, wrong), m.Add(false, 7, 3, wrong);
    m.Find();
    Check(!m.ctx.c.setJmpAddress && !m.ctx.c.longJmpAddress && !g_warned, "one word of the 37 differs");
  }
  for (uint32_t ra : {0u, 1u, 12u}) {
    Image m;
    m.Add(true, 15, ra), m.Add(false, 7, ra);
    m.Find();
    Check(!m.ctx.c.setJmpAddress && !g_warned, "a prologue's register");
  }
  {
    Image m;  // the register saves of a prologue, and a context record with f14 further in
    m.Add(false, 7, 3, -1, uint32_t(-304)), m.Add(false, 7, 3, -1, 16);
    m.Find();
    Check(!m.ctx.c.setJmpAddress && !g_warned, "another place in memory");
    m.Add(true, 100, 7), m.Add(false, 7, 3);
    m.Find();
    Check(!m.ctx.c.setJmpAddress && !m.ctx.c.longJmpAddress && g_warned, "far into its function");
    Image none;
    none.Add(true, 15, 7, -1, 0, false), none.Add(false, 7, 3, -1, 0, false);
    none.Find();
    Check(!none.ctx.c.setJmpAddress && g_warned == 2, "in no function");
  }
  {
    std::mt19937 rnd(2235);
    Image m;
    const uint32_t l = m.Add(true, 15, 7);
    for (int i = 0; i < 200000; ++i) m.Word(rnd());
    const uint32_t s = m.Add(false, 7, 3);  // the image's last words
    m.bytes.resize(m.bytes.size() - 4);
    m.Find();
    Check(m.ctx.c.setJmpAddress == s && m.ctx.c.longJmpAddress == l, "at the image's ends");
    for (uint32_t n = 0; n < 40; ++n) {
      Image small;
      for (uint32_t i = 0; i < n; ++i) small.Word(0xD9C30000u);
      small.Find();
      Check(!small.ctx.c.setJmpAddress, "an image shorter than the shape");
    }
  }
  std::printf("%d\n", bad);
  return bad != 0;
}
'''


def run(folder, name, texts, images=()):
    cpp, exe = os.path.join(folder, name + '.cpp'), os.path.join(folder, name + '.exe')
    with open(cpp, 'w', encoding='utf-8') as f:
        f.write(PROGRAM.replace('SHAPE', texts[0]).replace('FINDERS', texts[1]))
    env = dict(os.environ, PATH=os.path.dirname(CXX) + os.pathsep + os.environ['PATH'])
    made = subprocess.run([CXX, '-std=c++20', '-O1', '-static', cpp, '-o', exe], capture_output=True, text=True, env=env)
    if made.returncode:
        return None, made.stderr
    ran = subprocess.run([exe, *images], capture_output=True, text=True, env=env)
    return ran.returncode == 0, ran.stdout


PLANTED = [
    ("a prologue's register counts", 0, 'if (base == 0 || base == 1 || base == 12)', 'if (base == 0)'),
    ('seventeen floating point registers', 0, 'k < 18; ++k)\n    if (word(k)', 'k < 17; ++k)\n    if (word(k)'),
    ('eighteen general ones', 0, 'k < 19; ++k)', 'k < 18; ++k)'),
    ('stores for loads', 0, 'loads ? 50u : 54u', 'loads ? 54u : 54u'),
    ('a half pair is taken', 0, 'if (c.half && c.taken)', 'if (false)'),
    ('the first of two', 0, 'else if (found.size() == 1)', 'if (!found.empty())'),
    ("the config's is replaced", 0, 'c.differs = true;', 'c.differs = true, use = found[0];'),
    ('data is searched', 1, '!section.executable || ', ''),
    ('one word too few of the last function', 1, 'at <= section.size', 'at < section.size'),
    ("the match's own address", 1, 'found.push_back(node->base());', 'found.push_back(address);'),
    ('any function that holds it', 1, ' || address - node->base() > detail::kJumpShapeEntryReach', ''),
    ('the switch does nothing', 1, 'if (!cfg.jumpPairByShape)', 'if (false)'),
]


def main():
    if not os.path.exists(CXX):
        print('SKIPPED: no %s' % CXX)
        return 0
    failed, texts = 0, [shape, finders]
    with tempfile.TemporaryDirectory() as folder:
        if sys.argv[1:]:
            print(run(folder, 'images', texts, sys.argv[1:])[1])
            return 0
        good, out = run(folder, 'good', texts)
        print(('ok   ' if good else 'FAIL ') + 'the finders: ' + out.strip()[-1500:])
        failed += not good
        for n, (what, which, old, new) in enumerate(PLANTED):
            assert texts[which].count(old) >= 1, what
            wrong = list(texts)
            wrong[which] = wrong[which].replace(old, new)
            good, out = run(folder, 'bad%d' % n, wrong)
            found = good is False
            print(('ok   found: ' if found else 'FAIL not found: ') + what + ('' if good is not None else ' (does not compile: %s)' % out[-600:]))
            failed += not found
    print('%d failed' % failed if failed else 'all ok')
    return failed != 0


if __name__ == '__main__':
    sys.exit(main())
