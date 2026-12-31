"""Port 2230: builds and runs split_access_test.cpp on the PC with the real EmulateViaShadow and EndWatchForRead of
sdk/src/core/exception_handler_switch.cpp in it, checks that the handler uses their answers, and plants mistakes that must be
found. Needs a host C++ compiler (CXX, or clang++/g++); skipped without.
"""
import os
import pathlib
import shutil
import subprocess
import sys
import tempfile

ROOT = pathlib.Path(__file__).resolve().parents[2]
CORE = ROOT / 'sdk/src/core'
FAKE = '''#pragma once
#include <stdint.h>
typedef uint64_t u64; typedef uint32_t u32;
typedef union { u64 x; u32 w; } CpuRegister;
typedef union { unsigned char b[16]; double d; float s; } FpuRegister;
typedef struct { u32 error_desc; u32 pad[3]; CpuRegister cpu_gprs[29]; CpuRegister fp, lr, sp, pc; u64 padding;
  FpuRegister fpu_gprs[32]; u32 pstate, afsr0, afsr1, esr; CpuRegister far; } ThreadExceptionDump;
'''
PLANTED = [  # (file, right, wrong)
    ('rule', 'std::memcpy(out + first_bytes, second, second_bytes);', 'std::memcpy(out + first_bytes, first + first_bytes, second_bytes);'),
    ('rule', 'kSplitPage = 0x1000;', 'kSplitPage = 0x4000;'),
    ('rule', 'if (!a || !b) return false;', 'if (!a) return false;'),
    ('rule', 'address != at_address) {', 'address != at_address || true) {'),
    ('cut', 'split.Scatter(bytes);', ''),
    ('cut', '    ctx->pc.x += 4;\n    return true;\n  }\n  RexEmulate', '    return true;\n  }\n  RexEmulate'),
    ('cut', '!g_rex_serve_split_reads || !hook || !hook(far)', '!g_rex_serve_split_reads || !hook || (hook(far), false)'),
]


def cut(text, name):
    at = text.index(name)
    return text[at:text.index('\n}\n', at) + 3]


def main():
    handler = (CORE / 'exception_handler_switch.cpp').read_text('utf-8').replace('\r\n', '\n')
    body = handler[handler.index('[[noreturn]] void HandleSwitchException'):]
    served = body.index('access == REX_GM_READ && EmulateViaShadow(ctx)')
    ended = body.index('if (EndWatchForRead(far))')
    assert served < ended < body.index('RexGmFaultInResult(far, &map_failure)')
    assert body.count('unserved_read = g_rex_serve_split_reads && unserved.Stuck(pc, far);') == 1
    assert 'is_write || unserved_read ? a == REX_GM_WRITE : a != REX_GM_NONE' in body
    keys = (CORE / 'memory_switch.cpp').read_text('utf-8')
    assert 'REXCVAR_DEFINE_BOOL(switch_serve_split_reads, true' in keys
    assert 'g_rex_serve_split_reads = REXCVAR_GET(switch_serve_split_reads)' in keys
    cxx = os.environ.get('CXX') or shutil.which('clang++') or shutil.which('g++') or \
        next((p for p in (r'C:\devkitPro\msys2\clang64\bin\clang++.exe', r'C:\Program Files\LLVM\bin\clang++.exe') if os.path.exists(p)), None)
    if not cxx:
        print('SKIP: no host C++ compiler')
        return 0
    parts = {'rule': (CORE / 'split_access_rule.h').read_text('utf-8').replace('\r\n', '\n'),
             'cut': cut(handler, 'bool EmulateViaShadow(') + cut(handler, 'bool EndWatchForRead(')}

    def run(parts):
        with tempfile.TemporaryDirectory() as t:
            t = pathlib.Path(t)
            (t / 'switch.h').write_text(FAKE, 'utf-8')
            (t / 'rex_decode.h').write_text((CORE / 'rex_decode.h').read_text('utf-8'), 'utf-8')
            (t / 'split_access_rule.h').write_text(parts['rule'], 'utf-8')
            (t / 'handler_cut.inc').write_text(parts['cut'], 'utf-8')
            exe = t / 'test.exe'
            subprocess.run([cxx, '-std=c++20', '-O1', '-w', f'-I{t}', *(['-static'] if os.name == 'nt' else []),
                            str(pathlib.Path(__file__).with_suffix('.cpp')), '-o', str(exe)], check=True)
            return subprocess.run([str(exe)], capture_output=True, text=True, timeout=120)

    r = run(parts)
    print(r.stdout.strip()[-800:])
    if r.returncode:
        return 1
    for where, right, wrong in PLANTED:
        assert parts[where].count(right) == 1, right
        if run({**parts, where: parts[where].replace(right, wrong)}).returncode == 0:
            print('NOT FOUND, the planted mistake:', wrong or 'without ' + right)
            return 1
    print(f'{len(PLANTED)} planted mistakes found')
    return 0


if __name__ == '__main__':
    sys.exit(main())
