// Port 990 (2026-12-26): sdk/src/core/guest_memory_switch.cpp against a pretend kernel, on the PC: a page that a view lacks is
// mapped at its first access, waited for or refused, and never faulted on for ever. After clos2-nx's
// sdk/tests/guest_memory_shortage_test.cpp (jetstrike94, GPL-3.0), with Enslaved-NX's case (0xD401 for a page in use).
//
//   python tools/tests/guest_memory_holes_test.py          (it cuts the file before the TLB test, which is ARM assembly)
//   python tools/tests/guest_memory_holes_test.py --old    the same with the key off (switch_gm_heal_holes = false), to see
//                                                          the endless faults the port is about: its failures are expected
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <mutex>
#include <random>
#include <set>
#include <vector>

typedef uint32_t Result;
typedef uint32_t Handle;
typedef uint32_t u32;
typedef uint64_t u64;
typedef int32_t s32;
typedef uint8_t u8;
struct VirtmemReservation { int x; };
struct MemoryInfo { u64 addr, size; u32 type, attr, perm, ipc, dev, pad; };
#define R_SUCCEEDED(r) ((r) == 0)
#define R_FAILED(r) ((r) != 0)
enum { Perm_R = 1, Perm_Rw = 3, MemType_Unmapped = 0, INVALID_HANDLE = 0, CUR_PROCESS_HANDLE = 0xFFFF8001 };

namespace fake {
std::map<u64, u64> pages;     // what the kernel has in the window: its page -> the shadow page behind it
std::set<u64> busy;           // shadow pages in use (an IPC call, a device map): no map takes them, 0xD401
int short_for = 0;            // the next n maps answer 0xCE01
int short_after = -1;         // after n good maps every map answers 0xCE01
bool never = false;           // every map answers 0xCE01
int unmap_short_for = 0;      // the next n unmaps answer 0xCE01
int alias_stays_for = 0;      // port 1301: the next n code aliases do not come down
int frees = 0;                // port 1301: backings given back
u64 keep_lo = 0, keep_hi = 0; // port 1300: the reservation there is while the window is looked for
bool no_room = false;         // port 1300: nothing is found while there is one
int finds = 0;
u64 now_ns = 1000000000;
int sleeps = 0, maps = 0, unmaps = 0;
void reset() {
  busy.clear();
  short_for = unmap_short_for = 0;
  short_after = -1;
  never = false;
  sleeps = maps = unmaps = 0;
}
}  // namespace fake

// Port 2510: how the program was started, and a kernel that does not take the pseudo-handle for a map (a console's).
namespace fake {
Handle loader = 7;            // the loader's process handle, 0 without one
bool nso = false;
u64 program = 0;
bool refuses_pseudo = false;
int ipc_fails = 0;            // 1: no session, 2: the request is refused, 3: no handle comes with it
int sessions = 0, open = 0;   // made, and not closed yet
Handle last = 0;              // the handle of the last map asked for
bool taken(Handle h) { last = h; return h == loader || h == 9 || (h == CUR_PROCESS_HANDLE && !refuses_pseudo); }
}  // namespace fake
static Handle envGetOwnProcessHandle() { return fake::loader; }
static bool envIsNso() { return fake::nso; }
struct HipcMetadata { u32 type, num_copy_handles; };
struct HipcRequest { Handle* copy_handles; };
struct HipcParsedRequest { HipcMetadata meta; HipcRequest data; };
static HipcMetadata g_message;
static Handle g_copied[1];
static HipcRequest FakeRequest(HipcMetadata m) { g_message = m; return {g_copied}; }
#define hipcMakeRequestInline(base, ...) FakeRequest((HipcMetadata){__VA_ARGS__})
static HipcParsedRequest hipcParseRequest(void*) {  // the kernel makes a real handle of the copied pseudo-handle
  if (g_copied[0] == CUR_PROCESS_HANDLE) g_copied[0] = 9;
  return {g_message, {g_copied}};
}
struct Thread { void (*run)(void*); void* arg; bool started, done; };
static Thread* g_thread = nullptr;
static bool g_client_open = false;
static Result svcCreateSession(Handle* server, Handle* client, bool, u64) {
  if (fake::ipc_fails == 1) return 0xE001;
  ++fake::sessions, fake::open += 2, g_client_open = true;
  *server = 20, *client = 21;
  return 0;
}
static Result svcCloseHandle(Handle h) { --fake::open; if (h == 21) g_client_open = false; return 0; }
static Result svcReplyAndReceive(int32_t*, const Handle*, int32_t n, Handle, u64 timeout) {
  if (timeout == ~0ull) std::abort();                   // never without an end
  return n && (g_client_open && !fake::ipc_fails) ? 0 : n && fake::ipc_fails == 3 ? 0 : 0xF601;
}
static Result threadCreate(Thread* t, void (*run)(void*), void* arg, void*, size_t, int, int) { *t = {run, arg}; g_thread = t; return 0; }
static Result threadStart(Thread* t) { t->started = true; return 0; }
static Result svcSendSyncRequest(Handle) {
  if (fake::ipc_fails == 2) return 0xF601;
  if (fake::ipc_fails == 3) g_message.num_copy_handles = 0;
  g_thread->run(g_thread->arg);
  g_thread->done = true;
  return 0;
}
static Result threadWaitForExit(Thread* t) {
  if (!t->done) { if (g_client_open) std::abort(); t->run(t->arg); }  // the session open: it would wait on
  return 0;
}
static Result threadClose(Thread*) { return 0; }
static void virtmemLock() {}
static void virtmemUnlock() {}
static u8* g_fake_tls = nullptr;  // port 1300: the main thread's local page while the window is looked for
static void* armGetTls() { static thread_local int me; return g_fake_tls ? static_cast<void*>(g_fake_tls) : &me; }
enum { InfoType_AslrRegionAddress = 12, InfoType_AslrRegionSize = 13, InfoType_ProgramId = 18 };
static Result svcGetInfo(u64* out, u32 type, Handle, u64) {
  if (type == InfoType_ProgramId) { *out = fake::program; return 0; }  // port 2510
  *out = type == InfoType_AslrRegionAddress ? 0x8000000ull : 0x7FF8000000ull;  // a 39-bit address space
  return 0;
}
static u64 armGetSystemTick() { return fake::now_ns += 1000; }
static u64 armTicksToNs(u64 t) { return t; }
static u64 g_next = 0x4000000000ull;
static void* virtmemFindAslr(size_t size, size_t) {
  ++fake::finds;
  if (fake::keep_hi && fake::no_room) return nullptr;
  if (fake::keep_hi > g_next && fake::keep_lo < g_next + size) g_next = fake::keep_hi;
  const u64 a = g_next;
  g_next += size + 0x1000000;
  return reinterpret_cast<void*>(a);
}
static void* virtmemFindCodeMemory(size_t size, size_t) {  // real memory: RexGmZero writes there (left to the process's end)
  void* const p = std::calloc(size + 0x1000, 1);
  return reinterpret_cast<void*>((reinterpret_cast<u64>(p) + 0xFFF) & ~0xFFFull);
}
static VirtmemReservation* virtmemAddReservation(void* at, size_t size) {
  static VirtmemReservation window, keep_out;
  if (size <= 0x40000000) return &window;
  fake::keep_lo = reinterpret_cast<u64>(at);
  fake::keep_hi = fake::keep_lo + size;
  return &keep_out;
}
static void virtmemRemoveReservation(VirtmemReservation*) { fake::keep_lo = fake::keep_hi = 0; }
static Result svcMapProcessCodeMemory(Handle, u64, u64, u64) { return 0; }
static Result svcUnmapProcessCodeMemory(Handle, u64, u64, u64) {
  if (fake::alias_stays_for > 0) { --fake::alias_stays_for; return 0xD401; }
  return 0;
}
// The shadow's takes permissions; a view's pages do not (the console's ProcessMem state).
static Result svcSetProcessMemoryPermission(Handle, u64 a, u64, u32) {
  return a >= 0x4000000000ull && a < g_next ? 0xD401 : 0;
}
static void svcSleepThread(int64_t ns) { ++fake::sleeps; fake::now_ns += u64(ns); }
static Result svcQueryMemory(MemoryInfo* mi, u32*, u64 a) {
  *mi = {};
  mi->type = fake::pages.count(a & ~0xFFFull) ? 0x10 : MemType_Unmapped;
  return 0;
}
static Result svcMapProcessMemory(void* dst, Handle from, u64 src, u64 len) {
  if (!fake::taken(from)) return 0xE401;                                     // port 2510: before anything else
  if (src >> 48) return 0xDC01;  // no address of a program (this host's own have up to 47 bits): refused before any memory is looked at
  if (src >= 0x4000000000ull && src < g_next && !fake::pages.count(src)) {  // nothing is mapped there
    if (from != CUR_PROCESS_HANDLE) return 0xD401;
    std::printf("the emulator ends here: a map from a page that is not mapped\n");  // (Ryujinx, F109 of 31 December 2026)
    std::fflush(stdout);
    std::_Exit(3);
  }
  ++fake::maps;
  if (fake::never) return 0xCE01;
  if (fake::short_for > 0) { --fake::short_for; return 0xCE01; }
  if (fake::short_after == 0) return 0xCE01;
  const u64 d = reinterpret_cast<u64>(dst);
  for (u64 p = 0; p < len; p += 0x1000)  // all or nothing, as the kernel
    if (fake::pages.count(d + p) || fake::busy.count(src + p)) return 0xD401;
  for (u64 p = 0; p < len; p += 0x1000) fake::pages[d + p] = src + p;
  if (fake::short_after > 0) --fake::short_after;
  return 0;
}
static Result svcUnmapProcessMemory(void* dst, Handle from, u64, u64 len) {
  if (!fake::taken(from)) return 0xE401;
  ++fake::unmaps;
  if (fake::unmap_short_for > 0) { --fake::unmap_short_for; return 0xCE01; }
  const u64 d = reinterpret_cast<u64>(dst);
  for (u64 p = 0; p < len; p += 0x1000)
    if (!fake::pages.count(d + p)) return 0xD401;
  for (u64 p = 0; p < len; p += 0x1000) fake::pages.erase(d + p);
  return 0;
}
#ifdef _WIN32
#include <malloc.h>
static void* memalign(size_t a, size_t n) { return _aligned_malloc(n, a); }
static void CountedFree(void* p) { fake::frees += p != nullptr; _aligned_free(p); }
#else
static void CountedFree(void* p) { fake::frees += p != nullptr; std::free(p); }
#endif
#define free CountedFree
namespace fake {
size_t largest = 0;     // port 2431: the heap's largest free piece (0: any size), and what is left of it all
size_t left = 0;
int asked_for = 0;      // the pressure callback's calls; at the tenth there is memory again
bool gives_back = false;
}  // namespace fake
static void* FakeMemalign(size_t a, size_t n) {
  if (fake::largest) {
    if (n > fake::largest || n > fake::left) return nullptr;
    fake::left -= n;
  }
  return memalign(a, n);
}
#define memalign FakeMemalign

#include "guest_memory_cut.inc"

static int g_failed = 0;
#define CHECK(x) \
  do { if (!(x)) { ++g_failed; std::printf("  FAILED line %d: %s\n", __LINE__, #x); } } while (0)

enum Outcome { kThere, kThroughShadow, kEnded, kForEver, kNotAccessible };
static u32 g_why = 0;

// HandleSwitchException's order for one access: again until the page is there. `atomic`: an access that rex_decode.h does not
// know. kForEver: still faulting after 200,000 tries (the freeze). page_faults: the page is there and faults all the same.
static Outcome Access(u64 a, bool atomic = false, bool page_faults = false) {
  for (int i = 0; i < 200000; ++i) {
    fake::now_ns += 10000;  // a fault's way through the kernel
    if (fake::pages.count(a & ~0xFFFull) && !page_faults) return kThere;
    g_why = 0;
    const RexGmFault f = RexGmFaultInResult(a, &g_why);
    if (f == REX_GM_FAULT_RETRY) continue;
    if (f == REX_GM_FAULT_REFUSED) {  // ServeRefusedFault
      if (g_why != REX_GM_ERR_OUT_OF_BLOCKS) {
        if (!atomic) { CHECK(RexGmShadowFor(a) != nullptr); return kThroughShadow; }
        if (RexGmRefusedWait(a)) continue;
      }
      return kEnded;
    }
    size_t len = 0x1000;
    RexGmAccess acc = REX_GM_NONE;
    if (!RexGmQueryProtect(reinterpret_cast<u8*>(a), &len, &acc) || acc != REX_GM_WRITE) return kNotAccessible;
    // "accessible": the SDK's handler answers "handled" and the access is made again
  }
  return kForEver;
}

// Port 2510: which handle the maps name, and when the views are filled, by how the program was started and what the kernel takes.
static int Handles() {
  constexpr size_t kView = 0x20000000;
  struct Case {
    const char* name;
    Handle loader; bool nso; u64 program; bool refuses; int ipc_fails; bool key;
    uint32_t asked;     // RexGmPseudoHandleResult
    bool made;          // a handle of our own
    bool eager;
    bool works;         // the game's memory is there
  };
  constexpr uint32_t kNot = 0xFFFFFFFFu;
  constexpr u64 kTitle = 0x05D6EA1333487000ull;
  const Case cases[] = {
      {"with a loader (every console start so far)", 7, false, kTitle, true, 0, true, kNot, false, false, true},
      {"a forwarder: a loader's handle too", 7, true, kTitle, true, 0, true, kNot, false, false, true},
      {"an NRO in an emulator that takes the pseudo-handle", 0, true, 0, false, 0, true, 0xDC01, false, true, true},
      {"an NRO in an emulator that refuses it", 0, true, 0, true, 0, true, 0xE401, true, true, true},
      {"an installed title on a console", 0, true, kTitle, true, 0, true, 0xE401, true, false, true},
      {"an installed title in an emulator that takes it", 0, true, kTitle, false, 0, true, 0xDC01, false, true, true},
      {"no session to be had", 0, true, kTitle, true, 1, true, 0xE401, false, true, false},
      {"the request refused", 0, true, kTitle, true, 2, true, 0xE401, false, true, false},
      {"no handle in the request", 0, true, kTitle, true, 3, true, 0xE401, false, true, false},
      {"the key off", 0, true, kTitle, true, 0, false, kNot, false, true, false},
  };
  for (const Case& c : cases) {
    fake::reset();
    fake::pages.clear();
    fake::loader = c.loader, fake::nso = c.nso, fake::program = c.program, fake::refuses_pseudo = c.refuses;
    fake::ipc_fails = c.ipc_fails, fake::sessions = fake::open = 0;
    g_self_handle = INVALID_HANDLE, g_self_handle_rc = g_pseudo_handle_rc = kNot, g_faults_without_loader = false;  // a new process
    g_copied[0] = 0;
    const int failed = g_failed;
    RexGmSetSelfHandle(c.key);
    u8* const base = RexGmInit(0x40000000);
    CHECK(base && fake::pages.empty());                          // the question leaves nothing behind
    CHECK(RexGmPseudoHandleResult() == c.asked);
    CHECK(RexGmSelfHandleResult() == (c.made ? 0u : c.asked == 0xE401 ? RexGmSelfHandleResult() : kNot));
    CHECK((g_self_handle == 9) == c.made && (c.made || c.asked != 0xE401 || RexGmSelfHandleResult() != 0));
    CHECK(RexGmEagerViews() == c.eager);
    CHECK(fake::open == 0 && fake::sessions == int(c.asked == 0xE401 && c.ipc_fails != 1));
    RexGmAddView(base, 0, kView);
    RexGmAddView(base + kView, 0, kView);
    CHECK(RexGmCommit(0x400000, 0x400000, REX_GM_WRITE));
    CHECK(fake::pages.size() == (c.eager && c.works ? 2048u : 0u));  // both views at once, or none yet
    const u64 at = reinterpret_cast<u64>(base) + 0x400010;
    if (c.works) {
      CHECK(Access(at) == kThere && Access(at + kView) == kThere);
      CHECK(fake::last == (c.loader ? c.loader : c.made ? 9u : u32(CUR_PROCESS_HANDLE)));
    }
    std::printf("  %s: %s\n", c.name, g_failed == failed ? "ok" : "FAILED");
    RexGmShutdown();
  }
  return g_failed;
}

int main(int argc, char** argv) {
  if (argc > 1 && std::strcmp(argv[1], "handles") == 0) {  // port 2510 (self_handle_test.py)
    RexGmSetHealHoles(true, 0);
    return Handles() != 0;
  }
  const bool heal = !(argc > 1 && std::strcmp(argv[1], "old") == 0);
  constexpr size_t kView = 0x20000000;
  RexGmSetHealHoles(heal, 0);
  // Port 1300: the search would find the window right over the thread-local region; it ends up behind the span.
  g_fake_tls = reinterpret_cast<u8*>(g_next + 0x10000);
  u8* const base = RexGmInit(0x40000000);
  {
    uint64_t tls = 0, lo = 0, hi = 0;
    CHECK(RexGmTlsSpan(&tls, &lo, &hi) == 1 && tls == reinterpret_cast<u64>(g_fake_tls));
    CHECK(lo == tls - (64ull << 30) && hi == tls + (64ull << 30) && reinterpret_cast<u64>(base) >= hi);
    CHECK(fake::finds == 1 && fake::keep_hi == 0 && (reinterpret_cast<u64>(base) & 0x1FFFFF) == 0);
  }
  g_fake_tls = nullptr;
  RexGmAddView(base, 0, kView);
  RexGmAddView(base + kView, 0, kView);  // the same memory a second time
  const auto at = [&](size_t off) { return reinterpret_cast<u64>(base) + off; };
  const auto shadow_of = [&](size_t off) { return reinterpret_cast<u64>(RexGmShadowFor(at(off))); };
  const auto fresh = [&](size_t off) { fake::reset(); CHECK(RexGmCommit(off, 0x400000, REX_GM_WRITE)); };
  const auto mapped_of = [&](size_t off) {
    size_t n = 0;
    for (size_t p = 0; p < 0x400000; p += 0x1000) n += fake::pages.count(at(off + p));
    return n;
  };
  // Every page of the window has the right memory behind it, and RexGmMappedBytes counts what is there.
  const auto consistent = [&] {
    bool ok = true;
    for (const auto& [page, behind] : fake::pages) {
      const u64 want = reinterpret_cast<u64>(RexGmShadowFor(page));
      if (behind != 1 && behind != want) ok = false;
    }
    return ok;
  };
  const auto step = [](const char* s) { std::printf("%s\n", s); };

  step("1 nothing wrong: one map, no wait");
  fresh(0);
  CHECK(Access(at(0x1234)) == kThere);
  CHECK(fake::maps == 1 && fake::sleeps == 0 && mapped_of(0) == 1024);

  step("2 out of blocks for a moment: it waits, then goes on");
  fresh(0x400000);
  fake::short_for = 7;
  CHECK(Access(at(0x400010)) == kThere);
  CHECK(fake::sleeps == 7 && mapped_of(0x400000) == 1024);

  step("3 out of blocks for good: it ends with the reason after 5 s; the blocks back, it goes on");
  fresh(0x800000);
  fake::never = true;
  { const u64 t0 = fake::now_ns; CHECK(Access(at(0x800010)) == kEnded); CHECK(g_why == 0xCE01);
    CHECK(fake::now_ns - t0 > 4900000000ull && fake::now_ns - t0 < 5200000000ull); }
  fake::reset();
  CHECK(Access(at(0x800010)) == kThere);

  step("4 part of the range is there already (0xD401, port 56's case): the rest goes in page by page");
  fresh(0xC00000);
  fake::pages[at(0xC05000)] = shadow_of(0xC05000);
  fake::pages[at(0xC06000)] = shadow_of(0xC06000);
  CHECK(Access(at(0xC00010)) == kThere);
  CHECK(fake::sleeps == 0 && mapped_of(0xC00000) == 1024);

  step("5 the same, and the blocks run out for good meanwhile; then they are back");
  fresh(0x1000000);
  fake::pages[at(0x1005000)] = shadow_of(0x1005000);
  fake::short_after = 100;
  CHECK(Access(at(0x1300000)) == kEnded);
  CHECK(g_why == 0xCE01);
  fake::reset();
  CHECK(Access(at(0x1300000)) == kThere);
  CHECK(Access(at(0x13FF000)) == kThere);

  step("6 noted as in the view, the kernel does not have it: mapped again, with the right memory behind it");
  fresh(0);
  fake::pages.erase(at(0x3000));
  CHECK(Access(at(0x3FFC)) == kThere);
  CHECK(fake::pages[at(0x3000)] == shadow_of(0x3000));

  step("7 a page of the source in use (Enslaved-NX's freeze): through the shadow meanwhile, mapped once it is free");
  fresh(0x1400000);
  fake::busy.insert(shadow_of(0x1407000));
  CHECK(Access(at(0x1407010)) == kThroughShadow);
  CHECK(mapped_of(0x1400000) == 1023);
  CHECK(Access(at(0x1408010)) == kThere);
  CHECK(Access(at(0x1407010)) == kThroughShadow);
  { const u64 t0 = fake::now_ns; CHECK(Access(at(0x1407010), true) == kEnded);  // an atomic access: 5 s, then the report
    CHECK(g_why == 0xD401); CHECK(fake::now_ns - t0 > 4900000000ull && fake::now_ns - t0 < 6500000000ull); }
  fake::busy.clear();
  CHECK(Access(at(0x1407010), true) == kThere);
  CHECK(mapped_of(0x1400000) == 1024);

  step("8 the second view; a watched page stays out, and comes back when the watch goes");
  fresh(0);
  CHECK(Access(at(kView + 0x1234)) == kThere);
  CHECK(fake::pages[at(kView + 0x3000)] == shadow_of(0x3000));
  CHECK(RexGmProtect(base + 0x7000, 0x1000, REX_GM_READ, nullptr));
  CHECK(!fake::pages.count(at(0x7000)));
  CHECK(!RexGmFaultIn(at(0x7008)));
  CHECK(Access(at(0x7008)) == kNotAccessible);
  CHECK(RexGmProtect(base + 0x7000, 0x1000, REX_GM_WRITE, nullptr));
  CHECK(fake::pages.count(at(0x7000)) == 1);

  step("9 a page watched before its chunk enters, while the blocks are short: only that page stays out");
  fresh(0x1800000);
  CHECK(RexGmProtect(base + 0x1809000, 0x1000, REX_GM_READ, nullptr));
  fake::short_for = 3;
  CHECK(Access(at(0x1800010)) == kThere);
  CHECK(!fake::pages.count(at(0x1809000)) && fake::pages.count(at(0x180A000)) && fake::sleeps == 3);

  step("10 a watch taken off when the page cannot be mapped: the watch is gone all the same, the page comes at its access");
  fresh(0x1C00000);
  CHECK(Access(at(0x1C00010)) == kThere);
  CHECK(RexGmProtect(base + 0x1C02000, 0x3000, REX_GM_READ, nullptr));
  fake::busy.insert(shadow_of(0x1C03000));
  CHECK(RexGmProtect(base + 0x1C02000, 0x3000, REX_GM_WRITE, nullptr));
  CHECK(fake::pages.count(at(0x1C02000)) && !fake::pages.count(at(0x1C03000)) && fake::pages.count(at(0x1C04000)));
  fake::busy.clear();
  CHECK(Access(at(0x1C03000)) == kThere);

  step("11 a watch set while the kernel is out of blocks: waited for; set on a page that is missing: it stays out");
  fake::unmap_short_for = 4;
  CHECK(RexGmProtect(base + 0x1C06000, 0x2000, REX_GM_READ, nullptr));
  CHECK(!fake::pages.count(at(0x1C06000)) && !fake::pages.count(at(0x1C07000)) && fake::sleeps == 3);  // (port 1488: the call for both pages is the first of the four)
  fake::pages.erase(at(0x1C09000));
  CHECK(RexGmProtect(base + 0x1C09000, 0x1000, REX_GM_READ, nullptr));
  CHECK(Access(at(0x1C09010)) == kNotAccessible);
  CHECK(RexGmProtect(base + 0x1C09000, 0x1000, REX_GM_WRITE, nullptr));
  CHECK(Access(at(0x1C09010)) == kThere);

  step("12 a page that is there and faults all the same: another thread's map is no error, 64 times running is");
  fresh(0);
  u32 why = 0;
  CHECK(RexGmFaultInResult(at(0x9000), &why) == REX_GM_FAULT_OTHER && why == 0);
  CHECK(Access(at(0x9000), false, true) == kThroughShadow);
  CHECK(g_why == REX_GM_ERR_STUCK);
  CHECK(Access(at(0xA000), true, true) == kEnded);
  fake::now_ns += 1000000000;
  CHECK(RexGmFaultInResult(at(0x9000), &why) == REX_GM_FAULT_OTHER);

  step("13 the test key's holes: every page comes back at its access");
  RexGmSetHealHoles(heal, 1);
  fresh(0x2000000);
  CHECK(Access(at(0x2001000)) == kThere);
  const size_t holes = 1024 - mapped_of(0x2000000);
  CHECK(holes == 64);
  for (size_t p = 0; p < 0x400000; p += 0x1000) CHECK(Access(at(0x2000000 + p)) == kThere);
  CHECK(mapped_of(0x2000000) == 1024);
  RexGmSetHealHoles(heal, 0);

  step("14 port 993: a large commit gets its memory at the first touch, 4 MB at a time, and reads as committed before");
  {
    fake::reset();
    RexGmSetHealHoles(true, 0);
    CHECK(!RexGmAnyLazy(0, 0x40000000));
    RexGmSetLazyCommit(0x2000000);
    const size_t before = RexGmCommittedBytes();
    CHECK(RexGmCommit(0x3000000, 0x1000000, REX_GM_WRITE) && RexGmCommittedBytes() == before + 0x1000000);  // 16 MB: at once
    CHECK(RexGmCommit(0x3E00000, 0x8000000, REX_GM_WRITE));  // 128 MB, the first 2 of them backed above
    CHECK(RexGmCommittedBytes() == before + 0x1000000 && RexGmAnyLazy(0x5000000, 1));
    CHECK(RexGmIsCommitted(at(0x9000000)));
    size_t len = 0x1000;
    RexGmAccess acc = REX_GM_NONE;
    CHECK(RexGmQueryProtect(base + 0x9000000, &len, &acc) && acc == REX_GM_WRITE);
    CHECK(!RexGmFaultIn(at(0x9000000)));  // a look-ahead's guess backs nothing
    CHECK(Access(at(0x9000010)) == kThere && RexGmCommittedBytes() == before + 0x1400000);
    CHECK(Access(at(0x93FF000)) == kThere && RexGmCommittedBytes() == before + 0x1400000);
    CHECK(Access(at(kView + 0x9001000)) == kThere && RexGmCommittedBytes() == before + 0x1400000);
    CHECK(Access(at(0x3E00000)) == kThere && RexGmCommittedBytes() == before + 0x1400000);
    CHECK(Access(at(0x4000000)) == kThere && RexGmCommittedBytes() == before + 0x1800000);
    CHECK(RexGmProtect(base + 0xA000000, 0x1000, REX_GM_NONE, nullptr));  // a page without access stays without
    CHECK(Access(at(0xA001000)) == kThere && !fake::pages.count(at(0xA000000)));
    CHECK(Access(at(0xA000000)) == kNotAccessible);
    CHECK(RexGmShadowFor(at(0xB000000)) != nullptr && RexGmCommittedBytes() == before + 0x2000000);
    CHECK(RexGmCommit(0x5000000, 0x10000, REX_GM_WRITE) && RexGmCommittedBytes() == before + 0x2000000);  // a part again
    CHECK(RexGmAnyLazy(0x5000000, 0x10000));
    CHECK(RexGmZero(0x3E00000, 0x8000000) && RexGmCommittedBytes() == before + 0x2000000);
    fake::never = true;
    CHECK(Access(at(0x6000000)) == kEnded);  // no blocks for the view's map
    fake::reset();
    CHECK(Access(at(0x6000000)) == kThere);
    CHECK(!RexGmFaultIn(at(0xC000000)) && Access(at(0xC000000)) == kNotAccessible);  // behind its end
    RexGmSetLazyCommit(0);
  }

  step("port 1301: a code alias that stays: its backing is not given back");
  {
    uint64_t bytes = 0;
    CHECK(RexGmKeptBackings(&bytes) == 0 && bytes == 0);
    fake::reset();
    CHECK(RexGmCommit(0x18000000, 0x200000, REX_GM_WRITE));
    fake::frees = 0;
    fake::alias_stays_for = 1;
    RexGmDecommit(0x18000000, 0x200000);
    CHECK(RexGmKeptBackings(&bytes) == 1 && bytes == 0x200000 && fake::frees == 0);
    CHECK(RexGmCommit(0x18000000, 0x200000, REX_GM_WRITE));
    RexGmDecommit(0x18000000, 0x200000);
    CHECK(RexGmKeptBackings(&bytes) == 1 && fake::frees == 1);
  }

  step("15 port 1488: random ranges watched, taken away and given back, over the borders of chunks and views, page by page against a model");
  for (const bool runs : {true, false}) {  // switch_gm_protect_runs
    if (!heal) break;
    RexGmSetProtectRuns(runs);
    fake::reset();
    constexpr size_t kFirst = 0x10000000, kSpan = 0x1000000, kStep = 0x1000, kPages = kSpan / kStep;  // 16 MB in both views, at the borders of 2 MB chunks
    std::mt19937_64 rng(1488);
    std::vector<int> want(2 * kPages, REX_GM_WRITE);
    std::vector<char> in_view(2 * 8, 0);
    const auto address = [&](size_t page) { return page < kPages ? kFirst + page * kStep : kView + kFirst + (page - kPages) * kStep; };
    size_t wrong = 0, ranges = 0;
    const auto look = [&] {
      for (size_t page = 0; page < 2 * kPages; ++page) {
        const bool there = in_view[page / 512] && want[page] == REX_GM_WRITE;
        const auto it = fake::pages.find(at(address(page)));
        wrong += (it != fake::pages.end()) != there;
        if (it != fake::pages.end() && page % 37 == 0) wrong += it->second != reinterpret_cast<u64>(RexGmShadowFor(at(address(page))));
      }
    };
    for (size_t chunk : {0, 1, 3, 4, 6, 7}) CHECK(RexGmCommit(kFirst + chunk * 0x200000, 0x200000, REX_GM_WRITE));
    for (int round = 0; round < 1500; ++round) {
      const size_t half = rng() % 2 * kPages, a = rng() % kPages, n = std::min<size_t>(kPages - a, 1 + (rng() % 3 ? rng() % 40 : rng() % 2000));
      const RexGmAccess to = std::array{REX_GM_NONE, REX_GM_READ, REX_GM_WRITE, REX_GM_WRITE}[rng() % 4];
      if (rng() % 16 == 0) fake::unmap_short_for = 1 + rng() % 3;
      if (rng() % 8 == 0) {  // a first touch, where the page has full access and its chunk is committed
        const size_t page = half + a, chunk = a / 512;
        const bool committed = chunk != 2 && chunk != 5;
        const Outcome got = Access(at(address(page)) + 8);
        wrong += got != (committed && want[page] == REX_GM_WRITE ? kThere : kNotAccessible);
        if (committed && want[page] == REX_GM_WRITE) in_view[page / 512] = 1;
      }
      RexGmAccess old = REX_GM_NONE;
      wrong += !RexGmProtect(base + address(half + a), n * kStep, to, &old) || old != want[half + a];
      for (size_t page = a; page < a + n; ++page) want[half + page] = to;
      ++ranges;
      size_t length = kSpan;
      RexGmAccess now = REX_GM_NONE;
      wrong += !RexGmQueryProtect(base + address(half + a), &length, &now);
      const auto reads = [&](size_t page) { return page / 512 % 8 == 2 || page / 512 % 8 == 5 ? int(REX_GM_NONE) : want[page]; };
      wrong += now != reads(half + a);
      if (round % 8 == 0) look();
    }
    look();
    std::printf("  %s: %zu ranges, %d maps and %d unmaps asked of the kernel, %zu wrong\n", runs ? "by runs" : "by pages", ranges, fake::maps, fake::unmaps, wrong);
    CHECK(wrong == 0);
    CHECK(RexGmProtect(base + kFirst, kSpan, REX_GM_WRITE, nullptr) && RexGmProtect(base + kView + kFirst, kSpan, REX_GM_WRITE, nullptr));
    fake::reset();  // 1 MB in one chunk, given back and taken again: a call each, or one a page
    CHECK(Access(at(kFirst + 0x10)) == kThere);
    const int maps = fake::maps;
    CHECK(RexGmProtect(base + kFirst, 0x100000, REX_GM_NONE, nullptr) && RexGmProtect(base + kFirst, 0x100000, REX_GM_WRITE, nullptr));
    std::printf("  1 MB: %d unmaps, %d maps\n", fake::unmaps, fake::maps - maps);
    if (argc < 3) CHECK(fake::unmaps == (runs ? 1 : 256) && fake::maps - maps == (runs ? 1 : 256));
    CHECK(RexGmDecommit(kFirst, kSpan));
  }
  RexGmSetProtectRuns(true);

  // Port 2431: a heap in pieces, then an empty one.
  {
    fake::reset();
    RexGmSetPressureCallback([] {
      if (++fake::asked_for == 10 && fake::gives_back) fake::left = 0x1000000;
    });
    const auto figures = [](int which) {
      uint64_t f[3];
      RexGmCommitFallbacks(&f[0], &f[1], &f[2]);
      return f[which];
    };
    const size_t before = RexGmCommittedBytes();
    fake::largest = 0x100000, fake::left = 0x10000000;  // 256 MB free, no MB of them in one piece
    CHECK(RexGmCommit(0x18010000, 0x20000, REX_GM_WRITE) && RexGmCommittedBytes() == before + 0x20000 && figures(0) == 1);
    CHECK(Access(at(0x18010010)) == kThere && Access(at(kView + 0x1802FFF0)) == kThere);
    CHECK(RexGmCommit(0x18000000, 0x200000, REX_GM_WRITE) && RexGmCommittedBytes() == before + 0x200000);  // the rest of it, around that
    RexGmSetCommitFallback(false);
    CHECK(!RexGmCommit(0x18200000, 0x10000, REX_GM_WRITE) && RexGmCommittedBytes() == before + 0x200000 && fake::asked_for == 0);
    RexGmSetCommitFallback(true);
    fake::left = 0x40000;  // the 64 KB around a first touch, 4 MB refused
    CHECK(RexGmCommitTouched(0x18400000, 0x400000, 0x18512340) && RexGmShadowFor(at(0x18512340)) != nullptr);
    CHECK(RexGmCommittedBytes() == before + 0x210000 && Access(at(0x18512340)) == kThere);
    fake::left = 0, fake::gives_back = true;
    CHECK(RexGmCommit(0x18200000, 0x10000, REX_GM_WRITE) && fake::asked_for == 10 && fake::sleeps == 10 && figures(1) == 1);
    fake::left = 0, fake::gives_back = false, fake::sleeps = 0;
    CHECK(!RexGmCommit(0x18A00000, 0x10000, REX_GM_WRITE) && fake::sleeps == 60 && figures(2) == 1);
    CHECK(!RexGmCommit(0x18A00000, 0x10000, REX_GM_WRITE) && fake::sleeps == 61);  // soon after: no such wait again
    fake::largest = 0;
    CHECK(RexGmCommit(0x18A00000, 0x10000, REX_GM_WRITE));
    CHECK(RexGmDecommit(0x18000000, 0x1000000) && RexGmCommittedBytes() == before);
    RexGmSetPressureCallback(nullptr);
    fake::reset();
  }

  CHECK(consistent());
  CHECK(!RexGmFaultIn(at(0x3FFFF000)));  // never committed
  uint64_t left = 0, healed = 0, refused = 0, stuck = 0;
  RexGmHoles(&left, &healed, &refused, &stuck);
  std::printf("left out %llu, healed %llu, refused %llu, stuck %llu\n", (unsigned long long)left, (unsigned long long)healed,
              (unsigned long long)refused, (unsigned long long)stuck);
  // Port 1300: no room outside the span: the window is found without it, and says so.
  RexGmShutdown();
  fake::pages.clear();
  g_fake_tls = reinterpret_cast<u8*>(g_next + 0x10000);
  fake::no_room = true;
  fake::finds = 0;
  CHECK(RexGmInit(0x40000000) != nullptr && fake::finds == 2);
  { uint64_t tls, lo, hi; CHECK(RexGmTlsSpan(&tls, &lo, &hi) == 2); }
  std::printf(g_failed ? "%d checks FAILED\n" : "all checks passed\n", g_failed);
  return g_failed != 0;
}
