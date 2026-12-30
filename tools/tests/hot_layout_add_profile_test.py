"""banjo-nx (2026-12-29), tools/hot_layout.py --add-profile: what of a console profile joins the hot list.

    python tools/tests/hot_layout_add_profile_test.py
"""
import contextlib
import io
import os
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
sys.path.insert(0, os.path.join(ROOT, 'tools'))
import hot_layout  # noqa: E402
import switch_hot_bulk  # noqa: E402

# address, name (the names at one address as nm gives them)
NM = [(0x1000, '__imp__sub_80000000'), (0x1000, 'sub_80000000'),    # generated
      (0x2000, 'sub_80000010'),                                     # a copy in place: alone
      (0x3000, '_ZN3rex4hostEv'),                                   # host code
      (0x4000, '__imp__sub_80000020'), (0x5000, 'sub_80000020'),    # hooked: two addresses
      (0x6000, '__imp__rex_Named'), (0x6000, 'rex_Named'),          # generated, by name
      (0x7000, '__imp__sub_80000030'), (0x7000, 'sub_80000030'),    # sampled only while loading
      (0x8000, '__imp__sub_80000040'), (0x8000, 'sub_80000040'),    # listed already
      (0x9000, '__imp__sub_80000050'), (0x9000, 'sub_80000050'), (0x9100, '__imp__sub_80000050.part.0')]


def symbols(_):
    by_name, at = {}, {}
    for a, n in NM:
        by_name.setdefault(n, a)
        at[a] = n
    return sorted(at), [at[a] for a in sorted(at)], by_name, {'sub_80000010'}


def report(*pcs):
    return ('==== 10.0 s | mode: docked | game 30.0 fps\n-- thread 1 "Main XThread": CPU 90.0%\n' +
            ''.join('  1.0%%  pc image+0x%x x%d\n' % p for p in pcs))


switch_hot_bulk.symbols = symbols
with tempfile.TemporaryDirectory() as folder:
    profile, listed = os.path.join(folder, 'rex_profile.log'), os.path.join(folder, 'hot.txt')
    open(profile, 'w').write(report((0x7010, 9)) + report((0x1010, 2), (0x2010, 5), (0x3010, 5), (0x4010, 5), (0x5010, 5),
                                                          (0x6010, 1), (0x8010, 5), (0x9110, 1), (0x9010, 1)))

    def names(minimum):
        open(listed, 'w').write('# old\nsub_80000040\nsub_80000060\n')
        with contextlib.redirect_stdout(io.StringIO()):
            hot_layout.add_profile(profile, 'elf', listed, 1, minimum)
            once = open(listed).read()
            hot_layout.add_profile(profile, 'elf', listed, 1, minimum)
        assert open(listed).read() == once, 'a second run changed the list'
        return [l for l in once.split('\n') if l and l[0] != '#']

    assert names(1) == ['sub_80000040', 'sub_80000060', 'rex_Named', 'sub_80000000', 'sub_80000050'], names(1)
    assert names(2) == ['sub_80000040', 'sub_80000060', 'sub_80000000', 'sub_80000050'], names(2)
print('hot_layout_add_profile_test: OK')
