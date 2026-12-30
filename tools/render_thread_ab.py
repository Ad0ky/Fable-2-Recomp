"""Port 2116 (rr6-nx, 2026-12-29; three cores or four: banjo-nx): a table from console runs that differ in one key (renut_direct): speed and input lag, scene by scene.

    python tools/render_thread_ab.py NAME=FROM-TO [NAME=FROM-TO ...] -- LABEL:RUN [LABEL:RUN ...]

A scene is a stretch of seconds after the program's start (the log's own clock) that every run spends in the same place; the 10 s
reports that lie wholly inside it count. RUN: a folder with the run's renut_*.log and rex_profile.log. LABEL: the mode (runs of one
label are also averaged). Reported: frames a second (mean, the slowest tenth of the reports), draws and GPU ms a frame, CPU ms a
frame of each thread over 2 % of a core and of all, each core's busy ms a frame (the kernel's idle count, so the system's own work on
it is in there; which core a thread without a fixed one ran on is not recorded), the input lag's medians: read -> hand-over (C), read -> GPU done (D), and
D less read -> swap: what lies behind the game's own swap call, which a game that reads the pad on a thread of its own clock
leaves as the comparable part."""
import glob
import os
import re
import statistics as st
import sys

STAMP = re.compile(r'^\[(\d+)-(\d+)-(\d+) (\d+):(\d+):([\d.]+)\]')
FRAMES = re.compile(r'\[renut\] ([\d.]+) s: (\d+) game frames \(([\d.]+) fps\).*?GPU ([\d.]+) ms a frame.*?; (\d+) draws')
LAG = re.compile(r'\[latency\] input -> swap ([\d.]+) ms.*?input -> present ([\d.]+) .*?; (\d+) frames; input -> GPU done ([\d.]+) ms')
REPORT = re.compile(r'^==== ([\d.]+) s .*?game ([\d.]+) fps \| CPU total ([\d.]+)%')
IDLE = re.compile(r'cores idle: ((?:\d: [\d.]+%(?:, )?)+)')
THREAD = re.compile(r'^-- thread (\d+) "([^"]*)": CPU ([\d.]+)%')


def newest(run, pattern):
    hits = [p for p in glob.glob(os.path.join(run, '**', pattern), recursive=True)]
    if not hits:
        sys.exit(f'render_thread_ab: no {pattern} under {run}')
    return max(hits, key=os.path.getmtime)


def read_log(run):
    frames, lags, first, notes = [], [], None, {'blocking': 0, 'errors': 0, 'direct': False}
    for line in open(newest(run, 'renut_*.log'), encoding='utf-8', errors='replace'):
        m = STAMP.match(line)
        if not m:
            continue
        t = int(m[3]) * 86400 + int(m[4]) * 3600 + int(m[5]) * 60 + float(m[6])
        first = t if first is None else first
        t -= first
        notes['blocking'] += 'blocking (prebuild waits)' in line
        notes['errors'] += '[error]' in line or '[critical]' in line
        notes['direct'] |= 'No render thread (renut_direct)' in line
        if (m := FRAMES.search(line)):
            frames.append((t, float(m[1]), int(m[2]), float(m[3]), float(m[4]), int(m[5])))
        elif (m := LAG.search(line)):
            lags.append((t, float(m[1]), float(m[2]), float(m[4]), int(m[3])))
    return frames, lags, notes


def read_profile(run):
    """[(seconds since the start, fps, CPU % of all threads, {thread: CPU %}, the report's own length, [busy % of each core])]"""
    out, now = [], 0.0
    for line in open(newest(run, 'rex_profile.log'), encoding='utf-8', errors='replace'):
        if (m := REPORT.match(line)):
            now += float(m[1])  # a report's head has the seconds since the one before
            out.append((now, float(m[2]), float(m[3]), {}, float(m[1]), []))
        elif out and (m := IDLE.search(line)):
            out[-1][5][:] = [100 - float(x) for x in re.findall(r': ([\d.]+)%', m[1])]
        elif (m := THREAD.match(line)) and out:
            name = re.sub(r'(#[0-9A-Fa-f]+| \(.*)$', '', m[2])
            out[-1][3][name] = out[-1][3].get(name, 0.0) + float(m[3])
    return out


def scene(run, a, b):
    frames, lags, notes = read_log(run)
    f = [x for x in frames if x[0] - x[1] >= a and x[0] <= b]
    g = [x for x in lags if x[0] - 10 >= a and x[0] <= b and x[4] > 60]
    p = [x for x in read_profile(run) if x[0] - x[4] >= a and x[0] <= b and x[1] > 1]
    if not f or not p:
        return None
    n = sum(x[2] for x in f)
    fps = sorted(x[3] for x in f)
    r = {'reports': len(f), 'fps': n / sum(x[1] for x in f), 'fps slowest tenth': st.mean(fps[:max(1, len(fps) // 10)]),
         'draws': sum(x[5] for x in f) / n, 'GPU ms': sum(x[4] * x[2] for x in f) / n}
    if g:
        r['D: read -> picture done, ms'] = st.median(x[3] for x in g)
        r['C: read -> hand-over, ms'] = st.median(x[2] for x in g)
        r['swap -> picture done, ms'] = st.median(x[3] - x[1] for x in g)
    pf = sum(x[1] for x in p)
    names = {k for x in p for k in x[3]}
    r['CPU ms, all threads'] = sum(x[2] for x in p) / pf * 10
    for k in sorted(names, key=lambda k: -sum(x[3].get(k, 0) for x in p)):
        s = sum(x[3].get(k, 0) for x in p)
        if s / len(p) >= 2:
            r['CPU ms, ' + k] = s / pf * 10
    c = [x for x in p if x[5]]
    for k in range(min(len(x[5]) for x in c) if c else 0):
        r[f'core {k} busy, ms'] = sum(x[5][k] for x in c) / sum(x[1] for x in c) * 10
    r['_notes'] = notes
    return r


def main():
    a = sys.argv[1:]
    if '--' not in a:
        sys.exit(__doc__)
    i = a.index('--')
    scenes = [(n, *map(float, w.split('-'))) for n, w in (x.split('=') for x in a[:i])]
    runs = [x.split(':', 1) for x in a[i + 1:]]
    for name, lo, hi in scenes:
        got = [(label, os.path.basename(run.rstrip('/\\')), scene(run, lo, hi)) for label, run in runs]
        got = [x for x in got if x[2]]
        if not got:
            print(f'{name}: no whole report in {lo:.0f}-{hi:.0f} s')
            continue
        labels = list(dict.fromkeys(x[0] for x in got))
        keys = list(dict.fromkeys(k for x in got for k in x[2] if k != '_notes'))
        print(f'\n{name} ({lo:.0f}-{hi:.0f} s)')
        print('| | ' + ' | '.join(f'{x[0]} ({x[1]})' for x in got) + ' | ' + ' | '.join(f'**{k}, mean**' for k in labels) + ' |')
        print('|---' * (1 + len(got) + len(labels)) + '|')
        for k in keys:
            row = [x[2].get(k) for x in got]
            mean = [[x[2][k] for x in got if x[0] == q and k in x[2]] for q in labels]
            print(f'| {k} | ' + ' | '.join('-' if v is None else f'{v:.2f}' for v in row) + ' | ' +
                  ' | '.join(f'**{st.mean(m):.2f}**' if m else '-' for m in mean) + ' |')
        for x in got:
            print(f'  {x[1]}: {x[2]["_notes"]}')


if __name__ == '__main__':
    main()
