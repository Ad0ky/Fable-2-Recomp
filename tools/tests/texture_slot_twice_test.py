#!/usr/bin/env python3
"""Port 2328 (LP2-nx's t38): a bindless texture slot given back twice is never handed to two textures. AllocateTextureSlotLocked,
FreeTextureSlotLocked and ClearRetiredSlots (backend/video.cpp) cut out of the source and run at random over three frames in flight, some slots
given back twice; the function without its check is the planted mistake.
Run: python tools/tests/texture_slot_twice_test.py
"""
import os
import shutil
import subprocess
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__)))).replace('\\', '/') + '/app/src/renut_engine/gpu/'
cxx = next((c for c in ('C:/devkitPro/msys2/clang64/bin/clang++.exe', shutil.which('clang++'), shutil.which('g++')) if c and os.path.isfile(c)), None)
if not cxx:
    print('texture_slot_twice_test: no C++ compiler: not run')
    sys.exit(0)


def take(text, start):
    at = text.index(start)
    depth, i = 0, text.index('{', at)
    while True:
        depth += {'{': 1, '}': -1}.get(text[i], 0)
        i += 1
        if not depth:
            return text[at:i]


video = open(ROOT + 'backend/video.cpp', encoding='utf-8').read()
assert video.count('s.texture_slot_retired.assign(kTextureDescriptorCount, false);') == 1, 'set at the start'
clear, allocate, free = (take(video, s) for s in ('static void ClearRetiredSlots(', 'uint32_t Video::AllocateTextureSlotLocked() {', 'void Video::FreeTextureSlotLocked('))

PROGRAM = r'''
#include <cstdint>
#include <cstdio>
#include <memory>
#include <random>
#include <set>
#include <vector>
#define RGPU_WARN(...) ++g_told
#define RGPU_ERROR(...) ++g_full
int g_told = 0, g_full = 0;
namespace plume { enum class RenderTextureLayout { SHADER_READ }; struct Set { void setTexture(uint32_t, int *, RenderTextureLayout, int *) {} }; }
constexpr uint32_t kFirstDynamicTextureSlot = 3, kTextureDescriptorCount = 64, kInvalidDescriptor = ~0u;
struct VideoState {
  std::vector<bool> texture_slot_used = std::vector<bool>(64), texture_slot_retired = std::vector<bool>(64);
  uint32_t texture_slots_in_use = 0, frame = 0;
  std::vector<uint32_t> retired_texture_slots[3];
  std::unique_ptr<int> poison_texture, null_texture, poison_texture_view, null_texture_view;
  plume::Set set, *texture_set = &set;
};
VideoState g_state;
VideoState &State() { return g_state; }
bool S4SlotTableOn() { return false; }
void *g_s4_slot_textures[64];
void NoteTextureSlotDims(VideoState &, uint32_t, int *, int *) {}
struct Video { static uint32_t AllocateTextureSlotLocked(); static void FreeTextureSlotLocked(uint32_t); };
%s
%s
%s
int main() {
  std::mt19937 rng(2328);
  std::multiset<uint32_t> live;
  std::vector<uint32_t> gone[3];
  int shared = 0, twice = 0;
  for (int step = 0; step < 200000; ++step) {
    const uint32_t what = rng() %% 16;
    if (what < 7 && live.size() < 40) {
      const uint32_t slot = Video::AllocateTextureSlotLocked();
      if (slot != kInvalidDescriptor) shared += int(live.count(slot)), live.insert(slot);
    } else if (what < 13 && !live.empty()) {
      auto it = live.begin();
      std::advance(it, rng() %% live.size());
      const uint32_t slot = *it;
      live.erase(it);
      Video::FreeTextureSlotLocked(slot);
      gone[g_state.frame].push_back(slot);
    } else if (what == 13 && !gone[(g_state.frame + 2) %% 3].empty()) {
      Video::FreeTextureSlotLocked(gone[(g_state.frame + 2) %% 3].back());  // the frame before gave it back already
      ++twice;
    } else if (what == 14) {
      g_state.frame = (g_state.frame + 1) %% 3;
      ClearRetiredSlots(g_state, g_state.frame);
      gone[g_state.frame].clear();
    }
  }
  Video::FreeTextureSlotLocked(0), Video::FreeTextureSlotLocked(kInvalidDescriptor);  // the fixed ones and none: nothing
  std::printf("%%d %%d %%d\n", shared, int(twice > 1000), int(g_told == 16));
}
'''


def run(free):
    with tempfile.TemporaryDirectory() as d:
        open(d + '/t.cpp', 'w', encoding='utf-8').write(PROGRAM % (clear, allocate, free))
        env = dict(os.environ, PATH=os.path.dirname(cxx) + os.pathsep + os.environ['PATH'])
        p = subprocess.run([cxx, '-std=c++20', '-O2', '-w', '-static', '-o', d + '/t.exe', d + '/t.cpp'], capture_output=True, text=True, env=env)
        if p.returncode:
            print(p.stderr[:3000])
            return None
        return tuple(int(v) for v in subprocess.run([d + '/t.exe'], capture_output=True, text=True, env=env).stdout.split())


fails = []
if (got := run(free)) != (0, 1, 1):
    fails.append(f'as it is: {got}')
check = '!s.texture_slot_used[slot] || s.texture_slot_retired[slot]'
assert free.count(check) == 1
planted = run(free.replace(check, 'false'))
if not planted or not planted[0]:
    fails.append(f'without the check nothing was shared: {planted}')
print('texture_slot_twice_test:', '; '.join(fails) or 'ok')
sys.exit(1 if fails else 0)
