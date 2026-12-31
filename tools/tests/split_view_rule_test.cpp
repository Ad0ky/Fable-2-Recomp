// Port 2399: app/src/renut_engine/gpu/render/split_view_rule.h, which composites of a frame are views of a split screen, and that the
// passes behind them run once, after the last.
//   clang++ -std=c++20 -O2 -static -I app/src tools/tests/split_view_rule_test.cpp -o svr && ./svr
#include "renut_engine/gpu/render/split_view_rule.h"

#include <cstdio>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

using namespace banjo::renut_gpu;

static int failed = 0;
static void Check(bool ok, const char *what) {
  if (!ok) {
    std::printf("FAIL: %s\n", what);
    ++failed;
  }
}
constexpr int64_t kAll = 1120 * 630;
constexpr ViewArea kWhole{0, 0, 1120, 630}, kLeft{0, 0, 560, 630}, kRight{560, 0, 1120, 630}, kTop{0, 0, 1120, 315}, kBottom{0, 315, 1120, 630},
    kSmall{900, 20, 1060, 110};
static const int kA = 0, kB = 0;

// The frame's composites: which of them the passes run behind ('r') and which wait ('w').
static std::string Run(SplitViews &s, int mode, uint64_t frame, const std::vector<ViewArea> &views, const void *target = &kA) {
  std::string out;
  for (const ViewArea &v : views)
    out += s.Take(mode, frame, target, kAll, v) ? 'w' : 'r';
  return out;
}

int main() {
  constexpr ViewArea two[] = {kLeft, kRight}, over[] = {kWhole, kWhole}, hud[] = {{0, 80, 1120, 540}, {900, 0, 1060, 80}},
                     little[] = {{0, 0, 100, 100}, {100, 0, 200, 100}},
                     four[] = {{0, 0, 560, 315}, {560, 0, 1120, 315}, {0, 315, 560, 630}, {560, 315, 1120, 630}},
                     three[] = {{0, 0, 1120, 315}, {0, 315, 560, 630}, {560, 315, 1120, 630}}, none[] = {kLeft, {5, 5, 5, 9}};
  static_assert(ViewsAreSplit(two, 2, kAll) && ViewsAreSplit(four, 4, kAll) && ViewsAreSplit(three, 3, kAll));
  static_assert(!ViewsAreSplit(over, 2, kAll) && !ViewsAreSplit(hud, 2, kAll) && !ViewsAreSplit(little, 2, kAll) && !ViewsAreSplit(none, 2, kAll));
  static_assert(!ViewsAreSplit(two, 1, kAll) && !ViewsAreSplit(two, 2, 0));

  SplitViews s;
  uint64_t f = 10;
  Check(Run(s, 1, f++, {kWhole}) == "r" && Run(s, 1, f++, {kWhole}) == "r", "one player: as before");
  Check(Run(s, 1, f++, {kLeft, kRight}) == "rr", "the first split frame: as before");
  Check(Run(s, 1, f++, {kLeft, kRight}) == "wr" && Run(s, 1, f++, {kLeft, kRight}) == "wr", "then after the last view");
  Check(Run(s, 1, f++, {kWhole}) == "r" && Run(s, 1, f++, {kWhole}) == "r", "the second player leaves: not one frame lost");
  Run(s, 1, f++, {kLeft, kRight});
  Check(Run(s, 1, f++, {kTop, kBottom}) == "rr" && Run(s, 1, f++, {kTop, kBottom}) == "wr", "the split turns: one frame as before");
  Check(Run(s, 1, f++, {kTop}) == "w" && Run(s, 1, f++, {kTop}) == "r", "a view that does not come: one frame without the passes");
  Run(s, 1, f++, {kTop, kBottom});
  f += 3;
  Check(Run(s, 1, f++, {kTop, kBottom}) == "rr", "frames without a composite between: nothing expected");
  Check(Run(s, 1, f++, {kTop, kBottom}, &kB) == "rr", "another target");
  Run(s, 1, f++, {four[0], four[1], four[2], four[3]});
  Check(Run(s, 1, f++, {four[0], four[1], four[2], four[3]}) == "wwwr", "four views");
  Run(s, 1, f++, {kWhole, kSmall, kSmall});
  Check(Run(s, 1, f++, {kWhole, kSmall, kSmall}) == "rrr", "the shader used for the HUD's pictures too: after the scene, as before");
  Check(Run(s, 2, f++, {kWhole, kWhole, kWhole}) == "wwr" && Run(s, 2, f++, {kWhole, kWhole}) == "ww" && Run(s, 2, f++, {kWhole, kWhole}) == "wr",
        "by the count alone");
  Run(s, 0, f++, {kLeft, kRight});
  Check(Run(s, 0, f++, {kLeft, kRight}) == "rr", "off");
  Run(s, 1, f++, std::vector<ViewArea>(20, kSmall));
  Check(Run(s, 1, f++, std::vector<ViewArea>(20, kSmall)) == std::string(20, 'r'), "more than there is room for");

  // render/draw.cpp: asked behind the scene's composite and before any pass of the hook's.
  std::ifstream file("app/src/renut_engine/gpu/render/draw.cpp", std::ios::binary);
  const std::string d(std::istreambuf_iterator<char>(file), {});
  const size_t hook = d.find("static bool CompositeHooksNowLocked("), ask = d.find("SplitViewWaitsLocked(*targets.colors[0], drawn)", hook);
  Check(hook != std::string::npos && ask != std::string::npos && ask < d.find("TaaOn()", hook) && ask < d.find("g_smaa_strips = {", hook), "asked first");
  std::printf("split_view_rule_test: %s\n", failed ? "FAILED" : "ok");
  return failed != 0;
}
