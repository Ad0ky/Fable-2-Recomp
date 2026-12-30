#!/usr/bin/env python3
"""Port 2116: tools/render_thread_ab.py over two made-up runs whose numbers are known: speed, slowest tenth, draws, input lag, thread and core time a frame; a report that
is not wholly inside the scene does not count; a missing log ends with its name. And tools/key_defaults.py takes the Switch's value of BANJO_SWITCH_DEFAULT.

    python tools/tests/render_thread_ab_test.py
"""
import glob, os, re, subprocess, sys, tempfile

HERE = os.path.dirname(os.path.abspath(__file__)); TOOLS = os.path.join(HERE, '..'); sys.path.insert(0, TOOLS)


def run(folder, fps, done, direct, cpu):
    os.makedirs(os.path.join(folder, 'logs')); L, P = [], []
    for k in range(1, 7):   # six reports of 10 s; the first is another scene (100 fps)
        at = '[2026-12-29 20:%02d:%06.3f] [info] [core] [t1] ' % (10 * k // 60, 10 * k % 60); f = 100.0 if k == 1 else fps + (k - 4)
        if k == 1: L.append('[2026-12-29 20:00:00.000] [info] [core] [t1] start' + (' No render thread (renut_direct)' if direct else ''))
        L += [at + '[renut] 10.0 s: %d game frames (%.1f fps), GPU 20.0 ms a frame (x); %d draws' % (10 * f, f, 10 * f * 5000),
              at + '[latency] input -> swap 40.0 ms (max 50.0), swap -> present 9.0 (max 9.0), input -> present 60.0 (max 99.0); %d frames; input -> GPU done %.1f ms (max 1.0, 9 frames)' % (10 * f, done)]
        P += ['==== 10.0 s | mode: x | game %.1f fps | CPU total %.1f%% (400%% = 4 cores)' % (f, cpu * f / 10), '     cores idle: 0: 50.0%, 1: 25.0%, 2: 100.0%', '-- thread 7 "Main XThread (F8000001)": CPU %.1f%% | priority 1' % (cpu * f / 20)]
    open(os.path.join(folder, 'logs', 'renut_001.log'), 'w').write('\n'.join(L) + '\n'); open(os.path.join(folder, 'rex_profile.log'), 'w').write('\n'.join(P) + '\n')


def main():
    with tempfile.TemporaryDirectory() as d:
        a, b = os.path.join(d, 'thread'), os.path.join(d, 'direct'); run(a, 20, 144.0, False, 150.0); run(b, 15, 128.0, True, 140.0)
        call = lambda *w: subprocess.run([sys.executable, os.path.join(TOOLS, 'render_thread_ab.py'), *w], capture_output=True, text=True)
        out = call('Town=10-60', 'Later=500-600', '--', 'with:' + a, 'without:' + b).stdout
        row = {l.split(' | ')[0].strip('| '): [c.strip(' |*') for c in l.split(' | ')[1:3]] for l in out.splitlines() if l.startswith('| ')}
        want = {'reports': ['5.00', '5.00'], 'fps': ['20.00', '15.00'], 'fps slowest tenth': ['18.00', '13.00'], 'draws': ['5000.00'] * 2, 'GPU ms': ['20.00'] * 2, 'D: read -> picture done, ms': ['144.00', '128.00'],
                'C: read -> hand-over, ms': ['60.00'] * 2, 'swap -> picture done, ms': ['104.00', '88.00'], 'CPU ms, all threads': ['150.00', '140.00'], 'CPU ms, Main XThread': ['75.00', '70.00'],
                'core 0 busy, ms': ['25.00', '33.33'], 'core 1 busy, ms': ['37.50', '50.00'], 'core 2 busy, ms': ['0.00', '0.00']}
        for k, v in want.items(): assert row.get(k) == v, (k, row.get(k), v, out)
        assert "thread: {'blocking': 0, 'errors': 0, 'direct': False}" in out and "'direct': True" in out and 'Later: no whole report' in out, out
        os.remove(os.path.join(b, 'rex_profile.log')); r = call('Town=10-60', '--', 'without:' + b); assert r.returncode and 'no rex_profile.log under' in r.stderr, r.stderr
    import key_defaults
    keys = key_defaults.Sources().keys
    own = set(re.findall(r'^(\w+)\s*=', open(sorted(glob.glob(os.path.join(TOOLS, '..', 'app', '*_switch_defaults.toml')))[0], encoding='utf-8').read(), re.M)); seen = 0
    for p in glob.glob(os.path.join(TOOLS, '..', 'app', 'src', '**', '*.cpp'), recursive=True):
        for m in re.finditer(r'REXCVAR_DEFINE_\w+\(\s*(\w+),\s*BANJO_SWITCH_DEFAULT\(\s*([^,]+),', open(p, encoding='utf-8', errors='replace').read()):
            if m[1] not in own: seen += 1; assert keys[m[1]] == m[2].strip(), (m[1], keys[m[1]], m[2])
    assert seen and not any('SWITCH_DEFAULT' in v for v in keys.values()), seen
    print('render_thread_ab_test: ok'); return 0


if __name__ == '__main__': sys.exit(main())
