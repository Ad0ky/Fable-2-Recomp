#!/usr/bin/env python3
"""Port 2106: tools/deko3d_variant_predict.py gives the same records, in the same order, in every run. Python's sets of strings have another order in
each process, and ties between shaders were decided by it: Beautiful Katamari's list gave 2,078, 2,086 or 2,087 records.
The predictor runs here on a small made-up set of like shaders, in processes with different seeds.
  python tools/tests/variant_predict_repeats_test.py
"""
import hashlib
import os
import subprocess
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
sys.path.insert(0, os.path.join(ROOT, 'tools'))


def one(folder):
    import deko3d_variant_predict as dvp
    vs, ps = ['%016X' % (0xA0 + i) for i in range(6)], ['%016X' % (0xB0 + i) for i in range(12)]
    for i, h in enumerate(vs):
        open(os.path.join(folder, f'vs_{h}.glsl'), 'w').write(f'#define SPIRV_CROSS_CONSTANT_ID_{940 + i} 0u\nlayout(location = 0) out vec4 a;\nlayout(location = 1) out vec4 b;\n')
    for i, h in enumerate(ps):
        open(os.path.join(folder, f'ps_{h}.glsl'), 'w').write(f'#define SPIRV_CROSS_CONSTANT_ID_903 7u\nlayout(location = {i % 2}) in vec4 a;\n')
    table = {h: (0, frozenset()) for h in vs + ps}
    pipes = [((vs[i % 4], ps[i % 7]), {901: 1, 903: i % 5, 926: 5 + i % 3, 940: i % 4, 941: i % 3}) for i in range(60)]
    p = dvp.Predictor(table, folder)
    p.fit(pipes)
    pred = p.predict()
    pred += p.predict_free(pipes, pred)[1]
    pred += p.predict_twins(pipes, pred)
    print(len(pred), hashlib.sha256(repr([(h, sorted(s.items()), round(sc, 9)) for h, s, sc in pred]).encode()).hexdigest())


if len(sys.argv) == 3 and sys.argv[1] == 'one':
    one(sys.argv[2])
    sys.exit(0)
with tempfile.TemporaryDirectory() as d:
    runs = []
    for seed in range(1, 9):
        os.mkdir(os.path.join(d, str(seed)))
        runs.append(subprocess.Popen([sys.executable, os.path.abspath(__file__), 'one', os.path.join(d, str(seed))], stdout=subprocess.PIPE, text=True,
                                     env=dict(os.environ, PYTHONHASHSEED=str(seed))))
    said = [r.communicate()[0].split() for r in runs]
ok = all(r.returncode == 0 for r in runs) and len(said[0]) == 2 and int(said[0][0]) > 50 and all(s == said[0] for s in said)
print('variant_predict_repeats_test:', f'ok ({said[0][0]} records, the same in {len(said)} processes)' if ok else f'FAIL {said}')
sys.exit(0 if ok else 1)
