#!/usr/bin/env python3
"""Port 2103: tools/deko3d_variant_cache.py makes a repeated pipeline of a list once, and its notes file (variant_keys.json) holds a digest of a variant's defines instead of their text.
A made-up vertex and pixel shader and a pairs file of eight lines, three of them different: the same variants as from the three alone; a notes file of the old form is read and brought to the new one;
distinct() keeps the order and tells two pipelines apart that differ in one constant.
  python tools/tests/variant_cache_repeats_test.py"""
import contextlib
import io
import json
import os
import sys
import tempfile

TOOLS = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, TOOLS)
import deko3d_variant_cache as t  # noqa: E402

GLSL = '#version 460\n#ifndef SPIRV_CROSS_CONSTANT_ID_900\n#define SPIRV_CROSS_CONSTANT_ID_900 0u\n#endif\n#ifndef SPIRV_CROSS_CONSTANT_ID_1350\n#define SPIRV_CROSS_CONSTANT_ID_1350 0u\n#endif\nvoid main() {}\n'
V, P = 'AAAAAAAAAAAAAAAA', 'BBBBBBBBBBBBBBBB'
LINE = 'vs %s ps %s ' % (V, P)
bad = 0


def check(name, ok, seen=''):
    global bad
    print('%-90s %s' % (name, 'ok' if ok else 'WRONG %s' % (seen,)))
    bad += not ok


def main():
    q = [(('a', 'b'), {1: 2, 3: 4}), (('a', 'b'), {3: 4, 1: 2}), (('a', 'b'), {1: 2, 3: 5}), (('b', 'a'), {1: 2, 3: 4}), (('a', 'b'), {1: 2, 3: 5})]
    have = set()
    check('distinct: the first of each, in their order', t.distinct(q, have) == [q[0], q[2], q[3]] and t.distinct(q, have) == [])
    with tempfile.TemporaryDirectory() as d:
        glsl = os.path.join(d, 'glsl')
        os.makedirs(glsl)
        for name in ('vs_%s.glsl' % V, 'ps_%s.glsl' % P):
            with open(os.path.join(glsl, name), 'w', newline='\n') as f:
                f.write(GLSL)
        t.ROOT = d
        os.makedirs(os.path.join(d, 'app', 'thirdparty'), exist_ok=True)
        notes = os.path.join(d, 'out', 'deko3d_shaders', 'variant_keys.json')

        def run(lines, out):
            with open(os.path.join(d, 'pairs.txt'), 'w') as f:
                f.write(''.join(LINE + l + '\n' for l in lines))
            sys.argv = ['x', '--glsl', glsl, '--variants', os.path.join(d, 'pairs.txt'), '--dry-run', '--export-variants', os.path.join(d, out)]
            said = io.StringIO()
            with contextlib.redirect_stdout(said):
                t.main()
            return open(os.path.join(d, out)).read()
        three = ['900=1', '1350=8', '900=1 1350=9']
        one = run(three, 'a.txt')
        many = run([three[i] for i in (0, 1, 0, 2, 2, 1, 0, 2)], 'b.txt')
        check('eight lines, three different: the variants of the three', one == many and one.count('\n') >= 3, (one, many))
        memo = json.load(open(notes))
        check('the notes hold no text of defines', memo and not any('#define' in k for k in memo), list(memo)[:2])
        # the old form: the same keys under the defines themselves; a wrong number shows that it is read
        texts = {t.hashlib.blake2b(x.encode(), digest_size=16).hexdigest(): x for x in
                 (''.join('#define SPIRV_CROSS_CONSTANT_ID_%s %su\n' % tuple(p.split('=')) for p in l.split(' ')[1].split(',')) if ' ' in l and l.split(' ')[1] else '' for l in one.splitlines())}
        old = {}
        for k, v in memo.items():
            head, _, h = k.rpartition('|')
            old[head + '|' + texts.get(h, '#define X\n')] = v
        check('every variant of the test is known by its defines', len(old) == len(memo), (len(old), len(memo)))
        json.dump(old, open(notes, 'w'))
        fnv, calls = t.fnv1a64, []
        t.fnv1a64 = lambda b: calls.append(1) or fnv(b)
        try:
            again = run(three, 'c.txt')
        finally:
            t.fnv1a64 = fnv
        check('a notes file of the old form: read (only the export counts again), the same variants', again == one and len(calls) == one.count('\n'), len(calls))
        check('.. and brought to the new form', not any('#define SPIRV' in k for k in json.load(open(notes))))
    print('variant_cache_repeats_test: ' + ('all ok' if not bad else 'FAILED'))
    return 1 if bad else 0


if __name__ == '__main__':
    sys.exit(main())
