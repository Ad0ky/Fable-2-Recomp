"""Port 2434 (fc4-nx, 2026-12-30): failures that are said. Every read of a game file (NtReadFile, its async reader, NtReadFileScatter) goes past
the check, before its status is changed to PENDING; the file's end and a success are no failure (the rule cut from the source and run). The
kernel's refusal of a lock is wrapped at the link and written by the function the crash report has."""
import os
import re
import subprocess
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))


def read(path):
    return open(ROOT + '/' + path, encoding='utf-8').read().replace('\r\n', '\n')


def reads_checked(io):
    """The reads whose status is not looked at right behind them."""
    out = []
    io = re.sub(r'(?m)^\s*//.*$', '', io)  # (two reads stand there as comments)
    for m in re.finditer(r'(?:result = |const X_STATUS result = )(?:r\.)?file->(Read|ReadScatter)\(', io):
        rest = io[m.end():m.end() + 1500]
        at, pending = rest.find('if (ReadFailed(result))'), rest.find('X_STATUS_PENDING')
        out.append((m[1], at >= 0 and (pending < 0 or at < pending)))
    return out


def main():
    bad = 0

    def check(ok, what):
        nonlocal bad
        if not ok:
            bad += 1
            print('WRONG:', what)

    io = read('sdk/src/kernel/xboxkrnl/xboxkrnl_io.cpp')
    found = reads_checked(io)
    check(len(found) == 3 and all(ok for _, ok in found), 'the reads: %s' % found)
    without = re.sub(r'if \(ReadFailed\(result\)\) \[\[unlikely\]\]\n\s+NoteReadFailure\(\*file, result, from', 'NoteNothing(*file, result, from', io)
    check(without != io and not all(ok for _, ok in reads_checked(without)), 'planted: a read not looked at is found')
    types = read('sdk/include/rex/system/xtypes.h')
    rule = io[io.index('constexpr bool ReadFailed('):]
    rule = rule[:rule.index('\n}\n') + 3]
    defines = '\n'.join(l for l in types.split('\n') if re.match(r'#define (XSUCCEEDED|XFAILED|X_STATUS_(SUCCESS|PENDING|END_OF_FILE|UNSUCCESSFUL|INVALID_HANDLE))\b', l))
    program = '#include <cstdint>\nusing X_STATUS = uint32_t;\n%s\n%s\nstatic_assert(!ReadFailed(X_STATUS_SUCCESS) && !ReadFailed(X_STATUS_PENDING) && ' \
              '!ReadFailed(X_STATUS_END_OF_FILE) && ReadFailed(X_STATUS_UNSUCCESSFUL) && ReadFailed(X_STATUS_INVALID_HANDLE));\nint main() {}\n' % (defines, rule)
    with tempfile.TemporaryDirectory() as d:
        open(d + '/t.cpp', 'w', encoding='utf-8').write(program)
        check(subprocess.run(['clang++', '-std=c++20', '-fsyntax-only', d + '/t.cpp']).returncode == 0, 'what a failure is')
    perf = read('sdk/src/ui/switch_perf.cpp')
    body = perf[perf.index('Result __wrap_svcArbitrateLock('):]
    body = body[:body.index('\n}\n')]
    check('--wrap=svcArbitrateLock' in read('sdk/cmake/rexglue_switch.cmake'), 'the link')
    check(body.index('__real_svcArbitrateLock(owner, lock, self)') < body.index('R_SUCCEEDED(rc)') < body.index('RexSwitchCrashLog(') and body.rstrip().endswith('return rc;'),
          'the call first, the report only for a refusal, the result handed on')
    check('Module_Kernel, 59' in body, 'not while the process ends')
    print('ALL OK' if not bad else '%d WRONG' % bad)
    return bad != 0


if __name__ == '__main__':
    sys.exit(main())
