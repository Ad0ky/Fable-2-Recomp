#!/usr/bin/env python3
"""Port 1159: a frame capture's capture.pack. The writer (render/draw.cpp, s4cap::Writer) is compiled from the source
and its packs unpacked by tools/capture_unpack.py; a pack cut short, a bad name and a file already there; the reader unpacks
by itself.
  python tools/tests/capture_unpack_test.py
"""
import os
import re
import shutil
import struct
import subprocess
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
sys.path.insert(0, os.path.join(ROOT, 'tools'))
import capture_unpack as cu  # noqa: E402

bad = []
tmp = tempfile.mkdtemp(prefix='capture_unpack_')
try:
    src = open(os.path.join(ROOT, 'app/src/renut_engine/gpu/render/draw.cpp'), encoding='utf-8').read()
    a, z = src.find('\nstruct Writer {'), src.find('\nbool g_active = false;')
    msys = 'C:/devkitPro/msys2/clang64/bin'
    if os.path.isdir(msys):
        os.environ['PATH'] = msys + os.pathsep + os.environ['PATH']
    cxx = shutil.which('clang++') or shutil.which('g++')

    # banjo-nx (2026-12-30): the writer whole (thread, queue, gathering, the line at the end), with stand-ins for the log, zstd (a file as it is) and
    # the keys. Two captures: the second's pack is slow to open, as on the card, so that most of its files wait. Counted: openings of the pack.
    HEAD = r"""
#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <deque>
#include <filesystem>
#include <mutex>
#include <string>
#include <thread>
#include <vector>
using u8 = uint8_t;
static bool g_images = false, renut_capture_pack = true;
#define banjo_gpu5_capture_images g_images
#define REXCVAR_GET(x) (x)
static std::atomic<int> g_done{0}, g_warned{0}, g_opened{0};
static std::atomic<double> g_most{0};
static std::atomic<uint64_t> g_files{0};
template <class A, class... R> void Info(const char *f, A a, R... r) {
  if (std::strstr(f, "pack complete")) {
    double d[3]; int n = 0;
    ([&] { if constexpr (std::is_same_v<R, double>) d[n++] = r; }(), ...);
    if constexpr (std::is_same_v<A, uint64_t>) g_files = a;
    g_most = d[1]; ++g_done; } }
#define RGPU_INFO(...) Info(__VA_ARGS__)
#define RGPU_WARN(...) (++g_warned)
inline size_t ZSTD_compressBound(size_t n) { return n + 9; }
inline size_t ZSTD_compress(void *to, size_t, const void *from, size_t n, int) { if (n) std::memcpy(to, from, n); return n; }
inline bool ZSTD_isError(size_t) { return false; }
inline const char *ZSTD_getErrorName(size_t) { return ""; }
namespace banjo::renut_gpu { template <class F> void StartLongLivedThread(F f, size_t) { std::thread(f).detach(); } }
static int g_slow_ms = 0;
static std::FILE *Open(const char *p, const char *m) { ++g_opened; std::this_thread::sleep_for(std::chrono::milliseconds(g_slow_ms)); return std::fopen(p, m); }
#define fopen(p, m) Open_(p, m)
namespace std { inline FILE *Open_(const char *p, const char *m) { return ::Open(p, m); } }
"""
    MAIN = r"""
#undef fopen
int main(int, char **v) {
  const std::filesystem::path one = v[1], two = v[2];
  const auto wait = [](int n) { for (int i = 0; i < WAIT && g_done < n; ++i) std::this_thread::sleep_for(std::chrono::milliseconds(5)); return g_done == n; };
  QueueText(one / "index.txt", "abc");
  Queue(one / "empty.bin", {});
  Queue(one / "img_0001.bin.zst", std::vector<u8>(70000, 7));
  QueueText(one / "settings.toml", "s");
  std::this_thread::sleep_for(std::chrono::milliseconds(60));
  if (g_done) return 2;  // (its picture has not come)
  Queue(one / "scanout.rgba.zst", std::vector<u8>(9, 1));
  if (!wait(1) || g_files != 5) return 3;
  g_opened = 0; g_slow_ms = 10;
  for (int i = 0; i < 600; ++i) Queue(two / ("guest_" + std::to_string(i)), std::vector<u8>(size_t(i % 97) * SIZE, u8(i)));
  QueueText(two / "settings.toml", "s"); QueueText(two / "scanout_not_read.txt", "");
  if (!wait(2) || g_files != 602) return 4;
  std::printf("%d %.1f\n", int(g_opened), g_most.load());
  return g_warned ? 5 : 0; }
"""

    def run(code, what):
        d, size = tempfile.mkdtemp(dir=tmp), 3500 if what in ('as it is', 'no limit') else 100
        cpp, exe, one, two = (os.path.join(d, n) for n in ('t.cpp', 't.exe', 'frame_01_0001s', 'frame_02_0001s'))
        os.mkdir(one)
        os.mkdir(two)
        open(os.path.join(one, 'capture.pack'), 'wb').write(b'an earlier run\'s')
        open(cpp, 'w', encoding='utf-8').write(HEAD + code + MAIN)
        p = subprocess.run([cxx, '-std=c++20', '-O1', '-w', '-DSIZE=%d' % size, '-DWAIT=%d' % (600 if size == 100 else 12000)] + (['-static'] if os.name == 'nt' else []) + [cpp, '-o', exe], capture_output=True, text=True)
        if p.returncode:
            return ['does not compile (%s): %s' % (what, p.stderr[:600])]
        r = subprocess.run([exe, one, two], capture_output=True, text=True)
        if r.returncode:
            return ['the writer ended with %d' % r.returncode]
        wrong = []
        opened, most = r.stdout.split()
        if int(opened) > 40:
            wrong.append('%s openings for 602 files' % opened)
        if float(most) > 48.0:
            wrong.append('%s MB waited' % most)
        for d, want in ((one, {'index.txt': b'abc', 'empty.bin': b'', 'img_0001.bin.zst': b'\x07' * 70000, 'settings.toml': b's',
                               'scanout.rgba.zst': b'\x01' * 9}),
                        (two, dict([('guest_%d' % i, bytes([i & 255]) * (i % 97 * size)) for i in range(600)] +
                                   [('settings.toml', b's'), ('scanout_not_read.txt', b'')]))):
            if cu.unpack(d) != (len(want), None):
                wrong.append('unpack: another number of files, or a problem')
            if {n: open(os.path.join(d, n), 'rb').read() for n in os.listdir(d) if n != cu.PACK} != want:
                wrong.append('the files differ')
        if what == 'as it is':
            print('writer: 602 files in %s openings of the pack, at most %s MB waited' % (opened, most))
        return wrong

    if a < 0 or z < a:
        bad.append('the writer was not found in draw.cpp')
    elif not cxx:
        print('no C++ compiler: the writer was not run')
    else:
        code = src[a:z]
        bad += run(code, 'as it is')
        for what, old, new in (('every file by itself', 'if (last || pack.entries.size() >= kPackBytes)', 'if (true)'),
                               ('the last piece forgotten', 'if (last || pack.entries.size() >= kPackBytes)', 'if (pack.entries.size() >= kPackBytes)'),
                               ('the line without the picture', 'ended && seen', 'ended'),
                               ('a length of 32 bits', 'put(&data_bytes, 8);', 'put(&data_bytes, 4);'),
                               ('no limit', 'writer->queued + bytes.size() <= most', 'true')):
            if code.count(old) != 1:
                bad.append('fault "%s" has no place' % what)
            elif not run(code.replace(old, new), what):
                bad.append('fault "%s" was not noticed' % what)

    def entry(name, data):
        return b'BCP1' + struct.pack('<IQ', len(name), len(data)) + name + data

    def case(what, raw, want, message, files):
        d = tempfile.mkdtemp(dir=tmp)
        open(os.path.join(d, 'kept.txt'), 'w').write('mine')
        open(os.path.join(d, cu.PACK), 'wb').write(raw)
        n, problem = cu.unpack(d)
        there = sorted(f for f in os.listdir(d) if f != cu.PACK)
        if n != want or bool(problem) != message or there != sorted(files + ['kept.txt']):
            bad.append('%s: %r %r %r' % (what, n, problem, there))
        if open(os.path.join(d, 'kept.txt')).read() != 'mine':
            bad.append(what + ': a file already there was written over')
    case('whole', entry(b'a.txt', b'1') + entry(b'kept.txt', b'2'), 2, False, ['a.txt'])
    case('cut in the data', entry(b'a.txt', b'1') + entry(b'b.txt', b'12345')[:-2], 1, True, ['a.txt'])
    case('cut in the head', entry(b'a.txt', b'1') + b'BCP1\1', 1, True, ['a.txt'])
    case('a huge length', b'BCP1' + struct.pack('<IQ', 4, 1 << 62) + b'a.txt', 0, True, [])
    for name in (b'../x.txt', b'..\\x.txt', b'C:x.txt', b'..', b''):
        case('the name %r' % name, entry(name, b'1'), 0, True, [])
    if cu.unpack(tempfile.mkdtemp(dir=tmp)) != (0, None):
        bad.append('a folder without a pack')
    if 'capture_unpack.unpack(args.folder)' not in open(os.path.join(ROOT, 'tools/frame_capture_read.py'), encoding='utf-8').read():
        bad.append('frame_capture_read.py does not unpack')
finally:
    shutil.rmtree(tmp, ignore_errors=True)
print('\n'.join(bad) if bad else 'capture_unpack_test: ok')
sys.exit(1 if bad else 0)
