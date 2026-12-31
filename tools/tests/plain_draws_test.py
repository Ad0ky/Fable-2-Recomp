#!/usr/bin/env python3
"""Deko3DOptions::plainDraws (banjo_gpu7_plain_draws, A/B 4450): the indexed draws written as registers instead of by deko3d's program for them.

plume's command list file whole (pre_pass_list/driver.cpp: random frames of draws with and without indices, with base vertices, more instances and
first ones, kicks, dispatches, clears, draws without the rasterizer, blocks of command memory that end anywhere) records the same frames
without them, with them, and with them in every other frame (the in-run A/B). The words of each are run by a model of the 3D engine with
deko3d's own macro programs out of libdeko3d.a (mme_run.py). Every draw has to start with the same primitive, count and first index and with the same
in every register and every constant buffer; every list has to end with the same in them and with no base vertex. One thing differs and is looked at by itself:
the two words of the driver's constants with the base vertex and the base instance, which are 0 for a plain draw.
What the program reads before it was written may not matter: the frames without plain draws are made with fresh memory full of one byte, those with them full of
another, the stack's with a pattern of the compiler's. One such word is known, and is as old as the binding itself: the fourth of a storage buffer's four in the
driver's constants, the padding behind DkBufExtents' address and size, which deko3d copies with them and no shader reads. It is not compared.
Then mistakes are planted in the code, each of which has to be found.
  python tools/tests/plain_draws_test.py [SEEDS]
"""
import concurrent.futures
import glob
import os
import shutil
import struct
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import mme_run  # noqa: E402

PLUME = os.path.join(os.path.dirname(os.path.dirname(HERE)), 'app', 'thirdparty', 'plume')
CLANG = 'C:/devkitPro/msys2/clang64/bin/clang++.exe'
ENV = dict(os.environ, PATH=os.path.dirname(CLANG) + os.pathsep + os.environ['PATH'])
LISTS, WORDS = 'plume_deko3d_commands.cpp', 'plume_deko3d_words.h'
DRIVER = 0x500 << 32 | 0x1234500  # the driver's constants, as the GPU's shadow scratch names them

MISTAKES = [
    ('a draw of arrays with the base vertex left', LISTS, 'uint32_t *const at = plain.Rest(w);', 'uint32_t *const at = w;'),
    ('a prepared draw of arrays with the base vertex left', LISTS, 'restPlain(this);  // banjo-nx (2026-12-30, g7)\n        const uint32_t next = noteDraw(p);', 'const uint32_t next = noteDraw(p);'),
    ('a list that ends with the base vertex left', LISTS, 'restPlain(this);  // banjo-nx (2026-12-30, g7)\n        g_sampleMarks', 'g_sampleMarks'),
    ('a draw made otherwise leaves the base vertex as it was noted', LISTS, 'restPlain(this);  // banjo-nx (2026-12-30, g7)\n            plain.Forget();', ''),
    ("the vertex number's base forgotten", WORDS, 'w[2] = Each(0x446, 1);', 'w[2] = Each(0x50D, 1);'),
    ("only one base put back", WORDS, 'w[1] = Value(0x446, 0);', 'w[1] = Value(0x50D, 0);'),
    ("the program's draw leaves the base vertex as it was noted", WORDS, '            base = 0;\n            state = !state', '            state = !state'),
    ('the base instance is taken for 0', WORDS, 'firstInstance ? kAsk : kReady', 'kReady'),
    ('the base instance is taken for 0 where a list begins', WORDS, 'state = on ? kAsk : kOff;', 'state = on ? kReady : kOff;'),
    ('a draw of more instances made plain', WORDS, 'kReady) | (instances ^ 1u) | ', 'kReady) | '),
    ('a draw with a first instance made plain', WORDS, 'kReady) | (instances ^ 1u) | firstInstance);', 'kReady) | (instances ^ 1u));'),
    ('the base of the draw before', WORDS, 'other = b != base;', 'other = b != base && b;'),
    ('the first index left out', WORDS, 'w[1] = firstIndex;', 'w[1] = 0;'),
]


def build(tmp, name, changed=None):
    folder = os.path.join(tmp, name)
    os.makedirs(folder)
    for pattern in ('*.h', '*.inl'):  # (a header finds the others beside itself)
        for f in glob.glob(os.path.join(PLUME, pattern)):
            shutil.copy(f, folder)
    read = lambda n: open(os.path.join(PLUME, n), encoding='utf-8', newline='').read().replace('\r\n', '\n')
    open(os.path.join(folder, LISTS), 'w', encoding='utf-8', newline='\n').write(read(LISTS))
    for file, text in (changed or {}).items():
        open(os.path.join(folder, file), 'w', encoding='utf-8', newline='\n').write(text)
    whole = read('plume_deko3d.cpp')
    at = whole.index('    static void givePrePassFacts(')
    open(os.path.join(folder, 'facts.inl'), 'w', encoding='utf-8', newline='\n').write(whole[at:whole.index('\n    }\n', at) + 7])
    exe, here = os.path.join(folder, 't.exe'), folder.replace('\\', '/')
    r = subprocess.run([CLANG, '-std=c++23', '-O1', '-static', '-w', '-ftrivial-auto-var-init=pattern', '-D__SWITCH__', '-DPLUME_COMMANDS="%s/%s"' % (here, LISTS), '-DPLUME_FACTS="%s/facts.inl"' % here,
                        '-I', here, '-I', os.path.join(HERE, 'deko3d_words'), '-I', PLUME, '-idirafter', 'C:/devkitPro/libnx/include',
                        os.path.join(HERE, 'pre_pass_list', 'driver.cpp'), '-o', exe], capture_output=True, text=True, env=ENV)
    if r.returncode:
        sys.exit('plain_draws_test: %s does not compile:\n%s' % (name, r.stderr[:3000]))
    return exe


def frames(exe, loaded, seed, plain, mode, fresh=0xA5):
    """The draws of a seed's frames, the state at each list's end; what the driver says; the programs' instructions."""
    out = os.path.join(os.path.dirname(exe), 'w%d_%d_%d.bin' % (seed, plain, mode))
    r = subprocess.run([exe, str(seed), str(seed), '-', str(plain), str(mode), out], capture_output=True, text=True, env=dict(ENV, FRESH_BYTE=str(fresh)), timeout=600)
    if r.returncode:
        return None, r.stdout.strip()[-200:]
    data = open(out, 'rb').read()
    os.remove(out)
    e, i, ends, driver = mme_run.Engine(loaded), 0, [], []
    e.r.update({0xD18: DRIVER >> 8 & 0xFFFFFFFF, 0xD19: DRIVER >> 32})
    e.run([4 << 29 | 0xE06])
    global base
    base = e.r[0x8E1] << 32 | e.r[0x8E2]
    e.steps = 0
    started = e.started

    def note(*what):
        driver.append((e.cb.get((base, 0), 0), e.cb.get((base, 4), 0)))
        started(*what)
    e.started = note
    while i < len(data):
        n, = struct.unpack_from('<I', data, i)
        e.run(struct.unpack_from('<%dI' % n, data, i + 4))
        i += 4 + 4 * n
        if e.inside is not None or e.r.get(0x50D, 0) or e.r.get(0x446, 0) or e.cb.get((base, 0), 0) or e.cb.get((base, 4), 0):
            return None, 'a list ends inside a draw or with a base vertex'
        ends.append((len(e.draws), e.r.get(0x50E, 0)))
    return (e.draws, ends, driver, e.steps), [int(x) for x in r.stdout.split()]


PADDING = {4 * (104 * stage + 44 + 4 * slot + 3) for stage in range(5) for slot in range(16)}


def constants(changes):  # without the two words that are looked at by themselves, and those that nobody reads
    return {k: v for k, v in changes.items() if k[0] != base or k[1] not in (0, 4) and k[1] not in PADDING}


def compare(exe, loaded, seed):
    """What is wrong, or None; draws, plain ones, instructions without and with them."""
    total = [0] * 7
    if seed % 6 == 5:  # with the depth pre-pass (its groups are not the same from run to run: only how the lists end; pre_pass_list_test.py compares)
        for mode in (1, 2):
            got, said = frames(exe, loaded, seed, 1, mode)
            if got is None:
                return 'seed %d, with the pre-pass: %s' % (seed, said), total
        return None, total
    want, said = frames(exe, loaded, seed, 0, 0, 0)
    if want is None:
        return 'seed %d: %s' % (seed, said), total
    if said[1]:
        return 'seed %d: plain draws with the option off' % seed, total
    for plain in (1, 2):
        got, said = frames(exe, loaded, seed, plain, 0)
        how = 'seed %d%s: ' % (seed, ', every other frame' if plain == 2 else '')
        if got is None:
            return how + said, total
        if len(got[0]) != len(want[0]) or got[1] != want[1]:
            return how + 'another number of draws, or another base instance where a list ends', total
        free = 0
        for k, (a, b) in enumerate(zip(want[0], got[0])):
            if a[:4] != b[:4]:
                return how + 'draw %d is %s, not %s' % (k, b[:4], a[:4]), total
            if a[4] != b[4]:
                return how + 'draw %d has other registers: %s' % (k, {hex(m): (a[4].get(m), b[4].get(m)) for m in set(a[4]) | set(b[4]) if a[4].get(m) != b[4].get(m)}), total
            if constants(a[5]) != constants(b[5]):
                return how + 'draw %d has other constants' % k, total
            if want[2][k] != got[2][k]:
                if got[2][k] != (0, 0):
                    return how + "draw %d finds something else than 0 in the driver's constants" % k, total
                free += 1
        if plain == 1:
            total = [len(want[0]), said[1], said[2], said[3], said[4], want[3], got[3]]
            if said[1] < len(want[0]) // 20:
                return how + 'hardly any plain draws (%d of %d): this proves nothing' % (said[1], len(want[0])), total
    return None, total


def planted(tmp, loaded, k):
    what, file, old, new = MISTAKES[k]
    text = open(os.path.join(PLUME, file), encoding='utf-8', newline='').read().replace('\r\n', '\n')
    if text.count(old) != 1:
        return what, 'its text is there %d times' % text.count(old)
    exe = build(tmp, 'mistake%d' % k, {file: text.replace(old, new)})
    for seed in range(1, 40):
        if compare(exe, loaded, seed)[0]:
            return what, None
    return what, 'NOT found'


def main():
    seeds, loaded, bad = int(sys.argv[1]) if len(sys.argv) > 1 else 24, mme_run.programs(), 0
    with tempfile.TemporaryDirectory() as tmp:
        exe = build(tmp, 'this')
        sums = [0] * 7
        for seed in range(1, seeds + 1):
            wrong, total = compare(exe, loaded, seed)
            if wrong:
                sys.exit('plain_draws_test: WRONG: ' + wrong)
            sums = [a + b for a, b in zip(sums, total)]
        print('%d draws compared, twice; %d plain, %d with another base vertex than the one before; with indices but by the program: %d of more instances, %d with the '
              "base instance not known; %.1f instructions of deko3d's programs a draw before, %.1f now (binds of textures too)" % (*sums[:5], sums[5] / sums[0], sums[6] / sums[0]))
        with concurrent.futures.ThreadPoolExecutor(2) as pool:
            for what, wrong in pool.map(lambda k: planted(tmp, loaded, k), range(len(MISTAKES))):
                bad += wrong is not None
                if wrong:
                    print('a planted mistake: %s: %s' % (what, wrong))
        print('%d of %d planted mistakes found' % (len(MISTAKES) - bad, len(MISTAKES)))
    print('plain_draws_test: %s' % ('WRONG' if bad else 'ok'))
    sys.exit(1 if bad else 0)


main()
