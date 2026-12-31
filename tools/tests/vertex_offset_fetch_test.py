#!/usr/bin/env python3
"""Port 2333 (lp2-nx, ramonDias07): a vertex shader's texture fetch at a texel offset lands in its own texel.

1. The text, from the translator's own source on whole shader containers (tools/tests/xenos_recomp_build.py; skipped without clang): in a
   vertex shader every normalized fetch of a texture that one of them reads at an offset goes 1.5/1024 of a texel further; another
   texture's, a pixel shader's, a texel-addressed (port 1141 has those) and a cube's do not; RENUT_RECOMP_OFFSET_NUDGE=0: none.
2. The arithmetic: Lost Planet 2's bone texture (768 x 64, u = bone / 256 + 72 / 768) and other widths, in floats: with the nudge each
   fetch of a row's texels takes its own, without it many take the one before.
Run: python tools/tests/vertex_offset_fetch_test.py
"""
import math
import os
import re
import struct
import sys
import tempfile

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import xenos_recomp_build as xr  # noqa: E402

MAIN = r"""
#include "shader_recompiler.h"
#include <array>
#include <cstdio>
#include <cstring>
#include <vector>
static TextureFetchInstruction Fetch(uint32_t slot, TextureDimension dimension, int x, int y, int z, bool texels = false) {
    TextureFetchInstruction i{};
    i.opcode = FetchOpcode::TextureFetch;
    i.dstRegister = 1;
    i.dstSwizzle = 0 | (1 << 3) | (2 << 6) | (3 << 9);
    i.srcSwizzle = 0 | (1 << 2) | (2 << 4);
    i.magFilter = i.minFilter = i.mipFilter = 3;
    i.constIndex = slot;
    i.dimension = dimension;
    i.offsetX = x, i.offsetY = y, i.offsetZ = z;
    i.texCoordDenorm = texels;
    return i;
}
static void Shader(const char* name, bool pixel, const std::vector<TextureFetchInstruction>& fetches) {
    // One exec with all of them, and the end.
    ControlFlowInstruction cf[2]{};
    cf[0].exec.opcode = ControlFlowOpcode::ExecEnd;
    cf[0].exec.address = 1;
    cf[0].exec.count = uint32_t(fetches.size());
    uint32_t s = 0;
    for (size_t i = 0; i < fetches.size(); i++) s |= 1u << (2 * i);
    cf[0].exec.sequence = s;
    uint32_t a[4];
    std::memcpy(a, cf, 16);
    std::vector<uint32_t> ucode = {a[0], (a[1] & 0xFFFF) | (a[2] << 16), (a[2] >> 16) | (a[3] << 16)};
    for (const auto& f : fetches) {
        std::array<uint32_t, 3> w;
        std::memcpy(w.data(), &f, 12);
        ucode.insert(ucode.end(), w.begin(), w.end());
    }
    const uint32_t size = sizeof(ShaderContainer) + sizeof(VertexShader) + 64;
    std::vector<uint32_t> head(size / 4, 0);
    head[0] = 0x102A1100u | (pixel ? 0u : 1u);
    head[1] = size;
    head[2] = uint32_t(ucode.size() * 4);
    head[6] = sizeof(ShaderContainer);
    head[sizeof(ShaderContainer) / 4 + 1] = uint32_t(ucode.size() * 4);
    head.insert(head.end(), ucode.begin(), ucode.end());
    std::vector<uint8_t> bytes(head.size() * 4);
    for (size_t i = 0; i < head.size(); i++) {
        const uint32_t v = __builtin_bswap32(head[i]);
        std::memcpy(&bytes[i * 4], &v, 4);
    }
    ShaderRecompiler r;
    r.recompile(bytes.data(), "//common");
    std::printf("%s:", name);
    for (size_t at = r.out.find("tfetch"); at != std::string::npos; at = r.out.find("tfetch", at + 1))
        std::printf(" %s;", r.out.substr(at, r.out.find(';', at) - at).c_str());
    std::printf("\n");
}
int main() {
    const auto k1 = TextureDimension::Texture1D, k2 = TextureDimension::Texture2D, k3 = TextureDimension::Texture3D, kc = TextureDimension::TextureCube;
    Shader("bones", false, {Fetch(16, k2, 0, 0, 0), Fetch(16, k2, 2, 0, 0), Fetch(16, k2, 4, 0, 0), Fetch(17, k2, 0, 0, 0)});
    Shader("up", false, {Fetch(3, k2, 0, -2, 0), Fetch(4, k1, 0, 2, 0), Fetch(5, k3, 0, 0, 2), Fetch(6, k2, 0, 0, 2)});
    Shader("line", false, {Fetch(4, k1, 1, 0, 0)});
    Shader("texels", false, {Fetch(16, k2, 2, 0, 0, true), Fetch(17, kc, 2, 0, 0)});
    Shader("pixel", true, {Fetch(0, k2, 0, 0, 0), Fetch(0, k2, 1, 1, 0)});
}
"""

fails = []


def check(ok, what):
    if not ok:
        fails.append(what)


def f32(x):
    return struct.unpack('<f', struct.pack('<f', x))[0]


def lost(width, coordinate, offsets, rows, nudge):
    """Of rows, how many of each offset's fetches a point sampler gives another texel than the Xenos does."""
    out = []
    for k in offsets:
        n = 0
        for row in range(rows):
            u = f32(coordinate(row))
            place = f32(u + f32(f32(k + nudge) / width)) * width  # the sum as a float; the sampler's product cuts, it does not round up
            n += math.floor(place) != math.floor(coordinate(row) * width + 1e-3) + k
        out.append(n)
    return out


if not xr.available():
    print('vertex_offset_fetch_test: no clang: only the arithmetic')
else:
    with tempfile.TemporaryDirectory(prefix='vertex_offset_') as tmp:
        exe = xr.build(tmp, MAIN)
        on = dict(line.split(':', 1) for line in xr.run(exe).splitlines())
        off = dict(line.split(':', 1) for line in xr.run(exe, RENUT_RECOMP_OFFSET_NUDGE='0').splitlines())

    def offsets(text):
        found = re.findall(r'tfetch(?:2D|3D)Level\((s\d+)_[^;]*, float[23]\(([^()]*)\), 0\.0\)', text)
        return [(slot, [float(v) for v in values.split(',')]) for slot, values in found]

    n = 1.5 / 1024
    near = lambda a, b: len(a) == len(b) and all(s == t and len(v) == len(w) and all(abs(x - y) < 1e-6 for x, y in zip(v, w)) for (s, v), (t, w) in zip(a, b))  # noqa: E731
    want = {'bones': [('s16', [0, 0]), ('s16', [1, 0]), ('s16', [2, 0]), ('s17', [0, 0])],
            'up': [('s3', [0, -1]), ('s4', [0, 0]), ('s5', [0, 0, 1]), ('s6', [0, 0])],
            'line': [('s4', [0.5, 0])], 'texels': [('s16', [1, 0])], 'pixel': [('s0', [0, 0]), ('s0', [0.5, 0.5])]}
    nudged = {'bones': ('s16',), 'up': ('s3', 's5'), 'line': ('s4',), 'texels': (), 'pixel': ()}
    for name, plain in want.items():
        check(near(offsets(off[name]), plain), f'{name} with the switch at 0: {off[name]}')
        moved = [(s, [x + n if s in nudged[name] and not (name == 'line' and i == 1) else x for i, x in enumerate(v)]) for s, v in plain]
        check(near(offsets(on[name]), moved), f'{name}: {on[name]}')

bone = lambda b: b / 256 + 72 / 768  # noqa: E731
plain, better = lost(768, bone, (0, 1, 2), 512, 0.0), lost(768, bone, (0, 1, 2), 512, 1.5 / 1024)
check(plain == [0, 184, 328], f'the plain sum loses the texels lp2-nx counted: {plain}')
check(better == [0, 0, 0], f'with the nudge none is lost: {better}')
for width in (12, 48, 96, 100, 192, 256, 300, 512, 768, 1000, 1024, 2048):
    for step in (1, 3, 4):
        check(lost(width, lambda r: r * step / width, (0, 1, 2, 3), (width - 4) // step, 1.5 / 1024) == [0] * 4, f'width {width}, step {step}')
for f in fails[:12]:
    print('FAILED:', f)
print('vertex_offset_fetch_test:', 'FAILED' if fails else 'ok', f'(without the nudge {plain} of 512 bones read another texel)')
sys.exit(1 if fails else 0)
