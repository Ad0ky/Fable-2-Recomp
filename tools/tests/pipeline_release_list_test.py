#!/usr/bin/env python3
"""Ports 1138 and 2364: the pipeline list a release brings (render/pipeline.cpp ReadListFile, AddReleaseList), compiled as it is around a stand-in
for the records' decoding, against the same walk written here: whole lists, lists cut at every kind of place, sizes that are no record's, records
whose shaders the build lacks, ones listed already, twice in the file, another version, no file, an empty one.
  python tools/tests/pipeline_release_list_test.py        (with the faults planted: each must be seen)"""
import os
import random
import shutil
import struct
import subprocess
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
SOURCE = os.path.join(ROOT, 'app', 'src', 'renut_engine', 'gpu', 'render', 'pipeline.cpp')
KEY, VERSION, STREAMS = 64, 9, 16
MAIN = r'''
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <memory>
#include <string>
#include <unordered_set>
#include <vector>
using u32 = uint32_t;
struct PipelineKey { char bytes[%d]; };
constexpr char kListMagic[4] = {'R', 'P', 'L', 'S'};
constexpr u32 kListVersion = %d, kMaxVertexStreams = %d;
struct ListHeader { char magic[4]; u32 version, key_size, streams; };
struct Job { uint64_t hash = 0; u32 size = 0; };
struct { std::unordered_set<uint64_t> listed; } g_list;
bool g_on = true;
std::string g_name;
#define REXCVAR_GET(x) x##_
#define renut_pipeline_list_release_ g_on
#define renut_pipeline_list_ g_name
#define RGPU_WARN(...) std::printf("warn\n")
#define RGPU_INFO(...) std::printf("counts %%zu %%zu %%zu\n", added, records, unread)
namespace banjo::renut_gpu { std::filesystem::path NextToExecutable(const std::string &s) { return s; } }
// The hash is the record's first word, its last byte must be the word's low byte; an odd word: a shader this build lacks.
bool DecodeRecord(const char *data, size_t size, Job &job) {
  std::memcpy(&job.hash, data, 8);
  job.size = u32(size);
  if (uint8_t(data[size - 1]) != uint8_t(job.hash)) { std::printf("not the record's bytes\n"); return false; }
  return !(job.hash & 1);
}
@CODE@
int main(int argc, char **argv) {
  g_name = argv[1];
  for (int i = 2; i < argc; ++i) g_list.listed.insert(std::strtoull(argv[i], nullptr, 10));
  std::vector<std::unique_ptr<Job>> jobs;
  AddReleaseList(jobs);
  for (const auto &j : jobs) std::printf("%%llu %%u\n", (unsigned long long)j->hash, j->size);
}
''' % (KEY, VERSION, STREAMS)


def part(text, start):
    i = text.index(start)
    return text[i:text.index('\n}\n', i) + 3]


def expected(data, listed):
    if data is None:
        return ''
    if len(data) < 16 or data[:4] != b'RPLS' or struct.unpack('<3I', data[4:16]) != (VERSION, KEY, STREAMS):
        return 'warn\n'
    listed, out, at, records, unread = set(listed), [], 16, 0, 0
    while len(data) - at >= 4:
        size = struct.unpack_from('<I', data, at)[0]
        at += 4
        if size < KEY or size > 64 * 1024 or len(data) - at < size:
            break
        records += 1
        h = struct.unpack_from('<Q', data, at)[0]
        at += size
        if h & 1:
            unread += 1
        elif h not in listed:
            listed.add(h)
            out.append('%d %d\n' % (h, size))
    return 'counts %d %d %d\n' % (len(out), records, unread) + ''.join(out)


def cases():
    r = random.Random(2364)

    def record(h, size):
        return struct.pack('<IQ', size, h) + bytes(r.randrange(256) for _ in range(size - 9)) + bytes([h & 255])

    head = b'RPLS' + struct.pack('<3I', VERSION, KEY, STREAMS)
    body = b''.join(record(r.randrange(40), r.choice((KEY, KEY + 1, 200, 5000))) for _ in range(60))
    yield None, []
    yield b'', []
    yield head[:9], []
    yield head, []
    yield b'RPLT' + head[4:] + body, []
    yield b'RPLS' + struct.pack('<3I', VERSION - 1, KEY, STREAMS) + body, []
    yield head + body, []
    yield head + body, [0, 2, 4, 6, 8, 10]
    yield head + record(2, 64 * 1024) + record(4, KEY), []
    for size in (0, KEY - 1, 64 * 1024 + 1, 0xFFFFFFFF):
        yield head + record(2, 100) + struct.pack('<I', size) + body, []
    for _ in range(12):
        yield (head + body)[:r.randrange(16, len(body))], []
    yield (head + record(2, 100) + record(4, 100))[:-1], []
    yield (head + record(2, 100) + record(4, 100))[:-101], []


FAULTS = (
    ('a record cut short is read', '    if (bytes.size() - at < size)\n      break;  // cut short\n    const', '    const'),
    ('the next record starts early', '    at += size;\n    ++records;', '    at += size - 1;\n    ++records;'),
    ('any size is a record\'s', '    if (size < sizeof(PipelineKey) || size > kMaxRecord)', '    if (size > kMaxRecord)'),
    ('listed ones again', 'if (g_list.listed.insert(job->hash).second) {', 'g_list.listed.insert(job->hash); {'),
)


def run(cxx, code, folder):
    src, exe = os.path.join(folder, 't.cpp'), os.path.join(folder, 't.exe')
    open(src, 'w', encoding='utf-8').write(MAIN.replace('@CODE@', code))
    r = subprocess.run([cxx, '-std=c++20', '-O1', '-fsanitize=undefined', '-fsanitize-trap=undefined', '-o', exe, src] + (['-static'] if os.name == 'nt' else []), capture_output=True, text=True)
    if r.returncode:
        sys.exit(r.stderr[:3000])
    name = os.path.join(folder, 'pipeline_list.bin')
    release = os.path.join(folder, 'pipeline_list_release.bin')
    for i, (data, listed) in enumerate(cases()):
        if os.path.exists(release):
            os.remove(release)
        if data is not None:
            open(release, 'wb').write(data)
        r = subprocess.run([exe, name, *map(str, listed)], capture_output=True, text=True, timeout=30)
        if r.returncode or r.stdout != expected(data, listed):
            return 'case %d: %r, not %r (exit %d)' % (i, r.stdout[:80], expected(data, listed)[:80], r.returncode)
    return None


def main():
    text = open(SOURCE, encoding='utf-8').read().replace('\r\n', '\n')
    code = part(text, 'bool ReadListFile(') + part(text, 'void AddReleaseList(')
    if part(text, 'std::vector<std::unique_ptr<Job>> LoadList() {').count('ReadListFile(path, bytes)') != 1:
        sys.exit('pipeline_release_list_test: the recorded list is not read by the same function')
    cxx = os.environ.get('CXX') or shutil.which('clang++') or shutil.which('g++') or r'C:\devkitPro\msys2\clang64\bin\clang++.exe'
    with tempfile.TemporaryDirectory() as folder:
        wrong = run(cxx, code, folder)
        if wrong:
            sys.exit('pipeline_release_list_test: ' + wrong)
        for what, old, new in FAULTS:
            if code.count(old) != 1:
                sys.exit('pipeline_release_list_test: %s: %d places' % (what, code.count(old)))
            wrong = run(cxx, code.replace(old, new), folder)
            print('planted (%s): %s' % (what, wrong or 'NOT SEEN'))
            if not wrong:
                sys.exit('pipeline_release_list_test: failed')
    print('pipeline_release_list_test: ok')


if __name__ == '__main__':
    main()
