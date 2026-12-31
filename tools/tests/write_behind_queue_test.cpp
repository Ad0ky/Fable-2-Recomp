// Port 2592 (brazuca-nx, 2026-12-28): rex/filesystem/write_behind_queue.h against a make-believe card that keeps a journal of what it was
// given, can stop answering, and can be full.
//  1. Rounds of random writes, reads, cuts, flushes, closes, opens, renames and deletions over three files, held against a plain model of
//     the files in memory: every read gives the model's bytes, and in the end the card holds them.
//  2. The order: at every moment the card's journal is the game's writes up to some point, over all files (a mark written last never lies
//     there first). Small and large, joined and apart.
//  3. The card stops for 400 ms: the game's writes return at once while there is memory, and wait when there is none.
//  4. A full card: the next write of that file fails, once; the ones after go to the card themselves; another file goes on.
//  5. A block nothing is added to reaches the card after idle_ms with nobody asking; Finish waits for all, and gives up in time.
//  6. No memory left, a limit smaller than a block, limit 0: the same bytes.
//  7. Two threads write and read at the same time while a third asks for sizes and figures.
//  8. A file deleted while the game has it open keeps its writes when the deletion is refused; a handle closed with writes waiting is not
//     closed on the card before they are there, and is afterwards.
//
// Build: clang++ -std=c++23 -O2 -static -I sdk/include -I sdk/thirdparty/fmt/include -I sdk/thirdparty/simde tools/tests/write_behind_queue_test.cpp -o wbt && ./wbt
// (exit 0: all pass)
#include <rex/filesystem/write_behind_queue.h>

#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <random>
#include <set>

using namespace rex::filesystem;
using namespace std::chrono_literals;

namespace {

std::atomic<long> failures{0};
#define CHECK(ok, ...)                                             \
  do {                                                             \
    if (!(ok) && ++failures <= 30) {                               \
      std::printf("FAIL line %d: %s ", __LINE__, #ok);             \
      std::printf(__VA_ARGS__);                                    \
      std::printf("\n");                                           \
    }                                                              \
  } while (0)

using Bytes = std::vector<uint8_t>;

void Put(Bytes& file, size_t at, const uint8_t* data, size_t n) {
  if (file.size() < at + n)
    file.resize(at + n);
  if (n)
    std::memcpy(file.data() + at, data, n);
}

struct Entry {
  std::string file;
  uint64_t at;
  Bytes data;
};

struct Card {
  std::mutex mutex;
  std::map<std::string, Bytes> files;
  std::vector<Entry> journal;  // the writes, in the order they came
  std::map<std::string, int> open;
  std::atomic<int> stall_ms{0};
  std::atomic<bool> full{false};
  std::atomic<long> writes{0}, reads{0};
};

struct CardFile : FileHandle {
  Card& card;
  std::string name;
  CardFile(Card& c, const std::string& n) : FileHandle(n), card(c), name(n) {
    std::lock_guard lock(card.mutex);
    ++card.open[name];
  }
  ~CardFile() override {
    std::lock_guard lock(card.mutex);
    --card.open[name];
  }
  bool Read(size_t at, void* to, size_t n, size_t* got) override {
    ++card.reads;
    std::lock_guard lock(card.mutex);
    const Bytes& f = card.files[name];
    *got = at < f.size() ? std::min(n, f.size() - at) : 0;
    if (*got)
      std::memcpy(to, f.data() + at, *got);
    return true;
  }
  bool Write(size_t at, const void* from, size_t n, size_t* put) override {
    if (const int ms = card.stall_ms.load())
      std::this_thread::sleep_for(std::chrono::milliseconds(ms));
    ++card.writes;
    std::lock_guard lock(card.mutex);
    if (card.full && name == "/c/a") {
      *put = 0;
      return false;
    }
    const auto* p = static_cast<const uint8_t*>(from);
    Put(card.files[name], at, p, n);
    card.journal.push_back({name, at, Bytes(p, p + n)});
    *put = n;
    return true;
  }
  bool SetLength(size_t n) override {
    std::lock_guard lock(card.mutex);
    card.files[name].resize(n);
    return true;
  }
  void Flush() override {}
};

std::unique_ptr<FileHandle> Open(WriteBehindQueue& q, Card& card, const std::string& name) {
  return q.Wrap(name, std::make_unique<CardFile>(card, name));
}

Bytes Pattern(std::mt19937& rng, size_t n) {
  Bytes b(n);
  uint32_t v = rng();
  for (auto& x : b)
    x = uint8_t((v = v * 1664525u + 1013904223u) >> 24);
  return b;
}

bool WriteAll(FileHandle& f, size_t at, const Bytes& b) {
  size_t put = 0;
  return f.Write(at, b.data(), b.size(), &put) && put == b.size();
}

Bytes ReadBack(FileHandle& f, size_t at, size_t n) {
  Bytes b(n, 0xEE);
  size_t got = 0;
  if (!f.Read(at, b.data(), n, &got))
    got = 0;
  b.resize(got);
  return b;
}

long g_steps = 0;

void Rounds(uint32_t seed, size_t limit, uint32_t idle, int stall) {
  std::mt19937 rng(seed);
  Card card;
  card.stall_ms = 0;
  std::map<std::string, Bytes> model;
  {
    WriteBehindQueue::Options o;
    o.limit = limit;
    o.idle_ms = idle;
    WriteBehindQueue q(o);
    const std::string names[3] = {"/c/a", "/c/b", "/c/d/e"};
    std::map<std::string, std::vector<std::unique_ptr<FileHandle>>> handles;
    const auto pick = [&](uint32_t n) { return rng() % n; };
    std::map<std::string, size_t> tail;
    for (int step = 0; step < 250; ++step) {
      ++g_steps;
      const std::string& name = names[pick(3)];
      auto& open = handles[name];
      if (open.empty()) {
        open.push_back(Open(q, card, name));
        model.try_emplace(name);
      }
      FileHandle& h = *open[pick(uint32_t(open.size()))];
      Bytes& m = model[name];
      const uint32_t what = pick(100);
      if (what < 50) {  // a write: often where the last one ended
        const size_t at = pick(4) ? tail[name] : pick(uint32_t(m.size() + 5000));
        const Bytes b = Pattern(rng, 1 + (pick(8) ? pick(3000) : pick(700000)));
        CHECK(WriteAll(h, at, b), "at %zu", at);
        Put(m, at, b.data(), b.size());
        tail[name] = at + b.size();
      } else if (what < 82) {
        const size_t at = pick(uint32_t(m.size() + 3000)), n = 1 + pick(pick(2) ? 5000 : 400000);
        const Bytes want = at < m.size() ? Bytes(m.begin() + long(at), m.begin() + long(std::min(m.size(), at + n))) : Bytes();
        const Bytes got = ReadBack(h, at, n);
        CHECK(got == want, "seed %u step %d: read %zu + %zu of %zu", seed, step, at, n, m.size());
      } else if (what < 86) {
        const size_t n = pick(uint32_t(m.size() + 3000));
        CHECK(h.SetLength(n), "length");
        m.resize(n);
        tail[name] = n;
      } else if (what < 89) {
        h.Flush();
      } else if (what < 92) {
        if (open.size() < 3)
          open.push_back(Open(q, card, name));
      } else if (what < 95) {
        open.erase(open.begin() + pick(uint32_t(open.size())));
      } else if (what < 96) {  // emptied, as HostPathEntry::Truncate does it
        q.Discard(name);
        std::lock_guard lock(card.mutex);
        card.files[name].clear();
        m.clear();
        tail[name] = 0;
      } else if (what < 97) {  // deleted, with nothing open
        open.clear();
        q.Retire(name, false);
        std::lock_guard lock(card.mutex);
        CHECK(card.open[name] == 0, "a handle is open at a deletion");
        card.files[name].clear();
        m.clear();
        tail[name] = 0;
      } else if (what < 98) {  // renamed and back
        open.clear();
        q.Retire(pick(2) ? name : name.substr(0, name.rfind('/')), true);
        std::lock_guard lock(card.mutex);
        CHECK(card.open[name] == 0, "a handle is open at a rename");
        CHECK(card.files[name] == m, "seed %u step %d: the card at a rename", seed, step);
      } else {
        card.stall_ms = stall && pick(2) ? stall : 0;
      }
      uint64_t end = 0;
      if (q.Known(name, &end))
        CHECK(end <= m.size(), "seed %u step %d: the end %llu of %zu", seed, step, (unsigned long long)end, m.size());
    }
    card.stall_ms = 0;
    CHECK(q.Finish(10s), "finish");
    const WriteBehindStats s = q.Stats();
    CHECK(s.waiting == 0 && s.held <= limit && s.errors == 0, "figures: %llu held", (unsigned long long)s.held);
    for (const auto& [name, m] : model)
      CHECK(ReadBack(*Open(q, card, name), 0, m.size() + 10) == m, "the end");
    handles.clear();
    CHECK(q.Stats().held == 0, "memory held with nothing open");
  }
  for (const auto& [name, m] : model)
    CHECK(card.files[name] == m, "seed %u: %s on the card", seed, name.c_str());
  for (const auto& [name, n] : card.open)
    CHECK(n == 0, "%s: %d handles left open", name.c_str(), n);
}

// The journal is a prefix of the game's bytes, in their order.
void Order(uint32_t seed) {
  std::mt19937 rng(seed);
  Card card;
  WriteBehindQueue::Options o;
  o.limit = 3 << 20;
  o.idle_ms = 1;
  WriteBehindQueue q(o);
  auto a = Open(q, card, "/c/a"), b = Open(q, card, "/c/b");
  std::vector<Entry> game;
  size_t end[2] = {};
  for (int i = 0; i < 300; ++i) {
    const int which = rng() % 3 == 0;
    const Bytes data = Pattern(rng, 1 + rng() % (rng() % 8 ? 500 : 300000));
    CHECK(WriteAll(which ? *b : *a, end[which], data), "write");
    game.push_back({which ? "/c/b" : "/c/a", end[which], data});
    end[which] += data.size();
    if (rng() % 8)
      continue;
    std::this_thread::sleep_for(std::chrono::microseconds(rng() % 1500));
    // The journal so far, byte for byte against the game's writes.
    std::lock_guard lock(card.mutex);
    size_t g = 0, gone = 0;
    bool same = true;
    for (const Entry& e : card.journal) {
      size_t off = 0;
      while (same && off < e.data.size()) {
        if (g >= game.size()) {
          same = false;
          break;
        }
        const size_t n = std::min(e.data.size() - off, game[g].data.size() - gone);
        same = e.file == game[g].file && e.at + off == game[g].at + gone &&
               std::memcmp(e.data.data() + off, game[g].data.data() + gone, n) == 0;
        off += n;
        gone += n;
        if (gone == game[g].data.size()) {
          ++g;
          gone = 0;
        }
      }
    }
    CHECK(same, "seed %u write %d: the card has something before its turn", seed, i);
    if (!same)
      break;
  }
}

long Milliseconds(WriteBehindQueue::Clock::time_point from) {
  return long(std::chrono::duration_cast<std::chrono::milliseconds>(WriteBehindQueue::Clock::now() - from).count());
}

void Stall() {
  std::mt19937 rng(5);
  Card card;
  WriteBehindQueue::Options o;
  o.limit = 8 << 20;
  WriteBehindQueue q(o);
  auto a = Open(q, card, "/c/a");
  card.stall_ms = 400;
  const Bytes b = Pattern(rng, 100000);
  auto t = WriteBehindQueue::Clock::now();
  for (int i = 0; i < 20; ++i)
    CHECK(WriteAll(*a, size_t(i) * b.size(), b), "write");
  CHECK(Milliseconds(t) < 200, "2 MB took %ld ms with the card stopped", Milliseconds(t));
  CHECK(q.Stats().waits == 0, "waited");
  t = WriteBehindQueue::Clock::now();
  CHECK(ReadBack(*a, 150000, 1000000) == [&] {
    Bytes all;
    for (int i = 0; i < 20; ++i)
      all.insert(all.end(), b.begin(), b.end());
    return Bytes(all.begin() + 150000, all.begin() + 1150000);
  }(), "read");
  CHECK(Milliseconds(t) < 200 && card.reads == 0, "a read of what is in memory took %ld ms", Milliseconds(t));
  CHECK(!q.Finish(50ms), "2 MB in 50 ms");
  // No memory: it waits, and says so.
  for (int i = 20; i < 100; ++i)
    CHECK(WriteAll(*a, size_t(i) * b.size(), b), "write");
  CHECK(q.Stats().waits > 0, "never waited");
  CHECK(q.Stats().held <= o.limit, "held");
  card.stall_ms = 0;
  CHECK(q.Finish(20s), "finish");
}

void Full() {
  std::mt19937 rng(6);
  Card card;
  WriteBehindQueue::Options o;
  o.limit = 4 << 20;
  o.idle_ms = 1;
  WriteBehindQueue q(o);
  auto a = Open(q, card, "/c/a"), b = Open(q, card, "/c/b");
  const Bytes data = Pattern(rng, 5000);
  card.full = true;
  CHECK(WriteAll(*a, 0, data), "the write that will be lost");
  CHECK(WriteAll(*b, 0, data), "another file");
  CHECK(q.Finish(5s), "finish");
  card.full = false;
  size_t put = 1;
  CHECK(!a->Write(5000, data.data(), data.size(), &put) && put == 0, "the lost write is not said");
  const long before = card.writes;
  CHECK(WriteAll(*a, 5000, data), "after the error");
  CHECK(card.writes == before + 1, "not straight to the card");
  CHECK(WriteAll(*b, 5000, data), "another file");
  CHECK(ReadBack(*b, 0, 20000).size() == 10000, "another file's bytes");
  CHECK(q.Stats().errors == 1, "errors");
  std::lock_guard lock(card.mutex);
  CHECK(Bytes(card.files["/c/a"].begin() + 5000, card.files["/c/a"].end()) == data, "after the error, on the card");
}

void Idle() {
  std::mt19937 rng(7);
  Card card;
  WriteBehindQueue::Options o;
  o.limit = 1 << 20;
  o.idle_ms = 30;
  WriteBehindQueue q(o);
  auto a = Open(q, card, "/c/a");
  const Bytes data = Pattern(rng, 100);
  for (int i = 0; i < 5; ++i)
    CHECK(WriteAll(*a, size_t(i) * 100, data), "write");
  std::this_thread::sleep_for(600ms);
  CHECK(card.writes == 1, "%ld writes for five in a row", card.writes.load());
  {
    std::lock_guard lock(card.mutex);
    CHECK(card.files["/c/a"].size() == 500, "nobody asked and it is not there");
  }
  // Another file's write that begins where this file's newest block ends is not added to it.
  auto b = Open(q, card, "/c/b");
  CHECK(WriteAll(*b, 0, Bytes(600, 1)) && WriteAll(*a, 600, Bytes(50, 2)) && WriteAll(*b, 650, Bytes(50, 3)), "write");
  CHECK(q.Finish(5s), "finish");
  std::lock_guard lock(card.mutex);
  CHECK(card.files["/c/a"].size() == 650 && card.files["/c/b"].size() == 700, "a write in another file's block");
}

bool g_short = false;
void Small() {
  std::mt19937 rng(8);
  for (const size_t limit : {size_t(0), size_t(1000), size_t(300000), size_t(64) << 20}) {
    Card card;
    WriteBehindQueue::Options o;
    o.limit = limit;
    o.short_of_memory = [] { return g_short; };
    g_short = limit > (32 << 20);
    WriteBehindQueue q(o);
    Bytes all;
    {
      auto a = Open(q, card, "/c/a");
      CHECK((limit == 0) == !a->deferred(), "limit 0 is not the handle itself");
      for (int i = 0; i < 40; ++i) {
        const Bytes b = Pattern(rng, 1 + rng() % 400000);
        CHECK(WriteAll(*a, all.size(), b), "write");
        all.insert(all.end(), b.begin(), b.end());
        CHECK(q.Stats().held <= (g_short ? WriteBehindQueue::kShortLimit : limit), "held");
        const size_t at = rng() % all.size();
        CHECK(ReadBack(*a, at, all.size()) == Bytes(all.begin() + long(at), all.end()), "read");
      }
    }
    CHECK(q.Finish(10s), "finish");
    CHECK(card.files["/c/a"] == all, "limit %zu: the card", limit);
  }
}

void Threads() {
  Card card;
  WriteBehindQueue::Options o;
  o.limit = 1 << 20;
  o.idle_ms = 1;
  WriteBehindQueue q(o);
  std::atomic<bool> stop{false};
  const auto game = [&](const char* name, uint32_t seed) {
    std::mt19937 rng(seed);
    Bytes m;
    for (int round = 0; round < 6; ++round) {
      auto f = Open(q, card, name);
      for (int i = 0; i < 150; ++i) {
        const size_t at = rng() % 3 ? m.size() : rng() % (m.size() + 1);
        const Bytes b = Pattern(rng, 1 + rng() % 60000);
        CHECK(WriteAll(*f, at, b), "write");
        Put(m, at, b.data(), b.size());
        const size_t from = rng() % m.size();
        CHECK(ReadBack(*f, from, 50000) == Bytes(m.begin() + long(from), m.begin() + long(std::min(m.size(), from + 50000))), "read");
      }
    }
    CHECK(q.Finish(10s), "finish");
  };
  std::thread one(game, "/c/a", 1), two(game, "/c/b", 2), three([&] {
    while (!stop) {
      uint64_t end;
      q.Known("/c/a", &end);
      (void)q.Stats();
    }
  });
  one.join();
  two.join();
  stop = true;
  three.join();
}

void Closing() {
  std::mt19937 rng(9);
  Card card;
  WriteBehindQueue::Options o;
  o.limit = 1 << 20;
  o.idle_ms = 100;
  WriteBehindQueue q(o);
  const Bytes data = Pattern(rng, 3000);
  auto a = Open(q, card, "/c/a");
  CHECK(WriteAll(*a, 0, data), "write");
  a.reset();
  uint64_t end = 0;
  CHECK(card.open["/c/a"] == 1 && q.Known("/c/a", &end) && end == 3000, "closed with a write waiting");
  CHECK(q.Finish(5s), "finish");
  std::this_thread::sleep_for(50ms);
  {
    std::lock_guard lock(card.mutex);
    CHECK(card.open["/c/a"] == 0 && card.files["/c/a"] == data, "not closed on the card");
  }
  CHECK(!q.Known("/c/a", &end), "still known");
  // Deleted while open: the deletion is refused on Horizon, and the handle goes on.
  a = Open(q, card, "/c/a");
  CHECK(WriteAll(*a, 3000, data), "write");
  q.Retire("/c", false);
  CHECK(card.files["/c/a"].size() == 6000, "an open file's write was dropped");
  CHECK(WriteAll(*a, 6000, data) && card.files["/c/a"].size() == 9000, "not straight to the card");
  auto second = Open(q, card, "/c/a");  // the same way for a second handle
  CHECK(WriteAll(*second, 9000, data) && ReadBack(*a, 0, 20000).size() == 12000, "two handles, two views");
  CHECK(!q.Known("/c/ab", &end), "a name that only begins the same");
  // A write straight to the card comes after what waited before it.
  auto b = Open(q, card, "/c/b");
  card.stall_ms = 20;
  for (int i = 0; i < 4; ++i)
    CHECK(WriteAll(*b, size_t(i) * 5000, data), "write");
  CHECK(WriteAll(*a, 12000, data), "write");
  card.stall_ms = 0;
  std::lock_guard lock(card.mutex);
  CHECK(card.journal.back().file == "/c/a" && card.files["/c/b"].size() == 18000, "a direct write before its turn");
}

}  // namespace

int main() {
  for (uint32_t seed = 1; seed <= 10; ++seed)
    Rounds(seed, seed % 3 ? size_t(1) << 20 : size_t(16) << 20, seed % 2 ? 1 : 20, seed % 4 == 1 ? 2 : 0);
  for (uint32_t seed = 1; seed <= 6; ++seed)
    Order(seed);
  Stall();
  Full();
  Idle();
  Small();
  Threads();
  Closing();
  std::printf("%ld steps, %ld failures\n", g_steps, failures.load());
  return failures ? 1 : 0;
}
