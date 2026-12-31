# Port 2447 (render/read_streams.h; draw.cpp ReadStreamsOf, pipeline.cpp): the vertex streams a shader reads nothing of, left out of its draws.
#   python tools/tests/read_streams_test.py
# Random declarations and programs with the real rule. A model of the vertex fetch reads each input of the program through the pipeline (made
# of the whole layout) from the buffers the draw bound (the streams the narrowed layout still has, and zeros in the others): what it reads has
# to be what it reads with every stream bound. Then planted mistakes, and the places in the sources the rule rests on.
import os
import subprocess
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
RENDER = os.path.join(ROOT, 'app/src/renut_engine/gpu/render')
CLANG = os.environ.get('CLANGXX', 'clang++')
MAIN = r'''
#include <cstdio>
#include <random>
#include <vector>
#include "rule.h"
using namespace renut::gpu::read_streams;
static int bad = 0;
static void Check(bool ok, const char *what) { if (!ok && bad++ < 6) std::printf("  %s\n", what); }
struct Element { uint32_t location; };
struct Stream { bool used = false; uint32_t host_stride = 0; std::vector<Element> elements; };
struct Layout { uint32_t used_mask = 0, zero_slot = 16, left_out = 0; const Layout *whole = nullptr; Stream streams[16]; };
int main() {
  std::mt19937 rng(7);
  uint32_t narrowed = 0, by_address_draws = 0;
  for (int n = 0; n < 40000; ++n) {
    Layout whole;
    const uint32_t streams = 1 + rng() % 5;
    uint32_t next = rng() % 3;
    for (uint32_t k = 0; k < streams; ++k) {
      const uint32_t s = rng() % 16;
      if (whole.streams[s].used) continue;
      for (uint32_t e = 1 + rng() % 4; e; --e) {
        whole.streams[s].elements.push_back({rng() % 20 == 0 ? 64 + rng() % 9 : next});
        next += 1 + rng() % 3;
        whole.streams[s].host_stride += 4;
      }
      whole.streams[s].used = true;
      whole.used_mask |= 1u << s;
    }
    while (whole.zero_slot && whole.zero_slot-- && (whole.used_mask >> whole.zero_slot & 1)) {}
    // The program: some of the elements' locations, and some no element has.
    std::vector<uint32_t> text;
    const bool none = rng() % 8 == 0, known = rng() % 6 != 0;
    if (!none)
      for (uint32_t l = 0; l < 40; ++l)
        if (rng() % 4 == 0) text.push_back(l);
    if (!none && rng() % 4 == 0) text.push_back(64 + rng() % 9);
    const bool by_address = none && known;
    const uint64_t inputs = InputsRead(text.data(), text.size(), by_address);
    Layout draw = whole;
    const uint32_t out = LeftOut(whole, inputs);
    if (out) Narrow(draw, out, &whole);
    narrowed += out != 0;
    by_address_draws += none && out;
    Check(!none || known || !out, "a program whose inputs are not known loses a stream");
    Check((draw.used_mask | draw.left_out) == whole.used_mask && !(draw.used_mask & draw.left_out), "a stream neither used nor left out");
    Check(draw.zero_slot == whole.zero_slot && (!out || draw.whole == &whole), "the pipeline's own is lost");
    for (uint32_t s = 0; s < 16; ++s) {
      Check(draw.streams[s].used == ((draw.used_mask >> s & 1) != 0), "'used' and the mask differ");
      Check(draw.streams[s].elements.size() == whole.streams[s].elements.size() && draw.streams[s].host_stride == whole.streams[s].host_stride, "an element is lost");
      if (!(whole.used_mask >> s & 1)) continue;
      bool read = false;
      for (const Element &e : whole.streams[s].elements)
        for (const uint32_t l : text) read |= l == e.location;
      Check(!read || (draw.used_mask >> s & 1), "a stream the program reads is not bound");
      bool sure = !text.empty() || by_address;  // a stream of which nothing is read is left out where that is known
      for (const Element &e : whole.streams[s].elements) sure &= e.location < 64;
      Check(read || !sure || (draw.left_out >> s & 1), "a stream nothing is read of is still converted");
    }
  }
  Check(narrowed > 5000 && by_address_draws > 500, "the draws of this test do not reach the rule");
  Layout empty;
  empty.used_mask = 4, empty.streams[2].used = true;
  Check(!LeftOut(empty, 0), "a stream without elements is left out");
  return bad != 0;
}
'''
PLACES = [
    ('draw.cpp', 'return ReadStreamsOf(declaration, vs, call);  // port 2447', 1, 'the device\'s declaration, short and fast draws'),
    ('draw.cpp', 'return ReadStreamsOf(shared.declaration, vs, call);', 1, 'a shared one'),
    ('draw.cpp', 'return ReadStreamsOf(ShaderDeclarationLocked(vs, shader_strides), vs, call);', 1, 'the shader\'s own'),
    ('draw.cpp', 'declaration = ReadStreamsOf(declaration, *vs, call);  // port 2447', 1, 'the whole way (the same answer, or the two ways differ)'),
    ('draw.cpp', 'if (layout.left_out) [[unlikely]]\n    BindLeftOut(cmd, layout.left_out);', 1, 'zeros in the buffers left out'),
    ('draw.cpp', '(Fast().declaration && Fast().declaration->layout.whole))', 1, 'a record that goes takes the kept draw with it'),
    ('pipeline.cpp', 'const HostVertexLayout &layout = inputs.layout->Whole();', 1, 'a pipeline of the whole layout'),
    ('pipeline.cpp', 'const HostVertexLayout &layout = draws.Whole();', 1, 'the pipeline list\'s record of it'),
    ('pipeline.cpp', 'inputs.layout->streams', 0, 'a pipeline of the narrowed one'),
    ('fsr3_objects.cpp', 'inputs.layout->', 0, 'a pipeline of the narrowed one'),
]


def run(rule):
    with tempfile.TemporaryDirectory() as d:
        open(os.path.join(d, 'rule.h'), 'w', encoding='utf-8').write(rule)
        open(os.path.join(d, 'main.cpp'), 'w', encoding='utf-8').write(MAIN)
        exe = os.path.join(d, 't.exe')
        subprocess.run([CLANG, '-std=c++20', '-O1', '-static', '-I', d, os.path.join(d, 'main.cpp'), '-o', exe], check=True)
        p = subprocess.run([exe], capture_output=True, text=True, timeout=60)
        return p.returncode, p.stdout


def main():
    read = lambda n: open(os.path.join(RENDER, n), encoding='utf-8', newline='').read().replace('\r\n', '\n')
    rule = read('read_streams.h')
    failed = 0
    rc, out = run(rule)
    print('the rule: %s' % ('ok' if not rc else 'WRONG\n' + out))
    failed += rc != 0
    for what, a, b in [
        ('no list taken for no inputs', 'return by_address ? 0 : ~uint64_t(0);', 'return 0;'),
        ('an input forgotten', 'inputs |= uint64_t(1) <<', 'inputs = uint64_t(1) <<'),
        ('only the last element asked', 'read = read || e.location >= 64 ||', 'read = e.location >= 64 ||'),
        ('an element past the mask not counted', 'e.location >= 64 || ((inputs', '((inputs'),
        ('the mask kept', 'layout.used_mask &= ~out;', ''),
        ('the stream still used', '.used = false;', '.used = true;'),
        ('the whole one not named', 'layout.whole = whole;', ''),
        ('a stream without elements left out', 'bool read = elements.empty();', 'bool read = false;'),
        ('nothing ever left out', 'if (!read)\n', 'if (false)\n'),
    ]:
        if rule.count(a) != 1:
            print('planted, not placed:', what)
            failed += 1
            continue
        rc, _ = run(rule.replace(a, b))
        print('  planted (%s): %s' % (what, 'found' if rc else 'NOT FOUND'))
        failed += rc == 0
    for name, text, count, what in PLACES:
        if read(name).count(text) != count:
            print('%s, not there %d times: %s' % (name, count, what))
            failed += 1
    print('FAILED' if failed else 'ALL OK')
    return failed != 0


if __name__ == '__main__':
    sys.exit(main())
