//   clang++ -std=c++20 -O2 -Wall -Wextra -I app/src tools/tests/export_buffers_test.cpp -o out/export_buffers_test.exe
// Port 2104: render/export_buffers.h against the forms before it: a map of vectors for the export windows' seeds, a new vector for each kept export. Random frames: the same
// bytes for every window, windows added twice, windows without a seed; no buffer handed out twice, none that grows, the limits held; and the memory settles.
// Port 2147: frames in flight whose windows overlap, a seed shared with the newest pending window that touches the memory when it is one of the same memory
// (draw.cpp SharedExportSeed), against the seed put together from guest memory and all pending windows; and the source asks in that order.
#include "renut_engine/gpu/render/export_buffers.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>
#include <random>
#include <string>
#include <unordered_map>

using namespace renut::gpu;

static void Check(bool ok, const char* what, int line) {
  if (ok) return;
  std::printf("FAIL: %s (line %d)\n", what, line);
  std::exit(1);
}
#define CHECK(x) Check((x), #x, __LINE__)

// Three frame slots over a small piece of guest memory, as draw.cpp's PrepareMemExportLocked and CompleteMemExportsLocked go over them.
static void Frames(uint32_t seed_of_run, bool same_places) {
  std::mt19937 rng(seed_of_run);
  constexpr uint32_t kSlots = 3, kGuest = 1 << 16;
  struct Pending {
    uint32_t base, size, offset;
    std::vector<uint8_t> was;  // the seed put together the old way
  };
  std::vector<uint8_t> guest(kGuest), old_guest;
  for (auto& b : guest) b = uint8_t(rng());
  std::vector<Pending> pending[kSlots];
  ExportSeeds seeds[kSlots];
  HeldBuffers pool;
  size_t shared = 0, made = 0, late = 0;
  for (uint32_t frame = 0; frame < 4000; ++frame) {
    const uint32_t now = frame % kSlots;
    // The slot's fence: its windows are written back, and their seeds go.
    for (const Pending& p : pending[now]) {
      const uint8_t* s = seeds[now].Find(p.offset, p.size);
      CHECK(s && std::memcmp(s, p.was.data(), p.size) == 0);  // still what it was, whoever else had it in the meantime
      for (uint32_t i = 0; i < p.size; i += 1 + rng() % 64) guest[p.base + i] = uint8_t(rng());
    }
    pending[now].clear();
    seeds[now].Clear(pool, rng() % 500 == 0);
    uint32_t offset = 0;
    for (int i = int(rng() % 12); i > 0; --i) {
      guest[rng() % kGuest] ^= 0x55;  // the CPU's own writes
      const uint32_t place = same_places ? uint32_t(rng() % 6) : 0;
      const uint32_t base = same_places ? place * 9000 : uint32_t(rng() % (kGuest - 9000));
      const uint32_t size = same_places && rng() % 8 ? 4 + place * 1500 : 4 + rng() % 8996;
      std::vector<uint8_t> want(guest.begin() + base, guest.begin() + base + size);
      ExportSeeds::Buffer from;
      for (uint32_t k = 1; k <= kSlots; ++k)
        for (const Pending& p : pending[(now + k) % kSlots]) {
          const uint32_t b = std::max(p.base, base), e = std::min(p.base + p.size, base + size);
          if (b < e) std::memcpy(want.data() + (b - base), p.was.data() + (b - p.base), e - b);
        }
      bool asked = false;
      for (uint32_t k = kSlots; k && !asked; --k) {
        const auto& list = pending[(now + k) % kSlots];
        for (size_t j = list.size(); j-- && !asked;) {
          const Pending& p = list[j];
          if (std::max(p.base, base) >= std::min(p.base + p.size, base + size)) continue;
          if (const ExportSeeds::Buffer* const s = seeds[(now + k) % kSlots].Of(p.offset, p.size)) {
            asked = true;
            if (p.base == base && p.size == size && (*s)->size() == size) from = *s;
          }
        }
      }
      if (from) {
        CHECK(std::memcmp(from->data(), want.data(), size) == 0);
        const uint8_t* const at = from->data();
        seeds[now].Share(pool, offset, std::move(from));
        CHECK(seeds[now].Find(offset, size) == at);  // no copy
        ++shared;
      } else {
        const size_t before = pool.count();
        std::memcpy(seeds[now].Add(pool, offset, guest.data() + base, size), want.data(), size);
        if (pool.count() == before) ++made, late += frame > 2000;
      }
      const uint8_t* const s = seeds[now].Find(offset, size);
      CHECK(s && std::memcmp(s, want.data(), size) == 0);
      if (rng() % 8 == 0) continue;  // no buffer for the draw: the next window comes at the same place
      pending[now].push_back({base, size, offset, std::move(want)});
      offset += (size + 255) & ~255u;
    }
    CHECK(pool.bytes() <= ExportSeeds::kPoolBytes && pool.count() <= ExportSeeds::kPoolCount);
  }
  std::printf("frames in flight (%s): %zu seeds shared, %zu buffers made, %zu of them in the second half\n", same_places ? "the same places" : "any place", shared, made, late);
  CHECK(!same_places || shared > 5000);
  for (auto& s : seeds) s.Clear(pool, true);
  CHECK(pool.bytes() == 0 && pool.count() == 0);
}

// draw.cpp: the newest first, one that touches the memory ends the search, and the old way stays behind the key.
static void Source() {
  std::ifstream file("app/src/renut_engine/gpu/render/draw.cpp", std::ios::binary);
  CHECK(file.good());
  std::string all((std::istreambuf_iterator<char>(file)), {}), text;
  for (const char c : all)
    if (c != '\r') text += c;
  const auto part = [&](const char* from, const char* to) {
    const size_t a = text.find(from), b = a == std::string::npos ? a : text.find(to, a);
    CHECK(b != std::string::npos);
    return text.substr(a, b - a);
  };
  const std::string share = part("static ExportSeeds::Buffer SharedExportSeed(", "\n}\n");
  CHECK(share.find("for (u32 k = kFramesInFlight; k; --k)") != std::string::npos);
  CHECK(share.find("for (size_t i = pending.size(); i--;)") != std::string::npos);
  CHECK(share.find("p.base == stream.base && p.size == stream.size && (*seed)->size() == stream.size") != std::string::npos);
  const std::string prepare = part("bool PrepareMemExportLocked(", "\n}\n");
  CHECK(prepare.find("ExportWriteOnceOn() ? SharedExportSeed(s, fresh[k]) : nullptr") != std::string::npos);
  CHECK(prepare.find("if (!seed || ExportWriteOnceVerifyOn())\n        ExportSeedSnapshot(") != std::string::npos);
  const std::string complete = part("void CompleteMemExportsLocked(", "\n}\n");
  const size_t once = complete.find("if (ExportWriteOnceOn() && !SasrtExportCpuWinsOn() && WriteExportOnce("), old = complete.find("WriteChangedRuns(guest, data + p.offset, snap, p.size)");
  CHECK(once != std::string::npos && old != std::string::npos && once < old);
  CHECK(text.find("return on && banjo::renut_gpu::g_ab_off_plain != 4202;") != std::string::npos);
}

int main() {
  Source();
  Frames(5, true);
  Frames(6, false);
  std::mt19937 rng(11);
  std::vector<uint8_t> guest(1 << 20);
  for (auto& b : guest) b = uint8_t(rng());

  ExportSeeds seeds;
  HeldBuffers seed_pool;
  for (int frame = 0; frame < 3000; ++frame) {
    std::unordered_map<uint32_t, std::vector<uint8_t>> was;
    uint32_t offset = 0;
    const int windows = int(rng() % 60);
    for (int i = 0; i < windows; ++i) {
      const uint32_t size = 1 + rng() % 20000, from = rng() % (guest.size() - size);
      if (rng() % 8 == 0) {  // no guest memory there: no seed
        seeds.Drop(seed_pool, offset);
        was.erase(offset);
      } else {
        uint8_t* seed = seeds.Add(seed_pool, offset, guest.data() + from, size);
        auto& w = was[offset];
        w.assign(guest.begin() + from, guest.begin() + from + size);
        if (rng() % 2) {  // another window's seed laid over a part, as ExportSeedSnapshot does
          const uint32_t other = uint32_t(rng() % 4) * 256;
          const auto o = was.find(other);
          if (o != was.end() && other != offset) {
            const uint32_t n = std::min<uint32_t>(size, uint32_t(o->second.size()));
            const uint8_t* s = seeds.Find(other, n);
            CHECK(s && std::memcmp(s, o->second.data(), n) == 0);
            std::memcpy(seed, s, n);
            std::memcpy(w.data(), o->second.data(), n);
          }
        }
      }
      if (rng() % 6) offset += (size + 255) & ~255u;  // (else the draw found no buffer: the next window comes at the same place)
    }
    for (const auto& [at, w] : was) {
      const uint8_t* s = seeds.Find(at, uint32_t(w.size()));
      CHECK(s && std::memcmp(s, w.data(), w.size()) == 0);
      CHECK(!seeds.Find(at, uint32_t(w.size()) + 1));
      CHECK(!seeds.Find(at + 1, 1));
    }
    seeds.Clear(seed_pool, false);
    CHECK(!seeds.Find(0, 0));
    CHECK(seed_pool.bytes() <= ExportSeeds::kPoolBytes && seed_pool.count() <= ExportSeeds::kPoolCount);
  }
  seeds.Clear(seed_pool, true);
  CHECK(seed_pool.bytes() == 0 && seed_pool.count() == 0);

  HeldBuffers pool;
  std::vector<HeldBuffers::Buffer> held;
  size_t made = 0, late = 0;
  for (int step = 0; step < 200000; ++step) {
    if (held.size() < 200 && rng() % 2) {
      const size_t size = 1 + (rng() % 16 ? rng() % 60000 : rng() % HeldBuffers::kLargest);
      const size_t before = pool.count();
      auto b = pool.Take(size);
      if (pool.count() == before) ++made, late += step > 100000;
      CHECK(b && b.use_count() == 1 && b->capacity() >= size);
      const uint8_t* p = b->data();
      b->assign(size, uint8_t(step));
      CHECK(b->data() == p);  // it never grows
      for (const auto& h : held) CHECK(h.get() != b.get());
      held.push_back(std::move(b));
    } else if (!held.empty()) {
      const size_t i = rng() % held.size();
      pool.Give(std::move(held[i]), size_t(48) << 20, 256);
      CHECK(!held[i]);
      held[i] = std::move(held.back());
      held.pop_back();
      CHECK(pool.bytes() <= size_t(48) << 20 && pool.count() <= 256);
    }
  }
  std::printf("kept exports: %zu buffers made of about 100000 taken, %zu of them in the second half\n", made, late);
  CHECK(late < 4000);
  auto big = pool.Take(HeldBuffers::kLargest + 1);
  CHECK(big->capacity() >= HeldBuffers::kLargest + 1);
  const size_t n = pool.count();
  pool.Give(std::move(big), size_t(48) << 20, 256);
  CHECK(pool.count() == n);  // too large to keep
  pool.Clear();
  CHECK(pool.bytes() == 0 && pool.count() == 0);
  pool.Give(std::make_shared<std::vector<uint8_t>>(100), size_t(1) << 20, 64);
  CHECK(pool.count() == 0);  // under the smallest class
  std::puts("export_buffers_test: ok");
}
