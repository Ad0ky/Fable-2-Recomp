#!/usr/bin/env python3
"""Port 2173 (renut_pre_pass): what plume reads out of a compiled shader's own header, on real shaders.

Whether a draw may be made in front of its view hangs on this: a pixel shader that kills pixels, gives a depth or a sample mask, or writes
memory. Each small shader here does one of these (or nothing, or only reads); uam compiles it, and the text of Deko3DDevice::loadCode
(plume_deko3d.cpp) says what it is. Then the four bits it looks at are taken away one at a time: each has to be missed.

  python tools/tests/pre_pass_headers_test.py
"""
import os, subprocess, sys, tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
PLUME = os.path.join(os.path.dirname(os.path.dirname(HERE)), 'app', 'thirdparty', 'plume')
CLANG, UAM = 'C:/devkitPro/msys2/clang64/bin/clang++.exe', 'C:/devkitPro/tools/bin/uam.exe'
F = '#version 460\nlayout(location=0) in vec4 a; layout(location=0) out vec4 o;\n'
V = '#version 460\nlayout(location=0) in vec4 p; layout(location=0) out vec4 a;\n'
SHADERS = [  # its name, stage and text, and what must be said of it (Deko3DPrePassGroup's facts)
    ('plain', 'frag', F + 'void main(){o=a;}', 0),
    ('texture', 'frag', F + 'layout(binding=0) uniform sampler2D t; void main(){o=texture(t,a.xy);}', 0),
    ('discard', 'frag', F + 'void main(){if(a.x<0.5)discard;o=a;}', 64),
    ('depth', 'frag', F + 'void main(){o=a;gl_FragDepth=a.z;}', 1024),
    ('sample mask', 'frag', F + 'void main(){o=a;gl_SampleMask[0]=int(a.x);}', 64),
    ('early tests', 'frag', F + 'layout(early_fragment_tests) in; void main(){o=a;}', 128),
    ('early tests and discard', 'frag', F + 'layout(early_fragment_tests) in; void main(){if(a.x<0.5)discard;o=a;}', 192),
    ('buffer store', 'frag', F + 'layout(std430,binding=0) buffer B{vec4 b[];}; void main(){o=a;b[int(a.x)]=a;}', 512),
    ('atomic', 'frag', F + 'layout(std430,binding=0) buffer B{uint b[];}; void main(){o=a;atomicAdd(b[int(a.x)],1u);}', 512),
    ('image store', 'frag', F + 'layout(rgba8,binding=0) uniform writeonly image2D m; void main(){o=a;imageStore(m,ivec2(a.xy),a);}', 512),
    ('image atomic', 'frag', F + 'layout(r32ui,binding=0) uniform uimage2D m; void main(){o=a;imageAtomicAdd(m,ivec2(a.xy),1u);}', 512),
    ('buffer read', 'frag', F + 'layout(std430,binding=0) readonly buffer B{vec4 b[];}; void main(){o=b[int(a.x)];}', 0),
    ('vertex plain', 'vert', V + 'void main(){gl_Position=p;a=p;}', 0),
    ('vertex buffer read', 'vert', V + 'layout(std430,binding=0) readonly buffer B{vec4 b[];}; void main(){gl_Position=b[gl_VertexID];a=p;}', 0),
    ('vertex buffer store', 'vert', V + 'layout(std430,binding=0) buffer B{vec4 b[];}; void main(){gl_Position=p;a=p;b[gl_VertexID]=p;}', 512),
]
PROGRAM = '''#include <cstdint>
#include <cstdio>
#include <cstring>
#include <vector>
#include "plume_deko3d_pre_pass_rules.h"
using namespace plume;
struct Variant { uint32_t vsInputs, preFacts; };
static void Read(const std::vector<uint8_t> &dksh, Variant *facts) {
@TEXT@}
int main(int count, char **names) {
    for (int i = 1; i < count; i++) {
        FILE *f = fopen(names[i], "rb");
        std::vector<uint8_t> dksh(1 << 20);
        dksh.resize(fread(dksh.data(), 1, dksh.size(), f));
        fclose(f);
        Variant v{};
        Read(dksh, &v);
        printf("%u\\n", v.preFacts);
    }
}
'''
MISTAKES = [('(w[0] >> 15 & 1u)', '0u'), ('(w[19] & 1u)', '0u'), ('(w[19] & 2u ?', '(false ?'), ('(w[0] >> 16 & 1u ? Group::kStores : 0) |', '')]


def main():
    code = open(os.path.join(PLUME, 'plume_deko3d.cpp'), encoding='utf-8').read()
    first = code.index('        if (facts) {\n            using Group = Deko3DPrePassGroup;')
    code = code[first:code.index('        {\n            // The DKSH header (uam', first)]
    bad = 0
    with tempfile.TemporaryDirectory() as tmp:
        made = []
        for k, (name, stage, text, right) in enumerate(SHADERS):
            source = os.path.join(tmp, 's%d.glsl' % k)
            open(source, 'w').write(text)
            made.append(os.path.join(tmp, 's%d.dksh' % k))
            subprocess.run([UAM, '-s', stage, '-o', made[-1], source], check=True)

        def Said(number, text):
            source, exe = os.path.join(tmp, 't%d.cpp' % number), os.path.join(tmp, 't%d.exe' % number)
            open(source, 'w').write(PROGRAM.replace('@TEXT@', text))
            subprocess.run([CLANG, '-std=c++20', '-O1', '-static', '-I', PLUME, source, '-o', exe], check=True)
            return [int(x) for x in subprocess.run([exe] + made, capture_output=True, text=True, check=True).stdout.split()]

        for (name, stage, text, right), said in zip(SHADERS, Said(0, code), strict=True):
            if said != right:
                print('WRONG: %s: it says %d, right is %d' % (name, said, right))
                bad += 1
        for k, (old, new) in enumerate(MISTAKES):
            if code.count(old) != 1 or Said(k + 1, code.replace(old, new)) == [s[3] for s in SHADERS]:
                print('NOT seen: without %s' % old)
                bad += 1
    print('pre_pass_headers_test: %s' % ('%d wrong' % bad if bad else 'ok, %d shaders' % len(SHADERS)))
    sys.exit(1 if bad else 0)


main()
