#!/usr/bin/env python3
"""Port 2511 (nier-nx, LoLrD): XenosRecomp reads an exec clause only inside the shader's microcode. A container whose clause
points past its microcode gives the same text whatever lies behind it, and a good one the same text as ever. Made-up containers
(no game data); the translator is built by tools/tests/xenos_recomp_build.py (skipped without clang), once as it is and once
with the bound taken out (a planted mistake the test has to find).
  python tools/tests/xenos_recomp_code_bounds_test.py
With container files as arguments: both builds' text of each, compared (a dump of a game's shaders; nothing is written).
"""
import os
import sys
import tempfile

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import xenos_recomp_build as xr  # noqa: E402

MAIN = r"""
#include "shader_recompiler.h"
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>

static void Put(std::vector<uint8_t>& b, size_t at, uint32_t v) {
    if (b.size() < at + 4) b.resize(at + 4);
    for (int i = 0; i < 4; i++) b[at + i] = uint8_t(v >> (24 - 8 * i));
}
// An ADD of two temporaries into r0 (all lanes), as three words.
static void Alu(uint32_t w[3], uint32_t src) {
    AluInstruction i{};
    i.vectorOpcode = AluVectorOpcode::Add;
    i.vectorWriteMask = 15;
    i.scalarOpcode = AluScalarOpcode::RetainPrev;
    i.src1Select = i.src2Select = i.src3Select = 1;
    i.src1Register = src;
    i.src2Register = 2;
    static_assert(sizeof(i) == 12);
    std::memcpy(w, &i, 12);
}
// A pixel shader: one pair of control flow words (Exec at `address` of `count`, ExecEnd at 1 of 1), `alus` instructions, then
// 64 instructions of what lies behind it in memory.
static std::string Translate(uint32_t address, uint32_t count, uint32_t alus, uint32_t behind) {
    std::vector<uint8_t> b;
    const uint32_t shader = 36, virtual_size = shader + 32, size = (1 + alus) * 12;
    Put(b, 0, 0x102A1100);          // a pixel shader
    Put(b, 4, virtual_size);
    Put(b, 8, size);
    Put(b, 24, shader);             // shaderOffset; no constant table, no definitions
    Put(b, virtual_size - 4, 0);
    Put(b, shader + 0, 0);          // physicalOffset
    Put(b, shader + 4, size);
    Put(b, shader + 28, 1);         // outputs: colour 0
    ControlFlowInstruction cf[2]{};
    cf[0].exec.opcode = ControlFlowOpcode::Exec;
    cf[0].exec.address = address;
    cf[0].exec.count = count;
    cf[1].exec.opcode = ControlFlowOpcode::ExecEnd;
    cf[1].exec.address = 1;
    cf[1].exec.count = 1;
    static_assert(sizeof(cf) == 16);
    uint32_t c[4];
    std::memcpy(c, cf, 16);
    const size_t at = virtual_size;
    Put(b, at, c[0]);
    Put(b, at + 4, (c[1] & 0xFFFF) | (c[2] << 16));
    Put(b, at + 8, (c[2] >> 16) | (c[3] << 16));
    uint32_t w[3];
    for (uint32_t i = 0; i < alus + 64; i++) {
        Alu(w, i < alus ? 3 + i : behind);
        for (uint32_t k = 0; k < 3; k++)
            Put(b, at + 12 + i * 12 + k * 4, w[k]);
    }
    ShaderRecompiler r;
    r.recompile(b.data(), "");
    return r.out;
}
static uint32_t Adds(const std::string& s, uint32_t reg) {
    uint32_t n = 0;
    const std::string want = fmt::format("r{}.xyzw", reg), other = fmt::format("(r{} ", reg);
    for (size_t p = 0; (p = s.find(want, p)) != std::string::npos; p += want.size()) n++;
    for (size_t p = 0; (p = s.find(other, p)) != std::string::npos; p += other.size()) n++;
    return n;
}
int main(int argc, char** argv) {
    for (int i = 1; i < argc; i++) {
        std::ifstream f(argv[i], std::ios::binary);
        std::vector<uint8_t> b((std::istreambuf_iterator<char>(f)), {});
        b.resize(b.size() + 65536);
        ShaderRecompiler r;
        r.recompile(b.data(), "");
        std::printf("%016llx\n", (unsigned long long)XXH3_64bits(r.out.data(), r.out.size()));
    }
    if (argc > 1)
        return 0;
    struct { const char* name; uint32_t address, count, alus; } cases[] = {
        {"inside", 2, 2, 4}, {"to the end", 2, 3, 4}, {"half past", 3, 4, 4}, {"at the end", 5, 2, 4}, {"far past", 60, 4, 4}, {"farthest", 64, 1, 4}};
    for (const auto& c : cases) {
        const std::string a = Translate(c.address, c.count, c.alus, 9), b = Translate(c.address, c.count, c.alus, 11);
        std::printf("%s: %d %u", c.name, int(a == b), Adds(a, 9));
        for (uint32_t i = 0; i < c.alus; i++)
            std::printf(" %u", Adds(a, 3 + i));
        std::printf("\n");
    }
}
"""
GUARD = '            if ((address + count) * 12 > shader->size)\n'


def main():
    if not xr.available():
        print('xenos_recomp_code_bounds_test: skipped, no clang')
        return 0
    failures = []
    text = open(os.path.join(xr.RECOMP, 'XenosRecomp', 'shader_recompiler.cpp'), encoding='utf-8', newline='').read().replace('\r\n', '\n')
    if text.count(GUARD) != 1:
        print('FAIL: the bound is not in the translator')
        return 1
    with tempfile.TemporaryDirectory(prefix='xenos_recomp_bounds_') as tmp:
        folders = [os.path.join(tmp, n) for n in ('good', 'bad')]
        for f in folders:
            os.mkdir(f)
        good = xr.build(folders[0], MAIN)
        bad = xr.build(folders[1], MAIN, text.replace(GUARD, '            if (false)\n'))
        if sys.argv[1:]:
            import subprocess
            a, b = ([subprocess.run([e] + sys.argv[1 + i:1 + i + 100], capture_output=True, text=True, check=True).stdout
                     for i in range(0, len(sys.argv) - 1, 100)] for e in (good, bad))
            a, b = ''.join(a).split(), ''.join(b).split()
            print(f'{len(a)} containers, {sum(x != y for x, y in zip(a, b))} with another text')
            return 0
        lines = lambda exe: {l.split(': ')[0]: [int(x) for x in l.split(': ')[1].split()] for l in xr.run(exe).splitlines()}  # noqa: E731
        now, before = lines(good), lines(bad)
        # name: same whatever is behind it, reads from behind, then the reads of r3.. (instruction 0..): the last clause runs 0 again
        want = {'inside': [0, 1, 1, 0], 'to the end': [0, 1, 1, 1], 'half past': [0, 0, 1, 1], 'at the end': [0, 0, 0, 0],
                'far past': [0, 0, 0, 0], 'farthest': [0, 0, 0, 0]}
        for name, seen in want.items():
            same, behind, *mine = now[name]
            if not same or behind:
                failures.append(f'{name}: depends on what lies behind the microcode ({now[name]})')
            if [bool(x) for x in mine[1:]] != [bool(x) for x in seen[1:]] or not mine[0]:
                failures.append(f'{name}: the instructions inside are {mine}')
            if name in ('inside', 'to the end') and before[name] != now[name]:
                failures.append(f'{name}: a good shader reads another way')
            if name in ('half past', 'at the end', 'far past', 'farthest') and before[name][0]:
                failures.append(f'{name}: the planted mistake was not seen ({before[name]})')
    for f in failures:
        print('FAIL:', f)
    print('xenos_recomp_code_bounds_test:', 'FAIL' if failures else 'ok')
    return 1 if failures else 0


sys.exit(main())
