#!/usr/bin/env python3
"""banjo-nx (2026-12-30): view_bones.h and position_program.h's Skin, by position_program_test.cpp (which runs shaders on bones by an interpreter of
the microcode beside them), and the same with faults planted: each has to be noticed.
    python tools/tests/view_bones_test.py [FOLDER of shader containers]"""
import concurrent.futures as cf
import os
import shutil
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))
RENDER = "renut_engine/gpu/render"
B, P = "view_bones.h", "position_program.h"
FAULTS = [
    ("the last bone's sides alone", B, "sides &= past;", "sides = past;"),
    ("a box without its extent", B, "return Sum(plane * center + Abs(plane) * extent); };\n    const auto reach", "return Sum(plane * center); };\n    const auto reach"),
    ("no margin", B, "const float slack = Margin(6) * (", "const float slack = 0.0f * ("),
    ("no place behind the bones", B, "r2 * r[2] + V4{0, 0, 0, r[3]}; };\n    const auto sizes", "r2 * r[2]; };\n    const auto sizes"),
    ("a row's bytes as they lie", B, "    v = __builtin_bswap32(v);", "    v = v;"),
    ("the components in the attribute's order", B, "from[k] < 3 ? at[from[k]] : 1.0f", "at[k]"),
    ("weights that do not sum to 1", B, "return sum == 255 ? Why::Taken : Why::Weight;", "return Why::Taken;"),
    ("a bone left out", B, "if (whole == 0.0f && !f.always)", "if (whole <= 40.0f && !f.always)"),
    ("a number past the table", B, "number < float(kMostBones)", "number < 40000.0f"),
    ("an influence under another weight's predicate", P, "predicate_now_.attribute != weight.attribute || predicate_now_.component != weight.component", "false"),
    ("a predicate of any kind", P, "if (opcode == 28 && sure", "if (opcode >= 28 && sure"),
    ("a bone's row of the influence before", P, "bool Holds(const Lane &l) const { return !l.under ||", "bool Holds(const Lane &l) const { return true ||"),
    ("the attribute beside what the bones make of it", P, "    if (put && own)\n      return Refusal::Fetch;", ""),
    ("rows of different bones' memory", P, "if (p_.skin.fetch != constant_ && fetches_)", "if (false)"),
    ("rows of another stride", P, "stride_ != 16 || ", ""),
    ("copies: the vertex after", B, "v = std::floor(i * scale[c.vertex_lane])", "v = std::floor(i * scale[c.vertex_lane] + 0.5f)"),
    ("copies: all by the first one's rows", B, "row = c.base + uint32_t(step);", "row = c.base;"),
    ("copies: the last one left out", B, "    return Into(row, p_.copies.from, at);", "    return row > 220 ? Why::Taken : Into(row, p_.copies.from, at);"),
    ("copies: rows behind the constants", B, " || step + float(c.base) > 253.0f", ""),
    ("copies: no whole numbers", B, "!whole(scale[c.step_lane]) || !whole(step)", "false"),
    ("copies: the halves of a word the other way round", B, "HalfFloat(uint16_t(word));\n      p[i * 2 + 1] = HalfFloat(uint16_t(word >> 16));",
     "HalfFloat(uint16_t(word >> 16));\n      p[i * 2 + 1] = HalfFloat(uint16_t(word));"),
    ("a box's rows outside of what may be read", B, "if (first + 3 * kRowBytes > reach_bytes) [[unlikely]]", "if (false)"),
    ("copies: rows by the loop's counter", P, " || !by_a0_ || ", " || "),
    ("copies: rows apart", P, "if (k > 2 || seen != 15", "if (seen != 15"),
    ("columns in another order in one row", P, "|| std::memcmp(from, p_.skin.from, 4) != 0", ""),
]


def build_and_run(folder, name, extra, fault=None):
    include = os.path.join(folder, name)
    to = os.path.join(include, RENDER)
    os.makedirs(to)
    for f in ("position_program.h", "view_box.h", "view_bones.h"):
        text = open(os.path.join(ROOT, "app/src", RENDER, f), encoding="utf-8").read()
        if fault and f == fault[1]:
            if text.count(fault[2]) != 1:
                return "the fault's place is not there"
            text = text.replace(fault[2], fault[3])
        open(os.path.join(to, f), "w", encoding="utf-8").write(text)
    exe = os.path.join(include, "t.exe")
    compiler = shutil.which("clang++") or "C:/devkitPro/msys2/clang64/bin/clang++.exe"
    p = subprocess.run([compiler, "-std=c++20", "-O2", "-w", "-static", "-I", include, os.path.join(HERE, "position_program_test.cpp"), "-o", exe],
                       capture_output=True, text=True)
    if p.returncode:
        return "does not build: " + p.stderr[:300]
    p = subprocess.run([exe, *extra], capture_output=True, text=True, timeout=900)
    lines = p.stdout.strip().splitlines() or [""]
    return "ok " + lines[-2 if len(lines) > 1 else 0][:300] if p.returncode == 0 else "noticed " + lines[0][:200]


def main():
    failed = 0
    with tempfile.TemporaryDirectory() as folder, cf.ThreadPoolExecutor(4) as pool:
        right = pool.submit(build_and_run, folder, "right", sys.argv[1:])
        faults = [(f, pool.submit(build_and_run, folder, "fault%d" % i, ["rows"], f)) for i, f in enumerate(FAULTS)]
        said = right.result()
        print(said)
        failed += not said.startswith("ok ")
        for f, r in faults:
            if not r.result().startswith("noticed "):
                failed += 1
                print("FAILED: not noticed: %s (%s)" % (f[0], r.result()))
    print("view_bones_test: %d faults planted, %s" % (len(FAULTS), "%d FAILED" % failed if failed else "all noticed; ok"))
    return failed != 0


if __name__ == "__main__":
    sys.exit(main())
