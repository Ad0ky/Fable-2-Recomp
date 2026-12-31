#!/usr/bin/env python3
"""Port 2630: the registration file as a list (tools/register_table.py) registers what the calls did.

The text: the generator's three forms (the title's file, a module's with its export in front, a shard) there and back byte for byte, with both line
ends, a second run without a change, and files the step has to leave alone. The program, on this PC: both readings of one made-up file (the table's by the PC's own
section) give the same functions at the same addresses in the same order, the function behind a macro's name among them. The Switch's: devkitA64
compiles and links the table, and every word of it, read out of the program, leads to the function's symbol. Planted mistakes have to be seen."""
import importlib
import os
import re
import shutil
import struct
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))
sys.path.insert(0, os.path.join(ROOT, 'tools'))
rt = importlib.import_module('register_table')
N = 97
bad = 0


def check(ok, what):
    global bad
    bad += not ok
    print(('ok      ' if ok else 'FAILED  ') + what)


ADDRESS = [0x82210000 + 40 * i + 4 * (i % 5) for i in range(N)]
NAME = ['sub_%08X' % a for a in ADDRESS]
NAME[5], NAME[6] = '__imp__KeTlsAlloc', '__savegprlr_14'
CALLS = ''.join('  registrar->SetFunction(0x%08X, %s);\n' % x for x in zip(ADDRESS, NAME))
HEAD = '//====\n// ReXGlue Generated\n//====\n\n#include "renut_init.h"\n#include <rex/system/function_dispatcher.h>\n\n\n\n\n'
TITLE = HEAD + 'void renut_RegisterFunctions(rex::runtime::IModuleRegistrar* registrar) {\n\n' + CALLS + '\n\n}\n\n\n'
MODULE = (HEAD + '#ifdef _WIN32\n#define REX_MODULE_EXPORT __declspec(dllexport)\n#else\n#define REX_MODULE_EXPORT __attribute__((visibility("default")))\n#endif\n\n'
          'extern "C" REX_MODULE_EXPORT\nvoid ReXModule_Register(rex::runtime::IModuleRegistrar* registrar) {\n\n' + CALLS + '\n\n}\n\n'
          'extern "C" REX_MODULE_EXPORT\nconst rex::PPCImageInfo* ReXModule_GetImageInfo() {\n  return &PPCImageConfig;\n}\n')
SHARD = HEAD + 'DECLARE_REX_FUNC(sub_82210000);\n\nvoid renut_RegisterFunctions_82210000(rex::runtime::IModuleRegistrar* registrar) {\n' + CALLS + '}\n'

for what, text in (('the title', TITLE), ('a module', MODULE), ('a shard', SHARD)):
    for ends, t in (('LF', text), ('CRLF', text.replace('\n', '\r\n'))):
        made, n, why = rt.convert(t)
        check(n == N and made != t and rt.restore(made) == t and '->SetFunction(0x' not in made and (ends == 'LF') == ('\r' not in made) and
              len(re.findall(r'(?<!\r)\n', made)) == (made.count('\n') if ends == 'LF' else 0), '%s, %s: there and back' % (what, ends))
        check(rt.convert(rt.restore(made))[0] == made, '%s, %s: the same a second time' % (what, ends))
made, _, _ = rt.convert(MODULE)
check(made.index('#undef REX_REGISTER\n') < made.index('extern "C" REX_MODULE_EXPORT\nvoid ReXModule_Register(') and
      made.index('static void RexRegisterList') > made.index('#define REX_MODULE_EXPORT __attribute__'), "a module's export stays in front of its function")

line = CALLS.split('\n')[3] + '\n'
for what, t in (('a line that is no call', TITLE.replace(line, line + '  Other();\n')), ('a call with an expression', TITLE.replace(line, line.replace(');', ' + 1);'))),
                ('a call under a condition', TITLE.replace(line, '  if (a) registrar->SetFunction(0x1, sub_1);\n' + line)), ('a second function of calls', TITLE + SHARD[len(HEAD):]),
                ('few calls', HEAD + 'void renut_RegisterFunctions(rex::runtime::IModuleRegistrar* registrar) {\n' + line * 10 + '}\n'), ('none', HEAD)):
    out, n, why = rt.convert(t)
    check(out == t and n == 0 and why, 'left alone: %s (%s)' % (what, why))
for what, t in (('an entry changed by hand', rt.convert(TITLE)[0].replace('REX_REGISTER(0x82210000, ', 'REX_REGISTER(0x82210000 + 4, ')),
                ('the loop taken out', rt.convert(TITLE)[0].replace('  RexRegisterList(registrar);  // port 2630\n', ''))):
    try:
        rt.restore(t)
        check(False, 'not taken back: ' + what)
    except ValueError as e:
        check(True, 'not taken back: %s (%s)' % (what, e))

INIT = ('#pragma once\n#include <cstdint>\n#include <cstdio>\nstruct PPCContext;\nusing PPCFunc = void(PPCContext&, uint8_t*);\n'
        '#define DECLARE_REX_FUNC(x) extern "C" void x(PPCContext& ctx, uint8_t* base)\n' + ''.join('DECLARE_REX_FUNC(%s);\n' % n for n in NAME) +
        'DECLARE_REX_FUNC(TheHook);\n#define %s TheHook\n' % NAME[9])  # a hook the build's own way: the call names it, so must the table
DISPATCH = ('#pragma once\nnamespace rex::runtime {\nclass IModuleRegistrar {\n public:\n  virtual bool SetFunction(uint32_t guest_address, ::PPCFunc* func) = 0;\n'
            ' protected:\n  ~IModuleRegistrar() = default;\n};\n}\n')
BODY = '#include "renut_init.h"\n' + ''.join('extern "C" void %s(PPCContext&, uint8_t* b) { b[%d] = 1; }\n' % (n if n != NAME[9] else 'TheHook', i) for i, n in enumerate(NAME))
MAIN = '''#include "renut_init.h"
#include <rex/system/function_dispatcher.h>
void renut_RegisterFunctions(rex::runtime::IModuleRegistrar* registrar);
struct R final : rex::runtime::IModuleRegistrar {
  bool SetFunction(uint32_t a, PPCFunc* f) override {
    uint8_t b[%d] = {};
    f(*reinterpret_cast<PPCContext*>(b), b);
    int at = -1;
    for (int i = 0; i < %d; ++i) if (b[i]) at = i;
    std::printf("%%08X=%%d ", a, at);
    return true;
  }
};
int main() { R r; renut_RegisterFunctions(&r); }
''' % (N, N)
WANT = ''.join('%08X=%d ' % (a, i) for i, a in enumerate(ADDRESS))


def write(folder, name, text):
    path = os.path.join(folder, name)
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, 'w', newline='\n') as f:
        f.write(text)
    return path


def files(tmp, register):
    write(tmp, 'renut_init.h', INIT)
    write(tmp, 'rex/system/function_dispatcher.h', DISPATCH)
    return [write(tmp, 'renut_register.cpp', register), write(tmp, 'body.cpp', BODY)]


LIST = rt.convert(TITLE)[0]
clang = shutil.which('clang++')
if clang:
    # The PC's own section words in the place of ELF's two, no hidden names, and the rest of the text as it is.
    coff = LIST.replace('.pushsection .rodata.rex_register_table,\\"a\\"', '.section .rdata,\\"dr\\"').replace('.popsection', '.text').replace(
        '__attribute__((visibility("hidden"))) ', '') if sys.platform == 'win32' else LIST
    with tempfile.TemporaryDirectory() as tmp:
        def run(text, *flags):
            made = subprocess.run([clang, '-std=c++20', '-O0', '-static', '-I', tmp, *files(tmp, text), write(tmp, 'main.cpp', MAIN), *flags, '-o', tmp + '/t.exe'],
                                  capture_output=True, text=True)
            return subprocess.run([tmp + '/t.exe'], capture_output=True, text=True).stdout if made.returncode == 0 else made.stderr[-600:]
        check(run(TITLE) == WANT, "the PC: the generator's calls")
        check(run(LIST) == WANT, 'the PC: the list as calls')
        got = run(coff, '-DREX_REGISTER_TABLE=1')
        check(got == WANT, 'the PC: the list as a table' + ('' if got == WANT else ': ' + got[:400]))
        for what, a, b in (('the distance from the entry, not from its word', 'reinterpret_cast<uintptr_t>(&e->distance)', 'reinterpret_cast<uintptr_t>(e)'),
                           ('one entry left out', 'e = rex_register_table;', 'e = rex_register_table + 1;')):
            assert a in coff
            check(run(coff.replace(a, b), '-DREX_REGISTER_TABLE=1') != WANT, 'planted, seen: ' + what)
else:
    print('note: no clang++ here, the program was not run')

BIN = os.path.join(os.environ.get('DEVKITPRO_WIN', 'C:/devkitPro'), 'devkitA64', 'bin', 'aarch64-none-elf-')
if os.path.isfile(BIN + 'g++.exe') or shutil.which(BIN + 'g++'):
    def linked(tmp, text, own=None):
        """'own': the program under -flto, and the registration file with this option of its own. The table of the linked program: [(address, the symbol its distance leads to)], or what went wrong."""
        out = os.path.join(tmp, 't.elf')
        sources, flags = files(tmp, text), ['-std=gnu++23', '-fPIE', '-ffunction-sections', '-DREX_REGISTER_TABLE=1', '-I', tmp]
        if own:
            for i, more in enumerate((['-O0', own], ['-O2', '-flto', '-fno-fat-lto-objects'])):
                subprocess.run([BIN + 'g++', *flags, *more, '-c', sources[i], '-o', sources[i] + '.o'], check=True)
            sources, flags = [x + '.o' for x in sources], ['-O2', '-flto']
        r = subprocess.run([BIN + 'g++', *flags, '-nostdlib', '-Wl,-e,_Z23renut_RegisterFunctionsPN3rex7runtime16IModuleRegistrarE',
                            '-Wl,--gc-sections', *sources, '-o', out], capture_output=True, text=True)
        if r.returncode:
            return r.stderr[-500:]
        symbols = {}
        table = {}
        for a, kind, name in re.findall(r'^([0-9a-f]+) (\w) (\S+)\r?$', subprocess.run([BIN + 'nm', out], capture_output=True, text=True).stdout, re.M):
            symbols.setdefault(int(a, 16), []).append(name)
            table[name] = int(a, 16)
        begin, end = table['rex_register_table'], table['rex_register_table_end']
        dump = subprocess.run([BIN + 'objdump', '-s', '--start-address=%d' % begin, '--stop-address=%d' % end, out], capture_output=True, text=True).stdout
        raw = b''.join(bytes.fromhex(m.replace(' ', '')) for m in re.findall(r'^ [0-9a-f]+ ((?:[0-9a-f]{2,8} ){1,4})', dump, re.M))
        if len(raw) != end - begin or len(raw) % 8:
            return 'a table of %d bytes, %d read' % (end - begin, len(raw))
        return [(struct.unpack_from('<I', raw, i)[0], symbols.get(begin + i + 4 + struct.unpack_from('<i', raw, i + 4)[0], ['?'])) for i in range(0, len(raw), 8)]

    def right(got):
        return isinstance(got, list) and len(got) == N and all(a == b and (n if i != 9 else 'TheHook') in names for i, ((a, names), b, n) in enumerate(zip(got, ADDRESS, NAME)))
    with tempfile.TemporaryDirectory() as tmp:
        got = linked(tmp, LIST)
        check(right(got), 'the Switch: every word of the linked table leads to its function' + ('' if right(got) else ': %s' % str(got)[:400]))
        check(right(linked(tmp, LIST, '-fno-lto')), 'the Switch: the same with every other file under -flto')
        check(not right(linked(tmp, LIST, '-flto')), 'planted, seen: the registration file under -flto as well')
        for what, a, b in (("the distance from the entry's first word", '\\n.long " #function " - .\\n"', '\\n.long " #function " - . + 4\\n"'), ('two addresses swapped', 'REX_REGISTER(0x%08X' % ADDRESS[1], 'REX_REGISTER(0x%08X' % ADDRESS[2]),
                           ('a name the preprocessor does not see', 'REX_REGISTER_WORDS(address, function)\n#define', '".long " #address "\\n.long " #function " - .\\n"\n#define'),
                           ('a name nobody defines', 'REX_REGISTER(0x82210000, sub_82210000)', 'REX_REGISTER(0x82210000, sub_82210001)')):
            assert a in LIST, what
            check(not right(linked(tmp, LIST.replace(a, b, 1))), 'planted, seen: ' + what)
else:
    print("note: no devkitA64 here, the Switch's table was not linked")

cmake = open(os.path.join(ROOT, 'app', 'CMakeLists.txt'), encoding='utf-8-sig').read()
m = re.search(r'option\(RENUT_REGISTER_TABLE "[^"]*" ON\)\nif\(([^\n]*)\)\n(.*?)\nendif\(\)\n', cmake, re.S)
check(bool(m) and 'REXGLUE_PLATFORM_SWITCH' in m[1] and 'NOT RENUT_SWITCH_BOLT' in m[1] and 'COMPILE_DEFINITIONS REX_REGISTER_TABLE=1' in m[2] and 'COMPILE_OPTIONS -fno-lto' in m[2] and
      cmake.index('option(RENUT_SWITCH_BOLT ') < m.start(), 'the build: the table on the Switch only, never as GIMPLE, not with BOLT')
steps = open(os.path.join(ROOT, 'tools', 'post_codegen.py'), encoding='utf-8').read()
check("tool('register_table.py')" in steps and steps.index("tool('register_table.py')") < steps.index('codegen_stamp.note(gen, tools_now, tree)'), 'the step runs, in front of the stamp')
print('register_table_test: ' + ('%d FAILED' % bad if bad else 'all hold'))
sys.exit(1 if bad else 0)
