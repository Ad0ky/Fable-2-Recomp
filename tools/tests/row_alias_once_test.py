"""Port 2520 (FNV-NX, CypherNoodle, 2026-12-30): plume_deko3d.cpp's Deko3DRowAlias makes one alias an image and never replaces it.

The function's decisions, taken from its text, run on random rows of askings; the views render/draw.cpp keeps of an alias are found by
their swizzle alone, so an alias that is replaced leaves them on a destroyed texture. With planted mistakes."""
import os
import random
import re
import sys

ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..')


def read(*p):
    with open(os.path.join(ROOT, 'app', *p), encoding='utf-8', newline='') as f:
        return f.read().replace('\r\n', '\n')


def wrong(plume, draw):
    f = plume[plume.index('    RenderTexture *Deko3DRowAlias(const RenderTexture *source, uint32_t rows) {'):]
    f = re.sub(r'//[^\n]*', '', f[:f.index('\n    }\n')])
    made = re.findall(r'src->rowAlias = std::move\(t\);', f)
    if len(made) != 1 or len(re.findall(r'\browAlias = |rowAlias\.reset', plume)) != 1:
        return 'the alias is set in another place'
    if 'src->rowAliasRows = rows;' not in f:
        return 'its height is not kept'
    # Every line that asks for the alias before one is made, as Python.
    head = f[:f.index('RowAliasFits(')]
    asks = re.findall(r'if \((src->rowAlias\b[^\n]*)\)\n\s*return ([^;]+);', head)
    rng = random.Random(2520)
    for _ in range(400):
        alias = None  # (its number, its rows)
        number = 0
        for _ in range(12):
            rows = rng.choice((720, 704, 480))
            out = 'none'
            for cond, value in asks:
                t = {'have': alias is not None, 'had': alias[1] if alias else 0, 'rows': rows, 'alias': alias and alias[0], 'null': None}
                py = [re.sub(r'\bnullptr\b', 'null', x.replace('src->rowAliasRows', 'had').replace('src->rowAlias.get()', 'alias')
                             .replace('src->rowAlias', 'have').replace('&&', ' and ')) for x in (cond, value)]
                py[1] = re.sub(r'(.+?) \? (.+?) : (.+)', r'(\2) if (\1) else (\3)', py[1])
                if eval(py[0], t):
                    out = eval(py[1], t)
                    break
            if out == 'none':
                if alias:
                    return 'an alias of %d rows replaced by one of %d' % (alias[1], rows)
                number += 1
                alias = (number, rows)
                out = number
            if alias[1] == rows and out != alias[0]:
                return 'the alias of its height is not found again'
            if alias[1] != rows and out is not None:
                return 'an alias of another height'
    # Who asks takes no for an answer.
    uses = [draw[m.start() - 60:m.start()] for m in re.finditer(r'plume::Deko3DRowAlias\(', draw)]
    if len(uses) != 3 or not all('if (' in u for u in uses):
        return 'a caller does not ask whether there is an alias'
    return ''


NEW = 'if (src->rowAlias)\n            return src->rowAliasRows == rows ? src->rowAlias.get() : nullptr;\n'
PLANTED = (
    ('as before the port', NEW, 'if (src->rowAlias && src->rowAliasRows == rows)\n            return src->rowAlias.get();\n'),
    ('the first one for every height', NEW, 'if (src->rowAlias)\n            return src->rowAlias.get();\n'),
    ('never found again', NEW, 'if (src->rowAlias)\n            return nullptr;\n'),
    ('its height forgotten', '        src->rowAliasRows = rows;\n', ''),
)


def main():
    plume, draw = read('thirdparty', 'plume', 'plume_deko3d.cpp'), read('src', 'renut_engine', 'gpu', 'render', 'draw.cpp')
    found = wrong(plume, draw)
    bad = bool(found)
    print('FAIL ' + found if found else 'ok   one alias an image')
    for what, old, new in PLANTED:
        assert plume.count(old) == 1, (what, plume.count(old))
        found = wrong(plume.replace(old, new), draw)
        bad += not found
        print('%s planted: %s%s' % ('ok  ' if found else 'FAIL', what, ' (%s)' % found if found else ' was not found'))
    print('%d failed' % bad if bad else 'all ok')
    return bad != 0


if __name__ == '__main__':
    sys.exit(main())
