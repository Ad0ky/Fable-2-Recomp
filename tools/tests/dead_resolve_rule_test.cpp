// Port 2275 (devilmc-nx, renut_release_dead_resolves): render/dead_resolve_rule.h over a model of a game's heap: textures made, resolved into,
// written by the CPU, freed without a word (the header's memory used again), their memory given to others. The look at one destination a
// frame is the one of textures.cpp LookForDeadResolvesLocked, over pages that remember who wrote them last.
//  - Nothing is released that a page inside of it still belongs to alone: some inner page was written by another since.
//  - Nothing is released whose header stands, or that was used in the last 600 frames.
//  - What is freed and covered goes: the list does not grow with the frames.
//
// Build: clang++ -std=c++20 -O2 -static -I app/src tools/tests/dead_resolve_rule_test.cpp -o drt && ./drt
#include "renut_engine/gpu/render/dead_resolve_rule.h"

#include <cstdio>
#include <random>
#include <vector>

using namespace renut::gpu;

namespace {
int bad = 0;
void Check(bool ok, const char *what) {
  if (!ok && ++bad < 20)
    std::printf("FAIL: %s\n", what);
}

constexpr uint32_t kPages = 4096;
struct Page {
  uint32_t owner = 0;     // whose resolve wrote it last; 0: the CPU
  uint64_t serial = 0;    // the interval the cards found it written in
  bool card = false;      // written by the CPU since the cards were read
};
struct Texture {  // of the host
  uint32_t id = 0, va = 0, page[2] = {}, bytes[2] = {};
  uint64_t resolved = 0, used = 0, interval = UINT64_MAX;
  bool header = true;  // it stands
  bool alive = true;   // the game still has it
};

void Run(uint32_t seed, size_t &released, size_t &most, size_t &never_seen) {
  std::mt19937 rng(seed);
  std::vector<Page> memory(kPages);
  std::vector<Texture> textures;  // the host's (g_textures)
  std::vector<ListedResolve> list;
  std::vector<uint32_t> ids;  // of the list
  uint32_t next_id = 1, at = 0;
  uint64_t interval = 1;
  const auto find = [&](uint32_t id) -> Texture * {
    for (Texture &t : textures)
      if (t.id == id)
        return &t;
    return nullptr;
  };
  const auto resolve = [&](Texture &t, uint64_t frame) {
    t.resolved = t.used = frame;
    const DeadPages all = AllPages(t.page, t.bytes);
    for (int i = 0; i < 2; ++i)
      for (uint32_t p = 0; p < all.count[i]; ++p)
        memory[all.first[i] + p].owner = t.id;
  };
  for (uint64_t frame = 1; frame < 12000; ++frame) {
    interval += rng() % 3;
    // The game: a new one now and then, over any memory no living one has; every living one is resolved into, some only now and then.
    if (rng() % 12 == 0) {
      Texture t;
      t.id = next_id++;
      t.va = 0x40000000u + rng() % 64 * 64;  // (header addresses are used again)
      t.bytes[0] = (1 + rng() % 200) * 4096 - (rng() % 3 ? 0 : rng() % 4096);
      t.page[0] = 1 + rng() % (kPages - 202);
      if (rng() % 4 == 0)
        t.bytes[1] = (1 + rng() % 40) * 4096, t.page[1] = 1 + rng() % (kPages - 42);
      const DeadPages all = AllPages(t.page, t.bytes);
      bool free = true;
      for (const Texture &o : textures)
        free = free && !(o.alive && (o.va == t.va || PagesMeet(all, AllPages(o.page, o.bytes))));
      if (free) {
        for (Texture &o : textures)
          if (o.va == t.va)
            o.id = 0;  // its header's texture is another now: the host's goes
        std::erase_if(textures, [](const Texture &o) { return o.id == 0; });
        t.header = rng() % 6 != 0;  // else one made anew for each use: no look ever finds it
        textures.push_back(t);
        list.push_back({t.va, {}, 0});
        ids.push_back(t.id);
        resolve(textures.back(), frame);
      }
    }
    for (Texture &t : textures) {
      if (!t.alive)
        continue;
      if (rng() % (!t.header || t.id % 7 == 0 ? 3000 : t.id % 5 ? 3 : 900) == 0)
        resolve(t, frame);
      else if (rng() % (!t.header || t.id % 7 == 0 ? 3000 : 8) == 0)
        t.used = frame;
      if (rng() % 900 == 0)
        t.alive = t.header = false;  // freed, its header's memory used again
    }
    // The CPU writes into what no living texture has.
    if (rng() % 40 == 0) {
      const uint32_t first = 1 + rng() % (kPages - 60), count = 1 + rng() % 50;
      const bool own_too = rng() % 4 == 0;  // into its own pictures as well
      for (uint32_t p = first; p < first + count; ++p) {
        bool taken = false;
        for (const Texture &t : textures) {
          if (own_too)
            break;
          const DeadPages all = AllPages(t.page, t.bytes);
          for (int i = 0; i < 2; ++i)
            taken = taken || (t.alive && all.count[i] && p >= all.first[i] && p < all.first[i] + all.count[i]);
        }
        if (!taken)
          memory[p].owner = 0, memory[p].card = true;
      }
    }
    // LookForDeadResolvesLocked
    if (list.empty())
      continue;
    const uint32_t i = ++at < list.size() ? at : (at = 0);
    Texture *const t = find(ids[i]);
    if (!t) {
      list[i] = list.back(), ids[i] = ids.back();
      list.pop_back(), ids.pop_back();
      continue;
    }
    list[i].pages = AllPages(t->page, t->bytes);
    const bool again = list[i].resolved != t->resolved;
    list[i].resolved = t->resolved;
    const DeadPages inner = InnerPages(t->page, t->bytes);
    const DeadStep step = NextDeadStep(again || t->interval == UINT64_MAX, t->header, frame, t->used);
    bool clean = true;
    for (int k = 0; k < 2; ++k)
      for (uint32_t p = inner.first[k]; p < inner.first[k] + inner.count[k]; ++p) {
        if (memory[p].card)
          memory[p].serial = interval, memory[p].card = false;
        clean = clean && memory[p].serial < t->interval;
      }
    if (step == DeadStep::Stands) {
      t->interval = interval + 1;
      continue;
    }
    if (step == DeadStep::Wait)
      continue;
    if (clean && !ResolvedOver(list.data(), list.size(), inner, t->resolved))
      continue;
    ++released;
    Check(!t->header, "a destination whose header stands was released");
    never_seen += t->alive;
    Check(frame - t->used >= 600, "one used in the last 600 frames was released");
    bool lost = false;
    for (int k = 0; k < 2; ++k)
      for (uint32_t p = inner.first[k]; p < inner.first[k] + inner.count[k]; ++p)
        lost = lost || memory[p].owner != t->id;
    Check(lost, "one was released that all of its memory still holds");
    t->id = 0;
    std::erase_if(textures, [](const Texture &o) { return o.id == 0; });
    most = list.size() > most && frame > 6000 ? list.size() : most;
  }
}
}  // namespace

int main() {
  // The pages: a range's first one and a last part of one belong to others too.
  const uint32_t page[2] = {100, 0}, bytes[2] = {3 * 4096 + 1, 4096};
  const DeadPages all = AllPages(page, bytes), inner = InnerPages(page, bytes);
  Check(all.first[0] == 100 && all.count[0] == 4 && !all.count[1], "all pages");
  Check(inner.first[0] == 101 && inner.count[0] == 2 && !inner.count[1], "inner pages");
  const uint32_t small[2] = {8191, 0};
  Check(!InnerPages(page, small).count[0], "less than two whole pages: none");
  DeadPages a, b;
  a.first[0] = 10, a.count[0] = 5, b.first[1] = 15, b.count[1] = 2;
  Check(!PagesMeet(a, b) && !PagesMeet(b, a), "side by side");
  b.first[1] = 14;
  Check(PagesMeet(a, b) && PagesMeet(b, a), "one page in both");
  ListedResolve list[2];
  list[1].pages = b, list[1].resolved = 7;
  Check(ResolvedOver(list, 2, a, 6) && !ResolvedOver(list, 2, a, 7) && !ResolvedOver(list, 1, a, 6), "only a later resolve is over it");
  size_t released = 0, most = 0, never_seen = 0;
  for (uint32_t seed = 1; seed <= 20; ++seed)
    Run(seed, released, most, never_seen);
  Check(released > 2500, "too few are released");
  Check(never_seen > 20, "one whose header no look finds stays, written over or not");
  Check(most < 200, "the list grows");
  std::printf("dead_resolve_rule_test: %s (%zu released, %zu of them never seen to stand, at most %zu listed)\n", bad ? "FAILED" : "ok", released, never_seen, most);
  return bad != 0;
}
