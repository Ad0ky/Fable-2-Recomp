// Port 2325 (LP3-nx's findings): a save written again is never lost: rex/system/xam/save_set_aside.h on real folders. The run ends
// (a new SaveSetAside) at every step of a rewrite; a write that leaves nothing; a second rewrite after it; a save deleted; two threads that
// look at once; and ContentManager uses it at each place.
//   clang++ -std=c++20 -O2 -I sdk/include tools/tests/save_set_aside_test.cpp && ./a.exe
#include <rex/system/xam/save_set_aside.h>

#include <atomic>
#include <chrono>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <string>
#include <thread>

namespace fs = std::filesystem;
using rex::system::xam::SaveSetAside;

static int failed = 0;
static void Check(bool ok, const char* what) {
  std::printf("%s  %s\n", ok ? "ok  " : "FAIL", what);
  failed += !ok;
}
static std::uintmax_t RemoveAll(const fs::path& p, std::error_code& ec) { return fs::remove_all(p, ec); }
static void Write(const fs::path& save, const std::string& text, const char* file = "save.dat") {
  fs::create_directories(save / "sub");
  std::ofstream(save / "sub" / file, std::ios::binary) << text;
}
static std::string Read(const fs::path& save) {
  std::ifstream f(save / "sub/save.dat", std::ios::binary);
  return f ? std::string(std::istreambuf_iterator<char>(f), {}) : std::string("none");
}
static bool Closed() { return false; }
static void Nothing() {}

int main() {
  const fs::path root = fs::temp_directory_path() / "save_set_aside_test";
  fs::remove_all(root);
  const fs::path save = root / "E000/5451/00000001/Slot1", aside = root / "E000/5451/Rewriting/00000001/Slot1";
  std::error_code ec;
  Check(SaveSetAside::Aside(save) == aside, "where a save waits");

  const auto start = [&](const char* text) {
    fs::remove_all(root);
    Write(save, text);
  };
  {
    start("one");
    SaveSetAside a(&RemoveAll, true);
    Check(a.SetAside(save, Closed, Nothing, ec) == SaveSetAside::Move::kAside && !fs::exists(save) && Read(aside) == "one", "set aside");
    Check(a.PutBack(save, Closed, Nothing, ec) == SaveSetAside::Back::kNone, "not put back while this run writes it");
    Write(save, "two");
    Check(a.Closed(save) == SaveSetAside::Close::kDropped && Read(save) == "two" && !fs::exists(aside), "written: the old one goes");
    Check(a.Closed(save) == SaveSetAside::Close::kNone && a.PutBack(save, Closed, Nothing, ec) == SaveSetAside::Back::kNone, "and that is all");
    Check(a.SetAside(root / "E000/5451/00000001/None", Closed, Nothing, ec) == SaveSetAside::Move::kMissing, "no such save");
  }
  for (int step = 0; step < 3; ++step) {  // the run ends in the middle of the write
    start("one");
    {
      SaveSetAside a(&RemoveAll, true);
      a.SetAside(save, Closed, Nothing, ec);
      if (step > 0) fs::create_directories(save);
      if (step > 1) Write(save, "tw");
    }
    SaveSetAside b(&RemoveAll, true);
    Check(b.PutBack(save, [] { return true; }, Nothing, ec) == SaveSetAside::Back::kNone, "a package open: left alone");
    Check(b.PutBack(save, Closed, Nothing, ec) == SaveSetAside::Back::kBack && Read(save) == "one" && !fs::exists(aside), "an unfinished write: the old one is back");
  }
  for (int shape = 0; shape < 3; ++shape) {  // closed with nothing written
    start("one");
    SaveSetAside a(&RemoveAll, true);
    a.SetAside(save, Closed, Nothing, ec);
    fs::create_directories(save);
    if (shape > 0) Write(save, "");
    if (shape > 1) Write(save, "a picture", SaveSetAside::kThumbnail);
    Check(a.Closed(save) == SaveSetAside::Close::kKept && Read(aside) == "one", "closed empty: the old one stays");
    if (shape == 0) {
      Check(a.SetAside(save, Closed, Nothing, ec) == SaveSetAside::Move::kStillAside && Read(aside) == "one" && !fs::exists(save), "written again: the good one still waits");
      Write(save, "three");
      Check(a.Closed(save) == SaveSetAside::Close::kDropped && Read(save) == "three" && !fs::exists(aside), "and goes when there is data");
      continue;
    }
    SaveSetAside b(&RemoveAll, true);
    Check(b.PutBack(save, Closed, Nothing, ec) == SaveSetAside::Back::kBack && Read(save) == "one", "and is back at the next start");
  }
  {
    start("one");
    SaveSetAside a(&RemoveAll, false);  // the key off
    a.SetAside(save, Closed, Nothing, ec);
    fs::create_directories(save);
    Check(a.Closed(save) == SaveSetAside::Close::kDropped && !fs::exists(aside), "the key off: dropped at the close, as before");
  }
  {
    start("one");
    { SaveSetAside a(&RemoveAll, true); a.SetAside(save, Closed, Nothing, ec); }
    SaveSetAside b(&RemoveAll, true);
    b.Deleted(save);
    Check(!fs::exists(aside), "a save deleted takes the one an earlier run left");
    start("one");
    b.SetAside(save, Closed, Nothing, ec);
    b.Deleted(save);
    Check(Read(aside) == "one", "but not the one this run set aside");
  }
  {
    int lost = 0, twice = 0;
    for (int round = 0; round < 40; ++round) {  // two threads look at one interrupted save
      start("one");
      { SaveSetAside a(&RemoveAll, true); a.SetAside(save, Closed, Nothing, ec); Write(save, "tw"); }
      SaveSetAside b(&RemoveAll, true);
      std::atomic<int> back{0}, ready{0};
      const auto look = [&] {
        std::error_code e;
        ++ready;
        while (ready < 2) std::this_thread::yield();
        back += b.PutBack(save, Closed, [] { std::this_thread::sleep_for(std::chrono::milliseconds(2)); }, e) == SaveSetAside::Back::kBack;
      };
      std::thread t1(look), t2(look);
      t1.join(), t2.join();
      lost += Read(save) != "one", twice += back != 1;
    }
    Check(!lost && !twice, "two threads look at one interrupted save: back once, 40 times");
    // Without the lock the same steps lose it (the finding): the second thread's look done before the first one's move.
    start("one");
    { SaveSetAside a(&RemoveAll, true); a.SetAside(save, Closed, Nothing, ec); Write(save, "tw"); }
    const bool second_saw = fs::exists(aside);
    fs::remove_all(save), fs::rename(aside, save);
    if (second_saw) fs::remove_all(save), fs::rename(aside, save, ec);
    Check(Read(save) == "none", "the same without a lock loses it");
  }
  fs::remove_all(root);

  const auto text = [](const char* path) {
    std::ifstream f(path, std::ios::binary);
    std::string s{std::istreambuf_iterator<char>(f), {}};
    std::erase(s, '\r');
    return s;
  };
  const std::string m = text("sdk/src/system/xam/content_manager.cpp");
  const auto count = [&](const std::string& what) {
    int n = 0;
    for (size_t at = 0; (at = m.find(what, at)) != std::string::npos; ++at) ++n;
    return n;
  };
  Check(count("FinishRewrite(path, name);") == 1 && count("FinishRewrite(path, data.file_name());") == 1, "a close and an unmount end a rewrite");
  Check(count("if (AtomicRewriteOn()) set_aside_.Deleted(package_path);") == 2, "both ways to delete a save say so");
  Check(count("set_aside_.PutBack(") == 1 && count("set_aside_.SetAside(") == 1 && !count("rewriting_"), "no other list of them");
  Check(count(std::string("kThumbnailFileName = \"") + SaveSetAside::kThumbnail + "\"") == 1, "the picture's name");
  std::printf(failed ? "save_set_aside_test: %d failed\n" : "save_set_aside_test: ok\n", failed);
  return failed != 0;
}
