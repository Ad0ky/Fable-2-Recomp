#pragma once

#include <algorithm>
#include <array>
#include <bit>
#include <cstdint>
#include <cstring>
#include <map>
#include <vector>

// banjo-nx (2026-12-30, banjo_gpu3_depth_twins, banjo_gpu3_depth_order): other indices for a draw that has no pixel shader and writes depth alone, so that the GPU runs the vertex
// shader less often. No renderer in here (tools/tests/depth_twin_test.cpp).
//
// Same: two vertices of which every byte the shader reads for the position is the same get the same position, so one of them can stand for both.
// Every triangle keeps its place and its three corners in their order, with the same three positions to the last bit: the same draw. (The meshes of a
// town are flat-shaded: a corner of a house is there three times and more, for its normals and texture coordinates.)
//
// Order: whole triangles in another order, each with its corners as they were. A pixel of a depth buffer keeps the least (or the greatest) of
// the depths that come to it, whatever their order, and the depth that a triangle brings is made of its own three corners.
//
// The GPU (Maxwell) keeps what the shader made for a batch of up to 32 triangles and 32 vertices, and nothing from one batch to the next: two draws
// of the console's census whose indices are in the game's files fit that to the third digit.
namespace renut::gpu::depth_twin {

// The game's depth word (RB_DEPTHCONTROL): no stencil, a test that is on and writes, and keeps the least or the greatest: then the triangles may
// come in any order.
constexpr bool AnyOrder(uint32_t depth_control) {
  const uint32_t test = depth_control >> 4 & 7;  // 1 less, 3 less or equal, 4 greater, 6 greater or equal
  return (depth_control & 7) == 6 && (test == 1 || test == 3 || test == 4 || test == 6);
}

inline constexpr uint32_t kBatchTriangles = 32, kBatchVertices = 32;

// How often the vertex shader runs for a triangle list.
inline uint32_t Runs(const uint32_t *indices, uint32_t count) {
  uint32_t in[kBatchVertices], vertices = 0, triangles = 0, runs = 0;
  for (uint32_t t = 0; t + 3 <= count; t += 3) {
    const auto has = [&](uint32_t v) {
      for (uint32_t i = 0; i < vertices; ++i)
        if (in[i] == v)
          return true;
      return false;
    };
    const uint32_t *const v = indices + t;
    uint32_t more = 0;
    for (uint32_t k = 0; k < 3; ++k)
      more += !has(v[k]) && (k == 0 || v[k] != v[0]) && (k < 2 || v[k] != v[1]);
    if (triangles == kBatchTriangles || vertices + more > kBatchVertices)
      vertices = triangles = 0;
    ++triangles;
    for (uint32_t k = 0; k < 3; ++k)
      if (!has(v[k])) {
        in[vertices++] = v[k];
        ++runs;
      }
  }
  return runs;
}

// indices[i] becomes the first index of the list whose vertex has the same 'bytes' bytes at 'key'(index).
template <class Key>
inline void Same(std::vector<uint32_t> &indices, uint32_t bytes, Key &&key) {
  const uint32_t size = std::bit_ceil(uint32_t(indices.size()) * 2 + 16), mask = size - 1;
  static thread_local std::vector<uint32_t> table;
  table.assign(size, ~0u);
  for (uint32_t &index : indices) {
    const uint8_t *const at = key(index);
    uint64_t h = 0x9E3779B97F4A7C15ull;
    for (uint32_t i = 0; i < bytes; i += 4) {
      uint32_t w;
      std::memcpy(&w, at + i, 4);
      h = (h ^ w) * 0xFF51AFD7ED558CCDull;
      h ^= h >> 32;
    }
    uint32_t slot = uint32_t(h) & mask;
    while (table[slot] != ~0u && std::memcmp(key(table[slot]), at, bytes) != 0)
      slot = (slot + 1) & mask;
    if (table[slot] == ~0u)
      table[slot] = index;
    index = table[slot];
  }
}

// The triangles of a list in an order in which each batch has as few vertices as it can: from a batch's vertices on, the triangle that brings the
// fewest new ones, and of those the one whose corners have the fewest triangles left. A triangle that is a line or a point (two corners
// the same vertex) stays among them: it draws nothing, wherever it is.
inline void Order(std::vector<uint32_t> &indices) {
  const uint32_t triangles = uint32_t(indices.size() / 3);
  if (triangles < 2)
    return;
  // The vertices by numbers from 0 on, and each one's triangles.
  std::vector<uint32_t> names(indices.begin(), indices.begin() + size_t(triangles) * 3);
  std::sort(names.begin(), names.end());
  names.erase(std::unique(names.begin(), names.end()), names.end());
  std::vector<uint32_t> of(size_t(triangles) * 3), first(names.size() + 1, 0), at, left(names.size(), 0);
  for (size_t i = 0; i < of.size(); ++i) {
    of[i] = uint32_t(std::lower_bound(names.begin(), names.end(), indices[i]) - names.begin());
    ++first[of[i] + 1];
    ++left[of[i]];
  }
  for (size_t i = 1; i < first.size(); ++i)
    first[i] += first[i - 1];
  at.resize(of.size());
  std::vector<uint32_t> fill(first.begin(), first.end() - 1);
  for (size_t i = 0; i < of.size(); ++i)
    at[fill[of[i]]++] = uint32_t(i / 3);
  std::vector<uint8_t> done(triangles, 0);
  std::vector<uint32_t> batch_of(names.size(), 0), out;
  out.reserve(of.size());
  uint32_t in[kBatchVertices], vertices = 0, count = 0, batch = 1, next = 0;
  uint32_t before[kBatchVertices], before_count = 0;
  for (uint32_t made = 0; made < triangles; ++made) {
    const auto best_near = [&](const uint32_t *beside, uint32_t near_count, uint32_t room, uint32_t &best) {
      uint32_t best_cost = ~0u;
      for (uint32_t i = 0; i < near_count; ++i)
        for (uint32_t k = first[beside[i]]; k < first[beside[i] + 1]; ++k) {
          const uint32_t t = at[k];
          if (done[t])
            continue;
          const uint32_t *const v = &of[size_t(t) * 3];
          uint32_t more = 0, others = 0;
          for (uint32_t c = 0; c < 3; ++c) {
            more += batch_of[v[c]] != batch && (c == 0 || v[c] != v[0]) && (c < 2 || v[c] != v[1]);
            others += left[v[c]];
          }
          if (more > room)
            continue;
          const uint32_t cost = more << 16 | std::min(others, 0xFFFFu);
          if (cost < best_cost)
            best_cost = cost, best = t;
        }
      return best_cost != ~0u;
    };
    uint32_t t = 0;
    bool found = count > 0 && count < kBatchTriangles && best_near(in, vertices, kBatchVertices - vertices, t);
    if (!found && count > 0 && count < kBatchTriangles && kBatchVertices - vertices >= 3) {  // none beside it: another piece of the mesh, if it goes in whole
      while (next < triangles && done[next])
        ++next;
      t = next;
      found = true;
    }
    if (!found) {
      std::copy(in, in + vertices, before);
      before_count = vertices;
      vertices = count = 0;
      ++batch;
      if (!best_near(before, before_count, kBatchVertices, t)) {
        while (done[next])
          ++next;
        t = next;
      }
    }
    done[t] = 1;
    ++count;
    for (uint32_t c = 0; c < 3; ++c) {
      const uint32_t v = of[size_t(t) * 3 + c];
      --left[v];
      if (batch_of[v] != batch) {
        batch_of[v] = batch;
        in[vertices++] = v;
      }
      out.push_back(names[v]);
    }
  }
  std::copy(out.begin(), out.end(), indices.begin());
}

// A triangle with two corners at one place has no area: no pixel is ever inside it. Behind Same such a one names a vertex twice.
inline void WithoutLines(std::vector<uint32_t> &indices) {
  size_t to = 0;
  for (size_t t = 0; t + 3 <= indices.size(); t += 3) {
    const uint32_t a = indices[t], b = indices[t + 1], c = indices[t + 2];
    if (a == b || b == c || c == a)
      continue;
    indices[to++] = a;
    indices[to++] = b;
    indices[to++] = c;
  }
  indices.resize(to);
}

// What a mesh gets: the triangles in their order, and in another one. Both have the same number of them.
struct Lists {
  uint32_t now = 0, same = 0, order = 0;  // the shader's runs: the game's list, the first, the second
  std::vector<uint32_t> by_same, by_order;
  uint32_t Best() const { return std::min(same, order); }
  // (A list costs memory, and the draw a look at it.)
  bool Worth() const { return !by_same.empty() && Best() + 16 <= now && uint64_t(Best()) * 100 <= uint64_t(now) * 95; }
};
template <class Key>
inline void MakeLists(std::vector<uint32_t> indices, uint32_t bytes, Key &&key, bool order, Lists &to) {
  indices.resize(indices.size() / 3 * 3);
  to.now = Runs(indices.data(), uint32_t(indices.size()));
  Same(indices, bytes, key);
  WithoutLines(indices);
  to.same = to.order = Runs(indices.data(), uint32_t(indices.size()));
  to.by_same = to.by_order = std::move(indices);
  if (!order)
    return;
  Order(to.by_order);
  to.order = Runs(to.by_order.data(), uint32_t(to.by_order.size()));
  if (to.order > to.same)
    to.by_order = to.by_same, to.order = to.same;
}

// For the verify: whether 'made' draws what the game's indices draw, by the vertices as they are now: the same triangles, each with its corners in
// their order; 'in_order': the triangles as well.
template <class Key>
inline bool SameTriangles(std::vector<uint32_t> was, std::vector<uint32_t> made, uint32_t bytes, Key &&key, bool in_order) {
  was.resize(was.size() / 3 * 3);
  if (made.size() % 3)
    return false;
  const size_t from = was.size();
  was.insert(was.end(), made.begin(), made.end());
  Same(was, bytes, key);
  made.assign(was.begin() + from, was.end());
  was.resize(from);
  WithoutLines(was);
  WithoutLines(made);
  if (was.size() != made.size())
    return false;
  if (in_order)
    return was == made;
  const auto sorted = [](const std::vector<uint32_t> &of) {
    std::vector<std::array<uint32_t, 3>> to(of.size() / 3);
    for (size_t t = 0; t < to.size(); ++t)
      to[t] = {of[t * 3], of[t * 3 + 1], of[t * 3 + 2]};
    std::sort(to.begin(), to.end());
    return to;
  };
  return sorted(was) == sorted(made);
}

// What the verify finds wrong with a draw's list, each thing by itself.
enum Wrong : uint32_t {
  kWrongMemory = 1,       // the mesh cannot be read as it was when the list was made
  kWrongCount = 2,        // the draw has another number of indices than the list was made from
  kWrongIndex = 4,        // an index that the game's list has not
  kWrongTriangles = 8,    // other triangles, or not in the game's order where that is wanted
  kWrongKey = 16,         // the triangles in another order, and depth[0], [1], [2] does not allow one
  kWrongDrawn = 32,
  kWrongDevice = 64,
};
inline constexpr uint32_t kWrongKinds = 7;
struct Look {
  uint32_t wrong = 0;
  bool other_order = false;  // than the game's (which no state has to allow)
};
template <class Key>
inline Look LookAt(const std::vector<uint32_t> &game, std::vector<uint32_t> made, uint32_t bytes, Key &&key, bool in_order, const uint32_t (&depth)[3]) {
  std::vector<uint32_t> names = game;
  std::sort(names.begin(), names.end());
  for (const uint32_t i : made)
    if (!std::binary_search(names.begin(), names.end(), i))
      return {kWrongIndex, false};  // (its vertex may lie outside of the mesh)
  if (SameTriangles(game, made, bytes, key, true))
    return {};
  if (in_order || !SameTriangles(game, std::move(made), bytes, key, false))
    return {kWrongTriangles, false};
  Look look{0, true};
  for (uint32_t k = 0; k < 3; ++k)
    if (!AnyOrder(depth[k]))
      look.wrong |= kWrongKey << k;
  return look;
}

// Where the lists lie: pieces of a few blocks of memory. A piece given back may still be read by the GPU: it is given out again only
// 'kFrames' frames later.
class Room {
public:
  static constexpr uint32_t kAlign = 64, kFrames = 8;
  struct Piece {
    uint32_t block = ~0u, offset = 0, bytes = 0;
    explicit operator bool() const { return block != ~0u; }
  };
  void Add(uint32_t bytes) {
    free_.push_back({{0u, bytes}});
    left_ += bytes;
  }
  uint32_t Blocks() const { return uint32_t(free_.size()); }
  uint64_t Left() const { return left_; }  // (without what waits)
  Piece Take(uint32_t bytes) {
    bytes = (std::max(bytes, 1u) + kAlign - 1) & ~(kAlign - 1);
    for (uint32_t b = 0; b < free_.size(); ++b)
      for (auto it = free_[b].begin(); it != free_[b].end(); ++it)
        if (it->second >= bytes) {
          const Piece piece{b, it->first, bytes};
          const uint32_t more = it->second - bytes;
          free_[b].erase(it);
          if (more)
            free_[b].emplace(piece.offset + bytes, more);
          left_ -= bytes;
          return piece;
        }
    return {};
  }
  void Give(const Piece &piece, uint64_t frame) {
    if (piece)
      waiting_.push_back({piece, frame});
  }
  // A new frame: what has waited long enough is free.
  void Turn(uint64_t frame) {
    size_t kept = 0;
    for (const auto &w : waiting_)
      if (frame - w.frame >= kFrames)
        Free(w.piece);
      else
        waiting_[kept++] = w;
    waiting_.resize(kept);
  }

private:
  struct Waiting {
    Piece piece;
    uint64_t frame;
  };
  void Free(const Piece &piece) {
    auto &free = free_[piece.block];
    uint32_t offset = piece.offset, bytes = piece.bytes;
    left_ += bytes;
    auto next = free.lower_bound(offset);
    if (next != free.begin())
      if (auto before = std::prev(next); before->first + before->second == offset) {
        offset = before->first;
        bytes += before->second;
        free.erase(before);
      }
    if (next != free.end() && offset + bytes == next->first) {
      bytes += next->second;
      free.erase(next);
    }
    free.emplace(offset, bytes);
  }
  std::vector<std::map<uint32_t, uint32_t>> free_;  // by block: offset, bytes
  std::vector<Waiting> waiting_;
  uint64_t left_ = 0;
};

}  // namespace renut::gpu::depth_twin
