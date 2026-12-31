#!/usr/bin/env python3
"""Port 2225: the pre-pass's line in the log has room for each number it remembers.

backend/pre_pass.cpp's Report() keeps the counts of the time before in one array and walks through it: with one place too few the last number was
taken from whatever stood behind it (18014398509481984.0 draws a frame in Katamari's log). The function is compiled as it is, with made-up counts,
and must say the differences; the old size must be found out.

    python tools/tests/pre_pass_counts_test.py
"""
import os, re, subprocess, sys, tempfile

ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..')
CLANG = 'C:/devkitPro/msys2/clang64/bin/clang++.exe'
HEAD = r'''
#include <array>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <iterator>
#include <string>
#include <vector>
namespace fmt {
static std::vector<double> g_numbers;
static void Take(double v) { g_numbers.push_back(v); }
static void Take(const char *) {}
static void Take(const std::string &) {}
template <class... A> std::string format(const char *, A &&...a) { (Take(a), ...); return "x"; }
}
#define RGPU_INFO(text, ...) ((void)fmt::format(text, __VA_ARGS__))
namespace plume {
struct Deko3DOptions { bool prePass = true, prePassCheck = false, ownWords = true, stateWords = true; uint32_t prePassLeast = 0; } g_deko3dOptions;
@STATS@
Deko3DPrePassStats g_deko3dPrePass;
}
'''
MAIN = r'''
int main() {
  plume::Deko3DPrePassStats &s = plume::g_deko3dPrePass;
  std::atomic<uint64_t> *single[] = {&s.groups, &s.draws, &s.vertices, &s.samples, &s.asked, &s.unknown, &s.counted, &s.refused};
  int wrong = 0;
  for (uint64_t turn = 1; turn <= 5; ++turn) {
    s.frames += 10;
    uint64_t k = 0;
    std::vector<double> right;
    for (auto &c : s.closes) { c += 10 * (100 + ++k * turn); right.push_back(double(100 + k * turn)); }
    for (auto &c : s.turned) { c += 10 * (100 + ++k * turn); right.push_back(double(100 + k * turn)); }
    for (auto *c : single) { *c += 10 * (100 + ++k * turn); right.push_back(double(100 + k * turn)); }
    fmt::g_numbers.clear();
    Report();
    for (const double r : right) {
      bool there = false;
      for (const double n : fmt::g_numbers)
        there |= n > r - 0.001 && n < r + 0.001;
      wrong += !there;
    }
    for (const double n : fmt::g_numbers)
      wrong += n > 1e6;
  }
  std::printf("%d\n", wrong);
  return wrong != 0;
}
'''


def main():
    def text(p):
        return open(os.path.join(ROOT, p), encoding='utf-8').read()
    code = text('app/src/renut_engine/gpu/backend/pre_pass.cpp')
    report = code[code.index('[[gnu::cold]] void Report() {'):]
    report = report[:report.index('\n}\n') + 3]
    header = text('app/thirdparty/plume/plume_deko3d.h')
    stats = re.search(r'    struct Deko3DPrePassStats \{.*?\n    \};\n', header, re.S)[0]
    room = re.search(r'std::array<uint64_t, (\d+) \+', report)
    if not room:
        print('pre_pass_counts_test: the array has changed its look')
        return 1
    bad = 0
    with tempfile.TemporaryDirectory() as tmp:
        for name, body, good in (('as it is', report, True), ('one place too few', report.replace(room[0], 'std::array<uint64_t, %d +' % (int(room[1]) - 1)), False)):
            source, exe = os.path.join(tmp, 'r.cpp'), os.path.join(tmp, 'r%d.exe' % good)
            open(source, 'w', encoding='utf-8').write(HEAD.replace('@STATS@', stats) + body + MAIN)
            subprocess.run([CLANG, '-std=c++20', '-O1', '-static', '-D_GLIBCXX_ASSERTIONS', '-D_LIBCPP_HARDENING_MODE=_LIBCPP_HARDENING_MODE_FAST', source, '-o', exe],
                           check=True)
            ran = subprocess.run([exe], capture_output=True, text=True)
            if (ran.returncode == 0) != good:
                print('WRONG: %s: exit %d, %s wrong numbers' % (name, ran.returncode, ran.stdout.strip()))
                bad += 1
    print('pre_pass_counts_test: %s' % ('%d wrong' % bad if bad else 'ok'))
    return 1 if bad else 0


sys.exit(main())
