"""Ports 1064, 1065 and 2250: backend/scanout_rules.h (tools/tests/scanout_rules_test.cpp), as it is and with mistakes planted in port
2250's rule (sonic-free-riders-nx, boraeskicioglu, 2026-12-30: the frame shown where the console's video scaler shows it), and that the
box goes with the picture wherever a present is made or made again."""
import os
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
GPU = os.path.join(HERE, '..', '..', 'app', 'src', 'renut_engine', 'gpu')
CXX = os.environ.get('RT_CXX', 'C:/devkitPro/msys2/clang64/bin/clang++.exe')
PLANTED = (
    ('a size over the screen taken', 'given >= 64 && given <= screen ? given', 'given >= 64 ? given'),
    ('a size of a few pixels taken', 'given >= 64 && given <= screen ? given', 'given && given <= screen ? given'),
    ('the height of the width', 'side(scaled_h, screen_h), uint16_t(screen_w)', 'side(scaled_w, screen_h), uint16_t(screen_w)'),
    ('no display known', 'if (screen_w < 64 || screen_h < 64 || ', 'if ('),
    ('a source rect that ends early', 'rect[2] == w && rect[3] == h', 'rect[2] == w'),
    ('a source rect that starts late', 'rect[0] == 0 && rect[1] == 0 && rect[2]', 'rect[2]'),
    ('4:3 stretched in mode 1', '(mode > 1 || !box.Whole() || ', '(mode > 0 || !box.Whole() || '),
    ('4:3 with a size of its own left alone', '!box.Whole() || !SameShape', '!SameShape'),
    ('the key not asked', 'return mode > 0 && box', 'return box'),
    ('a frame of the screen\'s shape too', '!SameShape(src_w, src_h, box.screen_w, box.screen_h) &&', ''),
    ('a diagnostic view too', 'FrameShownWide(true, diagnostic_view,', 'FrameShownWide(true, false,'),
    ('in the corner', 'return {(float(out_w) - w) * 0.5f, (float(out_h) - h) * 0.5f, w, h};', 'return {0, 0, w, h};'),
    ('a window that is not 16:9', 'const bool wide = uint64_t(out_w) * box.screen_h > uint64_t(out_h) * box.screen_w;', 'const bool wide = true;'),
    ('a rounded size is another shape', '<= std::max(a, b)', '<= 0'),
)
# Where the box is handed on: (file, text, how often)
WIRED = (
    ('d3d/hooks/device.cpp', 'image.box = args.box;', 1),
    ('d3d/hooks/device.cpp', 'State().last_box = args.box;', 1),
    ('d3d/hooks/device.cpp', 'args.box = BoxOfSwap(', 1),
    ('backend/present.cpp', 'image.box = s.last_box;', 1),
    ('render/draw.cpp', 'image->box = box;', 1),
)


def main():
    if not os.path.exists(CXX):
        print('SKIPPED: no %s' % CXX)
        return 0
    header = open(os.path.join(GPU, 'backend', 'scanout_rules.h'), encoding='utf-8').read().replace('\r\n', '\n')
    env = dict(os.environ, PATH=os.path.dirname(CXX) + os.pathsep + os.environ['PATH'])
    bad = 0
    for name, text, times in WIRED:
        ok = open(os.path.join(GPU, name), encoding='utf-8').read().count(text) == times
        bad += not ok
        print('%s %s: %s' % ('ok  ' if ok else 'FAIL', name, text))
    with tempfile.TemporaryDirectory() as d:
        place = os.path.join(d, 'renut_engine', 'gpu', 'backend')
        os.makedirs(place)
        exe = os.path.join(d, 't.exe')
        for what, old, new in ((None, '', ''),) + PLANTED:
            assert what is None or header.count(old) == 1, what
            open(os.path.join(place, 'scanout_rules.h'), 'w', encoding='utf-8').write(header if what is None else header.replace(old, new))
            subprocess.run([CXX, '-std=c++20', '-O1', '-static', '-I', d, os.path.join(HERE, 'scanout_rules_test.cpp'), '-o', exe],
                           check=True, env=env)
            r = subprocess.run([exe], capture_output=True, text=True)
            ok = (r.returncode == 0) == (what is None)
            bad += not ok
            print('%s %s' % ('ok  ' if ok else 'FAIL', 'the rules: ' + r.stdout.strip() if what is None else 'planted, found: ' + what))
    print('%d failed' % bad if bad else 'all ok')
    return bad != 0


if __name__ == '__main__':
    sys.exit(main())
