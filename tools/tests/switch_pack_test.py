#!/usr/bin/env python3
"""Port 2257: the packed NRO.
  - sdk/switch_pack/pack_nro.py: what it packs comes back byte for byte; what it cannot pack it refuses;
  - sdk/switch_pack/loader.c, built here against a kernel made for it (switch_pack_kernel.c): the program stands as hbloader would have left it,
    on 2 MB, its heap right; it goes back to hbloader with nothing left behind; each thing that can go wrong stops with its own number;
  - the wiring: the build, the program's block, the heap, the code blocks and the return.
Run: python tools/tests/switch_pack_test.py
"""
import os
import random
import re
import struct
import subprocess
import sys
import tempfile
from concurrent.futures import ThreadPoolExecutor

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__)))).replace('\\', '/')
PACK = ROOT + '/sdk/switch_pack'
sys.path.insert(0, PACK)
import pack_nro as tool  # noqa: E402

fails = 0


def check(what, ok):
    global fails
    if not ok:
        fails += 1
        print('FAIL:', what)


def read(path):
    with open(ROOT + '/' + path, encoding='utf-8') as f:
        return f.read().replace('\r\n', '\n')


def nro(text, ro, data, bss, tail=b'', seed=1):
    """An NRO of pages: code with calls among its words, read-only data, and data with the loader's block."""
    r = random.Random(seed)
    words = [r.choice((0xD503201F, 0xAA0003E0, 0xF9400000 | r.randrange(1 << 20))) for _ in range(text // 4)]
    for i in range(64, text // 4, 7):
        words[i] = 0x94000000 | ((r.randrange(text // 4) - i) & 0x3FFFFFF)
    out = bytearray(struct.pack('<%dI' % len(words), *words))
    out += bytes(r.choice(b'abcdefgh') for _ in range(ro - 40000)) + r.randbytes(40000)
    d = bytearray(r.choice(b'\0\0\0\1\2') for _ in range(data))
    d[0x120:0x120 + tool.BLOCK_SIZE] = tool.BLOCK_MAGIC + struct.pack("<II", 1, 0) + bytes(tool.BLOCK_SIZE - 24)
    out += d
    out[0:0x80] = (struct.pack('<II', 0x14000020, 0) + b'HOMEBREW' + b'NRO0' + struct.pack('<III', 0, len(out), 0)
                   + struct.pack('<6I', 0, text, text, ro, text + ro, data) + struct.pack('<II', bss, 0) + r.randbytes(32) + bytes(32))
    return bytes(out) + tail


def glsl_package():
    texts = [b'void main() {}\n' * 40, b'in vec4 a;\n' * 90]
    data, table = b'', b''
    for i, t in enumerate(texts):
        table += struct.pack('<QIIII8I', 0x1000 + i, len(data), len(t), len(t), 4 * i, *([0] * 8))
        data += t
    return struct.pack('<4s7I', b'BDKG', 1, 2, 0, 32, 32 + len(table), 0, 0) + table + data


def refused(what, f, *args):
    try:
        f(*args)
    except tool.Refused:
        return
    check('refused: ' + what, False)


try:
    tool.pack(b'x' * 100, 3)
except tool.NoZstd:
    print('switch_pack_test: no zstd here (Python 3.14, the zstandard module or the program): not run')
    sys.exit(0)

with tempfile.TemporaryDirectory() as tmp:
    tmp = tmp.replace('\\', '/')
    # A loader for the tool: the real one's shape (three segments of pages, no bss, no params). The real one is compiled for the Switch.
    loader = bytearray(random.Random(3).randbytes(0x10000))
    loader[0:0x80] = (struct.pack('<II', 0x14000034, 0) + b'HOMEBREW' + b'NRO0' + struct.pack('<III', 0, 0x10000, 0)
                      + struct.pack('<6I', 0, 0xE000, 0xE000, 0x1000, 0xF000, 0x1000) + bytes(72))
    loader[0x80:0x80 + tool.PARAMS_SIZE] = bytes(tool.PARAMS_SIZE)
    loader = bytes(loader)
    package = glsl_package()
    assets = b'ASET' + struct.pack('<I6Q', 0, 56, 1000, 1056, 0x4000, 0, 0) + random.Random(4).randbytes(1000 + 0x4000 + 5)
    plain = bytearray(nro(0x300000, 0x90000, 0x31000, 0x123450, assets))
    at = 0x300000 + 0x5008
    plain[at:at + len(package)] = package
    plain = bytes(plain)
    size = 0x300000 + 0x90000 + 0x31000
    packed = tool.packed(plain, loader, 6, 33)
    check('it comes back', tool.unpacked(packed) == plain)
    check('smaller', len(packed) < len(plain))
    image = struct.unpack_from('<I', packed, 0x18)[0]
    check('the header', tool.header(packed, 'x')[0] == image and image % 4096 == 0 and packed[0x40:0x60] == plain[0x40:0x60])
    check('icon and title behind it, where the NRO ends', packed[image:image + len(assets)] == assets)
    check('the installer finds the shaders', packed.find(package, image) > 0 and tool.shader_packages(packed[image:]) == [package])
    calls = tool.calls(plain[:size], 0x300000, False)
    check('calls to addresses and back', calls != plain[:size] and calls[0x300000:] == plain[0x300000:size]
          and tool.calls(calls, 0x300000, True) == plain[:size])
    text_only = nro(0x20000, 0x10000, 0x2000, 0)
    check('without anything behind it', tool.unpacked(tool.packed(text_only, loader, 1, 0)) == text_only)
    refused('packed twice', tool.packed, packed, loader, 1, 33)
    refused('no block', tool.packed, plain.replace(tool.BLOCK_MAGIC, b'x' * 16), loader, 1, 33)
    refused('two blocks', tool.packed, plain[:size - 64] + tool.BLOCK_MAGIC + plain[size - 48:], loader, 1, 33)
    refused('a loader with a pack', tool.packed, plain, packed[:0x10000], 1, 33)
    refused('no loader', tool.packed, plain, loader[:-1], 1, 33)
    refused('no NRO', tool.packed, b'x' * 5000, loader, 1, 33)
    refused('unpack: not packed', tool.unpacked, plain)
    hurt = bytearray(packed)
    hurt[0x10000 + 5000] ^= 1
    try:
        came = tool.unpacked(bytes(hurt))
        check('a damaged pack is seen', False)
    except Exception:  # (the zstd in use names it its own way)
        pass

    zstd = ROOT + '/app/thirdparty/reblue-XenosRecomp/thirdparty/zstd/lib'
    exe = tmp + '/kernel.exe'
    sources = [zstd + '/' + n + '.c' for n in ('decompress/zstd_decompress', 'decompress/zstd_decompress_block', 'decompress/huf_decompress',
                                               'decompress/zstd_ddict', 'common/entropy_common', 'common/fse_decompress', 'common/zstd_common',
                                               'common/error_private', 'common/xxhash')]
    r = subprocess.run([os.environ.get('CC', 'clang'), '-std=gnu11', '-O1', '-Wall', '-DREX_PACK_TEST', '-DZSTD_DISABLE_ASM', '-DZSTD_LEGACY_SUPPORT=0', '-I' + zstd,
                        '-I' + PACK, '-I' + ROOT + '/sdk/include', ROOT + '/tools/tests/switch_pack_kernel.c', PACK + '/loader.c', *sources, '-o', exe],
                       capture_output=True, text=True)
    check('the loader compiles here: ' + r.stderr[:1500], r.returncode == 0)
    if r.returncode == 0:
        old = plain.replace(tool.BLOCK_MAGIC + struct.pack('<I', 1), tool.BLOCK_MAGIC + struct.pack('<I', 9))
        files = {'packed': packed, 'plain': plain, 'old': old, 'old_packed': tool.packed(old, loader, 1, 33)}
        for name, d in files.items():
            with open(tmp + '/' + name + '.nro', 'wb') as f:
                f.write(d)

        def case(name):
            which = ('old_packed', 'old') if name == 'old_program' else ('packed', 'plain')
            r = subprocess.run([exe, *(tmp + '/' + w + '.nro' for w in which), name], capture_output=True, text=True, timeout=120)
            return name, r.returncode == 0 and r.stdout.startswith('ok'), r.stdout + r.stderr

        names = ('normal', 'places', 'busy', 'stuck', 'pack_stays', 'other_loader', 'spare_lent', 'emulator', 'damaged', 'not_packed', 'no_process',
                 'no_heap_entry', 'endless', 'small_heap', 'lent_page', 'lent_bss', 'no_place', 'no_permission', 'old_program', 'emulator_no_heap')
        with ThreadPoolExecutor(4) as pool:
            for name, ok, text in pool.map(case, names):
                check(name + ': ' + text.strip(), ok)

# The wiring.
cmake = read('sdk/cmake/rexglue_switch.cmake')
check('the build packs', 'option(REXGLUE_NRO_PACK "Pack the NRO (sdk/switch_pack)" ON)' in cmake and '-P "${_REXGLUE_SWITCH_CMAKE_DIR}/pack_nro.cmake"' in cmake
      and '${_pack_cmd}' in cmake and '_unpacked.nro' in cmake and 'switch_program_pack.cpp' in cmake)
check('no zstd: the plain NRO', 'if(rc EQUAL 3)' in read('sdk/cmake/pack_nro.cmake') and 'FATAL_ERROR' in read('sdk/cmake/pack_nro.cmake'))
check('the app names zstd', 'ZSTD_DIR "${CMAKE_CURRENT_SOURCE_DIR}/thirdparty/reblue-XenosRecomp/thirdparty/zstd/lib"' in read('app/CMakeLists.txt'))
start, header = read('sdk/switch_pack/start.S'), read('sdk/switch_pack/loader.h')
fields = re.search(r'typedef struct \{([^}]*)\} RexPackParams;', header).group(1)
count = sum(len(m.split(',')) for m in re.findall(r'u64 ([^;]+);', fields))
check('the params are one size everywhere', count * 8 == tool.PARAMS_SIZE and '.zero   0x%X' % tool.PARAMS_SIZE in start)
check('the magic is one', '0x%Xull' % tool.PARAMS_MAGIC in header and 'REX_PROGRAM_PACK_MAGIC "RexProgramPack\\x01"' in read('sdk/include/rex/switch_program_pack.h'))
ld = read('sdk/switch_pack/loader.ld')
check('the loader must hold no address', 'ASSERT(SIZEOF(.rela.dyn) == 0' in ld and 'ASSERT(SIZEOF(.got) <= 0x20' in ld)
runtime, blocks = read('sdk/src/ui/runtime_switch.cpp'), read('sdk/src/ui/switch_code_blocks.cpp')
check('an emulator\'s heap begins behind the program', 'RexProgramPackInfo().heap_taken' in runtime and 'static_cast<char*>(addr) + taken' in runtime)
check('no second copy of a packed program', 'if (CamePacked()) return;' in blocks and blocks.index('if (CamePacked()) return;') < blocks.index('envGetOwnProcessHandle();\n  if (proc'))
check('the memory in front goes to the small blocks', 'range = {p.spare, p.spare_bytes};' in blocks)
check('the block is one size everywhere', 'sizeof(RexProgramPack) == %d,' % tool.BLOCK_SIZE in read('sdk/include/rex/switch_program_pack.h'))
check('the block is not read as a constant', 'volatile RexProgramPack g_rex_program_pack' in read('sdk/src/ui/switch_program_pack.cpp'))
print('switch_pack_test:', 'ok' if not fails else '%d FAILED' % fails)
sys.exit(1 if fails else 0)
