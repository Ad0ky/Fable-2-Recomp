#!/usr/bin/env python3
"""banjo-nx (2026-12-30): the depth twins (render/depth_twins.inl) over many frames by the program's own code, cut out of the sources: depth_twin_frames_test.cpp.
And the same with faults planted: each has to be noticed, the first of them the one that the console's run r38_chk had.
    python tools/tests/depth_twin_frames_test.py [MESHES]    MESHES: also once with a game's own meshes (see FromFile)"""
import concurrent.futures as cf
import os
import shutil
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))
RENDER = os.path.join(ROOT, "app", "src", "renut_engine", "gpu", "render")
COMPILER = shutil.which("clang++") or "C:/devkitPro/msys2/clang64/bin/clang++.exe"


def read(name):
    return open(os.path.join(RENDER, name), encoding="utf-8").read().replace("\r", "")


def cut(text, first, behind, more=0):
    """From 'first' on, up to 'behind' (and 'more' characters of it)."""
    assert text.count(first) == 1, (first, text.count(first))
    a = text.index(first)
    return text[a : text.index(behind, a) + more]


def sections():
    twins, view, vertex = read("depth_twins.inl"), read("view_cull.inl"), read("vertex_format.cpp")
    convert = cut(vertex, "constexpr u32 SwapDword", "\n}\n", 3)
    convert += cut(vertex, "template <u32 kEndian>\nvoid SwapWordsAs", "// Port 1105 (Street12-NX").replace("} // namespace\n", "")
    convert += cut(vertex, "constexpr u32 VertexChunkBytes", "static_assert(VertexChunkBytes(0")
    convert += cut(vertex, "[[gnu::noinline]] void ConvertVertexChunks", "}  // namespace\n")
    convert += cut(vertex, "void ConvertVertices(const HostVertexElement *elements", "} // namespace renut::gpu")
    convert += cut(read("format.cpp"), "void SwapEndian(u32 endian, const void *src, void *dst, size_t bytes) {", "\n}\n", 3).replace("#if RENUT_NEON_SWAP_ON", "#if 0")
    shown = cut(view, "[[gnu::noinline]] u32 ElementsOfPosition(", "\n}\n", 3)
    shown += cut(view, "[[gnu::cold, gnu::noinline]] bool AddTwinBlock() {", "\n}\n", 3)
    shown += cut(view, "[[gnu::noinline]] void TwinsFrame() {", "\n}\n", 3)
    shown += cut(view, "[[gnu::cold, gnu::noinline]] void ReportDepthTwins(double frames, double proposed) {", "\n}\n", 3)
    # The last of the two places in Make that ask for a list: a mesh's.
    ask = view[view.rindex("  if (depth_twins::Job j; AskTwin(device_state, call, box, j)) {") :]
    return {
        "cut_format.inc": cut(read("vertex_format.h"), "enum class ElementConversion : u8 {", "};\n", 3),
        "cut_interval.inc": cut(read("geometry_quick.h"), "constexpr uint64_t Interval(", "\n", 1),
        "cut_convert.inc": convert,
        "cut_twins.inc": cut(twins, "namespace depth_twins {\n", "}  // namespace depth_twins\n", 27),
        "cut_view.inc": shown,
        "cut_ask.inc": ask[: ask.index("\n  }\n") + 5],
    }


T, V, H = "cut_twins.inc", "cut_view.inc", "depth_twin.h"
FAULTS = [
    # r38_chk's: a position's 12 bytes on 16.
    ("bytes between a vertex's attributes that nobody writes", V, "std::exchange(bytes, bytes + e.host_size)", "std::exchange(bytes, bytes + 16)"),
    ("bytes behind a vertex's attributes that nobody writes", V, "  return bytes;\n", "  return bytes + 4;\n"),
    ("the weights left out of what tells a vertex", V, "    want(program.skin.influence[i].weight);\n", ""),
    ("the bones' numbers left out", V, "    want(program.skin.influence[i].number);\n", ""),
    ("the copy's rows left out", T, "      std::memcpy(key, &row, 4);\n", ""),
    ("a list held for unwritten since it came, not since it was asked for", V, "to.proven = u32(j.since);", "to.proven = u32(g_flush_serial);"),
    ("a list for a box that is another by now", V, " && s.boxes[j.slot].version == j.version; };", "; };"),
    ("a draw of the box before", T, "!recorded_view::SameVersion(g_draw_twin, t.version) || ", ""),
    ("indices written and not looked at", T, "!PagesClean(r.vertices.at, r.vertices.bytes, since) || !PagesClean(r.indices.at, r.indices.bytes, since)",
     "!PagesClean(r.vertices.at, r.vertices.bytes, since)"),
    ("the index buffer's own pages forgotten", T, " || (t.index_pages && !stand(t.index_pages))", ""),
    ("vertices written and not looked at", T, "!PagesClean(r.vertices.at, r.vertices.bytes, since) || !PagesClean(r.indices.at, r.indices.bytes, since)",
     "!PagesClean(r.indices.at, r.indices.bytes, since)"),
    ("a piece given out while the GPU reads it", H, "if (frame - w.frame >= kFrames)", "if (frame - w.frame >= 1)"),
    ("a piece that nobody gives back", T, "    s.given.push_back(r.piece);\n", ""),
    ("the wrong bytes of the block", V, "to.first = j.piece.offset / (j.wide ? 4 : 2);", "to.first = j.piece.offset / 2;"),
    ("the two lists changed about", T, "          put(j.lists.by_order);\n          if (j.both)\n            put(j.lists.by_same);", "          put(j.both ? j.lists.by_same : j.lists.by_order);\n"
     "          if (j.both)\n            put(j.lists.by_order);"),
    ("the verify: another number of indices", T, "  if (t.was != j.count)\n    look.wrong |= depth_twin::kWrongCount;\n", ""),
    ("the verify: memory that cannot be read", T, "    look.wrong = depth_twin::kWrongMemory;\n", "    look.wrong = 0;\n"),
    ("the verify: the key's word for the draw's", T, "f.kp->depth_control, f.kp_hot.depth_control,", "f.kp_hot.depth_control, f.kp_hot.depth_control,"),
    ("the verify: the draw's word for the device's", T, "u32(reinterpret_cast<const d3d::Device *>(g_draw_device)->m_ControlPacket.DepthControl)", "f.kp_hot.depth_control"),
    ("the verify: no state asked", H, "    if (!AnyOrder(depth[k]))\n", "    if (false)\n"),
    ("the verify: the state asked of a list in the game's order", H, "  if (SameTriangles(game, made, bytes, key, true))\n    return {};\n", ""),
    ("the verify: an index of another mesh", H, "    if (!std::binary_search(names.begin(), names.end(), i))\n", "    if (i > names.back() + 1)\n"),
    ("the verify: only the first kind counted", T, "    if (look.wrong >> k & 1)\n      say |=", "    if (look.wrong == 1u << k)\n      say |="),
]


def build_and_run(folder, name, cuts, fault=None, runs=(["both"], [])):
    include = os.path.join(folder, name)
    os.makedirs(os.path.join(include, "renut_engine/gpu/render"))
    texts = dict(cuts)
    texts[H] = read(H)
    if fault:
        if texts[fault[1]].count(fault[2]) != 1:
            return "the fault's place is there %d times" % texts[fault[1]].count(fault[2])
        texts[fault[1]] = texts[fault[1]].replace(fault[2], fault[3])
    for file, text in texts.items():
        to = os.path.join(include, "renut_engine/gpu/render", file) if file == H else os.path.join(include, file)
        open(to, "w", encoding="utf-8").write(text)
    exe = os.path.join(include, "t.exe")
    p = subprocess.run([COMPILER, "-std=c++20", "-O2", "-w", "-static", "-I", include, "-I", os.path.join(ROOT, "app/src"), os.path.join(HERE, "depth_twin_frames_test.cpp"),
                        "-o", exe], capture_output=True, text=True)
    if p.returncode:
        return "does not build: " + p.stderr[:1500]
    said = []
    for run in runs:
        try:
            p = subprocess.run([exe] + run, capture_output=True, text=True, timeout=300)
        except subprocess.TimeoutExpired:
            return "noticed: no end"
        if p.returncode:
            return "noticed " + (p.stdout[:600] or "it broke")
        said.append(p.stdout.strip())
    return "ok " + "\n".join(said)


def main():
    failed = 0
    cuts = sections()
    with tempfile.TemporaryDirectory() as folder, cf.ThreadPoolExecutor(3) as pool:
        right = pool.submit(build_and_run, folder, "right", cuts)
        faults = [(f, pool.submit(build_and_run, folder, "fault%d" % i, cuts, f)) for i, f in enumerate(FAULTS)]
        said = right.result()
        print(said)
        failed += not said.startswith("ok ")
        if said.startswith("does not build"):
            pool.shutdown(cancel_futures=True)
            return True
        for f, r in faults:
            if "-v" in sys.argv:
                print(f[0], "->", r.result().replace("\n", " | ")[:300])
            if not r.result().startswith("noticed"):
                failed += 1
                print("FAILED: not noticed: %s (%s)" % (f[0], r.result()))
        for meshes in (a for a in sys.argv[1:] if a != "-v"):
            said = build_and_run(folder, "game", cuts, None, ([meshes],))
            print(said)
            failed += not said.startswith("ok ")
    print("depth_twin_frames_test: %d faults planted, %s" % (len(FAULTS), "%d FAILED" % failed if failed else "all noticed; ok"))
    return failed != 0


if __name__ == "__main__":
    sys.exit(main())
