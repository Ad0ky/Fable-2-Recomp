#!/usr/bin/env python3
"""Port 2352: two vertex declarations share converted vertices only when the conversion is the same.

Compiles the program's own vertex_format.cpp (its tuning, log and key headers replaced by a few lines) with
converted_copy_hash_test.cpp: random pairs of declarations with one host layout, their vertices converted; and with four faults
planted in ConvertedCopyHash, each of which has to be found.

    python tools/tests/converted_copy_hash_test.py
"""
import os
import re
import shutil
import subprocess
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__)))).replace('\\', '/')
SOURCE = ROOT + '/app/src/renut_engine/gpu/render/vertex_format.cpp'
CXX = shutil.which('clang++') or 'C:/devkitPro/msys2/clang64/bin/clang++.exe'
STUBS = {
    'renut_engine/gpu/log.h': '#define RGPU_WARN(...) ((void)0)\n#define RGPU_INFO(...) ((void)0)\n#define RGPU_ERROR(...) ((void)0)\n',
    'renut_engine/gpu/ultimate.h': '',
    'renut_engine/gpu/backend/backend.h': 'namespace renut::gpu { inline bool IsDeko3D() { return true; } }\n',
    'rex/cvar.h': '''namespace stub { struct Chain { Chain range(...) const { return *this; } Chain lifecycle(...) const { return *this; } }; }
namespace rex::cvar { enum class Lifecycle { kInitOnly }; }
#define REXCVAR_DEFINE_BOOL(name, value, ...) static bool cvar_##name = value; static const stub::Chain chain_##name = stub::Chain()
#define REXCVAR_DEFINE_INT32(name, value, ...) static int cvar_##name = value; static const stub::Chain chain_##name = stub::Chain()
#define REXCVAR_GET(name) cvar_##name
''',
}


def main():
    with open(SOURCE, encoding='utf-8') as f:
        source = f.read()
    asks = sorted(set(re.findall(r'banjo::renut_gpu::(\w+)\(\)', source)))
    stubs = dict(STUBS)
    stubs['renut_engine/gpu/banjo_renut_tuning.h'] = 'namespace banjo::renut_gpu {\n' + ''.join(
        'inline bool %s() { return %s; }\n' % (a, 'false' if 'Verify' in a else 'true') for a in asks) + '}\n'
    at = source.index('uint64_t ConvertedCopyHash(')
    body = source[at:source.index('\n}\n', at)]
    faults = [('', '')]
    for gone in ('uint64_t(e.guest_offset) << 32 | ', 'mix(type);', '|= u32(e.type.swizzle[c] & 7) << (10 + 3 * c)', ' | u32(e.type.is_signed) << 8'):
        assert body.count(gone) == 1, gone
        faults.append((gone, '|= 0' if gone.startswith('|=') else ''))
    bad = 0
    with tempfile.TemporaryDirectory() as tmp:
        tmp = tmp.replace('\\', '/')
        for name, text in stubs.items():
            os.makedirs(os.path.dirname(tmp + '/stub/' + name), exist_ok=True)
            with open(tmp + '/stub/' + name, 'w', encoding='utf-8') as f:
                f.write(text)
        for i, (gone, instead) in enumerate(faults):
            with open(tmp + '/vertex_format.cpp', 'w', encoding='utf-8') as f:
                f.write(source.replace(body, body.replace(gone, instead)) if gone else source)
            r = subprocess.run([CXX, '-std=c++23', '-O1', '-static', '-w', '-I', tmp + '/stub', '-I', ROOT + '/app/src', '-I', ROOT + '/sdk/include',
                                '-I', ROOT + '/app/thirdparty/plume', '-I', ROOT + '/app/thirdparty/reblue-XenosRecomp/XenosRecomp',
                                tmp + '/vertex_format.cpp', ROOT + '/tools/tests/converted_copy_hash_test.cpp', '-o', tmp + '/t.exe'],
                               stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
            if r.returncode:
                print(r.stdout.decode(errors='replace')[:3000])
                return 1
            r = subprocess.run([tmp + '/t.exe'], stdout=subprocess.PIPE)
            out = r.stdout.decode(errors='replace').strip().split('\n')[-1]
            good = (r.returncode == 0) == (not gone)
            bad += not good
            print('%s  %s: %s' % ('ok  ' if good else 'FAIL', "without '%s'" % gone.strip() if gone else 'as it is', out))
    print('all checks passed' if not bad else 'FAILED')
    return bad != 0


sys.exit(main())
