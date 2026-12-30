#!/usr/bin/env python3
"""Port 2210: render/view_cull.inl leaves no draw out while somebody counts them: an occlusion query, the tile twin, or TAA / FSR 3.1, which find the
scene's camera by the draws of a frame. Counted() is compiled as it stands and asked in every state; both places that leave a draw out ask it first."""
import os
import re
import subprocess
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
SRC = open(os.path.join(ROOT, 'app', 'src', 'renut_engine', 'gpu', 'render', 'view_cull.inl'), encoding='utf-8').read()
bad = 0


def check(ok, what):
    global bad
    bad += not ok
    print(('ok    ' if ok else 'FAIL  ') + what)


def body(text, head):
    at = text.index(head)
    return text[at:text.index('\n}\n', at) + 3]


def asks_first(text):
    """In both functions Counted() comes before the first thing that can end in a draw left out."""
    for head, out in (('bool Outside(', 'Pass &pass ='), ('bool LeftOutAsRecorded(', '++s.recorded_out')):
        b = body(text, head)
        if 'if (Counted())' not in b or b.index('if (Counted())') > b.index(out):
            return False
    return True


check(asks_first(SRC), 'both places ask Counted() before a draw can be left out')
check(not asks_first(SRC.replace('if (Counted())', 'if (false)', 1)), 'noticed: one of the two no longer asks')
counted = body(SRC, 'inline bool Counted()')
PROGRAM = """#include <cstdio>
static bool key;
#define REXCVAR_GET(x) key
struct { bool active; } g_tile_twin;
namespace native { static bool g_occlusion_query_open; }
namespace fsr3 { static bool g_live; }
%s
int main(int n, char **) {
  key = n > 1;
  for (int i = 0; i < 8; ++i) {
    g_tile_twin.active = i & 1; native::g_occlusion_query_open = i & 2; fsr3::g_live = i & 4;
    std::printf("%%d", Counted());
  }
}
"""


def answers(function):
    with tempfile.TemporaryDirectory() as d:
        src, exe = os.path.join(d, 't.cpp'), os.path.join(d, 't.exe')
        open(src, 'w', encoding='utf-8').write(PROGRAM % function)
        subprocess.run(['clang++', '-std=c++20', '-O1', '-static', src, '-o', exe], check=True)
        return [subprocess.run([exe] + a, capture_output=True, text=True, check=True).stdout for a in ([], ['on'])]


WANT = ['01111111', '01110111']
check(answers(counted) == WANT, 'a query, the tile twin, TAA or FSR 3.1: counted; with renut_view_cull_beside_scene the last two are not')
check(answers(re.sub(r' \|\| \(fsr3::g_live[^;]*;', ';', counted)) != WANT, 'noticed: TAA and FSR 3.1 forgotten')
print('view_cull_counted_test: ' + ('FAIL' if bad else 'PASS'))
sys.exit(bad != 0)
