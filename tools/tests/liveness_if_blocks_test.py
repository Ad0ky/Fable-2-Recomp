#!/usr/bin/env python3
"""Port 2470 (majistic-nx, 2026-12-30), on top of port 2236 (tail_forms_test.py): in the parser of the register analyses a longjmp inside an
`if` block of several lines and an `else` block on lines of its own end only their own way: the instruction goes on to the next one too.
RENUT_TAIL_FORMS=0: as before.

    python tools/tests/liveness_if_blocks_test.py
"""
import os
import subprocess
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
sys.path.insert(0, os.path.join(ROOT, 'tools'))
import leaf_dead_stores as lds  # noqa: E402
import reg_liveness as rl  # noqa: E402

LONGJMP = 'ppc_longjmp(ctx.r3.u32, ctx.r4.s32);'
# (what, the lines, whether the block's way leaves the function)
GOES_ON = (
    ('a longjmp in a block', ['\tif (ctx.cr6.gt) {', '\t\t' + LONGJMP, '\t}'], True),
    ('a longjmp and a return in a block', ['\tif (ctx.cr6.gt) {', '\t\t' + LONGJMP, '\t\treturn;', '\t}'], True),
    ('a return in an else block', ['\tif (ctx.cr6.gt) {', '\t\tctx.r12.u64 = 1;', '\t}', '\telse {', '\t\treturn;', '\t}'], True),
    ('a call and return in an else block', ['\tif (ctx.cr6.gt) {', '\t\tctx.r12.u64 = 1;', '\t}', '\telse {', '\t\t__imp__sub_82000100(ctx, base);',
                                            '\t\treturn;', '\t}'], True),
    ('a longjmp in an else block', ['\tif (ctx.cr6.gt) {', '\t\tctx.r12.u64 = 1;', '\t} else {', '\t\t' + LONGJMP, '\t}'], True),
    ('a jump in an else block', ['\tif (ctx.cr6.gt) {', '\t\tctx.r12.u64 = 1;', '\t}', '\telse {', '\t\tgoto loc_82000040;', '\t}'], False),
)
ENDS = (
    ('a longjmp', ['\t' + LONGJMP]),
    ('a longjmp in a block without a test', ['\t{', '\t\t' + LONGJMP, '\t}']),
    ('a longjmp behind a block', ['\tif (ctx.xer.so) {', '\t\tctx.r12.u64 = 1;', '\t}', '\t' + LONGJMP]),
    ('a return behind an else block', ['\tif (ctx.xer.so) {', '\t\tctx.r12.u64 = 1;', '\t}', '\telse {', '\t\tctx.r12.u64 = 2;', '\t}', '\treturn;']),
)


def body(middle):
    """r9 is set, the instruction, r9 is stored: what the block passes over."""
    return ['\t// li r9,5', '\tctx.r9.s64 = 5;', '\t// bgt cr6,0x82000100'] + middle + [
        '\t// stw r9,8(r3)', '\tREX_STORE_D_U32(ctx.r3.u32, 8, ctx.r9.u32);', 'loc_82000040:', '\t// blr', '\treturn;']


def main():
    bad = []
    on = lds.TAIL_FORMS
    lds.MID_ASM_HOOKS = rl._ns['MID_ASM_HOOKS'] = set()
    for module in (lds, rl):
        for name, middle, leaves in GOES_ON:
            nodes = module.parse_function(body(middle))
            live = lds.backward(nodes, lambda node: node.use, 0)[1]
            who = '%s, %s: ' % (module.__name__, name)
            if not on:  # (the block's end was the instruction's)
                if 2 in nodes[1].succ:
                    bad.append(who + 'switched off, but not as before')
                continue
            if 2 not in nodes[1].succ:
                bad.append(who + 'nothing after it')
            if not live & module.R(9):
                bad.append(who + 'r9 dead in front of it')
            if nodes[1].exit != leaves:
                bad.append(who + 'exit %s' % nodes[1].exit)
            if lds.conditional_tail(nodes[1]) != leaves:
                bad.append(who + 'its call is certain' if leaves else who + 'it leaves')
        for name, middle in ENDS:
            nodes = module.parse_function(body(middle))
            if nodes[1].succ or not nodes[1].exit:
                bad.append('%s, %s: goes on to %s' % (module.__name__, name, nodes[1].succ))
    if on:
        r = subprocess.run([sys.executable, os.path.abspath(__file__)], env=dict(os.environ, RENUT_TAIL_FORMS='0'), capture_output=True, text=True)
        if r.returncode:
            bad.append('switched off: ' + (r.stdout + r.stderr).strip())
    for b in bad:
        print('FAIL:', b)
    print('liveness_if_blocks_test:', 'FAILED' if bad else 'OK')
    return 1 if bad else 0


if __name__ == '__main__':
    sys.exit(main())
