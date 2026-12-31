# Port 2256 (2026-12-31): no global lock of the base is made by a call that a constructor runs. Zero is an unlocked libnx Mutex, RMutex, CondVar and
# RwLock; with link-time optimisation the files' constructors run in another order, and one that comes behind a thread's start takes the lock from
# under it (the profiler's did, in Sonic Unleashed's recording build). A lock inside an object made at run time may be made by its init call.
#   python tools/tests/zero_locks_test.py
import pathlib
import re
import sys

ROOT = pathlib.Path(__file__).resolve().parents[2]
CALL = re.compile(r'\b(?:mutexInit|rmutexInit|condvarInit|rwlockInit)\s*\(\s*&\s*(?:::)?(?:\w+::)*(g_\w+|s_\w+)\s*\)')


def found(text):
    text = re.sub(r'//[^\n]*|/\*.*?\*/', '', text, flags=re.S)
    return [m.group(1) for m in CALL.finditer(text)]


def main():
    assert found('struct A { A() { mutexInit(&g_lock); } } g_a;') == ['g_lock']
    assert found('void F() { condvarInit(&detail::g_ready); }') == ['g_ready']
    assert not found('// mutexInit(&g_lock);\nMutex g_lock;\nvoid F(X *x) { mutexInit(&x->lock); }')
    files, bad = 0, []
    for folder in ('app/src', 'sdk/src', 'sdk/include', 'app/thirdparty/plume'):
        for path in sorted((ROOT / folder).rglob('*')):
            if path.suffix not in ('.c', '.cpp', '.h', '.inl', '.hpp', '.cc'):
                continue
            files += 1
            bad += [f'{path.relative_to(ROOT).as_posix()}: {name}' for name in found(path.read_text(encoding='utf-8', errors='replace'))]
    assert files > 300, files
    for line in bad:
        print('a global lock made by a call:', line)
    print(f'zero_locks_test: {files} files,', 'FAIL' if bad else 'ok')
    return 1 if bad else 0


if __name__ == '__main__':
    sys.exit(main())
