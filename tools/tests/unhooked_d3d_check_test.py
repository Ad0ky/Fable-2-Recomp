#!/usr/bin/env python3
"""tools/unhooked_d3d_check.py (port 772): the two XDKs' forms found, near misses not, and a binding seen wherever it is written.

    python tools/tests/unhooked_d3d_check_test.py
"""
import os
import subprocess
import sys
import tempfile

TOOLS = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..')
sys.path.insert(0, TOOLS)
import unhooked_d3d_check as u  # noqa: E402

bad = 0


def check(what, ok):
    global bad
    print(('ok      ' if ok else 'FAILED  ') + what)
    bad += not ok


# the function's instructions, from the instructions' meaning; the offsets are the XDK's
def form(count, elements, size=12):
    return ['mflr r12', 'bl 0x82001000', 'stwu r1,-112(r1)', 'lwz r31,%d(r3)' % count, 'mr r30,r4', 'lwz r29,0(r5)', 'mr r11,r31',
            'cmplw cr6,r31,r29', 'blt cr6,0x82000228', 'mr r11,r29', 'addi r10,r31,1', 'cmplwi cr6,r30,0', 'stw r10,0(r5)', 'beq cr6,0x82000278',
            'addi r4,r3,%d' % elements, 'mulli r5,r11,%d' % size, 'mr r3,r30', 'bl 0x82001100', 'cmplw cr6,r29,r31', 'ble cr6,0x82000278',
            'lis r11,-32241', 'mulli r10,r31,%d' % size, 'addi r11,r11,-32504', 'add r10,r10,r30', 'lwz r9,0(r11)', 'stw r9,0(r10)',
            'addi r1,r1,112', 'b 0x82001200']


check('XDK 2.0.2099', u.get_declaration(form(8, 36)) == (8, 36))
check('XDK 2.0.11164', u.get_declaration(form(24, 52)) == (24, 52))
check('elements of another size', u.get_declaration(form(24, 52, 8)) is None)
check('elements elsewhere', u.get_declaration(form(24, 56)) is None)
check('the count not given back', u.get_declaration([c for c in form(24, 52) if c != 'stw r10,0(r5)']) is None)
check('a short function', u.get_declaration(['lwz r3,24(r3)', 'blr']) is None)
check('an empty one', u.get_declaration([]) is None)


def text(name, code):
    return 'DEFINE_REX_FUNC(%s) {\n\tREX_FUNC_PROLOGUE();\n' % name + ''.join('\t// %s\n\tctx.r3.u64 = 0;\n' % c for c in code) + '}\n\n'


def run(gen, hooks, *more):
    p = subprocess.run([sys.executable, os.path.join(TOOLS, 'unhooked_d3d_check.py'), '--gen', gen, '--hooks', hooks, *more], capture_output=True, text=True)
    return p.returncode, p.stdout


with tempfile.TemporaryDirectory() as t:
    gen, hooks = os.path.join(t, 'gen'), os.path.join(t, 'src', 'd3d')
    os.makedirs(gen)
    os.makedirs(hooks)

    def write(path, s):
        open(path, 'w', encoding='utf-8', newline='').write(s)

    write(os.path.join(gen, 'renut_recomp.0.cpp'), text('sub_82000200', form(24, 52)) +
          'DEFINE_REX_FUNC(sub_82000400) {\n\t// bl 0x82000200\n\tsub_82000200(ctx, base);\n\t// blr\n}\n')
    # the base's own file: the hook's body, and its binding only in a comment
    write(os.path.join(hooks, 'shader.cpp'), '//   BANJO_RENUT_HOOK(sub_82000200, D3DVertexDeclaration_GetDeclaration_hook);\n')
    code, out = run(gen, os.path.join(t, 'src'))
    check('linked and not bound: said, with its address and callers', code == 0 and 'WARNING' in out and 'sub_82000200, 1 direct calls' in out)
    check('the line to add', 'BANJO_RENUT_HOOK(sub_82000200, D3DVertexDeclaration_GetDeclaration_hook);' in out)
    check('--strict fails', run(gen, os.path.join(t, 'src'), '--strict')[0] == 1)
    for macro in ('BANJO_RENUT_UNHOOKED_HOOK', 'BANJO_HOT_HOOK', 'BANJO_D3D_CENSUS_HOOK', 'if (BANJO_RENUT_HOOK_RUNS'):
        write(os.path.join(hooks, 'game.cpp'), macro + '(sub_82000200, D3DVertexDeclaration_GetDeclaration_hook);\n')
        check(macro + ' is no binding', run(gen, os.path.join(t, 'src'), '--strict')[0] == 1)
    for macro in ('BANJO_RENUT_HOOK_SHARED', 'BANJO_RENUT_HOOK_RAW', 'REX_HOOK'):
        write(os.path.join(hooks, 'game.cpp'), macro + '(sub_82000200, D3DVertexDeclaration_GetDeclaration_hook);\n')
        check(macro + ' is one', run(gen, os.path.join(t, 'src'), '--strict')[0] == 0)
    write(os.path.join(hooks, 'game.cpp'), 'BANJO_RENUT_HOOK(sub_82000200, D3DVertexDeclaration_GetDeclaration_hook);  // bound\n')
    code, out = run(gen, os.path.join(t, 'src'), '--strict')
    check('bound: quiet', code == 0 and 'WARNING' not in out and 'hooked' in out)
    write(os.path.join(gen, 'renut_recomp.0.cpp'), text('sub_82000200', ['li r3,1', 'blr']))
    code, out = run(gen, os.path.join(t, 'src'), '--strict')
    check('a game without it', code == 0 and 'none that needs' in out)
    os.remove(os.path.join(gen, 'renut_recomp.0.cpp'))
    check('no generated code: said, no failure of a build', run(gen, os.path.join(t, 'src'))[0] == 0)

# Port 2179: the writers of a tiled frame's packets. The instructions are written from what they do: the call of KickOff, the segments' room
# check at the device + 'seg', the word, the write pointer kept.
def writer(seg, k, through='r3', before=('mr r31,r3', 'bl 0x82002000')):
    return [*before, 'addi %s,r31,%d' % (through, seg), 'lwz r11,%d(%s)' % (k, through), 'lwz r10,%d(%s)' % (k + 4, through), 'addi r9,r11,4',
            'cmplw cr6,r9,r10', 'ble cr6,0x82000664', 'bl 0x82002100', 'mr r11,r3', 'lis r10,-32000', 'addi r8,r11,4', 'stw r10,0(r11)',
            'stw r8,%d(r31)' % (seg + k), 'blr']


check('XDK 2.0.5632: the pointer at +8 of the block', u.segment_write(writer(13352, 8)) == 0x3430)
check('XDK 2.0.9328: at +12', u.segment_write(writer(0x3500, 12)) == 0x350C)
check('through another register', u.segment_write(writer(13352, 8, 'r30')) == 0x3430)
check('a block on the stack is none', u.segment_write([c.replace('r31', 'r1') for c in writer(13352, 8)]) is None)
check('a small object is none', u.segment_write(writer(64, 8)) is None)
check('nothing kept in the object', u.segment_write([c for c in writer(13352, 8) if not c.startswith('stw r8')]) is None)
check('no room check', u.segment_write([c for c in writer(13352, 8) if not c.startswith('cmplw')]) is None)
with tempfile.TemporaryDirectory() as t:
    gen, hooks = os.path.join(t, 'gen'), os.path.join(t, 'src', 'd3d')
    os.makedirs(gen)
    os.makedirs(hooks)

    def calls(name, *to):
        return 'DEFINE_REX_FUNC(%s) {\n' % name + ''.join('\t// bl 0x%s\n\t%s(ctx, base);\n' % (c[4:], c) for c in to) + '\t// blr\n}\n\n'

    # (z_draw, below: a draw's own block, further to the front)
    # EndTiling (bound) and its helper; BeginZPass, which the game calls and which calls the helper too
    helper, end_tiling, z_pass = 'sub_82000500', 'sub_82000600', 'sub_82000700'
    write(os.path.join(gen, 'renut_recomp.0.cpp'), text(helper, writer(13352, 8)) +
          text(end_tiling, writer(13352, 8) + ['bl 0x' + helper[4:].lower()]) +
          text(z_pass, writer(13352, 8) + ['b 0x' + helper[4:].lower()]) + calls('sub_82000800', end_tiling, z_pass))
    write(os.path.join(hooks, 'draw.cpp'), 'BANJO_RENUT_HOOK_RAW(%s) {\n}\n' % end_tiling)
    write(os.path.join(hooks, 'd3d_native.h'), 'constexpr u32 SegmentWrite = 0x3430;\n')
    code, out = run(gen, os.path.join(t, 'src'), '--strict')
    check('the game reaches one that is not bound: said, and that one alone', code == 1 and out.count('WARNING') == 1 and
          z_pass + ' (called by sub_82000800)' in out and '+0x3430' in out)
    write(os.path.join(hooks, 'draw.cpp'), 'BANJO_RENUT_HOOK_RAW(%s) {\n}\nBANJO_RENUT_HOOK(%s, D3DDevice_BeginZPass_hook);\n' % (end_tiling, z_pass))
    code, out = run(gen, os.path.join(t, 'src'), '--strict')
    check('all bound that the game reaches: quiet', code == 0 and 'WARNING' not in out)
    write(os.path.join(hooks, 'd3d_native.h'), 'constexpr u32 SegmentWrite = 0x350C;\n')
    code, out = run(gen, os.path.join(t, 'src'), '--strict')
    check('the offset of another XDK: said, with this one\'s', code == 1 and out.count('WARNING') == 1 and 'at 0x3430' in out)
    write(os.path.join(hooks, 'd3d_native.h'), 'constexpr u32 SegmentWrite = 0;\n')
    check('the offset not set: said', 'at 0x3430' in run(gen, os.path.join(t, 'src'))[1])
    write(os.path.join(hooks, 'd3d_native.h'), 'constexpr u32 SegmentWrite = 0x3430;\n')
    z_draw = 'sub_82000900'
    write(os.path.join(gen, 'renut_recomp.1.cpp'), text(z_draw, writer(13232, 8)) + calls('sub_82000A00', z_draw))
    code, out = run(gen, os.path.join(t, 'src'), '--strict')
    check('a draw that nothing is bound to: said as one, the offset still right', code == 1 and out.count('WARNING') == 1 and
          z_draw + ' (called by sub_82000A00)' in out and 'BeginIndexedVertices' in out and 'BANJO_RENUT_HOOK(' not in out)
    os.remove(os.path.join(gen, 'renut_recomp.1.cpp'))
    write(os.path.join(gen, 'renut_recomp.0.cpp'), text(z_pass, writer(13352, 8)))
    write(os.path.join(hooks, 'draw.cpp'), '')
    write(os.path.join(hooks, 'd3d_native.h'), 'constexpr u32 SegmentWrite = 0x3430;\n')
    check('one that only a table of the game\'s holds: said', 'no direct call' in run(gen, os.path.join(t, 'src'))[1])

print('ALL OK' if not bad else 'FAILED: %d' % bad)
sys.exit(1 if bad else 0)
