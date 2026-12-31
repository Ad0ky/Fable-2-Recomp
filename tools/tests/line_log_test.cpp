// Port 2404: render/line_log.h: each line once and in order, no line under a write that takes long, and the caller writes when no
// thread can be started.
#include <atomic>
#include <chrono>
#include <cstdio>
#include <string>
#include <thread>
#include <vector>

#include "../../app/src/renut_engine/gpu/render/line_log.h"

using banjo::renut_gpu::LineLog;

static int g_bad = 0;
static void Check(bool ok, const char *what) {
  if (!ok) {
    std::printf("NOT OK: %s\n", what);
    ++g_bad;
  }
}

int main() {
  {  // no thread: written before Add comes back, a line named again not at all
    LineLog log;
    std::vector<std::string> file;
    int starts = 0;
    auto write = [&](const std::vector<std::string> &l) { file.insert(file.end(), l.begin(), l.end()); };
    auto start = [&] { ++starts; return false; };
    log.Add("a", write, start);
    Check(file == std::vector<std::string>{"a"}, "the caller writes when no thread starts");
    log.Add("b", write, start);
    log.Add("a", write, start);
    Check(file == std::vector<std::string>{"a", "b"} && starts == 1, "each line once, the thread asked for once");
  }
  {  // a thread whose first write hangs until it is let go: the others' lines are taken all the same
    LineLog log;
    std::vector<std::string> file;
    std::atomic<bool> writing{false}, go{false};
    std::atomic<int> written{0}, caller_wrote{0};
    std::thread writer;
    auto slow = [&](const std::vector<std::string> &l) {
      writing = true;
      while (!go)
        std::this_thread::yield();
      file.insert(file.end(), l.begin(), l.end());
      written += int(l.size());
    };
    auto mine = [&](const std::vector<std::string> &) { ++caller_wrote; };
    auto start = [&] {
      writer = std::thread([&] { log.Loop(slow, [&] { return written < 401; }); });
      return true;
    };
    log.Add("first", mine, start);
    while (!writing)
      std::this_thread::yield();
    std::atomic<int> done{0};
    std::vector<std::thread> adders;
    for (int t = 0; t < 4; ++t)
      adders.emplace_back([&, t] {
        for (int i = 0; i < 100; ++i) {
          log.Add(std::to_string(t * 1000 + i), mine, start);
          log.Add(std::to_string(i), mine, start);  // thread 0's: named twice by all
        }
        ++done;
      });
    const auto end = std::chrono::steady_clock::now() + std::chrono::seconds(20);
    while (done < 4 && std::chrono::steady_clock::now() < end)
      std::this_thread::sleep_for(std::chrono::milliseconds(1));
    Check(done == 4, "a line waits for a write");
    go = true;
    for (auto &a : adders)
      a.join();
    writer.join();
    Check(file.size() == 401 && file[0] == "first" && caller_wrote == 0, "every line written once, by the thread");
    int last[4] = {-1, -1, -1, -1};
    bool order = true;
    for (size_t i = 1; i < file.size(); ++i) {
      const int v = std::stoi(file[i]), t = v / 1000;
      if (t) {  // (thread 0's lines come from all four)
        order = order && v > last[t];
        last[t] = v;
      }
    }
    Check(order, "a thread's lines in its order");
  }
  std::printf("line_log_test: %s\n", g_bad ? "not ok" : "ok");
  return g_bad != 0;
}
