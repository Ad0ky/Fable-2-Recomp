# Port 2440 (farcry3-nx, markaurel13, 2026-11-24): an address no heap holds never ends in a null pointer in the kernel's memory calls, and a
# select whose sockets have no descriptor of the host sleeps for its time instead of asking the host.
#   python tools/tests/kernel_null_heap_test.py
import os
import re
import subprocess
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
CLANG = os.environ.get('CLANGXX', 'clang++')
SELECT = r'''
#include "select_set.h"
#include <cstdio>
using namespace rex::kernel::xam;
static_assert(SelectOnlySleeps(0, true, 0, 0) == 0 && SelectOnlySleeps(0, true, 2, 5) == 2000005);
static_assert(SelectOnlySleeps(0, true, 1000000, 999999) == 1000000999999);  // (no 32-bit product)
static_assert(SelectOnlySleeps(1, true, 0, 0) == -1 && SelectOnlySleeps(64, true, 1, 0) == -1);  // a socket of the host's: asked
static_assert(SelectOnlySleeps(0, false, 0, 0) == -1);                                          // no time given: asked, it waits
static_assert(SelectOnlySleeps(0, true, -1, 0) == -1 && SelectOnlySleeps(0, true, 0, -1) == -1);  // no time at all: its error
int main() { std::puts("select: ok"); }
'''


def read(path):
    return open(os.path.join(ROOT, path), encoding='utf-8', newline='').read().replace('\r\n', '\n')


def unguarded(text):
    """The lookups of an address the game gives whose heap is used before it is asked whether there is one."""
    out = []
    for m in re.finditer(r'(?:auto\*?|BaseHeap\*)?\s*(\w+) = REX_KERNEL_MEMORY\(\)->LookupHeap\(([^;]*)\);', text):
        if re.fullmatch(r'0x[0-9A-F]{8}', m.group(2)):
            continue  # a heap that is there
        name = m.group(1)
        used = re.search(r'\b%s->' % name, text[m.end():])
        asked = re.search(r'!%s\b(?!->)|\b%s == nullptr|\b%s \?|\b%s &&' % ((name,) * 4), text[m.end():])
        if used and (not asked or asked.start() > used.start()):
            out.append(text.count('\n', 0, m.start()) + 1)
    return out


def main():
    failed = 0
    with tempfile.TemporaryDirectory() as d:
        open(os.path.join(d, 't.cpp'), 'w').write(SELECT)
        exe = os.path.join(d, 't.exe')
        rule = read('sdk/src/kernel/xam/select_set.h')
        for what, a, b in [(None, '', ''), ('the host\'s sockets not asked', 'host_descriptors > 0 || ', ''),
                           ('no time given', '!timed || ', ''), ('32 bits', 'seconds * 1000000', 'int32_t(seconds) * 1000000')]:
            if what and rule.count(a) != 1:
                print('planted, not placed:', what)
                failed += 1
                continue
            open(os.path.join(d, 'select_set.h'), 'w', encoding='utf-8').write(rule.replace(a, b) if what else rule)
            ok = subprocess.run([CLANG, '-std=c++20', '-static', '-I', d, os.path.join(d, 't.cpp'), '-o', exe],
                                capture_output=True).returncode == 0
            print('select rule: %s' % ('ok' if ok else 'WRONG') if not what else '  planted (%s): %s' % (what, 'NOT FOUND' if ok else 'found'))
            failed += ok == bool(what)
    memory = read('sdk/src/kernel/xboxkrnl/xboxkrnl_memory.cpp')
    lines = unguarded(memory)
    print('kernel memory calls: %s' % ('ok' if not lines else 'a heap used unasked, lines %s' % lines))
    failed += bool(lines)
    for guard in ('if (!heap || !heap->Release(base_address)) {', 'if (!heap || !heap->QuerySize(',
                  'if (!heap || heap->heap_type() != memory::HeapType::kGuestVirtual) {  // (port 2440'):
        broken = memory.replace(guard, guard.replace('!heap || ', ''), 1)
        found = broken != memory and unguarded(broken)
        print('  planted (%s...): %s' % (guard[:44], 'found' if found else 'NOT FOUND'))
        failed += not found
    net = read('sdk/src/kernel/xam/xam_net.cpp')
    at = net.find('SelectOnlySleeps(host_descriptors, timeout_in != nullptr')
    if at < 0 or 'REXCVAR_GET(net_select_offline_sleeps)' not in net[at:at + 400] or 'ret = select(' not in net[at:at + 700]:
        print('NetDll_select does not ask the rule before the host')
        failed += 1
    print('FAILED' if failed else 'ALL OK')
    return failed != 0


if __name__ == '__main__':
    sys.exit(main())
