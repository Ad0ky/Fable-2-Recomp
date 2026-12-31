# Port 2442 (render/unmade_texture_rule.h; textures.cpp Create, BindTextureLocked, RetryUnmadeTexturesLocked): a texture whose image could
# not be made is tried again.
#   python tools/tests/unmade_texture_test.py
# A little model of the renderer with the real rule: 40 textures bound every frame, memory gone for a while. Each has to be there again
# soon after the memory is, without a try at every draw. Then planted mistakes, and the places in textures.cpp the rule rests on.
import os
import subprocess
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
RENDER = os.path.join(ROOT, 'app/src/renut_engine/gpu/render')
CLANG = os.environ.get('CLANGXX', 'clang++')
MAIN = r'''
#include <cstdio>
#include <map>
#include "rule.h"
using renut::gpu::UnmadeTextures;
static int bad = 0;
static void Check(bool ok, const char *what) { if (!ok && bad++ < 6) std::printf("  %s\n", what); }
// Bound every frame from 'first'; no memory in [gone, back). Returns the frame the last one was there, and the tries in between.
static void Run(int textures, uint64_t gone, uint64_t back, uint32_t most) {
  UnmadeTextures unmade;
  std::map<uint32_t, bool> entry;  // there with an image or without; no entry: made at the next bind
  uint64_t whole = 0, tries = 0;
  uint32_t busiest = 0;
  for (uint64_t frame = gone; frame < back + 2000; ++frame) {
    if (!unmade.Empty()) {
      const uint32_t n = unmade.Due(frame, most, [&](uint32_t key) {
        Check(entry.count(key) && !entry[key], "tried again though it is there");
        entry.erase(key);
      });
      busiest = n > busiest ? n : busiest;
    }
    int missing = 0;
    for (int draw = 0; draw < 3; ++draw)
      for (int t = 0; t < textures; ++t) {
        auto it = entry.find(uint32_t(t));
        if (it == entry.end()) {
          const bool made = frame >= back;
          entry[uint32_t(t)] = made;
          tries += !made;
          if (!made) unmade.Failed(uint32_t(t), frame);
        }
        missing += !entry[uint32_t(t)];
      }
    if (!missing && !whole) whole = frame;
  }
  const uint64_t gap = back - gone;
  // Never longer missing than the memory was gone (the wait doubles) or 256 frames, and the queue of 'most' a frame.
  const uint64_t most_wait = (gap < 256 ? gap : 256) + 8 + uint64_t(textures) / most + 1;
  Check(whole && whole - back <= most_wait, "still missing long after the memory was there again");
  uint64_t few = 2;
  for (uint64_t w = 4; w < gap && few < 9; w *= 2) ++few;
  Check(tries <= uint64_t(textures) * (few + gap / 256 + 1), "tried too often");
  Check(busiest <= most, "too many in one frame");
  Check(unmade.Empty(), "a made one is kept for good");
}
int main() {
  for (uint64_t gap : {1, 3, 4, 5, 13, 60, 300, 3000}) Run(40, 1000, 1000 + gap, 64), Run(200, 5, 5 + gap, 64);
  // One no draw binds again: forgotten; more than the most: not kept, none lost of those that are.
  UnmadeTextures u;
  for (uint32_t k = 0; k < 3000; ++k) u.Failed(k, 10);
  Check(u.Size() == UnmadeTextures::kMost, "more kept than the most");
  uint32_t seen = 0;
  for (uint64_t f = 10; f < 3000; ++f) seen += u.Due(f, 64, [](uint32_t) {});
  Check(seen == UnmadeTextures::kMost && u.Empty(), "each once, then forgotten");
  // Some wait while others are forgotten: none of those that wait goes with them.
  UnmadeTextures v;
  for (uint32_t k = 0; k < 10; ++k) v.Failed(k, 0);
  uint32_t late = 0;
  for (uint64_t f = 0; f < 1100; ++f) {
    if (f == 1026)
      for (uint32_t k = 100; k < 110; ++k) v.Failed(k, f);
    v.Due(f, 64, [&](uint32_t key) { late += key >= 100; });
  }
  Check(late == 10, "one that waited is lost");
  return bad != 0;
}
'''
PLACES = [
    ('g_create_refused = !ReportDeviceLost(device);  // port 2442', 'no image: to be tried again'),
    ('g_unmade_textures.Failed(slot_key, g_frame);  // port 2442', 'noted at the bind'),
    ('it != g_textures.end() && it->second && !it->second->texture)\n      ReleaseHostTextureLocked(key, false);', 'only an entry without an image goes'),
    ('if (!g_unmade_textures.Empty()) [[unlikely]]\n    RetryUnmadeTexturesLocked();', 'at the frame\'s start'),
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
    rule, textures = read('unmade_texture_rule.h'), read('textures.cpp')
    failed = 0
    rc, out = run(rule)
    print('the rule: %s' % ('ok' if not rc else 'WRONG\n' + out))
    failed += rc != 0
    for what, a, b in [
        ('the wait never grows', 'e.wait * 2', 'e.wait'),
        ('the wait grows without end', 'e.wait < kLongestWait ? e.wait * 2 : kLongestWait', 'e.wait * 2'),
        ('a second failure is not noted', 'e.waiting = true, e.at = frame + e.wait', 'e.at = frame + e.wait'),
        ('made ones are never forgotten', 'frame - e.at >= kForget', 'false'),
        ('no most a frame', ' && count < most', ''),
        ('one is skipped when another is forgotten', 'entries_.pop_back();\n        continue;', 'entries_.pop_back(); entries_.pop_back();\n        continue;'),
    ]:
        if rule.count(a) != 1:
            print('planted, not placed:', what)
            failed += 1
            continue
        try:
            rc, _ = run(rule.replace(a, b))
        except subprocess.TimeoutExpired:
            rc = 1
        print('  planted (%s): %s' % (what, 'found' if rc else 'NOT FOUND'))
        failed += rc == 0
    for text, what in PLACES:
        if textures.count(text) != 1:
            print('textures.cpp, not there (once):', what)
            failed += 1
    print('FAILED' if failed else 'ALL OK')
    return failed != 0


if __name__ == '__main__':
    sys.exit(main())
