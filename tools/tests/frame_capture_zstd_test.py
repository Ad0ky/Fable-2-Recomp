"""Port 2405 (lego-lord-of-the-rings-nx): tools/frame_capture_read.py reads its files with Python 3.14's zstd or with the zstandard module (a
stand-in here), a file cut short as far as it goes, and says what it needs when there is neither.

    python tools/tests/frame_capture_zstd_test.py
"""
import os
import random
import sys
import tempfile
import types

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
sys.path.insert(0, os.path.join(ROOT, 'tools'))
try:
    from compression import zstd
    import numpy  # noqa: F401
except ImportError as e:
    print('frame_capture_zstd_test: SKIPPED, %s' % e)
    sys.exit(0)
import frame_capture_read as tool  # noqa: E402

bad = []
body = random.Random(1).randbytes(600000)
image = b'image width 4 height 2\n' + body
packed = zstd.compress(image)
with tempfile.TemporaryDirectory() as d:
    path = os.path.join(d, 'i.zst')
    open(path, 'wb').write(packed + zstd.compress(b'another frame'))
    if tool.read_image(path) != ({'width': 4, 'height': 2}, body):
        bad.append('a whole image')
    open(path, 'wb').write(packed[:len(packed) // 2])
    info, half = tool.read_image(path)
    if info['width'] != 4 or not half or not body.startswith(half):
        bad.append('an image cut short')
real = sys.modules['compression']
sys.modules['compression'] = None
try:
    sys.modules['zstandard'] = types.SimpleNamespace(ZstdDecompressor=lambda: types.SimpleNamespace(
        decompressobj=lambda: types.SimpleNamespace(decompress=lambda b: b'module ' + b)))
    if tool.unzstd(b'x') != b'module x':
        bad.append('the module')
    sys.modules['zstandard'] = None
    try:
        tool.unzstd(b'x')
        bad.append('neither: went on')
    except SystemExit as e:
        if '3.14' not in str(e):
            bad.append('neither: %s' % e)
finally:
    sys.modules['compression'] = real
print('frame_capture_zstd_test: %s' % ('NOT OK: ' + ', '.join(bad) if bad else 'ok'))
sys.exit(1 if bad else 0)
