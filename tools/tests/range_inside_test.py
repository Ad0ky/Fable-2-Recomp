"""Port 2437 (F3NX / FNV-NX, 2026-12-30): the range cache of game files (host_path_file.cpp) answers a read that lies whole inside a range it holds.
Its own code (from RangeEntry to ReadFromRange) is cut out and run against made-up files: every answer must be the file's bytes at the
file's own length, a read past the kept bytes (or the file's end) must go to the disk, another file's range must never answer, the cap holds and the
key gives the same read only. Mistakes planted in the rule and in the look-up are found."""
import os
import subprocess
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
SOURCE = ROOT + '/sdk/src/filesystem/devices/host_path_file.cpp'
RULE = ROOT + '/sdk/include/rex/filesystem/range_rule.h'

HEAD = r'''
#include <algorithm>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <memory>
#include <mutex>
#include <new>
#include <random>
#include <span>
#include <unordered_map>
#include <vector>
#include "range_rule.h"
#define REXCVAR_GET(name) cv_##name
#define REXLOG_INFO(...) (void)0
#define REXLOG_WARN(...) (void)0
int cv_masseffect_io_ranges_min_mb = 0, cv_masseffect_io_ranges_min_kb = 4, cv_masseffect_io_ranges_mb = 1, cv_masseffect_io_ranges_max_mb = 12;
int cv_rex_io_ranges_auto_off_mb = 0;
bool cv_rex_io_ranges_inside = true;
namespace rex::filesystem {
'''
MAIN = r'''
}  // namespace
using namespace rex::filesystem;
int main(int argc, char**) {
  if (argc > 1) cv_rex_io_ranges_inside = false;
  std::mt19937 rng(5);
  std::vector<std::vector<uint8_t>> files(3);
  for (auto& f : files) { f.resize(300000 + rng() % 200000); for (auto& b : f) b = uint8_t(rng()); }
  uint64_t disk = 0, ram = 0, small_ram = 0, wrong = 0, over = 0;
  std::vector<uint8_t> got(200000);
  for (int i = 0; i < 60000; ++i) {
    const uint32_t id = rng() % 3;
    const auto& f = files[id];
    const size_t length = rng() % 4 ? 1 + rng() % 6000 : 4096 * (1 + rng() % 24);
    const size_t at = rng() % 3 ? rng() % f.size() : f.size() + 3000 - rng() % 8000;  // (some begin past the end: nothing to read)
    const size_t right = at < f.size() ? std::min(length, f.size() - at) : 0;
    size_t n = ~size_t(0);
    const std::span<uint8_t> buffer(got.data(), length);
    std::fill(got.begin(), got.begin() + length, 0xEE);
    const bool eligible = EligibleRange(length);
    if ((eligible || cv_rex_io_ranges_inside) && ReadFromRange(id + 1, at, buffer, &n)) {
      ++ram, small_ram += !eligible;
      wrong += n != right || (right && std::memcmp(got.data(), f.data() + at, right) != 0);
    } else {
      ++disk;
      if (eligible && right) SaveRange(id + 1, at, uint32_t(length), f.data() + at, right);
    }
    over += g_ranges_bytes > (uint64_t(1) << 20);
  }
  // the rule at its edges
  constexpr uint64_t M = ~uint64_t(0);
  const bool edges = PlaceInRange(10, 5, 10, 5) == 0 && PlaceInRange(10, 5, 14, 1) == 4 && PlaceInRange(10, 5, 15, 1) == kNotInside && PlaceInRange(10, 5, 11, 5) == kNotInside &&
                     PlaceInRange(10, 5, 9, 2) == kNotInside && PlaceInRange(10, 5, 10, 0) == kNotInside && PlaceInRange(10, 5, 12, M) == kNotInside && PlaceInRange(0, 0, 0, 1) == kNotInside &&
                     PlaceInRange(M - 4, 5, M, 1) == 4;
  std::printf("%llu from the card, %llu kept (%llu of them small), %llu wrong, %llu over the cap, edges %d\n", (unsigned long long)disk, (unsigned long long)ram,
              (unsigned long long)small_ram, (unsigned long long)wrong, (unsigned long long)over, edges);
  if (wrong || over || !edges) return 1;
  return cv_rex_io_ranges_inside ? (small_ram > 1000 ? 0 : 2) : (small_ram == 0 ? 0 : 3);
}
'''


def run(source, rule, *args):
    with tempfile.TemporaryDirectory() as d:
        open(d + '/range_rule.h', 'w', encoding='utf-8').write(rule)
        open(d + '/t.cpp', 'w', encoding='utf-8').write(source)
        subprocess.check_call(['clang++', '-std=c++20', '-O1', '-w', '-static', '-I' + d, '-o', d + '/t.exe', d + '/t.cpp'])
        r = subprocess.run([d + '/t.exe', *args], capture_output=True, text=True)
        return r.returncode, r.stdout.strip()


def main():
    text = open(SOURCE, encoding='utf-8').read().replace('\r\n', '\n')
    rule = open(RULE, encoding='utf-8').read()
    part = text[text.index('struct RangeEntry {'):text.index('// masseffect_io_preload_verify: a read from')]
    program = HEAD + 'namespace {\n' + part + '}\n' + MAIN.replace('}  // namespace\n', '}  // namespace rex::filesystem\n', 1)
    bad = 0
    for args in ((), ('off',)):
        rc, said = run(program, rule, *args)
        print('key off:' if args else 'key on: ', said)
        bad += rc != 0
    for what, in_rule, a, b in (
            ('a read past the kept bytes', True, 'length <= kept - skip', 'length <= kept'),
            ('from the range\'s start', False, 'data->data() + skip, n', 'data->data(), n'),
            ('another file\'s range', False, 'if (e.id != id) continue;', ''),
            ('the bytes asked for, not the bytes kept', False, 'PlaceInRange(e.displacement, e.data->size(),', 'PlaceInRange(e.displacement, e.request,')):
        side = rule if in_rule else program
        assert side.count(a) == 1, (what, side.count(a))
        side = side.replace(a, b)
        rc, _ = run(program, side) if in_rule else run(side, rule)
        print('planted (%s): %s' % (what, 'found' if rc else 'NOT FOUND'))
        bad += rc == 0
    read = text[text.index('X_STATUS HostPathFile::ReadSync('):]
    read = read[:read.index('\n}\n')]
    inside = read.index('REXCVAR_GET(rex_io_ranges_inside) && ReadFromRange(')
    if not read.index('window_start_ + window_bytes_') < inside < read.index('FillWindow(') < read.rindex('ReadFromRange(') < read.index('DirectRead('):
        bad += 1
        print('WRONG: the order in ReadSync')
    print('ALL OK' if not bad else '%d WRONG' % bad)
    return bad != 0


if __name__ == '__main__':
    sys.exit(main())
