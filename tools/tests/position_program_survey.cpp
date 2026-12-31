// Port 2166: how many vertex shaders of a folder of containers (out/renut_shader_dump) have a position program, and why the others have none.
//   clang++ -std=c++20 -O2 -I app/src tools/tests/position_program_survey.cpp -o survey && survey FOLDER... [-v]
#include "renut_engine/gpu/render/position_program.h"
#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <map>
#include <string>
using namespace renut::gpu::position_program;
int main(int argc, char **argv) {
  const bool verbose = argc > 1 && std::string(argv[argc - 1]) == "-v";
  for (int i = 1; i < argc - verbose; ++i) {
    std::map<std::string, int> why;
    int shaders = 0, taken = 0, skins = 0, skin_rows = 0, copies = 0, copy_rows = 0, ops = 0, most = 0, w = 0, conditions = 0, thirds = 0;
    for (const auto &e : std::filesystem::recursive_directory_iterator(argv[i])) {
      const std::string name = e.path().filename().string();
      if (e.path().extension() != ".bin")
        continue;
      std::ifstream f(e.path(), std::ios::binary);
      std::vector<char> d((std::istreambuf_iterator<char>(f)), {});
      const Program p = Make(reinterpret_cast<const uint8_t *>(d.data()), d.size(), true);
      if (d.size() < 4 || !(d[3] & 1))
        continue;  // a pixel shader
      ++shaders;
      if (p) {
        ++taken;
        skins += p.skin.influences != 0;  // banjo-nx (2026-12-30)
        skin_rows += p.skin.influences && p.rows;
        copies += p.copies.on;
        copy_rows += p.copies.on && p.rows;
        ops += int(p.ops.size());
        most = std::max(most, int(p.ops.size()));
        w += p.uses_w;
        thirds += p.third == 3;  // banjo-nx (2026-12-30)
        conditions += std::any_of(p.ops.begin(), p.ops.end(), [](const Op &o) { return o.condition != 0; });
      } else {
        ++why[std::string(Name(p.refusal)) + (p.refusal == Refusal::Opcode ? " " + std::to_string(p.why) : "")];
      }
      if (verbose)
        std::printf("%s %s%s %zu ops, %u registers, %u influences%s\n", name.c_str(), Name(p.refusal),
                    p.refusal == Refusal::Opcode ? (" " + std::to_string(p.why)).c_str() : "", p.ops.size(), p.registers, p.skin.influences, p.copies.on ? (p.rows ? ", copies, rows" : ", copies") : p.rows ? ", rows" : "");
    }
    std::printf("%s: %d vertex shaders, %d with a program (%.1f instructions, %d at most; %d read w beside z, %d w for z, %d by a bool; %d by bones, %d of them rows; %d of many copies, %d of them rows)", argv[i], shaders, taken,
                taken ? double(ops) / taken : 0.0, most, w, thirds, conditions, skins, skin_rows, copies, copy_rows);
    std::vector<std::pair<int, std::string>> v;
    for (const auto &[k, n] : why)
      v.push_back({n, k});
    std::sort(v.rbegin(), v.rend());
    for (const auto &[n, k] : v)
      std::printf("; %d %s", n, k.c_str());
    std::printf("\n");
  }
}
