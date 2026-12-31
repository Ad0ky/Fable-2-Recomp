#!/usr/bin/env python3
"""Port 2329: a uam that runs away is stopped by time or by memory and the cache goes on: tools/deko3d_variant_cache.py's run_uam with small
programs in uam's place (one that ends, one that fails, one that never ends, one that takes memory), and compile_one's answers.
Run: python tools/tests/uam_limits_test.py
"""
import os
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
import deko3d_variant_cache as cache  # noqa: E402

fails = []


def check(ok, what):
    if not ok:
        fails.append(what)


def program(text):
    return [sys.executable, '-c', text]


cache.UAM_TIMEOUT_S, cache.UAM_MAX_GB = 60.0, 4.0
check(cache.run_uam(program('import sys; print("out"); print("err", file=sys.stderr)'))[0] == 0, 'one that ends')
code, said = cache.run_uam(program('import sys; print("bad line 3"); sys.exit(2)'))
check(code == 2 and 'bad line 3' in said, f'one that fails: {code} {said}')
code, said = cache.run_uam(program('import time; print("x" * 300000); time.sleep(1.5)'))
check(code == 0 and len(said) == 300000, 'its whole text, over more than one wait')

cache.UAM_TIMEOUT_S = 1.5
t0 = time.monotonic()
code, said = cache.run_uam(program('import time; time.sleep(100)'))
check(code is None and said.startswith('stopped after') and time.monotonic() - t0 < 30, f'by time: {code} {said}')
cache.UAM_TIMEOUT_S, cache.UAM_MAX_GB = 60.0, 0.25
t0 = time.monotonic()
code, said = cache.run_uam(program('import time; b = bytearray(400 << 20); b[::4096] = bytes(len(b[::4096])); time.sleep(50)'))
check(code is None and time.monotonic() - t0 < 40, f'by memory: {code} {said}')
cache.UAM_TIMEOUT_S, cache.UAM_MAX_GB = 0.0, 0.0
check(cache.run_uam(program('import time; time.sleep(2)'))[0] == 0, 'no limits')

os.environ['UAM_TIMEOUT_S'], os.environ['UAM_MAX_GB'] = 'soon', '1.5'
check(cache._limit('UAM_TIMEOUT_S', 900.0) == 900.0 and cache._limit('UAM_MAX_GB', 4.0) == 1.5, 'the environment')

cache.UAM_TIMEOUT_S, cache.UAM_MAX_GB, cache.UAM = 1.5, 0.0, sys.executable  # (python knows no -s STAGE file: it fails and says so)
key, dksh, err = cache.compile_one((7, 'frag', b'void main() {}\n'))
check(key == 7 and dksh is None and err, f'compile_one: {key} {dksh} {err!r}')
print('uam_limits_test:', '; '.join(fails) or 'ok')
sys.exit(1 if fails else 0)
