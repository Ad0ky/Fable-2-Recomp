#!/usr/bin/env python3
"""Port 762 (2026-12-13, from NFSMW-Renut's warning): whether tools/post_codegen.py runs on code that other versions of its
steps have already been over.

Each step takes its own work back out before it starts, as long as it is the version that put it there. Over a tree that
older steps processed that does not hold: NFSMW's, processed on 5 December and again on the 13th with the steps the base had
gained, kept its frame rate, but its cars started races damaged and the AI drove badly; the port 739 bug came the same
way. So the finished tree gets a note of the steps that made it (post_codegen.tools, beside the generated files), and a
run that finds a processed tree with another note, or with none, says so at its start and at its end. Freshly generated
code needs no note: its pch names no tool.

And the header. About twenty steps add their macros to the generated pch once and leave a block that is there alone, so over an
older tree the new steps' statements met the old steps' macros. The pch as the generator wrote it is kept beside it
(post_codegen.pch) at the first run on fresh code, and put back before other steps run over the tree: each adds its block anew.

Port 2239 (2026-12-30): a line the generator writes itself is no step's mark, whatever it names. Port 2181 had put a comment with a
tool's name into the header's template: fresh code was taken for a processed tree, the warning came with every generation, and
where a kept header lay beside it (post_codegen.pch) that older one was put back over the new one.

  digest(tools, script)      the steps `script` names and what they import, as one hash
  state(folder, now)         'fresh', 'same' (these very steps made it) or 'other'
  note(folder, now, before)  writes it ('mixed' stays until the code is generated again)
  header(folder, before)     keeps the fresh pch, or puts it back; whether it did either
"""
import hashlib
import os
import re
import shutil

NAME = 'post_codegen.tools'
HEADER = 'post_codegen.pch'
IMPORT = re.compile(r'^\s*(?:from\s+(\w+)\s+import|import\s+(.+?)(?:\s*#.*)?$)', re.M)
STEP = re.compile(r"['\"](\w+)\.py['\"]")
TOUCHED = re.compile(r'^//.*\btools/\w+\.py\b.*$', re.M)
TEMPLATE = os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), 'sdk', 'resources', 'templates', 'codegen', 'pch_h.inja')


def touched(text, template=TEMPLATE):
    """Whether a step has been over this header: a comment that names a tool and is not the generator's own (port 2239)."""
    marks = {m.rstrip() for m in TOUCHED.findall(text)}
    if marks and os.path.isfile(template):
        marks -= {line.rstrip() for line in open(template, encoding='utf-8', errors='replace').read().splitlines()}
    return bool(marks)


def digest(tools, script='post_codegen.py'):
    seen, todo = {}, [script]
    while todo:
        name = todo.pop()
        path = os.path.join(tools, name)
        if name in seen or not os.path.isfile(path):
            continue
        text = open(path, encoding='utf-8', errors='replace').read().replace('\r\n', '\n')
        seen[name] = text
        for a, b in IMPORT.findall(text):
            todo += [m.split(' as ')[0].strip() + '.py' for m in ([a] if a else b.split(','))]
        if name == script:
            todo += [m + '.py' for m in STEP.findall(text)]
    if 'codegen_batch9.py' in seen:  # port 1291: its rules lie in a folder of their own
        folder = os.path.join(tools, 'batch9')
        for n in sorted(os.listdir(folder)) if os.path.isdir(folder) else ():
            if n.endswith(('.py', '.txt')):
                seen['batch9/' + n] = open(os.path.join(folder, n), encoding='utf-8', errors='replace').read().replace('\r\n', '\n')
    h = hashlib.sha256()
    for name in sorted(seen):
        h.update(name.encode() + b'\0' + seen[name].encode() + b'\0')
    return h.hexdigest()[:20]


def pch_of(folder):
    names = [n for n in os.listdir(folder) if n.endswith('_pch.h')] if os.path.isdir(folder) else []
    return os.path.join(folder, sorted(names)[0]) if names else ''


def state(folder, now):
    pch = pch_of(folder)
    if not pch or not touched(open(pch, encoding='utf-8', errors='replace').read()):
        return 'fresh'
    path = os.path.join(folder, NAME)
    return 'same' if os.path.isfile(path) and open(path, encoding='utf-8').read().strip() == now else 'other'


def note(folder, now, before):
    with open(os.path.join(folder, NAME), 'w', encoding='utf-8', newline='\n') as f:
        f.write(('mixed ' if before == 'other' else '') + now + '\n')


def header(folder, before):
    pch, kept = pch_of(folder), os.path.join(folder, HEADER)
    if before == 'fresh' and pch:
        shutil.copyfile(pch, kept)
        return True
    # (Only a kept one that is a generated pch without any step's mark.)
    if before == 'other' and pch and os.path.isfile(kept):
        text = open(kept, encoding='utf-8', errors='replace').read()
        if '#pragma once' in text and not touched(text):
            shutil.copyfile(kept, pch)
            return True
    return False


WARNING = '''post_codegen: WARNING: this code was processed before, by other versions of the steps. Over their work the result can
post_codegen: differ from what the game does (cars damaged at the start of a race, in one port). Before a build that counts, generate
post_codegen: it again: `rexglue codegen --ignore-stamp app/renut_manifest.toml`, then this script once.
post_codegen: (RENUT_POST_CODEGEN_STRICT=1 stops here instead of warning.)'''
