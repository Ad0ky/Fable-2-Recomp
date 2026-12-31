#!/usr/bin/env python3
"""Port 2136 (pgr4-nx's find, 2026-12-30): the in-run A/B's number in the names of kept things (gpu/ab_kept.h, AbOfKept in render/draw.cpp).

A number that changes a specialisation word or the pipeline's key has to keep its name, or the off half draws by the on half's answers. So:
every number that render/draw.cpp compares in the functions those words and that key are made in is asked of the program's own AbNameOf and must
come back as it is. The listed ones must come back as 0, each must be a number the program compares somewhere, and only AbApply may write the word.
Exit code 0: all pass."""
import os
import re
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
SRC = os.path.join(HERE, '..', '..', 'app', 'src')
GPU = os.path.join(SRC, 'renut_engine', 'gpu')


def read(*p):
    return open(os.path.join(GPU, *p), encoding='utf-8').read()


def body(text, head):
    """The function's text from 'head' to the brace that closes it."""
    i = text.index(head)
    j = text.index('{', i)
    depth = 0
    for k in range(j, len(text)):
        depth += {'{': 1, '}': -1}.get(text[k], 0)
        if not depth:
            return text[i:k + 1]
    raise ValueError(head)


NUMBER = re.compile(r'(?:g_ab_off_plain|g_ab_off\.load\(std::memory_order_relaxed\)|\bab_off|\bab)\s*[!=]=\s*(\d+)')


def renderer(header, numbers, build):
    return names(header, numbers, 'AbRendererOf(n, %s)' % str(build).lower())


def names(header, numbers, ask='AbNameOf(n)'):
    """What the program's AbNameOf answers."""
    with tempfile.TemporaryDirectory() as d:
        src, exe = os.path.join(d, 't.cpp'), os.path.join(d, 't.exe')
        open(src, 'w', encoding='utf-8').write(header.replace('#pragma once', '') + '#include <cstdio>\n#include <initializer_list>\nint main() { for (int n : {%s}) std::printf("%%d ", '
                                               'banjo::renut_gpu::%s); }\n' % (', '.join(map(str, numbers)), ask))
        subprocess.run(['clang++', '-std=c++20', '-O1', src, '-o', exe], check=True)
        return list(map(int, subprocess.run([exe], capture_output=True, text=True, check=True).stdout.split()))


def main():
    bad = 0
    draw, header = read('render', 'draw.cpp'), read('ab_kept.h')
    makes = [body(draw, h) for h in ('u32 BoundHowOf(int ab_off)', 'u32 TypedFetchesOf(bool per_instance, int ab_off)',
                                     'FetchSpec FetchSpecWords(const SharedConstants &sc', 'PipelineKey MakeKey(const GuestDevice &device')]
    changing = {int(n) for t in makes for n in NUMBER.findall(t)}
    changing |= {int(n) for n in re.findall(r'\bab_off\s*[!=]=\s*(\d+)', draw)} - {0}  # every function that is given the half's number
    changing |= {306, 307, 312, 316}  # the scale, conversion and round-trip words, each behind a switch of its own
    changing = sorted(changing - {0})
    if len(changing) < 9:
        print('WRONG: only', changing, 'found'); bad += 1
    if names(header, changing) != changing:
        print('WRONG: a number that changes a kept answer has no name:', changing, names(header, changing)); bad += 1
    if names(header, [0]) != [0]:
        print('WRONG: 0'); bad += 1
    listed = [(int(a), int(b)) for a, b in re.findall(r'\{(\d+), (\d+)\},', header)]
    flat = [n for a, b in listed for n in (range(a, b + 1) if b - a < 100 else (a, (a + b) // 2, b))]
    if any(names(header, flat)):
        print('WRONG: a listed number has a name'); bad += 1
    every = '\n'.join(open(os.path.join(r, f), encoding='utf-8', errors='replace').read() for r, _, fs in os.walk(GPU) for f in fs
                      if f.endswith(('.cpp', '.h', '.inl')) and f != 'ab_kept.h')
    for a, b in listed:
        if a < 100000:
            for n in range(a, b + 1):
                if not re.search(r'(?:[!=]=\s*|AbOff\(\w+(?:\(\))?,\s*|\bOff\(\s*|AbTarget\w*\s*=\s*|SwapTargetBeforeClearLocked\([^\n]*,\s*)%d\b' % n, every):
                    print('WRONG: nothing compares', n); bad += 1
    writes = re.findall(r'^.*\bg_ab_off_kept\s*=[^=].*$', every, re.M)
    if len(writes) != 3 or 'g_ab_off_kept = on ? 0 : AbNameOf(part);' not in body(read('banjo_renut_tuning.cpp'), 'void AbApply(int target, bool on)'):
        print('WRONG: the word is written elsewhere, or not by AbApply:', writes); bad += 1
    # Port 2146: the memory predictor's numbers are none for the renderer.
    apply = body(read('banjo_renut_tuning.cpp'), 'void AbApply(int target, bool on)')
    if not re.search(r'const int part = AbRendererOf\(target, kPrefetchAbBuild\);[^\n]*\n\s*g_ab_off\.store\(on \? 0 : part,[^\n]*\n\s*g_ab_off_plain = on \? 0 : part;', apply):
        print('WRONG: AbApply gives the renderer another number'); bad += 1
    line = re.search(r'rex_runahead_ab_off_ = on \? 0 : (.*?);', apply)[1]
    helper = sorted({int(n) for n in re.findall(r'target == (\d+)', line)} | {n for a, b in re.findall(r'target >= (\d+) && target <= (\d+)', line) for n in range(int(a), int(b) + 1)})
    groups = list(range(623, 640))
    others = sorted({int(n) for n in re.findall(r'(?:[!=]=\s*|AbOff\(\w+(?:\(\))?,\s*)(\d{2,6})\b', every)} - set(helper))
    if len(helper) < 14 or len(others) < 300:
        print('WRONG: too few numbers found:', len(helper), len(others)); bad += 1
    for build in (False, True):
        want = [0] * len(helper) + [0 if build else n for n in groups] + [0 if build and n in groups else n for n in others]
        if renderer(header, helper + groups + others, build) != want:
            print('WRONG: the renderer\'s numbers, prefetch build', build); bad += 1
    if re.search(r'(?:\bab|g_ab_off_plain|g_ab_off\.load\([^)]*\))\s*[!=]=\s*(?:%s)\b|AbOff\(\w+(?:\(\))?,\s*(?:%s)\b' % (('|'.join(map(str, helper)),) * 2), every):
        print('WRONG: the renderer compares a number of the helper threads'); bad += 1
    if 'return banjo::renut_gpu::g_ab_off_kept;' not in body(draw, 'inline int AbOfKept()'):
        print('WRONG: AbOfKept reads another word'); bad += 1
    if names(header.replace('{1100, 1100},', '{83, 83},', 1), changing) == changing:
        print('WRONG: the test does not see a number that must not be listed'); bad += 1
    print('ok' if not bad else f'{bad} WRONG', f'({len(changing)} numbers that change a kept answer, {len(flat)} asked of those that do not)')
    return bool(bad)


if __name__ == '__main__':
    sys.exit(main())
