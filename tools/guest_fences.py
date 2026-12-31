#!/usr/bin/env python3
"""blur-nx (2026-11-16, the 15 ms batch, #164 / #165 of docs/cpu-codegen-recheck-360-precision-1114.md): the guest's
sync, lwsync and eieio fences with the PowerPC's own orderings (a post-codegen step, before every tool that reads
the statements).

The generator writes every fence as a C++ fence: sync and eieio `std::atomic_thread_fence(std::memory_order_seq_cst)`,
lwsync `std::atomic_thread_fence(std::memory_order_acq_rel)`. On AArch64 GCC makes all three one full `dmb ish`, which
also orders a store before a later load: the one ordering lwsync does not give, and the costly one (it drains the
store buffer). What the PowerPC fences order:

  - sync: everything. `dmb ish`, as before.
  - lwsync: load-load, load-store, store-store (not store-load). `dmb ishld` (a load before any later access) plus
    `dmb ishst` (a store before a later store): exactly those three.
  - eieio, on cacheable memory: stores before later stores. `dmb ishst`. (The eieio of an MMIO access sequence is the
    generator's MMIO path, not one of these fences.)

So each is exact with respect to the 360's memory model. The x86 PC build keeps the C++ fences (x86 orders all but
store-load by itself). On AArch64 the byte g_rex_guest_fence_full (sdk/src/core/atomic_posix.cpp; the app's key
blur_guest_fences_split false sets it) gives lwsync and eieio the full `dmb ish` back at run time: the A/B on the
console without a second build.

The generator writes each instruction's text as a comment on the line before its statement (`// lwsync`); that is how
the three are told apart (sync and eieio are the same statement). Rewrites:
  // sync    + std::atomic_thread_fence(std::memory_order_seq_cst);  -> REX_GUEST_SYNC();
  // lwsync  + std::atomic_thread_fence(std::memory_order_acq_rel);  -> REX_GUEST_LWSYNC();
  // eieio   + std::atomic_thread_fence(std::memory_order_seq_cst);  -> REX_GUEST_EIEIO();
tools/localize_native.py knows the three macros as fences (the guard's stop in front, the card run flushed).

Port 2336 (di-nx, ramonDias07, 2026-12-17 there: a full barrier by hand in one function of Dead Island; the rule for every game is
ours): the lwsync behind an interlocked operation is a full fence, REX_GUEST_SYNC(). The PowerPC's text leaves a store and a later load
free over an lwsync, but the 360's cores run in order, and what `stwcx.` answers, which the `bne-` behind it asks, is known only once its
store is made: the loads behind the loop came after that store (our reading, from two games that never hung there). The A57 loads ahead
of it. Dead Island's job system counts a job down
(lwarx / addi / stwcx. / bne-), then lwsync, then looks who sleeps; a sleeper notes that it sleeps, sync, and looks at the count again.
Both could see the old value: nobody woke anybody and the game stood still, its music playing (their console test 43; brazuca-nx had
the same with another library, port 2053's list by hand). An lwsync that a `stwcx.` or `stdcx.` can reach in at most 16 instructions,
with no call and no fence in between, takes the full form; the others stay. A stronger fence changes no value. Beautiful Katamari has
11 lwsyncs, 3 of them behind one (a plain count of its text). RENUT_LWSYNC_BEHIND_CAS=0: none (and a tree that has them is put back). Test: tools/tests/guest_fences_test.py.

  python tools/guest_fences.py --gen app/generated [--check] [--undo]
Idempotent.
"""
import argparse
import os
import re
import sys

FENCES = {
    'sync': ('std::atomic_thread_fence(std::memory_order_seq_cst);', 'REX_GUEST_SYNC();'),
    'lwsync': ('std::atomic_thread_fence(std::memory_order_acq_rel);', 'REX_GUEST_LWSYNC();'),
    'eieio': ('std::atomic_thread_fence(std::memory_order_seq_cst);', 'REX_GUEST_EIEIO();'),
}
COMMENT = re.compile(r'^\s*// (sync|lwsync|eieio)\s*$')
MARKER = '// rexglue ports: guest fences with the PowerPC orderings (tools/guest_fences.py)'
MACROS = MARKER + '''
#ifndef REX_GUEST_LWSYNC
#if defined(REX_GUEST_FENCES_LEGACY) || !defined(__aarch64__)
#define REX_GUEST_SYNC() std::atomic_thread_fence(std::memory_order_seq_cst)
#define REX_GUEST_LWSYNC() std::atomic_thread_fence(std::memory_order_acq_rel)
#define REX_GUEST_EIEIO() std::atomic_thread_fence(std::memory_order_release)
#elif !defined(REX_GUEST_FENCES_RUNTIME_SWITCH)
// renut-ultimate (2026-12-09, game-code idea 79; docs/game-code-ideas.md): the split forms without the run-time switch
// (blur_guest_fences_split, on by default): no load of g_rex_guest_fence_full (through the GOT: it never had a hidden
// declaration) and branch at every lwsync and eieio. The key is not read in such a build.
// REX_GUEST_FENCES_RUNTIME_SWITCH (CMake RENUT_GUEST_FENCES_FIXED=OFF): the key's switch back.
#define REX_GUEST_SYNC() __asm__ __volatile__("dmb ish" ::: "memory")
#define REX_GUEST_LWSYNC() __asm__ __volatile__("dmb ishld\\n\\tdmb ishst" ::: "memory")
#define REX_GUEST_EIEIO() __asm__ __volatile__("dmb ishst" ::: "memory")
#else
extern "C" unsigned char g_rex_guest_fence_full;  // 1: lwsync and eieio as a full dmb ish (sdk/src/core/atomic_posix.cpp)
#define REX_GUEST_SYNC() __asm__ __volatile__("dmb ish" ::: "memory")
#define REX_GUEST_LWSYNC()                                                          \\
  do {                                                                              \\
    if (g_rex_guest_fence_full) [[unlikely]]                                        \\
      __asm__ __volatile__("dmb ish" ::: "memory");                                 \\
    else                                                                            \\
      __asm__ __volatile__("dmb ishld\\n\\tdmb ishst" ::: "memory");                  \\
  } while (0)
#define REX_GUEST_EIEIO()                                                           \\
  do {                                                                              \\
    if (g_rex_guest_fence_full) [[unlikely]]                                        \\
      __asm__ __volatile__("dmb ish" ::: "memory");                                 \\
    else                                                                            \\
      __asm__ __volatile__("dmb ishst" ::: "memory");                               \\
  } while (0)
#endif
#endif
'''


FUNC = re.compile(r'^DEFINE_REX_FUNC\(')
INSN = re.compile(r'^\s*// ([a-z][\w.]*[+-]?)(?:\s|$)')
LABEL = re.compile(r'^(loc_[0-9A-Fa-f]+):')
GOTO = re.compile(r'\bgoto (loc_[0-9A-Fa-f]+);')
FAR = 16  # the instructions between the store and the lwsync, at most


def behind_cas(lines):
    """The numbers of the `// lwsync` lines that a stwcx. / stdcx. reaches within FAR instructions, no call or fence in between."""
    found = set()
    start = None
    for at in range(len(lines) + 1):
        if at < len(lines) and FUNC.match(lines[at]):
            start = at
        elif start is not None and (at == len(lines) or lines[at].rstrip() == '}'):
            found |= _behind_cas(lines, start, at)
            start = None
    return found


def _behind_cas(lines, start, end):
    ops, labels = [], {}  # [name, line, the labels it can go to, whether it can go on]
    for i in range(start, end):
        line = lines[i]
        m = INSN.match(line)
        if m:
            ops.append([m.group(1), i, [], True])
            continue
        m = LABEL.match(line)
        if m:
            labels[m.group(1)] = len(ops)
            continue
        if not ops:
            continue
        ops[-1][2] += GOTO.findall(line)
        text = line.strip()
        if text.startswith(('goto ', 'return')) or text.startswith('{') and 'return;' in text and 'if (' not in text:
            ops[-1][3] = False
    if not any(op[0] == 'lwsync' for op in ops):
        return set()
    found = set()
    for first, op in enumerate(ops):
        if op[0] not in ('stwcx.', 'stdcx.'):
            continue
        seen, now = {first}, [first]
        for _ in range(FAR + 1):
            then = []
            for n in now:
                for k in [labels[t] for t in ops[n][2] if t in labels] + ([n + 1] if ops[n][3] else []):
                    if k >= len(ops) or k in seen:
                        continue
                    seen.add(k)
                    name = ops[k][0]
                    if name == 'lwsync':
                        found.add(ops[k][1])
                    elif name not in ('sync', 'bl', 'bla', 'bctrl', 'bcctrl', 'sc'):
                        then.append(k)
            now = then
    return found


def strengthen(lines, on=True):
    """Port 2336: each lwsync's macro as behind_cas has it. How many are full ones."""
    full = behind_cas(lines) if on else set()
    for i in range(1, len(lines)):
        m = COMMENT.match(lines[i - 1])
        if m and m.group(1) == 'lwsync':
            old, new = ('REX_GUEST_LWSYNC();', 'REX_GUEST_SYNC();') if i - 1 in full else ('REX_GUEST_SYNC();', 'REX_GUEST_LWSYNC();')
            lines[i] = lines[i].replace(old, new)
    return len(full)


def rewrite(text, undo):
    lines = text.split('\n')
    counts = {'sync': 0, 'lwsync': 0, 'eieio': 0, 'full': 0}
    if undo:
        strengthen(lines, False)
    for i in range(1, len(lines)):
        m = COMMENT.match(lines[i - 1])
        if not m:
            continue
        kind = m.group(1)
        old, new = FENCES[kind]
        if undo:
            old, new = new, old
        stripped = lines[i].strip()
        if stripped == old:
            lines[i] = lines[i][:len(lines[i]) - len(lines[i].lstrip())] + new
            counts[kind] += 1
    if not undo and 'lwsync' in text:
        counts['full'] = strengthen(lines, os.environ.get('RENUT_LWSYNC_BEHIND_CAS', '1') != '0')
    return '\n'.join(lines), counts


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('--gen', required=True, help='generated folder (*_recomp.N.cpp and *_pch.h)')
    ap.add_argument('--check', action='store_true')
    ap.add_argument('--undo', action='store_true')
    a = ap.parse_args()
    files = sorted(f for f in os.listdir(a.gen) if re.match(r'\w+_recomp\.\d+\.cpp$', f))
    pchs = [f for f in os.listdir(a.gen) if f.endswith('_pch.h')]
    if not files or len(pchs) != 1:
        sys.exit('ERROR (post-codegen patch): guest_fences: no *_recomp.N.cpp or no single *_pch.h in %s' % a.gen)
    total = {'sync': 0, 'lwsync': 0, 'eieio': 0, 'full': 0}
    changed = 0
    for f in files:
        path = os.path.join(a.gen, f)
        text = open(path, encoding='utf-8').read()
        if 'atomic_thread_fence' not in text and 'REX_GUEST_' not in text:
            continue
        new, counts = rewrite(text, a.undo)
        if new != text:
            changed += 1
            if not a.check:
                open(path, 'w', encoding='utf-8', newline='\n').write(new)
        for k in total:
            total[k] += counts[k]
    pch = os.path.join(a.gen, pchs[0])
    text = open(pch, encoding='utf-8').read()
    if not a.undo and MARKER not in text:
        anchor = '#define REX_LOAD_U8(x)'
        if anchor not in text:
            sys.exit('ERROR (post-codegen patch): guest_fences: no REX_LOAD_U8 in %s: the generated pch changed' % pch)
        if not a.check:
            open(pch, 'w', encoding='utf-8', newline='\n').write(text.replace(anchor, MACROS + anchor, 1))
    print('guest_fences%s: %d sync, %d lwsync, %d eieio %s in %d files; %d lwsync behind a compare-and-swap in full' % (
        ' (check only)' if a.check else '', total['sync'], total['lwsync'], total['eieio'],
        'restored' if a.undo else 'rewritten', changed, total['full']))


if __name__ == '__main__':
    main()
