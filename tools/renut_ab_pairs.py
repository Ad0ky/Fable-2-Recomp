#!/usr/bin/env python3
"""Port 537 (from pgr3-nx's tools/pgr3_ab_pairs.py; 2026-12-03, the user: "try and do everything in as a massive batch as possible"): a console run's in-run A/B
(banjo_renut_ab_targets) read pair by pair over a span of the run, not the whole run: the 10 s report's "[renut A/B]"
line of each target is its last pair (on and off halves of banjo_renut_ab_s each), so a pair that a later report shows
again is counted once. Each target: its pairs, and the mean of off - on (with the standard error) for the render thread
(ms a frame and us a draw), the GPU (ms a frame) and the frame rate. A no-op target (1: banjo_renut_precise_barriers,
Vulkan only; or a number nothing has) is the noise to read the others against. Reads only.

Port 2128: a camera that cuts between a pair's halves makes two pictures of them, and the difference is the pictures' (pgr3-nx's race, 2026-12-29:
off 35.9 ms with 3,585 draws, on 28.0 ms with 2,997: a "saving" of 2.6 ms that is 0.65 among the pairs of one picture). So only pairs whose
halves have the same number of draws a frame (within --draws, 2) are counted, and how many were left out is said; --all counts every pair, as
before. Where the camera stands still and only the crowd wanders (banjo-nx's town: 4,918 to 5,200 draws) hardly a pair has equal draws:
`--draws 150` there; a target without a pair says by how much its nearest one differs. The main thread's ms a frame stand in the first column: without a render thread (renut_direct) it does the drawing. Several logs are
read together.

Port 2144 (from pgr4-nx's renut_ab_fit.py, 2026-12-30): `--fit` for a camera that stands still while the crowd wanders. The main thread's ms are then a
smooth function of the draws, so no pair is left out: every half at once is laid on its own run's line (ms by draws), and what a part's off halves lie
above it is what the part saves. The errors have the line's own uncertainty in them. A half further than 3 sigma off (a start, a loading) is left out
once, and that is said: in pgr4-nx's two runs one such half each made the scatter 0.48 and 0.37 ms instead of 0.12, and hid three gains of 0.2 to 0.6 ms.
Begin behind the start all the same (--from), and look whether a later start gives the same numbers. Not for a drive: other pictures cost other times
at the same draws.

    python tools/renut_ab_pairs.py RUN.log [RUN2.log ...] [--from S] [--to S] [--draws N] [--all] [--fit [--least DRAWS]]
"""
import argparse
import collections
import datetime
import math
import re

LINE = re.compile(r'^\[(\d{4}-\d\d-\d\d \d\d:\d\d:\d\d\.\d+)\]')
AB = re.compile(r'\[renut A/B\] (.*?) \(target (\d+), banjo_renut_ab_targets\): on (.*?); off (.*)$')
HALF = re.compile(r'([0-9.]+) fps, render thread ([0-9.]+) ms a frame, GPU ([0-9.]+) ms a frame .*?(\d+) draws a frame, '
                  r'render thread ([0-9.]+) us a draw')
MAIN = re.compile(r'main thread ([0-9.]+) ms a frame')


def half(text):
    m = HALF.search(text)
    if not m:
        return None
    main_ms = MAIN.search(text)
    return tuple(float(m.group(i)) for i in (1, 2, 3, 5, 4)) + (float(main_ms.group(1)) if main_ms else None,)  # fps, render, gpu, us, draws, main


def same_picture(on, off, draws):
    return abs(on[4] - off[4]) <= draws


def stats(xs):
    n = len(xs)
    if n == 0:
        return 0.0, 0.0
    mean = sum(xs) / n
    if n < 2:
        return mean, 0.0
    var = sum((x - mean) ** 2 for x in xs) / (n - 1)
    return mean, math.sqrt(var / n)


def read_pairs(log, t0, t1):
    """The pairs of one run: [(target, name, on, off)], each once."""
    t_start = None
    last = {}
    out = []
    for ln in open(log, encoding='utf-8', errors='replace'):
        m = LINE.match(ln)
        if not m:
            continue
        t = datetime.datetime.strptime(m.group(1), '%Y-%m-%d %H:%M:%S.%f')
        if t_start is None:
            t_start = t
        sec = (t - t_start).total_seconds()
        x = AB.search(ln)
        if not x:
            continue
        target = int(x.group(2))
        on, off = half(x.group(3)), half(x.group(4))
        if not on or not off:
            continue
        key = (on, off)
        if last.get(target) == key:
            continue  # the same pair, shown again
        last[target] = key
        if t0 <= sec <= t1:
            out.append((target, x.group(1), on, off))
    return out


def solve(rows, values):
    """Least squares: (the unknowns, their variances for a scatter of 1). 'rows': one list of factors an equation."""
    n = len(rows[0])
    m = [[sum(r[i] * r[k] for r in rows) for k in range(n)] + [sum(r[i] * v for r, v in zip(rows, values))] +
         [float(i == k) for k in range(n)] for i in range(n)]
    for i in range(n):
        p = max(range(i, n), key=lambda k: abs(m[k][i]))
        if abs(m[p][i]) < 1e-9:
            raise ValueError('too few halves for a fit')
        m[i], m[p] = m[p], m[i]
        m[i] = [x / m[i][i] for x in m[i]]
        for k in range(n):
            if k != i and m[k][i]:
                m[k] = [x - m[k][i] * y for x, y in zip(m[k], m[i])]
    return [r[n] for r in m], [m[i][n + 1 + i] for i in range(n)]


def fit(halves):
    """'halves': (run, target or 0 for an on half, draws, main ms). {target: (saving, its error, halves)}, the scatter, how many were left out."""
    left_out = 0
    for again in (True, False):
        runs, targets = sorted({h[0] for h in halves}), sorted({h[1] for h in halves} - {0})
        mean = sum(h[2] for h in halves) / len(halves)
        rows = [[x for r in runs for x in (float(h[0] == r), (h[2] - mean) / 1000 * (h[0] == r))] + [float(h[1] == t) for t in targets] for h in halves]
        got, var = solve(rows, [h[3] for h in halves])
        off = [h[3] - sum(a * b for a, b in zip(r, got)) for h, r in zip(halves, rows)]
        free = len(halves) - len(got)
        if free < 1:
            raise ValueError('too few halves for a fit')
        scatter = math.sqrt(sum(x * x for x in off) / free)
        keep = [h for h, x in zip(halves, off) if abs(x) <= 3 * scatter]
        if not again or len(keep) == len(halves):
            break
        left_out, halves = len(halves) - len(keep), keep
    first = 2 * len(runs)
    return {t: (got[first + i], scatter * math.sqrt(max(var[first + i], 0.0)), sum(h[1] == t for h in halves)) for i, t in enumerate(targets)}, scatter, left_out


def print_fit(logs, t0, t1, least):
    halves, names = [], {}
    for run, log in enumerate(logs):
        for target, name, on, off in read_pairs(log, t0, t1):
            names[target] = name
            halves += [(run, t, h[4], h[5]) for t, h in ((0, on), (target, off)) if h[5] is not None and h[4] >= least]
    if not halves:
        print('no pairs with the main thread in them')
        return
    try:
        saved, scatter, left_out = fit(halves)
    except ValueError as e:
        print(e)
        return
    print(f'{", ".join(logs)}: from {t0:.0f} s to {'the end' if t1 >= 1e9 else f'{t1:.0f} s'}, {len(halves)} halves of {min(h[2] for h in halves):.0f} to {max(h[2] for h in halves):.0f} draws, '
          f'{left_out} left out (more than 3 sigma off), scatter {scatter:.2f} ms')
    print('main thread, ms a frame: how far the off halves lie above the line of all (more than 0: on is faster)')
    for t, (ms, error, n) in saved.items():
        print(f'{t:>6}  {ms:+6.2f} +-{error:4.2f}  {n:>3} halves  {names[t][:90]}')


def main(argv=None):
    ap = argparse.ArgumentParser()
    ap.add_argument('logs', nargs='+')
    ap.add_argument('--from', dest='t0', type=float, default=0.0)
    ap.add_argument('--to', dest='t1', type=float, default=1e9)
    ap.add_argument('--draws', type=float, default=2.0, help='the most draws a frame the two halves of a pair may differ by')
    ap.add_argument('--all', action='store_true', help='every pair, also those of two pictures')
    ap.add_argument('--fit', action='store_true', help='a standing camera: all halves laid on a line by their draws, none left out for other draws')
    ap.add_argument('--least', type=float, default=0.0, help='with --fit: halves of fewer draws a frame are not of this picture (a menu, a loading)')
    a = ap.parse_args(argv)
    if a.fit:
        return print_fit(a.logs, a.t0, a.t1, a.least)
    names, nearest = {}, {}
    seen = collections.Counter()
    pairs = collections.defaultdict(list)
    for log in a.logs:
        for target, name, on, off in read_pairs(log, a.t0, a.t1):
            names[target] = name
            seen[target] += 1
            nearest[target] = min(nearest.get(target, 1e9), abs(on[4] - off[4]))
            if a.all or same_picture(on, off, a.draws):
                pairs[target].append((on, off))
    print(f'{", ".join(a.logs)}: pairs from {a.t0:.0f} s to {a.t1:.0f} s; off - on (mean +- standard error; more than 0: on is faster)')
    if not a.all:
        print(f'only pairs whose halves have the same number of draws (within {a.draws:g}); "of": all pairs (--all counts them)')
    print(f'{"target":>6} {"pairs":>5} {"of":>4}  {"main ms":>15}  {"render ms":>15}  {"render us/draw":>15}  {"GPU ms":>15}  {"fps":>13}  '
          f'{"draws on/off":>13}  name')
    for target in sorted(seen):
        ps = pairs[target]
        if not ps:
            print(f'{target:>6} {0:>5} {seen[target]:>4}  no pair of one picture: the nearest differs by {nearest[target]:.0f} draws{"":>32}  {names[target][:70]}')
            continue
        cols = []
        for i in (5, 1, 3, 2, 0):
            d = [off[i] - on[i] for on, off in ps if on[i] is not None and off[i] is not None]
            mean, se = stats(d)
            cols.append(f'{mean:+7.3f} +-{se:5.3f}' if d else '-')
        d_on = sum(on[4] for on, _ in ps) / len(ps)
        d_off = sum(off[4] for _, off in ps) / len(ps)
        print(f'{target:>6} {len(ps):>5} {seen[target]:>4}  {cols[0]:>15}  {cols[1]:>15}  {cols[2]:>15}  {cols[3]:>15}  {cols[4]:>13}  '
              f'{d_on:6.0f}/{d_off:<6.0f}  {names[target][:70]}')


if __name__ == '__main__':
    main()
