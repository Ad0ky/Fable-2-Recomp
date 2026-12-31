// Port 2231 (fh2-recompiled, 2026-12-30): asking for another module's function again gives its thunk again. The real
// FunctionDispatcher::AllocateThunk (cut out of sdk/src/system/function_dispatcher.cpp) and ModuleTableInfo (of its header), with
// a pretend table. Build and run: python tools/tests/guest_thunk_reuse_test.py
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <mutex>
#include <unordered_map>
#include <vector>

using PPCFunc = void(int);
template <int N> void F(int) { static volatile int n; n = N; }

static bool guest_thunk_reuse = true;
#define REXCVAR_GET(k) (k)
static int g_errors = 0;
#define REXLOG_ERROR(...) ((void)++g_errors)

struct FunctionDispatcher {
#include "table_info_cut.inc"
  std::recursive_mutex dispatch_mutex_;
  std::vector<ModuleTableInfo> module_tables_;
  uint32_t entrypoint_code_base_ = 0;
  std::unordered_map<uint32_t, ::PPCFunc*> function_table_;
  bool refuse = false;
  ModuleTableInfo* FindModuleByAddress(uint32_t a) {
    for (auto& m : module_tables_)
      if (a >= m.code_base && a < m.thunk_limit) return &m;
    return nullptr;
  }
  bool SetFunction(uint32_t a, ::PPCFunc* f) {
    if (refuse) return false;
    function_table_[a] = f;
    return true;
  }
  uint32_t AllocateThunk(::PPCFunc* func, uint32_t caller_address);
  void Add(uint32_t base, uint32_t size) {
    module_tables_.push_back({.code_base = base, .code_size = size, .next_thunk_address = base + size, .thunk_limit = base + size + 0x10000});
  }
  void Remove(uint32_t base) {
    std::erase_if(module_tables_, [&](auto& m) { return m.code_base == base; });
    std::erase_if(function_table_, [&](auto& e) { return e.first >= base && e.first < base + 0x20000; });
  }
};
#include "allocate_thunk_cut.inc"

static int bad = 0;
#define CHECK(c) ((c) ? (void)0 : (void)(++bad, std::printf("FAIL line %d: %s\n", __LINE__, #c)))

int main() {
  constexpr uint32_t kGame = 0x82000000, kDll = 0x91000000, kSize = 0x1000;
  FunctionDispatcher d;
  d.Add(kGame, kSize);
  d.Add(kDll, kSize);
  d.entrypoint_code_base_ = kGame;

  // A film's worth of calls for the same three functions: three thunks, each its function's.
  const uint32_t a = d.AllocateThunk(F<1>, kGame + 0x10), b = d.AllocateThunk(F<2>, kGame + 0x20), c = d.AllocateThunk(F<3>, kGame + 0x20);
  CHECK(a == kGame + kSize && b == a + 4 && c == b + 4);
  for (int i = 0; i < 100000; ++i) {
    CHECK(d.AllocateThunk(F<1>, kGame + 4 * (i % 64)) == a);
    CHECK(d.AllocateThunk(F<2>, 0) == b);  // no caller: the game's own module
    CHECK(d.AllocateThunk(F<3>, kGame + 0x44) == c);
  }
  CHECK(d.function_table_.size() == 3 && d.function_table_[a] == F<1> && d.function_table_[b] == F<2> && d.function_table_[c] == F<3>);
  // Another caller's module has its own.
  const uint32_t e = d.AllocateThunk(F<1>, kDll + 8);
  CHECK(e == kDll + kSize && d.AllocateThunk(F<1>, kDll + 12) == e && d.AllocateThunk(F<1>, kGame) == a);
  // The module goes and comes back: nothing of the old one is remembered.
  d.Remove(kDll);
  CHECK(d.AllocateThunk(F<1>, kDll + 8) == 0 && g_errors == 1);
  d.Add(kDll, 0x2000);
  CHECK(d.AllocateThunk(F<2>, kDll + 8) == kDll + 0x2000 && d.AllocateThunk(F<1>, kDll + 8) == kDll + 0x2004);
  // A function that could not be set is not remembered, and its address is free again.
  d.refuse = true;
  CHECK(d.AllocateThunk(F<4>, kGame) == 0);
  d.refuse = false;
  const uint32_t f = d.AllocateThunk(F<4>, kGame);
  CHECK(f == c + 4 && d.function_table_[f] == F<4>);
  // The room is used up: the known ones are still given, a new one is 0.
  d.FindModuleByAddress(kGame)->next_thunk_address = d.FindModuleByAddress(kGame)->thunk_limit;
  CHECK(d.AllocateThunk(F<5>, kGame) == 0 && d.AllocateThunk(F<4>, kGame) == f);
  // The key off: a new one each time, and the end comes after 16,384.
  guest_thunk_reuse = false;
  FunctionDispatcher o;
  o.Add(kGame, kSize);
  uint32_t n = 0;
  while (o.AllocateThunk(F<1>, kGame) && n < 100000) ++n;
  CHECK(n == 16384);

  std::printf(bad ? "guest_thunk_reuse_test: %d failures\n" : "guest_thunk_reuse_test: ok\n", bad);
  return bad ? 1 : 0;
}
