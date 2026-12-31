# Ports 2281 to 2283 (renut_lsfg_keep_2d): the places outside the pure rules (flat_picture_rule_test, flat_cover_rule_test, lsfg_flat_test) that have to
# agree with each other: the shader with lsfg_flat.h, the two draw entries, the present, the keys' texts. Each check is proven by a planted mistake.
#   python tools/tests/lsfg_keep_2d_wired_test.py
import os, re, sys

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
G = 'app/src/renut_engine/gpu/'
FILES = {
    'shader': G + 'shaders/host/lsfg_flat_light_ps.deko3d.glsl', 'flat': G + 'backend/lsfg_flat.h', 'light': G + 'backend/lsfg_light_draw.cpp',
    'lsfg': G + 'backend/lsfg_present.cpp', 'bare': G + 'backend/present_bare.inl', 'present': G + 'backend/present.cpp', 'draw': G + 'render/draw.cpp',
    'frame': G + 'render/flat_frame.cpp', 'head': G + 'render/flat_frame.h', 'smaa': G + 'render/smaa.cpp', 'device': G + 'd3d/hooks/device.cpp',
    'shaders': G + 'd3d/hooks/shader.cpp', 'tuning': G + 'banjo_renut_tuning.cpp', 'cmake': G + 'gpu.cmake', 'menu': 'app/src/game_menu.cpp',
}


def read(path):
    with open(os.path.join(ROOT, path), encoding='utf-8') as f:
        return f.read().replace('\r\n', '\n')


def body(text, start):
    """The text of the function (or struct) whose head has 'start': up to the first line that closes it."""
    at = text.find(start)
    if at < 0:
        return ''
    end = re.search(r'\n\}', text[at:])
    return text[at:at + end.end()] if end else text[at:]


def numbers(text):
    """The numbers of the arithmetic, as the shader (1.5 / 255.0) and the header (1.5f / 255.0f) write them; 0, 1 and 255 left out."""
    code = '\n'.join(l.split('//')[0] for l in text.split('\n') if not l.startswith('#'))
    return sorted(set(re.findall(r'(?<![\w.])\d+\.\d+', code)) - {'0.0', '1.0', '255.0'})


def checks(t):
    shader, header = body(t['shader'], 'void main()'), t['flat'][:t['flat'].find('struct Counted')]
    yield 'the shader has the numbers of lsfg_flat.h', numbers(shader) == numbers(header) == ['1.5', '2.0', '254.5', '4.0']
    yield 'nothing is taken off the share (dark scenes)', 'min(left' not in shader and 'float left = h.a * r.a;' in shader
    yield 'one end (an early return is a jump that Ryujinx does not follow)', 'return' not in re.sub(r'//.*', '', shader)
    yield 'the composite counts once a frame (its shader may draw the last copy too)', '!f.on || !target || f.composite)' in body(t['frame'], 'bool SceneDoneLocked(')
    yield 'the readout of a frame\'s draws costs nothing without the check', 'if (f.on && lsfg_bare::Checking() && ' in t['frame'] and \
        t['frame'].count('if (g_told.on') == t['frame'].count('g_told.Add(') + 1
    yield 'three pictures are filtered, the two of the frame are read by the pixel', shader.count('textureLod(') == 3 and shader.count('texelFetch(') == 2
    yield 'uam is told how many pictures there are', re.search(r'^// banjo-dk .*tex=5$', t['shader'], re.M) is not None and 'kImagesOver = 5;' in t['light']
    yield 'the cut-out only without alphas', 'over && !from.seen ? 1.0f : 0.0f' in t['light']
    yield 'both are built', 'lsfg_flat_light_ps' in t['cmake'] and 'lsfg_seen_ps' in t['cmake']

    # fable2-nx: DrawReplayedWayLocked is the base's DrawReplayedLocked; Fable's of that name counts what is dropped behind it.
    for name in ('bool DrawStateLocked(', 'bool DrawReplayedWayLocked('):
        heads = [m.start() for m in re.finditer(re.escape(name), t['draw'])]
        bodies = [body(t['draw'][at:], name) for at in heads]
        with_note = [b for b in bodies if 'FlatNoteLocked(device_state, call' in b]
        yield name + ') asks g_look once, and nothing else of this', len(with_note) == 1 and with_note[0].count('flat_frame::') == 1 and \
            'if (flat_frame::g_look) [[unlikely]]' in with_note[0]
    yield 'g_look is looked at before every call but the rare ones', t['draw'].count('if (flat_frame::g_look) [[unlikely]]') == 4
    yield 'g_look is 0 until a frame is generated', 'uint8_t g_look = 0;' in t['frame'] and 'g_look = on && f.places.notes ? kLookDraws : 0;' in t['frame']

    way = body(t['bare'], 'BareWay BareWayLocked(')
    off = way[:way.find('  way.on = true;\n  // (Nothing said')]
    yield 'the key is asked in one place', t['bare'].count('REXCVAR_GET(renut_lsfg_keep_2d)') == 1 and 'REXCVAR_GET(renut_lsfg_keep_2d)' not in t['present']
    yield 'key off: today\'s way, but for one frame', 'if (!KeepOn() || !lsfg_present::LaysOver())' in off and 'return way;' in off and \
        off.count('way.on = true;') == 1 and 'if (b.active)' in off
    yield 'a picture that is shown in another way is not used', '(b.ramp != g_gamma.uploaded || !SamePlace(b.plan, PlanScanOut(s, image, out_w, out_h)))' in way
    yield 'the generator is not given a frame with 2D beside one without', 'const bool fed = images.chain && (bare || !images.bare);' in t['lsfg'] and \
        'Blit(st.cmd, bare ? *bare : real, ow, oh, st.gen->Input(), gw, gh);' in t['lsfg']
    yield 'its images are drawn into by the game\'s own frame only without it', 'const bool draw_history = !apart && ' in t['present']
    restart = t['lsfg'][t['lsfg'].find('if (images.restart ||'):][:260]
    yield 'a start anew empties the generator and forgets the picture before', 'st.gen->Reset();' in restart and 'st.light.bare = nullptr;' in restart
    yield 'Renut\'s own 2D counts too', re.search(r'if \(way\.seen\)[^\n]*\n\s*banjo::renut_gpu::record::CoverIs\(cmd, plume::Deko3DCover::kAll', t['present']) is not None and \
        re.search(r'if \(way\.seen\)[^\n]*\n\s*banjo::renut_gpu::record::CoverIs\(cmd, plume::Deko3DCover::kOff', t['present']) is not None
    counts = re.search(r'HistoryTargets\(b\.out_w, b\.out_h, DkImageFormat_RGBA8_Unorm\) \? 3u : 4u', t['bare'])
    yield 'a picture for each job that may read one', counts is not None and 'kMost = 4;' in t['bare']
    yield 'the screen\'s picture is said at each swap', 'FlatShownLocked(front_buffer)' in t['device']
    yield 'the scene is smoothed though the 2D comes on top', 'flat_frame::TakesLocked()' in t['smaa']
    yield 'what is read of shaders is kept for it', t['shaders'].count('flat_frame::RecordsWanted()') == 4

    menu = t['menu']
    table = menu[menu.find('kLsfgKeep2dText[blur::kMenuLanguages] = {'):]
    table = table[:table.find('\n};')]
    rows = re.findall(r'\n    \{"((?:[^"\\]|\\.)+)",((?:\s*"(?:[^"\\]|\\.)*")+)\}', table)
    yield 'the menu\'s row speaks twelve languages', len(rows) == 12 and len({r[0] for r in rows}) == 12 and all('LSFG' in r[0] and '2' in r[0] for r in rows)
    yield 'its letters are in the font', 'kLsfgKeep2dText[lang].label' in menu and 'kLsfgKeep2dText[lang].help' in menu
    yield 'the row: on, off; on is the default', 'row(kt.label, "renut_lsfg_keep_2d", on_off(), 0, kt.help);' in menu
    texts = ''.join(body(t['lsfg'], '(renut_lsfg_' + k)[:900] for k in ('keep_2d, true', 'keep_2d_seen_through, true', 'keep_2d_check, 0.0', 'flat_frames, 0'))
    yield 'the keys and their defaults', texts.count('"Renut"') >= 4 and 'In-run A/B 2281' in t['lsfg'] and 'In-run A/B 2283' in t['lsfg'] and \
        'kAbKeep2d = 2281, kAbSeen = 2283' in t['lsfg'] and '!= 2281' in t['bare'] and '!= 2283' in t['bare']
    yield 'the log says what the two A/B targets are', all('case %d: return "' % n in t['tuning'] for n in (2281, 2283))


MISTAKES = [
    ('frame', '    if (g_told.on) [[unlikely]] {\n      static constexpr', '    {\n      static constexpr'),
    ('shader', '    float left =', '    if (w.z != 0.0)\n        return;\n    float left ='), ('frame', '!f.on || !target || f.composite)', '!f.on || !target)'),
    ('shader', 'most * 4.0', 'most * 3.0'), ('shader', 'float left = h.a * r.a;', 'float left = min(h.a * r.a, 1.0);'),
    ('shader', 'texelFetch(bare', 'textureLod(bare'), ('shader', 'tex=5', 'tex=3'), ('light', 'over && !from.seen', 'over && from.seen'),
    ('cmake', 'lsfg_seen_ps', 'lsfg_light_ps'), ('draw', 'FlatNoteLocked(device_state, call, &replay)', '(void)0'),
    ('draw', 'if (flat_frame::g_look) [[unlikely]]', 'if (true)'), ('frame', 'uint8_t g_look = 0;', 'uint8_t g_look = 1;'),
    ('present', '!apart && ', ''), ('bare', '!SamePlace(b.plan', 'SamePlace(b.plan'), ('bare', '    if (b.active) {', '    {'),
    ('lsfg', '(bare || !images.bare)', 'true'), ('lsfg', 'bare ? *bare : real', 'real'), ('bare', '? 3u : 4u', '? 2u : 3u'),
    ('present', 'CoverIs(cmd, plume::Deko3DCover::kOff', 'CoverIs(cmd, plume::Deko3DCover::kAll'), ('device', 'FlatShownLocked(front_buffer)', '(void)0'),
    ('smaa', 'flat_frame::TakesLocked()', 'false'), ('shaders', 'flat_frame::RecordsWanted()', 'false'),
    ('menu', 'LSFG：不处理 2D', 'LSFG：不處理 2D'), ('menu', 'on_off(), 0, kt.help', 'on_off(), 1, kt.help'),
    ('menu', 'kLsfgKeep2dText[lang].help', 'kLsfgDynamicText[lang].help'), ('bare', '!= 2283', '!= 2281'),
    ('tuning', 'case 2283:', 'case 2284:'),
    ('bare', 'REXCVAR_GET(renut_lsfg_keep_2d) &&', 'REXCVAR_GET(renut_lsfg_keep_2d) && REXCVAR_GET(renut_lsfg_keep_2d) &&'),
]


def main():
    texts = {k: read(p) for k, p in FILES.items()}
    bad = [name for name, ok in checks(texts) if not ok]
    for name in bad:
        print('WRONG:', name)
    for key, old, new in MISTAKES:
        if old not in texts[key]:
            bad.append(old)
            print('NOT THERE (a planted mistake has no place):', key, old)
            continue
        planted = dict(texts)
        planted[key] = texts[key].replace(old, new, 1)
        if all(ok for _, ok in checks(planted)):
            bad.append(old)
            print('NOT SEEN: in', FILES[key], '"%s" as "%s"' % (old, new))
    if bad:
        print(len(bad), 'wrong')
        return 1
    print('lsfg_keep_2d_wired_test: ok (%d checks, %d planted mistakes seen)' % (len(list(checks(texts))), len(MISTAKES)))
    return 0


sys.exit(main())
