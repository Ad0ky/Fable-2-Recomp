"""Port 2403 (legomovie-nx): tools/strong_symbols.py on small objects: a hook by address, a named one and one in an SDK object are found; a weak
one, a static one, one of another name and a mere call are not; the list of known ones.

    python tools/tests/strong_symbols_test.py
"""
import os
import shutil
import subprocess
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
TOOL = os.path.join(ROOT, 'tools', 'strong_symbols.py')
WEAK = '__attribute__((weak, noinline)) void %s(void) {}\n'
SOURCES = {
    'app.dir/generated/g_recomp.0.o': ''.join(WEAK % n for n in ('sub_82000010', 'sub_82000020', 'sub_82000030', 'rex_memcpy', 'sub_82000050')),
    'app.dir/generated/g_recomp.1.o': WEAK % 'sub_82000060' + 'void g_table(void) {}\n',
    'app.dir/src/hooks.o': 'void sub_82000010(void) {}\nvoid other(void) {}\nvoid sub_82009999(void) {}\n',
    'app.dir/src/named.obj': 'void rex_memcpy(void) {}\n',
    'sdk.dir/a.o': 'void sub_82000020(void) {}\n',
    'app.dir/src/quiet.o': WEAK % 'sub_82000030' + 'static void sub_82000050(void) {}\nvoid sub_82000060(void);\n'
                           'void call(void) { sub_82000050(); sub_82000060(); }\n',
}
bad = []


def run(*args):
    p = subprocess.run([sys.executable, TOOL, *args], capture_output=True, text=True)
    return p.returncode, p.stdout + p.stderr


def check(what, ok, got):
    if not ok:
        bad.append('%s: %r' % (what, got))


def main():
    clang = shutil.which('clang')
    if not clang or not shutil.which('llvm-nm'):
        print('strong_symbols_test: SKIPPED, no clang or llvm-nm')
        return 0
    with tempfile.TemporaryDirectory() as d:
        build, known = os.path.join(d, 'out'), os.path.join(d, 'known.txt')
        for name, text in SOURCES.items():
            path = os.path.join(build, name)
            os.makedirs(os.path.dirname(path), exist_ok=True)
            open(path + '.c', 'w').write(text)
            subprocess.run([clang, '-O0', '-c', path + '.c', '-o', path], check=True)
        r = run('--build', build)
        check('the three', r[0] == 1 and 'hooks.o: sub_82000010\n' in r[1] and 'named.obj: rex_memcpy\n' in r[1]
              and 'sdk.dir/a.o: sub_82000020\n' in r[1] and '3 of 6 weak generated functions replaced, 3 to look at' in r[1], r)
        r = run('--build', build, '--known', known, '--write')
        check('the list written', r[0] == 0 and open(known).read().count('\n') == 4, r)
        r = run('--build', build, '--known', known)
        check('all known', r[0] == 0 and '0 to look at, 0 gone' in r[1], r)
        text = open(known).read()
        open(known, 'w').write(''.join(line for line in text.splitlines(True) if 'rex_memcpy' not in line) + 'sub_82000060\n')
        r = run('--build', build, '--known', known)
        check('one new, one gone', r[0] == 1 and 'named.obj: rex_memcpy' in r[1] and 'not in the build: sub_82000060' in r[1]
              and 'hooks.o' not in r[1], r)
        r = run('--build', os.path.join(build, 'sdk.dir'))
        check('no generated objects', r[0] == 2, r)
    for b in bad:
        print('NOT OK:', b)
    print('strong_symbols_test: %s' % ('%d wrong' % len(bad) if bad else 'ok'))
    return 1 if bad else 0


if __name__ == '__main__':
    sys.exit(main())
