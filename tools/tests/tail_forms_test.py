#!/usr/bin/env python3
"""Port 2236 (fh2-recompiled-nx, santiagax99, 2026-12-30): the two forms of a tail call that tools/leaf_dead_stores.py's parser did not read
(TAIL_FORMS there): a conditional one written as a block of several lines, and a switch's case. What the parser, its copy in
reg_liveness.py and the analyses on top of them make of short functions; then RENUT_TAIL_FORMS=0 (as before) and planted mistakes, each
of which must be found.
    python tools/tests/tail_forms_test.py
"""
import concurrent.futures
import os
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
TOOLS = os.path.dirname(HERE)

CHECKS = r'''
import os, struct, sys, tempfile
__import__(os.environ['FIRST'])  # (the planted one: each tool puts its own folder in front of the path)
import leaf_dead_stores as lds, dead_ctx_defs as dcd, reg_liveness as rl, single_floats as sf, r1_preserve as r1, lr_preserve as lr
lds.MID_ASM_HOOKS = {'my_hook'}
rl._ns['MID_ASM_HOOKS'] = {'my_hook'}
bad = []


def check(ok, what):
    if not ok:
        bad.append(what)


def code(*instructions):
    """(guest text, C++ lines) ... as the generated body's lines"""
    out = []
    for guest, *lines in instructions:
        out.append('\t// ' + guest)
        out += ['\t' + l for l in lines]
    return out


BGT = ('bgt cr6,0x82000100', 'if (cr6.gt) {', '\tsub_82000100(ctx, base);', '\treturn;', '}')
BLR = ('blr ', 'return;')
for parser, all_ in ((lds.parse_function, lds.ALL), (rl.parse_function, rl.ALL)):
    who = 'reg_liveness: ' if parser is rl.parse_function else ''
    # a conditional tail call: it leaves with the call, and it goes on
    n = parser(code(BGT, ('mr r3,r5', 'ctx.r3.u64 = ctx.r5.u64;'), BLR))
    check(n[0].call and n[0].call[0] == 0x82000100 and n[0].tail and n[0].exit and n[0].succ == [1], who + 'a conditional tail call: leaves and goes on')
    check(lds.conditional_tail(n[0]) and not lds.conditional_tail(n[1]) and not lds.conditional_tail(n[2]), who + 'and is told from the others')
    check(lds.forward_undefined(n)[1] == lds.ALL if parser is lds.parse_function else True, who + 'the code behind it is reached')
    # ... of a runtime function, a conditional indirect jump
    n = parser(code(('bne cr6,0x82000100', 'if (!cr6.eq) {', '\t__imp__KeBugCheck(ctx, base);', '\treturn;', '}'), BLR))
    check(n[0].use and n[0].exit and n[0].succ == [1], who + 'a conditional tail call of a kernel function')
    n = parser(code(('bnectr cr6', 'if (!cr6.eq) {', '\tREX_CALL_INDIRECT_FUNC(ctr.u32);', '\treturn;', '}'), BLR))
    check(n[0].use and n[0].exit and n[0].succ == [1], who + 'a conditional indirect jump')
    # ... after registers are handed over, and with a goto in the block
    n = parser(code(('bgt cr6,0x82000100', 'if (cr6.gt) {', '\tctx.r11 = r11;', '\tsub_82000100(ctx, base);', '\treturn;', '}'), BLR))
    check(n[0].tail and n[0].exit and n[0].succ == [1], who + 'registers handed over in the block')
    body = code(('bdz 0x82000010', 'if (ctr.u32 == 0) {', '\tREX_SOMETHING;', '\tgoto loc_82000010;', '}'), ('nop ',)) + ['loc_82000010:'] + code(BLR)
    n = parser(body)
    check(n[0].succ == [1, 2] and not n[0].exit, who + 'a goto in a block goes both ways: %s' % n[0].succ)
    # the block's end is its end: what stands behind it always runs
    n = parser(code(('b 0x82000100', 'if (cr6.gt) {', '\treturn;', '}', 'sub_82000100(ctx, base);', 'return;'), BLR))
    check(n[0].exit and n[0].succ == [] and n[0].call, who + 'behind the block the instruction ends: %s' % n[0].succ)
    n = parser(code(('b 0x82000100', 'if (cr6.gt) {', '\tif (cr6.lt) {', '\t\treturn;', '\t}', '\tgoto loc_82000010;', '}'), ('nop ',)) +
               ['loc_82000010:'] + code(BLR))
    check(n[0].exit and n[0].succ == [1, 2], who + 'a block in a block: %s' % n[0].succ)
    # the plain forms are what they were
    n = parser(code(('b 0x82000100', 'sub_82000100(ctx, base);', 'return;'), BLR))
    check(n[0].tail and n[0].exit and n[0].succ == [], who + 'a tail call')
    n = parser(code(('bl 0x82000100', 'sub_82000100(ctx, base);'), BLR))
    check(not n[0].tail and not n[0].exit and n[0].succ == [1], who + 'a call')
    n = parser(code(('beqlr cr6', 'if (cr6.eq) return;'), BLR))
    check(n[0].exit and n[0].succ == [1] and not n[0].call, who + 'a conditional return')
    n = parser(code(('bl 0x82000100', 'if (my_hook(ctx.r5)) {', '\treturn;', '}', 'else {', '}', 'sub_82000100(ctx, base);'), BLR))
    check(n[0].call and n[0].exit and n[0].succ == [1], who + 'a hook that may leave')
    # a switch with cases that are tail calls, and one without
    SWITCH = ('bctr ', 'switch (ctx.r10.u32) {', 'case 0:', '\tgoto loc_82000010;', 'case 1:', '\tsub_82000100(ctx, base);', '\treturn;', 'case 2:',
              '\tREX_INL(sub_82000200)(ctx, base);', '\treturn;', 'default:', '\t__builtin_trap(); // Switch case out of range', '}')
    n = parser(code(SWITCH) + ['loc_82000010:'] + code(BLR))
    if parser is lds.parse_function:
        check(n[0].use == all_ and n[0].exit and n[0].succ == [1], 'a switch whose cases are tail calls')
    else:
        check((n[0].call,) + n[0].extra == ((0x82000100, False), (0x82000200, True)) and n[0].tail and n[0].cases and n[0].exit and n[0].succ == [1] and
              not n[0].use & rl.R(4), who + 'a switch whose cases are tail calls: %s %s' % (n[0].call, n[0].extra))
    n = parser(code(tuple(SWITCH[:4]) + tuple(SWITCH[-3:])) + ['loc_82000010:'] + code(BLR))
    check(n[0].use != all_ and not n[0].exit and n[0].succ == [1], who + 'a switch of jumps')

# a named function in a switch does not take the place of the others
lines = code(SWITCH[:2] + ('case 1:', '\tsub_82000100(ctx, base);', '\treturn;', 'case 2:', '\tNamed(ctx, base);', '\treturn;', '}'), BLR)
n = lds.parse_function(lines)
dcd.fix_named_calls(n, dcd.chunks_of(lines), {'Named': 0x82000300}, set())
check(n[0].use == lds.ALL and not n[0].call, 'a named function among the cases')
n = lds.parse_function(code(('bl 0x82000300', 'Named(ctx, base);'), BLR))
dcd.fix_named_calls(n, dcd.chunks_of(code(('bl 0x82000300', 'Named(ctx, base);'), BLR)), {'Named': 0x82000300}, set())
check(n[0].call == (0x82000300, True), 'a named function called plainly')

rl.SWITCH_NAMES.update(Named=(0x82000300, False), Hooked=(0x82000340, True))
n = rl.parse_function(code(('bctr ', 'switch (ctx.r10.u32) {', 'case 1:', '\t__imp__sub_82000100(ctx, base);', '\treturn;', 'case 2:', '\tsub_82000100(ctx, base);',
                            '\treturn;', 'case 3:', '\tNamed(ctx, base);', '\treturn;', 'case 4:', '\tHooked(ctx, base);', '\treturn;', '}'), BLR))
check((n[0].call,) + n[0].extra == ((0x82000100, False), (0x82000300, True), (0x82000340, False)) and n[0].succ == [],
      'reg_liveness: named functions and one called twice among the cases: %s %s' % (n[0].call, n[0].extra))
n = rl.parse_function(code(('bctr ', 'switch (ctx.r10.u32) {', 'case 1:', '\t__imp__KeBugCheck(ctx, base);', '\treturn;', '}'), BLR))
check(n[0].hook and n[0].use & n[0].hook == n[0].hook and n[0].exit and not n[0].call, 'reg_liveness: a kernel function among the cases')
rl.SWITCH_NAMES.clear()

# the functions a switch calls, and what follows for them
bodies = {0x82000000: ('', code(SWITCH[:-1] + ('case 3:', '\t__imp__sub_82000240(ctx, base);', '\tNamed(ctx, base);', '}'), ('bl 0x82000400', 'sub_82000400(ctx, base);'), BLR))}
check(lds.switch_targets(bodies, {'Named': 0x82000300, 'Other': 0x82000340}) == {0x82000100, 0x82000200, 0x82000240, 0x82000300}, 'the functions a switch calls')
with tempfile.TemporaryDirectory() as d:
    image = bytearray(0x400)
    image[0:2] = b'MZ'
    struct.pack_into('<I', image, 0x3C, 0x80)
    image[0x80:0x84] = b'PE\0\0'
    struct.pack_into('<HH', image, 0x84, 0x1F2, 0)
    struct.pack_into('<I', image, 0x80 + 24 + 28, 0x82000000)
    open(os.path.join(d, 'image.bin'), 'wb').write(image)
    open(os.path.join(d, 'x_init.cpp'), 'w').write('  { 0x82000300, Named },\n')
    open(os.path.join(d, 'x_pch.h'), 'w').write('#define REX_IMAGE_BASE 0x82000000ull\n#define REX_CODE_BASE 0x82000000ull\n#define REX_CODE_SIZE 0x1000ull\n')
    lds.ROOT = d
    taken = lds.address_taken(d, os.path.join(d, 'image.bin'), {0x82000100, 0x82000300, 0x82000400}, bodies)
    check({a for a, why in taken.items() if 'switch target' in why} == {0x82000100, 0x82000300}, 'everything is live behind them: %s' % dict(taken))

# a small tree through leaf_dead_stores.py and reg_liveness.py: 82000000 calls the switch of 82000040 and reads r5 after it, which 82000100
# (the switch's second case) wrote; its first case is hooked by nobody knows what. 82000080 calls 82000100 too and writes r5 itself after it.
def function(a, *instructions):
    return ['DEFINE_REX_FUNC(sub_%08X) {' % a] + code(*instructions) + ['}']


def call(a, imp='__imp__'):
    return ('bl 0x%08X' % a, '%ssub_%08X(ctx, base);' % (imp, a))


with tempfile.TemporaryDirectory() as d:
    lds.ROOT = rl.ROOT = d
    tree = (function(0x82000000, call(0x82000040), ('mr r3,r5', 'ctx.r3.u64 = ctx.r5.u64;'), BLR) +
            function(0x82000040, ('bctr ', 'switch (ctx.r3.u32) {', 'case 0:', '\tsub_82000140(ctx, base);', '\treturn;', 'case 1:',
                                  '\t__imp__sub_82000100(ctx, base);', '\treturn;', '}')) +
            function(0x82000080, call(0x82000000), call(0x82000100), ('li r5,0', 'ctx.r5.s64 = 0;'), BLR) +
            function(0x82000100, ('mr r5,r7', 'ctx.r5.u64 = ctx.r7.u64;'), BLR) +
            function(0x82000140, ('li r6,1', 'ctx.r6.s64 = 1;'), BLR) +
            # the XDK's setjmp, which the generator calls the host's for, and an indirect call
            function(0x82000180, ('bnectr ', 'if (!cr0.eq) {', '\tREX_CALL_INDIRECT_FUNC(ctr.u32);', '\treturn;', '}'), ('mfcr r4', 'ctx.r4.u64 = 0;'), BLR) +
            function(0x820001C0, ('bl 0x82000180', 'env = ctx;', 'temp.s64 = ppc_setjmp(ctx.r3.u32);'), ('bctrl ', 'REX_CALL_INDIRECT_FUNC(ctr.u32);'), BLR))
    open(os.path.join(d, 'x_recomp.0.cpp'), 'w').write('\n'.join(tree) + '\n')
    open(os.path.join(d, 'x_init.cpp'), 'w').write(''.join('  { 0x%08X, sub_%08X },\n' % (a, a) for a in (0x82000000, 0x82000040, 0x82000080, 0x82000100, 0x82000140, 0x82000180)))
    open(os.path.join(d, 'x_pch.h'), 'w').write('#define REX_IMAGE_BASE 0x82000000ull\n#define REX_CODE_BASE 0x82000000ull\n#define REX_CODE_SIZE 0x1000ull\n#define REX_LOAD_U8(x) 0\n')
    open(os.path.join(d, 'image.bin'), 'wb').write(image)
    os.makedirs(os.path.join(d, 'app', 'src', 'cpu', 'hot'))
    open(os.path.join(d, 'app', 'src', 'cpu', 'hot', 'hand.txt'), 'w').close()
    lds.HAND_LIST = os.path.join(d, 'hand.txt')
    import contextlib, io, json
    r5 = lds.R(5)

    def main_of(tool, *args):
        sys.argv = [tool.__name__, '--gen', d, '--image', os.path.join(d, 'image.bin'), *args]
        with contextlib.redirect_stdout(io.StringIO()):
            tool.main()

    main_of(lds, '--live-out', os.path.join(d, 'lds.json'))
    live = json.load(open(os.path.join(d, 'lds.json')))['live_out']
    check(live['82000100'] & r5, 'leaf_dead_stores: r5 is live behind the case that wrote it: %x' % live['82000100'])
    rl.OUT_JSON = os.path.join(d, 'rl.json')
    main_of(rl)
    out = json.load(open(rl.OUT_JSON))
    live = {k: int(v, 16) for k, v in out['live_out'].items()}
    check(live['82000100'] & r5 and not live['82000100'] & lds.R(8), 'reg_liveness: r5 is live behind the case that wrote it, r8 is not: %x' % live['82000100'])
    check(int(out['entry']['82000040'], 16) & lds.R(7), 'reg_liveness: the switch reads what its case reads')
    unread = int(out['pointer_unread'], 16)
    check(unread & rl.CR(0) and not unread & rl.R(3), 'reg_liveness: no function a pointer reaches reads a condition field: %x' % (unread & rl.CR_ALL))
    check('82000040' not in out['sites'] and '82000040' not in out['extra'] and '82000080' in out['sites'], 'reg_liveness: no row for a switch')

# reg_liveness: behind a conditional tail call no register was changed, and a throw there ends only its own way
n = rl.parse_function(code(BGT, BLR))
check(rl.left_by(n[0], {}) == 0, 'a conditional tail call leaves nothing behind')
check(rl.left_by(rl.parse_function(code(('bl 0x82000100', 'sub_82000100(ctx, base);'), BLR))[0], {}) != 0, 'a call does')
parsed = {1: n, 2: rl.parse_function(code(('bl 0x82000100', 'sub_82000100(ctx, base);'), BLR))}
for nodes in parsed.values():
    nodes[0].call = (0x82000100, True)
gone, _ = rl.cut_no_return(parsed, {0x82000100})
check(parsed[1][0].succ == [1] and 1 not in gone and parsed[2][0].succ == [] and 2 in gone, 'a throw behind a condition')

# single_floats: f1 comes in as a double and is rounded behind the branch
_, guest, _, state = sf.analyse(code(BGT, ('frsp f1,f1', 'ctx.f1.f64 = double(float(ctx.f1.f64));'), BLR))
check(not state[1] >> 1 & 1, 'single_floats: an argument is no single behind a conditional tail call')
_, guest, _, state = sf.analyse(code(('lfs f1,0(r3)', 'ctx.f1.f64 = double(0.0f);'), ('nop ',), BLR))
check(state[1] >> 1 & 1, 'single_floats: a loaded single is one')

# r1_preserve and lr_preserve: the way that goes on is looked at too
STWU = ('stwu r1,-96(r1)', 'ea = -96 + ctx.r1.u32;')
ins = lambda lines: r1.instructions(lines)


def r1_of(lines, delta):
    nodes = lds.parse_function(lines)
    return r1.flow(nodes, ins(lines), dcd.chunks_of(lines), lambda a: delta, False)[0]


KNOWN = ('bgt cr6,0x82000100', 'if (cr6.gt) {', '\t__imp__sub_82000100(ctx, base);', '\treturn;', '}')
check(r1_of(code(KNOWN, BLR), 0) == 0, 'r1_preserve: r1 kept on both ways')
check(r1_of(code(KNOWN, STWU, BLR), 0) != 0, 'r1_preserve: r1 changed on the way that goes on')
check(r1_of(code(KNOWN, STWU, BLR), 'noreturn') not in (0, 'noreturn'), 'r1_preserve: ... behind a call that does not come back')
check(r1_of(code(('addi r1,r1,-16', 'ctx.r1.s64 = ctx.r1.s64 + -16;'), KNOWN, BLR), 16) != 0, 'r1_preserve: the callee moves r1 on its own way only')
lines = code(('bgt cr6,0x82BB59B0', 'if (cr6.gt) {', '\t__imp__sub_82BB59B0(ctx, base);', '\treturn;', '}'), ('mtlr r12', 'ctx.lr = ctx.r12.u64;'), BLR)
check(not lr.flow(lds.parse_function(lines), lr.instructions(lines), dcd.chunks_of(lines), lambda a: True, False)[0], 'lr_preserve: lr changed on the way that goes on')
lines = code(('bctr ', 'switch (ctx.r10.u32) {', 'case 1:', '\tsub_82000100(ctx, base);', '\treturn;', '}'), BLR)
check(not lr.flow(lds.parse_function(lines), lr.instructions(lines), dcd.chunks_of(lines), lambda a: True, False)[0], 'lr_preserve: a switch calls what is not known')
print('\n'.join('FAILED: ' + b for b in bad) or 'checks ok')
sys.exit(1 if bad else 0)
'''

# (file, text, planted text)
PLANTED = [
    ('leaf_dead_stores.py', "                    if conditional:\n                        continue\n                    falls = False\n                    break\n                if re.match",
     "                    falls = False\n                    break\n                if re.match"),
    ('leaf_dead_stores.py', "                    node.exit = True\n                    if conditional:\n                        continue\n", "                    node.exit = True\n"),
    ('leaf_dead_stores.py', "if not line.startswith('if') and not conditional:", "if not line.startswith('if'):"),
    ('leaf_dead_stores.py', "conditional = k < block_to", "conditional = 0 < block_to"),
    ('leaf_dead_stores.py', "        if depth <= 0:\n            return n + 1\n    return len(chunk)", "        if '}' in chunk[n]:\n            return n + 1\n    return len(chunk)"),
    ('leaf_dead_stores.py', "    node.use = ALL\n    node.exit = True\n\n\ndef switch", "    node.use = ALL\n\n\ndef switch"),
    ('leaf_dead_stores.py', "    node.use = ALL\n    node.exit = True\n\n\ndef switch", "    node.exit = True\n\n\ndef switch"),
    ('leaf_dead_stores.py', "if TAIL_FORMS and (OTHER_CALL.search(text) or CALL.search(text)):", "if TAIL_FORMS:"),
    ('leaf_dead_stores.py', "                found |= {named[n] for n in OTHER_CALL.findall(line) if n in named}\n", ""),
    ('leaf_dead_stores.py', "(line == '\\t}' or line.startswith('\\t// '))", "False"),
    ('leaf_dead_stores.py', "            taken[a].add('switch target')", "            pass"),
    ('dead_ctx_defs.py', "        if lds.TAIL_FORMS and 'switch (' in text:", "        if False:"),
    ('reg_liveness.py', "    if lds.conditional_tail(node):  # port 2236", "    if False:  # port 2236"),
    ('reg_liveness.py', "                    not lds.conditional_tail(node):  # (port 2236", "                    True:  # (port 2236"),
    ('reg_liveness.py', "        node.extra, node.tail = tuple(node.extra), True", "        node.extra, node.tail = (), True"),
    ('reg_liveness.py', "        node.extra, node.tail = tuple(node.extra), True", "        node.extra = tuple(node.extra)"),
    ('reg_liveness.py', "        found[a] = found.get(a, True) and known\n    for", "        found[a] = known or found.get(a, False)\n    for"),
    ('reg_liveness.py', "found.get(a, True) and (name != bare or not hooked)", "True"),
    ('reg_liveness.py', "            node.use |= node.hook\n    node.exit = ", "    node.exit = "),
    ('reg_liveness.py', "            if not node.cases:  # (port 2236", "            if True:  # (port 2236"),
    ('reg_liveness.py', "                if not lds.TAIL_FORMS:  # (port 2236", "                if True:  # (port 2236"),
    ('reg_liveness.py', " - host_jumps(bodies)", ""),
    ('r1_preserve.py', "dead_end = not lds.conditional_tail(node)", "dead_end = True"),
    ('r1_preserve.py', "if called and d != before and lds.conditional_tail(node):", "if False:"),
    ('lr_preserve.py', " and not lds.conditional_tail(node):  # (port 2236)", ":"),
]


def run(folder, name='leaf_dead_stores.py', off=False):
    env = dict(os.environ, PYTHONPATH=os.pathsep.join([folder, TOOLS]), PYTHONDONTWRITEBYTECODE='1', RENUT_TAIL_FORMS='0' if off else '1', FIRST=name[:-3])
    r = subprocess.run([sys.executable, '-c', CHECKS], env=env, capture_output=True, text=True, timeout=120)
    return r.returncode, r.stdout + r.stderr


def main():
    with tempfile.TemporaryDirectory() as d:
        rc, out = run(d)
        if rc:
            sys.exit('FAIL:\n' + out)
        rc, out = run(d, off=True)
        if not rc or 'Traceback' in out or 'a tail call\n' in out.replace('conditional tail call', ''):
            sys.exit('FAIL: RENUT_TAIL_FORMS=0 is not what was before:\n' + out)

        def planted(item):
            k, (name, old, new) = item
            text = open(os.path.join(TOOLS, name), encoding='utf-8').read()
            if text.count(old) != 1:
                return 'FAIL: planted mistake %d: its text is in %s %d times' % (k + 1, name, text.count(old))
            with tempfile.TemporaryDirectory() as folder:
                with open(os.path.join(folder, name), 'w', encoding='utf-8') as f:
                    f.write(text.replace(old, new))
                rc, out = run(folder, name)
            if not rc or 'FAILED' not in out:
                return 'FAIL: planted mistake %d (%s: %s) was not found\n%s' % (k + 1, name, new.strip()[:60], out)
            return ''
        with concurrent.futures.ThreadPoolExecutor(int(os.environ.get('RT_JOBS', '3'))) as pool:
            missed = [m for m in pool.map(planted, enumerate(PLANTED)) if m]
        if missed:
            sys.exit('\n'.join(missed))
    print('tail_forms_test: OK (%d planted mistakes found)' % len(PLANTED))


if __name__ == '__main__':
    main()
