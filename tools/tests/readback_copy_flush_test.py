#!/usr/bin/env python3
"""Port 2319 (DI-nx): an image copied into a buffer for the CPU without an L2 flush of its own (renut_readback_copy_fence_flush).
The real lines of plume_deko3d_commands.cpp (the barriers around the copy in copyTextureRegion, the fence of executeCommandLists), built on a
small model of the console: a copy's bytes stay in the L2 cache until something writes it out, a barrier with DkInvalidateFlags_L2Cache or a
fence signalled with a flush; the CPU reads memory once it has waited for the fence. In every setting the CPU gets the copy's bytes, the copy
comes behind the draws and before the fence, and the option takes the flush away. A fence without its flush (planted) must be found.
Run: python tools/tests/readback_copy_flush_test.py
"""
import os
import re
import shutil
import subprocess
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__)))).replace('\\', '/')
text = open(ROOT + '/app/thirdparty/plume/plume_deko3d_commands.cpp', encoding='utf-8').read()
# fable2-nx: without the GPU breadcrumbs behind the copy (a diagnostic, no part of this).
text = re.sub(r'\n *if \(crumbsOn\(\)\)\n *crumb\([^;]*;', '', text)
cxx = next((c for c in ('C:/devkitPro/msys2/clang64/bin/clang++.exe', shutil.which('clang++'), shutil.which('g++')) if c and os.path.isfile(c)), None)
if not cxx:
    print('readback_copy_flush_test: no compiler: not run')
    sys.exit(0)


def between(start, end):
    at = text.index(start)
    return text[at:text.index(end, at)]


copy = between('const bool merge = Deko3DGetOptions().mergeBarriers && Deko3DGetOptions().readbackMerge;',
               '        }\n        else {\n            const Deko3DTexture *dt')
submit = text.index('void Deko3DCommandQueue::executeCommandLists(')
signal = re.search(r'dkQueueSignalFence\(device->queue, &f->fence, (\w+)\);', text[submit:text.index('waitForCommandFence', submit)])
rule = re.search(r'g_deko3dOptions\.readbackFenceFlush = ([^;]*);', open(ROOT + '/app/src/renut_engine/gpu/sasrt_gpu_round.cpp', encoding='utf-8').read())

PROGRAM = r'''
#include <cstdint>
#include <cstdio>
struct Options { bool mergeBarriers, readbackMerge, readbackFenceFlush; } options;
static Options &Deko3DGetOptions() { return options; }
enum { DkBarrier_None, DkBarrier_Full };
enum : uint32_t { DkInvalidateFlags_Image = 1, DkInvalidateFlags_L2Cache = 16, Deko3DWhyCopy = 1, Deko3DWhyMerged = 2 };
struct Stats { int copyReadback; } stats;
static Stats &GetDeko3DStats() { return stats; }
struct Machine {
  int image = 7, l2 = 0, memory = 0, flushes = 0, bad = 0;
  bool dirty = false, drawing = true;  // the image's last draw may still run
  void barrier(int mode, uint32_t flags) {
    if (mode == DkBarrier_Full) drawing = false;
    if (flags & DkInvalidateFlags_L2Cache) flush();
  }
  void flush() { if (dirty) memory = l2; dirty = false; ++flushes; }
  void copy() { bad += drawing; l2 = image; dirty = true; }
} *cmd;
static int v, rect, dst;
static void dkCmdBufBarrier(Machine *m, int mode, uint32_t flags) { m->barrier(mode, flags); }
static void dkCmdBufCopyImageToBuffer(Machine *m, int *, int *, int *, int) { m->copy(); }
struct List {
  int pendingBarrierMode = 0; uint32_t pendingBarrierInvalidate = 0, pendingBarrierWhy = 0; bool pendingBarrier = false;
  template <int> void bumpRound() {}
  void startCopy(int &n, bool) { flushBarriers(); ++n; }
  void flushBarriers() {
    if (!pendingBarrier) return;
    dkCmdBufBarrier(cmd, pendingBarrierMode, pendingBarrierInvalidate);
    pendingBarrier = false; pendingBarrierMode = 0; pendingBarrierInvalidate = 0;
  }
  void readback() {
%s
  }
};
int main() {
  int bad = 0;
  for (int n = 0; n < 8; ++n) {
    options = {bool(n & 1), bool(n & 2), bool(n & 4)};
    Machine m;
    cmd = &m;
    List list;
    list.readback();
    list.flushBarriers();  // the list's end
    const int own = m.flushes;
    if (%s) m.flush();     // the fence
    bad += m.memory != m.image || m.bad || own != (options.readbackFenceFlush ? 0 : 1);
  }
  std::printf("%%d\n", bad);
}
'''


def run(copy, flush):
    with tempfile.TemporaryDirectory() as d:
        open(d + '/t.cpp', 'w', encoding='utf-8').write(PROGRAM % (copy, flush))
        env = dict(os.environ, PATH=os.path.dirname(cxx) + os.pathsep + os.environ['PATH'])
        p = subprocess.run([cxx, '-std=c++20', '-w', '-static', '-o', d + '/t.exe', d + '/t.cpp'], capture_output=True, text=True, env=env)
        if p.returncode:
            print(p.stderr[:3000])
            return -1
        return int(subprocess.run([d + '/t.exe'], capture_output=True, text=True, env=env).stdout)


fails = []
if not signal or not rule or 'On(kFenceFlush)' not in rule.group(1):
    fails.append('the fence of a submission, or the option of the key and kFenceFlush, was not found')
else:
    if run(copy, signal.group(1)) != 0:
        fails.append('the CPU does not get the bytes')
    if run(copy, 'false') <= 0:
        fails.append('planted: a fence without a flush was not found')
    if run(copy.replace('dkCmdBufBarrier(cmd, DkBarrier_Full, DkInvalidateFlags_Image);', ''), signal.group(1)) <= 0:
        fails.append('planted: no wait before the copy was not found')
print('readback_copy_flush_test:', '; '.join(fails) or 'ok')
sys.exit(1 if fails else 0)
