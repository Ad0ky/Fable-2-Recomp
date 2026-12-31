#!/usr/bin/env python3
"""Port 2368 (mf2_nx 0.3.0, 2026-12-30): the overlay's frame number has one writer.

Beat counts the presents and writes the number at each. Until this port SeedBlock, once a second from the profiler's thread, wrote another
count into the same field: the overlay, which takes a frame for new when the number moved by one, missed one a second. The fields' writers are
read from switch_saltynx.cpp, a second of presents is played with them, and the old writer is planted back: it has to be found both ways.

    python tools/tests/saltynx_frame_number_test.py
"""
import os
import re
import sys

ROOT = os.path.abspath(os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..'))
SOURCE = os.path.join(ROOT, 'sdk', 'src', 'ui', 'switch_saltynx.cpp')


def writers(text):
    """The functions that write frame_number, in the order of the file."""
    found, name = [], None
    for line in text.replace('\r\n', '\n').split('\n'):
        head = re.match(r'(?:\w[\w:<>*&]*\s+)+\*?(\w+)\([^;]*\)\s*\{', line)
        if head:
            name = head[1]
        code = line.split('//')[0]
        if re.search(r'(?:->|\.)frame_number\s*(?:=[^=]|\+\+|\+=)', code):
            found.append(name)
    return found


def missed(who, presents=60, seconds=5, late=7):
    """Presents the overlay does not see as the next one: Beat's count, and the profiler's (behind by the presents before the block came)."""
    field = beat = count = 0
    last, lost = None, 0
    for i in range(presents * seconds):
        count += 1
        beat += count > late
        if 'Beat' in who:
            field = beat
        if 'SeedBlock' in who and i % presents == presents - 1:
            field = count
        lost += last is not None and field != last + 1 and count > late + 1
        last = field
    return lost


def main():
    text = open(SOURCE, encoding='utf-8').read()
    who = writers(text)
    fails = []
    if who != ['Beat']:
        fails.append(f'frame_number is written by {who}, not by Beat alone')
    if missed(who):
        fails.append(f'{missed(who)} presents missed')
    planted = text.replace('\r\n', '\n').replace('  block->fps_average = g_last_average;\n',
                                                 '  block->fps_average = g_last_average;\n  block->frame_number = g_last_frames;\n', 1)
    if writers(planted) != ['SeedBlock', 'Beat']:
        fails.append(f'the planted writer was not found: {writers(planted)}')
    if not missed(writers(planted)):
        fails.append('the planted writer loses no present')
    if missed([]) == 0:
        fails.append('no writer at all was not found')
    print('\n'.join('FAIL: ' + f for f in fails) or 'saltynx_frame_number: all pass')
    return bool(fails)


if __name__ == '__main__':
    sys.exit(main())
