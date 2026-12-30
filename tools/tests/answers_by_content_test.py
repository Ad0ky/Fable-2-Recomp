#!/usr/bin/env python3
"""banjo-nx (2026-12-30, banjo_renut_answers_by_content, A/B 5001): a draw's pipeline found by the number of what its spec answers are.

render/content_numbers.h as it is, and FastDrawLocked's same_inputs, FetchSpecDiffers and SpecAnswersNumber cut out of render/draw.cpp. Checked:
equal bytes have one number and others another, also with a hash that says little and with a table that is full; for random keeps and entries the
look-up says what the compare of all words says, with the key on, off, turned in the run, with the stamps off, and for draws without a pixel
shader; and it reads the words of no numbered entry. Forms broken on purpose must be noticed.

Run: python tools/tests/answers_by_content_test.py
"""
import os
import pathlib
import shutil
import subprocess
import sys
import tempfile

ROOT = pathlib.Path(__file__).resolve().parents[2]
RENDER = ROOT / 'app/src/renut_engine/gpu/render'
TEST = r'''
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <random>
#include <type_traits>
#include <vector>
#include "content_numbers.h"
using u32 = uint32_t;
bool g_key = true;
#define REXCVAR_GET(name) g_key
namespace rex { template <typename F> bool LatchedFlag(std::atomic<int8_t> &, F ask) { return ask(); } }
u32 g_hash_bits = 64;
namespace banjo::renut_gpu {
int g_ab_off_plain = 0;
uint64_t ContentHash64(const void *p, size_t n) {
  uint64_t h = 14695981039346656037ull;
  for (size_t i = 0; i < n; ++i) h = (h ^ static_cast<const uint8_t *>(p)[i]) * 1099511628211ull;
  return g_hash_bits == 64 ? h ^ h >> 29 : h % 5;
}
}
using renut::gpu::ContentNumbers;
u32 g_words_read = 0;
template <size_t N> bool SameBytes(const void *a, const void *b) { ++g_words_read; return std::memcmp(a, b, N) == 0; }
struct ShaderCacheEntry { int x; };
struct PipelineKey {
  const ShaderCacheEntry *pixel_shader; u32 fetch_pad, reserved, sasrt_words[36], tess_kind, fetch_types[4], bound_fetch_words[16], fetch_types_hi[12];
};
@STRUCTS@
struct SpecKeep { uint64_t answers_gen = 0; u32 plain = 0, clip = 0; FetchSpec fetch{}; SasrtSpecWords words{}; const ShaderCacheEntry *ps_entry = nullptr; };
uint64_t g_spec_answers_seq = 0;
@NUMBER@
struct FastPipeline {
  const void *pipeline = nullptr; uint64_t rs_epoch = 0, layout_hash = 0; const ShaderCacheEntry *vs = nullptr, *ps = nullptr; u32 misc = 0;
  const void *spec_keep = nullptr; uint64_t spec_gen = 0; PipelineKey key{};
};
struct Record { const ShaderCacheEntry *entry; };
struct Declaration { uint64_t layout_hash; };
struct Fast { uint64_t rs_epoch; };
int g_bad = 0;
void Want(bool ok, const char *what) { if (!ok && g_bad++ < 10) std::printf("WRONG %s\n", what); }
int main() {
  std::mt19937 rng(5001);
  const auto below = [&](u32 n) { return u32(rng() % n); };
  for (g_hash_bits = 64; g_hash_bits; g_hash_bits = g_hash_bits == 64 ? 3 : 0) {  // the numbers
    ContentNumbers<12, 256> numbers;
    std::vector<std::array<u32, 3>> of(1);
    for (u32 i = 0; i < 20000; ++i) {
      const std::array<u32, 3> c{below(9), below(9), below(9)};
      const u32 no = numbers.Of(&c, banjo::renut_gpu::ContentHash64(&c, 12));
      u32 want = 0;
      for (u32 k = 1; k < of.size(); ++k) if (of[k] == c) want = k;
      if (!want && of.size() <= 256) want = u32(of.size()), of.push_back(c);
      Want(no == want, "a content's number");
    }
    Want(numbers.Count() == 256, "a table that is full takes more, or less");
  }
  g_hash_bits = 64;
  const ShaderCacheEntry shaders[3] = {};
  std::vector<SpecKeep> keeps(60);
  std::vector<FastPipeline> entries(200);
  const auto make = [&](SpecKeep &k) {
    k.ps_entry = below(4) ? &shaders[1 + below(2)] : nullptr;
    std::memset(&k.fetch, 0, sizeof(k.fetch)), k.words = {};
    k.plain = below(2), k.clip = below(2) * 8;
    switch (below(8)) {  // (mostly one of a few contents)
    case 0: k.fetch.kind = 1; break;
    case 1: k.fetch.types[3] = 1; break;
    case 2: k.fetch.bound[15] = 1; break;
    case 3: k.fetch.types_hi[11] = 1; break;
    case 4: k.words.w[35] = 1; break;
    case 5: if (!below(20)) k.words.w[below(36)] = 2 + below(400); break;
    }
    SpecAnswersNumber(k, k.ps_entry);
  };
  for (SpecKeep &k : keeps) make(k);
  u32 looks = 0, same_ones = 0, unread = 0;
  for (u32 n = 0; n < 3000000; ++n) {
    const u32 what = below(3000);
    if (what == 0) g_key = !g_key;
    if (what == 1) banjo::renut_gpu::g_ab_off_plain = below(2) ? 5001 : 0;
    SpecKeep &sk = keeps[below(u32(keeps.size()))];
    if (what < 60) make(sk);
    const u32 word = n / 500000;  // (the stamps off for a time: its entries stay)
    const bool verify = false;
    constexpr int kFwSpecStamp = 0;
    const auto Fw = [&](u32, int) { return word != 3; };
    const u32 fw = 0;
    const ShaderCacheEntry *const ps_entry = sk.ps_entry;
    const Record vs_record{&shaders[0]}, *const vs = &vs_record;
    const Declaration d{below(2)}, *const declaration = &d;
    const Fast f{below(2)};
    const u32 misc = below(2) | u32(banjo::renut_gpu::g_ab_off_plain) << 16;
    const FetchSpec &fetch_spec = sk.fetch;
    const SasrtSpecWords &spec_words = sk.words;
    const u32 answers_no = AnswersNo(sk.answers_gen);
    @SAME@
    FastPipeline &e = entries[(u32(f.rs_epoch) | u32(d.layout_hash) << 1 | (misc & 1) << 2 | (ps_entry ? 8u : 0u) | below(4) << 4) % entries.size()];
    PipelineKey key{};
    key.pixel_shader = ps_entry, key.fetch_pad = ps_entry ? sk.plain : 0, key.reserved = sk.clip;
    std::memcpy(key.sasrt_words, sk.words.w, 144);
    key.tess_kind = sk.fetch.kind;
    std::memcpy(key.fetch_types, sk.fetch.types, 16), std::memcpy(key.bound_fetch_words, sk.fetch.bound, 64), std::memcpy(key.fetch_types_hi, sk.fetch.types_hi, 48);
    const bool truth = e.pipeline && e.rs_epoch == f.rs_epoch && e.vs == vs->entry && e.ps == ps_entry && e.layout_hash == d.layout_hash && e.misc == misc &&
                       std::memcmp(&e.key, &key, sizeof(key)) == 0;
    g_words_read = 0;
    const bool same = same_inputs(e);
    ++looks, same_ones += same, unread += !g_words_read;
    Want(same == truth, "the look-up says another thing than the compare of all words");
    Want(!(g_words_read && entry_answers && AnswersNo(e.spec_gen)), "the words of a numbered entry are read");
    if (same) {
      @STAMP@
    } else {  // (FastPipelineMake)
      e = {&shaders, f.rs_epoch, d.layout_hash, vs->entry, ps_entry, misc, spec_stamps ? &sk : nullptr, spec_stamps ? sk.answers_gen : 0, key};
    }
  }
  std::printf("%u looks, %u the same, %u without a word of the key; %u contents\n", looks, same_ones, unread, g_spec_contents.Count());
  Want(same_ones > 10000 && unread > looks / 3, "(the test shows nothing)");
  return g_bad != 0;
}
'''


def cut(text, start, end):
    assert text.count(start) == 1, (text.count(start), start)
    a = text.index(start)
    return text[a:text.index(end, a) + len(end)]


def main():
    cxx = os.environ.get('CXX') or shutil.which('clang++') or \
        next((p for p in ('C:/devkitPro/msys2/clang64/bin/clang++.exe',) if os.path.exists(p)), None) or shutil.which('g++')
    if not cxx:
        print('no host C++ compiler: skipped')
        return 0
    os.environ['PATH'] = os.path.dirname(cxx) + os.pathsep + os.environ['PATH']
    text = (RENDER / 'draw.cpp').read_text(encoding='utf-8').replace('\r\n', '\n')
    header = (RENDER / 'content_numbers.h').read_text(encoding='utf-8').replace('\r\n', '\n')
    make = cut(text, '[[gnu::noinline]] void FastPipelineMake(', '\n}\n')
    assert 'c.spec_gen = a.sk.answers_gen;' in make and 'c.spec_gen = 0;' in make
    same = cut(text, '    const bool spec_stamps = Fw(fw, kFwSpecStamp);', '\n    };\n')
    stamp = cut(text, '    if (spec_stamps && same && ', '\n    }\n').replace('c.', 'e.')
    structs = cut(text, 'struct FetchSpec {', '\n};\n') + cut(text, 'struct SasrtSpecWords {', '\n};\n') + \
        cut(text, '[[gnu::always_inline]] inline bool FetchSpecDiffers(', '\n}\n')
    number = cut(text, '[[gnu::always_inline]] inline constexpr u32 AnswersNo(', 'ContentNumbers<sizeof(SpecContent)> g_spec_contents;\n') + \
        'u32 g_spec_numbered = 0, g_spec_unnumbered = 0;\n' + \
        cut(text, '[[gnu::noinline]] void SpecAnswersNumber(', '\n}\n')
    whole = TEST.replace('@STRUCTS@', structs).replace('@NUMBER@', number).replace('@SAME@', same).replace('@STAMP@', stamp).replace(
        '#include <atomic>', '#include <array>\n#include <atomic>')
    broken = [('as it is', None, '', ''), ('a content taken for its hash', 'h', 'if (std::memcmp(At(no - 1), bytes, kBytes) == 0)', 'if (true)'),
              ('the clip bit left out', 't', 'sk.clip, sk.words}', '0u, sk.words}'),
              ('the plain fetches of a draw without a pixel shader', 't', 'ps_entry ? sk.plain : 0u, sk.clip, sk.words}', 'sk.plain, sk.clip, sk.words}'),
              ('an entry without a number taken for one', 't', 'if (entry_answers && AnswersNo(e.spec_gen)) [[likely]]', 'if (entry_answers) [[likely]]')]
    bad = 0
    with tempfile.TemporaryDirectory() as d:
        for i, (name, where, was, now) in enumerate(broken):
            h, t = header, whole
            if where:
                assert (h if where == 'h' else t).count(was) == 1, name
                h, t = (h.replace(was, now), t) if where == 'h' else (h, t.replace(was, now))
            p = pathlib.Path(d) / str(i)
            p.mkdir()
            (p / 'content_numbers.h').write_text(h, encoding='utf-8')
            (p / 'test.cpp').write_text(t, encoding='utf-8')
            exe = p / 'test.exe'
            subprocess.run([cxx, '-std=c++20', '-O2', '-w', str(p / 'test.cpp'), '-o', str(exe)], check=True)
            r = subprocess.run([str(exe)], capture_output=True, text=True)
            if where:
                print('%s: %s' % (name, 'noticed' if r.returncode else 'NOT NOTICED'))
                bad |= r.returncode == 0
            else:
                print(r.stdout.strip())
                bad |= r.returncode != 0
    print('FAILED' if bad else 'ok')
    return int(bad)


if __name__ == '__main__':
    sys.exit(main())
