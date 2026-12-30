#!/usr/bin/env python3
"""The depth pre-pass of port 2173 (renut_pre_pass; app/thirdparty/plume/plume_deko3d_pre_pass.inl) in random frames, on this PC: plume's
command list file compiled whole against a small GPU (pre_pass_list/gpu.h) that runs the submitted words in order and draws 64 by 32 pixels.
The same frames as they are, with the pre-pass and with its check. Every draw of a view has to have the same state (constants, streams,
shaders, targets), every picture that anything looks at, every occlusion query and every frame's end the same pixels; and every draw in front
is one of the view's with everything its vertex shader is given. Its own check may find nothing. The same test with mistakes planted in the
code has to see each of them.
  python tools/tests/pre_pass_list_test.py [SEEDS]      (60; with the mistakes about three minutes)
  python tools/tests/pre_pass_list_test.py SEEDS quick  without them"""
import concurrent.futures
import os
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
PLUME = os.path.join(os.path.dirname(os.path.dirname(HERE)), 'app', 'thirdparty', 'plume').replace('\\', '/')
CLANG = 'C:/devkitPro/msys2/clang64/bin/clang++.exe'
ENV = dict(os.environ, PATH=os.path.dirname(CLANG) + os.pathsep + os.environ['PATH'])
LISTS, PASS = 'plume_deko3d_commands.cpp', 'plume_deko3d_pre_pass.inl'

# A mistake: what it is, the file, the text there and what stands in its place.
MISTAKES = [
    ('constants pushed are not kept', LISTS, 'if (uint32_t *const kept = prePassKept(list, address, uboSize, offset, size); kept && kept != data)\n                memcpy(kept, data, size);', '(void)prePassKept;'),
    ('constants turned round are not kept', LISTS, 'words::Swap(kept, data, size / 4, nanFlush);\n', 'words::Swap(w + 7, data, size / 4, nanFlush); return words::Done(list->cmd, words::PushSwapped(w, address, uboSize, offset, data, size / 4, nanFlush));\n'),
    ('the constants in front are those of the draw before', PASS, 'k.dirty[done / 64] &= ~(1ull << done % 64);', 'k.dirty[done / 64] &= ~(3ull << done % 64);'),
    ('the constants are taken from where the view has them', PASS, 'to = copies + uint64_t(i) * kKeptBytes + in;', 'to = e.addr;'),
    ('what was in a buffer first is not looked at', PASS, 'memcpy(words + from / 4, cpu + at + from, std::min<uint64_t>(to - from, size - at - from));', ';'),
    ('a buffer pushed into for the first time stays where the draws in front had it', PASS, 'if (s.placedBy != g.changes) [[unlikely]] {', 'if (false) {'),
    ('a push goes to whichever buffer has the same place in the quick table', PASS, 'if (uint32_t(k.address != address) | uint32_t(g.owner', 'if (uint32_t(!k.address) | uint32_t(g.owner'),
    ('only the first 64 bytes of a push are taken over', PASS, '|= ~0ull >> (63 - more) << first % 64;', '|= 1ull << first % 64;'),
    ('the group stays open at other targets', LISTS, 'prePassTargets(this, f);  // port 2173', ';'),
    ('the group stays open at a clear', PASS, 'if (s.open) {\n            Deko3DCommandList::addStat(g_deko3dPrePass.closes[cause]);', 'if (cause == Deko3DPrePassStats::kClear) return;\n        if (s.open) {\n            Deko3DCommandList::addStat(g_deko3dPrePass.closes[cause]);'),
    ('the group stays open where its depth is looked at', LISTS, 'if (bound)\n                return cl->endPrePass(Deko3DPrePassStats::kUsed);', ''),
    ('the group stays open at a dispatch', LISTS, 'endPrePass(Deko3DPrePassStats::kBuffers);  // port 2173\n        flushBarriers();\n        if (Deko3DGetOptions().diagBarriers)', 'flushBarriers();\n        if (Deko3DGetOptions().diagBarriers)'),
    ('the group goes over an occlusion query', PASS, 'Deko3DPrePassEnd(list, Deko3DPrePassStats::kQuery);\n', ''),
    ('a query is forgotten at a kick', PASS, 'g.owner = nullptr;\n        s.pieceCount', 'g.owner = nullptr;\n        g.queryCount = 0;\n        s.pieceCount'),
    ('a draw joins that another sample mask is set for', PASS, ' || (s.cut && s.sampleMask != cl->sampleMaskSet)', ''),
    ('a draw joins that leaves a colour of a draw before it', PASS, 'covers &= mask;', 'covers = 0xFFFFFFFFu;'),
    ('a pixel shader that kills joins', PASS, 'facts |= v->preFacts;\n            covers', 'facts |= v->preFacts & ~Group::kKills;\n            covers'),
    ('the pipeline is not bound again behind the cut', PASS, 'cl->Deko3DCommandList::setPipeline(p);', 'cl->graphicsPipeline = p;'),
    ('the streams are not bound again behind the cut', PASS, 'left = cl->boundVtxValid; left;', 'left = 0; left;'),
    ('the index buffer is not bound again behind the cut', PASS, 'if (cl->indexAddress) {', 'if (false) {'),
    ('the viewport is not set again behind the cut', PASS, 'if (cl->viewportCount) {', 'if (false) {'),
    ('the scissor is not set again behind the cut', PASS, 'ownReplay(cl, two, 3);', '(void)two;'),
    ('the depth bias is not set again behind the cut', PASS, 'dkCmdBufSetDepthBias(cl->cmd, s.bias[0], s.bias[1], s.bias[2]);', ''),
    ('the constant buffers are not bound again behind the cut', PASS, 'cl->graphicsUbo.bound &= ~0xFFFFull;', ''),
    ('the storage buffers are not bound again behind the cut', PASS, 'cl->graphicsSsbo.bound &= ~0xFFFFull;', ''),
    ('the primitive restart is not set again behind the cut', PASS, 'if (cl->boundRestart != 1)', 'if (false)'),
    ("the clip planes are not set again behind the cut", PASS, 'if (cl->boundUserClip >= 0)', 'if (false)'),
    ('the draw in front has the bias of the one before', PASS, 'memcmp(s.asideBias, s.bias, sizeof(s.bias))', 'false'),
    ('the draw in front has the streams of the one before', PASS, 'to.addr == from.addr && to.size == from.size', 'true'),
    ('the draw in front has the viewport of the one before', PASS, ' || memcmp(&a.viewports[0], &view, sizeof(view))', ''),
    ('the draw in front has the scissor of the one before', PASS, 'if (a.scissorSet != cl->scissorSet) {', 'if (a.scissorSet == Deko3DCommandList::kScissorUnknown) {'),
    ('the draw in front has the rasterizer of the one before', PASS, 'if (a.boundGroups[group] == number)', 'if (a.boundGroups[group] && group == 0)'),
    ('the pieces are submitted without what goes in front', PASS, 'keep(dkCmdBufFinishList(s.aside->cmd));', '(void)dkCmdBufFinishList(s.aside->cmd);'),
]


def Read(name):
    return open(os.path.join(PLUME, name), encoding='utf-8', newline='').read().replace('\r\n', '\n')


def Build(tmp, name, changed=None):  # changed: {file: text}: the commands' file beside its own .inl, the headers from the tree
    folder = os.path.join(tmp, name)
    os.makedirs(folder)
    texts = {LISTS: Read(LISTS), PASS: Read(PASS)}
    texts.update(changed or {})
    for file, text in texts.items():
        open(os.path.join(folder, file), 'w', encoding='utf-8', newline='\n').write(text)
    whole = Read('plume_deko3d.cpp')
    at = whole.index('    static void givePrePassFacts(')
    open(os.path.join(folder, 'facts.inl'), 'w', encoding='utf-8', newline='\n').write(whole[at:whole.index('\n    }\n', at) + 7])
    exe, here = os.path.join(folder, 't.exe'), folder.replace('\\', '/')
    r = subprocess.run([CLANG, '-std=c++23', '-O1', '-static', '-w', '-D__SWITCH__', '-DPLUME_COMMANDS="%s/%s"' % (here, LISTS), '-DPLUME_FACTS="%s/facts.inl"' % here,
                        '-I', os.path.join(HERE, 'deko3d_words'), '-I', PLUME, '-idirafter', 'C:/devkitPro/libnx/include', os.path.join(HERE, 'pre_pass_list', 'driver.cpp'), '-o', exe],
                       capture_output=True, text=True, env=ENV)
    if r.returncode:
        sys.exit('pre_pass_list_test: %s does not compile:\n%s' % (name, r.stderr[:3000]))
    return exe


def Run(exe, first, last):
    r = subprocess.run([exe, str(first), str(last)], capture_output=True, text=True, env=ENV, timeout=900)
    return r.returncode, r.stdout.strip()


def Planted(tmp, k):
    what, file, old, new = MISTAKES[k]
    text = Read(file)
    if text.count(old) != 1:
        return what, 'its text is there %d times' % text.count(old)
    exe = Build(tmp, 'mistake%d' % k, {file: text.replace(old, new)})
    for at in range(1, 200, 20):
        code, said = Run(exe, at, at + 19)
        if code:
            return what, None
    return what, 'NOT seen'


def main():
    seeds, bad = int(sys.argv[1]) if len(sys.argv) > 1 else 60, 0
    with tempfile.TemporaryDirectory() as tmp:
        code, said = Run(Build(tmp, 'this'), 1, seeds)
        print(said)
        if code:
            sys.exit('pre_pass_list_test: WRONG')
        if 'quick' not in sys.argv:
            with concurrent.futures.ThreadPoolExecutor(3) as pool:
                for what, wrong in pool.map(lambda k: Planted(tmp, k), range(len(MISTAKES))):
                    bad += wrong is not None
                    if wrong:
                        print('a planted mistake: %s: %s' % (what, wrong))
            print('%d of %d planted mistakes seen' % (len(MISTAKES) - bad, len(MISTAKES)))
    print('pre_pass_list_test: %s' % ('WRONG' if bad else 'ok'))
    sys.exit(1 if bad else 0)


main()
