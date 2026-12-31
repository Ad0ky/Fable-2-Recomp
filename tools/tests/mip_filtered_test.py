"""Port 2519 (FNV-NX, CypherNoodle, 2026-12-30): a scaled resolve destination's host levels made with one filtered sample a texel.

texture_mip_ps.hlsl's two ways and textures.cpp's constants for them, taken from their text, on a model of the linear filter (float32
positions, weights of 1/256, as the GPU's) against the mean of the 2x2 texels: every texel of every level, for sizes with an odd edge
and of one texel too. With planted mistakes."""
import os
import random
import re
import struct
import sys

ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..')
GPU = os.path.join(ROOT, 'app', 'src', 'renut_engine', 'gpu')


def read(*p):
    with open(os.path.join(GPU, *p), encoding='utf-8', newline='') as f:
        return f.read().replace('\r\n', '\n')


def f32(x):
    return struct.unpack('<f', struct.pack('<f', x))[0]


def program(shader, cpu):
    """The two files' arithmetic as Python: (push constants of a level) and (the shader's texel)."""
    shader = re.sub(r'//[^\n]*', '', shader)
    cpu = cpu[cpu.index('\nUtilityPush MipPush('):]
    cpu = cpu[:cpu.index('\n}\n')]
    push = {}
    for name in ('scale[0]', 'scale[1]', 'translate[0]', 'translate[1]'):
        push[name] = re.search(r'push\.%s = ([^;]+);' % re.escape(name), cpu).group(1)
        push[name] = re.sub(r'(\d)f\b', r'\1', push[name])
    size = re.search(r'const float width = float\((.*?)\), height = float\((.*?)\);\n', cpu)
    size = [s.replace('std::', '').replace('u,', ',').replace('t.', 't_') for s in size.groups()]
    uv = re.search(r'SampleLevel\(g_Samplers\[NonUniformResourceIndex\(g_Push\.samplerIndex\)\], (.*?), 0\.0\);', shader).group(1)
    near = re.search(r'const int2 near = ([^;]+);', shader).group(1)
    far = re.search(r'const int2 far = ([^;]+);', shader).group(1)
    loads = re.findall(r'source\.Load\(int3\((.*?), 0\)\)', shader)
    end = re.search(r'return sum \* ([\d.]+);', shader).group(1)
    assert len(loads) == 4, loads
    return push, size, uv, near, far, loads, float(end)


def texels(prog, image, alloc, level):
    push, size, uv, near, far, loads, end = prog
    env = {'max': max, 't_alloc_width': alloc[0], 't_alloc_height': alloc[1], 'rom': level}
    width, height = (float(eval(s.replace('from', 'rom'), env)) for s in size)
    p = {k: f32(eval(v, {'width': width, 'height': height})) for k, v in push.items()}
    w, h = len(image[0]), len(image)

    def at(x, y):
        return image[min(max(y, 0), h - 1)][min(max(x, 0), w - 1)]
    for y in range(max(1, h >> 1)):
        for x in range(max(1, w >> 1)):
            c = []
            for axis, v in enumerate((x, y)):
                position = v + 0.5
                g = f32(eval(uv.replace('position.xy', 'P').replace('g_Push.scale', 'S'), {'P': position, 'S': p['scale[%d]' % axis]}))
                at_texel = g * (w, h)[axis] - 0.5
                c.append(round(at_texel * 256) / 256)
            x0, y0 = int(c[0] // 1), int(c[1] // 1)
            fx, fy = c[0] - x0, c[1] - y0
            filtered = ((at(x0, y0) * (1 - fx) + at(x0 + 1, y0) * fx) * (1 - fy) + (at(x0, y0 + 1) * (1 - fx) + at(x0 + 1, y0 + 1) * fx) * fy)
            n, f = [], []
            for axis, v in enumerate((x, y)):
                e = {'int2': int, 'min': min, 'N': v + 0.5, 'T': p['translate[%d]' % axis]}
                n.append(eval(near.replace('position.xy', 'N'), e))
                f.append(eval(far.replace('g_Push.translate', 'T'), dict(e, near=n[-1])))
            total = 0.0
            for l in loads:
                l = {'near': 'near.x, near.y', 'far': 'far.x, far.y'}.get(l, l)
                i, j = (eval(s, {'nx': n[0], 'ny': n[1], 'fx': f[0], 'fy': f[1]}) for s in
                        re.sub(r'(near|far)\.(\w)', lambda m: m.group(1)[0] + m.group(2), l).split(', '))
                if not (0 <= i < w and 0 <= j < h):
                    yield None, None, 'a load outside the source at (%d, %d)' % (x, y)
                    return
                total += image[j][i]
            mean = sum(image[min(2 * y + b, h - 1)][min(2 * x + a, w - 1)] for a in (0, 1) for b in (0, 1)) / 4
            yield filtered, total * end, mean


def wrong(shader, cpu):
    """What is wrong with the two, or ''."""
    text = re.sub(r'//[^\n]*', '', shader)
    if not re.search(r'if \(g_Push\.param1 != 0\.0\)\s*return source\.SampleLevel\(', text):
        return 'the filtered way is not asked for by param1'
    if 'filtered ? kLinearClampSamplerSlot : kPointClampSamplerSlot' not in cpu or 'push.param1 = filtered ? 1.0f : 0.0f;' not in cpu:
        return 'the filtered way without the linear sampler'
    formats = re.search(r'g_ab_off_plain != 2519 &&([^;]+);', cpu)
    if not formats or set(re.findall(r'RenderFormat::(\w+)', formats.group(1))) != {'R8G8B8A8_UNORM', 'B8G8R8A8_UNORM', 'R8G8_UNORM', 'R8_UNORM'}:
        return 'a format whose filter was not looked at'
    if 'REXCVAR_GET(renut_resolve_mips_filtered) && IsDeko3D();' not in cpu:
        return 'not for deko3d alone, or without its key'
    if cpu.count('const UtilityPush push = MipPush(t, ') != 2 or 'MipPush(t, level - 1, source)' not in cpu or 'MipPush(t, i, source)' not in cpu:
        return 'a level is made with other constants'
    prog = program(shader, cpu)
    rng = random.Random(2519)
    for alloc in ((1, 1), (1, 9), (2, 2), (3, 5), (64, 36), (33, 17), (1600, 6), (6, 900), (1919, 3), (2560, 2)):
        for level in range(3):
            w, h = max(1, alloc[0] >> level), max(1, alloc[1] >> level)
            image = [[rng.randrange(256) for _ in range(w)] for _ in range(h)]
            for filtered, loaded, mean in texels(prog, image, alloc, level):
                if filtered is None:
                    return mean
                if abs(filtered - mean) > 1e-3 or abs(loaded - mean) > 1e-9:
                    return '%sx%s: filtered %.3f, loaded %.3f, the mean is %.3f' % (w, h, filtered, loaded, mean)
    return ''


PLANTED = (
    ('the corner of the texel before', 0, 'position.xy * g_Push.scale', '(position.xy - 0.5) * g_Push.scale'),
    ('the size of the level drawn', 1, 't.alloc_width >> from', 't.alloc_width >> (from + 1)'),
    ('half the positions', 1, 'push.scale[0] = 2.0f / width;', 'push.scale[0] = 1.0f / width;'),
    ('width and height exchanged', 1, 'push.scale[1] = 2.0f / height;', 'push.scale[1] = 2.0f / width;'),
    ('past the last texel', 1, 'push.translate[0] = width - 1.0f;', 'push.translate[0] = width;'),
    ('no clamp', 0, 'min(near + 1, int2(g_Push.translate))', 'near + 1'),
    ('a texel twice', 0, 'int3(far.x, near.y, 0)', 'int3(near.x, near.y, 0)'),
    ('another weight', 0, 'return sum * 0.25;', 'return sum * 0.5;'),
    ('the point sampler', 1, 'filtered ? kLinearClampSamplerSlot : kPointClampSamplerSlot', 'kPointClampSamplerSlot'),
    ('floats filtered too', 1, 'format == plume::RenderFormat::R8_UNORM)', 'format == plume::RenderFormat::R16G16B16A16_FLOAT)'),
    ('the wrong level', 1, 'MipPush(t, i, source)', 'MipPush(t, i + 1, source)'),
)


def main():
    files = [read('shaders', 'host', 'texture_mip_ps.hlsl'), read('render', 'textures.cpp')]
    bad = 0
    found = wrong(*files)
    bad += bool(found)
    print('FAIL ' + found if found else 'ok   both ways are the mean of the four texels')
    for what, which, old, new in PLANTED:
        assert files[which].count(old) == 1, (what, files[which].count(old))
        changed = list(files)
        changed[which] = changed[which].replace(old, new)
        found = wrong(*changed)
        bad += not found
        print('%s planted: %s%s' % ('ok  ' if found else 'FAIL', what, ' (%s)' % found if found else ' was not found'))
    print('%d failed' % bad if bad else 'all ok')
    return bad != 0


if __name__ == '__main__':
    sys.exit(main())
