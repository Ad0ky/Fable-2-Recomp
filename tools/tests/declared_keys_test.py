#!/usr/bin/env python3
"""banjo-nx (2026-12-30): a key that one file defines and another declares has to be declared in the namespace it is defined in. Otherwise each file
compiles and only the program's link fails (gpu9: renut_deko3d_uam_dfdy_exact). Reads the sources; braces in strings and comments do not count.
    python tools/tests/declared_keys_test.py"""
import glob
import os
import re
import sys

SRC = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "app", "src")
TOKEN = re.compile(
    r"//[^\n]*|/\*.*?\*/|R\"(\w*)\(.*?\)\1\"|\"(?:\\.|[^\"\\\n])*\"|'(?:\\.|[^'\\\n])+'|\bnamespace\s+([\w:]*)\s*\{|[{}]"
    r"|REXCVAR_DEFINE_\w+\(\s*(\w+)|REXCVAR_DECLARE\(\s*[\w:]+\s*,\s*(\w+)", re.S)


def keys(text):
    """(defined, declared): each (key, namespace, line)."""
    inside, defined, declared = [], [], []
    for m in TOKEN.finditer(text):
        t = m.group(0)
        where = "::".join(x for x in inside if x)
        if t.startswith("namespace"):
            inside.append(m.group(2) or "(anonymous)")
        elif t == "{":
            inside.append("")
        elif t == "}":
            if inside:
                inside.pop()
        elif m.group(3):
            defined.append((m.group(3), where, text.count("\n", 0, m.start()) + 1))
        elif m.group(4):
            declared.append((m.group(4), where, text.count("\n", 0, m.start()) + 1))
    return defined, declared


def wrong(files):
    where, asked = {}, []
    for name, text in files:
        defined, declared = keys(text)
        for key, space, _ in defined:
            where.setdefault(key, set()).add(space)
        asked += [(name, line, key, space) for key, space, line in declared]
    return len(where), len(asked), [a for a in asked if a[2] in where and a[3] not in where[a[2]]]


def main():
    planted = [("a.cpp", 'namespace a::b {\nvoid F() { G("}"); }  // }\nREXCVAR_DEFINE_BOOL(key, true, "", "");\n}'),
               ("b.cpp", "REXCVAR_DECLARE(bool, key);\n"), ("c.cpp", "namespace a::b {\nREXCVAR_DECLARE(bool, key);\n}\n")]
    if [a[0] for a in wrong(planted)[2]] != ["b.cpp"]:
        print("WRONG: the planted case:", wrong(planted))
        return 1
    files = [f for e in ("cpp", "h") for f in glob.glob(os.path.join(SRC, "**", "*." + e), recursive=True)]
    defined, declared, bad = wrong([(os.path.relpath(f, SRC), open(f, encoding="utf-8", errors="replace").read()) for f in files])
    for name, line, key, space in bad:
        print("WRONG: %s:%d declares %s in '%s', and it is defined in another namespace" % (name, line, key, space))
    print("declared_keys_test: %d keys defined, %d declared elsewhere, %d wrong" % (defined, declared, len(bad)))
    return bool(bad or not declared)


if __name__ == "__main__":
    sys.exit(main())
