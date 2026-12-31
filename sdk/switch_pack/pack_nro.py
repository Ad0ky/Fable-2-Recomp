#!/usr/bin/env python3
"""Port 2257: an NRO packed into a small loader (loader.c), about 0.4 of its size. The idea is mf2_nx 0.3.0's (MasaGratoR, GPL-3.0).

    python pack_nro.py PLAIN.nro PACKED.nro --loader LOADER.bin [--level 19] [--spare-mb 33]
    python pack_nro.py --unpack PACKED.nro PLAIN.nro
    python pack_nro.py --info ANY.nro

PACKED.nro: the loader; the program as one zstd frame (with its size and checksum) on pages of its own; then all that stood behind the
program in PLAIN.nro (icon, title, a romfs) byte for byte. The targets of the program's calls are written as addresses instead of distances first,
which packs 4 % better (the loader puts them back). A GLSL package in the program (the shaders a release NRO carries for the web installer, which
looks for them in the file) is repeated behind it all, where neither the loader nor hbloader reads it.

What is written is unpacked again and compared before the file is put in place. A program without the loader's block (rex/switch_program_pack.h)
cannot be packed. --unpack gives the plain NRO back exactly: for an emulator, or a tool that reads the program.

zstd: Python's own (3.14), the zstandard module, or the zstd program (ZSTD, or on the PATH). Exit code 3: there is none.
"""
import argparse
import array
import os
import shutil
import struct
import subprocess
import sys
import tempfile

PAGE = 0x1000
PARAMS_AT, PARAMS = 0x80, '<10Q'  # loader.h, RexPackParams
PARAMS_SIZE = struct.calcsize(PARAMS)
PARAMS_MAGIC = 0x4B50584552
BLOCK_MAGIC = b'RexProgramPack\x01\0'  # rex/switch_program_pack.h
BLOCK_SIZE = 88
LOADER_MAX = 0x80000


class Refused(Exception):
    pass


class NoZstd(Exception):
    pass


def up(v, a=PAGE):
    return (v + a - 1) // a * a


def header(d, what):
    """(size, three (offset, size), bss) of an NRO, looked at as hbloader would."""
    if len(d) < 0x80 or d[0x10:0x14] != b'NRO0':
        raise Refused(what + ' is no NRO')
    size, = struct.unpack_from('<I', d, 0x18)
    seg = [struct.unpack_from('<II', d, 0x20 + 8 * i) for i in range(3)]
    bss, = struct.unpack_from('<I', d, 0x38)
    end = 0
    for at, n in seg:
        if at != end or not n or n % PAGE:
            raise Refused(what + ': its segments are not whole pages in a row')
        end += n
    if end != size or size > len(d):
        raise Refused(what + ': its size is not that of its segments')
    return size, seg, bss


def params(d):
    """RexPackParams of a packed NRO, or None."""
    p = struct.unpack_from(PARAMS, d, PARAMS_AT) if len(d) >= PARAMS_AT + PARAMS_SIZE else (0,)
    return p if p[0] == PARAMS_MAGIC and p[2] else None


def calls(program, size, back):
    """The bl instructions of the first `size` bytes: distance -> address (or back), in instructions."""
    a = array.array('I')
    a.frombytes(program[:size])
    if a.itemsize != 4 or sys.byteorder != 'little':
        raise Refused('this Python has no 32-bit little-endian array')
    for i, w in enumerate(a):
        if w >> 26 == 0x25:
            a[i] = 0x94000000 | ((w - i if back else w + i) & 0x3FFFFFF)
    return a.tobytes() + program[size:]


def zstd_program():
    p = os.environ.get('ZSTD')
    if not p and os.name == 'nt' and os.path.exists(r'C:\devkitPro\msys2\usr\bin\zstd.exe'):
        p = r'C:\devkitPro\msys2\usr\bin\zstd.exe'
    return p or shutil.which('zstd')


def run_zstd(args, data):
    if not zstd_program():
        raise NoZstd
    with tempfile.TemporaryDirectory() as tmp:
        src, out = os.path.join(tmp, 'in'), os.path.join(tmp, 'out')
        with open(src, 'wb') as f:
            f.write(data)
        r = subprocess.run([zstd_program(), '-q', '-f', *args, src, '-o', out], capture_output=True)
        if r.returncode:
            raise Refused('zstd: ' + r.stderr.decode('utf-8', 'replace').strip())
        with open(out, 'rb') as f:
            return f.read()


def pack(data, level):
    log = max(10, min(27, (len(data) - 1).bit_length()))  # the window: all of it (the loader unpacks in one go and needs no room for it)
    try:
        from compression import zstd
        c = zstd.CompressionParameter
        return zstd.compress(data, options={c.compression_level: level, c.window_log: log, c.checksum_flag: 1, c.content_size_flag: 1})
    except ImportError:
        pass
    try:
        import zstandard
        p = zstandard.ZstdCompressionParameters.from_level(level, window_log=log, write_checksum=True, write_content_size=True)
        return zstandard.ZstdCompressor(compression_params=p).compress(data)
    except ImportError:
        pass
    return run_zstd(['--ultra', '-%d' % level, '--zstd=wlog=%d' % log, '--check'], data)


def unpack(frame, size):
    try:
        from compression import zstd
        out = zstd.decompress(frame, options={zstd.DecompressionParameter.window_log_max: 27})
    except ImportError:
        try:
            import zstandard
            out = zstandard.ZstdDecompressor(max_window_size=1 << 27).decompress(frame)
        except ImportError:
            out = run_zstd(['-d', '--long=27'], frame)
    if len(out) != size:
        raise Refused('the pack does not unpack to its size')
    return out


def shader_packages(d):
    """The GLSL packages in d ("BDKG", 1, count, 0, 32, data offset: the web installer's lib/nro.js), each whole."""
    out, at = [], d.find(b'BDKG')
    while at >= 0:
        if at + 32 <= len(d):
            version, count, dictionary, table, data = struct.unpack_from('<5I', d, at + 4)
            if version == 1 and dictionary == 0 and 0 < count <= 100000 and table == 32 and data == 32 + 56 * count and at + data <= len(d):
                end = max(struct.unpack_from('<II', d, at + 32 + 56 * i + 8) for i in range(count))
                size = data + sum(end)
                if at + size <= len(d):
                    out.append(d[at:at + size])
        at = d.find(b'BDKG', at + 1)
    return out


def packed(plain, loader, level, spare_mb):
    size, seg, _ = header(plain, 'the program')
    if params(plain):
        raise Refused('it is packed already')
    loader_size, loader_seg, loader_bss = header(loader, 'the loader')
    if loader_size != len(loader) or loader_bss or len(loader) > LOADER_MAX or any(loader[PARAMS_AT:PARAMS_AT + PARAMS_SIZE]):
        raise Refused('the loader is not one of loader.ld\'s')
    data_at = seg[2][0]
    block = plain.find(BLOCK_MAGIC, 0, size)
    if block < 0:
        raise Refused('the program has no block for the loader (rex/switch_program_pack.h)')
    if plain.find(BLOCK_MAGIC, block + 1, size) >= 0 or block % 8 or block < data_at or block + BLOCK_SIZE > size:
        raise Refused('the program\'s block for the loader is not once in its data')
    code = calls(plain[:size], seg[0][1], False)
    frame = pack(code, level)
    image = up(len(loader) + len(frame))
    out = bytearray(loader)
    struct.pack_into('<I', out, 0x18, image)
    struct.pack_into('<I', out, 0x34, image - loader_seg[2][0])
    out[0x40:0x60] = plain[0x40:0x60]  # the build id: a crash report names the program
    struct.pack_into(PARAMS, out, PARAMS_AT, PARAMS_MAGIC, len(loader), len(frame), image, size, block, spare_mb << 20, seg[0][1], len(plain), 0)
    out += frame
    out += bytes(image - len(out))
    out += plain[size:]
    for p in shader_packages(plain[:size]):
        out += bytes(-len(out) % 16)
        out += p
    return bytes(out)


def unpacked(d):
    p = params(d)
    if not p:
        raise Refused('it is not packed')
    image, _, _ = header(d, 'the NRO')
    _, at, n, whole, size, _, _, text, plain_bytes, _ = p
    if whole != image or at + n > image or not size <= plain_bytes <= size + len(d) - image or text > size:
        raise Refused('its pack is not where it says')
    program = calls(unpack(d[at:at + n], size), text, True)
    if header(program, 'the packed program')[0] != size:
        raise Refused('the packed program is no NRO')
    return program + d[image:image + plain_bytes - size]


def plain_file(path):
    """The bytes of an NRO as it was before it was packed (a plain one as it is). For tools that read the program."""
    with open(path, 'rb') as f:
        d = f.read()
    return unpacked(d) if params(d) else d


def write(path, data):
    tmp = path + '.tmp'
    with open(tmp, 'wb') as f:
        f.write(data)
    os.replace(tmp, path)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--unpack', action='store_true')
    ap.add_argument('--info', action='store_true')
    ap.add_argument('--loader')
    ap.add_argument('--level', type=int, default=19)
    ap.add_argument('--spare-mb', type=int, default=33)
    ap.add_argument('nro')
    ap.add_argument('out', nargs='?')
    a = ap.parse_args()
    if not a.info and not a.out or not (a.info or a.unpack or a.loader) or not 1 <= a.level <= 22 or not 0 <= a.spare_mb <= 256:
        ap.error('PLAIN.nro PACKED.nro --loader LOADER.bin, --unpack PACKED.nro PLAIN.nro, or --info ANY.nro')
    with open(a.nro, 'rb') as f:
        d = f.read()
    try:
        if a.info:
            p = params(d)
            print('%s: %d bytes, %s' % (a.nro, len(d), 'packed: %d of the program\'s %d, the loader %d' % (p[2], p[4], p[1]) if p else 'not packed'))
            return 0
        if a.unpack:
            plain = unpacked(d)
            write(a.out, plain)
            print('%s: %d bytes' % (a.out, len(plain)))
            return 0
        with open(a.loader, 'rb') as f:
            out = packed(d, f.read(), a.level, a.spare_mb)
        if unpacked(out) != d:
            raise Refused('what was packed does not come back the same')
        write(a.out, out)
        print('%s: %.1f MB packed to %.1f MB' % (os.path.basename(a.out), len(d) / 1e6, len(out) / 1e6))
        return 0
    except NoZstd:
        print('pack_nro: no zstd here (Python 3.14, the zstandard module or the zstd program)')
        return 3
    except Refused as e:
        print('pack_nro: %s: %s' % (a.nro, e))
        return 2


if __name__ == '__main__':
    sys.exit(main())
