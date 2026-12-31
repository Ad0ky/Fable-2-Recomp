#!/usr/bin/env python3
"""Port 2556 (after itsv1eds's watchdogs-nx, 2026-12-30): another choice of anisotropic filtering in the menu reaches every texture. A
kept binding holds its sampler: fill_binds_test.py's world (the program's own FillTextures with its slots' last answers and its memo) with
a filtering that changes between two draws now and then, and the program's own BumpAllTextureBindings (render/textures.cpp), as surfaces.cpp's
LatchResolutionScaleLocked calls it. Every sampler word a fill leaves must be one of the new filtering. The global count alone (before
port 2556), and the function without each of its parts, must be noticed.

    python tools/tests/texture_options_test.py
"""
import pathlib
import shutil
import subprocess
import sys
import tempfile

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent))
import fill_binds_test as fill  # noqa: E402


def once(text, old, new):
    assert text.count(old) == 1, 'the text to change is gone: ' + old
    return text.replace(old, new)


def world(change):
    text = fill.CPP[:fill.CPP.index('int main() {')]
    text = once(text, 'TextureBinding BindTextureLocked(', 'u32 g_filtering = 0, g_changes = 0, g_old = 0, g_new = 0;\n' + change + 'TextureBinding BindTextureLocked(')
    text = once(text, '32 * (fetch.dword[3] & 7u)}', '32 * (fetch.dword[3] & 7u) + (g_filtering << 16)}')
    text = once(text, '    for (u32 c = r() % 3; c; --c) {\n', '    if (r() % 40 == 0) ++g_filtering, ++g_changes, OptionsChanged();\n    for (u32 c = r() % 3; c; --c) {\n')
    text = once(text, '    s.log = std::move(g_log), g_log.clear();\n', '''    s.log = std::move(g_log), g_log.clear();
    for (u32 bits = mask; bits; bits &= bits - 1)
      ++(g_draw_sc.sampler_indices[std::countr_zero(bits)] >> 16 == g_filtering ? g_new : g_old);
''')
    return text + '''int main() {
  for (u32 seed = 1; seed <= 60; ++seed)
    for (const bool key : {true, false})
      g_filtering = 0, Run(key, seed);
  std::printf("%u changes, %u slots with the filtering chosen last, %u with an older one", g_changes, g_new, g_old);
  return g_changes > 100 && g_new > 100000 && !g_old ? 0 : 1;
}
'''


def main():
    clang = shutil.which('clang++') or 'C:/devkitPro/msys2/clang64/bin/clang++.exe'
    if not pathlib.Path(clang).exists():
        print('skipped: no clang++')
        return 0
    read = lambda name: (fill.RENDER / name).read_text(encoding='utf-8', errors='replace').replace('\r\n', '\n')
    latch = fill.cut(read('surfaces.cpp'), 'if (LatchGraphicsOptionsLocked())', '\n  }\n')
    assert '\n    BumpAllTextureBindings();' in latch, 'surfaces.cpp no longer calls it where the options changed'
    all_of_them = fill.cut(read('textures.cpp'), '[[gnu::cold]] void BumpAllTextureBindings() {', '\n}\n', '\n}\n')
    call = 'void OptionsChanged() { BumpAllTextureBindings(); }\n'
    given = fill.parts()
    cases = {
        'real': all_of_them + call,
        'the global count alone, as before': 'void OptionsChanged() { ++g_texture_epoch; }\n',
        'without the counts': once(all_of_them, '    ++count;\n', '    (void)count;\n') + call,
        'without the filter': once(all_of_them, '  g_texture_epoch_filter.RaiseAll();\n', '') + call,
        'without the generation': once(all_of_them, '  ++g_texture_bind_gen;\n', '') + call,
        'without the global count': once(all_of_them, '  ++g_texture_epoch;\n', '') + call,
    }
    bad = 0
    with tempfile.TemporaryDirectory() as d:
        for i, (name, change) in enumerate(cases.items()):
            text = world(change)
            for mark, piece in given.items():
                text = text.replace(mark, piece)
            c, exe = pathlib.Path(d) / ('t%d.cpp' % i), pathlib.Path(d) / ('t%d.exe' % i)
            c.write_text(text, encoding='utf-8')
            r = subprocess.run([clang, '-std=c++20', '-O1', '-static', '-w', '-I', str(fill.RENDER), str(c), '-o', str(exe)], capture_output=True, text=True)
            if r.returncode:
                print(name, 'does not compile:\n', r.stderr[:4000])
                return 1
            r = subprocess.run([str(exe)], capture_output=True, text=True, timeout=200)
            print(name + ':', r.stdout.strip() or 'code %d' % r.returncode)
            if (r.returncode == 0) != (name == 'real'):
                print('FAIL' if name == 'real' else 'FAIL: not noticed')
                bad += 1
    print('ok' if not bad else '%d faults' % bad)
    return bad != 0


if __name__ == '__main__':
    sys.exit(main())
