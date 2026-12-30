#!/usr/bin/env python3
"""The XAudio limiter's localized copy (app/generated/hot/n_82B6A678.h, f_sub_82B6A678) computes log10 only where its result is used.

The limiter (guest sub_82B6A678, 256 samples a channel) does for every sample:
    env = (c76 * env + |x|) / c72;   db = log10(env);   if (env > T [r31+12]) gain = pow(10, -(db*20 - T)*c68*0.05)
    else gain = 1.0;  ... smoothing, output.
The dB value is read only on the env > T path. On the console (2026-12-29) that path has no sample at all, and the limiter costs 3.0 ms of
a 65 ms frame on the audio core, most of it log10 with its two double divisions. So nearly every log10 is dead work.

The rewrite of the copy's loop (the recompiled original, which the hook's guard compares against, is NOT changed):
    if (BANJO_LAZY_LOG10_ON && !(env > [r31+12])) lz.Skip(env);        // the same compare as the one below the call
    else { <what was skipped before, if it still shows>; <the call, unchanged>; lz.Clear(); }
and behind the loops, before anything is written back: <what was skipped, if it still shows>.

Why the result is the same (registers, guest memory, flush mode):
  - On the skipped path nothing reads what log10 leaves: f1 / f13 are set again before they are read, f11 and f12 are loaded again, f0 and
    cr6 come from [r31+12] and the compare. log10 does not write [r31+12]: its stores are in its own frame below the limiter's r1.
  - What log10 leaves behind (f1, f3-f13, r6-r10, a few words of its dead frame) is made again before it can be seen: LazyReplay runs the
    skipped calls that still count. rex_log has four ways: x == 1, inf / nan, x <= 0, and the main way. The main way writes every register and
    word the others write, so it buries every call before it; of the others the last one of each way counts, in the order they came. That is
    at most four calls. A call that is not skipped buries the skipped ones too when it takes the main way (nothing to replay).
  - The flush mode is off all through the loop, and log10 keeps it.
Check: the hook's guard (banjo_hot_guest.cpp) runs the copy and the original on the same input and compares every register and every byte
either wrote (banjo_cpu_verify on the PC). tools/tests/limiter_lazy_log10_test.py compares the two on made-up calls.
Switch back: the CMake option BANJO_HOT_LAZY_LOG10=OFF (BANJO_LAZY_LOG10_ON=0, the copy as it was), or the key banjo_cpu_native_sub_82B6A678.

banjo-nx (2026-12-29): the step had found nothing since the rebase of 2026-11-19: the tools changed the copies' forms (registers by reference,
write-backs at the loop's end, REX_COMPARE_FLOATS, REX_RQZ) and it knew whole lines by heart. Now it runs last, on the final text, reads the
statements by their parts, and a copy it cannot read is a warning at the end of post_codegen.py's output.

  python tools/limiter_lazy_log10.py --hot <generated hot folder> [--check]
Idempotent. Leaves the file as it is, with a warning, if the statements are not the expected ones.
"""
import argparse
import os
import re
import sys

FILE = 'n_82B6A678.h'
MARK = '// limiter_lazy_log10.py: log10 only where the dB value is read'
SUPPORT = MARK + r'''
#ifndef BANJO_LAZY_LOG10_ON
#define BANJO_LAZY_LOG10_ON 1
#endif
// The skipped log10 calls that still show: the last one of the main way, then the last one of each other way after it, in their order.
struct LazyLog10 {
  double main_x = 0, x[3] = {};
  uint32_t way[3] = {}, n = 0;
  bool main = false;
  // rex_log's tests in their order: x == 1.0 / the exponent all ones (inf, nan) / not above 0.0 / the main way (3).
  [[gnu::always_inline]] static uint32_t Way(double v) {
    if (v == 1.0) return 0;
    if ((std::bit_cast<uint64_t>(v) & 0x7FF0000000000000ull) == 0x7FF0000000000000ull) return 1;
    return v > 0.0 ? 3 : 2;
  }
  [[gnu::always_inline]] void Skip(double v) {
    const uint32_t w = Way(v);
    if (w == 3) {  // it buries all before it
      main_x = v;
      main = true;
      n = 0;
      return;
    }
    if (n && way[n - 1] == w) {  // silence: the same way again
      x[n - 1] = v;
      return;
    }
    uint32_t k = 0;
    for (uint32_t i = 0; i < n; ++i)
      if (way[i] != w) x[k] = x[i], way[k++] = way[i];
    x[k] = v;
    way[k] = w;
    n = k + 1;
  }
  [[gnu::always_inline]] bool Any() const { return main || n != 0; }
  [[gnu::always_inline]] void Clear() { main = false, n = 0; }
};
'''
DEFINITION = re.compile(r'^template <class S>\n(?:\[\[gnu::\w+\]\] )?static (?:inline )?void f_rex_log10\((.*)\) \{$', re.M)
HEAD = re.compile(r'^(?:BANJO_HOT_ROOT_SPEC )?static void f_sub_82B6A678\(.*\) \{$', re.M)
CALL = re.compile(r'^\t\{ f_rex_log10\(ctx, base, s, ([\w, ]+)\); if \(s\.Stopped\(\)\) return; \}$')
# The statement in front of the call and the ones behind it: env into f1; dB = float(f1) * 20; the compare of env with T; the way past pow.
BEFORE = r'\tl_f1\.f64 = (f\d+)\.f64;'
AFTER = [r'\tctx\.fpscr\.disableFlushMode\(\);',
         r'\tl_f13\.f64 = double\(float\(l_f1\.f64\)\);',
         r'\tf0\.f64 = (double\(REX_LOAD_D_F32\((?:r31\.u32|REX_RQZ?\(r31\)), 12\)\));',
         r'\t(?:cr6\.compare\(|REX_COMPARE_FLOATS\(cr6, )(f\d+)\.f64, f0\.f64\);',
         r'\tl_f13\.f64 = (?:double\(float\(l_f13\.f64 \* f29\.f64\)\)|REX_FMULS(?:_L)?\(l_f13\.f64, f29\.f64\));',
         r'\tif \((?:!cr6\.gt|__builtin_expect_with_probability\(!cr6\.gt, 1, [\d.]+\))\) goto loc_82B6A758;']
LOOP_END = '\tif (cr6.lt) goto loc_82B6A6EC;'  # the channels' loop; behind it only its normal end goes on


class Unknown(Exception):
    pass


def replay(args):
    """The replay as statements for the limiter's body: on copies of the locals, so that the loop's own stay in registers."""
    regs = [a for a in args if a != 'rex_card_run']
    run = 'rex_card_run' in args
    copies = ''.join(' PPCRegister z_%s = %s;' % (r, r) for r in regs) + (' u32 z_run = rex_card_run;' if run else '')
    back = ''.join(' %s = z_%s;' % (r, r) for r in regs) + (' rex_card_run = z_run;' if run else '')
    names = ', '.join('z_run' if a == 'rex_card_run' else 'z_' + a for a in args)
    return '{ const LazyLog10 z_lz = lz;%s LazyReplay(ctx, base, s, %s, z_lz);%s if (s.Stopped()) return; }' % (copies, names, back)


def rewrite(text):
    """The copy's new text, or Unknown (what was not found)."""
    d = DEFINITION.search(text)
    if not d:
        raise Unknown('the copy of rex_log10 has another form')
    params = d.group(1)
    h = HEAD.search(text)
    end = text.find('\n}\n', h.end()) if h else -1
    if end < 0:
        raise Unknown('f_sub_82B6A678 not found')
    body = text[h.end():end].split('\n')
    sites = [k for k, l in enumerate(body) if 'f_rex_log10(' in l]
    if len(sites) != 1:
        raise Unknown('%d calls of rex_log10, not 1' % len(sites))
    k = sites[0]
    call = CALL.match(body[k])
    if not call:
        raise Unknown('the call of rex_log10 has another form: %s' % body[k].strip()[:120])
    args = call.group(1).split(', ')
    if params.split('S& s, ')[-1] != ', '.join(('u32& ' if a == 'rex_card_run' else 'PPCRegister& ') + a for a in args):
        raise Unknown('the call hands over other names than rex_log10 takes')
    env = re.fullmatch(BEFORE, body[k - 1])
    if not env:
        raise Unknown('in front of the call: %s' % body[k - 1].strip()[:120])
    found = []
    for want, line in zip(AFTER, body[k + 1:]):
        m = re.fullmatch(want, line)
        if not m:
            raise Unknown('behind the call: %s' % line.strip()[:120])
        found.append(m)
    limit, compared = found[2].group(1), found[3].group(1)
    if compared != env.group(1):
        raise Unknown('the compare is of %s, the call of %s' % (compared, env.group(1)))
    env = env.group(1) + '.f64'
    ends = [i for i, l in enumerate(body) if l == LOOP_END]
    if len(ends) != 1 or ends[0] < k:
        raise Unknown('%d ends of the channels\' loop, not 1' % len(ends))
    if any(re.search(r'\breturn;', l.replace('if (s.Stopped()) return;', '')) for l in body[k:ends[0]]):
        raise Unknown('a return inside the loops')
    prologue = [i for i, l in enumerate(body) if l == '\tREX_FUNC_PROLOGUE();']
    if len(prologue) != 1 or prologue[0] > k:
        raise Unknown('the prologue')
    again = replay(args)
    body[ends[0] + 1:ends[0] + 1] = ['\tif (lz.Any()) %s  // what the skipped calls left behind' % again]
    body[k:k + 1] = ['\tif (BANJO_LAZY_LOG10_ON && __builtin_expect(!(%s > %s), 1)) {' % (env, limit),
                     '\t\tlz.Skip(%s);  // the dB value is read only above the limit' % env,
                     '\t} else {',
                     '\t\tif (lz.Any() && LazyLog10::Way(%s) != 3) %s' % (env, again),
                     body[k - 1].replace('\t', '\t\t', 1) + '  // (the replay had its own f1)',
                     '\t' + body[k],
                     '\t\tlz.Clear();',
                     '\t}']
    body.insert(prologue[0] + 1, '\t[[maybe_unused]] LazyLog10 lz;')
    text = text[:h.end()] + '\n'.join(body) + text[end:]
    first = text.index('template <class S>\n')
    d = DEFINITION.search(text)
    text = (text[:d.start()] +
            'template <class S>\n[[gnu::noinline]] static void LazyReplay(%s, const LazyLog10& lz) {\n'
            '\tfor (uint32_t i = lz.main ? 0 : 1; i <= lz.n; ++i) {\n'
            '\t\tl_f1.f64 = i ? lz.x[i - 1] : lz.main_x;\n'
            '\t\tf_rex_log10(ctx, base, s, %s);\n'
            '\t\tif (s.Stopped()) return;\n\t}\n}\n\n' % (params, ', '.join(args)) + text[d.start():])
    declaration = ('template <class S>\n[[gnu::noinline]] static void LazyReplay(%s, const LazyLog10& lz);\n' % params)
    return text[:first] + SUPPORT + declaration + text[first:]


def left_alone(hot):
    """What to say when the game has the limiter's copy and the copy computes every log10 (for post_codegen.py's last words), or None."""
    path = os.path.join(hot, FILE)
    if not os.path.isfile(path) or MARK in open(path, encoding='utf-8').read():
        return None
    return ('WARNING: the XAudio limiter computes log10 for every sample (about 2 ms a frame on the audio core): tools/limiter_lazy_log10.py '
            'did not know its copy (%s). Teach it the new form; its own line further up says what it did not find.' % path)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--hot', required=True)
    ap.add_argument('--check', action='store_true', help='write nothing')
    a = ap.parse_args()
    path = os.path.join(a.hot, FILE)
    if not os.path.isfile(path):
        print('limiter_lazy_log10: no %s: this game has no copy of the limiter' % path)
        return
    text = open(path, encoding='utf-8').read()
    if MARK in text:
        print('limiter_lazy_log10: already done')
        return
    try:
        text = rewrite(text)
    except Unknown as e:
        print('limiter_lazy_log10: 0 places: %s' % e)
        print('limiter_lazy_log10: ' + (left_alone(a.hot) or ''), flush=True)
        return
    if not a.check:
        with open(path, 'w', encoding='utf-8', newline='\n') as f:
            f.write(text)
    print('limiter_lazy_log10: 1 place: the limiter computes log10 only above its limit')


if __name__ == '__main__':
    main()
