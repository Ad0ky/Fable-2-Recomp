#!/usr/bin/env python3
"""Ports 832 (pes13-nx) and 2510 (Transformers2ROTF-NX): the process handle of a program without a loader. Runs the tree's
guest_memory_switch.cpp against guest_memory_holes_test.cpp's pretend kernel, one start after another (a loader, a forwarder, an
NRO in two kinds of emulator, an installed title on a console and in an emulator, an IPC that fails, the key off), and then with
planted mistakes, each of which has to be found. Without a host C++ compiler only the text is looked at.

    python tools/tests/self_handle_test.py
"""
import os
import subprocess
import sys
import tempfile
from concurrent.futures import ThreadPoolExecutor

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import guest_memory_holes_test as holes  # noqa: E402

FAILS = []


def read(rel):
    return (holes.ROOT / rel).read_bytes().decode('utf-8').replace('\r\n', '\n')


def check(cond, what):
    if not cond:
        FAILS.append(what)


src = read('sdk/src/core/guest_memory_switch.cpp')
check('#ifndef REX_GM_SELF_HANDLE\n#define REX_GM_SELF_HANDLE 0\n#endif' in src, 'without asking: only as a build option')
# No unbounded wait: the server's wait has a timeout, and the client is closed before the thread is waited for.
check('svcReplyAndReceive(&idx, &ctx->server, 1, INVALID_HANDLE, kSelfHandleWaitNs)' in src, 'finite server wait')
check('UINT64_MAX' not in src[src.index('SelfHandleServerMain'):src.index('void InitSelfHandle')], 'no infinite wait in the server')
a = src.index('svcCloseHandle(client);  /* also when the send failed')
check(0 < src.index('threadWaitForExit(&t);', a) - a < 400, 'client closed before the join')
init = src[src.index('uint8_t* RexGmInit(size_t size) {'):]
init = init[:init.index('\n}\n')]
check(init.rindex('virtmemUnlock();') < init.index('ChooseHandle(s.base);') < init.index('g_base_fast.store'),
      'the handle is chosen with virtmemLock free and before anyone can map')
# Whoever asks "do faults reach the program?" asks the one place.
check('RexGmEagerViews()' in read('sdk/src/system/xmemory.cpp') and 'envGetOwnProcessHandle' not in read('sdk/src/system/xmemory.cpp'),
      'physical memory committed whole only where the views are filled at once')
check('<= own || RexGmEagerViews()) return 0xFFFFFFFEu;' in read('sdk/src/core/exception_handler_switch.cpp'), 'the self-test too')

MISTAKES = {
    'never asked': ('if (g_self_handle_on) ProbePseudoHandle(window);', ''),
    'asked with the key off': ('if (g_self_handle_on) ProbePseudoHandle(window);', 'ProbePseudoHandle(window);'),
    'asked from a page of ours (Ryujinx ends there)':
        ('svcMapProcessMemory(window, CUR_PROCESS_HANDLE, kNoProgramHasThis, kPageSize);', 'svcMapProcessMemory(window, CUR_PROCESS_HANDLE, reinterpret_cast<u64>(window), kPageSize);'),
    'made without need': ('if (REX_GM_SELF_HANDLE || refused) InitSelfHandle();', 'InitSelfHandle();'),
    'the handle not used': ('return g_self_handle != INVALID_HANDLE ? g_self_handle : CUR_PROCESS_HANDLE;', 'return CUR_PROCESS_HANDLE;'),
    'lazy views in every NSO (the peer\'s rule: an NRO in Ryujinx is one too)':
        ('rex::switchrt::IsInstalledTitle(envIsNso(), program), refused, g_self_handle != INVALID_HANDLE);', 'envIsNso(), true, true);'),
    'lazy views without a handle': ('refused, g_self_handle != INVALID_HANDLE);', 'refused, true);'),
    'views filled at once in a title': ('&& !g_faults_without_loader; }', '; }'),
    'a handle leaks': ('    svcCloseHandle(server);\n    if (R_SUCCEEDED(rc) && R_FAILED(ctx.rc))', '    if (R_SUCCEEDED(rc) && R_FAILED(ctx.rc))'),
}


def run(name):
    def plant(text):
        if name is None:
            return text
        old, new = MISTAKES[name]
        text = text.replace('\r\n', '\n')
        assert text.count(old) == 1, (name, text.count(old))
        return text.replace(old, new)
    with tempfile.TemporaryDirectory(prefix='self_handle_') as t:
        r = subprocess.run([str(holes.build(t, cxx, plant)), 'handles'], capture_output=True, text=True, timeout=120)
    return name, r.returncode, r.stdout


cxx = holes.compiler()
if cxx:
    with ThreadPoolExecutor(3) as pool:
        for name, code, out in pool.map(run, [None, *MISTAKES]):
            if name is None:
                check(code == 0 and out.count(': ok') == 10, 'the starts:\n' + out)
            else:
                check(code != 0, 'the planted mistake was not found: ' + name)
else:
    print('no host C++ compiler: only the text was looked at')
if FAILS:
    print('self_handle_test FAILED:')
    for f in FAILS:
        print('  -', f)
    sys.exit(1)
print('self_handle_test: ok')
