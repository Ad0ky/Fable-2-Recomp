"""Port 836 (pes13-nx): tools/renut_shader_dump.py --scan: containers a game archive packs at any byte are found
(unaligned), the executable image's scan stays aligned, a missing or oversized file is skipped.

    python tools/tests/shader_dump_scan_test.py
"""
import os
import struct
import subprocess
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
TOOL = os.path.join(ROOT, 'tools', 'renut_shader_dump.py')


def container():
    # A version 0x0E container (XDK 2.0.2099 / 2135): magic, virtual size 0x20, physical size 8, three offsets.
    head = bytes([0x10, 0x2A, 0x0E, 0x00]) + struct.pack('>II', 0x20, 8) + struct.pack('>III', 0x18, 0x18, 0x1C)
    return head + bytes(0x20 - len(head)) + b'PHYSICAL'


def vertex_container(count, usage=0, before=0, room=4):
    """Port 2401: a version 0x11 vertex container with 'count' inputs of one usage, and room for 'room' of them."""
    head = bytes([0x10, 0x2A, 0x11, 0x01])
    virt = 0x24 + 0x24 + 4 * room
    info = struct.pack('>II', 0, 8) + bytes(0x10) + struct.pack('>III', before, count, 0) + struct.pack('>I', usage << 12 | 1) * room
    return head + struct.pack('>II', virt, 8) + bytes(4) + struct.pack('>III', 0, 0, 0x24) + bytes(8) + info + b'PHYSICAL'


def names(folder):
    return sorted(n for n in os.listdir(folder) if n.endswith('.bin'))


STUB = None


def run(*args):
    # The tool imports xxhash; a stand-in with the same name hashes the containers when the package is not installed
    # (the names only need to differ per content here).
    env = dict(os.environ)
    try:
        import xxhash  # noqa: F401
    except ImportError:
        env['PYTHONPATH'] = STUB
    return subprocess.run([sys.executable, TOOL, *args], capture_output=True, text=True, env=env)


def main():
    global STUB
    bad = []
    with tempfile.TemporaryDirectory() as d:
        STUB = os.path.join(d, 'stub')
        os.makedirs(STUB)
        open(os.path.join(STUB, 'xxhash.py'), 'w').write(
            'import hashlib\n\ndef xxh3_64_hexdigest(b):\n    return hashlib.blake2b(b, digest_size=8).hexdigest()\n')
        image = os.path.join(d, 'image.bin')
        open(image, 'wb').write(bytes(64))
        archive = os.path.join(d, 'dt04.img')
        open(archive, 'wb').write(bytes(3) + container() + bytes(5))  # at byte 3: unaligned
        out = os.path.join(d, 'out')
        r = run('--image', image, '--out', out)
        if r.returncode or names(out):
            bad.append('no --scan found something: %r %s' % (names(out), r.stderr[-200:]))
        r = run('--image', image, '--out', out, '--scan', archive, os.path.join(d, 'missing.img'))
        if r.returncode or len(names(out)) != 1 or not names(out)[0].startswith('ps_'):
            bad.append('the unaligned container was not found: %r %s' % (names(out), r.stderr[-200:]))
        if 'missing.img is not a file' not in r.stdout:
            bad.append('a missing file is not reported')
        sys.path.insert(0, os.path.join(ROOT, 'tools'))
        sys.path.insert(1, STUB)
        from renut_shader_dump import find_shader_headers
        for what, blob, found in (('three inputs', vertex_container(3), 1), ('all there is room for', vertex_container(4), 1),
                                  ('none', vertex_container(0), 1), ('a word in front', vertex_container(3, before=1), 1),
                                  ('filler for a count', vertex_container(12938949), 0), ('one too many', vertex_container(5), 0),
                                  ('one too many with a word in front', vertex_container(4, before=1), 0),
                                  ('usage 13', vertex_container(3, usage=13), 1), ('usage 14', vertex_container(3, usage=14), 0)):
            for pad in (0, 3):
                if len(find_shader_headers(bytes(pad) + blob, aligned=False)) != found:
                    bad.append('a vertex container with %s: not %d found' % (what, found))
        out2 = os.path.join(d, 'out2')
        r = run('--image', image, '--out', out2, '--scan', archive, '--scan-max-mb', '0')
        if r.returncode or names(out2) or 'larger than 0 MB' not in r.stdout:
            bad.append('an oversized file was read: %r' % r.stdout)
        # The image's own scan is aligned: the same bytes at an odd offset are not taken from the image.
        odd = os.path.join(d, 'odd.bin')
        open(odd, 'wb').write(bytes(3) + container())
        out3 = os.path.join(d, 'out3')
        r = run('--image', odd, '--out', out3)
        if r.returncode or names(out3):
            bad.append('the image scan became unaligned')
    for b in bad:
        print('FAIL:', b)
    print('shader_dump_scan_test:', 'FAILED' if bad else 'ok')
    return 1 if bad else 0


if __name__ == '__main__':
    sys.exit(main())
