#!/usr/bin/env python3
"""Port 1993 (banjo-nx, 2026-12-29): a pipeline list of an older build as today's draws key it. The program keeps an older list's records with the key
fields they lacked at 0 (render/pipeline.cpp, the list's conversion), and no draw has such a key any more: each listed pipeline was built ahead
for nothing and met again as a new one. This writes a version 9 list whose records have

  the words that follow from the shaders alone (render/draw.cpp SasrtSpecWordsOf, SpecSizeWords): 1403 for both stages, 1405 and the certain
    sizes (1401, 1402) for a pixel shader, 1377 for a vertex shader (tessellation[3] is 0 in most draws; the --learn records' usual
    value where they have the shader, both with --both) and the conversion words of the plain fetches (950-973, 1308-1347); a shader's fetches
    are the program's own shader table's (textureFetchMask),
  the vertex epilogue's word (932) and the byte order words (937-939), as the --learn lists' records of the same vertex shader have them, and
  the vertex shader's present layout: of the layouts the lists have for it, the one a --learn list has, else the one with every element and the
    empty slot 15 (16 when 15 is in use), which is the present builds' form.

--learn: a list recorded by the present build (its records are taken as they are). A record already in today's form stays.

  python tools/pipeline_list_upgrade.py OLD.bin [OLD2.bin ...] [--learn NEW.bin] --shaders app/out/renut_switch/shader_cache_switch.cpp --out LIST.bin
      [--both]    (for tools/deko3d_variant_cache.py's --list: twice the pipelines of some shaders, hardly more shader variants)
      [--check]   how many of every second --learn record the upgrade gives, key for key, learning from the others
"""
import argparse
import collections
import os
import struct
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import deko3d_variant_cache as dvc  # noqa: E402

KEY = 472            # sizeof(PipelineKey), version 9
WORDS = dvc.OFF_SASRT_WORDS
PAD = dvc.OFF_FETCH_PAD
OLD_SIZES = {7: 296, 8: 472, 9: 472}


def read(path):
    data = open(path, 'rb').read()
    magic, version, size, streams = struct.unpack_from('<4sIII', data, 0)
    if magic != b'RNPL' or OLD_SIZES.get(version) != size:
        sys.exit(f'pipeline_list_upgrade: {path}: not a version 7, 8 or 9 list ({magic}, {version}, {size})')
    out, at = [], 16
    while at + 4 <= len(data):
        n, = struct.unpack_from('<I', data, at)
        at += 4
        if at + n > len(data) or n < size:
            break
        out.append((data[at:at + size] + bytes(KEY - size), data[at + size:at + n]))
        at += n
    return streams, out


def words(key):
    return list(struct.unpack_from('<36I', key, WORDS))


def present(key):
    """Recorded by a build with today's words ([35] bit 1 is in every draw's)."""
    return words(key)[35] & 2


def layout_form(tail):
    """(elements, the empty slot or None) of a record's layout"""
    used = [tail[5 * i] for i in range(dvc.RAW_STREAMS)]
    p = 5 * dvc.RAW_STREAMS
    count, = struct.unpack_from('<I', tail, p)
    p += 4
    empty = set()
    for _ in range(count):
        p += 1 + tail[p] + 4
        slot, = struct.unpack_from('<I', tail, p + 8)
        p += 16
        if slot >= dvc.RAW_STREAMS or not used[slot]:
            empty.add(slot)
    return count, (min(empty) if empty else None)


def upgrade(old, learn, masks, both=False):
    """The old records as today's, by key; 'learn': records of the present build; 'both': --both"""
    layouts, epilogue, order, base = collections.defaultdict(dict), {}, {}, {}
    for key, tail in old:
        layouts[key[:8]].setdefault(key[16:24], (tail, False))
    for key, tail in learn:
        layouts[key[:8]][key[16:24]] = (tail, True)
        w = words(key)
        epilogue.setdefault(key[:8], collections.Counter())[w[0]] += 1
        order[key[:8]] = w[4:7]
        base.setdefault(key[:8], collections.Counter())[w[35] & 1] += 1
    chosen = {}
    for vs, found in layouts.items():
        most = max(layout_form(t)[0] for t, _ in found.values())

        def rank(item):
            count, empty = layout_form(item[1][0])
            return item[1][1], count == most, empty == 15, empty is None
        chosen[vs] = max(found.items(), key=rank)
    out = {}
    for key, tail in old:
        if present(key):
            out.setdefault(key, tail)
            continue
        vs, ps = struct.unpack_from('<QQ', key, 0)
        k = bytearray(key)
        w = words(key)
        mask = masks.get(ps, 0) & 0xFFFF if ps else 0
        plain = struct.unpack_from('<I', key, PAD)[0]
        if vs and not w[0]:
            seen = epilogue.get(key[:8])
            w[0] = seen.most_common(1)[0][0] if seen else 5
        if vs and not w[4] and key[:8] in order:
            w[4:7] = order[key[:8]]
        for r in range(16):
            if not mask >> r & 1 or (r < 8 and not plain >> r & 1):
                continue
            c, e = (12, 16) if r < 8 else (20, 24)
            q = r & 7
            if not w[c + q // 2] >> (16 * (q & 1)) & 0xFFFF:
                w[c + q // 2] |= 0x8000 << (16 * (q & 1))
            for at in (e, e + 2):
                if not w[at + q // 4] >> (8 * (q & 3)) & 0xFF:
                    w[at + q // 4] |= 0x80 << (8 * (q & 3))
        w[35] |= 2 | (8 if ps else 0) | mask << 16
        w[7] |= mask << 11 & ~dvc.word7_marks(dvc.FIXED16, dvc.WIDE_ALPHA)  # (port 2005: bits a mark may have)
        if vs:
            k[16:24], (tail, _) = chosen[key[:8]]
        ways = [n for n, _ in base[key[:8]].most_common(None if both else 1)] if key[:8] in base else [1]
        for first in ways if vs else [0]:
            w[35] = w[35] & ~1 | first
            struct.pack_into('<36I', k, WORDS, *w)
            out.setdefault(bytes(k), tail)
    return out


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('old', nargs='+')
    ap.add_argument('--learn')
    ap.add_argument('--shaders', required=True)
    ap.add_argument('--out')
    ap.add_argument('--both', action='store_true', help='1377 both ways where --learn has a shader drawn both ways (for the cache)')
    ap.add_argument('--check', action='store_true')
    a = ap.parse_args()
    dvc.load_plain_guess(a.shaders)
    old = []
    for path in a.old:
        streams, found = read(path)
        old += found
    learn = [r for r in read(a.learn)[1] if present(r[0])] if a.learn else []
    if a.check:
        # (every second record learned from, the others asked for: what a shader's own records tell of its other pipelines)
        alone = upgrade([r for r in old if not present(r[0])], learn[::2], dvc.PLAIN_GUESS, a.both)
        off = collections.Counter()
        by_pair = collections.defaultdict(list)
        for k in alone:
            by_pair[k[:16]].append(k)
        for key, _ in learn[1::2]:
            if key in alone:
                off['the same key'] += 1
                continue
            best = min((tuple(o for o in range(0, KEY, 4) if key[o:o + 4] != k[o:o + 4]) for k in by_pair.get(key[:16], [])),
                       key=len, default=('no such pair of shaders',))
            off[best] += 1
        print(f'pipeline_list_upgrade: {len(learn[1::2])} records of {a.learn}, the others learned from:')
        for what, n in off.most_common(14):
            print(f'  {n:6} ' + (what if isinstance(what, str) else 'differ at ' + ', '.join(map(str, what))))
    out = {k: t for k, t in learn}
    for k, t in upgrade(old, learn, dvc.PLAIN_GUESS, a.both).items():
        out.setdefault(k, t)
    print(f'pipeline_list_upgrade: {len(old)} records and {len(learn)} of the present build -> {len(out)}')
    if a.out:
        with open(a.out, 'wb') as f:
            f.write(struct.pack('<4sIII', b'RNPL', 9, KEY, streams))
            for k, t in out.items():
                f.write(struct.pack('<I', len(k) + len(t)) + k + t)


if __name__ == '__main__':
    main()
