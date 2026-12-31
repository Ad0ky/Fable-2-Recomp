#!/usr/bin/env python3
"""Port 2196: an index left by an older cache of the same shaders (first and last record alike, two between them of other sizes) passes
the start's check; the record's own head finds it out and the index is made again. The renderer's own functions, compiled here.

    python tools/tests/dksh_record_check_test.py
"""
import os
import re
import shutil
import subprocess
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
SRC = os.path.join(ROOT, 'app', 'src', 'renut_engine', 'gpu', 'banjo_renut_deko3d.cpp')


def piece(text, start, end):
    a = text.index(start)
    return text[a:text.index(end, a) + len(end)]


HEAD = r'''
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <unordered_map>
#include <vector>
static bool g_check = true;
#define REXCVAR_GET(x) g_check
constexpr uint32_t kDkshMagic = 0x48534B44u, kZstdMagic = 0xFD2FB528u;
constexpr char kCacheTag[16] = "uam110-sw8-bnx7";
// Port 2480's reads that are tried again have their own test (dksh_card_read_test.py).
static bool CardRead(FILE *f, long at, void *out, size_t size, int = 0) { return std::fseek(f, at, SEEK_SET) == 0 && std::fread(out, 1, size, f) == size; }
struct DkshCache { FILE *file = nullptr; std::unordered_map<uint64_t, std::pair<long, uint32_t>> index; long end = 0; long records_at = 24; std::string path; };
'''
MAIN = r'''
static int failed = 0;
static void Check(const char *what, bool ok) { std::printf("%s %s\n", ok ? "ok   " : "FAIL ", what); failed += !ok; }
static std::vector<uint8_t> Body(uint64_t key, uint32_t size) {
  std::vector<uint8_t> b(size);
  for (uint32_t i = 0; i < size; ++i) b[i] = uint8_t(key * 31 + i);
  std::memcpy(b.data(), &kDkshMagic, 4);
  return b;
}
static void Make(const char *path, const std::vector<std::pair<uint64_t, uint32_t>> &records) {
  FILE *f = std::fopen(path, "wb");
  char head[24] = {'B', 'D', 'K', 'C', 1, 0, 0, 0};
  std::memcpy(head + 8, kCacheTag, 16);
  std::fwrite(head, 1, 24, f);
  for (auto [key, size] : records) {
    const auto b = Body(key, size);
    std::fwrite(&key, 8, 1, f), std::fwrite(&size, 4, 1, f), std::fwrite(b.data(), 1, size, f);
  }
  std::fclose(f);
}
static long Open(DkshCache &c, const char *path) {
  c.path = path, c.file = std::fopen(path, "r+b"), c.index.clear();
  std::fseek(c.file, 0, SEEK_END);
  return std::ftell(c.file);
}
int main(int, char **v) {
  DkshCache c;
  Make(v[1], {{1, 256}, {2, 512}, {3, 256}, {4, 256}});
  long length = Open(c, v[1]);
  c.end = WalkCacheRecords(c, 24, length);
  WriteCacheIndex(c);
  std::fclose(c.file);
  Make(v[1], {{1, 256}, {2, 256}, {3, 512}, {4, 256}});  // the same shaders by another compiler, NAME.idx left as it was
  length = Open(c, v[1]);
  c.end = ReadCacheIndex(c, length);
  Check("the start's check takes the old index (what this port is for)", c.end == length && c.index.size() == 4);
  bool other = false;
  std::vector<uint8_t> d(c.index[3].second);
  Check("the moved record is refused, as another's", !ReadRecord(c.file, c.index[3].first, 3, d, other) && other);
  d.assign(c.index[1].second, 0);
  Check("one that did not move is taken, its own bytes", ReadRecord(c.file, c.index[1].first, 1, d, other) && !other && d == Body(1, 256));
  c.index.clear();
  WalkCacheRecords(c, c.records_at, c.end);
  bool all = c.index.size() == 4;
  for (uint64_t k = 1; k <= 4; ++k) {
    d.assign(c.index[k].second, 0);
    all &= ReadRecord(c.file, c.index[k].first, k, d, other) && d == Body(k, c.index[k].second);
  }
  Check("made again from the cache, every record is found", all);
  d.assign(256, 0);
  Check("a read past the end is not another's record", !ReadRecord(c.file, length + 400, 9, d, other) && !other && d.size() == 256);
  std::fclose(c.file);
  std::printf("%s\n", failed ? "FAILED" : "all ok");
  return failed != 0;
}
'''


def main():
    with open(SRC, encoding='utf-8') as f:
        t = f.read()
    code = HEAD + piece(t, 'constexpr size_t kRecordHead = 12;', '\n}\n\nbool RecordMagicOk').rsplit('\n\nbool RecordMagicOk', 1)[0]
    code += '\n' + piece(t, 'bool RecordMagicOk(uint32_t magic, uint32_t size) {', '\n}\n')
    code += piece(t, 'struct CacheIndexHead {', 'c.path + ".idx", tmp = path + ".new";')
    a = t.index('void WriteCacheIndex(const DkshCache &c) {')
    code = code[:code.index('void WriteCacheIndex(const DkshCache &c) {')] + t[a:t.index('\n}\n', a) + 3] + MAIN
    lookup = t[t.index('if (DkshUnlockedReadsOn()) {  // port 473'):]
    lookup = lookup[:lookup.index('if (magic == kZstdMagic) {')]
    ok = True
    for what, good in (
            ('the read without the lock asks for the key', 'ReadDkshUnlocked(c.path, offset, key, dksh' in lookup),
            ('the read under the lock makes the index again, once', re.search(
                r'if \(other && !c\.index_made_again\).*?index_made_again = true;.*?index\.clear\(\);[^;]*;[^;]*?WalkCacheRecords\(c, c\.records_at, c\.end, &unread\);',
                lookup, re.S) is not None),
            ('the image in memory is asked too', 'RecordHeadIs(image->data() + at - kRecordHead, key, uint32_t(size))' in t)):
        print('ok   ' if good else 'FAIL ', what)
        ok = ok and good
    cxx = next((c for c in ('clang++', 'g++') if shutil.which(c)), None)
    if not cxx:
        sys.exit('dksh_record_check_test: no compiler')
    with tempfile.TemporaryDirectory() as d:
        cpp, exe = os.path.join(d, 't.cpp'), os.path.join(d, 't.exe')
        with open(cpp, 'w', encoding='utf-8') as f:
            f.write(code)
        subprocess.run([cxx, '-std=c++20', '-O1', '-static', cpp, '-o', exe], check=True)
        r = subprocess.run([exe, os.path.join(d, 'cache.bin')], capture_output=True, text=True)
        print(r.stdout, end='')
        ok = ok and r.returncode == 0
    sys.exit(0 if ok else 1)


if __name__ == '__main__':
    main()
