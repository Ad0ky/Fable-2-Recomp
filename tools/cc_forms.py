"""Port 2521 (FNV-NX, CypherNoodle, 2026-12-30): which registers an instruction of the generated code writes and really reads, for
the two checks of the calling convention (tools/cc_entry_census.py, tools/cc_exit_census.py). The exit check knew the forms that read
no value; the entry check had an older list of its own, in which `vxor v1,v0,v0` read v0 (a false alarm: a port then keeps v0 live at
every indirect call) and `vupkd3d128 v0,v0,5` did not (a read not seen). One list for both now, the exit check's.
"""
import re

NOREAD = re.compile(r'^(vspltis[bhw]|vspltis[bhw]128|lvlx|lvlx128|lvrx|lvrx128)$')
# banjo-nx (2026-11-19, the rebase; a handoff): more forms the generated code writes whole without reading the
# destination (checked in N&B's tree: REX_VUPKD3D_*, simde unpack / shift / convert / estimate stores of the sources
# only), where reg_liveness.defuse counts the destination as read; they count only when the destination is not also a
# source. And the float estimates defuse does not know (it answers "everything"): they read their one source.
NODEST = re.compile(r'^(vupkd3d128|vmrghw|vmrglw|vmrghw128|vmrglw128|vsraw|vsrw|vslw|vctsxs|vctuxs|vcfsx|vcfux|'
                    r'vexptefp|vlogefp|vrefp|vrsqrtefp|vexptefp128|vlogefp128|vrefp128|vrsqrtefp128)$')
FLOAT_EST = re.compile(r'^(fres|frsqrte)$')
SELF = re.compile(r'^(vxor|vxor128|vsubuwm|vsububm|vsubuhm|vandc|vandc128)$')


def def_use(rl, name, operands):
    """(written, read) of an instruction's comment, a register whose value does not matter left out of the second; read is
    rl.ALL for one that is not known. 'rl' is tools/reg_liveness.py."""
    mn = name.rstrip('.')
    ops = [o.strip() for o in operands.split(',')]
    if mn.startswith('('):
        return 0, 0  # banjo-nx: a post-codegen tool's note in the comments, "(tools/vec_lvlx_splat.py: ...)", no instruction
    if FLOAT_EST.match(mn) and len(ops) == 2:
        return rl.regs(ops[0]), rl.regs(ops[1])
    if NODEST.match(mn) and ops and ops[0] not in ops[1:]:
        try:
            d, u = rl.defuse(name, operands)
        except Exception:
            return 0, rl.ALL
        dv = rl.regs(ops[0])
        return d | dv, u & ~dv
    try:
        d, u = rl.defuse(name, operands)
    except Exception:
        return 0, rl.ALL
    if NOREAD.match(mn) and ops:
        dv = rl.regs(ops[0])
        return d | dv, u & ~dv
    if SELF.match(mn) and len(ops) == 3 and ops[1] == ops[2]:
        return d | rl.regs(ops[0]), u & ~rl.regs(ops[1])
    # banjo-nx (2026-11-19): `subfe rD,rX,rX` is ~rX + rX + CA = CA - 1: the carry's value only, not rX's (N&B: 96 such
    # reads after indirect calls).
    if mn in ('subfe', 'subfeo') and len(ops) == 3 and ops[1] == ops[2]:
        return d, u & ~rl.regs(ops[1])
    # `mr rX,rX` / `or rX,rX,rX` (the compiler's no-op markers): the register keeps its value whatever it is.
    if mn in ('mr', 'or') and ops and all(o == ops[0] for o in ops):
        return d, u & ~rl.regs(ops[0])
    return d, u
