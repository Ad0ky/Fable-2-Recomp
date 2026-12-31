// Port 2476 (remember-me-nx, mcmxi, 2026-12-15): app/thirdparty/reblue-XenosRecomp/XenosRecomp/renut_spirv_resume.h. The
// test runs itself as the shader translator: eight threads "compile" 160 shaders, the compiler takes the whole process
// with it now and then, and for one shader every time. Started again until it ends by itself, it must have made every
// shader but that one, each with the right bytes, without giving up a shader that was only in work beside it.
// clang++ -std=c++20 -O2 -static -I app/thirdparty/reblue-XenosRecomp/XenosRecomp tools/tests/spirv_resume_test.cpp -o spirv_resume_test
#include <atomic>
#include <chrono>
#include <cstring>
#include <fstream>
#include <set>
#include <thread>

#include "renut_spirv_resume.h"

namespace fs = std::filesystem;
static int g_failed = 0;
#define CHECK(c) do { if (!(c)) { std::printf("FAILED line %d: %s\n", __LINE__, #c); ++g_failed; } } while (0)

constexpr int kShaders = 160, kThreads = 8, kDeadly = 37;
static std::string Stem(int i) { return (i & 1 ? "ps_" : "vs_") + std::to_string(i); }
static std::vector<uint8_t> Made(int i) { return std::vector<uint8_t>(size_t(100 + i), uint8_t(i)); }

static void SetEnvironment(const char* name, const char* value) {
#ifdef _WIN32
  _putenv_s(name, value);
#else
  *value ? setenv(name, value, 1) : unsetenv(name);
#endif
}

// One run of the "translator". Its exit code: 0, or 3 for a crash.
static int Translator(const char* folder, int run, bool one_deadly) {
  SetEnvironment("BANJO_SPIRV_RESUME", "1");
  SetEnvironment("BANJO_DEKO3D_SPIRV_DIR", folder);
  SpirvResume resume;
  resume.FromEnvironment(".smolv");
  std::vector<std::vector<uint8_t>> cache(kShaders);
  std::atomic<int> next{0}, given_up{0}, compiled{0};
  std::vector<std::thread> threads;
  for (int t = 0; t < kThreads; ++t)
    threads.emplace_back([&] {
      for (int i; (i = next++) < kShaders;) {
        SpirvResume::Turn turn;
        std::vector<uint8_t> made;
        const auto state = resume.Begin(Stem(i), made, turn);
        if (state == SpirvResume::State::Finished) {
          cache[size_t(i)] = std::move(made);
          continue;
        }
        if (state == SpirvResume::State::GivenUp) {
          ++given_up;
          continue;
        }
        // The deadly one goes at once, the others beside it are still in work.
        if (one_deadly && i == kDeadly) std::_Exit(3);
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
        if (++compiled == 45 && run < 4) std::_Exit(3);  // a crash without a reason
        cache[size_t(i)] = Made(i);
        resume.Finish(Stem(i), cache[size_t(i)].data(), cache[size_t(i)].size());
      }
    });
  for (auto& thread : threads) thread.join();
  std::ofstream result(fs::path(folder) / "result.txt");
  int right = 0;
  for (int i = 0; i < kShaders; ++i) right += cache[size_t(i)] == Made(i);
  result << right << ' ' << given_up.load() << ' ' << cache[kDeadly].size();
  return 0;
}

static fs::path New(const char* name) {
  const fs::path folder = fs::temp_directory_path() / name;
  std::error_code ec;
  fs::remove_all(folder, ec);
  fs::create_directories(folder);
  return folder;
}

static void Repeated(const char* self, bool one_deadly) {
  const fs::path folder = New("renut_spirv_resume_test");
  int runs = 0, rc = 1;
  for (; runs < 32; ++runs) {
    const std::string command = std::string("\"\"") + self + "\" run \"" + folder.string() + "\" " + std::to_string(runs) +
                                (one_deadly ? " 1\"" : " 0\"");
#ifdef _WIN32
    rc = std::system(command.c_str());
#else
    rc = std::system(command.substr(1, command.size() - 2).c_str());
#endif
    if (rc == 0) break;
  }
  int right = 0, given_up = -1, deadly = -1;
  std::ifstream(folder / "result.txt") >> right >> given_up >> deadly;
  std::printf("%s: %d runs, %d shaders right, %d given up\n", one_deadly ? "one shader crashes each time" : "chance crashes",
              runs + 1, right, given_up);
  CHECK(rc == 0);
  CHECK(right == kShaders - (one_deadly ? 1 : 0) && given_up == (one_deadly ? 1 : 0));
  CHECK((deadly == 0) == one_deadly);
  CHECK(runs + 1 <= 12);
  int left = 0;  // only the shader given up leaves a count, and no half file stays
  for (const auto& entry : fs::directory_iterator(folder)) {
    const auto extension = entry.path().extension();
    // (A crash between a shader's file and the end of its turn leaves the count too: the file counts.)
    left += extension == ".try" && entry.path().stem() != Stem(kDeadly) &&
            !fs::exists(fs::path(entry.path()).replace_extension(".smolv"));
    CHECK(extension != ".part" || one_deadly || runs);
  }
  CHECK(left == 0);
  std::error_code ec;
  fs::remove_all(folder, ec);
}

static void Pieces() {
  const fs::path folder = New("renut_spirv_resume_pieces");
  SetEnvironment("BANJO_DEKO3D_SPIRV_DIR", folder.string().c_str());
  SetEnvironment("BANJO_SPIRV_RESUME", "0");
  using State = SpirvResume::State;
  std::vector<uint8_t> made;
  {
    SpirvResume off;  // without the variable nothing is read or written
    off.FromEnvironment(".smolv");
    std::ofstream(folder / "a.smolv") << "old";
    SpirvResume::Turn turn;
    CHECK(off.Begin("a", made, turn) == State::Compile && made.empty());
    off.Finish("b", "x", 1);
    CHECK(!fs::exists(folder / "a.try") && !fs::exists(folder / "b.smolv"));
  }
  SetEnvironment("BANJO_SPIRV_RESUME", "1");
  SpirvResume resume;
  resume.FromEnvironment(".smolv");
  {
    SpirvResume::Turn turn;
    CHECK(resume.Begin("a", made, turn) == State::Finished && made.size() == 3 && !std::memcmp(made.data(), "old", 3));
  }
  {
    SpirvResume::Turn turn;  // a compiler error is no crash: the count goes, the shader is tried again
    CHECK(resume.Begin("c", made, turn) == State::Compile);
    CHECK(fs::exists(folder / "c.try"));
  }
  CHECK(!fs::exists(folder / "c.try") && !fs::exists(folder / "c.smolv"));
  resume.Finish("empty", "", 0);  // nothing is no result
  CHECK(!fs::exists(folder / "empty.smolv"));
  std::ofstream(folder / "zero.smolv");
  {
    SpirvResume::Turn turn;
    CHECK(resume.Begin("zero", made, turn) == State::Compile);
  }
  for (const char* odd : {"", "x", "0", "\x01"}) {  // a count that is none starts at one
    std::ofstream(folder / "odd.try") << odd;
    SpirvResume::Turn turn;
    CHECK(resume.Begin("odd", made, turn) == State::Compile);
    char now = 0;
    std::ifstream(folder / "odd.try") >> now;
    CHECK(now == '1');
  }
  std::ofstream(folder / "last.try") << char('0' + SpirvResume::kTries);
  {
    SpirvResume::Turn turn;
    CHECK(resume.Begin("last", made, turn) == State::GivenUp);
  }
  CHECK(fs::exists(folder / "last.try"));

  // One caught kAlone times has the room to itself.
  std::ofstream(folder / "suspect.try") << char('0' + SpirvResume::kAlone);
  std::atomic<int> step{0};
  bool alone = false;
  {
    auto turn = std::make_unique<SpirvResume::Turn>();
    CHECK(resume.Begin("suspect", made, *turn) == State::Compile);
    std::thread other([&] {
      std::vector<uint8_t> mine;
      SpirvResume::Turn beside;
      resume.Begin("beside", mine, beside);
      step = 1;
    });
    std::this_thread::sleep_for(std::chrono::milliseconds(60));
    alone = step == 0 && !fs::exists(folder / "beside.try");  // it waits, and is not counted while it does
    turn.reset();
    other.join();
  }
  CHECK(alone && step == 1);

  CHECK(SpirvResume::WriteWhole(folder / "whole", "12345", 5) && fs::file_size(folder / "whole") == 5);
  CHECK(SpirvResume::WriteWhole(folder / "whole", "12", 2) && fs::file_size(folder / "whole") == 2);
  CHECK(!SpirvResume::WriteWhole(folder / "nowhere" / "x", "1", 1));
  CHECK(!fs::exists(folder / "whole.part"));
  std::error_code ec;
  fs::remove_all(folder, ec);
}

int main(int argc, char** argv) {
  if (argc == 5 && !std::strcmp(argv[1], "run"))
    return Translator(argv[2], std::atoi(argv[3]), argv[4][0] == '1');
  Pieces();
  Repeated(argv[0], false);
  Repeated(argv[0], true);
  std::printf(g_failed ? "%d checks failed\n" : "all passed\n", g_failed);
  return g_failed != 0;
}
