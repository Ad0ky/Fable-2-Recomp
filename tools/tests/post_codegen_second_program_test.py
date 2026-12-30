#!/usr/bin/env python3
"""Port 2108 (pgr4-nx): tools/post_codegen.py module_folders() finds a second program's generated folder that app/CMakeLists.txt includes, beside the
manifest's modules: not a copy nobody includes, not one named in a comment, nothing on a scratch tree or with DMC_MODULE_CARDS=0.
  python tools/tests/post_codegen_second_program_test.py
"""
import importlib.util
import os
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
spec = importlib.util.spec_from_file_location('post_codegen', os.path.join(HERE, '..', 'post_codegen.py'))
pc = importlib.util.module_from_spec(spec)
argv, sys.argv = sys.argv, ['post_codegen.py']
spec.loader.exec_module(pc)
sys.argv = argv
failures = 0


def check(cond, what):
    global failures
    print('ok  ' if cond else 'FAIL', what)
    failures += not cond


with tempfile.TemporaryDirectory() as root:
    app = os.path.join(root, 'app')
    for name in ('generated', 'generated/dll', 'generated_gw', 'generated_backup', 'generated_two', 'generated_empty'):
        os.makedirs(os.path.join(app, name))
        if not name.endswith('empty'):
            for n in ('x_recomp.0.cpp', 'x_pch.h'):
                open(os.path.join(app, name, n), 'w').close()
    gen, pc.APP = os.path.join(app, 'generated'), app
    names = lambda scratch=False: [os.path.relpath(f, app).replace('\\', '/') for f in pc.module_folders(gen, scratch)]
    check(names() == ['generated/dll'], f'no CMakeLists.txt: the modules only ({names()})')
    open(os.path.join(app, 'CMakeLists.txt'), 'w').write(
        'include(generated/rexglue.cmake)\n# include(generated_backup/sources.cmake)\nif(GW AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/generated_gw/sources.cmake")\n'
        '    include(generated_gw/sources.cmake)\nendif()\ninclude("${CMAKE_CURRENT_SOURCE_DIR}/generated_two/sources.cmake")\ninclude(generated_empty/sources.cmake)\ninclude(generated_gone/sources.cmake)\n')
    check(names() == ['generated/dll', 'generated_gw', 'generated_two'], f'the folders the build includes ({names()})')
    check(names(True) == ['generated/dll'], 'a scratch tree: its own subfolders only')
    os.environ['DMC_MODULE_CARDS'] = '0'
    check(names() == [], 'switched off')
print('post_codegen_second_program_test:', f'FAIL ({failures})' if failures else 'ok')
sys.exit(1 if failures else 0)
