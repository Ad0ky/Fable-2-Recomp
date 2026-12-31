#!/usr/bin/env python3
"""banjo-nx (2026-12-30): depth_twin.h by depth_twin_test.cpp, and the same with faults planted: each has to be noticed.
    python tools/tests/depth_twin_test.py"""
import concurrent.futures as cf
import os
import shutil
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))
HEADER = "renut_engine/gpu/render/depth_twin.h"
FAULTS = [
    ("a vertex taken for another whose last word differs", "std::memcmp(key(table[slot]), at, bytes) != 0", "std::memcmp(key(table[slot]), at, bytes - 4) != 0"),
    ("a vertex taken for whatever lies in its place", "while (table[slot] != ~0u && std::memcmp(key(table[slot]), at, bytes) != 0)", "while (false)"),
    ("one vertex kept twice", "table[slot] = index;\n    index = table[slot];", "table[slot] = index;\n    index = slot & 1 ? index : table[slot];"),
    ("batches of 33 vertices", "vertices + more > kBatchVertices)\n      vertices = triangles = 0;", "vertices + more > kBatchVertices + 1)\n      vertices = triangles = 0;"),
    ("batches without an end", "triangles == kBatchTriangles || vertices", "vertices"),
    ("a line's vertex counted twice", "more += !has(v[k]) && (k == 0 || v[k] != v[0]) && (k < 2 || v[k] != v[1]);", "more += !has(v[k]);"),
    ("a triangle made twice", "done[t] = 1;", "done[t] = made % 97 != 5;"),
    ("a triangle's corners turned", "of[size_t(t) * 3 + c];", "of[size_t(t) * 3 + (c + (made % 50 == 7)) % 3];"),
    ("two corners changed about", "of[size_t(t) * 3 + c];", "of[size_t(t) * 3 + (made % 50 == 7 && c ? 3 - c : c)];"),
    ("the new number instead of the vertex", "out.push_back(names[v]);", "out.push_back(v);"),
    ("a line kept", "if (a == b || b == c || c == a)", "if (a == b || b == c)"),
    ("a triangle taken for a line", "if (a == b || b == c || c == a)", "if (a == b || b == c || c == a || c == a + 1)"),
    ("the order where nobody asked for it", "  if (!order)\n    return;\n", ""),
    ("the worse order kept", "    to.by_order = to.by_same, to.order = to.same;", "    ;"),
    ("a stencil", "return (depth_control & 7) == 6 &&", "return (depth_control & 6) == 6 &&"),
    ("a test for equal", "(test == 1 ||", "(test == 1 || test == 2 ||"),
    ("the verify: fewer triangles", "  if (was.size() != made.size())\n    return false;\n", "  if (was.size() < made.size())\n    return false;\n  was.resize(made.size());\n"),
    ("the verify: corners in any order", "to[t] = {of[t * 3], of[t * 3 + 1], of[t * 3 + 2]};", "to[t] = {of[t * 3], of[t * 3 + 1], of[t * 3 + 2]}, std::sort(to[t].begin(), to[t].end());"),
    ("a piece given out while the GPU reads it", "if (frame - w.frame >= kFrames)", "if (frame - w.frame >= 2)"),
    ("a piece too short", "const Piece piece{b, it->first, bytes};\n          const uint32_t more = it->second - bytes;", "const Piece piece{b, it->first, bytes};\n          const uint32_t more = it->second - bytes / 2;"),
    ("pieces that do not grow together", "if (next != free.end() && offset + bytes == next->first)", "if (false)"),
    ("the order as it was", "bool found = count > 0 && count < kBatchTriangles && best_near(in, vertices, kBatchVertices - vertices, t);", "bool found = false;"),
]


def build_and_run(folder, name, fault=None):
    include = os.path.join(folder, name)
    os.makedirs(os.path.join(include, os.path.dirname(HEADER)))
    text = open(os.path.join(ROOT, "app/src", HEADER), encoding="utf-8").read()
    if fault:
        if text.count(fault[1]) != 1:
            return "the fault's place is there %d times" % text.count(fault[1])
        text = text.replace(fault[1], fault[2])
    open(os.path.join(include, HEADER), "w", encoding="utf-8").write(text)
    exe = os.path.join(include, "t.exe")
    compiler = shutil.which("clang++") or "C:/devkitPro/msys2/clang64/bin/clang++.exe"
    p = subprocess.run([compiler, "-std=c++20", "-O2", "-w", "-static", "-I", include, os.path.join(HERE, "depth_twin_test.cpp"), "-o", exe], capture_output=True, text=True)
    if p.returncode:
        return "does not build: " + p.stderr[:300]
    try:
        p = subprocess.run([exe], capture_output=True, text=True, timeout=100)
    except subprocess.TimeoutExpired:
        return "noticed: no end"
    lines = p.stdout.strip().splitlines() or [""]
    return "ok " + lines[0] if p.returncode == 0 else "noticed " + lines[0][:200]


def main():
    failed = 0
    with tempfile.TemporaryDirectory() as folder, cf.ThreadPoolExecutor(4) as pool:
        right = pool.submit(build_and_run, folder, "right")
        faults = [(f, pool.submit(build_and_run, folder, "fault%d" % i, f)) for i, f in enumerate(FAULTS)]
        said = right.result()
        print(said)
        failed += not said.startswith("ok ")
        for f, r in faults:
            if not r.result().startswith("noticed"):
                failed += 1
                print("FAILED: not noticed: %s (%s)" % (f[0], r.result()))
    print("depth_twin_test: %d faults planted, %s" % (len(FAULTS), "%d FAILED" % failed if failed else "all noticed; ok"))
    return failed != 0


if __name__ == "__main__":
    sys.exit(main())
