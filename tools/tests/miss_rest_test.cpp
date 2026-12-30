// tools/tests/miss_rest_test.cpp: port 2123, the miss census at rest (app/src/cpu/miss_census.cpp): from the start with RENUT_MISS_REST=1, awake for one
// recording, awake for the live list until told to rest; and the access macros do the same to the memory either way.
//   clang++ -std=c++23 -O2 -static -msse4.1 -Iapp/src -Isdk/thirdparty/simde tools/tests/miss_rest_test.cpp -o t.exe && t.exe     (writes and removes a folder miss_rest_test.tmp)
#include <cstdlib>
#include <filesystem>
namespace {
const struct Early {  // before miss_census.cpp's own start
  Early() {
    std::filesystem::remove_all("miss_rest_test.tmp");
    std::filesystem::create_directories("miss_rest_test.tmp/logs");
    std::filesystem::current_path("miss_rest_test.tmp");
    if (std::FILE* f = std::fopen("logs/miss_census.txt", "w")) std::fputs("an earlier run's\n", f), std::fclose(f);
#ifdef _WIN32
    _putenv("RENUT_MISS_REST=1");
#else
    setenv("RENUT_MISS_REST", "1", 1);
#endif
  }
} g_early;
}  // namespace
#define RENUT_MISS_CENSUS 1
#define RENUT_MISS_TRACE_ACCESSES (size_t(1) << 16)
#include <cstdint>
#include <cstddef>
typedef uint8_t u8; typedef uint16_t u16; typedef uint32_t u32; typedef uint64_t u64;
#define REX_GUEST_VOLATILE volatile
#define REX_PHYS_HOST_OFFSET(x) 0u
#include "cpu/miss_census.cpp"
#include <cstdio>
#include <cstring>
#include <string>
static int bad = 0;
static void Say(const char* what, bool ok) { bad += !ok; std::printf("%-100s %s\n", what, ok ? "ok" : "WRONG"); }
static void Touch(const char* f) { if (std::FILE* h = std::fopen(f, "w")) std::fclose(h); }
static std::string First(const char* f) { char b[64] = ""; if (std::FILE* h = std::fopen(f, "r")) { if (!std::fgets(b, sizeof(b), h)) b[0] = 0; std::fclose(h); } return b; }
template <class F> static bool Within5s(F f) { for (int i = 0; i < 500; ++i) { if (f()) return true; std::this_thread::sleep_for(std::chrono::milliseconds(10)); } return false; }
alignas(64) static uint8_t mem[1 << 20];
static uint8_t* const base = mem;
static RexMissSite load{__FILE__, 1};
static void Run(int n) { for (int i = 0; i < n; ++i) { const uint32_t ea = 0x10000u + uint32_t(i) * 64; RexMissHit(load, ea); RexMissLoaded(load, ea, ea + 64); } }
// one store of each kind and a load of each, through the macros: the bytes in memory and what the loads say
static bool Macros() {
  std::memset(mem, 0, 4096);
  const auto v = simde_mm_set1_epi8(0x5A);
  bool ok = true;
  for (int k = 0; k < 2; ++k) {  // twice: the second changes nothing in memory (silent)
    REX_STORE_U8(64, 0x12); REX_STORE_U16(66, 0x1234); REX_STORE_U32(68, 0x12345678u); REX_STORE_D_U64(64, 8, 0x1122334455667788ull);
    simde_mm_store_si128((simde__m128i*)REX_RAW_ADDR(80), v);
    ok &= REX_LOAD_U8(64) == 0x12 && REX_LOAD_U16(66) == 0x1234 && REX_LOAD_U32(68) == 0x12345678u && REX_LOAD_D_U64(64, 8) == 0x1122334455667788ull && mem[80] == 0x5A && mem[95] == 0x5A && mem[96] == 0;
  }
  return ok && mem[68] == 0x12 && mem[72] == 0x11;
}
int main() {
  Say("at rest from the start", !rex_miss_awake_() && Within5s([] { return First("logs/miss_state.txt") == "at rest\n"; }));
  Run(100000);
  RexMissPrefetch(0x4000); RexMissPrefetchFar(0x4000); RexMissDcbt(load, 0x4000);
  Say("at rest: nothing counted, no thread known", load.n == 0 && !load.registered && !AnySeen() && t_time.now == 0);
  Say("at rest: the macros load and store as they should (no site of this thread seen before)", Macros());
  Say("an earlier run's list was left alone", First("logs/miss_census.txt") == "an earlier run's\n");
  Touch("logs/miss_trace.go");
  Say("miss_trace.go: awake", Within5s([] { return rex_miss_awake_() && g_tracing.load() == 1; }));
  while (g_tracing.load()) Run(1000);
  Say("the recording is there, whole", std::filesystem::file_size("logs/miss_trace_1.bin") == (sizeof(Access) << 16) && std::filesystem::exists("logs/miss_trace_sites.txt"));
  Say("at rest again behind it, its list written", Within5s([] { return !rex_miss_awake_() && First("logs/miss_state.txt") == "at rest\n"; }) && First("logs/miss_census.txt").starts_with("# "));
  const uint64_t n = load.n;
  Run(1000);
  Say("and nothing counted since", n != 0 && load.n == n);
  Touch("logs/miss_start.go");
  Say("miss_start.go: awake", Within5s([] { return rex_miss_awake_(); }));
  Say("awake: the macros load and store the same", Macros());
  Touch("logs/miss_trace.go");
  Say("a second recording", Within5s([] { return g_tracing.load() == 2; }));
  while (g_tracing.load()) Run(1000);
  std::this_thread::sleep_for(std::chrono::milliseconds(700));
  Say("awake behind it still: miss_start.go holds until miss_rest.go", rex_miss_awake_() && std::filesystem::exists("logs/miss_trace_2.bin"));
  Touch("logs/miss_rest.go");
  Say("miss_rest.go: at rest", Within5s([] { return !rex_miss_awake_(); }));
  Say("every file asked for is gone", !std::filesystem::exists("logs/miss_trace.go") && !std::filesystem::exists("logs/miss_start.go") && !std::filesystem::exists("logs/miss_rest.go"));
  const auto time = [](int k) { const auto a = std::chrono::steady_clock::now(); Run(k); return std::chrono::duration<double, std::nano>(std::chrono::steady_clock::now() - a).count() / k; };
  const double rest = time(20000000);
  rex_miss_rest = false;
  std::printf("(a pointer load: %.2f ns at rest, %.1f ns in the model; told, not judged)\n", rest, time(1000000));
  std::puts(bad ? "FAIL" : "PASS");
  std::fflush(stdout);
  std::filesystem::current_path("..");
  std::error_code e; std::filesystem::remove_all("miss_rest_test.tmp", e);
  std::_Exit(bad != 0);  // (the watching thread is still there)
}
