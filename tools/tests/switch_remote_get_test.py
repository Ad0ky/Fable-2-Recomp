"""Port 2175: switch_remote.py get asks the folder a name lies in what it is, so a file is fetched at once (it was listed as a folder first, which
failed after every try: about 21 s before the first byte). A made-up card, no network.
  python tools/tests/switch_remote_get_test.py"""
import os
import sys
import tempfile

sys.path.insert(0, os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__)))))
import switch_remote as sr

ROOT = '/switch/some-port'
CARD = {ROOT: {'a.toml': 3, 'big one.bin': 5}, ROOT + '/logs': {'x.log': 7, 'y.log': 9}, ROOT + '/empty': {}}
asked, short = [], set()


def sizes(host, remote):
    asked.append('list ' + remote)
    if remote not in CARD:
        raise IOError('550 not a folder')
    return dict(CARD[remote])


def get(host, remote, local, size=None):
    asked.append('get ' + remote)
    d, n = remote.rsplit('/', 1)
    if n not in CARD.get(d, {}):
        raise IOError('550 no such file')
    k = CARD[d][n] - (1 if n in short else 0)
    open(local, 'wb').write(b'.' * k)
    return k


sr.ftp_sizes, sr.ftp_get_file, sr.time.sleep = sizes, get, lambda s: None


def run(*rest):
    del asked[:]
    sys.argv = ['switch_remote.py', '--host', 'none', '--root', ROOT, 'get', *rest]
    try:
        sr.main()
        return None
    except (SystemExit, IOError) as e:
        return str(e) or 'ended'


bad = 0


def check(what, ok):
    global bad
    bad += not ok
    print('ok  ' if ok else 'BAD ', what)


with tempfile.TemporaryDirectory() as d:
    os.chdir(d)
    r = run('a.toml', 'here.toml')
    check('a file: one listing (its folder), then the file', r is None and asked == ['list ' + ROOT, 'get ' + ROOT + '/a.toml'] and os.path.getsize('here.toml') == 3)
    r = run('logs/y.log')
    check('a file further in, under its own name', r is None and asked[-1] == 'get ' + ROOT + '/logs/y.log' and len(asked) == 2 and os.path.getsize('y.log') == 9)
    r = run('big one.bin', 'b')
    check('a name with a space', r is None and os.path.getsize('b') == 5)
    r = run('logs', 'L')
    check('a folder: all its files', r is None and sorted(os.listdir('L')) == ['x.log', 'y.log'] and asked[:2] == ['list ' + ROOT, 'list ' + ROOT + '/logs'])
    r = run('empty', 'E')
    check('an empty folder', r is None and os.listdir('E') == [])
    short.add('a.toml')
    r = run('a.toml', 'cut.toml')
    check('a file that came short is an error', r is not None and '2 bytes here, 3 on the card' in r)
    short.clear()
    check('a name that is not there is an error', run('nothing.bin', 'n') is not None)
    os.chdir(os.path.dirname(os.path.abspath(__file__)))
print('%d BAD' % bad if bad else 'ALL OK')
sys.exit(bool(bad))
