"""hidden_args_test.py: the hidden parameters of the machine copies' inlined functions (tools/batch9/cc.py, ideas 5511b and 5547) get the arguments meant for them.

A member that answers or takes words of its caller's stack frame has pointer parameters behind its registers (`uint64_t* rex_fo_l_r3_8_4 = nullptr`; f: 5511b, g: 5547, the same step
once more). They are left out at a call that has nothing for them, so an argument on the wrong one compiles: Project Gotham Racing 4's cars stood on their tails for it
(pgr4-nx, 2026-12-29: 5547's three behind two of 5511b's that the call had left out).

    python tools/tests/hidden_args_test.py [ROOT ...]     the made-up case, then every copy under ROOT/hot (default: app/generated and the trees beside it)"""
import concurrent.futures, glob, os, re, sys

HERE = os.path.dirname(os.path.abspath(__file__)); REPO = os.path.dirname(os.path.dirname(HERE))
HEAD = re.compile(r'\bvoid (f_sub_[0-9A-F]{8})\(([^\n]*)\) \{\r?$', re.M); CALL = re.compile(r'(?<!void )\b(f_sub_[0-9A-F]{8})\(ctx, base, s, ([^;{}()]*)\);')
ARG = re.compile(r'&?rex_([a-z])[woi]_(\w+?)_(m?)(\d+)_(\d+)$'); PAR = re.compile(r'\* rex_([a-z])([oi])_(\w+?)_(m?)(\d+)_(\d+)')


def wrong(text):
    """(calls with such arguments, [what is wrong])"""
    sig = {m.group(1): [q.strip() for q in m.group(2).split(',')][3:] for m in HEAD.finditer(text)}; n = 0; bad = []
    for m in CALL.finditer(text):
        A = [q.strip() for q in m.group(2).split(',')]
        if not any(ARG.match(a) for a in A) or m.group(1) not in sig: continue
        S = sig[m.group(1)]; n += 1; off = {}
        for i, a in enumerate(A):
            q = ARG.match(a)
            if not q: continue
            p = PAR.search(S[i]) if i < len(S) else None
            if not p or p.group(1) != q.group(1): bad.append((m.group(1), a, S[i] if i < len(S) else 'no parameter')); continue
            d = lambda k, s, z: (-int(s) if k else int(s)) + int(z)      # the word's end: a shorter word is the low end of a longer one
            x = d(q.group(3), q.group(4), q.group(5)) - d(p.group(4), p.group(5), p.group(6))
            if off.setdefault((p.group(3), a[0] == '&' or q.group(2)), x) != x or a[0] != '&' and q.group(2) == p.group(3) and x: bad.append((m.group(1), a, S[i]))
    return n, bad


def one(path):
    with open(path, encoding='utf-8', errors='replace') as f: t = f.read()
    return (os.path.basename(path),) + (wrong(t) if 'uint64_t* rex_' in t else (0, []))


def made_up():
    head = 'static inline void f_sub_82000010(PPCContext& ctx, uint8_t* base, S& s, PPCRegister& l_r3, uint64_t* rex_fo_l_r3_8_4, uint64_t* rex_go_l_r3_4_4, uint64_t* rex_go_l_r3_8_4) {\n'
    call = '\t{ f_sub_82000010(ctx, base, s, l_r3, %s); if (s.Stopped()) return; }\n'
    good = ('nullptr, &rex_gw_l_r1_m76_4, &rex_gw_l_r1_m72_4', '&rex_fw_l_r1_m72_4', 'nullptr, rex_go_l_r3_4_4, rex_go_l_r3_8_4', '&rex_fw_l_r1_m72_4, nullptr, &rex_gw_l_r1_m72_4')
    evil = ('&rex_gw_l_r1_m76_4, &rex_gw_l_r1_m72_4', 'rex_go_l_r3_4_4, rex_go_l_r3_8_4', 'nullptr, &rex_gw_l_r1_m72_4, &rex_gw_l_r1_m76_4', 'nullptr, nullptr, nullptr, &rex_gw_l_r1_m72_4')
    return all(wrong(head + call % c) == (1, []) for c in good) and all(wrong(head + call % c)[1] for c in evil)


def main(roots):
    assert made_up(), 'the made-up calls'
    roots = roots or [d for d in glob.glob(REPO + '/app/generated*') if os.path.isdir(d + '/hot')]; files = [p for r in roots for p in glob.glob(r + '/hot/n_*.h')]; calls = 0; bad = []
    with concurrent.futures.ThreadPoolExecutor(8) as x:
        for name, n, b in x.map(one, files, chunksize=64): calls += n; bad += [(name,) + q for q in b]
    for b in bad: print('WRONG %s: %s gets %s on "%s"' % b)
    print('hidden_args_test: the made-up calls ok; %d copies, %d calls with hidden arguments, %d arguments on the wrong parameter' % (len(files), calls, len(bad)))
    return 1 if bad else 0


if __name__ == '__main__': sys.exit(main(sys.argv[1:]))
