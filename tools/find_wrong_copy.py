"""find_wrong_copy.py: names the machine copy behind a wrong picture, from ONE run of the PC program (no build between).

For a fault the guard cannot see: it compares a copy with the original only up to the copy's first real call. In Project Gotham Racing 4 every
log was clean and the cars stood on their tails; one run of six minutes named one copy of 13,277 (sub_82445CB8, 2026-12-29).

The program reads the file named by the environment variable BANJO_HOT_LIVE_FILE ten times a second ("LO-HI,LO-HI;", hex addresses): the copies in it
are off while they stand there. This tool writes it: all on, all off, all on, then for every bit k of the copies' running number those with bit k = 1 off,
then those with bit k = 0 off. The scene must stay the same all along (a car that stands, a menu) and show the fault in the first picture and not in the second.

    python tools/find_wrong_copy.py run LIST PICTURES OUT START_S STEP_S [--in IDS.txt] [--off-first]
        start it together with the program. PICTURES: the folder the program puts a picture into every second or so. START_S: when the scene stands.
        STEP_S: 5 is enough for most (5 s x 31 steps for 13,277 copies). --in: only these copies (8 hex digits each). --off-first: all off until START_S
    python tools/find_wrong_copy.py sheet OUT SHEET.jpg [columns]        the steps' pictures side by side, each with its name (needs Pillow)
    python tools/find_wrong_copy.py name OUT PATTERN
        PATTERN, from bit 0 on: 1 = right in "bitNN_1off" (the copy's bit is 1), 0 = right in "bitNN_0off", ? = cannot tell.
        Both wrong for a bit: more than one copy has the fault (give the found ones out with --in and run again)."""
import glob, os, shutil, sys, time

REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))


def run(a):
    lst, shots, out = a[:3]; start, step = float(a[3]), float(a[4]); t0 = time.time()
    if '--in' in a:
        with open(a[a.index('--in') + 1]) as f: ids = f.read().split()
    else: ids = sorted(os.path.basename(p)[2:10] for p in glob.glob(REPO + '/app/generated/hot/n_8*.h'))
    ids = [i for i in ids if len(i) == 8]; bits = max(1, (len(ids) - 1).bit_length()); os.makedirs(out, exist_ok=True)
    with open(out + '/ids.txt', 'w') as f: f.write('\n'.join(ids))
    def put(off):
        with open(lst + '.new', 'w', newline='') as f: f.write(','.join('%s-%08X' % (i, int(i, 16) + 4) for i in off) + ';')
        for _ in range(50):
            try: return os.replace(lst + '.new', lst)
            except OSError: time.sleep(0.02)      # (the program has it open)
        raise SystemExit('cannot write ' + lst)
    steps = [('00_on', []), ('01_off', ids), ('02_on', [])]
    for k in range(bits):
        one = [i for n, i in enumerate(ids) if n >> k & 1]; zero = [i for n, i in enumerate(ids) if not n >> k & 1]
        steps += [('%02d_bit%02d_1off' % (3 + 2 * k, k), one), ('%02d_bit%02d_0off' % (4 + 2 * k, k), zero)]
    put(ids if '--off-first' in a else [])
    while time.time() - t0 < start: time.sleep(0.1)
    for name, off in steps:
        put(off); t1 = time.time(); time.sleep(step); new = [f for f in glob.glob(shots + '/*.png') if os.path.getmtime(f) >= t1 + step * 0.4]
        try:
            if new: shutil.copy(max(new, key=os.path.getmtime), '%s/%s.png' % (out, name))
        except OSError: new = []
        print(name, len(off), 'off, %.0f s' % (time.time() - t0), '' if new else 'NO PICTURE', flush=True)
    put([])


def sheet(a):
    from PIL import Image, ImageDraw
    fs = sorted(glob.glob(a[0] + '/*.png')); c = int(a[2]) if len(a) > 2 else 6; w, h = 330, 186; im = Image.new('RGB', (c * w, (len(fs) + c - 1) // c * h))
    for n, f in enumerate(fs):
        x = Image.open(f).convert('RGB').resize((w, h)); ImageDraw.Draw(x).text((90, 4), os.path.basename(f)[:-4], fill=(255, 255, 0)); im.paste(x, (n % c * w, n // c * h))
    im.save(a[1], quality=88); print(len(fs), 'pictures')


def names(ids, pattern): return [i for n, i in enumerate(ids) if n >> len(pattern) == 0 and all(c == '?' or (n >> k & 1) == int(c) for k, c in enumerate(pattern))]


def main(a):
    if len(a) < 3 or a[0] not in ('run', 'sheet', 'name'): print(__doc__); return 2
    if a[0] == 'run': run(a[1:])
    elif a[0] == 'sheet': sheet(a[1:])
    else:
        with open(a[1] + '/ids.txt') as f: print(' '.join('sub_' + i for i in names(f.read().split(), a[2])) or 'none')
    return 0


if __name__ == '__main__': sys.exit(main(sys.argv[1:]))
