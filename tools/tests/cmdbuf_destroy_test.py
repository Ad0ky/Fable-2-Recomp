"""Port 2591 (nfsmw-nx, 2026-12-30): every deko3d command buffer is cleared and destroyed through plume's two functions
(Deko3DCmdBufClear and Deko3DCmdBufDestroy, port 1200): deko3d's own lose all but the newest 1 KB of a buffer's control memory.
Port 1200 said so, and the frame generator still destroyed its two buffers with deko3d's own, after a try that failed and at the end.
Run: python tools/tests/cmdbuf_destroy_test.py (exit 0: all pass)"""
import re, sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
PLAIN = re.compile(r'(?<![\w:])(?:::)?(dkCmdBuf(?:Clear|Destroy))\s*\(')
# (the two functions themselves, and the proof at the start, which counts what deko3d's own calls lose)
OWN = {'plume_deko3d_commands.cpp': ('Deko3DProveCtrlChunks', 'Deko3DCmdBufClear', 'Deko3DCmdBufDestroy')}


def bare(text):
    """the text without comments and strings, line for line"""
    text = re.sub(r'"(?:\\.|[^"\\\n])*"', '""', text)
    text = re.sub(r'//[^\n]*', '', text)
    return re.sub(r'/\*.*?\*/', lambda m: '\n' * m.group(0).count('\n'), text, flags=re.S)


def found(name, text):
    out, inside = [], ''
    for n, line in enumerate(bare(text).split('\n'), 1):
        m = re.match(r'\s*(?:static )?(?:void|bool) (\w+)\([^;]*$', line)
        if m:
            inside = m.group(1)
        for m in PLAIN.finditer(line):
            if inside not in OWN.get(name, ()):
                out.append((n, m.group(1)))
    return out


def main():
    bad, files = [], 0
    for top in ('app/src', 'app/thirdparty/plume', 'sdk/src'):
        for path in sorted((ROOT / top).rglob('*')):
            if path.suffix not in ('.cpp', '.h', '.inl', '.c') or not path.is_file():
                continue
            text = path.read_text(encoding='utf-8', errors='replace')
            if 'dkCmdBuf' not in text:
                continue
            files += 1
            bad += ['%s:%d: %s' % (path.relative_to(ROOT).as_posix(), n, what) for n, what in found(path.name, text)]
    # The test sees what it is for: the fault as it was, and not a comment, a longer name or the function itself.
    assert found('lsfg_present.cpp', 'static void LetGo() {\n  if (st.cmd)\n    dkCmdBufDestroy(st.cmd);\n}') == [(3, 'dkCmdBufDestroy')]
    assert found('x.cpp', 'void F() {\n  ::dkCmdBufClear (cmd);\n}') == [(2, 'dkCmdBufClear')]
    assert not found('x.cpp', '// dkCmdBufDestroy(cmd)\n/* dkCmdBufClear(\n) */ dkCmdBufClearColorFloat(cmd, 0);\nplume::Deko3DCmdBufDestroy(cmd);')
    assert not found('plume_deko3d_commands.cpp', '    void Deko3DCmdBufDestroy(DkCmdBuf cmd) {\n        dkCmdBufDestroy(cmd);\n    }')
    assert found('plume_deko3d_commands.cpp', '    void Other(DkCmdBuf cmd) {\n        dkCmdBufDestroy(cmd);\n    }')
    if files < 3:
        bad.append('only %d files name deko3d command buffers: the sources are not where this test looks' % files)
    print('\n'.join(bad) or '%d files: every command buffer goes through plume' % files)
    return 1 if bad else 0


if __name__ == '__main__':
    sys.exit(main())
