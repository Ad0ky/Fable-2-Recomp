"""Port 2181 (naughty-bear-nx, 2026-12-20): a variable of another file or of the linker (a section's bounds: __start_rex_cvars) declared
extern "C" inside an unnamed namespace. GCC 15 gives such a one a C++ name of its own, so the link fails, or, where the declaration is
weak, the variable is at nothing without a word: naughty-bear-nx's first build with devkitA64 15.2 had no settings at all.
 1. nowhere in app/src, sdk/src and sdk/include is there one, unless its name is said outright (__asm__("...")); functions keep theirs;
 2. the scan finds one when there is one (the three ways it was written);
 3. pgo_cold_copies.py writes the PGO folder's name, not its path, into the generated tree;
 4. batch 8's idea 356 gives the pch REX_BSWAP128_TWO even where it changes nothing, and batch 9's use of it has a definition of its own.
Run: python tools/tests/section_tables_test.py
"""
import glob
import os
import re
import subprocess
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
bad = 0


def check(what, good):
    global bad
    print('%s  %s' % ('ok    ' if good else 'FAILED', what))
    bad += not good


CODE = re.compile(r'//[^\n]*|/\*.*?\*/|"(?:[^"\\\n]|\\.)*"|\'(?:[^\'\\\n]|\\.)*\'', re.S)
OPEN = re.compile(r'(namespace\s*(?:\[\[[^\]]*\]\]\s*)?|extern\s+"C"\s*)?\{')
# a declaration of a variable: extern (or extern "C") type name, an array's brackets, attributes, no parameter list
VARIABLE = re.compile(r'\bextern\s+(?:"C"\s+)?(?P<rest>[^;{}()"]*?\b(?P<name>\w+)\s*(?:\[[^\]]*\]\s*)*)(?P<tail>(?:__attribute__\s*\(\(.*?\)\)\s*|__asm__\s*\(\s*"[^"]*"\s*\)\s*|alignas\s*\([^)]*\)\s*)*);', re.S)


def blank(m):
    t = m.group(0)
    if t[0] == '"' and (t == '"C"' or len(t) < 80 and re.fullmatch(r'"\w+"', t)):
        return t  # the linkage, and an __asm__'s name
    return ''.join(c if c == '\n' else ' ' for c in t)


def found(text):
    """the names of extern "C" variables declared inside an unnamed namespace without a name of their own said"""
    if 'extern' not in text or not re.search(r'namespace\s*\{', text):
        return []
    text = CODE.sub(blank, text)
    out, stack, at = [], [], 0
    events = sorted([(m.end(), 'open', m) for m in OPEN.finditer(text)] + [(m.start(), 'close', None) for m in re.finditer(r'\}', text)] +
                    [(m.start(), 'variable', m) for m in VARIABLE.finditer(text)], key=lambda e: e[0])
    for _, kind, m in events:
        if kind == 'open':
            word = (m.group(1) or '').strip()
            stack.append('unnamed' if word.startswith('namespace') else 'C' if word.startswith('extern') else 'other')
        elif kind == 'close':
            if stack:
                stack.pop()
        elif 'unnamed' in stack and ('C' in stack or re.match(r'extern\s+"C"', m.group(0))) and '__asm__' not in m.group('tail'):
            out.append(m.group('name'))
    return out


# 2. the scan itself
WEAK = 'extern const char __start_x[] __attribute__((weak, visibility("hidden")));\n'
check('a block of extern "C" in an unnamed namespace', found('namespace a {\nnamespace {\nextern "C" {\n' + WEAK + '}\n}\n}\n') == ['__start_x'])
check('one line of it', found('namespace {\nint f() { return 1; }\nextern "C" u8 groups[0x4000];\n}\n') == ['groups'])
check('a plain variable', found('namespace {\nextern "C" int count;\n}\n') == ['count'])
check('its name said: none', found('namespace {\nextern "C" {\n' + WEAK.replace('[] ', '[] __asm__("__start_x") ') + '}\n}\n') == [])
check('a named namespace: none', found('namespace a {\nextern "C" u8 groups[4];\n}\nnamespace {\nint x;\n}\n') == [])
check('behind the unnamed one: none', found('namespace {\nint x;\n}\nextern "C" u8 groups[4];\n') == [])
check('a function: none', found('namespace {\nextern "C" void f(int);\n}\n') == [])
check('in a comment: none', found('namespace {\n// extern "C" u8 groups[4];\nint x;  // extern\n}\n') == [])

# 1. the tree
files = [f for top in ('app/src', 'sdk/src', 'sdk/include') for ext in ('*.h', '*.cpp', '*.inc', '*.hpp')
         for f in glob.glob(os.path.join(ROOT, top, '**', ext), recursive=True)]
hits = []
for f in files:
    hits += ['%s: %s' % (os.path.relpath(f, ROOT).replace('\\', '/'), n) for n in found(open(f, encoding='utf-8', errors='replace').read())]
for h in hits:
    print('       ' + h)
check('none in the %d files' % len(files), len(files) > 500 and not hits)
cvar = open(os.path.join(ROOT, 'sdk/src/core/cvar.cpp'), encoding='utf-8').read()
check('the table of keys: both bounds by name', all('%s[] __asm__("%s")' % (n, n) in cvar for n in ('__start_rex_cvars', '__stop_rex_cvars')))
check('an empty table is said', 'if (records.empty())' in cvar)

# 3. the tree's text has no folder of the builder's
with tempfile.TemporaryDirectory() as t:
    hot, pgo = os.path.join(t, 'gen', 'hot'), os.path.join(t, 'a_folder_of_mine', 'pgo-x')
    os.makedirs(hot)
    os.makedirs(pgo)
    open(os.path.join(hot, 'n_82001000.h'), 'w').write('\n')
    r = subprocess.run([sys.executable, os.path.join(ROOT, 'tools', 'pgo_cold_copies.py'), '--gen', os.path.join(t, 'gen'), '--pgo', pgo], capture_output=True, text=True)
    cold = os.path.join(hot, 'banjo_hot_cold.h')
    text = open(cold, encoding='utf-8').read() if os.path.exists(cold) else ''
    check('pgo_cold_copies: "no PGO counts in pgo-x"', r.returncode == 0 and 'no PGO counts in pgo-x' in text and 'a_folder_of_mine' not in text)

# 4. (the ideas themselves: codegen_batch8_test.py, codegen_batch9_goes_on_test.py)
eight = open(os.path.join(ROOT, 'tools', 'codegen_batch8.py'), encoding='utf-8').read()
body = eight[eight.index('def i356_bswap128_load_two_permutes(t):'):]
body = body[:body.index('\n\n')]
check('idea 356 always defines the macro', '\n    if n or t.has_pch():\n        pch_add(t, _M357, _B357)\n' in body)
nine = open(os.path.join(ROOT, 'tools', 'batch9', 'rn.py'), encoding='utf-8').read()
raw = nine[nine.index('RAWV = '):]
check('idea 1161 has its own when that one is off', 0 < raw.find('#ifndef REX_BSWAP128_TWO') < raw.find('REX_BSWAP128_TWO(m)'))

print('ALL OK' if not bad else '%d FAILED' % bad)
sys.exit(1 if bad else 0)
