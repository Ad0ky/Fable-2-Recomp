// banjo-nx (2026-12-30): depth_twin.h. Meshes made up here (a grid, houses of flat walls, triangles that are lines, soups), their vertices as rows of
// bytes of which only some make the position.
//   clang++ -std=c++20 -O2 -I app/src tools/tests/depth_twin_test.cpp
#include <array>
#include <cmath>
#include <cstdio>
#include <map>
#include <random>
#include <set>

#include "renut_engine/gpu/render/depth_twin.h"

using namespace renut::gpu;
using Mesh = std::vector<uint32_t>;
static std::mt19937 rng(20261230);
static uint32_t Below(uint32_t n) { return uint32_t(rng() % n); }
#define CHECK(x, ...)                                                                                                                              \
  do {                                                                                                                                             \
    if (!(x)) {                                                                                                                                    \
      std::printf("FAILED line %d: %s: ", __LINE__, #x);                                                                                           \
      std::printf(__VA_ARGS__);                                                                                                                    \
      std::printf("\n");                                                                                                                           \
      std::exit(1);                                                                                                                                \
    }                                                                                                                                              \
  } while (0)

// The batches, told another way: a batch is a set of vertices and a number of triangles.
static uint32_t RunsAgain(const Mesh &m) {
  uint32_t runs = 0, triangles = 0;
  std::set<uint32_t> batch;
  for (size_t t = 0; t < m.size() / 3; ++t) {
    std::set<uint32_t> with = batch;
    with.insert(m.begin() + t * 3, m.begin() + t * 3 + 3);
    if (triangles == 32 || with.size() > 32) {
      runs += uint32_t(batch.size());
      batch.clear();
      batch.insert(m.begin() + t * 3, m.begin() + t * 3 + 3);
      triangles = 1;
    } else {
      batch = with;
      ++triangles;
    }
  }
  return runs + uint32_t(batch.size());
}

struct Made {
  Mesh indices;
  std::vector<std::array<float, 8>> vertices;  // x y z 1, and four more that the draw may read (weights) or not
};
static Made Make(uint32_t kind) {
  Made m;
  const auto put = [&](float x, float y, float z, float other) {
    m.vertices.push_back({x, y, z, 1.0f, other, 0.25f, float(Below(3)), 0.0f});
    return uint32_t(m.vertices.size() - 1);
  };
  if (kind == 0) {  // a grid, its rows one behind the other
    const uint32_t w = 2 + Below(40), h = 2 + Below(20);
    for (uint32_t y = 0; y <= h; ++y)
      for (uint32_t x = 0; x <= w; ++x)
        put(float(x), float(y), float(Below(9)), 0.0f);
    for (uint32_t y = 0; y < h; ++y)
      for (uint32_t x = 0; x < w; ++x) {
        const uint32_t a = y * (w + 1) + x, b = a + w + 1;
        for (const uint32_t i : {a, a + 1, b, b, a + 1, b + 1})
          m.indices.push_back(i);
      }
  } else if (kind == 1) {  // houses: each wall has four vertices of its own, the corners' places are shared
    for (uint32_t house = 0, n = 1 + Below(30); house < n; ++house) {
      const float ox = float(Below(50)), oy = float(Below(50));
      for (uint32_t wall = 0; wall < 6; ++wall) {
        uint32_t v[4];
        for (uint32_t c = 0; c < 4; ++c) {
          float p[3];
          p[wall / 2] = float(wall & 1);
          p[(wall / 2 + 1) % 3] = float(c & 1);
          p[(wall / 2 + 2) % 3] = float(c >> 1);
          v[c] = put(ox + p[0], oy + p[1], p[2], float(wall));
        }
        for (const uint32_t i : {0, 1, 2, 2, 1, 3})
          m.indices.push_back(v[i]);
      }
    }
  } else {  // anything, with lines and points among it
    const uint32_t vertices = 3 + Below(200), triangles = 1 + Below(300);
    for (uint32_t i = 0; i < vertices; ++i)
      put(float(Below(6)), float(Below(6)), float(Below(6)), float(Below(4)));
    for (uint32_t t = 0; t < triangles; ++t) {
      const uint32_t near = Below(vertices), a = near, b = Below(8) ? (near + Below(9)) % vertices : a, c = Below(8) ? Below(vertices) : b;
      for (const uint32_t i : {a, b, c})
        m.indices.push_back(i);
    }
  }
  return m;
}

// A small depth buffer: what is kept is the least. A triangle's depth is made from its corners one behind the other, so another order of them is
// another number at times.
static std::vector<float> Depths(const Made &m, const Mesh &indices) {
  constexpr int kSize = 24;
  std::vector<float> depth(kSize * kSize, 1e9f);
  for (size_t t = 0; t + 3 <= indices.size(); t += 3) {
    float p[3][3];
    for (int c = 0; c < 3; ++c) {
      const auto &v = m.vertices[indices[t + c]];
      p[c][0] = v[0] * 0.37f + v[2] * 0.111f;
      p[c][1] = v[1] * 0.41f + v[2] * 0.057f;
      p[c][2] = v[2] * 0.1f + v[0] * 0.013f + v[1] * 0.0071f;
    }
    const float area = (p[1][0] - p[0][0]) * (p[2][1] - p[0][1]) - (p[2][0] - p[0][0]) * (p[1][1] - p[0][1]);
    if (area == 0.0f)
      continue;
    for (int y = 0; y < kSize; ++y)
      for (int x = 0; x < kSize; ++x) {
        const float sx = x + 0.5f, sy = y + 0.5f;
        const float b1 = ((sx - p[0][0]) * (p[2][1] - p[0][1]) - (p[2][0] - p[0][0]) * (sy - p[0][1])) / area;
        const float b2 = ((p[1][0] - p[0][0]) * (sy - p[0][1]) - (sx - p[0][0]) * (p[1][1] - p[0][1])) / area;
        if (b1 < 0 || b2 < 0 || b1 + b2 > 1)
          continue;
        float &d = depth[y * kSize + x];
        const float z = p[0][2] + b1 * (p[1][2] - p[0][2]) + b2 * (p[2][2] - p[0][2]);
        if (z <= d)
          d = z;
      }
  }
  return depth;
}

// The lists that a mesh gets, the verify that compares them with the mesh, and the words of the depth state that allow another order.
static void ListsOfMeshes() {
  uint64_t worth = 0, lines = 0, seen = 0;
  for (uint32_t round = 0; round < 1200; ++round) {
    const Made m = Make(round % 3);
    Mesh was = m.indices;
    if (round % 5 == 4)
      was.push_back(was[0]);  // (indices behind the last triangle draw nothing)
    const uint32_t bytes = round & 1 ? 16 : 20;
    const auto key = [&](uint32_t i) { return reinterpret_cast<const uint8_t *>(m.vertices[i].data()); };
    depth_twin::Lists lists;
    const bool order = round % 7 != 6;
    depth_twin::MakeLists(was, bytes, key, order, lists);
    const auto before = Depths(m, was);
    CHECK(lists.by_same.size() == lists.by_order.size() && lists.by_same.size() % 3 == 0, "round %u", round);
    lines += was.size() / 3 - lists.by_same.size() / 3;
    for (const Mesh *list : {&lists.by_same, &lists.by_order}) {
      CHECK(std::memcmp(before.data(), Depths(m, *list).data(), before.size() * 4) == 0, "round %u: another depth", round);
      for (size_t t = 0; t < list->size(); t += 3)
        for (int c = 0; c < 3; ++c)
          CHECK(std::memcmp(key((*list)[t + c]), key((*list)[t + (c + 1) % 3]), bytes) != 0, "round %u: a line is left", round);
    }
    CHECK(lists.now == RunsAgain(Mesh(was.begin(), was.begin() + was.size() / 3 * 3)) && lists.same == RunsAgain(lists.by_same) &&
              lists.order == RunsAgain(lists.by_order) && lists.order <= lists.same && lists.Best() == lists.order,
          "round %u: %u %u %u", round, lists.now, lists.same, lists.order);
    CHECK(order || lists.by_order == lists.by_same, "round %u: another order that nobody asked for", round);
    CHECK(!lists.Worth() || (!lists.by_same.empty() && lists.Best() < lists.now), "round %u", round);
    worth += lists.Worth();
    // The verify says yes to them, and no to anything else.
    CHECK(depth_twin::SameTriangles(was, lists.by_same, bytes, key, true), "round %u: the verify", round);
    CHECK(depth_twin::SameTriangles(was, lists.by_order, bytes, key, !order), "round %u: the verify", round);
    if (lists.by_order.size() < 6)
      continue;
    for (int wrong = 0; wrong < 4; ++wrong) {
      Mesh other = lists.by_order;
      const size_t t = Below(uint32_t(other.size() / 3)) * 3;
      if (wrong == 0)
        other[t + Below(3)] = was[Below(uint32_t(was.size()))];
      else if (wrong == 1)
        std::swap(other[t], other[t + 1]);
      else if (wrong == 2)
        other.resize(other.size() - 3);
      else
        std::copy(other.begin(), other.begin() + 3, other.begin() + t);
      // (What it says is held against the triangles' own bytes, told another way: some changes are none.)
      const auto told = [&](const Mesh &of) {
        std::multiset<std::vector<uint8_t>> to;
        for (size_t k = 0; k + 3 <= of.size(); k += 3) {
          std::vector<uint8_t> three;
          for (int c = 0; c < 3; ++c)
            three.insert(three.end(), key(of[k + c]), key(of[k + c]) + bytes);
          const auto same = [&](int a, int b) { return std::memcmp(&three[a * bytes], &three[b * bytes], bytes) == 0; };
          if (!same(0, 1) && !same(1, 2) && !same(2, 0))
            to.insert(three);
        }
        return to;
      };
      const bool is = told(other) == told(was);
      CHECK(depth_twin::SameTriangles(was, other, bytes, key, false) == is, "round %u: the verify says %d of a wrong list (%d)", round, !is, wrong);
      seen += !is;
    }
  }
  // A grid that comes in squares of 4 x 4 fits the batches already (32 triangles, 25 vertices): where another order is worse, the first one stays.
  uint32_t worse = 0;
  for (uint32_t w = 4; w <= 40; w += 4)
    for (uint32_t h = 4; h <= 40; h += 4) {
      std::vector<float> at((w + 1) * (h + 1));
      Mesh was;
      for (uint32_t i = 0; i < at.size(); ++i)
        at[i] = float(i);
      for (uint32_t y = 0; y < h; y += 4)
        for (uint32_t x = 0; x < w; x += 4)
          for (uint32_t q = 0; q < 16; ++q) {
            const uint32_t a = (y + q / 4) * (w + 1) + x + q % 4, b = a + w + 1;
            for (const uint32_t i : {a, a + 1, b, b, a + 1, b + 1})
              was.push_back(i);
          }
      Mesh other = was;
      depth_twin::Order(other);
      worse += RunsAgain(other) > RunsAgain(was);
      depth_twin::Lists lists;
      depth_twin::MakeLists(was, 4, [&](uint32_t i) { return reinterpret_cast<const uint8_t *>(&at[i]); }, true, lists);
      CHECK(lists.order <= lists.same && lists.order == RunsAgain(lists.by_order) && lists.Best() == std::min(RunsAgain(other), RunsAgain(was)), "%u x %u: a worse order kept", w, h);
    }
  CHECK(worse > 0, "the order was never worse");
  std::printf("squares of 4 x 4: the other order is worse in %u of 100\n", worse);
  CHECK(worth > 500 && lines > 1000 && seen > 2000, "nothing was tried: %llu %llu %llu", (unsigned long long)worth, (unsigned long long)lines, (unsigned long long)seen);
  for (uint32_t dc = 0; dc < 256; ++dc) {
    const bool stencil = dc & 1, test = dc & 2, write = dc & 4;
    const uint32_t f = dc >> 4 & 7;  // never, less, equal, less or equal, greater, not equal, greater or equal, always
    CHECK(depth_twin::AnyOrder(dc | 0x00700000u) == (!stencil && test && write && (f == 1 || f == 3 || f == 4 || f == 6)), "depth word %02X", dc);
  }
}

// The memory of the lists: no two pieces that are out, or that the GPU may still read, share a byte; and it all comes back.
static void Rooms() {
  constexpr uint32_t kBlock = 1u << 16;
  depth_twin::Room room;
  std::vector<std::vector<uint64_t>> owner;  // of each 64 bytes: the frame it was given back in + 1, ~0 while it is out, 0 free
  struct Out {
    depth_twin::Room::Piece piece;
  };
  std::vector<Out> out;
  uint64_t took = 0, none = 0;
  CHECK(!room.Take(1), "a piece of nothing");
  for (uint64_t frame = 1; frame < 4000; ++frame) {
    room.Turn(frame);
    if (owner.size() < 3 && frame % 100 == 1) {
      room.Add(kBlock);
      owner.emplace_back(kBlock / 64, 0);
    }
    for (int i = 0; i < 6; ++i) {
      const uint32_t bytes = 1 + Below(9000);
      const auto piece = room.Take(bytes);
      if (!piece) {
        ++none;
        continue;
      }
      ++took;
      CHECK(piece.bytes >= bytes && piece.offset % 64 == 0 && piece.block < owner.size() && piece.offset + piece.bytes <= kBlock, "frame %llu", (unsigned long long)frame);
      for (uint32_t k = piece.offset / 64; k < (piece.offset + piece.bytes) / 64; ++k) {
        CHECK(owner[piece.block][k] != ~0ull, "frame %llu: a piece that is out", (unsigned long long)frame);
        CHECK(!owner[piece.block][k] || frame - (owner[piece.block][k] - 1) >= 8, "frame %llu: a piece that the GPU may read", (unsigned long long)frame);
        owner[piece.block][k] = ~0ull;
      }
      out.push_back({piece});
    }
    while (!out.empty() && (out.size() > 24 || Below(4) == 0)) {
      const size_t k = Below(uint32_t(out.size()));
      room.Give(out[k].piece, frame);
      for (uint32_t b = out[k].piece.offset / 64; b < (out[k].piece.offset + out[k].piece.bytes) / 64; ++b)
        owner[out[k].piece.block][b] = frame + 1;
      out[k] = out.back();
      out.pop_back();
    }
  }
  for (const Out &o : out)
    room.Give(o.piece, 4000);
  room.Turn(4008);
  CHECK(room.Left() == 3ull * kBlock && room.Blocks() == 3, "%llu bytes are left of %u", (unsigned long long)room.Left(), 3 * kBlock);
  for (int i = 0; i < 3; ++i)
    CHECK(room.Take(kBlock), "block %d is in pieces", i);
  CHECK(took > 5000 && none > 100, "nothing was tried: %llu %llu", (unsigned long long)took, (unsigned long long)none);
}

int main() {
  ListsOfMeshes();
  Rooms();
  uint64_t meshes = 0, triangles = 0, runs[4] = {}, merged = 0, moved = 0, grid[2] = {};
  for (uint32_t round = 0; round < 1500; ++round) {
    const uint32_t kind = round % 3;
    const Made m = Make(kind);
    const Mesh &was = m.indices;
    CHECK(depth_twin::Runs(was.data(), uint32_t(was.size())) == RunsAgain(was), "round %u, %zu triangles", round, was.size() / 3);
    const uint32_t bytes = round & 1 ? 16 : 20;  // (20: the draw reads a fifth float)
    const auto key = [&](uint32_t i) { return reinterpret_cast<const uint8_t *>(m.vertices[i].data()); };
    Mesh same = was;
    depth_twin::Same(same, bytes, key);
    CHECK(same.size() == was.size(), "round %u", round);
    std::set<uint32_t> left, had(was.begin(), was.end());
    std::set<std::vector<uint8_t>> places;
    for (size_t i = 0; i < was.size(); ++i) {
      CHECK(had.count(same[i]) && std::memcmp(key(same[i]), key(was[i]), bytes) == 0, "round %u: index %zu names another place", round, i);
      merged += same[i] != was[i];
      left.insert(same[i]);
      places.insert(std::vector<uint8_t>(key(was[i]), key(was[i]) + bytes));
    }
    CHECK(left.size() == places.size(), "round %u: %zu vertices for %zu places", round, left.size(), places.size());
    const auto before = Depths(m, was);
    CHECK(std::memcmp(before.data(), Depths(m, same).data(), before.size() * 4) == 0, "round %u: another depth", round);
    for (const bool alone : {false, true}) {
      Mesh order = alone ? was : same;
      const Mesh from = order;
      depth_twin::Order(order);
      CHECK(order.size() == from.size(), "round %u", round);
      std::map<std::array<uint32_t, 3>, int> count;
      for (size_t t = 0; t < from.size(); t += 3) {
        ++count[{from[t], from[t + 1], from[t + 2]}];
        --count[{order[t], order[t + 1], order[t + 2]}];
        moved += from[t] != order[t];
      }
      for (const auto &[corners, n] : count)
        CHECK(n == 0, "round %u: triangle %u %u %u is there %d times too few", round, corners[0], corners[1], corners[2], n);
      CHECK(std::memcmp(before.data(), Depths(m, order).data(), before.size() * 4) == 0, "round %u: another depth", round);
      CHECK(depth_twin::Runs(order.data(), uint32_t(order.size())) == RunsAgain(order), "round %u", round);
      runs[alone ? 3 : 2] += RunsAgain(order);
      if (kind == 0 && alone)
        grid[0] += RunsAgain(was), grid[1] += RunsAgain(order);
    }
    ++meshes;
    triangles += was.size() / 3;
    runs[0] += RunsAgain(was);
    runs[1] += RunsAgain(same);
  }
  CHECK(merged > 10000 && moved > 10000, "nothing was tried: %llu, %llu", (unsigned long long)merged, (unsigned long long)moved);
  CHECK(runs[1] < runs[0] * 92 / 100 && runs[2] < runs[1] * 9 / 10 && grid[1] < grid[0] * 80 / 100, "too little gained: %llu %llu %llu, grids %llu %llu", (unsigned long long)runs[0],
        (unsigned long long)runs[1], (unsigned long long)runs[2], (unsigned long long)grid[0], (unsigned long long)grid[1]);
  Mesh none;
  depth_twin::Order(none);
  depth_twin::Same(none, 16, [](uint32_t) { return static_cast<const uint8_t *>(nullptr); });
  std::printf("depth_twin_test: %llu meshes, %llu triangles: the vertex shader runs %.3f times a triangle, %.3f for the same vertices, %.3f in another order too, %.3f in "
              "another order alone; the grids %.3f, %.3f of that\nok\n",
              (unsigned long long)meshes, (unsigned long long)triangles, double(runs[0]) / triangles, double(runs[1]) / triangles, double(runs[2]) / triangles, double(runs[3]) / triangles,
              1.0, double(grid[1]) / grid[0]);
  return 0;
}
