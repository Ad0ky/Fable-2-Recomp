#!/usr/bin/env python3
"""Port 2128: tools/renut_ab_pairs.py counts a pair of an in-run A/B only when both halves drew the same picture.

A made run: target 7 saves 0.5 ms a frame of the main thread; the camera cuts between the halves of two of its pairs, and the lighter picture
stands in the 'on' half. Target 1 does nothing; target 9 has no pair of one picture. A pair shown again by a later report counts once.

Run: python tools/tests/renut_ab_pairs_test.py
"""
import contextlib
import io
import os
import random
import sys
import tempfile

sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
import renut_ab_pairs as tool  # noqa: E402


def half(main_ms, draws, render=0.4):
    text = f'30.00 fps, render thread {render:.3f} ms a frame, GPU 9.000 ms a frame (3 s), CPU 60.000 ms a frame (all threads), '
    if main_ms is not None:
        text += f'main thread {main_ms:.3f} ms a frame (the thread that calls Swap), stage thread 0.300 ms a frame, '
    return text + f'{draws} draws a frame, render thread {render * 1000 / draws:.2f} us a draw'


def line(second, target, on, off):
    return (f'[2026-12-29 23:{second // 60:02}:{second % 60:02}.000] [info] [core] [t1] [renut A/B] part {target} (target {target}, '
            f'banjo_renut_ab_targets): on {half(*on)}; off {half(*off)}\n')


def table(*args):
    out = io.StringIO()
    with contextlib.redirect_stdout(out):
        tool.main(list(args))
    rows = {}
    for row in out.getvalue().splitlines():
        w = row.split()
        if w and w[0].isdigit():
            rows[int(w[0])] = w
    return rows


def main():
    bad = 0

    def check(what, ok):
        nonlocal bad
        if not ok:
            print('WRONG', what)
            bad += 1

    first = ['[2026-12-29 23:00:00.000] [info] a run\n', line(10, 7, (27.5, 3000), (28.0, 3000)), line(20, 7, (28.0, 2997), (35.9, 3585)),
             line(30, 7, (27.4, 3001), (27.9, 3000)), line(31, 7, (27.4, 3001), (27.9, 3000)), line(40, 1, (27.9, 3000), (27.9, 3000)),
             line(50, 9, (25.0, 2000), (30.0, 3000)), line(400, 7, (10.0, 3000), (30.0, 3000))]
    second = ['[2026-12-29 23:00:00.000] [info] another run\n', line(10, 7, (27.6, 3000), (28.1, 3002)), line(20, 7, (30.0, 2990), (28.0, 2900))]
    old = ['[2026-12-01 23:00:00.000] [info] a log without the main thread\n', line(10, 5, (None, 100), (None, 100, 0.9))]
    with tempfile.TemporaryDirectory() as d:
        paths = []
        for i, lines in enumerate((first, second, old)):
            paths.append(os.path.join(d, f'renut_{i}.log'))
            with open(paths[-1], 'w', encoding='utf-8') as f:
                f.writelines(lines)
        rows = table(paths[0], paths[1], '--to', '300')
        check('the pairs of one picture and all of them', rows[7][1:3] == ['3', '5'])
        check('what the part saves', rows[7][3] == '+0.500')
        check('a part that does nothing', rows[1][3] == '+0.000')
        check('a target with no pair of one picture says so', rows[9][1:5] == ['0', '1', 'no', 'pair'] and '1000' in rows[9])
        everything = table(paths[0], paths[1], '--to', '300', '--all')
        check('--all counts them as before', everything[7][1:3] == ['5', '5'] and float(everything[7][3]) > 1)
        check('--draws', table(paths[0], '--to', '300', '--draws', '600')[7][1] == '3')
        check('the time is asked for', table(paths[0], '--from', '390')[7][3] == '+20.000')
        check('a log without the main thread', table(paths[2])[5][3] == '-' and table(paths[2])[5][4] == '+0.500')
    # Port 2144: --fit. Two runs of a standing camera, each with a line of its own; 7 saves 0.60 ms, 9 costs 0.20, 1 does nothing; one half of the start is
    # 4 ms off; no two halves have the same draws.
    draws = random.Random(3)
    lines, ms = [], lambda run, n: 10.0 + 0.4 * run + 0.005 * n + draws.uniform(-0.05, 0.05)
    with tempfile.TemporaryDirectory() as d:
        paths = []
        for run in (0, 1):
            lines = ['[2026-12-29 23:00:00.000] [info] a run\n']
            for k in range(24):
                target, costs = ((7, 0.6), (9, -0.2), (1, 0.0))[k % 3]
                on, off = draws.randrange(4100, 5000), draws.randrange(4100, 5000)
                lines.append(line(10 + 8 * k, target, (ms(run, on) + (4.0 if k == 1 else 0.0), on), (ms(run, off) + costs, off)))
            paths.append(os.path.join(d, f'renut_{run}.log'))
            with open(paths[-1], 'w', encoding='utf-8') as f:
                f.writelines(lines)
        text = io.StringIO()
        with contextlib.redirect_stdout(text):
            tool.main([*paths, '--fit'])
        rows = {int(w[0]): (float(w[1]), float(w[2][2:]), int(w[3])) for w in (r.split() for r in text.getvalue().splitlines()) if w and w[0].isdigit()}
        check('--fit: what each part saves', all(abs(rows[t][0] - want) < 0.05 for t, want in ((7, 0.6), (9, -0.2), (1, 0.0))))
        check('--fit: its error and its halves', all(0 < r[1] < 0.03 and r[2] == 16 for r in rows.values()))
        check('--fit: the two halves of the start are left out', ' 2 left out' in text.getvalue())
        with contextlib.redirect_stdout(text):
            tool.main([paths[0], '--fit', '--to', '20'])
        check('--fit: too few halves', 'too few halves' in text.getvalue())
    print('ok' if not bad else 'FAILED')
    return bad != 0


if __name__ == '__main__':
    sys.exit(main())
