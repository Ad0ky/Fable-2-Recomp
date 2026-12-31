#!/usr/bin/env python3
"""Port 2480: reads of the compiled shaders' cache that fail for a moment, or for good, at every read of a start. The renderer's own
functions (banjo_renut_deko3d.cpp: LoadCache, the index, the walk, the records), compiled here with stand-ins for the card.

    python tools/tests/dksh_card_read_test.py
"""
import os
import shutil
import subprocess
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
GPU = os.path.join(ROOT, 'app', 'src', 'renut_engine', 'gpu')


def read(name):
    with open(os.path.join(GPU, name), encoding='utf-8') as f:
        return f.read()


T = read('banjo_renut_deko3d.cpp')


def function(head):
    a = T.index(head)
    return T[a:T.index('\n}\n', a) + 3]


HEAD = r'''
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <string>
#include <unordered_map>
#include <vector>
#include <unistd.h>
static int renut_card_read_tries = 4, renut_dksh_in_memory_mb = 0;
static bool renut_dksh_record_check = true, banjo_deko3d_cache_index = true;
#define REXCVAR_GET(x) x
static int g_warned = 0, g_started_over = 0;
template <class... A> void Warn(const char *, A &&...) { ++g_warned; }
template <class... A> void Info(const char *text, A &&...) { g_started_over += std::strstr(text, "starting it over") != nullptr; }
#define REXLOG_WARN(...) Warn(__VA_ARGS__)
#define REXLOG_INFO(...) Info(__VA_ARGS__)
namespace fmt { template <class... A> std::string format(const char *, A &&...) { return {}; } }
struct ZSTD_DDict { std::vector<uint8_t> bytes; };
struct ZSTD_DCtx {};
static ZSTD_DDict *ZSTD_createDDict(const void *p, size_t n) { const auto *b = static_cast<const uint8_t *>(p); return new ZSTD_DDict{{b, b + n}}; }
static ZSTD_DCtx *ZSTD_createDCtx() { return new ZSTD_DCtx; }
namespace plume { static uint64_t Deko3DHeapRoomBytes() { return 0; } }
constexpr uint32_t kDkshMagic = 0x48534B44u, kZstdMagic = 0xFD2FB528u, kCacheMaxDict = 4u << 20;
constexpr char kCacheTag[16] = "uam110-sw8-bnx7";
struct DkshCache {
  FILE *file = nullptr; std::unordered_map<uint64_t, std::pair<long, uint32_t>> index; long end = 0, records_at = 24, image_wanted = 0;
  std::string path; bool read_only = false; ZSTD_DDict *dict = nullptr; ZSTD_DCtx *dctx = nullptr;
};
static DkshCache g_cache;
static void StartDkshCacheSync(DkshCache &) {}
static unsigned Deko3DUamFlags() { return 1471u; }
static unsigned Deko3DUamFlags2() { return 0; }
static std::string g_path;
static std::filesystem::path DekoFile(const std::string &) { return g_path; }

// The card: its calls are counted; those from g_fail_at on fail, g_fails of them. A bad place fails whatever read touches it.
static int g_big = 0, g_calls = 0, g_fail_at = 0, g_fails = 0, g_slept = 0;
static long g_bad_place = -1;
static bool Fails() { ++g_calls; return g_fails && g_calls >= g_fail_at && g_calls < g_fail_at + g_fails; }
static FILE *CardOpen(const char *path, const char *mode) { return mode[0] == 'r' && Fails() ? nullptr : std::fopen(path, mode); }
static int CardSeek(FILE *f, long at, int from) { return Fails() ? -1 : std::fseek(f, at, from); }
static size_t CardGet(void *out, size_t size, size_t count, FILE *f) {
  const long at = std::ftell(f);
  g_big += size * count > 1000000;
  const bool bad = g_bad_place >= at && g_bad_place < at + long(size * count);
  if (Fails() || bad) {  // a part of it, as a card does
    const size_t part = bad ? size_t(g_bad_place - at) : size * count / 2;
    return std::fread(out, 1, part, f) / size;
  }
  return std::fread(out, size, count, f);
}
'''
MAIN = r'''
static int failed = 0;
static void Check(bool ok, const char *what, long n = 0) { std::printf("%s %s (%ld)\n", ok ? "ok   " : "FAIL ", what, n); failed += !ok; }
static std::vector<uint8_t> Body(uint64_t key, uint32_t size) {
  std::vector<uint8_t> b(size);
  for (uint32_t i = 0; i < size; ++i) b[i] = uint8_t(key * 31 + i);
  std::memcpy(b.data(), &kDkshMagic, 4);
  return b;
}
constexpr uint64_t kRecords = 24;
constexpr uint32_t kSize = 200000;  // 4.8 MB: two pieces of the walk
static std::vector<uint8_t> Bytes(const std::string &path) {
  std::vector<uint8_t> b;
  if (FILE *f = std::fopen(path.c_str(), "rb")) {
    std::fseek(f, 0, SEEK_END), b.resize(size_t(std::ftell(f))), std::fseek(f, 0, SEEK_SET);
    if (std::fread(b.data(), 1, b.size(), f) != b.size()) b.clear();
    std::fclose(f);
  }
  return b;
}
static void Put(const std::string &path, const std::vector<uint8_t> &b) {
  FILE *f = std::fopen(path.c_str(), "wb");
  std::fwrite(b.data(), 1, b.size(), f), std::fclose(f);
}
static std::vector<uint8_t> Make(uint32_t version) {
  std::vector<uint8_t> b(24);
  std::memcpy(b.data(), "BDKC", 4), std::memcpy(b.data() + 4, &version, 4), std::memcpy(b.data() + 8, kCacheTag, 16);
  const auto add = [&](const void *p, size_t n) { const auto *q = static_cast<const uint8_t *>(p); b.insert(b.end(), q, q + n); };
  if (version == 2) { const uint32_t n = 100; const auto d = Body(77, n); add(&n, 4), add(d.data(), n); }
  for (uint64_t key = 1; key <= kRecords; ++key) { const auto d = Body(key, kSize); add(&key, 8), add(&kSize, 4), add(d.data(), kSize); }
  return b;
}
static void Start(int fail_at, int fails, long bad = -1) {
  if (g_cache.file) std::fclose(g_cache.file);
  delete g_cache.dict; delete g_cache.dctx;
  g_cache = {};
  g_big = g_calls = 0, g_fail_at = fail_at, g_fails = fails, g_bad_place = bad, g_warned = g_started_over = g_slept = 0;
  LoadCache();
  g_fails = 0, g_bad_place = -1;
  if (g_cache.file) std::fflush(g_cache.file);
}
static bool AllThere() {
  bool ok = g_cache.file && !g_cache.read_only && g_cache.index.size() == kRecords;
  for (uint64_t key : {uint64_t(1), uint64_t(11), kRecords}) {
    if (!ok) break;
    const auto it = g_cache.index.find(key);
    std::vector<uint8_t> d(it->second.second);
    bool other;
    ok = ReadRecord(g_cache.file, it->second.first, key, d, other) && d == Body(key, kSize);
  }
  return ok;
}
int main(int argc, char **v) {
  g_path = v[1];
  const std::string index = g_path + ".idx";
  for (uint32_t version : {1u, 2u}) {
    const auto good = Make(version);
    Put(g_path, good), std::remove(index.c_str());
    Start(0, 0);
    Check(AllThere() && Bytes(g_path) == good && !g_warned && !g_slept, "a card that reads: every record, and no wait", version);
    const auto listed = Bytes(index);
    Start(0, 0);
    Check(AllThere() && listed.size() > 100 && !g_big, "from its index: no piece of the cache is read", g_big);
    for (bool with_index : {true, false}) {
      const auto begin = [&] { Put(g_path, good); if (with_index) Put(index, listed); else std::remove(index.c_str()); };
      begin(), Start(0, 0);
      const int calls = g_calls;
      int all = 0, kept = 0, away = 0, back = 0;
      for (int at = 1; at <= calls; ++at) {
        begin(), Start(at, 1);
        all += AllThere() && Bytes(g_path) == good;
        begin(), Start(at, 3);
        all += AllThere() && Bytes(g_path) == good;
        begin(), Start(at, 1000000);
        kept += Bytes(g_path) == good && !g_started_over && (!g_cache.file || g_cache.read_only || g_cache.end == long(good.size()));
        away += !g_cache.file || g_cache.read_only;
        Start(0, 0);
        back += AllThere() && Bytes(g_path) == good;
      }
      Check(all == 2 * calls, with_index ? "one read or three in a row fail, each in its turn: every record (index)" : "the same, no index", all);
      Check(kept == calls && away > 0, "the card gone from any read on: the file is left as it was", kept);
      Check(back == calls, "and the next start has every record", back);
    }
    // A place on the card that is bad for good: inside a record, then a record's head.
    const long first = version == 2 ? 24 + 4 + 100 : 24, step = 12 + long(kSize), place = first + 22 * step + 5000, head = first + 22 * step + 2;
    Put(g_path, good), std::remove(index.c_str());
    Start(0, 0, place);
    Check(g_cache.index.size() == kRecords && !g_cache.read_only && Bytes(g_path) == good && g_slept == 300, "a bad place inside a record: all records are listed", g_slept);
    Put(g_path, good), std::remove(index.c_str());
    Start(0, 0, head);
    Check(g_cache.index.size() == 22 && g_cache.read_only && Bytes(g_path) == good, "a bad head: those before it, nothing cut, nothing added", g_slept);
    // What is to go still goes.
    auto cut = good;
    cut.resize(good.size() - 100);
    Put(g_path, cut), std::remove(index.c_str());
    Start(0, 0);
    Check(g_cache.index.size() == kRecords - 1 && !g_cache.read_only && Bytes(g_path).size() == good.size() - size_t(step), "a last record that is not whole is cut", g_slept);
    auto other = good;
    other[22] = '6';
    Put(g_path, other), std::remove(index.c_str());
    Start(0, 0);
    Check(g_started_over == 1 && g_cache.file && Bytes(g_path).size() == 24 && !g_slept, "another compiler's cache is started over", g_slept);
    Put(g_path, std::vector<uint8_t>(good.begin(), good.begin() + 10)), std::remove(index.c_str());
    Start(0, 0);
    Check(g_cache.file && Bytes(g_path).size() == 24 && !g_slept, "ten bytes of a cache: started over, with no wait", g_slept);
  }
  std::remove(g_path.c_str());
  Start(0, 0);
  Check(g_cache.file && Bytes(g_path).size() == 24 && !g_slept, "no cache: made", g_slept);
  std::fclose(g_cache.file), g_cache.file = nullptr;
  std::printf("%s\n", failed ? "FAILED" : "all ok");
  return failed != 0;
}
'''
OFF = r'''
int main(int, char **v) {
  g_path = v[1];
  const auto good = Make(1);
  Put(g_path, good);
  Start(0, 0);
  std::printf("%d", AllThere());
  Put(g_path, good);
  Start(2, 1);  // the head's
  std::printf("%d%d", g_started_over, int(Bytes(g_path).size() == 24 && !g_slept));
}
'''


def main():
    ok = True
    for what, good in (
            ('the package is read through it', T.count('CardRead(f, ') >= 5 and 'CardRead(f.file, ' in T),
            ('an index made again with records missing is not written',
             'WalkCacheRecords(c, c.records_at, c.end, &unread);\n            if (REXCVAR_GET(banjo_deko3d_cache_index) && !unread)' in T)):
        print('ok   ' if good else 'FAIL ', what)
        ok = ok and good
    header = read('card_read.h')
    code = ''.join((
        header[header.index('namespace renut::gpu {'):], function('int CardReadTries() {'), function('bool CardRead(FILE *f'),
        'constexpr size_t kRecordHead = 12;\n', function('bool RecordCheckOn() {'), function('bool RecordHeadIs('), function('bool ReadRecord('),
        function('bool RecordMagicOk('), T[T.index('struct CacheIndexHead {'):T.index('// One record head (key, size')],
        function('bool ReadCacheHead('), function('long ReadCacheIndex('), function('long WalkCacheRecords('),
        function('void WriteCacheIndex('), function('[[gnu::cold]] void LoadCache() {')))
    for a, b in (('std::fopen(', 'CardOpen('), ('std::fseek(', 'CardSeek('), ('std::fread(', 'CardGet('),
                 ('std::this_thread::sleep_for(', 'g_slept += int(')):
        code = code.replace(a, b)
    code = code.replace('g_slept += int(std::chrono::milliseconds(50 * attempt));', 'g_slept += 50 * attempt;')
    code = code.replace('g_slept += int(std::chrono::milliseconds(wait_ms * attempt));', 'g_slept += wait_ms * attempt;')
    cxx = next((c for c in ('clang++', 'g++') if shutil.which(c)), None)
    if not cxx:
        sys.exit('dksh_card_read_test: no compiler')
    with tempfile.TemporaryDirectory() as d:
        def run(main_text, name, head=HEAD):
            cpp, exe = os.path.join(d, name + '.cpp'), os.path.join(d, name + '.exe')
            with open(cpp, 'w', encoding='utf-8') as f:
                f.write(head + code + main_text)
            subprocess.run([cxx, '-std=c++20', '-O1', '-static', cpp, '-o', exe], check=True)
            return subprocess.run([exe, os.path.join(d, 'cache.bin')], capture_output=True, text=True)
        r = run(MAIN, 't')
        print(r.stdout, end='')
        ok = ok and r.returncode == 0
        r = run(MAIN[:MAIN.index('int main(')] + OFF, 'off', HEAD.replace('renut_card_read_tries = 4', 'renut_card_read_tries = 1'))
        good = r.stdout == '111'
        print('ok   ' if good else 'FAIL ', 'renut_card_read_tries 1: as before, a head that does not read starts the cache over', r.stdout)
        ok = ok and good
    sys.exit(0 if ok else 1)


if __name__ == '__main__':
    main()
