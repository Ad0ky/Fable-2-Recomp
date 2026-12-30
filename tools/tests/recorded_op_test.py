#!/usr/bin/env python3
"""Port 2130 (banjo-nx, 2026-12-29): a recorded op is two cache lines; what few ops have stands in lists beside them (guest/command_buffers.cpp).

    python tools/tests/recorded_op_test.py            (a few seconds; needs clang++ or g++)

This part of the port has no switch, so it is held against the form before: the program's own DrawCall, OpCall, SetOpCall, SetOpUp, SetCallUp and CallOf beside
one copy a member. Random draws into a recording whose arena and lists grow meanwhile, all of them played back at the end: every member the same, the
vertices and indices of Draw*UP draws by their bytes. Forms broken on purpose are noticed. And in the text: the lists are emptied with the recording, every
nested buffer is noted for CaptureBuffers, and the sort's facts are as long as the ops wherever they are read."""
import os, re, shutil, subprocess, sys, tempfile

GPU = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..', 'app', 'src', 'renut_engine', 'gpu')
read = lambda *p: open(os.path.join(GPU, *p), encoding='utf-8', errors='replace').read().replace('\r\n', '\n')
bad = 0


def check(what, ok):
    global bad
    print('%s %s' % ('ok  ' if ok else 'FAIL', what))
    bad += not ok


def cut(text, start, end='\n}\n'):
    a = text.index(start)
    return text[a:text.index(end, a) + len(end)]


SRC = r'''
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <random>
#include <type_traits>
#include <vector>
using u8 = uint8_t; using u32 = uint32_t; using i32 = int32_t;
namespace d3d { constexpr u32 kDeviceOffsetVertexShader = 0, kDeviceOffsetPixelShader = 4, kDeviceOffsetVertexDeclaration = 8; }
//DRAWCALL
//OPCALL
struct HostCommandBuffer { std::vector<u8> arena; std::vector<OpUp> ups; };
//FUNCTIONS
// The members one by one, as before the port.
struct Was { DrawCall c; std::vector<u8> vertices, indices; };
bool Same(const DrawCall &a, const Was &w) {
  const DrawCall &b = w.c;
  return a.primitive == b.primitive && a.indexed == b.indexed && a.start_vertex == b.start_vertex && a.count == b.count && a.base_vertex == b.base_vertex &&
         a.start_index == b.start_index && a.tessellation == b.tessellation && a.own_declaration == b.own_declaration && a.up_stride == b.up_stride &&
         a.up_vertex_count == b.up_vertex_count && a.up_indices_32 == b.up_indices_32 && !a.up_vertices == !b.up_vertices && !a.up_indices == !b.up_indices &&
         (!a.up_vertices || !std::memcmp(a.up_vertices, w.vertices.data(), w.vertices.size())) &&
         (!a.up_indices || !std::memcmp(a.up_indices, w.indices.data(), w.indices.size()));
}
int main() {
  std::mt19937 r(7);
  long draws = 0, ups = 0, wrong = 0;
  for (int recording = 0; recording < 300; ++recording) {
    HostCommandBuffer buffer;
    std::vector<OpCall> ops;
    std::vector<Was> was;
    for (u32 n = r() % 400; n; --n) {
      Was w;
      DrawCall &c = w.c;
      c.primitive = r() % 14, c.indexed = r() % 2, c.start_vertex = r(), c.count = r(), c.base_vertex = i32(r()), c.start_index = r();
      c.tessellation = r() % 5 == 0, c.own_declaration = r() % 3 ? 0 : r();
      if (r() % 6 == 0) {
        w.vertices.resize(1 + r() % 300);
        for (u8 &b : w.vertices) b = u8(r());
        c.up_vertices = w.vertices.data(), c.up_stride = r() % 64, c.up_vertex_count = r() % 1000;
        if (c.indexed) {
          w.indices.resize(2 + r() % 60);
          for (u8 &b : w.indices) b = u8(r());
          c.up_indices = w.indices.data(), c.up_indices_32 = r() % 2;
        }
        ++ups;
      }
      u8 device[12];
      for (u8 &b : device) b = u8(r());
      OpCall &op = ops.emplace_back();
      SetOpCall(op, c, device);
      wrong += op.vs_word != (u32(device[0]) << 24 | device[1] << 16 | device[2] << 8 | device[3]);
      if (//CONDITION
      ) {
        OpUp &up = SetOpUp(buffer, op, c);
        const auto in = [&](const std::vector<u8> &b) { const size_t at = buffer.arena.size(); buffer.arena.insert(buffer.arena.end(), b.begin(), b.end()); return u32(at); };
        if (c.up_vertices) up.vertices = in(w.vertices);
        if (c.up_indices) up.indices = in(w.indices);
      }
      was.push_back(std::move(w));
      Was &kept = was.back();  // (the vectors moved: their data stays)
      kept.c.up_vertices = kept.vertices.empty() ? nullptr : kept.vertices.data(), kept.c.up_indices = kept.indices.empty() ? nullptr : kept.indices.data();
    }
    DrawCall reused;  // the lean loop's: filled in anew for each, emptied behind one with data of its own
    for (size_t i = 0; i < ops.size(); ++i, ++draws) {
      wrong += !Same(CallOf(ops[i], buffer), was[i]);
      std::memcpy(static_cast<void *>(&reused), &ops[i], kCallBytes);
      const bool up = ops[i].up != kNoUp;
      if (up) SetCallUp(reused, buffer, ops[i].up);
      wrong += !Same(reused, was[i]);
      if (up) reused = {};
    }
  }
  std::printf("%ld draws, %ld with data of their own, %ld wrong\n", draws, ups, wrong);
  return wrong || draws < 10000 || ups < 1000;
}
'''


def main():
    cb = read('guest', 'command_buffers.cpp')
    draw = cut(read('render', 'draw.h'), 'struct DrawCall {', '\n};\n')
    op = cb[cb.index('constexpr u32 kNoUp = '):cb.index('// A clear\'s or a resolve\'s values.')]
    functions = cut(cb, 'inline void SetOpCall(') + cut(cb, 'inline void SetCallUp(') + cut(cb, 'inline DrawCall CallOf(') + cut(cb, 'inline OpUp &SetOpUp(')
    condition = re.search(r'\n  if \((call\.up_vertices \|\| [^\n]*)\) \[\[unlikely\]\] \{\n    OpUp &up = SetOpUp', cb).group(1).replace('call.', 'c.')
    src = SRC.replace('//DRAWCALL', draw).replace('//OPCALL', op).replace('//FUNCTIONS', functions).replace('//CONDITION', condition)
    broken = {
        'as it is': None,
        'the last word of the call not copied': ('std::memcpy(static_cast<void *>(&o), &c, kCallBytes);', 'std::memcpy(static_cast<void *>(&o), &c, kCallBytes - 4);'),
        'a draw\'s own data not told to the op': ('  o.up = u32(buffer.ups.size());\n', ''),
        'the vertices without their count': ('  u.vertex_count = c.up_vertex_count;\n', ''),
        'the wide indices forgotten': ('  d.up_indices_32 = u.indices_32;\n', ''),
    }
    compiler = next((c for c in ('C:/devkitPro/msys2/clang64/bin/clang++.exe', shutil.which('clang++'), shutil.which('g++')) if c and os.path.isfile(c)), None)
    if not compiler:
        print('SKIPPED: no compiler')
        return 0
    with tempfile.TemporaryDirectory() as t:
        for i, (name, change) in enumerate(broken.items()):
            text = src
            if change:
                if src.count(change[0]) != 1:
                    raise SystemExit('FAIL: the text changed: ' + change[0])
                text = src.replace(*change)
            p, x = os.path.join(t, '%d.cpp' % i), os.path.join(t, '%d.exe' % i)
            open(p, 'w', encoding='utf-8').write(text)
            c = subprocess.run([compiler, '-std=c++23', '-O1', '-static', '-w', p, '-o', x], capture_output=True, text=True)
            if c.returncode:
                check('%s compiles\n%s' % (name, c.stderr[:1500]), False)
                continue
            r = subprocess.run([x], capture_output=True, text=True)
            check('%s: %s' % (name, r.stdout.strip()), (r.returncode == 0) == (change is None))
    clear = cut(cut(cb, 'struct HostCommandBuffer {', '\n};\n'), '  void ClearSortPlan() {', '\n  }\n')
    check('the lists go with the recording', all('    %s.clear();' % n in clear for n in ('ups', 'others', 'runs', 'sort_facts')))
    emptied = [cb[m.start():m.end() + 160] for m in re.finditer(r'ResetForRecording\(\w+->ops, ', cb)]
    check('wherever the ops go (%d places)' % len(emptied), len(emptied) >= 2 and all('->ClearSortPlan();' in e for e in emptied))
    run = cut(cb, 'void RecordRun(')
    check('every nested buffer is noted', cb.count('OpKind::Run, &buffer') == 1 and 'buffer->runs.push_back(command_buffer_va);' in run)
    plan = cut(cb, 'void PlanSortedRuns(')
    check('the sort\'s facts are as long as the ops', plan.index('b.sort_facts.resize(n);') < plan.index('b.sort_facts.data()'))
    others = re.findall(r'NewOp\(device_va, OpKind::(Clear|Resolve), &buffer\);\n  if \(!made\)\n    return;\n  made->call\.other = u32\(buffer->others\.size\(\)\);', cb)
    check('a clear and a resolve name their place', sorted(others) == ['Clear', 'Resolve'])
    print('FAIL' if bad else 'ok')
    return bool(bad)


if __name__ == '__main__':
    sys.exit(main())
