"""Port 2231: builds and runs guest_thunk_reuse_test.cpp on the PC with the real FunctionDispatcher::AllocateThunk in it, and plants
mistakes that must be found. Needs a host C++ compiler (CXX, or clang++/g++); skipped without.
"""
import os
import pathlib
import shutil
import subprocess
import sys
import tempfile

ROOT = pathlib.Path(__file__).resolve().parents[2]
PLANTED = [
    ('mod->thunks.emplace(func, addr);', 'mod->thunks.emplace(func, addr + 4);'),
    ('if (reuse) mod->thunks.emplace(func, addr);', ''),
    ('    mod->next_thunk_address -= 4;\n    return 0;', '    mod->next_thunk_address -= 4;\n    mod->thunks.emplace(func, addr);\n    return 0;'),
    ('mod->thunks.find(func)', 'module_tables_[0].thunks.find(func)'),
]


def main():
    cxx = os.environ.get('CXX') or shutil.which('clang++') or shutil.which('g++') or \
        next((p for p in (r'C:\devkitPro\msys2\clang64\bin\clang++.exe', r'C:\Program Files\LLVM\bin\clang++.exe') if os.path.exists(p)), None)
    if not cxx:
        print('SKIP: no host C++ compiler')
        return 0
    src = (ROOT / 'sdk/src/system/function_dispatcher.cpp').read_text('utf-8').replace('\r\n', '\n')
    hdr = (ROOT / 'sdk/include/rex/system/function_dispatcher.h').read_text('utf-8').replace('\r\n', '\n')
    at = src.index('uint32_t FunctionDispatcher::AllocateThunk(')
    func = src[at:src.index('\n}\n', at) + 3]
    at = hdr.index('  struct ModuleTableInfo {')
    info = hdr[at:hdr.index('\n  };\n', at) + 6]
    # The table's entry goes with the module, and the thunks it knows with it.
    assert 'module_tables_.erase(table_it);' in src and 'thunks;' in info

    def run(func):
        with tempfile.TemporaryDirectory() as t:
            t = pathlib.Path(t)
            (t / 'allocate_thunk_cut.inc').write_text(func, 'utf-8')
            (t / 'table_info_cut.inc').write_text(info, 'utf-8')
            exe = t / 'test.exe'
            subprocess.run([cxx, '-std=c++20', '-O1', '-w', f'-I{t}', *(['-static'] if os.name == 'nt' else ['-pthread']),
                            str(pathlib.Path(__file__).with_suffix('.cpp')), '-o', str(exe)], check=True)
            return subprocess.run([str(exe)], capture_output=True, text=True, timeout=120)

    r = run(func)
    print(r.stdout.strip()[-800:])
    if r.returncode:
        return 1
    for right, wrong in PLANTED:
        assert func.count(right) == 1, right
        if run(func.replace(right, wrong)).returncode == 0:
            print('NOT FOUND, the planted mistake:', wrong or 'without ' + right)
            return 1
    print(f'{len(PLANTED)} planted mistakes found')
    return 0


if __name__ == '__main__':
    sys.exit(main())
