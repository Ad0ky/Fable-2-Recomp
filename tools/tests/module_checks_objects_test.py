#!/usr/bin/env python3
"""Port 2110 (pgr4-nx): a second program that is linked in as objects (an OBJECT library, Geometry Wars in pgr3-nx and pgr4-nx) must not get banjo_module_checks.cpp:
its objects meet the program's own banjo_codegen_checks.cpp, "duplicate symbols". A game's other modules, shared libraries, still each get theirs. The very lines of
app/CMakeLists.txt are configured here, in a made-up project (no compiler is asked for).

    python tools/tests/module_checks_objects_test.py
"""
import os, re, shutil, subprocess, sys, tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))


def main():
    text = open(os.path.join(ROOT, 'app', 'CMakeLists.txt'), encoding='utf-8').read()
    m = re.search(r'\nif\(NOT REXGLUE_PLATFORM_SWITCH AND NOT REXGLUE_MODULE_LIBRARY_TYPE STREQUAL "STATIC"\)\n.*?banjo_module_checks\.cpp.*?\nendif\(\)\n', text, re.S)
    assert m, 'port 1044\'s lines are gone from app/CMakeLists.txt'
    cmake = shutil.which('cmake') or next((p for p in ('C:/devkitPro/msys2/usr/bin/cmake.exe', 'C:/Program Files/CMake/bin/cmake.exe') if os.path.exists(p)), None)
    if not cmake: print('module_checks_objects_test: no cmake here, skipped'); return 0
    with tempfile.TemporaryDirectory() as d:
        d = d.replace('\\', '/')
        os.makedirs(d + '/src/cpu'); open(d + '/src/cpu/banjo_module_checks.cpp', 'w').write('\n'); open(d + '/a.cpp', 'w').write('\n')
        open(d + '/CMakeLists.txt', 'w').write('''cmake_minimum_required(VERSION 3.20)
project(t NONE)
set(CMAKE_CXX_STANDARD 20)
add_library(gw_recomp OBJECT a.cpp)
add_library(plain_module STATIC a.cpp)
add_library(second_module SHARED a.cpp)
add_library(renut_recomp OBJECT a.cpp)
set_target_properties(gw_recomp plain_module second_module renut_recomp PROPERTIES LINKER_LANGUAGE CXX)
set_property(GLOBAL PROPERTY REXGLUE_DLL_MODULE_TARGETS second_module)
set(RENUT_MODULE_TARGETS gw_recomp plain_module renut_recomp not_there)
%s
foreach(m gw_recomp plain_module second_module renut_recomp)
    get_target_property(s ${m} SOURCES)
    message(STATUS "SOURCES ${m}: ${s}")
endforeach()
message(FATAL_ERROR "read")  # (nothing is to be generated)
''' % m.group(0))
        r = subprocess.run([cmake, '-S', '.', '-B', 'out'], cwd=d, capture_output=True, text=True, errors='replace'); out = r.stdout + r.stderr
        got = {n: 'banjo_module_checks.cpp' in s for n, s in re.findall(r'SOURCES (\w+): (.*)', out)}
    want = {'gw_recomp': False, 'plain_module': True, 'second_module': True, 'renut_recomp': False}
    assert got == want, '%s\n%s' % (got, out[-1500:])
    print('module_checks_objects_test: ok (objects without it, the other modules with it)'); return 0


if __name__ == '__main__': sys.exit(main())
