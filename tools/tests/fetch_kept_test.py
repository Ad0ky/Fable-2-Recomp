#!/usr/bin/env python3
"""banjo-nx (2026-12-29): banjo_renut_fetch_kept, the kept fetch copies found directly.

draw.cpp's own FetchPoolQuick is compiled for this PC with stand-ins for what it calls, beside the text with which UploadVertexFetchData gathers a
draw's ranges, and both are given the same draws while a "game" writes memory, kicks and has exports pending. Whenever the short way answers:
its ranges are those the long way gathers, its slots point at the guest's bytes of now, no export writes into a range, and every copy is in the
chunk it names. When it does not answer it has changed nothing.

    python tools/tests/fetch_kept_test.py
"""
import os
import re
import shutil
import subprocess
import sys
import tempfile

BASE = os.path.abspath(os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..'))
REN = os.path.join(BASE, 'app', 'src', 'renut_engine', 'gpu', 'render')
src = open(os.path.join(REN, 'draw.cpp'), encoding='utf-8').read().replace('\r\n', '\n')


def cut(start, end):
    i = src.index(start)
    return src[i:src.index(end, i) + len(end)]


struct = cut('struct alignas(64) FetchPoolEntry {', '\n};\n')
quick = cut('constexpr u32 kFetchKeptMost = 4;', '  return FetchPoolLook(device, mask, sc, asked);\n}\n')
# Port 2201: the bytes held say whether any entry has a copy: one place gives an entry its copy, one takes it away, and both count.
made = cut('  e.copy = copy;\n', '  return &e;\n}\n')
drop = cut('void DropFetchCopy(FetchPoolEntry &e) {', '\n}\n')
assert src.count('g_fetch_pool_held_bytes += ') == 1 and '  g_fetch_pool_held_bytes += copy.size;\n' in made, 'a copy made and not counted'
assert src.count('g_fetch_pool_held_bytes -= ') == 1 and '  g_fetch_pool_held_bytes -= e.copy.size;\n' in drop, 'a copy dropped and not counted'
for loop in re.findall(r'for \(FetchPoolEntry &e : g_fetch_pool\) \{.*?e = \{\};', src, re.S):
    assert 'DropFetchCopy(e);' in loop, 'an entry emptied and its copy not dropped'
upload = cut('UploadAllocation UploadVertexFetchData(const GuestDevice &device, const DrawCall &call, u32 mask,\n                                       SharedConstants &sc) {\n', '\n  }\n\n  // banjo-nx (2026-10-20, banjo_deko3d_skin_once)')
words = cut('      const u32 w0 = device.VertexFetchWord(index, 0);\n      const u32 w1 = device.VertexFetchWord(index, 1);\n', '      c.endian = w1 & 3;\n')
size = '    if (!c.src)\n      c.size = 0;\n    c.size = std::min(c.size, kMaxFetchCopyBytes);\n'
lead = cut('    if (fetch_lead && c.size &&', '        c.lead = kFetchLeadBytes;\n      }\n    }\n')
for part in (words, size, lead):
    assert part in upload, 'the gathering has changed: look at fetch_kept.h too'

CODE = r'''
#include <algorithm>
#include <bit>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <random>
#include <vector>
#include "renut_engine/gpu/render/fetch_kept.h"
#include "renut_engine/gpu/render/pending_export_rule.h"
using u8 = uint8_t; using u32 = uint32_t;
namespace pending_export = renut::gpu::pending_export; namespace fetch_kept = renut::gpu::fetch_kept;
namespace plume { struct RenderBuffer { int id; }; }
struct PoolSpan { plume::RenderBuffer *buffer = nullptr; u8 *cpu = nullptr; u32 chunk = 0; uint64_t offset = 0; u32 size = 0;
  explicit operator bool() const { return buffer != nullptr; } };
''' + struct + r'''
struct FetchRecordCopy { u32 index = 0; const u8 *src = nullptr; u32 size = 0, endian = 0; };
struct FetchRecord { u32 count = 0; bool unusable = false; FetchRecordCopy copies[32]; } g_fetch_record;
struct SharedConstants { u32 vertex_fetch_slots[96]; uint64_t vertex_fetch_data; u32 vertex_fetch_bytes; };
struct GuestDevice { u32 w[96][2]; u32 VertexFetchWord(u32 i, u32 k) const { return w[i][k]; } };
struct FetchKeptCount { uint64_t draws = 0, none = 0, written = 0, near_export = 0, other = 0, verified = 0, differ = 0; } g_fetch_kept_quick;
constexpr u32 kMaxFetchCopyBytes = 32u << 20, kFetchCacheMaxBytes = 512u << 10, kExportAnswerCopy = 32;
constexpr u32 kMemory = 24u << 20;
bool lead_on = true, guard_on = true;
#define REXCVAR_GET(k) k##_
#define renut_fetch_lead_bytes_ lead_on
#define renut_fetch_lead_guard_ guard_on
std::vector<u8> memory(kMemory + 4096);
std::vector<uint64_t> page_written(kMemory / 4096 + 2);  // the interval of a page's last write
std::vector<u8> readable(kMemory / 4096 + 2, 1);
uint64_t g_flush_serial = 100, g_stream_cache_frame = 7, g_fetch_pool_draws = 0, g_fetch_pool_bytes_used = 0, g_export_summary = 0;
bool g_fetch_from_pool = false; uint64_t g_fetch_pool_held_bytes = 0;
template <class T> T *GuestPhysicalPtr(u32 a) { return reinterpret_cast<T *>(memory.data() + a); }
bool GuestBytesReadable(const u8 *p, size_t n, bool) { const size_t a = p - memory.data(); return readable[a >> 12] && readable[(a + n - 1) >> 12]; }
struct Export { u32 base, size; };
std::vector<Export> exports;
uint64_t ExportPieces(u32 a, u32 n) { return pending_export::PiecesOf(a, n); }
bool ExportsNear(uint64_t pieces) { return (g_export_summary & pieces) != 0; }
u32 PendingExportSlotsMemo(u32, u32 a, u32 n) { for (auto &e : exports) if (a < e.base + e.size && e.base < a + n) return 1; return 0; }
FetchPoolEntry g_fetch_pool[256];
FetchPoolEntry &FetchPoolFor(const u8 *src, u32 size) {
  const uint64_t key = uint64_t(src - memory.data()) ^ (uint64_t(size) << 40);
  return g_fetch_pool[(key * 0x9E3779B97F4A7C15ull) >> 56];
}
bool CardsProve(const u8 *p, size_t n, uint64_t proven, uint64_t) {
  for (size_t k = (p - memory.data()) >> 12; k <= (p - memory.data() + n - 1) >> 12; ++k) if (page_written[k] >= proven) return false;
  return true;
}
''' + quick + r'''
struct Copy { const u8 *src = nullptr; u32 size = 0, endian = 0, lead = 0, skip = 0; };  // fable2-nx: skip (fable2_fetch_range_vs's range copy)
struct Call { bool up_vertices = false; };
Copy Gather(const GuestDevice &device, u32 index) {
  Copy c; const bool fetch_lead = lead_on; const bool cp_fetch = false; const Call call; const u32 up_fetch_index = 95;
  struct Exported { bool exported = false; };
''' + words + size + lead.replace('c.exported', 'Exported{}.exported').replace('REXCVAR_GET(renut_fetch_lead_guard)', 'guard_on').replace('static const bool lead_guard', 'const bool lead_guard') + r'''
  return c;
}
int main() {
  std::mt19937 g(5); auto r = [&](u32 n) { return u32(g() % n); };
  int bad = 0; const auto check = [&](bool ok, const char *what) { if (!ok && bad++ < 10) printf("WRONG %s\n", what); };
  for (auto &b : memory) b = u8(g());
  // The ranges alone, with every setting: any words, the first pages of memory, page starts.
  for (int k = 0; k < 400000; ++k) {
    lead_on = r(8) != 0; guard_on = r(4) != 0; readable[r(u32(readable.size()))] = r(3) != 0;
    GuestDevice d{}; const u32 at = r(3) ? r(kMemory - 0x100000) : r(3) ? r(64) << 12 | r(600) : r(1024);
    d.w[70][0] = at & (r(9) ? ~0u : 3u); d.w[70][1] = (r(20) ? r(0x90000) : g()) & (r(9) ? ~0u : 3u);
    const Copy c = Gather(d, 70); const u8 *const src = GuestPhysicalPtr<const u8>(d.w[70][0] & ~3u);
    const auto q = fetch_kept::RangeOf(d.w[70][0], d.w[70][1], lead_on, guard_on, kMaxFetchCopyBytes, [&] { return GuestBytesReadable(src - 256, 256, true); });
    if (!c.size) check(!q.guest || !q.size, "an empty range");
    else check(q.size == c.size && q.lead == c.lead && src - q.lead == c.src, "a range");
  }
  lead_on = guard_on = true; std::fill(readable.begin(), readable.end(), 1);
  // Draws.
  static plume::RenderBuffer chunks[3]; std::vector<u8> pool[3]; for (auto &p : pool) p.resize(8u << 20); uint64_t top[3] = {64, 64, 64};
  struct Buffer { u32 at, size; }; std::vector<Buffer> buffers;
  for (int i = 0; i < 90; ++i) buffers.push_back({(4096 + r(kMemory - 0x40000)) & ~3u, (16 + r(i % 30 ? 0x3000 : 0x90000)) & ~3u});
  uint64_t answered = 0, exported = 0, empty = 0;
  for (int k = 0; k < 400000; ++k) {
    if (!r(60)) { ++g_flush_serial; if (!r(8)) ++g_stream_cache_frame; }
    if (!r(200)) { const Buffer &b = buffers[r(90)]; const u32 a = b.at + r(b.size); memory[a] ^= u8(1 + r(255)); page_written[a >> 12] = g_flush_serial; }
    if (!r(300)) { exports.clear(); g_export_summary = 0; for (u32 n = r(3); n; --n) { exports.push_back({r(kMemory - 0x9000), 4 + r(0x8000)}); g_export_summary |= ExportPieces(exports.back().base, exports.back().size); } }
    GuestDevice d{}; u32 mask = 0; const u32 n = 1 + (r(4) ? r(3) : r(6));
    for (u32 i = 0; i < n; ++i) { const u32 bit = r(32); const Buffer &b = buffers[r(90)]; mask |= 1u << bit; d.w[64 + bit][0] = b.at | r(4); d.w[64 + bit][1] = b.size | r(4) | r(64) << 26; }
    SharedConstants sc; std::memset(&sc, 0xAB, sizeof(sc)); const SharedConstants before = sc; const FetchRecord record = g_fetch_record;
    g_fetch_from_pool = false;
    if (!r(4000)) for (auto &e : g_fetch_pool) e = {};  // (everything dropped)
    g_fetch_pool_held_bytes = 0; for (auto &e : g_fetch_pool) if (e.copy) g_fetch_pool_held_bytes += e.copy.size;
    if (!g_fetch_pool_held_bytes) { ++empty; check(!FetchPoolLook(d, mask, sc, false), "an empty cache's look answers"); }
    const plume::RenderBuffer *chunk = FetchPoolQuick(d, mask, sc, false);
    if (!chunk) {
      check(std::memcmp(&sc, &before, sizeof(sc)) == 0 && std::memcmp(&record, &g_fetch_record, sizeof(record)) == 0 && !g_fetch_from_pool, "changed something and did not answer");
      // The long way: each buffer's copy made (now and then in another chunk), as FetchPoolCopy does.
      const u32 where = r(5) ? 0 : r(3);
      for (u32 bits = mask; bits; bits &= bits - 1) {
        const Copy c = Gather(d, 64 + std::countr_zero(bits)); FetchPoolEntry &e = FetchPoolFor(c.src, c.size);
        if (c.size > kFetchCacheMaxBytes || (e.src == c.src && e.size == c.size && e.copy && std::memcmp(e.copy.cpu, c.src, c.size) == 0 && (e.proven_flush = g_flush_serial, true))) continue;
        if (top[where] + c.size > pool[where].size()) top[where] = 64;  // (over old copies: drop those that lay there)
        for (auto &o : g_fetch_pool) if (o.copy && o.copy.chunk == where && o.copy.offset < top[where] + c.size && top[where] < o.copy.offset + o.size) o = {};
        e = {}; e.src = c.src; e.size = c.size; e.copy = {&chunks[where], pool[where].data() + top[where], where, top[where], c.size};
        e.base = 0x1000000ull * (where + 1); e.chunk_bytes = pool[where].size(); e.proven_flush = g_flush_serial;
        std::memcpy(e.copy.cpu, c.src, c.size); top[where] += (c.size + 63) & ~63u;
      }
      continue;
    }
    ++answered; const u32 c0 = u32(chunk - chunks); u32 i = 0;
    check(sc.vertex_fetch_data == 0x1000000ull * (c0 + 1) && sc.vertex_fetch_bytes == pool[c0].size() && g_fetch_from_pool && !g_fetch_record.unusable, "the chunk");
    for (u32 bits = mask; bits; bits &= bits - 1, ++i) {
      const u32 index = 64 + std::countr_zero(bits); const Copy c = Gather(d, index); const u32 slot = sc.vertex_fetch_slots[index]; const FetchRecordCopy &f = g_fetch_record.copies[i];
      // (memory written since the interval's proof: the long way's copy is that one too)
      bool since = false; for (u32 p = u32(c.src - memory.data()) >> 12; p <= u32(c.src - memory.data() + c.size - 1) >> 12; ++p) since |= page_written[p] >= g_flush_serial;
      check(f.index == index && f.src == c.src && f.size == c.size && f.endian == c.endian, "the record");
      check((slot & 3) == c.endian && (since || std::memcmp(pool[c0].data() + (slot & ~3u) - c.lead, c.src, c.size) == 0), "the bytes");
      const bool hit = PendingExportSlotsMemo(0, d.w[index][0] & ~3u, c.size - c.lead); exported += hit; check(!hit, "an export writes into it");
    }
    check(i == g_fetch_record.count, "the count");
    for (u32 b = 0; b < 96; ++b) if (b < 64 || !(mask >> (b - 64) & 1)) check(sc.vertex_fetch_slots[b] == 0xABABABABu, "another slot written");
  }
  printf("%llu draws the short way; left: %llu without a copy, %llu written, %llu near an export, %llu others\n", (unsigned long long)g_fetch_kept_quick.draws,
         (unsigned long long)g_fetch_kept_quick.none, (unsigned long long)g_fetch_kept_quick.written, (unsigned long long)g_fetch_kept_quick.near_export, (unsigned long long)g_fetch_kept_quick.other);
  check(answered > 20000 && empty > 50 && g_fetch_kept_quick.none > 1000 && g_fetch_kept_quick.written > 100 && g_fetch_kept_quick.near_export > 100 && g_fetch_kept_quick.other > 100, "too few of a kind");
  return bad != 0;
}
'''

cxx = shutil.which('clang++') or shutil.which('g++') or 'C:/devkitPro/msys2/clang64/bin/clang++.exe'
with tempfile.TemporaryDirectory() as d:
    f, exe = os.path.join(d, 't.cpp'), os.path.join(d, 't.exe')
    open(f, 'w', encoding='utf-8').write(CODE)
    r = subprocess.run([cxx, '-std=c++20', '-O2', '-Wno-invalid-offsetof', '-I', os.path.join(BASE, 'app', 'src'), f, '-o', exe], capture_output=True, text=True)
    if r.returncode:
        sys.exit('fetch_kept_test: does not compile\n' + r.stderr[:3000])
    r = subprocess.run([exe], capture_output=True, text=True)
print(r.stdout, end='')
print('fetch_kept_test: ' + ('ok' if r.returncode == 0 else 'FAILED'))
sys.exit(r.returncode)
