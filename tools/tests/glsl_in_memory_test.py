"""Port 2598 (nfsmw-nx, 2026-12-30): an installed shader package without a dictionary is taken into memory only when it fits, and is then unpacked
from there without one; anything that fails leaves the card's way as it was.
Run: python tools/tests/glsl_in_memory_test.py (exit 0: all pass)"""
import re, sys
from pathlib import Path

s = (Path(__file__).resolve().parents[2] / 'app/src/renut_engine/gpu/banjo_renut_deko3d.cpp').read_text(encoding='utf-8').replace('\r\n', '\n')
bad = []


def check(ok, what):
    if not ok:
        bad.append(what)


at = s.index('InstalledPackage &OpenInstalled() {')
opened = s[at:s.index('bool InstalledPackageOk()', at)]
part = opened[opened.index('// Port 2598'):]
check(opened.index('return fail(fmt::format("entry {} is not sound"') < opened.index('// Port 2598'), 'the entries are checked before their data is kept')
check(opened.index('if (h.dictSize) {', opened.index('p.data_offset')) < opened.index('// Port 2598'), 'a package with a dictionary goes its own way')
check('if (frames && frames <= most && plume::Deko3DHeapRoomBytes() >= frames + (256ull << 20))' in part, 'the size and the heap')
check('catch (const std::bad_alloc &)' in part, 'no memory')
check(part.index('if (read) {') < part.index('std::fclose(f)') < part.index('return;') < part.index('std::vector<uint8_t>().swap(p.data);') < part.index('p.file = f;'),
      'a failed read: the memory back and the card as before')
unpack = s[s.index('  if (installed && !f.data.empty()) {'):]
unpack = unpack[:unpack.index('} else if (installed) {')]
check(re.search(r'f\.ddict \? ZSTD_decompress_usingDDict\([^?]*:\s*ZSTD_decompressDCtx\(', unpack) is not None and 'in_memory = true;' in unpack, 'unpacked with the dictionary it has, or none')
print('\n'.join(bad) or 'the package is in memory, or on the card as before')
sys.exit(1 if bad else 0)
