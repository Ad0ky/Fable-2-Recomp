#!/usr/bin/env python3
"""Port 1993 (banjo-nx): a pipeline list from before version 9's words, (a) brought to today's keys by tools/pipeline_list_upgrade.py and (b) read as it is by
tools/deko3d_variant_cache.py with its two guesses. Both must ask for the same variants, and for those a draw of today asks for: a made-up version 7 list of
three pipelines, and the version 9 list the present build would have recorded for the first two of them.

    python tools/tests/pipeline_list_upgrade_test.py
"""
import contextlib, io, os, struct, sys, tempfile

HERE = os.path.dirname(os.path.abspath(__file__)); sys.path.insert(0, os.path.join(HERE, '..'))
import deko3d_variant_cache as dvc
import pipeline_list_upgrade as plu

VS, P1, P2 = 0x1111111111111111, 0x2222222222222222, 0x3333333333333333
MASK = {P1: 0x0203, P2: 0x2021}   # which fetch constants the pixel shaders sample (the program's shader table says so)


def tail(slots):
    t = bytearray(5 * dvc.RAW_STREAMS)
    for s in slots: t[5 * s] = 1
    t += struct.pack('<I', len(slots) + 1)
    for s in [*slots, 15]: t += bytes([3]) + b'POS' + struct.pack('<III', 0, 0, 0)[:4] + struct.pack('<IIII', 0, 0, s, 0)
    return bytes(t)


def key(ps, size, words, plain, layout=7, blend=0):
    k = bytearray(size); struct.pack_into('<QQQ', k, 0, VS, ps, layout); struct.pack_into('<I', k, dvc.OFF_FETCH_PAD, plain); struct.pack_into('<I', k, dvc.OFF_ALPHA_FUNC, blend)
    for i, w in words.items(): struct.pack_into('<I', k, dvc.OFF_SASRT_WORDS + 4 * i, w)
    return bytes(k)


def today(ps, base):
    m, w = MASK[ps], {0: 5, 4: 0x11, 5: 0x22, 6: 0x33}
    for r in range(16):
        if m >> r & 1:
            c, e, q = (12, 16, r) if r < 8 else (20, 24, r - 8)
            w[c + q // 2] = w.get(c + q // 2, 0) | 0x8000 << 16 * (q & 1)
            for at in (e, e + 2): w[at + q // 4] = w.get(at + q // 4, 0) | 0x80 << 8 * (q & 3)
    w[35] = 2 | 8 | m << 16 | base; w[7] = m << 11
    return w


def write(p, version, size, records):
    open(p, 'wb').write(struct.pack('<4sIII', b'RNPL', version, size, dvc.RAW_STREAMS) + b''.join(struct.pack('<I', len(k) + len(t)) + k + t for k, t in records))


def main():
    assert dvc.OFF_SASRT_WORDS + 144 <= plu.KEY and dvc.LIST_KEY_SIZES.get(9) == plu.KEY and dvc.LIST_KEY_SIZES.get(7) == plu.OLD_SIZES[7], 'the list\'s form has changed: see pipeline_list_upgrade.py'
    with tempfile.TemporaryDirectory() as d:
        old, new, up, table = (os.path.join(d, n) for n in ('old.bin', 'new.bin', 'up.bin', 'table.cpp')); t = tail([0, 1])
        open(table, 'w').write(''.join('{ 0x%X, 1, 2, 3, 4, 0, 0, 0x%X, 0 },\n' % (h, m) for h, m in MASK.items()))
        dvc.PLAIN_GUESS.clear(); assert dvc.load_plain_guess(table) == 2
        write(old, 7, 296, [(key(P1, 296, {}, 0xFFFF), t), (key(P1, 296, {}, 0xFFFF, blend=4), t), (key(P2, 296, {}, 0xFFFF), t)])
        A = [(key(P1, 472, today(P1, 1), 0xFFFF), t), (key(P1, 472, today(P1, 1), 0xFFFF, blend=4), t)]
        write(new, 9, 472, A)
        streams, O = plu.read(old); L = [r for r in plu.read(new)[1] if plu.present(r[0])]; assert (streams, len(O), len(L)) == (dvc.RAW_STREAMS, 3, 2) and not any(plu.present(k) for k, _ in O)
        # learnt from one record: the other, and the shader nobody has recorded yet, come out key for key as today's draws have them
        U = plu.upgrade(O, L[:1], dvc.PLAIN_GUESS)
        want = {A[0][0], A[1][0], key(P2, 472, today(P2, 1), 0xFFFF)}
        assert set(U) == want, [[o for o in range(0, 472, 4) if a[o:o + 4] != b[o:o + 4]] for a, b in zip(sorted(U), sorted(want))]
        assert set(plu.upgrade([(k, v) for k, v in U.items()], L[:1], dvc.PLAIN_GUESS)) == want, 'a list already in today\'s form stays'
        write(up, 9, 472, list(U.items()))
        # the cache tool: the old list as it is, with its guesses, against the upgraded one: the same constants for the pixel shaders and the pair
        dvc.ROUND_GUESS = True
        spec = lambda p: [s for h, s in dvc.read_list(p, False, (), True)]
        a, b = spec(old), spec(up); own = lambda s: {k: v for k, v in s.items() if k in (1377, 1401, 1402, 1403, 1405) or 1300 <= k <= 1347}
        by = lambda S: sorted(sorted(own(s).items()) for s in S)
        assert by(a) == by(b), (by(a), by(b)); assert all(own(s)[1403] == 1 and own(s)[1405] == 1 and own(s)[1401] == own(s)[1402] for s in a)
        dvc.ROUND_GUESS = False
        assert not any(1403 in s for s in spec(old)), 'without --round-guess as before'
        # a game with asura's mark: fetch constant 5 is never called certain (port 2005)
        dvc.ROUND_GUESS, dvc.FIXED16 = True, True
        try: assert [own(s)[1402] for s in spec(old)] == [0x0203, 0x0203, 0x2001] and all(plu.words(k)[7] >> 16 & 1 == 0 for k in plu.upgrade(O, L[:1], dvc.PLAIN_GUESS) if k not in (A[0][0], A[1][0]))
        finally: dvc.ROUND_GUESS = dvc.FIXED16 = False
    print('pipeline_list_upgrade_test: ok'); return 0


if __name__ == '__main__': sys.exit(main())
