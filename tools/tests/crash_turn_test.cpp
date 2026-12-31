// Port 2311 (LP2-nx's finding): a second thread's crash report waits for the first one's end, a fault inside the report is
// told no at once, a report that hangs is waited for 5 s and no longer; and RexSwitchCrashLog uses it so.
//   clang++ -std=c++20 -O2 -I sdk/src/core tools/tests/crash_turn_test.cpp && ./a.exe
#include "crash_turn.h"

#include <cstdio>
#include <fstream>
#include <iterator>
#include <string>
#include <thread>
#include <vector>

static int failed = 0;
static void Check(bool ok, const char* what) {
  std::printf("%s  %s\n", ok ? "ok  " : "FAIL", what);
  failed += !ok;
}

int main() {
  using rex::crash::ReportTurn;
  {
    ReportTurn t;
    int naps = 0;
    const auto nap = [&] { ++naps; };
    Check(t.Take(7, nap) && naps == 0, "a free turn is taken at once");
    Check(!t.Take(7, nap) && naps == 0, "a fault inside the report: no, without a wait");
    Check(!t.Take(8, nap) && naps == 500, "a report that hangs: another thread gives up after 500 naps of 10 ms");
    t.Give();
    naps = 0;
    Check(t.Take(8, nap) && naps == 0, "given back, the next thread has it");
    t.Give();
    Check(t.Take(0, nap) && !t.Take(0, nap) && !t.Take(9, nap), "a thread without an id takes it as any other");
    t.Give();
    Check(t.Take(5, nap), "free again");
    naps = 0;
    Check(t.Take(6, [&] { if (++naps == 3) t.Give(); }) && naps == 3, "the report ends while another thread waits: its turn");
  }
  {
    ReportTurn t;  // twelve threads that crash at once: every report is whole
    std::string file;
    std::atomic<int> written{0};
    std::vector<std::thread> all;
    for (int i = 0; i < 12; ++i)
      all.emplace_back([&, i] {
        if (!t.Take(100 + i, [] { std::this_thread::sleep_for(std::chrono::milliseconds(1)); })) return;
        for (int k = 0; k < 2000; ++k) file += char('a' + i);
        ++written;
        t.Give();
      });
    for (auto& a : all) a.join();
    bool whole = file.size() == 24000;
    for (size_t k = 0; whole && k < file.size(); ++k) whole = file[k] == file[k / 2000 * 2000];
    Check(written == 12 && whole, "twelve threads at once: twelve reports, none inside another");
  }
  std::ifstream f("sdk/src/core/exception_handler_switch.cpp", std::ios::binary);
  const std::string text((std::istreambuf_iterator<char>(f)), {});
  const size_t at = text.find("extern \"C\" void RexSwitchCrashLog(const char* reason, const ThreadExceptionDump* ctx,");
  const std::string body = at == std::string::npos ? "" : text.substr(at, text.find("\n}", at) - at);
  const size_t id = body.find("svcGetThreadId(&tid"), take = body.find("turn.Take(tid, [] { svcSleepThread(10'000'000); })"),
               buffer = body.find("static CrashBuf b;"), give = body.rfind("turn.Give();"), last = body.rfind("WriteCrashFile(");
  Check(id < take && take < buffer && buffer < last && last < give && give != std::string::npos,
        "the report: the thread's id, its turn, the buffer, the writes, the turn given back");
  Check(body.find("return;", take) < buffer && body.find("return;", buffer) == std::string::npos,
        "no way out of the report that keeps the turn");
  std::printf("crash_turn_test: %s\n", failed ? "FAILED" : "all hold");
  return failed != 0;
}
