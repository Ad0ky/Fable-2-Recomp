"""Port 2251 (after sonic-free-riders-nx, boraeskicioglu, 2026-12-30): the system's dialogs in their Kinect form (sdk/src/kernel/xam/
xam_ui.cpp, XamShowNui...UI). Their functions, cut out of the source and compiled for this PC, hand every argument but the first, the
tracking id, to the dialog a controller opens, and with xam_nui_dialogs off give the first argument back, as the stubs did. In the text:
no such export is a stub that leaves the register as it was, and the three questions of xam_nui.cpp answer no. Mistakes are planted.
Needs a host C++ compiler; that part is skipped without."""
import os
import re
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
XAM = os.path.join(HERE, '..', '..', 'sdk', 'src', 'kernel', 'xam')
CXX = os.environ.get('RT_CXX', 'C:/devkitPro/msys2/clang64/bin/clang++.exe')
PROGRAM = r'''
#include <cstdint>
#include <cstdio>
#include <vector>
using u32 = uint32_t;
using u64 = uint64_t;
template <int N> struct Mapped { u32 at; };
using mapped_wstring = Mapped<0>;
using mapped_u32 = Mapped<1>;
using mapped_void = Mapped<2>;
static bool g_on;
#define REXCVAR_GET(name) KEY_##name
#define KEY_xam_nui_dialogs g_on
static std::vector<u64> g_got;
static int g_which;
template <class... T> static u32 Note(int which, T... v) {
  g_which = which;
  g_got = {u64(v)...};
  return 0x3E5;  // pending
}
u32 XamShowMessageBoxUI_entry(u32 user, mapped_wstring title, mapped_wstring text, u32 count, mapped_u32 buttons, u32 active, u32 flags,
                              mapped_u32 result, mapped_void overlapped) {
  return Note(1, user, title.at, text.at, count, buttons.at, active, flags, result.at, overlapped.at);
}
u32 XamShowDeviceSelectorUI_entry(u32 user, u32 type, u32 flags, u64 total, mapped_u32 id, mapped_void overlapped) {
  return Note(2, user, type, flags, total, id.at, overlapped.at);
}
void XamShowDirtyDiscErrorUI_entry(u32 user) { Note(4, user); }
#include "cut.inc"
u32 XamShowSigninUI_entry(u32 panes, u32 flags) { return Note(3, panes, flags); }
#define CHECK(x) do { if (!(x)) { std::printf("line %d: %s\n", __LINE__, #x); return 1; } } while (0)
int main() {
  for (int on = 0; on < 2; ++on) {
    g_on = on;
    const auto is = [&](u32 r, int which, std::vector<u64> got) {
      const bool ok = on ? (which == 4 || r == 0x3E5) && g_which == which && g_got == got : r == 77 && g_which == 0;
      g_which = 0;
      return ok;
    };
    CHECK(is(XamShowNuiMessageBoxUI_entry(77, 1, {2}, {3}, 4, {5}, 6, 7, {8}, {9}), 1, {1, 2, 3, 4, 5, 6, 7, 8, 9}));
    CHECK(is(XamShowNuiDeviceSelectorUI_entry(77, 1, 2, 3, 0x123456789ull, {5}, {6}), 2, {1, 2, 3, 0x123456789ull, 5, 6}));
    CHECK(is(XamShowNuiSigninUI_entry(77, 1, 2), 3, {1, 2}));
    CHECK(is(XamShowNuiDirtyDiscErrorUI_entry(77, 1), 4, {1}));
  }
  return 0;
}
'''
PLANTED = (
    ('the tracking id handed on', 'XamShowMessageBoxUI_entry(user_index, title_ptr', 'XamShowMessageBoxUI_entry(tracking_id, title_ptr'),
    ('title and text the other way round', 'user_index, title_ptr, text_ptr, button_count', 'user_index, text_ptr, title_ptr, button_count'),
    ('flags and focused button', 'button_ptrs, active_button, flags,', 'button_ptrs, flags, active_button,'),
    ('the size in 32 bits', 'content_flags, total_requested, device', 'content_flags, u32(total_requested), device'),
    ('the sign-in without its panes', 'XamShowSigninUI_entry(panes, flags);\n}', 'XamShowSigninUI_entry(tracking_id, panes);\n}'),
    ('the disc error without the key', 'if (REXCVAR_GET(xam_nui_dialogs)) {', 'if (true) {'),
)


def main():
    bad = 0

    def check(what, ok):
        nonlocal bad
        bad += not ok
        print('%s %s' % ('ok  ' if ok else 'FAIL', what))

    ui, nui = (open(os.path.join(XAM, n), encoding='utf-8').read().replace('\r\n', '\n') for n in ('xam_ui.cpp', 'xam_nui.cpp'))

    def text_ok(ui, nui):
        table = open(os.path.join(XAM, 'export_table.inc'), encoding='utf-8').read()
        names = [n for n in re.findall(r'\b(XamShowNui\w+)', table) if n != 'XamShowNuiTroubleshooterUI']
        answered = all(re.search(r'REX_EXPORT(_STUB_RETURN_IF)?\(__imp__%s,' % n, ui) for n in names)
        return (len(names) == 20 and answered and 'REX_EXPORT_STUB(__imp__XamIsNuiUIActive)' not in ui and
                all(re.search(r'REX_EXPORT_STUB_RETURN_IF\(__imp__%s, REXCVAR_GET\(xam_nui_absent\), (REXCVAR_GET\(kinect_from_pad\) \? 1 : )?0\);' % n, nui)
                    for n in ('XamNuiIsDeviceReady', 'XamNuiHudIsEnabled', 'XamNuiIsChatMicEnabled')))

    check('every Kinect dialog has an answer, the three questions too', text_ok(ui, nui))
    line = 'REX_EXPORT_STUB_RETURN_IF(__imp__XamShowNuiPartyUI, REXCVAR_GET(xam_nui_dialogs), 0x0000065Bu);'
    check('planted, found: one left a stub', ui.count(line) == 1 and not text_ok(ui.replace(line, 'REX_EXPORT_STUB(__imp__XamShowNuiPartyUI);'), nui))
    if not os.path.exists(CXX):
        print('SKIPPED: no %s' % CXX)
        return bad != 0
    a = ui.index('u32 XamShowSigninUI_entry(u32 unk, u32 unk_mask);')
    cut = ui[a:ui.index('uint32_t XamShowMessageBoxUIEx_entry()', a)]
    env = dict(os.environ, PATH=os.path.dirname(CXX) + os.pathsep + os.environ['PATH'])
    with tempfile.TemporaryDirectory() as d:
        open(os.path.join(d, 't.cpp'), 'w').write(PROGRAM)
        exe = os.path.join(d, 't.exe')
        for what, old, new in ((None, '', ''),) + PLANTED:
            assert what is None or cut.count(old) == 1, what
            open(os.path.join(d, 'cut.inc'), 'w').write(cut if what is None else cut.replace(old, new))
            subprocess.run([CXX, '-std=c++20', '-O1', '-static', os.path.join(d, 't.cpp'), '-o', exe], check=True, env=env)
            r = subprocess.run([exe], capture_output=True, text=True)
            check('the arguments ' + r.stdout.strip() if what is None else 'planted, found: ' + what, (r.returncode == 0) == (what is None))
    print('%d failed' % bad if bad else 'all ok')
    return bad != 0


if __name__ == '__main__':
    sys.exit(main())
