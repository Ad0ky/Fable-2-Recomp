#!/usr/bin/env python3
"""Port 2102: tools/codegen_batch9.py where the memory does not hold the processes. A rule that ran out of memory was taken back with a note, and the tree came out without it (PGR3: i1225; PGR4: i5312 and
what stood behind it, then a broken pipe). Now nothing is written and the step starts once more with half the processes; one process alone takes the rule back, as before.
A made-up tree of eight copies, and rules of its own: one that marks every copy, one that runs out of memory where the process holds only a part of them, one whose process ends without a word.
  python tools/tests/codegen_batch9_room_test.py"""
import os
import sys
import tempfile

TOOLS = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, TOOLS)
import codegen_batch9 as step  # noqa: E402

RULES = '''import os
def _mark(root, word):
    n = 0
    for p in HOT(root):
        s = open(p, encoding='utf-8', newline='').read(); n += 1
        with open(p, 'w', encoding='utf-8', newline='') as f: f.write(s + '// ' + word + '\\n')
    print('%s: %d places' % (word, n))
def i1_mark(root): _mark(root, 'one')
def i2_no_room(root, least=LEAST):
    if len(HOT(root)) < least: raise MemoryError()
    _mark(root, 'two')
def i3_gone(root, least=LEAST):
    if len(HOT(root)) < least: os._exit(7)
    _mark(root, 'three')
def i4_never(root): raise MemoryError()
'''
G = 2**30
bad = 0


def check(name, ok, seen=''):
    global bad
    print('%-96s %s' % (name, 'ok' if ok else 'WRONG %s' % (seen,)))
    bad += not ok


def main():
    with tempfile.TemporaryDirectory() as d:
        gen = os.path.join(d, 'app', 'generated')
        os.makedirs(os.path.join(gen, 'hot'))
        for i in range(8):
            with open(os.path.join(gen, 'hot', 'n_8200000%d.h' % i), 'w', newline='') as f:
                f.write('// a copy\n')
        with open(os.path.join(gen, 'renut_pch.h'), 'w', newline='') as f:
            f.write('#pragma once\n')

        def run(names, least, jobs):
            m = os.path.join(d, 'rules%d' % least)
            with open(m + '.py', 'w') as f:
                f.write(RULES.replace('LEAST', str(least)))
            said = []
            files, failed, used = step.run_with_room(d, [(n, m, False) for n in names], jobs, said.append)
            texts = {b.decode() for p, b in files.items() if '/hot/' in p}
            return texts, len([p for p in files if '/hot/' in p]), failed, used, [s for s in said if 'too many' in s]
        r = run(['i1', 'i2'], 4, 4)
        check('no memory with four processes: once more with two, every rule in, each once', r[:4] == ({'// a copy\n// one\n// two\n'}, 8, [], 2) and len(r[4]) == 1, r)
        r = run(['i1', 'i3'], 8, 4)
        check('a process that is gone: with two, then with one', r[:4] == ({'// a copy\n// one\n// three\n'}, 8, [], 1) and len(r[4]) == 2, r)
        r = run(['i4', 'i1'], 1, 2)
        check('a rule that no memory holds: one process takes it back, the others are in', r[:4] == ({'// a copy\n// one\n'}, 8, ['i4'], 1), r)
        r = run(['i1', 'i2'], 1, 3)
        check('enough memory: as it was asked for', r[:4] == ({'// a copy\n// one\n// two\n'}, 8, [], 3) and not r[4], r)
        check('nothing is written by the run itself', all(open(os.path.join(gen, 'hot', f)).read() == '// a copy\n' for f in os.listdir(os.path.join(gen, 'hot'))))
        check('the size of a tree', step.tree_size(gen) == 8 * 10 + 13, step.tree_size(gen))
    want = {(12, 31, 0.24): 12, (12, 15.3, 0.24): 12, (12, 9, 0.24): 6, (12, 31, 1.0): 6, (12, 19, 1.0): 3, (12, 6, 1.0): 1, (12, 1, 1.0): 1}
    got = {k: step.jobs_by_memory(k[0], k[1] * G, k[2] * G) for k in want}
    check('fewer processes for a larger game (PGR4: 1.0 GB of code, 19 GB free: 3)', got == want, got)
    print('codegen_batch9_room_test: ' + ('all ok' if not bad else 'FAILED'))
    return 1 if bad else 0


if __name__ == '__main__':
    sys.exit(main())
