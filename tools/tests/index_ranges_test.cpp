// banjo-nx (2026-12-30, banjo_gpu7_index_ranges, A/B 4454): render/index_ranges.h as it is (index_ranges_test.py builds this, and the same with faults planted).
// Meshes and views at random: hills, houses, balls, loose triangles, copies of a mesh by rows of their own. Of each list the ranges have to hold their triangles; what a range
// is asked has to be what a whole draw is asked (view_box.h, view_bones.h); every triangle that no piece has is put through the shader's sums in single precision, in three
// orders, and has to be past one and the same side with all its corners; the pieces have to be the best four there are by the rules of the header.
// Then the table: what is kept, what is given back, and two threads on it.
#include "renut_engine/gpu/render/index_ranges.h"

#include <cstdio>
#include <cstdlib>
#include <map>
#include <mutex>
#include <random>
#include <thread>

using namespace renut::gpu;
using namespace renut::gpu::index_ranges;
using V4 = view_box::V4;
static int g_failed = 0;
#define CHECK(x) do { if (!(x) && g_failed++ < 20) std::printf("FAILED line %d: %s\n", __LINE__, #x); } while (0)

struct Mesh {
  std::vector<float> at;        // three a vertex
  std::vector<uint32_t> list;   // the indices
  std::vector<uint32_t> row;    // of each index, with copies
  bool copies = false;
};
using Rng = std::mt19937;
static float Real(Rng &r, float a, float b) { return a + (b - a) * float(r() % 65536) / 65535.0f; }

static void Quad(Mesh &m, uint32_t a, uint32_t b, uint32_t c, uint32_t d) { m.list.insert(m.list.end(), {a, b, c, c, b, d}); }
static Mesh Hills(Rng &r, uint32_t wide, uint32_t high) {
  Mesh m;
  for (uint32_t y = 0; y <= high; ++y)
    for (uint32_t x = 0; x <= wide; ++x)
      m.at.insert(m.at.end(), {float(x) * 4.0f - wide * 2.0f, 6.0f * std::sin(x * 0.3f) * std::cos(y * 0.2f) + Real(r, 0, 1), float(y) * 4.0f - high * 2.0f});
  for (uint32_t y = 0; y < high; ++y)
    for (uint32_t x = 0; x < wide; ++x) {
      const uint32_t a = y * (wide + 1) + x;
      Quad(m, a, a + 1, a + wide + 1, a + wide + 2);
    }
  return m;
}
static void House(Mesh &m, float x, float y, float z, float s, float h) {
  const uint32_t from = uint32_t(m.at.size() / 3);
  for (uint32_t i = 0; i < 8; ++i)
    m.at.insert(m.at.end(), {x + (i & 1 ? s : -s), y + (i & 2 ? h : 0), z + (i & 4 ? s : -s)});
  for (const auto &f : {std::array<uint32_t, 4>{0, 1, 2, 3}, {4, 5, 6, 7}, {0, 1, 4, 5}, {2, 3, 6, 7}, {0, 2, 4, 6}, {1, 3, 5, 7}})
    Quad(m, from + f[0], from + f[1], from + f[2], from + f[3]);
}
static Mesh MeshOf(Rng &r) {
  Mesh m;
  switch (r() % 5) {
  case 0: m = Hills(r, 8 + r() % 60, 6 + r() % 60); break;
  case 1: {
    const uint32_t n = 20 + r() % 300;
    const float field = Real(r, 20, 300);
    for (uint32_t i = 0; i < n; ++i)
      House(m, Real(r, -field, field), 0, Real(r, -field, field), Real(r, 1, 8), Real(r, 2, 30));
    break;
  }
  case 2: {  // a ball
    const uint32_t n = 12 + r() % 40;
    const float s = Real(r, 1, 80), x = Real(r, -50, 50);
    for (uint32_t a = 0; a <= n; ++a)
      for (uint32_t b = 0; b <= n; ++b)
        m.at.insert(m.at.end(), {x + s * std::sin(a * 3.1416f / n) * std::cos(b * 6.2832f / n), s * std::cos(a * 3.1416f / n), s * std::sin(a * 3.1416f / n) * std::sin(b * 6.2832f / n)});
    for (uint32_t a = 0; a < n; ++a)
      for (uint32_t b = 0; b < n; ++b)
        Quad(m, a * (n + 1) + b, a * (n + 1) + b + 1, (a + 1) * (n + 1) + b, (a + 1) * (n + 1) + b + 1);
    break;
  }
  case 3: {  // loose triangles, some very large
    const uint32_t n = 150 + r() % 2000;
    for (uint32_t i = 0; i < n * 3; ++i) {
      const float s = r() % 50 ? 100.0f : 5000.0f;
      m.at.insert(m.at.end(), {Real(r, -s, s), Real(r, -s, s), Real(r, -s, s)});
      m.list.push_back(i);
    }
    break;
  }
  default: {  // copies: each index names its vertex and its copy's rows
    Mesh one;
    if (r() % 2)
      House(one, 0, 0, 0, Real(r, 1, 4), Real(r, 1, 9));
    else
      one = Hills(r, 3 + r() % 12, 3 + r() % 12);
    const uint32_t copies = 2 + r() % 80;
    m.copies = true;
    m.at = one.at;
    for (uint32_t k = 0; k < copies; ++k)
      for (const uint32_t i : one.list) {
        m.list.push_back(i);
        m.row.push_back(8 + k * 3);
      }
    if (r() % 10 == 0 && m.list.size() > 90)  // a triangle between two copies
      m.row[m.list.size() / 2 / 3 * 3 + r() % 3] ^= 4;
    break;
  }
  }
  if (r() % 5 == 0)  // (a list whose last triangle is not whole)
    for (uint32_t k = r() % 3; k; --k) {
      m.list.push_back(0);
      if (m.copies)
        m.row.push_back(m.row.back());
    }
  return m;
}

struct Eye {
  V4 x, y, w, z;
  bool has_z;
  float plus;
  uint32_t counts;
};
static Eye EyeOf(Rng &r) {
  // A camera somewhere in or beside the mesh that looks anywhere, or a light's map: w is 1.
  const float a = Real(r, 0, 6.2832f), b = Real(r, -1.2f, 1.2f), px = Real(r, -150, 150), py = Real(r, -5, 60), pz = Real(r, -150, 150);
  const float right[3] = {std::cos(a), 0, -std::sin(a)}, ahead[3] = {std::sin(a) * std::cos(b), std::sin(b), std::cos(a) * std::cos(b)};
  const float up[3] = {ahead[1] * right[2] - ahead[2] * right[1], ahead[2] * right[0] - ahead[0] * right[2], ahead[0] * right[1] - ahead[1] * right[0]};
  const auto row = [&](const float (&d)[3], float s, float plus) { return V4{d[0] * s, d[1] * s, d[2] * s, -(d[0] * px + d[1] * py + d[2] * pz) * s + plus}; };
  Eye e{};
  e.has_z = r() % 4 != 0;
  e.counts = r() % 3 ? ~0u : ~view_box::kNearFar;
  if (r() % 2) {
    const float zoom = Real(r, 0.8f, 3), near_ = 0.5f, far_ = Real(r, 100, 2000), q = far_ / (far_ - near_);
    e.x = row(right, zoom, 0), e.y = row(up, zoom * 1.78f, 0), e.w = row(ahead, 1, 0);
    if (r() % 2) {
      e.z = row(ahead, q, -near_ * q);
    } else {
      e.z = row(ahead, q, 0);
      e.plus = -near_ * q;
    }
  } else {
    const float s = 1.0f / Real(r, 10, 200), d = 1.0f / Real(r, 100, 1000);
    e.x = row(right, s, 0), e.y = row(up, s, 0), e.w = V4{0, 0, 0, 1}, e.z = row(ahead, d, 0.5f);
  }
  if (r() % 200 == 0)
    e.x[r() % 4] = r() % 2 ? NAN : INFINITY;
  return e;
}

// The shader's sums: a dot of four in three orders, fused or not.
static float Dot(V4 a, const float (&p)[3], int how) {
  if (how == 0)
    return a[0] * p[0] + a[1] * p[1] + a[2] * p[2] + a[3];
  if (how == 1)
    return std::fma(a[2], p[2], std::fma(a[1], p[1], std::fma(a[0], p[0], a[3])));
  return (a[3] + a[2] * p[2]) + (a[1] * p[1] + a[0] * p[0]);
}

static uint64_t g_lists, g_asked, g_cut, g_pieces, g_triangles, g_outside, g_left, g_nothing, g_unlike;
static void OneMesh(uint32_t seed) {
  Rng r(seed);
  const Mesh m = MeshOf(r);
  const uint32_t count = uint32_t(m.list.size());
  alignas(16) uint8_t rows[256 * 16] = {};
  const auto corner = [&](uint32_t i, float(&p)[3], uint32_t &row) {
    std::memcpy(p, &m.at[size_t(m.list[i]) * 3], 12);
    row = m.copies ? m.row[i] : 0;
    return true;
  };
  std::vector<Range> ranges;
  const bool has = Make(count, corner, ranges);
  if (has) {
    ++g_lists;
    CHECK(count >= kFewest && ranges.size() >= 3 && ranges.size() <= kMost + 1 && ranges[0].first == 0 && ranges.back().first == count);
    for (size_t k = 0; k + 1 < ranges.size(); ++k) {
      const Range &a = ranges[k];
      const uint32_t to = k + 2 == ranges.size() ? count / 3 * 3 : ranges[k + 1].first;
      CHECK(a.first % 3 == 0 && a.first < to);
      for (uint32_t i = a.first; i < to; ++i) {
        float p[3];
        uint32_t row;
        corner(i, p, row);
        CHECK(row == a.row);
        for (int c = 0; c < 3; ++c)
          CHECK(std::fabs(p[c] - a.center[c]) <= a.extent[c]);
      }
    }
  } else {
    CHECK(ranges.empty());
    bool mixed = false;
    for (uint32_t i = 0; m.copies && i + 3 <= count; i += 3)
      mixed |= m.row[i] != m.row[i + 1] || m.row[i] != m.row[i + 2];
    CHECK(count < kFewest || mixed || (m.copies && m.row.back() - m.row[0] >= 3 * kMost));
    return;
  }
  const uint32_t n = uint32_t(ranges.size()) - 1;
  for (int view = 0; view < 6; ++view) {
    const Eye e = EyeOf(r);
    if (m.copies)
      for (uint32_t k = 0; k < 256; ++k) {  // (three rows a copy: turned about, somewhere)
        const float a = float(k / 3) * 0.7f, s = Real(r, 0.5f, 2);
        const uint32_t c = (k + 1) % 3;  // (the copies begin at row 8)
        const float place = c == 1 ? 0 : Real(r, -150, 150);
        const float row[4] = {c == 0 ? std::cos(a) * s : c == 2 ? -std::sin(a) * s : 0, c == 1 ? s : 0, c == 0 ? std::sin(a) * s : c == 2 ? std::cos(a) * s : 0, place};
        for (int i = 0; i < 4; ++i) {
          const uint32_t w = __builtin_bswap32(std::bit_cast<uint32_t>(row[i]));
          std::memcpy(rows + k * 16 + i * 4, &w, 4);
        }
      }
    const Planes planes = PlanesOf(e.x, e.y, e.w, e.has_z ? e.z : V4{}, e.has_z, e.plus, e.counts);
    // The box of all, and each range by the header and by what a whole draw is asked.
    float least[3] = {INFINITY, INFINITY, INFINITY}, most[3] = {-INFINITY, -INFINITY, -INFINITY};
    for (uint32_t k = 0; k < n; ++k)
      for (int c = 0; c < 3; ++c)
        least[c] = std::min(least[c], ranges[k].center[c] - ranges[k].extent[c]), most[c] = std::max(most[c], ranges[k].center[c] + ranges[k].extent[c]);
    V4 center{0, 0, 0, 1}, extent{};
    for (int c = 0; c < 3; ++c)
      center[c] = (least[c] + most[c]) / 2, extent[c] = (most[c] - least[c]) / 2 * 1.0001f;
    const uint32_t crossed = m.copies ? planes.sides : Crossed(planes, center, extent);
    std::vector<uint8_t> past(n);
    for (uint32_t k = 0; k < n; ++k) {
      const Range &a = ranges[k];
      const V4 at{a.center[0], a.center[1], a.center[2], 1}, by{a.extent[0], a.extent[1], a.extent[2], 0};
      uint32_t mine, whole;
      if (m.copies) {
        const uint8_t *const from = rows + a.row * 16;
        const Planes own = Through(planes, view_bones::KeptRow(from), view_bones::KeptRow(from + 16), view_bones::KeptRow(from + 32));
        mine = Past(own, at, by, own.sides);
        view_bones::BoneBox b;
        std::memcpy(&b, &a, sizeof(b));
        whole = view_bones::SidesPastBones(&b, 1, rows, sizeof(rows), e.x, e.y, e.w, e.has_z ? e.z : V4{}, e.has_z, e.plus, e.counts);
        g_unlike += mine != whole;  // (a box at the edge of the margin)
      } else {
        const view_box::Box b{{a.center[0], a.center[1], a.center[2]}, {a.extent[0], a.extent[1], a.extent[2]}};
        whole = view_box::SidesPastRows(b, e.x, e.y, e.w, e.has_z ? e.z : V4{}, e.has_z, e.plus) & e.counts;
        CHECK(Past(planes, at, by, planes.sides) == whole);
        mine = Past(planes, at, by, crossed);
        CHECK(mine == whole);  // (a side that all of the mesh is inside of is no range's)
      }
      past[k] = mine != 0;
    }
    ++g_asked;
    Cut cut{};
    const bool some = Choose(ranges.data(), n, [&](uint32_t k) { return past[k] != 0; }, cut);
    // The pieces: in order, whole triangles, and their number and what they leave out the best by the rules.
    const uint32_t end = count / 3 * 3;
    uint32_t drawn = 0, at = 0;
    CHECK(cut.pieces >= 1 && cut.pieces <= kPieces && cut.count == count);
    for (uint32_t k = 0; k < cut.pieces; ++k) {
      const recorded_view::Piece &p = cut.piece[k];
      CHECK(p.count && p.first % 3 == 0 && p.count % 3 == 0 && p.first >= at && p.first + p.count <= end);
      CHECK(!k || p.first - at >= kLeastGap);
      at = p.first + p.count;
      drawn += p.count;
    }
    CHECK(cut.left == end - drawn && some == (cut.left >= kLeastLeft));
    const auto stop = [&](uint32_t k) { return k + 1 < n ? ranges[k + 1].first : end; };
    uint32_t first = 0, last = n;
    while (first < n && past[first])
      ++first;
    if (first == n) {
      ++g_nothing;
      uint32_t fewest = end;
      for (uint32_t k = 0; k < n; ++k)
        fewest = std::min(fewest, stop(k) - ranges[k].first);
      CHECK(cut.pieces == 1 && drawn == fewest);
    } else {
      while (past[last - 1])
        --last;
      std::vector<uint32_t> gaps;
      for (uint32_t k = first; k < last; ++k)
        if (past[k]) {
          const uint32_t from = ranges[k].first;
          while (past[k])
            ++k;
          if (ranges[k].first - from >= kLeastGap)
            gaps.push_back(ranges[k].first - from);
        }
      std::sort(gaps.rbegin(), gaps.rend());
      gaps.resize(std::min<size_t>(gaps.size(), kPieces - 1));
      uint32_t best = ranges[first].first + end - stop(last - 1);
      for (const uint32_t g : gaps)
        best += g;
      CHECK(cut.left == best && cut.pieces == gaps.size() + 1);
    }
    // Every triangle that is left out, by the shader's sums.
    uint32_t k = 0;
    const uint32_t counts = planes.sides;
    uint32_t seen_at = ~0u;
    for (uint32_t i = 0; i < end; i += 3) {
      uint32_t all[3] = {counts, counts, counts};
      for (uint32_t c = 0; c < 3; ++c) {
        float p[3];
        uint32_t row;
        corner(i + c, p, row);
        for (int how = 0; how < 3; ++how) {
          float q[3] = {p[0], p[1], p[2]};
          if (m.copies)
            for (int j = 0; j < 3; ++j)
              q[j] = Dot(view_bones::KeptRow(rows + (row + j) * 16), p, how);
          const float x = Dot(e.x, q, how), y = Dot(e.y, q, how), w = Dot(e.w, q, how), z = Dot(e.z, q, how) + e.plus;
          all[how] &= uint32_t(x < -w) | uint32_t(x > w) << 1 | uint32_t(y < -w) << 2 | uint32_t(y > w) << 3 | uint32_t(w < 0) << 4 | uint32_t(z < 0) << 5 | uint32_t(z > w) << 6;
        }
      }
      while (k < cut.pieces && i >= cut.piece[k].first + cut.piece[k].count)
        ++k;
      const bool left = k == cut.pieces || i < cut.piece[k].first, out = all[0] && all[1] && all[2];
      CHECK(!left || out);
      if (!out && (seen_at == ~0u || r() % 64 == 0))
        seen_at = i;
      if (some) {
        ++g_triangles;
        g_outside += out;
        g_left += left;
      }
    }
    if (some) {
      ++g_cut;
      g_pieces += cut.pieces;
    }
    // The verify finds the same, and a triangle that is seen and left out.
    const auto clip = [&](const float(&p)[3], uint32_t row, double(&to)[4]) {
      const auto dot = [](V4 a, const double(&b)[3]) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2] + a[3]; };
      double q[3] = {p[0], p[1], p[2]};
      if (m.copies) {
        const double from[3] = {p[0], p[1], p[2]};
        for (int j = 0; j < 3; ++j)
          q[j] = dot(view_bones::KeptRow(rows + (row + j) * 16), from);
      }
      to[0] = dot(e.x, q), to[1] = dot(e.y, q), to[2] = dot(e.w, q), to[3] = dot(e.z, q) + e.plus;
    };
    CHECK(AllPast(cut, counts, corner, clip));
    if (seen_at != ~0u) {
      Cut wrong = cut;
      wrong.pieces = 0;
      if (seen_at)
        wrong.piece[wrong.pieces++] = {0, seen_at};
      if (seen_at + 3 < end)
        wrong.piece[wrong.pieces++] = {seen_at + 3, end - seen_at - 3};
      wrong.left = 3;
      CHECK(!AllPast(wrong, counts, corner, clip));
    }
  }
}

// How many ranges a list of copies gets.
static void Copies() {
  const auto ranges = [](uint32_t copies, uint32_t triangles) {
    std::vector<Range> to;
    const bool has = Make(copies * triangles * 3, [&](uint32_t i, float(&p)[3], uint32_t &row) {
      p[0] = float(i), p[1] = p[2] = 1.0f;
      row = i / (triangles * 3) * 3;
      return true;
    }, to);
    CHECK(has == !to.empty());
    return has ? uint32_t(to.size()) - 1 : 0u;
  };
  CHECK(ranges(kMost, 20) == kMost && ranges(kMost + 1, 20) == 0 && ranges(kMost + 40, 200) == 0);
  CHECK(ranges(40, 150) == 80);  // (three to a copy would be too many)
  CHECK(ranges(1, 191) == 0 && ranges(1, 192) == 3 && ranges(2, 95) == 0 && ranges(2, 96) == 4 && ranges(1, 21845) == kMost);
}

static std::vector<Range> Some(Rng &r, uint32_t n, uint32_t mark) {
  std::vector<Range> to(n + 1);
  for (uint32_t i = 0; i <= n; ++i) {
    uint32_t w[8];
    for (uint32_t &v : w)
      v = mark ^ i * 0x9E3779B1u;
    std::memcpy(static_cast<void *>(&to[i]), w, 32);
  }
  (void)r;
  return to;
}
static void Tables() {
  Rng r(5);
  Table t;
  struct Kept {
    uint32_t n = 0, mark = 0, serial = 0;
    bool twin = false;
  };
  std::map<uint32_t, Kept> kept;
  uint32_t refused = 0;
  const auto same = [&](uint32_t slot, const Kept &k) {
    const Table::Found f = t.Find(slot);
    const auto want = Some(r, k.n, k.mark);
    CHECK(f.count == k.n && f.serial == k.serial && f.twin == k.twin && t.Serial(slot) == k.serial);
    CHECK(std::memcmp(f.ranges, want.data(), want.size() * 32) == 0);
  };
  for (uint32_t i = 0; i < 60000; ++i) {
    const uint32_t slot = r() % (i < 30000 ? 300 : Table::kSlots), n = 2 + r() % (kMost - 1);
    const uint32_t before = t.Serial(slot);
    if (r() % 4 == 0) {
      t.Drop(slot);
      CHECK(t.Find(slot).count == 0 && (t.Serial(slot) != before || !kept.count(slot)));
      kept.erase(slot);
    } else {
      const Kept k{n, uint32_t(r()), 0, r() % 2 != 0};
      const bool room = t.Keep(slot, Some(r, n, k.mark), k.twin);
      CHECK(t.Serial(slot) != before || !room);
      if (room) {
        kept[slot] = k;
        kept[slot].serial = t.Serial(slot);
        same(slot, kept[slot]);
      } else {
        ++refused;
        CHECK(t.Find(slot).count == 0 && t.in_use > Table::kRanges / 4);
        kept.erase(slot);
      }
    }
    CHECK(t.lists == kept.size());
    if (i % 2000 == 0)
      for (const auto &[at, k] : kept)
        same(at, k);
  }
  for (const auto &[at, k] : kept)
    same(at, k);
  CHECK(refused > 100);
  CHECK(t.Keep(1, {}, false) && t.Find(1).count == 0);

  // Two threads: what is read of a box's ranges is right if the box's serial is still that one when it comes back to the thread that changes them.
  struct Read {
    uint32_t slot, serial, n;
    std::vector<Range> what;
  };
  Table shared;
  std::mutex lock;
  std::vector<Read> back;
  std::atomic<bool> done{false};
  std::thread reader([&] {
    Rng own(9);
    while (!done.load(std::memory_order_relaxed)) {
      Read got;
      got.slot = own() % 6;
      const Table::Found f = shared.Find(got.slot);
      if (!f.count)
        continue;
      got.serial = f.serial, got.n = f.count;
      got.what.assign(f.ranges, f.ranges + f.count + 1);
      std::lock_guard hold(lock);
      if (back.size() < 1000)
        back.push_back(std::move(got));
    }
  });
  std::map<uint32_t, uint32_t> mark;
  uint32_t stood = 0, gone = 0;
  for (uint32_t i = 0; i < 400000; ++i) {
    const uint32_t slot = r() % 6;
    if (r() % 3 == 0)
      shared.Drop(slot), mark.erase(slot);
    else if (const uint32_t m = r(); shared.Keep(slot, Some(r, 40 + slot, m), false))
      mark[slot] = m;
    std::vector<Read> now;
    if (i % 4 == 0) {
      std::lock_guard hold(lock);
      now.swap(back);
    }
    for (const Read &g : now) {
      if (shared.Serial(g.slot) != g.serial) {
        ++gone;
        continue;
      }
      ++stood;
      CHECK(mark.count(g.slot) && g.n == 40 + g.slot && std::memcmp(g.what.data(), Some(r, g.n, mark[g.slot]).data(), g.what.size() * 32) == 0);
    }
  }
  done = true;
  reader.join();
  CHECK(stood > 1000 && gone > 1000);
}

int main() {
  for (uint32_t place : {0u, 1u, 77u, (1u << 30) - 3}) {
    const uint32_t view = recorded_view::InParts(place);
    CHECK(recorded_view::IsInParts(view) && recorded_view::PlaceOf(view) == place && !recorded_view::IsOutside(view) && !recorded_view::IsTwin(view));
    CHECK(view != recorded_view::kAsk && view != recorded_view::kDrawn);
  }
  for (uint32_t view : {recorded_view::kAsk, recorded_view::kDrawn, recorded_view::Outside(0, 0), recorded_view::Outside(77, 5), recorded_view::Twin(0, 2), recorded_view::Twin(8191, 99999)})
    CHECK(!recorded_view::IsInParts(view));
  for (uint32_t seed = 1; seed <= 1500 && !g_failed; ++seed)
    OneMesh(seed);
  Copies();
  if (!g_failed)
    Tables();
  std::printf("%llu lists with ranges asked %llu times: %llu to be made in %llu pieces, %.1f %% of their triangles outside, %.1f %% left out; %llu times nothing seen; %llu boxes at the edge of "
              "the margin\n", (unsigned long long)g_lists, (unsigned long long)g_asked, (unsigned long long)g_cut, (unsigned long long)g_pieces, 100.0 * g_outside / g_triangles,
              100.0 * g_left / g_triangles, (unsigned long long)g_nothing, (unsigned long long)g_unlike);
  if (!g_failed) {  // (what is never wrong and does nothing is no good either)
    CHECK(g_lists > 1000 && g_cut > 2000 && g_nothing > 10 && g_unlike < g_asked / 50);
    CHECK(double(g_left) > 0.75 * double(g_outside));
  }
  std::printf("%s\n", g_failed ? "WRONG" : "ok");
  return g_failed != 0;
}
