#!/usr/bin/env python3
"""banjo-nx (2026-12-30, banjo_renut_diag_repeat_ops): the census of draws that are the draw at their place one frame ago.

guest/repeat_ops_rule.h as it is: a field's number kept from the changed words alone is the number of the whole image, whatever way the image came
there, and only the fields whose words differ have another; a frame like the last is found draw by draw, one with draws put in, left out or
turned round again behind them, a draw drawn five times is found five times; the counts say what was changed on purpose.
Forms of it broken on purpose are noticed.

    python tools/tests/repeat_ops_test.py        (needs a host C++ compiler; skipped without)
"""
import os
import shutil
import subprocess
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
MAIN = r'''
#include <algorithm>
#include <cstdio>
#include <random>
#include "rule.h"
using namespace renut::gpu::repeat_ops;
#define CHECK(x) do { if (!(x)) { std::printf("line %d: %s\n", __LINE__, #x); return 1; } } while (0)
constexpr uint32_t kFrom = 64, kGap = 256, kGapEnd = 1024, kTo = 2048;
constexpr uint32_t Fields(uint32_t at) { return at < 128 ? 1u : at < 192 ? 3u : at < kGapEnd + 512 ? 1u << 5 : at < kTo - 64 ? 1u << 17 : 0u; }
using Img = Image<kFrom, kGap, kGapEnd, kTo, &Fields>;
int main() {
  std::mt19937 rng(4310);
  // The image: by the changes and at once.
  std::vector<uint8_t> state(kTo), other(kTo);
  Img by_changes;
  for (int round = 0; round < 400; ++round) {
    for (int n = rng() % 9; n; --n)
      state[rng() % kTo] = uint8_t(rng());
    by_changes.Take(state.data());
    Img at_once;
    at_once.Take(state.data());
    for (uint32_t f = 0; f < kFields; ++f)
      CHECK(by_changes.field[f] == at_once.field[f]);
    other = state;
    uint32_t at = rng() % kTo;
    other[at] ^= 1u << (rng() % 8);
    Img changed;
    changed.Take(other.data());
    const bool read = at >= kFrom && (at < kGap || at >= kGapEnd);
    for (uint32_t f = 0; f < kFields; ++f)
      CHECK((changed.field[f] != at_once.field[f]) == (read && (Fields(at & ~3u) >> f & 1u)));
  }
  // Frames: every draw of a changed one is found where it was, when it was there.
  for (int round = 0; round < 300; ++round) {
    std::vector<Draw> last;
    for (int n = 200 + rng() % 300; n; --n) {
      Draw d;
      d.name = rng() % 3 ? last.size() + 1 : 1000000 + rng() % 20;  // (some are drawn again and again)
      d.part[kPartFloats] = uint32_t(last.size());                  // (which one it was)
      d.answered = true;
      last.push_back(d);
    }
    std::vector<Draw> now = last;
    size_t fresh = 0;
    for (int n = rng() % 6; n; --n) {  // draws in
      Draw d;
      d.name = 5000000 + ++fresh;
      now.insert(now.begin() + rng() % now.size(), d);
    }
    const size_t from = rng() % (now.size() - 40), many = rng() % 30;  // draws out
    size_t gone_fresh = 0;
    for (size_t i = from; i < from + many; ++i)
      gone_fresh += now[i].name > 5000000;
    now.erase(now.begin() + from, now.begin() + from + many);
    Place place;
    place.Start(last.size());
    Counts counts;
    size_t found = 0;
    std::vector<uint8_t> taken(last.size());
    for (const Draw &d : now) {
      bool in_place;
      const uint32_t at = place.Find(last, d.name, in_place);
      if (at != kNone) {
        CHECK(last[at].name == d.name && !taken[at]);
        taken[at] = 1;
        ++found;
      }
      counts.Take(d, at != kNone ? &last[at] : nullptr, in_place);
    }
    counts.EndRun();
    CHECK(found + (fresh - gone_fresh) >= now.size() - 12);  // (one of many like it may be taken for another)
    CHECK(counts.draws == now.size() && counts.in_place + counts.moved == found && counts.in_place * 10 >= found * 8);
    CHECK(counts.same == found && counts.answered == found && counts.kept == found);
  }
  // The counts: one part, two parts, one answer, one counter, the runs.
  std::vector<Draw> last(100), now;
  for (size_t i = 0; i < last.size(); ++i)
    last[i].name = i + 1, last[i].answered = true;
  now = last;
  now[10].part[8] = 1;                              // one part alone
  now[20].part[8] = now[20].part[kPartMesh] = 1;    // two
  now[30].part[0] = 1;                              // a slot nobody samples: the same state
  now[40].part[kPartFloats] = 1;                    // the floats: likewise
  now[50].answer[kAnPipeline] = 1;
  now[60].answer[kAnBlock] = 1;                     // (not one of 'every answer')
  now[70].counter[kCnTexture] = 1;
  now[80].answered = false;
  Place place;
  place.Start(last.size());
  Counts c;
  for (const Draw &d : now) {
    bool in_place;
    const uint32_t at = place.Find(last, d.name, in_place);
    CHECK(at != kNone && in_place);
    c.Take(d, &last[at], in_place);
  }
  c.EndRun();
  CHECK(c.in_place == 100 && c.same == 98 && c.same_loose == 97 && c.same_all == 97);
  CHECK(c.differ[8] == 2 && c.alone[8] == 1 && c.differ[kPartMesh] == 1 && c.alone[kPartMesh] == 0 && c.differ[0] == 0);
  CHECK(c.answered == 97 && c.kept == 96 && c.answer[kAnPipeline] == 96 && c.answer[kAnBlock] == 96);
  CHECK(c.stood[kCnTexture] == 96 && c.stood[kCnFrame] == 97);
  CHECK(c.runs == 5 && c.run_draws[0] == 96 && c.run_draws[1] == 77 && c.run_draws[2] == 0);  // 10, 9, 29, 29, 19
  std::puts("ok");
}
'''


def build_and_run(cxx, header):
    env = dict(os.environ, PATH=os.path.dirname(cxx) + os.pathsep + os.environ.get('PATH', ''))
    with tempfile.TemporaryDirectory() as d:
        open(d + '/test.cpp', 'w', encoding='utf-8').write(MAIN)
        open(d + '/rule.h', 'w', encoding='utf-8').write(header)
        r = subprocess.run([cxx, '-std=c++20', '-O1', '-w', '-static', '-o', d + '/test.exe', d + '/test.cpp'], capture_output=True, text=True, env=env)
        if r.returncode:
            return -1, 'does not compile:\n' + r.stderr[:3000]
        p = subprocess.run([d + '/test.exe'], capture_output=True, text=True, timeout=120, env=env)
        return p.returncode, p.stdout.strip() or 'ended with %d' % p.returncode


def main():
    header = open(ROOT + '/app/src/renut_engine/gpu/guest/repeat_ops_rule.h', encoding='utf-8').read().replace('\r\n', '\n')
    source = open(ROOT + '/app/src/renut_engine/gpu/guest/command_buffers.cpp', encoding='utf-8').read()
    if 'REXCVAR_DEFINE_BOOL(banjo_renut_diag_repeat_ops, false' not in source:
        print('FAILED: the census is not off by default')
        return 1
    cxx = os.environ.get('CXX') or shutil.which('clang++') or shutil.which('g++') or 'C:/devkitPro/msys2/clang64/bin/clang++.exe'
    if not (os.path.exists(cxx) or shutil.which(cxx)):
        print('SKIP: no host C++ compiler')
        return 0
    bad = 0
    for name, was, now in [
            (None, '', ''),
            ('a changed word is not taken out', '      Put(at, was);  // (out)\n', ''),
            ('no draw is found further on', 'if (is(at + d)) {', 'if (false) {'),
            ('a draw is found twice', '!used[i] && ', ''),
            ('the slots nobody samples count', 'kPartsLoose = Bit(0) | ', 'kPartsLoose = ')]:
        if name and header.count(was) != 1:
            print('FAILED: the text to break is gone:', name)
            bad = 1
            continue
        code, said = build_and_run(cxx, header.replace(was, now) if name else header)
        if not name:
            print(said)
            if code:
                return 1
        else:
            print('%s: %s' % (name, 'noticed' if code != 0 and 'does not compile' not in said else 'NOT NOTICED ' + said))
            bad |= code == 0 or 'does not compile' in said
    return int(bad)


if __name__ == '__main__':
    sys.exit(main())
