#!/usr/bin/env python3
"""Port 2630 (fnxf_xiii-2, recomp-nx, there from mf2_nx, 2026-12-30): the game's functions registered from a table.

The generator writes one call a function into <project>_register.cpp, `registrar->SetFunction(0x82210000, sub_82210000);`: 36 bytes of code
each on the Switch, run once at the start and in memory for good (Beautiful Katamari: 37,965 functions, 1.37 MB of the program). As a table an
entry is 8 bytes: the guest address, and how far the function lies from that word. The linker works the distance out, so nothing is left to
relocate at the start, as a table of pointers would have.

This step turns the run of calls into a list, REX_REGISTER(0x82210000, sub_82210000), and the file reads it in one of two ways. With
REX_REGISTER_TABLE (app/CMakeLists.txt, RENUT_REGISTER_TABLE: the Switch build) as the table and a loop over it; without it, as the same calls
as before (the PC, a module's own build, LLVM BOLT, which does not follow distances kept in data). Both name the same functions, a hook's where the app
has one: a name goes through the preprocessor before it is made a string, as in a call. A name with no C linkage fails the link by its name.

Only a run of plain calls is touched, all in one function and with nothing between them; any other file stays as it is, and the step says so.
A shard file (register_shard_span_bytes) is one such run. A second run changes nothing; --restore gives the generator's text back, byte for byte.
RENUT_REGISTER_TABLE=0 in the environment (tools/post_codegen.py): the text goes back to the calls.

  python tools/register_table.py --gen app/generated [--restore]
"""
import argparse
import glob
import os
import re
import sys

HEAD = r'void (?P<name>\w+)\(rex::runtime::IModuleRegistrar\* registrar\) \{(?P<nl>\r?\n)(?P<gap>(?:\r?\n)*)'
CALL = r'  registrar->SetFunction\(0x[0-9A-Fa-f]{1,8}, [A-Za-z_]\w*\);\r?\n'
RUN = re.compile(r'(?m)^' + HEAD + r'(?P<calls>(?:' + CALL + r')+)(?P<tail>(?:\r?\n)*)\}')
ONE = re.compile(r'(?m)^  registrar->SetFunction\((0x[0-9A-Fa-f]{1,8}), ([A-Za-z_]\w*)\);(\r?)$')
ENTRY = re.compile(r'(?m)^REX_REGISTER\((0x[0-9A-Fa-f]{1,8}), ([A-Za-z_]\w*)\)(\r?)$')
FEWEST = 64  # (a module of a few functions gains nothing)

BEGIN = '// tools/register_table.py (port 2630): the calls below as a list\n'
BEFORE = BEGIN + '''#if defined(REX_REGISTER_TABLE)
#define REX_REGISTER(address, function) REX_REGISTER_WORDS(address, function)
#define REX_REGISTER_WORDS(address, function) ".long " #address "\\n.long " #function " - .\\n"
asm(".pushsection .rodata.rex_register_table,\\"a\\"\\n.balign 4\\nrex_register_table:\\n"
#else
#define REX_REGISTER(address, function) registrar->SetFunction(address, function);
static void RexRegisterList(rex::runtime::IModuleRegistrar* registrar) {
#endif
'''
AFTER = '''#if defined(REX_REGISTER_TABLE)
    "rex_register_table_end:\\n.popsection\\n");
// (Names of this file's assembly: local to it, so hidden here, or the compiler would ask the global offset table for them.)
struct RexRegisterEntry {
  uint32_t address;
  int32_t distance;  // from this word to the function
};
static_assert(sizeof(RexRegisterEntry) == 8);
extern "C" __attribute__((visibility("hidden"))) const RexRegisterEntry rex_register_table[];
extern "C" __attribute__((visibility("hidden"))) const RexRegisterEntry rex_register_table_end[];
static void RexRegisterList(rex::runtime::IModuleRegistrar* registrar) {
  for (const RexRegisterEntry* e = rex_register_table; e != rex_register_table_end; ++e)
    registrar->SetFunction(e->address, reinterpret_cast<::PPCFunc*>(reinterpret_cast<uintptr_t>(&e->distance) + intptr_t(e->distance)));
}
#else
}
#endif
#undef REX_REGISTER
#undef REX_REGISTER_WORDS

'''
FUNCTION = 'void %s(rex::runtime::IModuleRegistrar* registrar) {%s%s  RexRegisterList(registrar);  // port 2630%s%s}'
MADE = re.compile(r'void (?P<name>\w+)\(rex::runtime::IModuleRegistrar\* registrar\) \{(?P<nl>\r?\n)(?P<gap>(?:\r?\n)*)'
                  r'  RexRegisterList\(registrar\);  // port 2630\r?\n(?P<tail>(?:\r?\n)*)\}')


def restore(text):
    """The generator's text back; a file this step never made comes back as it is, one it does not know as its own raises."""
    nl = '\r\n' if '\r\n' in text else '\n'
    begin, after = BEGIN.replace('\n', nl), AFTER.replace('\n', nl)
    if begin not in text:
        return text
    at = text.index(begin)
    made = MADE.search(text, at)
    list_at = text.index('#endif' + nl, at) + len('#endif' + nl)
    end = text.find('#if defined(REX_REGISTER_TABLE)' + nl, list_at)
    if not made or end < 0 or not text.startswith(after, end) or made.start() < end + len(after):
        raise ValueError('a list of this step that it cannot read back')
    entries = text[list_at:end]
    if ENTRY.sub('', entries).strip('\r\n'):
        raise ValueError('a line in the list that is no entry')
    calls = ENTRY.sub(r'  registrar->SetFunction(\1, \2);\3', entries)
    head = 'void %s(rex::runtime::IModuleRegistrar* registrar) {%s%s' % (made['name'], made['nl'], made['gap'])
    front = text[end + len(after):made.start()]  # a module's export
    return text[:at] + front + head + calls + made['tail'] + '}' + text[made.end():]


def convert(text):
    """(text, entries, why): the calls as a list. entries 0: the text as it came, and why."""
    runs = list(RUN.finditer(text))
    calls = text.count('->SetFunction(')
    if not calls:
        return text, 0, 'no calls'
    if len(runs) != 1 or len(ONE.findall(runs[0]['calls'])) != calls:
        return text, 0, 'not one run of plain calls'
    if calls < FEWEST:
        return text, 0, 'only %d calls' % calls
    m = runs[0]
    # `extern "C" void ReXModule_Register(...)`, a module's own: the C linkage and the export stand in front, on the line before.
    front = m.start()
    lines_before = text[:front].splitlines(keepends=True)
    while lines_before and lines_before[-1].strip().startswith('extern "C"') and not lines_before[-1].rstrip().endswith((';', '}')):
        front -= len(lines_before.pop())
    nl = m['nl']
    listed = ONE.sub(r'REX_REGISTER(\1, \2)\3', m['calls'])
    made = (text[:front] + BEFORE.replace('\n', nl) + listed + AFTER.replace('\n', nl) + text[front:m.start()] +
            FUNCTION % (m['name'], nl, m['gap'], nl, m['tail']) + text[m.end():])
    return made, calls, ''


def register_files(gen):
    return sorted(p for p in glob.glob(os.path.join(gen, '*_register*.cpp')) if re.search(r'_register(?:\.[0-9A-F]{8})?\.cpp$', p))


def main():
    ap = argparse.ArgumentParser(description=__doc__.split('\n')[0])
    ap.add_argument('--gen', required=True)
    ap.add_argument('--restore', action='store_true')
    args = ap.parse_args()
    paths = register_files(args.gen)
    if not paths:
        print('register_table: no registration file in %s' % args.gen)
    for path in paths:
        with open(path, encoding='utf-8', newline='') as f:
            old = f.read()
        name = os.path.basename(path)
        try:
            plain = restore(old)
        except ValueError as e:
            sys.exit('register_table: %s: %s (generate the code again)' % (name, e))
        new, entries, why = (plain, 0, 'the calls') if args.restore else convert(plain)
        if entries and restore(new) != plain:  # never written unless the way back is proven on this very text
            new, entries, why = plain, 0, 'the way back does not give the text'
        if new != old:
            with open(path, 'w', encoding='utf-8', newline='') as f:
                f.write(new)
        print('register_table: %s: %s' % (name, '%d functions as a list' % entries if entries else 'left as calls (%s)' % why))


if __name__ == '__main__':
    main()
