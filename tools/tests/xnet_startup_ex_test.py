#!/usr/bin/env python3
"""Port 2330: XNetStartupEx and XNetGetSystemLinkPort answer as the console does, and as before with xam_offline_answers off (the caller, r3's
first value): both cut out of sdk/src/kernel/xam/xam_net.cpp, and their exports.
Run: python tools/tests/xnet_startup_ex_test.py
"""
import os
import shutil
import subprocess
import sys
import tempfile

PATH = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__)))).replace('\\', '/') + '/sdk/src/kernel/xam/xam_net.cpp'
cxx = next((c for c in ('C:/devkitPro/msys2/clang64/bin/clang++.exe', shutil.which('clang++'), shutil.which('g++')) if c and os.path.isfile(c)), None)
if not cxx:
    print('xnet_startup_ex_test: no C++ compiler: not run')
    sys.exit(0)
text = open(PATH, encoding='utf-8').read()
start = text.index('u32 NetDll_XNetStartupEx_entry(')
code = text[start:text.index('u32 NetDll_XNetCleanup_entry(', start)]
fails = []
for name in ('XNetStartupEx', 'XNetGetSystemLinkPort'):
    if text.count(f'REX_EXPORT(__imp__NetDll_{name}, rex::kernel::xam::NetDll_{name}_entry)') != 1 or f'REX_EXPORT_STUB(__imp__NetDll_{name});' in text:
        fails.append(f'{name} is exported once, and no stub')

PROGRAM = r'''
#include <cstdint>
#include <cstdio>
using u32 = uint32_t;
struct XNetStartupParams { uint8_t size, more[12]; };
template <class T> using ppc_ptr_t = T *;
using mapped_u16 = uint16_t *;
bool g_on;
#define REXCVAR_GET(name) g_on
u32 g_caller = 0;
XNetStartupParams *g_params = nullptr;
u32 NetDll_XNetStartup_entry(u32 caller, XNetStartupParams *params) { g_caller = caller, g_params = params; return 0; }
%s
int main(int argc, char **) {
  g_on = argc < 2;
  XNetStartupParams p = {13, {}};
  uint16_t port = 7;
  const u32 started = NetDll_XNetStartupEx_entry(1, &p, 0x20449700), linked = NetDll_XNetGetSystemLinkPort_entry(1, &port);
  const u32 none = NetDll_XNetGetSystemLinkPort_entry(1, nullptr);
  std::printf("%%u %%u %%u %%u %%d %%u\n", started, linked, none, port, g_params == &p, g_caller);
}
'''
with tempfile.TemporaryDirectory() as d:
    open(d + '/t.cpp', 'w', encoding='utf-8').write(PROGRAM % code)
    env = dict(os.environ, PATH=os.path.dirname(cxx) + os.pathsep + os.environ['PATH'])
    subprocess.run([cxx, '-std=c++20', '-O1', '-w', '-static', '-o', d + '/t.exe', d + '/t.cpp'], check=True, env=env)
    for args, want in (([], '0 0 0 3074 1 1'), (['off'], '1 1 1 7 0 0')):
        got = subprocess.run([d + '/t.exe', *args], capture_output=True, text=True, env=env).stdout.strip()
        if got != want:
            fails.append(f'{args}: {got}, not {want}')
print('xnet_startup_ex_test:', '; '.join(fails) or 'ok')
sys.exit(1 if fails else 0)
