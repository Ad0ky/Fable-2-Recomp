#!/usr/bin/env python3
"""banjo-nx (2026-12-30): index_ranges.h (banjo_gpu7_index_ranges, A/B 4454) by index_ranges_test.cpp, and the same with faults planted: each has to be noticed.
    python tools/tests/index_ranges_test.py"""
import concurrent.futures as cf
import os
import shutil
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))
HEADER = "renut_engine/gpu/render/index_ranges.h"
OTHERS = ["renut_engine/gpu/render/%s" % h for h in ("recorded_view_rule.h", "view_bones.h", "view_box.h", "position_program.h")]
FAULTS = [
    ("a range that leaves its last triangle out", "      ++in;\n      for (const auto &v : p)", "      ++in;\n      if (in < size) for (const auto &v : p)"),
    ("a box of a triangle's first two corners", "      for (const auto &v : p)\n        for (uint32_t k = 0; k < 3; ++k)\n          least[k]", "      for (const auto &v : {p[0], p[1]})\n        for (uint32_t k = 0; k < 3; ++k)\n          least[k]"),
    ("copies with one box", "if (in && (in == size || row[0] != of_row))", "if (in && in == size)"),
    ("a triangle between two copies taken", "if (row[0] != row[1] || row[1] != row[2])", "if (row[0] != row[1])"),
    ("more ranges than there may be", "fits = to.size() < kMost;", "fits = to.size() < kMost + 1;"),
    ("ranges of any size", "size *= 2)", "size *= 9)"),
    ("the list's end forgotten", "to.push_back({{}, 0, {}, count});", "to.push_back({{}, 0, {}, first});"),
    ("the planes' x and y taken for one another", "p.of[1] = w - x, p.of[2] = w + y", "p.of[2] = w - x, p.of[1] = w + y"),
    ("the near plane of a program without a z", "p.sides = counts & (has_z ? 127u : 31u);", "p.sides = counts;"),
    ("the clipping's switch not asked", "p.sides = counts & (has_z ? 127u : 31u);", "p.sides = has_z ? 127u : 31u;"),
    ("a copy's rows turned", "r0 * r[0] + r1 * r[1] + r2 * r[2] + V4{0, 0, 0, r[3]}; };\n  const auto sizes", "r0 * r[0] + r1 * r[2] + r2 * r[1] + V4{0, 0, 0, r[3]}; };\n  const auto sizes"),
    ("a copy without the program's own number", "p.plus = program.plus;", ""),
    ("a box as large as its middle", "Sum(plane * center + Abs(plane) * extent)", "Sum(plane * center)"),
    ("half a box", "Sum(plane * center + Abs(plane) * extent)", "Sum(plane * center + Abs(plane) * extent * 0.5f)"),
    ("no margin at all, and the comparison the other way", "return std::fabs(slack) < INFINITY ? -slack : -INFINITY;", "return std::fabs(slack) < INFINITY ? slack * 1e4f : -INFINITY;"),
    ("z's number left out", "past |= uint32_t(most(p.of[5]) + p.plus < r) << 5", "past |= uint32_t(most(p.of[5]) < r) << 5"),
    ("the far plane with z's number the wrong way round", "most(p.of[6]) - p.plus < r", "most(p.of[6]) + p.plus < r"),
    ("sides that the mesh crosses not asked", "Sum(p.of[i] * center - Abs(p.of[i]) * extent) + (i == 5", "Sum(p.of[i] * center) + (i == 5"),
    ("a range that is not seen kept as if it were", "    if (past(i)) {\n", "    if (past(i) && i % 7) {\n"),
    ("a range that is seen taken for one that is not", "    if (past(i)) {\n", "    if (past(i) || i % 31 == 30) {\n"),
    ("a gap from the wrong place", "      if (!open)\n        since = first_of(i);", "      since = first_of(i);"),
    ("a gap one range too long", "gap[gaps++] = {since, at};", "gap[gaps++] = {since, first_of(i + 1)};"),
    ("small gaps too", "at - since >= kLeastGap", "at != since"),
    ("the largest gap given up instead of the smallest", "gap[k].to - gap[k].from < gap[least].to - gap[least].from", "gap[k].to - gap[k].from > gap[least].to - gap[least].from"),
    ("the gap behind the smallest given up with it", "std::move(gap + least + 1, gap + gaps, gap + least);", "std::move(gap + least, gap + gaps - 1, gap + least);"),
    ("the end not cut off", "    last = first_of(i + 1);", "    last = end;"),
    ("nothing seen: nothing drawn", "    last = first_of(least + 1);\n  }", "    last = begin;\n  }"),
    ("the verify: a triangle by two of its corners", "for (uint32_t c = 0; c < 3 && past; ++c) {\n      float p[3];\n      uint32_t row = 0;", "for (uint32_t c = 0; c < 1 && past; ++c) {\n      float p[3];\n      uint32_t row = 0;"),
    ("the verify: each corner past a side of its own", "      past &= uint32_t(w + x < 0)", "      past = uint32_t(w + x < 0)"),
    ("the table: a serial that stays when the ranges go", "words_[slot].store(((word >> 32) + 1) << 32, std::memory_order_release);", "words_[slot].store((word >> 32) << 32, std::memory_order_release);"),
    ("the table: places that overlap", "      used_ += size;", "      used_ += size / 2;"),
    ("the table: given back as another size", "free_[KindOf(n)].push_back", "free_[KindOf(n) < 5 ? KindOf(n) + 1 : 5].push_back"),
    ("the table: whose list it is", "uint32_t(twin) << 7", "0u << 7"),
    ("the table: no end of room", "used_ + size <= kRanges", "used_ + size <= kRanges * 8 / 7"),
    ("the word: what is drawn whole taken for one in parts", "constexpr uint32_t PlaceOf(uint32_t view) { return view - kInParts; }", "constexpr uint32_t PlaceOf(uint32_t view) { return view - kInParts + 1; }"),
]


def build_and_run(folder, name, fault=None):
    include = os.path.join(folder, name)
    os.makedirs(os.path.join(include, os.path.dirname(HEADER)))
    texts = {h: open(os.path.join(ROOT, "app/src", h), encoding="utf-8").read() for h in [HEADER] + OTHERS}
    if fault:
        places = [h for h in (HEADER, OTHERS[0]) if fault[1] in texts[h]]
        if len(places) != 1 or texts[places[0]].count(fault[1]) != 1:
            return "the fault's place is there %d times" % sum(texts[h].count(fault[1]) for h in (HEADER, OTHERS[0]))
        texts[places[0]] = texts[places[0]].replace(fault[1], fault[2])
    for h, text in texts.items():
        open(os.path.join(include, h), "w", encoding="utf-8").write(text)
    exe = os.path.join(include, "t.exe")
    compiler = shutil.which("clang++") or "C:/devkitPro/msys2/clang64/bin/clang++.exe"
    p = subprocess.run([compiler, "-std=c++20", "-O2", "-w", "-static", "-I", include, os.path.join(HERE, "index_ranges_test.cpp"), "-o", exe], capture_output=True, text=True)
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
    with tempfile.TemporaryDirectory() as folder, cf.ThreadPoolExecutor(2) as pool:
        right = pool.submit(build_and_run, folder, "right")
        faults = [(f, pool.submit(build_and_run, folder, "fault%d" % i, f)) for i, f in enumerate(FAULTS)]
        said = right.result()
        print(said)
        failed += not said.startswith("ok ")
        for f, r in faults:
            if not r.result().startswith("noticed"):
                failed += 1
                print("FAILED: not noticed: %s (%s)" % (f[0], r.result()))
    print("index_ranges_test: %d faults planted, %s" % (len(FAULTS), "%d FAILED" % failed if failed else "all noticed; ok"))
    return failed != 0


if __name__ == "__main__":
    sys.exit(main())
