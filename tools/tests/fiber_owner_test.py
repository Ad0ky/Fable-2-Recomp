# Port 2439 (farcry3-nx, markaurel13, 2026-11-24): a thread's fiber destroyed by another thread leaves that thread's own current fiber
# alone, and a switch from a thread with none is refused: sdk/src/core/fiber_switch.cpp and fiber_win32.cpp.
#   python tools/tests/fiber_owner_test.py
# The Switch's file is compiled for this PC with its assembly left out and the register swap a function that notes what it was given;
# the Windows file as it is, on Windows. Then the same with the old lines put back: each has to be found.
import os
import subprocess
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
CLANG = os.environ.get('CLANGXX', 'clang++')

CVAR = r'''
#pragma once
extern bool g_guard;
#define REXCVAR_DEFINE_BOOL(name, value, group, text) \
  static_assert(value, "on by default");              \
  struct { int lifecycle(int) { return 0; } } g_##name##_def; static int g_##name##_set = g_##name##_def
#define REXCVAR_GET(name) g_guard
namespace rex::cvar { struct Lifecycle { static constexpr int kInitOnly = 0; }; }
'''
LOGGING = '#pragma once\nextern int g_refused;\n#define REXLOG_ERROR(...) ++g_refused\n'

MAIN = r'''
#include <cstdint>
#include <cstdio>
#include <thread>
#include <rex/thread/fiber.h>
bool g_guard = true;
int g_refused = 0;
using rex::thread::Fiber;
static int g_failed = 0;
#define CHECK(x) ((x) ? void() : (void)(std::printf("  line %d: %s\n", __LINE__, #x), ++g_failed))
#if REX_PLATFORM_SWITCH
static Fiber::Context *g_from, *g_to;
static int g_swaps = 0;
extern "C" void rex_fiber_swap(Fiber::Context *from, Fiber::Context *to) { g_from = from, g_to = to, ++g_swaps; }
extern "C" void rex_fiber_entry() {}
#else
static Fiber *g_home;
static int g_ran = 0;
static void Entry(void *) { ++g_ran; Fiber::SwitchTo(g_home); }
#endif
int main() {
  std::setvbuf(stdout, nullptr, _IONBF, 0);
  Fiber *const mine = Fiber::ConvertCurrentThread();
  Fiber *theirs = nullptr;
  std::thread([&] { theirs = Fiber::ConvertCurrentThread(); }).join();
  CHECK(mine && theirs && mine != theirs && Fiber::Current() == mine);
  theirs->Destroy();  // what ~XThread does on the thread that closes the handle last
  CHECK(Fiber::Current() == mine);
#if REX_PLATFORM_SWITCH
  Fiber *const other = Fiber::Create(65536, [](void *) {}, nullptr);
  Fiber::SwitchTo(other);
  CHECK(g_swaps == 1 && reinterpret_cast<uintptr_t>(g_from) > 65536 && g_to != g_from && Fiber::Current() == other);
  Fiber::SwitchTo(mine);
  CHECK(g_swaps == 2 && Fiber::Current() == mine);
  other->Destroy();  // a fiber that is not running
  CHECK(Fiber::Current() == mine);
  mine->Destroy();
  CHECK(Fiber::Current() == nullptr);
  Fiber *const later = Fiber::Create(65536, [](void *) {}, nullptr);
  Fiber::SwitchTo(later);  // from a thread with no fiber
  CHECK(g_swaps == 2 && g_refused == 1 && Fiber::Current() == nullptr);
  // The key off: as before the port.
  g_guard = false;
  std::thread([&] { theirs = Fiber::ConvertCurrentThread(); }).join();
  Fiber::ConvertCurrentThread();
  theirs->Destroy();
  CHECK(Fiber::Current() == nullptr);
#else
  g_home = mine;
  Fiber *const other = Fiber::Create(65536, Entry, nullptr);
  Fiber::SwitchTo(other);
  CHECK(g_ran == 1);
  other->Destroy();
  mine->Destroy();
  CHECK(Fiber::Current() == nullptr);
#endif
  return g_failed != 0;
}
'''


def run(source, switch):
    with tempfile.TemporaryDirectory() as d:
        os.makedirs(os.path.join(d, 'rex/thread'))
        w = lambda n, t: open(os.path.join(d, n), 'w', encoding='utf-8').write(t)
        w('rex/platform.h', '#pragma once\n#define REX_PLATFORM_SWITCH %d\n#define REX_PLATFORM_WIN32 %d\n#define REX_PLATFORM_LINUX 0\n'
          '#define REX_PLATFORM_MAC 0\n' % (switch, not switch))
        w('rex/cvar.h', CVAR)
        w('rex/logging.h', LOGGING)
        w('rex/thread/fiber.h', open(os.path.join(ROOT, 'sdk/include/rex/thread/fiber.h'), encoding='utf-8').read())
        w('fiber.cpp', source)
        w('main.cpp', MAIN)
        exe = os.path.join(d, 't.exe')
        subprocess.run([CLANG, '-std=c++20', '-O1', '-static', '-w', '-I', d] + (['-D__asm__(...)='] if switch else []) +
                       [os.path.join(d, 'main.cpp'), os.path.join(d, 'fiber.cpp'), '-o', exe], check=True)
        p = subprocess.run([exe], capture_output=True, text=True, timeout=60)
        return p.returncode, p.stdout


def owners():
    text = open(os.path.join(ROOT, 'sdk/src/kernel/crt/threading.cpp'), encoding='utf-8', newline='').read().replace('\r\n', '\n')
    convert = text[text.index('u32 ConvertFiberToThread_impl('):text.index('u32 ConvertThreadToFiber_entry(')]
    delete = text[text.index('void DeleteFiber_entry('):text.index('void SwitchToFiber_entry(')]

    def wrong(convert, delete):
        """Each host fiber's end over the calls a game can make: (what, how often destroyed, destroyed while it ran)."""
        c = convert[:convert.index('info->host_fiber->Destroy();')].rsplit('if (', 1)[1]
        d = delete[:delete.rindex('info->host_fiber->Destroy();')].rsplit('if (', 1)[1]
        own_only, kept_after = 'info->host_fiber == thread->main_fiber()' in c, 'set_main_fiber(nullptr)' in convert[convert.index('->Destroy();'):convert.index('UnregisterFiber')]
        spares_threads = '!info->is_thread_fiber' in d
        bad = []
        for current_is_own in (True, False):  # ConvertFiberToThread, or DeleteFiber of the running fiber
            own = created = 0
            if not own_only or current_is_own:
                own, created = own + current_is_own, created + (not current_is_own)
            main_left = not (kept_after and (current_is_own or not own_only)) if own_only else False
            own += main_left  # ~XThread
            if created or own != 1:
                bad.append('converted on %s fiber: own destroyed %d times, the running one %d' % ('its own' if current_is_own else 'a created', own, created))
        own = (not spares_threads) + 1  # DeleteFiber of a thread's fiber that is not running, then ~XThread
        if own != 1:
            bad.append('DeleteFiber of a thread\'s own fiber: destroyed %d times' % own)
        return bad

    failed = 0
    now = wrong(convert, delete)
    print('threading.cpp: %s' % (now or 'ok'))
    failed += bool(now)
    for what, a, b, where in (
            ('any fiber destroyed', ' && info->host_fiber == thread->main_fiber()', '', 0),
            ('a thread\'s own deleted', ' && !info->is_thread_fiber', '', 1),
            ('the destroyed one kept', 'thread->set_main_fiber(nullptr);', '', 0)):
        parts = [convert, delete]
        if parts[where].count(a) != 1:
            print('planted, not placed:', what)
            failed += 1
            continue
        parts[where] = parts[where].replace(a, b)
        found = wrong(*parts)
        print('  planted (%s): %s' % (what, 'found' if found else 'NOT FOUND'))
        failed += not found
    return failed


def main():
    read = lambda n: open(os.path.join(ROOT, 'sdk/src/core', n), encoding='utf-8', newline='').read().replace('\r\n', '\n')
    cases = [('fiber_switch.cpp', True, [
        ('another thread\'s fiber clears this one\'s', 'if (tls_current_ == this) {', 'if (is_thread_fiber_) {'),
        ('a switch from nowhere', 'if (!from && target && ', 'if (!from && !target && ')])]
    if sys.platform == 'win32':
        cases.append(('fiber_win32.cpp', False, [
            ('another thread\'s fiber clears this one\'s', 'if (tls_current_ == this) {', 'if (is_thread_fiber_) {')]))
    failed = 0
    for name, switch, planted in cases:
        text = read(name)
        rc, out = run(text, switch)
        print('%s: %s' % (name, 'ok' if rc == 0 else 'WRONG\n' + out))
        failed += rc != 0
        for what, a, b in planted:
            if text.count(a) != 1:
                print('planted, not placed:', what)
                failed += 1
                continue
            rc, out = run(text.replace(a, b), switch)
            print('  planted (%s): %s' % (what, 'found' if rc else 'NOT FOUND'))
            failed += rc == 0
    # Port 2441: who destroys a host fiber (sdk/src/kernel/crt/threading.cpp, ~XThread): run as a model of the calls' text.
    failed += owners()
    print('FAILED' if failed else 'ALL OK')
    return failed != 0


if __name__ == '__main__':
    sys.exit(main())
