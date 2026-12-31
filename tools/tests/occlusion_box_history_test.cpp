// Port 2474 (remember-me-nx, reworked): app/src/renut_engine/gpu/occlusion_box_history.h, what an occlusion query's box was last seen to be.
//  - The floats of a vertex in each of the fetch constant's byte orders, and where a stream has them (never outside it).
//  - The key: the same box is the same wherever the camera stands, however its vertices are ordered, and with the drift of a float; another
//    place, size or number of boxes is another key; a draw that is no box gives none.
//  - The history against a plain model: hidden only after so many frames in a row, two alike in one frame count once, one in sight keeps both.
//  - The queries that wait: in their order, up to the first that is not in; a lost one holds up nobody; a full ring forgets the oldest.
//  - A scene: a pool of query objects handed round, a camera that moves, answers two frames late: what is said to be hidden was so.
//
// Build: clang++ -std=c++20 -O2 -static -I app/src tools/tests/occlusion_box_history_test.cpp -o obh && ./obh (exit 0: all pass)
#include "renut_engine/gpu/occlusion_box_history.h"

#include <algorithm>
#include <cstdio>
#include <map>
#include <memory>
#include <random>
#include <set>
#include <vector>

using namespace renut::gpu;
namespace {
int g_fail = 0;
void Check(bool ok, const char *what) {
  if (!ok && g_fail++ < 20)
    std::printf("FAIL: %s\n", what);
}
std::mt19937 rng(2474);
uint32_t R(uint32_t n) { return rng() % n; }
float F(float lo, float hi) { return std::uniform_real_distribution<float>(lo, hi)(rng); }

void PutFloat(uint8_t *at, float f) {  // as the game writes it
  const uint32_t v = std::bit_cast<uint32_t>(f);
  at[0] = uint8_t(v >> 24), at[1] = uint8_t(v >> 16), at[2] = uint8_t(v >> 8), at[3] = uint8_t(v);
}
constexpr float kNone[3] = {};
uint64_t KeyOf(const float (&m)[3], const float (&s)[3], const float (&camera)[3]) {
  OcclusionBoxKey k;
  k.AddBox(m, s, camera);
  return k.Value();
}
// The eight corners in some order.
std::vector<uint8_t> Corners(const float (&m)[3], const float (&s)[3], uint32_t stride) {
  std::vector<uint8_t> v(size_t(stride) * 8, 0xFF);  // (what follows the place is no number)
  uint32_t order[8] = {0, 1, 2, 3, 4, 5, 6, 7};
  std::shuffle(order, order + 8, rng);
  for (uint32_t i = 0; i < 8; ++i)
    for (uint32_t c = 0; c < 3; ++c)
      PutFloat(v.data() + size_t(i) * stride + 4 * c, m[c] + (order[i] >> c & 1 ? s[c] : -s[c]));
  return v;
}

void Floats() {
  const float want[3] = {1.5f, -2000.25f, 3e6f};
  uint8_t be[12];
  for (uint32_t c = 0; c < 3; ++c)
    PutFloat(be + 4 * c, want[c]);
  for (uint32_t endian = 0; endian < 4; ++endian) {
    uint8_t v[12];
    for (uint32_t c = 0; c < 3; ++c) {
      const uint8_t *const b = be + 4 * c;  // b[0] the highest byte; the fetch leaves it highest
      static constexpr int kFrom[4][4] = {{3, 2, 1, 0}, {2, 3, 0, 1}, {0, 1, 2, 3}, {1, 0, 3, 2}};
      for (int i = 0; i < 4; ++i)
        v[4 * c + i] = b[kFrom[endian][i]];
    }
    float out[3] = {};
    Check(OcclusionBoxFloats(v, endian, out) && !std::memcmp(out, want, 12), "a byte order's floats");
  }
  for (const float bad : {std::nanf(""), INFINITY, -INFINITY, 1e7f, -2e7f}) {
    for (uint32_t c = 0; c < 3; ++c) {
      uint8_t v[12];
      std::memcpy(v, be, 12);
      PutFloat(v + 4 * c, bad);
      float out[3];
      Check(!OcclusionBoxFloats(v, 2, out), "a place that is none taken");
    }
  }
  for (int n = 0; n < 200000; ++n) {
    const uint32_t base = R(8) ? R(0x20000000u) & ~3u : 0xE0000000u + (R(1000) * 4), size = R(5000) * 4, stride = R(20) * 4, offset = R(R(4) ? 60 : 200), index = R(200);
    uint64_t at = 0;
    const bool in = OcclusionBoxPlace(base, size, stride, offset, index, at);
    const uint64_t first = uint64_t(index) * stride + offset;
    const bool want_in = base != 0 && stride != 0 && offset % 4 == 0 && offset + 12 <= stride && first + 12 <= size && uint64_t(base & 0x1FFFFFFF) + first + 12 <= 0x20000000;
    Check(in == want_in && at == first, "where a stream has a box");
  }
  uint64_t at;
  Check(!OcclusionBoxPlace(0x1FFFFFF0u, 0x1000, 24, 0, 1, at) && OcclusionBoxPlace(0x1FFFFFF4u, 0x1000, 12, 0, 0, at) &&
            !OcclusionBoxPlace(0x1FFFFFF8u, 0x1000, 12, 0, 0, at), "the end of the memory");
}

void Keys() {
  std::set<uint64_t> seen;
  uint32_t same = 0, asked = 0;
  for (int n = 0; n < 20000; ++n) {
    // (in the middle of its rounding's step, so that a drift does not cross it)
    const float m[3] = {float(int(R(40000)) - 20000) * 4.0f, float(int(R(40000)) - 20000) * 4.0f, float(int(R(2000)) - 1000) * 4.0f};
    const float s[3] = {float(1 + R(400)) * 2.0f, float(1 + R(400)) * 2.0f, float(1 + R(400)) * 2.0f};
    const uint64_t key = KeyOf(m, s, kNone);
    Check(key != 0, "a box without a key");
    const float camera[3] = {F(-9000, 9000), F(-9000, 9000), F(-900, 900)};
    const float seen_from[3] = {m[0] + camera[0], m[1] + camera[1], m[2] + camera[2]};
    Check(KeyOf(seen_from, s, camera) == key, "another key for another camera");
    const float drift[3] = {m[0] + F(-0.01f, 0.01f), m[1] + F(-0.01f, 0.01f), m[2] + F(-0.01f, 0.01f)};
    const float less[3] = {-s[0], s[1], -s[2]};
    Check(KeyOf(drift, less, kNone) == key, "another key for the drift or the sign");
    OcclusionBoxKey corners;
    const uint32_t stride = 12 + R(4) * 4;
    const std::vector<uint8_t> v = Corners(m, s, stride);
    corners.AddVertices(v.data(), 8, stride, kNone);
    Check(corners.Value() == key, "the corners are another box");
    for (uint32_t c = 0; c < 6; ++c) {
      float om[3] = {m[0], m[1], m[2]}, os[3] = {s[0], s[1], s[2]};
      (c < 3 ? om[c] : os[c - 3]) += c < 3 ? 4.0f : 2.0f;
      ++asked, same += KeyOf(om, os, kNone) == key;
    }
    OcclusionBoxKey two;
    two.AddBox(m, s, kNone), two.AddBox(m, s, kNone);
    Check(two.Value() != key, "two boxes are one");
    two.Spoil();
    Check(two.Value() == 0, "a draw that is no box");
    seen.insert(key);
  }
  Check(!same && asked == 120000, "a neighbour has the same key");
  Check(seen.size() > 19980, "keys that fall together");
  OcclusionBoxKey none, few, thin, nothing, wild;
  const uint8_t bytes[96] = {};
  few.AddVertices(bytes, 0, 12, kNone);
  thin.AddVertices(bytes, 8, 8, kNone);
  nothing.AddVertices(nullptr, 8, 12, kNone);
  const float m[3] = {1, 2, 3}, far_camera[3] = {0, std::nanf(""), 0};
  wild.AddBox(m, m, far_camera);
  Check(!none.Value() && !few.Value() && !thin.Value() && !nothing.Value() && !wild.Value(), "a key of nothing");
}

// The rule as it reads: for each key, the frames asked and whether each had a sample.
struct Model {
  std::map<uint64_t, std::map<uint32_t, bool>> seen;
  void Fold(uint64_t key, uint32_t frame, uint32_t samples) {
    auto &frames = seen[key];
    if (!frames.empty() && frames.rbegin()->first > frame)
      return;
    frames[frame] |= samples != 0;
  }
  bool Hidden(uint64_t key, uint32_t frame, uint32_t after, uint32_t max_age) const {
    const auto it = seen.find(key);
    if (it == seen.end() || frame < it->second.rbegin()->first || frame - it->second.rbegin()->first > max_age)
      return false;
    uint32_t hidden = 0, last = it->second.rbegin()->first;
    for (auto f = it->second.rbegin(); f != it->second.rend() && !f->second && last - f->first <= max_age; ++f)
      ++hidden, last = f->first;
    return hidden >= after;
  }
};

void History() {
  uint64_t hidden = 0, asked = 0;
  for (int game = 0; game < 60; ++game) {
    auto history = std::make_unique<OcclusionBoxHistory>();
    Model model;
    const uint32_t start = game % 3 ? 0 : 0xFFFFFFF0u - R(200);  // (the count of frames may wrap)
    const uint32_t max_age = 1 + R(20), after = 1 + R(4);
    std::vector<uint64_t> keys(200);
    for (uint64_t &k : keys)
      k = (uint64_t(rng()) << 32 | rng()) | 1;
    uint32_t frame = 100;
    for (int n = 0; n < 20000; ++n) {
      frame += R(30) == 0 ? 1 + R(R(6) ? 2 : 30) : 0;
      const uint64_t key = keys[R(200)];
      const uint32_t back = R(20) == 0 ? R(4) : 0, samples = (key >> 8) % 3 == 0 ? R(6) == 0 : R(3);
      history->Fold(key, start + frame - back, samples, max_age);
      model.Fold(key, frame - back, samples);
      const uint64_t which = keys[R(200)];
      const uint32_t now = frame + R(6) - (R(9) == 0 ? 3 : 0);
      const bool got = history->Hidden(which, start + now, after, max_age);
      Check(got == model.Hidden(which, now, after, max_age), "the history is not the rule");
      hidden += got, ++asked;
    }
    Check(!history->Hidden(0, start + frame, 1, 600) && !history->Hidden(12345, start + frame, 1, 600), "hidden without a result");
  }
  Check(hidden > asked / 50 && hidden < asked / 2, "the made-up results are not of all kinds");
  // Two alike in one frame: once hidden each is one frame of the two; one in sight, before or behind, keeps them.
  auto h = std::make_unique<OcclusionBoxHistory>();
  h->Fold(7, 1, 0, 16), h->Fold(7, 1, 0, 16);
  Check(!h->Hidden(7, 2, 2, 16) && h->Hidden(7, 2, 1, 16), "two in one frame are two frames");
  h->Fold(9, 1, 5, 16), h->Fold(9, 1, 0, 16);
  Check(!h->Hidden(9, 2, 1, 16), "the one in sight forgotten");
  Check(!h->Hidden(7, 2, 0, 16), "switched off, and hidden");
  // More boxes than places: the ones asked last are kept.
  uint32_t kept = 0;
  for (uint32_t f = 0; f < 4; ++f)
    for (uint64_t k = 0; k < 2000; ++k)
      h->Fold((k * 0x9E3779B97F4A7C15ull + (f < 2 ? 0x1234567ull << 20 : 0)) | 1, 100 + f, 0, 16);
  for (uint64_t k = 0; k < 2000; ++k)
    kept += h->Hidden((k * 0x9E3779B97F4A7C15ull) | 1, 104, 2, 16);
  Check(kept > 1700, "the newest boxes given up for old ones");
}

void Waiting() {
  using Query = OcclusionBoxesWaiting::Query;
  auto w = std::make_unique<OcclusionBoxesWaiting>();
  std::vector<uint32_t> taken;
  uint32_t in_up_to = 0;
  const auto take = [&] {
    w->TakeReady([&](const Query &q, uint32_t &samples) { return samples = q.serial * 3, q.serial < in_up_to; }, [](const Query &q) { return q.serial % 10 == 7; },
                 [&](const Query &q, uint32_t samples) {
                   Check(samples == q.serial * 3, "another's count");
                   taken.push_back(q.serial);
                 });
  };
  uint32_t serial = 0;
  for (int n = 0; n < 5000; ++n) {
    for (uint32_t k = R(8); k; --k, ++serial)
      w->Put({serial + 1ull, serial % 64, serial, 0});
    in_up_to = std::max(in_up_to, serial - R(std::min(serial, 40u) + 1));
    take();
  }
  in_up_to = serial;
  take();
  Check(w->Size() == 0 && std::is_sorted(taken.begin(), taken.end()), "the order");
  Check(taken.size() == serial - (serial + 2) / 10, "one lost or taken twice");
  taken.clear();
  for (uint32_t k = 0; k < OcclusionBoxesWaiting::kMost + 100; ++k)
    w->Put({1, 0, k * 10, 0});
  Check(w->Size() == OcclusionBoxesWaiting::kMost, "more than the ring holds");
  in_up_to = UINT32_MAX;
  take();
  Check(taken.size() == OcclusionBoxesWaiting::kMost && taken.front() == 1000, "the oldest are not the ones forgotten");
}

void Scene() {
  struct Thing { float m[3], s[3]; };
  std::vector<Thing> things(300);
  for (Thing &t : things)
    for (int c = 0; c < 3; ++c)
      t.m[c] = F(-8000, 8000), t.s[c] = F(20, 400);
  auto history = std::make_unique<OcclusionBoxHistory>();
  auto waiting = std::make_unique<OcclusionBoxesWaiting>();
  std::map<uint32_t, uint32_t> counts;  // by serial
  uint32_t serial = 0, late_hidden = 0, hidden = 0, wrong = 0;
  for (uint32_t frame = 0; frame < 900; ++frame) {
    const float camera[3] = {float(frame) * 7.3f, float(frame) * -3.1f, 60.0f};
    const uint32_t first = serial;
    std::vector<uint64_t> keys;
    for (size_t i = 0; i < things.size(); ++i) {
      const Thing &t = things[(i + frame) % things.size()];  // (the pool's objects go round)
      const bool in_sight = std::fabs(t.m[0] + t.m[1] * 0.5f + float(frame) * 5.0f) < 4000.0f;
      OcclusionBoxKey k;
      const float at[3] = {t.m[0] + camera[0], t.m[1] + camera[1], t.m[2] + camera[2]};
      k.AddBox(at, t.s, camera);
      const uint64_t key = k.Value();
      waiting->Put({key, 0, serial, frame});
      counts[serial++] = in_sight ? 1 + R(5000) : 0;
      // Asked at once: the count is out, the last two frames' are too.
      waiting->TakeReady([&](const auto &q, uint32_t &samples) { return q.frame + 2 < frame && (samples = counts[q.serial], true); },
                         [](const auto &) { return false; }, [&](const auto &q, uint32_t samples) { history->Fold(q.key, q.frame, samples, 16); });
      const bool said = history->Hidden(key, frame, 2, 16);
      hidden += !in_sight, late_hidden += said && !in_sight, wrong += said && in_sight;
    }
    counts.erase(counts.begin(), counts.lower_bound(first > 3000 ? first - 3000 : 0));
  }
  std::printf("a scene of %zu things: %u of %u hidden ones said so, %u in sight said to be hidden\n", things.size(), late_hidden, hidden, wrong);
  Check(late_hidden * 10 > hidden * 8, "most of what is hidden reads visible");
  Check(wrong * 100 < hidden, "things in sight are hidden");
}
}  // namespace

int main() {
  Floats();
  Keys();
  History();
  Waiting();
  Scene();
  std::printf(g_fail ? "%d failed\n" : "all passed\n", g_fail);
  return g_fail != 0;
}
