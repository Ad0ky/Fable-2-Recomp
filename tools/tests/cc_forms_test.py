"""Port 2521 (FNV-NX, CypherNoodle, 2026-12-30): tools/cc_forms.py's registers written and really read, and that both checks of the
calling convention use it. With planted mistakes."""
import os
import re
import sys
import types

sys.dont_write_bytecode = True
TOOLS = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..')
sys.path.insert(0, TOOLS)
import reg_liveness as rl  # noqa: E402


def read(name):
    with open(os.path.join(TOOLS, name), encoding='utf-8', newline='') as f:
        return f.read().replace('\r\n', '\n')


V, R, F = rl.V, (lambda n: rl.regs('r%d' % n)), (lambda n: rl.regs('f%d' % n))
# (the comment's name and operands, vector / float / general registers it must write, and those it really reads)
CASES = (
    ('vxor', 'v1,v0,v0', V(1), 0), ('vxor', 'v0,v0,v0', V(0), 0), ('vxor', 'v1,v0,v2', V(1), V(0) | V(2)),
    ('vxor128', 'v40,v63,v63', V(40), 0), ('vsubuwm', 'v3,v5,v5', V(3), 0), ('vsubuwm', 'v3,v5,v6', V(3), V(5) | V(6)),
    ('vsrw', 'v0,v13,v12', V(0), V(13) | V(12)), ('vsrw', 'v0,v0,v12', V(0), V(0) | V(12)), ('vcfsx', 'v0,v11,1', V(0), V(11)),
    ('vrefp', 'v0,v9', V(0), V(9)), ('vmrghw', 'v0,v9,v10', V(0), V(9) | V(10)), ('vupkd3d128', 'v0,v7,5', V(0), V(7)),
    ('vupkd3d128', 'v0,v0,5', V(0), V(0)), ('vspltisw', 'v0,-1', V(0), 0), ('vspltish128', 'v33,3', V(33), 0),
    ('frsqrte', 'f0,f13', F(0), F(13)), ('fres', 'f1,f1', F(1), F(1)), ('mr', 'r8,r8', 0, 0),
)
VECTORS = sum(rl.V(n) for n in range(128))


def wrong(forms_text, entry, exit_):
    forms = types.ModuleType('forms')
    exec(compile(forms_text, 'cc_forms.py', 'exec'), forms.__dict__)
    for name, operands, written, used in CASES:
        d, u = forms.def_use(rl, name, operands)
        if u != used:
            return '%s %s reads %x, not %x' % (name, operands, u, used)
        if written and d & written != written:
            return '%s %s does not write its destination' % (name, operands)
    if forms.def_use(rl, '(tools/x.py:', 'v0') != (0, 0):
        return "a tool's note read as an instruction"
    if (forms.def_use(rl, 'lvlx', 'v0,r4,r5')[1] & VECTORS, forms.def_use(rl, 'lvrx128', 'v40,r0,r5')[1] & VECTORS) != (0, 0):
        return 'an unaligned load reads a vector register'
    for what, text in (('entry', entry), ('exit', exit_)):
        if text.count('cc_forms.def_use(rl, c.group(1), c.group(2))') != 1 or re.search(r"re\.compile\(r'\^\(", text) or 'rl.defuse(' in text:
            return 'the %s check has forms of its own' % what
    return ''


SELF = '    if SELF.match(mn) and len(ops) == 3 and ops[1] == ops[2]:\n'
PLANTED = (
    ('a register with itself read', 0, SELF, '    if False:\n'),
    ('two registers taken for one', 0, SELF, '    if SELF.match(mn) and len(ops) == 3:\n'),
    ('the destination alone left out, as before', 0, 'u & ~rl.regs(ops[1])\n    # banjo-nx (2026-11-19): `subfe', 'u & ~rl.regs(ops[0])\n    # banjo-nx (2026-11-19): `subfe'),
    ('a source that is the destination not read', 0, ' and ops and ops[0] not in ops[1:]:', ' and ops:'),
    ('an immediate not known to write it whole', 0, '|vspltis[bhw]128|', '|'),
    ("the entry check's old list", 1, 'cc_forms.def_use(rl, c.group(1), c.group(2))', 'rl.defuse(c.group(1), c.group(2))'),
)


def main():
    files = [read('cc_forms.py'), read('cc_entry_census.py'), read('cc_exit_census.py')]
    found = wrong(*files)
    bad = bool(found)
    print('FAIL ' + found if found else 'ok   %d forms, one list for both checks' % len(CASES))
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
