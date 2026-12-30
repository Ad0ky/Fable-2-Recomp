#!/usr/bin/env python3
"""Port 2106 (Project Gotham Racing 3, 29 December 2026): tools/deko3d_variant_predict.py Predictor.predict_free, booleans a game turns freely.
  - the group is found from the sample: booleans of which every two were seen in all four ways, four of them at least; one that follows from others is none;
  - each drawn record comes with one and with two of them turned; its other words stay;
  - no pixel shader variant twice (another vertex shader's record gives none), none the sample or the predictions have; a word the shader does not
    declare makes no variant of its own;
  - no more than the limit; a sample without such booleans gets nothing.
  python tools/tests/variant_predict_free_test.py
"""
import itertools
import os
import random
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
sys.path.insert(0, os.path.join(ROOT, 'tools'))
import deko3d_variant_predict as dvp  # noqa: E402

failures = 0


def check(cond, what):
    global failures
    if not cond:
        failures += 1
        print('FAIL:', what)


LIGHTS, BOTH, STATE = range(1148, 1154), (1130, 1131), 903      # BOTH: set where two lights are


class Stub(dvp.Predictor):
    def __init__(self):
        self.sample = set()

    def glsl(self, kind, h):      # the shader declares its booleans, 903 and 926, not 910
        return ''.join(f'#define SPIRV_CROSS_CONSTANT_ID_{c} 2u\n' for c in (STATE, 926, *BOTH, *LIGHTS))


rng = random.Random(3)
VS, VS2, PS = '1' * 16, '3' * 16, '2' * 16


def record(lights):
    return {926: 5, STATE: 7, **{c: lights >> i & 1 for i, c in enumerate(LIGHTS)}, **{c: int(lights >> 2 * i & 3 == 3) for i, c in enumerate(BOTH)}}


p = Stub()
sample = [((VS, PS), record(n)) for n in rng.sample(range(64), 24)] + [((VS, PS), {901: 1})]      # (a bare record: left alone)
group = p.free_group([x for x in sample if 926 in x[1]])
check(group == list(LIGHTS), f'the six lights, not the two that follow from them: {group}')

group, out = p.predict_free(sample, [])
key = lambda s: tuple(sorted(s.items()))
seen = {key(s) for _, s in sample}
check(out and all(key(s) not in seen for _, s, _ in out), 'none of the sample\'s own')
check(len({key(s) for _, s, _ in out}) == len(out), 'each once')
near = {key({**s, **{c: s[c] ^ 1 for c in which}}) for _, s in sample if 926 in s for n in (1, 2) for which in itertools.combinations(LIGHTS, n)}
check({key(s) for _, s, _ in out} == near - seen, 'one and two turned, all of them, the other words as they were')
one = {key({**s, c: s[c] ^ 1}) for _, s in sample if 926 in s for c in LIGHTS}
check(all((sc == 0.6) == (key(s) in one) for _, s, sc in out), 'one turned counts more than two')

again, more = p.predict_free(sample + [((VS2, PS), dict(s)) for _, s in sample], [])
check(len(more) == len(out), 'another vertex shader with the same pixel variants adds none')
_, more = p.predict_free(sample + [((VS, PS), {**s, 910: 1}) for _, s in sample if 926 in s], [])
check(len(more) == len(out), 'a word the pixel shader does not declare adds none')
_, more = p.predict_free(sample, [((VS, PS), s, 0.5) for _, s, _ in out[:10]])
check(len(more) == len(out) - 10, 'those predicted already are left out')
_, more = p.predict_free(sample, [], most=7)
check(len(more) == 7, 'the limit')
check(p.predict_free([((VS, PS), record(0)) for n in range(8)], []) == ([], []), 'no booleans turned: nothing')
few = [((VS, PS), {926: 5, 1148: n & 1, 1149: n >> 1 & 1, 1150: n >> 2}) for n in range(8)]
check(p.predict_free(few, []) == ([], []), 'three are too few')
print('variant_predict_free_test:', 'FAIL (%d)' % failures if failures else 'ok')
sys.exit(1 if failures else 0)
