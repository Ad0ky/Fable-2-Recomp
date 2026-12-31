# Port 2445 (tools/frame_traffic.py, after DRVSF-NX): with REX_NV_SAVES_ELIDE only the stores that save a register nobody has touched go.
#   python tools/tests/frame_live_saves_test.py
# Little functions are made at random: saves of kept registers below the stack pointer, writes of them, values put down there and read back as
# another register, a frame, labels. Each is run by a small interpreter before the step and after it with the marked stores left out: what it
# returns must be the same (the saves themselves are of locals that are zero, and the way back reads them into locals nobody asks). Then
# Beautiful Katamari's case by hand, a file the older step has marked, a second run, the switch, and the planted fault.
import os
import random
import re
import subprocess
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
TOOL = os.path.join(ROOT, 'tools', 'frame_traffic.py')
ok = True


def check(good, what):
    global ok
    ok &= bool(good)
    print(('ok   ' if good else 'FAIL ') + what)


STORE = '\tREX_STORE_D_U64(ctx.r1.u32, -%d, %s.u64);'
LOAD = '\t%s.u64 = REX_LOAD_D_U64(ctx.r1.u32, -%d);'


def make(rng, name):
    regs = ['r%d' % k for k in rng.sample(range(14, 32), rng.randint(1, 4))] + ['f%d' % k for k in rng.sample(range(14, 32), rng.randint(0, 2))]
    out = ['DEFINE_REX_FUNC(%s) {' % name, '\tREX_FUNC_PROLOGUE();'] + ['\tPPCRegister %s{};' % r for r in regs + ['f0']]
    slots = {r: 16 + 8 * k for k, r in enumerate(regs)}
    body, saved, free = [], [], 200
    for r in regs:  # the compiler's saves, now and then with a statement between
        body += ['\t// %s %s,-%d(r1)' % ('std' if r[0] == 'r' else 'stfd', r, slots[r]), STORE % (slots[r], r)]
        saved.append(r)
        if rng.random() < .4:
            body += ['\t// li r9,%d' % free, '\tctx.r9.u64 = %d;' % free]
        if rng.random() < .3:  # a leaf function that begins before all are saved
            body += ['\t// mr %s,r3' % rng.choice(saved), '\t%s.u64 = ctx.r3.u64 + %d;' % (rng.choice(saved), free)]
    if rng.random() < .3:
        body += ['\t// stwu r1,-96(r1)', '\tea = -96 + ctx.r1.u32;', '\tREX_STORE_U32(ea, ctx.r1.u32);', '\tctx.r1.u32 = ea;']
    for _ in range(rng.randint(2, 7)):
        r = rng.choice(regs)
        kind = rng.random()
        if kind < .35:
            body += ['\t// li', '\t%s.u64 = ctx.r3.u64 * %d;' % (r, rng.randint(2, 9))]
        elif kind < .8 and any(' %s.u64 = ' % r in ' ' + b.strip() for b in body if not b.startswith('\t//')):
            free += 8  # a value goes by way of the stack
            body += ['\t// std %s,-%d(r1)' % (r, free), STORE % (free, r), '\t// lfd f0,-%d(r1)' % free, LOAD % ('f0', free),
                     '\t// fadd', '\tctx.r4.u64 = ctx.r4.u64 * 3 + f0.u64;']
        elif kind < .9:
            body += ['\t// cmpwi r3,0', '\tif (ctx.r3.u64 == 7) goto loc_%s;' % name, 'loc_%s:' % name] if 'loc_%s:' % name not in body else []
    for r in regs:
        body += ['\t// ld', LOAD % (r, slots[r])]
    return out + body + ['\treturn;', '}', '']


def run(text, r3):
    """What each function leaves in r4: the kept registers' locals begin at 0, the stack holds what nobody expects."""
    results = []
    for f in re.findall(r'DEFINE_REX_FUNC\(\w+\) \{\n(.*?)\n\}', text, re.S):
        regs, memory = {'ctx.r1': 100000, 'ctx.r3': r3, 'ctx.r4': 1}, {}
        ea, skip = 0, None
        for line in f.split('\n'):
            s = line.strip()
            if skip:
                skip = None if s == skip + ':' else skip
                continue
            if s.startswith(('//', 'REX_FUNC', 'PPC', 'REX_DEAD_SAVE', 'REX_CHAIN_STORE')) or s.endswith(':') or s == 'return;':
                continue
            m = re.match(r'if \(ctx\.r3\.u64 == 7\) goto (\w+);', s)
            if m:
                skip = m.group(1) if r3 == 7 else None
                continue
            m = re.match(r'REX_STORE_D_U64\(ctx\.r1\.u32, -(\d+), (\w+)\.u64\);', s)
            if m:
                memory[regs['ctx.r1'] - int(m.group(1))] = regs.get(m.group(2), 0)
                continue
            m = re.match(r'(\w+)\.u64 = REX_LOAD_D_U64\(ctx\.r1\.u32, -(\d+)\);', s)
            if m:
                regs[m.group(1)] = memory.get(regs['ctx.r1'] - int(m.group(2)), 0xBAD0000)
                continue
            if s.startswith('ea = '):
                ea = regs['ctx.r1'] - 96
            elif s.startswith('REX_STORE_U32(ea'):
                memory[ea] = regs['ctx.r1']
            elif s == 'ctx.r1.u32 = ea;':
                regs['ctx.r1'] = ea
            else:
                m = re.match(r'([\w.]+)\.u64 = (.*);$', s)
                regs[m.group(1)] = eval(re.sub(r'([\w.]+)\.u64', lambda x: str(regs.get(x.group(1), 0)), m.group(2)), {}) & (1 << 64) - 1
        results.append(regs['ctx.r4'])
    return results


def step(text, tmp, tool=TOOL, env=None):
    path = os.path.join(tmp, 'renut_recomp.0.cpp')
    open(path, 'w', encoding='utf-8', newline='\n').write(text)
    pch = os.path.join(tmp, 'renut_pch.h')
    if not os.path.exists(pch):
        open(pch, 'w', encoding='utf-8', newline='\n').write('#define REX_LOAD_U8(x) 0\n')
    r = subprocess.run([sys.executable, tool, '--gen', tmp], capture_output=True, text=True, env=dict(os.environ, **(env or {})))
    if r.returncode:
        print(r.stdout, r.stderr)
        sys.exit('the step failed')
    return open(path, encoding='utf-8').read()


CASE = '''DEFINE_REX_FUNC(sub_1) {
\tREX_FUNC_PROLOGUE();
\tPPCRegister r31{};
\tPPCRegister f0{};
\t// std r31,-16(r1)
\tREX_STORE_D_U64(ctx.r1.u32, -16, r31.u64);
\t// mulli r31,r3,5
\tr31.u64 = ctx.r3.u64 * 5;
\t// std r31,-144(r1)
\tREX_STORE_D_U64(ctx.r1.u32, -144, r31.u64);
\t// lfd f0,-144(r1)
\tf0.u64 = REX_LOAD_D_U64(ctx.r1.u32, -144);
\t// fadd
\tctx.r4.u64 = ctx.r4.u64 * 3 + f0.u64;
\treturn;
}
'''
rng = random.Random(2445)
text = ''.join('\n'.join(make(rng, 'sub_%X' % (0x82000000 + 16 * k))) for k in range(1500))
source = open(TOOL, encoding='utf-8').read()
with tempfile.TemporaryDirectory() as tmp:
    def same(a, b):
        return all(run(a, r3) == run(b, r3) for r3 in (5, 7))
    after = step(text, tmp)
    check(same(text, after), '1,500 functions return the same with the marked stores left out')
    marked = after.count('REX_DEAD_SAVE(')
    check(marked > 2500, 'the saves are still marked (%d)' % marked)
    check(step(after, tmp) == after, 'a second run changes nothing')
    out = step(CASE, tmp)
    check('REX_DEAD_SAVE(REX_STORE_D_U64(ctx.r1.u32, -16, r31.u64));' in out and '\tREX_STORE_D_U64(ctx.r1.u32, -144, r31.u64);' in out,
          "sub_82549080's shape: the save goes, the value stays")
    before = step(text, tmp, env={'RENUT_FRAME_LIVE_SAVES': '0'})
    check(not same(text, before), 'RENUT_FRAME_LIVE_SAVES=0 is the step as it was: values are lost')
    healed = step(before, tmp)
    check(healed == after, 'a tree the older step has marked is put right')
    check('REX_STORE_D_U64(r1l.u32, -144, r31.u64);' in step(step(CASE, tmp, env={'RENUT_FRAME_LIVE_SAVES': '0'}).replace('ctx.r1', 'r1l'), tmp)
          .replace('REX_DEAD_SAVE(REX_STORE_D_U64(r1l.u32, -144', 'WRONG'), 'and one whose stack pointer is a local')
    for what, old, new in (('this statement counts as one before it', 'named.update(just)\n', 'named.update(NV_NAMED.findall(line))\n'),
                           ('only general registers', '([rf](?:1[4-9]|2', '([r](?:1[4-9]|2'),
                           ('the declarations count', "[] if line.startswith('\\tPPC') else ", '')):
        assert source.count(old) == 1, what
        broken = os.path.join(tmp, 'broken.py')
        open(broken, 'w', encoding='utf-8').write(source.replace(old, new))
        wrong = step(text, tmp, broken)
        check(not same(text, wrong) or wrong.count('REX_DEAD_SAVE(') < marked, 'planted (%s): found' % what)
print('ALL OK' if ok else 'FAILED')
sys.exit(0 if ok else 1)
