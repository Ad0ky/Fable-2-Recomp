#!/usr/bin/env python3
"""Port 2362 (renut_fixed16_biased_clamp): a resolve with an exponent bias of a 16-bit fixed-point target (held as FP16). The shader's own
expression (shaders/host/resolve_clamp_scaled_ps.hlsl) and the lower bound the renderer gives it (render/draw.cpp ResolveFixed16Locked), worked
out for every kind of value and every bias, against the console: the target holds -32..32, the result is that times 2^bias, and what is past
the largest value stops there: finite in FP16, so that a fetch with the opposite adjust gives a number back.
  python tools/tests/fixed16_biased_resolve_test.py        (with the faults planted: each must be seen)"""
import math
import os
import re
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
GPU = os.path.join(ROOT, 'app', 'src', 'renut_engine', 'gpu')


def read(*parts):
    return open(os.path.join(GPU, *parts), encoding='utf-8').read().replace('\r\n', '\n')


def to_fp16(v):
    """The FP16 target's stored value (round to nearest even, past 65520 infinity)."""
    if v != v or math.isinf(v):
        return v
    if abs(v) >= 65520.0:
        return math.copysign(math.inf, v)
    if abs(v) < 2.0 ** -24 / 2:
        return 0.0
    e = max(math.floor(math.log2(abs(v))), -14) - 10
    return round(v / 2.0 ** e) * 2.0 ** e


def clamp(v, lo, hi):
    return min(max(v, lo), hi)


def result(shader, bound, v, bias, biased, unsigned_dest):
    text = shader[shader.index('    const float4 value = '):shader.rindex('}')] if 'const float4 value' in shader else shader[shader.index('    return '):shader.rindex('}')]
    text = re.sub(r'g_Textures\[.*?\]\.Load\(int3\(texel, 0\)\)', 'v', text)
    lines = [l.strip().rstrip(';') for l in text.strip().split('\n')]
    names = {'v': v, 'clamp': clamp, 'p': 0.0 if eval(bound, {'biased': biased, 'unsigned_dest': unsigned_dest}) else -32.0, 's': 2.0 ** bias}
    for line in lines:
        line = line.replace('g_Push.param0', 'p').replace('g_Push.scale.x', 's').replace('const float4 ', '')
        if line.startswith('return '):
            return to_fp16(eval(line[7:], names))
        name, value = line.split(' = ', 1)
        names[name] = eval(value, names)


def check(shader, draw):
    a = draw.index('    push.param0 =\n        ', draw.index('bool ResolveFixed16Locked(HostSurface *surface, HostTexture *dest, const plume::RenderRect &rect, uint32_t host_x,\n                          uint32_t host_y, float color_scale = 1.0f, uint32_t biased_slot'))
    bound = draw[a + len('    push.param0 ='):draw.index(';', a)]
    bound = ' '.join(bound.split())
    condition, rest = bound.split(' ? ')
    if rest != '0.0f : -32.0f':
        return 'the bounds are not 0 and -32: ' + rest
    condition = condition.replace('(dest->guest_format == GpuTextureFormat::Fmt16_16_16_16 || dest->guest_format == GpuTextureFormat::Fmt16_16)', 'unsigned_dest').replace('!biased', 'not biased').replace('&&', 'and')
    values = [0.0, 0.086, -0.086, 1.0, 31.9, 32.0, 32.1, -32.0, -33.0, 500.0, -500.0, 65504.0, -65504.0, math.inf, -math.inf]
    for v in values:
        for bias in range(-32, 32):
            for unsigned_dest in (False, True):
                got = result(shader, condition, v, bias, True, unsigned_dest)
                want = to_fp16(clamp(clamp(v, -32.0, 32.0) * 2.0 ** bias, -65504.0, 65504.0))
                if got != want:
                    return '%r with a bias of %d: %r, the console %r' % (v, bias, got, want)
                if math.isinf(got):
                    return '%r with a bias of %d is not finite' % (v, bias)
    if result(shader, condition, -1.0, 0, False, True) != 0.0 or result(shader, condition, -1.0, 0, False, False) != -1.0:
        return 'asura_renut_fixed16_bias\' own bound changed'
    for word in ('REXCVAR_GET(renut_fixed16_biased_clamp) && IsFixed16Surface(surface)', '!Mua2ScaledFixed16(surface) && banjo::renut_gpu::Fixed16ClampOn()',
                 'const uint32_t source_slot = biased ? biased_slot : SurfaceSampleSlotLocked(surface);'):
        if draw.count(word) != 1:
            return 'not in the renderer: ' + word
    if draw.index('REXCVAR_GET(renut_fixed16_biased_clamp) && ') > draw.index('               DrawCopyFromSlotLocked(biased_slot, dest, rect, host_x, host_y, exp_scale)) {'):
        return 'the plain biased copy comes first'
    return None


FAULTS = {
    'infinity past the largest value': ('return clamp(value * g_Push.scale.x, -65504.0, 65504.0);', 'return value * g_Push.scale.x;', 0),
    'the clamp after the bias': ('clamp(value * g_Push.scale.x, -65504.0, 65504.0)', 'clamp(value * g_Push.scale.x, -32.0, 32.0)', 0),
    'the target not clamped': ('g_Push.param0, 32.0)', 'g_Push.param0, 65504.0)', 0),
    'negative values lost': ('        !biased && (dest->guest_format', '        (dest->guest_format', 1),
}


def main():
    texts = [read('shaders', 'host', 'resolve_clamp_scaled_ps.hlsl'), read('render', 'draw.cpp')]
    wrong = check(*texts)
    if wrong:
        sys.exit('fixed16_biased_resolve_test: ' + wrong)
    for what, (old, new, which) in FAULTS.items():
        if texts[which].count(old) != 1:
            sys.exit('fixed16_biased_resolve_test: %s: %d places' % (what, texts[which].count(old)))
        planted = list(texts)
        planted[which] = planted[which].replace(old, new)
        wrong = check(*planted)
        print('planted (%s): %s' % (what, wrong or 'NOT SEEN'))
        if not wrong:
            sys.exit('fixed16_biased_resolve_test: failed')
    print('fixed16_biased_resolve_test: ok')


if __name__ == '__main__':
    main()
