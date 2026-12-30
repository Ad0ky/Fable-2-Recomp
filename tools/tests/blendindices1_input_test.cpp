// Port 2181 (naughty-bear-nx): shader_common.h's RENUT_VERTEX_INPUT_BLENDINDICES1 row.
//  - off (the default): no second BlendIndices row, the table as it was;
//  - on: BlendIndices 1 at location 29, no location twice, none past 31;
//  - on with a set that takes 29: #error (each such case must fail to compile).
//
// Build: clang++ -std=c++20 -I app/thirdparty/reblue-XenosRecomp/XenosRecomp tools/tests/blendindices1_input_test.cpp -o bit && ./bit
//        and with -DRENUT_VERTEX_INPUT_BLENDINDICES1=1; with that and one of -DRENUT_VERTEX_INPUTS_MORPH, -DRENUT_VERTEX_INPUTS_POSITION5_7=1,
//        -DRENUT_VERTEX_INPUT_NORMAL2=1, -DRENUT_VERTEX_INPUTS_COLORS=1, -DRENUT_VERTEX_INPUT_PSIZE=1 it must not compile
#define SHADER_COMMON_SPEC_CONSTANTS_ONLY
#include "shader_common.h"

#include <cstdio>
#include <cstring>

namespace {
struct Row { const char* usage; int index; int location; };
Row g_rows[64];
int g_count = 0;
#define ROW(u, i, l) g_rows[g_count++] = {#u, i, l};
}  // namespace

int main() {
  RENUT_VERTEX_INPUT_LOCATIONS(ROW)
  int failures = 0, second = 0, any = 0;
  for (int i = 0; i < g_count; ++i) {
    if (std::strcmp(g_rows[i].usage, "BlendIndices") == 0 && g_rows[i].index == 1) {
      ++any;
      second += g_rows[i].location == 29;
    }
    if (g_rows[i].location < 0 || g_rows[i].location > 31) { std::printf("FAIL: location %d\n", g_rows[i].location); ++failures; }
    for (int j = i + 1; j < g_count; ++j)
      if (g_rows[i].location == g_rows[j].location) { std::printf("FAIL: location %d twice\n", g_rows[i].location); ++failures; }
  }
  const int want = RENUT_VERTEX_INPUT_BLENDINDICES1;
  if (second != want || any != want || g_count != 29 + want) {
    std::printf("FAIL: BlendIndices 1 %d times (%d at 29), %d rows, want %d\n", any, second, g_count, want);
    ++failures;
  }
  if (failures == 0) std::printf("blendindices1_input_test: ok (%d rows, BLENDINDICES1 %s)\n", g_count, want ? "on" : "off");
  return failures ? 1 : 0;
}
