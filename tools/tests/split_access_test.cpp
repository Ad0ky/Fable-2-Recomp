// Port 2230 (fh2-recompiled-nx, 2026-12-30): a read of a watched guest page is served through the shadow wherever its bytes
// are, and one that cannot be served ends the page's watch instead of faulting for ever. The real EmulateViaShadow and
// EndWatchForRead (cut out of sdk/src/core/exception_handler_switch.cpp) and the real decoder, against a pretend window whose
// 8 KB chunks lie apart in the shadow. Build and run: python tools/tests/split_access_test.py
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <vector>

#include "rex_decode.h"
#include "split_access_rule.h"

static uint32_t g_rex_serve_split_reads = 1;
static bool (*g_rex_hot_read_hook)(uint64_t) = nullptr;
static uint64_t g_rex_hot_read_unwatches = 0;

constexpr size_t kChunk = 0x2000, kChunks = 4;
static uint8_t* g_window;  // the guest's addresses: what the program would read natively
static uint8_t g_shadow[kChunks][kChunk + 0x100];  // each chunk's backing; behind it bytes nobody may touch
static bool g_backed[kChunks];

static void* RexGmShadowFor(uint64_t a) {
  const uint64_t at = a - reinterpret_cast<uint64_t>(g_window);
  if (at >= kChunk * kChunks || !g_backed[at / kChunk]) return nullptr;
  // Chunks in the reverse order, so that no two neighbours are neighbours in the shadow.
  return g_shadow[kChunks - 1 - at / kChunk] + at % kChunk;
}

namespace rex {
namespace arch {
#include "handler_cut.inc"
}
}  // namespace rex

static int bad = 0;
#define CHECK(c) ((c) ? (void)0 : (void)(++bad, std::printf("FAIL line %d: %s\n", __LINE__, #c)))

static uint8_t Pattern(size_t at) { return uint8_t(at * 37 + (at >> 8) * 11 + 5); }
static uint8_t& Backing(size_t at) { return g_shadow[kChunks - 1 - at / kChunk][at % kChunk]; }
static void Fill() {
  std::memset(g_shadow, 0xEE, sizeof(g_shadow));
  for (size_t i = 0; i < kChunk * kChunks; ++i) Backing(i) = Pattern(i);
  for (bool& b : g_backed) b = true;
}
static bool GuardsIntact() {
  for (auto& c : g_shadow)
    for (size_t i = kChunk; i < sizeof(c); ++i)
      if (c[i] != 0xEE) return false;
  return true;
}

struct Form {
  uint32_t insn;  // base x1, first register 2, second 3
  unsigned bytes;
  bool pair, simd, store, sign;
};
constexpr uint32_t R(uint32_t op) { return op | (1u << 5) | 2u; }
constexpr uint32_t P(uint32_t op) { return op | (3u << 10) | (1u << 5) | 2u; }
static const Form kForms[] = {
    {R(0xB9400000), 4, false, false, false, false},   // ldr w2, [x1]
    {R(0xF9400000), 8, false, false, false, false},   // ldr x2, [x1]
    {R(0x79400000), 2, false, false, false, false},   // ldrh w2, [x1]
    {R(0xB9800000), 4, false, false, false, true},    // ldrsw x2, [x1]
    {R(0x3DC00000), 16, false, true, false, false},   // ldr q2, [x1]
    {P(0x29400000), 4, true, false, false, false},    // ldp w2, w3, [x1]: the peer's
    {P(0xA9400000), 8, true, false, false, false},    // ldp x2, x3, [x1]
    {P(0xAD400000), 16, true, true, false, false},    // ldp q2, q3, [x1]
    {R(0xB9000000), 4, false, false, true, false},    // str w2, [x1]
    {P(0xA9000000), 8, true, false, true, false},     // stp x2, x3, [x1]
    {P(0xAD000000), 16, true, true, true, false},     // stp q2, q3, [x1]
};

static uint32_t g_code[4];

static ThreadExceptionDump Dump(uint32_t insn, size_t at) {
  ThreadExceptionDump d{};
  for (int i = 0; i < 29; ++i) d.cpu_gprs[i].x = 0x1111111111111111ull * (i % 15) + 0x0102030405060708ull;
  for (int i = 0; i < 32; ++i) std::memset(&d.fpu_gprs[i], 0x40 + i, 16);
  d.cpu_gprs[1].x = reinterpret_cast<uint64_t>(g_window) + at;
  g_code[0] = insn;
  d.pc.x = reinterpret_cast<uint64_t>(g_code);
  return d;
}

static bool g_watched = true;  // the pretend page's state
static int g_hook_calls = 0;
static bool Hook(uint64_t) {
  ++g_hook_calls;
  const bool was = g_watched;
  g_watched = false;
  return was;
}

int main() {
  std::vector<uint8_t> window(kChunk * kChunks + 0x1000);
  g_window = reinterpret_cast<uint8_t*>((reinterpret_cast<uint64_t>(window.data()) + 0xFFF) & ~0xFFFull);

  for (const Form& f : kForms) {
    const size_t total = size_t(f.bytes) * (f.pair ? 2 : 1);
    // Every place around a chunk's edge and around a page's edge inside a chunk.
    for (const size_t edge : {kChunk, kChunk * 2, size_t(0x1000), kChunk + 0x1000}) {
      for (size_t at = edge - 40; at < edge + 8; ++at) {
        Fill();
        ThreadExceptionDump d = Dump(f.insn, at);
        const ThreadExceptionDump before = d;
        CHECK(rex::arch::EmulateViaShadow(&d));
        CHECK(d.pc.x == before.pc.x + 4);
        uint8_t want[32], got[32] = {};
        for (size_t i = 0; i < total; ++i) want[i] = Pattern(at + i);
        if (f.store) {
          for (unsigned r = 0; r < (f.pair ? 2u : 1u); ++r)
            std::memcpy(want + r * f.bytes, f.simd ? static_cast<const void*>(&before.fpu_gprs[2 + r]) : &before.cpu_gprs[2 + r], f.bytes);
          for (size_t i = 0; i < total; ++i) got[i] = Backing(at + i);
          CHECK(!std::memcmp(want, got, total));
          for (size_t i = at - 64; i < at + total + 64; ++i)
            if (i < at || i >= at + total) CHECK(Backing(i) == Pattern(i));
        } else {
          for (unsigned r = 0; r < (f.pair ? 2u : 1u); ++r) {
            uint8_t reg[16] = {};
            if (f.simd) std::memcpy(reg, &d.fpu_gprs[2 + r], 16);
            else std::memcpy(reg, &d.cpu_gprs[2 + r], 8);
            CHECK(!std::memcmp(reg, want + r * f.bytes, f.bytes));
            const uint8_t rest = f.sign && (want[f.bytes - 1] & 0x80) ? 0xFF : 0;
            for (unsigned i = f.bytes; i < (f.simd ? 16u : 8u); ++i) CHECK(reg[i] == rest);
          }
          for (size_t i = 0; i < kChunk * kChunks; ++i)
            if (Backing(i) != Pattern(i)) { CHECK(!"a load wrote"); break; }
        }
        CHECK(GuardsIntact());
      }
    }
    // One part without backing: refused, nothing changed, whichever part it is.
    for (const size_t gone : {size_t(1), size_t(2)}) {
      Fill();
      g_backed[gone] = false;
      ThreadExceptionDump d = Dump(f.insn, kChunk * 2 - 1);
      const ThreadExceptionDump before = d;
      CHECK(!rex::arch::EmulateViaShadow(&d));
      CHECK(!std::memcmp(&d, &before, sizeof(d)));
      for (size_t i = 0; i < kChunk * kChunks; ++i)
        if (Backing(i) != Pattern(i)) { CHECK(!"a refused access wrote"); break; }
    }
    // The key off: over two chunks refused as before, inside one served as before.
    g_rex_serve_split_reads = 0;
    Fill();
    ThreadExceptionDump d = Dump(f.insn, kChunk - 1);
    CHECK(!rex::arch::EmulateViaShadow(&d));
    d = Dump(f.insn, kChunk - total);
    CHECK(rex::arch::EmulateViaShadow(&d));
    g_rex_serve_split_reads = 1;
  }

  // The rule alone: a part without backing, more bytes than a register pair, nothing to split.
  {
    using namespace rex::switch_fault;
    uint8_t some[64];
    SplitAccess s;
    CHECK(SplitAt(0x1FFE, 4, [&](uint64_t a) { return some + (a & 31); }, &s) && s.first_bytes == 2 && s.second_bytes == 2);
    CHECK(!SplitAt(0x1FFE, 4, [&](uint64_t a) { return a < 0x2000 ? some : nullptr; }, &s));
    CHECK(!SplitAt(0x1FFE, 4, [&](uint64_t a) { return a < 0x2000 ? nullptr : some; }, &s));
    CHECK(!SplitAt(0x1FFE, 33, [&](uint64_t) { return some; }, &s));
    CHECK(!SplitAt(0x1FFC, 4, [&](uint64_t) { return some; }, &s));
    UnservedReads u;
    for (uint32_t i = 0; i < UnservedReads::kTries; ++i) CHECK(!u.Stuck(0x10, 0x20));
    CHECK(u.Stuck(0x10, 0x20) && u.Stuck(0x10, 0x20));
    CHECK(!u.Stuck(0x10, 0x21) && !u.Stuck(0x14, 0x21) && !u.Stuck(0x10, 0x20));  // another read: counted afresh
  }

  // What the decoder does not know (ldaxr w2, [x1]; ld1 {v2.4s}, [x1]; ldar w2, [x1]): never served, so its page's watch ends,
  // once; a page without a watch says so, and the handler then ends the retries.
  g_rex_hot_read_hook = Hook;
  for (const uint32_t insn : {0x885FFC22u, 0x4C407822u, 0x88DFFC22u}) {
    Fill();
    ThreadExceptionDump d = Dump(insn, 0x100);
    CHECK(!rex::arch::EmulateViaShadow(&d));
    CHECK(d.pc.x == reinterpret_cast<uint64_t>(g_code));
    g_watched = true;
    const uint64_t n = g_rex_hot_read_unwatches;
    CHECK(rex::arch::EndWatchForRead(d.cpu_gprs[1].x) && g_rex_hot_read_unwatches == n + 1);
    CHECK(!rex::arch::EndWatchForRead(d.cpu_gprs[1].x) && g_rex_hot_read_unwatches == n + 1);
  }
  g_rex_serve_split_reads = 0;
  g_watched = true;
  g_hook_calls = 0;
  CHECK(!rex::arch::EndWatchForRead(0) && g_hook_calls == 0 && g_watched);
  g_rex_serve_split_reads = 1;
  g_rex_hot_read_hook = nullptr;
  CHECK(!rex::arch::EndWatchForRead(0));

  std::printf(bad ? "split_access_test: %d failures\n" : "split_access_test: ok\n", bad);
  return bad ? 1 : 0;
}
