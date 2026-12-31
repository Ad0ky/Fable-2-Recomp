// Port 2432 (2026-12-30): the smaller stacks a guest thread is tried with (sdk/src/core/smaller_stack_rule.h), and that the
// thread's creation asks for them only after the retries, with attributes made afresh.
//   clang++ -std=c++20 -O1 -I sdk/src/core tools/tests/smaller_stack_rule_test.cpp
#include <cstdio>
#include <fstream>
#include <iterator>
#include <string>

#include "smaller_stack_rule.h"

using rex::thread::SmallerStack;

template <class F>
static int Wrong(F smaller) {
  int wrong = 0;
  for (size_t bytes = 0; bytes <= size_t(64) << 20; bytes += 0x3000) {
    size_t at = bytes, steps = 0, least = bytes;
    while (const size_t next = smaller(at)) {
      wrong += next >= at || next < 0x100000 || (next & 0xFFFF) != 0;
      least = next, at = next;
      if (++steps > 8) { ++wrong; break; }
    }
    wrong += bytes > 0x100000 ? least != 0x100000 : steps != 0;  // down to 1 MB, never from less
  }
  return wrong;
}

int main() {
  int bad = 0;
  const auto check = [&](bool ok, const char* what) { if (!ok) std::printf("WRONG: %s\n", what), ++bad; };
  check(Wrong(SmallerStack) == 0, "each stack smaller than the last, whole 64 KB, ending at 1 MB");
  check(SmallerStack(16 << 20) == 8 << 20 && SmallerStack(0x100000) == 0 && SmallerStack(0x80000) == 0, "the steps");
  check(Wrong([](size_t b) -> size_t { return b > 0x100000 ? b / 2 : 0; }) > 0, "planted: half of any size");
  check(Wrong([](size_t b) -> size_t { return b >= 0x100000 ? 0x100000 : 0; }) > 0, "planted: 1 MB again and again");
  std::ifstream in("sdk/src/core/threading_posix.cpp", std::ios::binary);
  const std::string s((std::istreambuf_iterator<char>(in)), {});
  if (s.empty()) {
    std::printf("SKIP: not run from the repository's root: the use is not looked at\n");
  } else {
    const size_t last_try = s.find("the thread was created at attempt"), use = s.find("rex::thread::SmallerStack(");
    check(last_try != s.npos && use != s.npos && use > last_try, "asked for after the retries");
    check(use != s.npos && s.find("pthread_attr_init(&attr)", use) < s.find("created = create(nullptr)", use), "the attributes afresh: the refused stack's address is still in them");
  }
  std::printf(bad ? "%d checks FAILED\n" : "ALL OK\n", bad);
  return bad != 0;
}
