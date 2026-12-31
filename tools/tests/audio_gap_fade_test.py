#!/usr/bin/env python3
"""Port 2515 (FNV-NX): rex/audio/gap_fade.h: a hole in the sound fades out and in. The real header, and copies of it with planted
mistakes that the same checks have to find.
    python tools/tests/audio_gap_fade_test.py
"""
import os
import subprocess
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
HEADER = os.path.join(ROOT, 'sdk', 'include', 'rex', 'audio', 'gap_fade.h')
CXX = os.path.join(os.environ.get('LLVM_BIN', r'C:\devkitPro\msys2\clang64\bin'), 'clang++.exe')
PROGRAM = r'''
#include "gap_fade.h"
#include <cstdio>
#include <cstdlib>
#include <vector>
using rex::audio::GapFade;
static int failures = 0;
static void Check(bool ok, const char* what) { if (!ok) { std::printf("%s; ", what); ++failures; } }
constexpr size_t kBlock = GapFade::kPairs * 2;
// A stream of blocks: '.' a hole, 'S' loud sound (left -30000, right 32767), 'q' silence of the game's own. What comes out.
static std::vector<int16_t> Run(const char* blocks, GapFade& f) {
  std::vector<int16_t> out;
  for (const char* b = blocks; *b; ++b) {
    std::vector<int16_t> pcm(kBlock + 8, 77);  // (a guard behind the block)
    for (size_t i = 0; i < kBlock; ++i) pcm[i] = *b == 'S' ? (i & 1 ? 32767 : -30000) : *b == 'q' ? 0 : 1234;  // (a hole: what was in the buffer before)
    *b == '.' ? f.Hole(pcm.data()) : f.Sound(pcm.data());
    for (size_t i = kBlock; i < pcm.size(); ++i) Check(pcm[i] == 77, "nothing behind the block is written");
    out.insert(out.end(), pcm.begin(), pcm.begin() + kBlock);
  }
  return out;
}
static int Step(const std::vector<int16_t>& s) {  // the largest step between two samples of a channel
  int most = 0;
  for (size_t i = 2; i < s.size(); ++i) most = std::max(most, std::abs(s[i] - s[i - 2]));
  return most;
}
int main() {
  {
    GapFade f;
    const auto s = Run("SSS", f);
    bool same = true;
    for (size_t i = 0; i < s.size(); ++i) same &= s[i] == (i & 1 ? 32767 : -30000);
    Check(same, "sound without a hole is not touched, from the first sample on");
  }
  {
    GapFade f;
    const auto s = Run("S.S", f);
    Check(Step(s) <= 32767 / 32 + 2, "no step at either end of a hole");
    bool silent = true, after = true, sign = true;
    for (size_t i = kBlock + 64; i < 2 * kBlock; ++i) silent &= s[i] == 0;
    for (size_t i = 2 * kBlock + 64; i < 3 * kBlock; ++i) after &= s[i] == (i & 1 ? 32767 : -30000);
    for (size_t i = kBlock; i < kBlock + 60; ++i) sign &= i & 1 ? s[i] > 0 : s[i] < 0;
    Check(silent, "the rest of the hole is silent"), Check(after, "the sound is itself after 32 samples"), Check(sign, "each side fades by itself");
  }
  {
    GapFade f;
    const auto s = Run("S..S", f);
    bool silent = true;
    for (size_t i = 2 * kBlock; i < 3 * kBlock; ++i) silent &= s[i] == 0;
    Check(silent, "the fade is played once"), Check(Step(s) <= 1026, "and the sound comes back faded");
  }
  {
    GapFade f;
    const auto s = Run("Sq.S", f);
    bool silent = true;
    for (size_t i = 2 * kBlock; i < 3 * kBlock; ++i) silent &= s[i] == 0;
    Check(silent, "a hole behind silence is silent");
  }
  {
    GapFade f;
    Run("S", f);
    for (int i = 0; i < 48; ++i) Run(".", f);
    GapFade g = f;
    Check(std::abs(Run("S", f)[0]) < 2000, "a hole of 256 ms: still faded in");
    Run(".", g);
    for (int i = 0; i < 1000; ++i) Run(".", g);
    Check(Run("S", g)[0] == -30000, "a longer one: a new sound, as it is");
    Check(Step(Run("S.S", g)) <= 1026, "and the next hole fades again");
  }
  std::printf("\n");
  return failures != 0;
}
'''
PLANTED = (
    ('no fade out', 'if (missing_++ == 0) {', 'if (missing_++ == 99) {'),
    ('the fade at each block', 'last_[0] = last_[1] = 0;\n    }', '}\n    missing_ = 0;'),
    ('no fade in', 'if (missing_) [[unlikely]]', 'if (false)'),
    ('one side only', 'pcm[2 * i + 1] = int16_t(last_[1] *', 'pcm[2 * i + 1] = int16_t(last_[0] *'),
    ('the buffer not cleared', 'std::memset(pcm, 0, kPairs * 2 * sizeof(int16_t));', ''),
    ('half the buffer cleared', 'kPairs * 2 * sizeof(int16_t)', 'kPairs * sizeof(int16_t)'),
    ('a new sound is faded', 'missing_ <= kLongest && ', ''),
    ('the hole never ends', '      missing_ = 0;\n    }\n    last_[0]', '    }\n    last_[0]'),
    ('the last pair of the block before', 'last_[0] = pcm[2 * kPairs - 2];', 'last_[0] = pcm[2 * kPairs];'),
    ('faded in from the first block on', 'uint32_t missing_ = 0;', 'uint32_t missing_ = 1;'),
)


def main():
    if not os.path.exists(CXX):
        print('SKIPPED: no %s' % CXX)
        return 0
    text = open(HEADER, encoding='utf-8').read().replace('\r\n', '\n')
    env = dict(os.environ, PATH=os.path.dirname(CXX) + os.pathsep + os.environ['PATH'])
    bad = 0
    with tempfile.TemporaryDirectory() as d:
        open(os.path.join(d, 't.cpp'), 'w').write('#include <algorithm>\n' + PROGRAM)
        for what, old, new in ((None, '', ''),) + PLANTED:
            assert text.count(old) == 1 or what is None, what
            open(os.path.join(d, 'gap_fade.h'), 'w', encoding='utf-8').write(text if what is None else text.replace(old, new))
            exe = os.path.join(d, 't.exe')
            subprocess.run([CXX, '-std=c++20', '-O1', '-static', os.path.join(d, 't.cpp'), '-o', exe], check=True, env=env)
            r = subprocess.run([exe], capture_output=True, text=True)
            ok = (r.returncode == 0) == (what is None)
            bad += not ok
            print('%s %s' % ('ok  ' if ok else 'FAIL', 'the header%s' % ('' if ok else ': ' + r.stdout.strip()) if what is None else 'planted, found: ' + what))
    print('%d failed' % bad if bad else 'all ok')
    return bad != 0


if __name__ == '__main__':
    sys.exit(main())
