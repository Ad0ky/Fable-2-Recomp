// Port 2395: the guest's words around an address (sdk/include/rex/system/guest_words.h), and where the log asks for them.
//   clang++ -std=c++20 -O2 -I sdk/include tools/tests/guest_words_test.cpp && ./a.exe
#include <cstdio>
#include <fstream>
#include <iterator>
#include <string>

#include <rex/system/guest_words.h>

static int failed = 0;
#define CHECK(x) \
  do { if (!(x)) { std::printf("FAILED line %d: %s\n", __LINE__, #x); ++failed; } } while (0)

static std::string Text(const char* path) {
  std::ifstream f(path, std::ios::binary);
  return std::string(std::istreambuf_iterator<char>(f), {});
}

int main() {
  uint32_t asked_low = 0xFFFFFFFF, reads = 0;
  const auto in = [&](uint32_t from, uint32_t to) {
    return [=, &asked_low](uint32_t a) { asked_low = a < asked_low ? a : asked_low; return a >= from && a + 4 <= to; };
  };
  const auto read = [&](uint32_t a) { ++reads; return a * 0x11u; };
  using rex::system::GuestWordsAround;
  std::string w = GuestWordsAround(0x00400012, in(0, 0xFFFFFFFF), read);  // from the word it lies in
  CHECK(reads == 16 && w.size() == 16 * 9 + 2);
  CHECK(w.rfind(" 04400000 04400044 04400088 044000CC [04400110] 04400154", 0) == 0);
  // The edge of a mapping: the words past it are not read.
  reads = 0;
  w = GuestWordsAround(0x70050000, in(0x70010000, 0x70050000), read);
  CHECK(reads == 4 && w.find("[????????] ????????") != std::string::npos);
  // Nothing readable, small numbers and the address space's ends: no line, and nothing asked under 64 KB.
  reads = 0;
  CHECK(GuestWordsAround(0x165, in(0, 0xFFFFFFFF), read).empty() && GuestWordsAround(0, in(0, 0xFFFFFFFF), read).empty());
  CHECK(GuestWordsAround(0x82000000, in(0, 0), read).empty() && reads == 0);
  w = GuestWordsAround(0xFFFFFFFF, [](uint32_t) { return true; }, read);
  CHECK(reads == 5 && w.find("????????") != std::string::npos);  // four before and the last one
  asked_low = 0xFFFFFFFF;
  GuestWordsAround(0x10004, in(0, 0xFFFFFFFF), read);
  CHECK(asked_low == 0x10000);

  // The three stops of the game's own and the bad call go through it, before they stop.
  const std::string k = Text("sdk/src/kernel/xboxkrnl/xboxkrnl_debug.cpp"), d = Text("sdk/src/system/function_dispatcher.cpp");
  size_t at = 0, calls = 0;
  while ((at = k.find("LogGuestStop(fmt::format(", at)) != std::string::npos) {
    const size_t stop = k.find("rex::debug::Break();", at);
    CHECK(stop != std::string::npos && stop - at < 400);
    ++calls, ++at;
  }
  CHECK(calls == 3);
  at = d.find("static void InvalidFunctionTrap(");
  CHECK(d.find("LogGuestThread(\"[bad call]\", ctx, base);", at) < d.find("REX_FATAL(\"Call to invalid", at));
  CHECK(d.find("REXCVAR_GET(guest_stop_words)") != std::string::npos);

  if (!failed) std::printf("guest_words_test: all passed\n");
  return failed != 0;
}
