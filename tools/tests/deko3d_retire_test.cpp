// Port 2449 (fc4-nx, 2026-12-30): when a destroyed texture's memory may be used again (plume_deko3d_retire_rule.h). A made-up renderer
// records lists, ends them at kicks and submits each a kick later, as Renut does; a texture is used by lists and destroyed at any time.
// Its memory must not go before the GPU has run the last list that uses it, nor be kept for ever. Then the rule before and planted mistakes.
//   clang++ -std=c++20 -O1 -static -I app/thirdparty/plume tools/tests/deko3d_retire_test.cpp
#include <algorithm>
#include <cstdio>
#include <deque>
#include <random>
#include <vector>

#include "plume_deko3d_retire_rule.h"

using plume::Deko3DRetireRule;
constexpr uint64_t Waits = Deko3DRetireRule::Waits;

struct Before : Deko3DRetireRule {  // the next submission, whatever is open
  uint64_t stamp(uint64_t serial) const { return serial; }
};
struct OneTooEarly : Deko3DRetireRule {  // planted: the list open when it was destroyed is not waited for
  bool passed(uint64_t after) const { return !openCount || after <= open[0].list; }
};
struct NeverClosed : Deko3DRetireRule {  // planted: a list that was begun again is waited for twice
  void begins(uint64_t &list, uint64_t serial) {
    list = 0;
    Deko3DRetireRule::begins(list, serial);
  }
};
struct NotAbandoned : Deko3DRetireRule {  // planted: a list never submitted is waited for for ever
  void submits(uint64_t) {}
};

struct Result {
  size_t early = 0, freed = 0, left = 0, submissions = 0;
  uint64_t longest = 0;
};

template <class Rule>
Result Run(uint32_t seed, bool abandoned) {
  std::mt19937 rng(seed);
  Rule rule;
  struct List {
    uint64_t number = 0;
  };
  struct Object {
    std::vector<uint64_t> uses;  // the recordings that use it
    uint64_t serial = 0, after = 0, destroyed_at = 0;
    bool waits = false;
  };
  List lists[8], lost;
  std::vector<Object> live(6), gone;
  std::vector<uint64_t> ran(1, 0);  // by recording: the submission it went with (0: none yet)
  Result r;
  uint64_t serial = 1, done = 0, recording = 0;
  uint32_t at = 0;
  int pending = -1, current = -1;
  uint64_t pending_recording = 0;
  const auto begin = [&] {
    current = int(at++ % 8);
    rule.begins(lists[current].number, serial);
    ran.push_back(0);
    ++recording;
  };
  const auto submit = [&](int list, uint64_t which) {
    rule.closed(lists[list].number);
    lists[list].number = 0;
    ran[which] = serial;
  };
  const auto submitted = [&] {
    rule.submits(serial);
    for (Object &o : gone)
      if (o.serial == Waits && rule.passed(o.after))
        o.serial = serial;
    ++serial;
    ++r.submissions;
  };
  if (abandoned)
    rule.begins(lost.number, serial);  // begun, and never heard of again
  begin();
  for (int step = 0; step < 40000; ++step) {
    switch (rng() % 8) {
    case 0: case 1: case 2:
      live[rng() % live.size()].uses.push_back(recording);
      break;
    case 3: {  // destroyed, used in the list being recorded, the one ended before or an older one
      Object &o = live[rng() % live.size()];
      o.serial = rule.stamp(serial), o.after = rule.begun, o.destroyed_at = serial;
      gone.push_back(o);
      o = {};
      break;
    }
    case 4: case 5:  // a kick: the list ends; the one ended at the kick before goes out
      if (pending >= 0) {
        submit(pending, pending_recording);
        submitted();
      }
      pending = current, pending_recording = recording;
      begin();
      break;
    case 6:  // the frame's end: both go out together
      if (rng() % 3)
        break;
      if (pending >= 0)
        submit(pending, pending_recording);
      submit(current, recording);
      submitted();
      pending = -1;
      begin();
      break;
    default:  // the GPU gets on
      done = std::min(serial - 1, std::max(done + rng() % 3, serial > 16 ? serial - 16 : 0));  // (16: the ring of fences)
      for (size_t i = 0; i < gone.size();) {
        if (gone[i].serial > done) {
          ++i;
          continue;
        }
        for (const uint64_t u : gone[i].uses)
          r.early += !ran[u] || ran[u] > done;
        r.longest = std::max(r.longest, serial - gone[i].destroyed_at);
        ++r.freed;
        gone.erase(gone.begin() + ptrdiff_t(i));
      }
    }
  }
  r.left = gone.size();
  return r;
}

static int failed = 0;
static void Check(const char *what, bool ok) {
  std::printf("%s %s\n", ok ? "ok   " : "FAIL ", what);
  failed += !ok;
}
template <class Rule>
static Result All(bool abandoned = false) {
  Result all;
  for (uint32_t seed = 0; seed < 20; ++seed) {
    const Result r = Run<Rule>(seed, abandoned);
    all.early += r.early, all.freed += r.freed, all.submissions += r.submissions;
    all.left = std::max(all.left, r.left), all.longest = std::max(all.longest, r.longest);
  }
  return all;
}

int main() {
  const Result now = All<Deko3DRetireRule>(), before = All<Before>(), lost = All<Deko3DRetireRule>(true);
  std::printf("%zu objects, %zu submissions: before, %zu uses of memory given away; now %zu, the longest wait %llu submissions\n", now.freed,
              now.submissions, before.early, now.early, (unsigned long long)now.longest);
  Check("no memory goes before the last list that uses it has run", now.early == 0 && lost.early == 0);
  Check("it does go, soon", now.freed > 40000 && now.left < 100 && now.longest < 80);
  Check("a list never submitted holds nothing for ever", lost.freed > 40000 && lost.longest < Deko3DRetireRule::Abandoned + 80);
  Check("found: the rule before", before.early > 0);
  Check("found (planted): the list being recorded is not waited for", All<OneTooEarly>().early > 0);
  Check("found (planted): a lost list is waited for for ever", All<NotAbandoned>(true).freed < 1000);

  Deko3DRetireRule rule;
  uint64_t a = 0, b = 0;
  rule.begins(a, 1), rule.begins(b, 1);
  const uint64_t first = a;
  rule.begins(a, 1);
  Check("a list begun again without a submission counts once", rule.openCount == 2 && a > b && rule.open[0].list == b && first < b);
  NeverClosed never;
  a = b = 0;
  never.begins(a, 1), never.begins(b, 1), never.begins(a, 1);
  Check("found (planted): it counts twice", never.openCount != 2);
  uint64_t many[40] = {};
  for (uint64_t &n : many)
    rule.begins(n, 1);
  Check("more lists than there is room for: the oldest are let go", rule.openCount == Deko3DRetireRule::MostOpen && rule.abandoned == 26 && rule.open[15].list == many[39]);
  rule.closed(0), rule.closed(12345);
  Check("a list not known changes nothing", rule.openCount == Deko3DRetireRule::MostOpen);
  std::printf(failed ? "FAILED\n" : "ALL OK\n");
  return failed;
}
