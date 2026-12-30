#!/usr/bin/env python3
"""Port 2195: every place that makes, shares or binds the copies of a stream with a stride of 0 knows how many there are.

    python tools/tests/repeat_vertex_places_test.py
"""
import os
import re
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
with open(os.path.join(ROOT, 'app', 'src', 'renut_engine', 'gpu', 'render', 'draw.cpp'), encoding='utf-8') as f:
    T = f.read()


def body(start):
    a = T.index(start)
    return T[a:T.index('\n}\n', a)]


bind = body('[[gnu::always_inline]] inline bool BindOneStream(')
upload = body('[[gnu::noinline]] bool RangeUpload(')
asked = body('[[gnu::noinline]] bool BindRangeAsked(')
objects = body('[[gnu::noinline]] bool BindRangeObject(')
job = body('struct Pgr3FillJob {')
flush = body('static void FlushVertexFillsWithWork() {')
CHECKS = [
    ('on by default', re.search(r'REXCVAR_DEFINE_BOOL\(renut_repeat_one_vertex, true,', T)),
    ('only a stream with a stride of 0 that a fill converts', 'const u32 repeat = constant && queued && RepeatOneOn() ?' in bind),
    ('the upload has room for all of them', '(repeat ? repeat : std::max<u32>(count, 1)) * hs.host_stride' in bind),
    ("a smaller draw's upload is not taken", 'if (repeat && queued_alloc && queued_alloc->size < bytes)' in bind),
    ('the fill is told how many', re.search(r'QueueStreamFill\(hs, key, alloc, [^;]*, repeat\);', bind)),
    ("bound with the pipeline's stride", 'constant && !repeat ? 0 : hs.host_stride' in bind),
    ('a range object keeps the whole size', 'taken.kind == kRangeOne ? taken.upload.size :' in asked),
    ("a range object's next upload has them too", 'slot->alloc.size < e.bytes[part]' in upload and
     'one && RepeatOneOn() ? e.bytes[part] / hs.host_stride : 0' in upload),
    ("a range object binds the pipeline's stride", 'kind == kRangeOne && !RepeatOneOn() ? 0u' in objects),
    ('the job off the thread writes them, before any other form', job.index('if (f.repeat) [[unlikely]]') < job.index('ConvertVertices(')),
    ('and is given their number', 'f.host, f.repeat, f.one_bytes});' in flush),
    ('the kick on the thread writes them, before any other form', flush.rindex('if (f.repeat) [[unlikely]]') < flush.index('if (KickCopiesOn())')),
    ("the whole-buffer path leaves them to it", re.search(r'if \(src\.stride == 0\) \{\s*if \(RepeatOneOn\(\)\)[^\n]*\s*return WholeMiss', T)),
    ("the vertex's page is looked at before an upload is used again", 'q.key.stride ? size_t(q.key.count) * q.key.stride : 64' in T),
    ('no other place makes a fill', len(re.findall(r'\bQueueStreamFill\(', T)) == 3 and len(re.findall(r'g_stream_fills\.(?:emplace|push)_back', T)) == 1),
]
bad = 0
for what, ok in CHECKS:
    print('ok   ' if ok else 'FAIL ', what)
    bad += not ok
print('all ok' if not bad else 'FAILED')
sys.exit(bad != 0)
