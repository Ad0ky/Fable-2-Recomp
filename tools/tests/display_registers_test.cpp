// Port 2070: the GPU registers' answers without an emulated GPU, and the fallback's vertical blanks
// (sdk/include/rex/system/display_registers.h). The values are held against GraphicsSystem::ReadRegister's own text.
//   clang++ -std=c++20 -O2 -I sdk/include tools/tests/display_registers_test.cpp && ./a.exe
#include <cstdio>
#include <fstream>
#include <iterator>
#include <string>

#include <rex/system/display_registers.h>

using namespace rex::system::display_registers;

static int failed = 0;
#define CHECK(x) \
  do { if (!(x)) { std::printf("FAILED line %d: %s\n", __LINE__, #x); ++failed; } } while (0)

static std::string Text(const char* path) {
  std::ifstream f(path, std::ios::binary);
  return std::string(std::istreambuf_iterator<char>(f), {});
}

int main() {
  CHECK(Inside(0x7FC80000) && Inside(0x7FC8FFFC) && !Inside(0x7FC90000) && !Inside(0x7FEA0000) && !Inside(0x7FC7FFFC));
  CHECK(RegisterOf(0x7FC86544) == 0x1951 && RegisterOf(0x7FC86110) == 0x1844 && RegisterOf(0x7FC80714) == 0x01C5);

  File file;
  int asked = 0;
  const auto mode = [&] { ++asked; return Mode{1280, 720}; };
  CHECK(file.Read(0x7FC86544, mode) == 1);  // the handler's question: a vertical blank
  CHECK(file.Read(0x7FC83C00, mode) == 0x08100748 && file.Read(0x7FC83C04, mode) == 0x0000200E);
  CHECK(asked == 0);  // (the mode is looked up only where it counts)
  CHECK(file.Read(0x7FC80000 + 0x194C * 4, mode) == 720);
  CHECK(file.Read(0x7FC80000 + 0x1961 * 4, mode) == ((1280u << 16) | 720));
  CHECK(asked == 2);
  CHECK(Fixed(0x1961, {0x12345, 0x23456}) == 0x0FFF0FFF);

  // Written ones read back in the display's block only; the fixed ones keep their answer.
  file.Write(0x7FC86110, 0x1F000000);
  CHECK(file.Read(0x7FC86110, mode) == 0x1F000000);
  file.Write(0x7FC86544, 0);
  CHECK(file.Read(0x7FC86544, mode) == 1);
  file.Write(0x7FC80714, 77);
  CHECK(file.Read(0x7FC80714, mode) == 0);
  file.Write(0x7FC80000 + 0x1800 * 4, 5);
  file.Write(0x7FC80000 + 0x1BFF * 4, 6);
  file.Write(0x7FC80000 + 0x1C00 * 4, 7);
  file.Write(0x7FC80000 + 0x17FF * 4, 8);
  CHECK(file.Read(0x7FC80000 + 0x1800 * 4, mode) == 5 && file.Read(0x7FC80000 + 0x1BFF * 4, mode) == 6);
  CHECK(file.Read(0x7FC80000 + 0x1C00 * 4, mode) == 0 && file.Read(0x7FC80000 + 0x17FF * 4, mode) == 0);

  // The same answers as the emulated GPU's.
  const std::string gs = Text("sdk/src/graphics/graphics_system.cpp");
  CHECK(!gs.empty());
  const size_t at = gs.find("uint32_t GraphicsSystem::ReadRegister(uint32_t addr) {");
  CHECK(at != std::string::npos);
  const std::string body = at == std::string::npos ? "" : gs.substr(at, gs.find("\n}", at) - at);
  size_t cases = 0;
  for (size_t p = body.find("case 0x"); p != std::string::npos; p = body.find("case 0x", p + 1)) {
    ++cases;
    CHECK(IsFixed(uint32_t(std::stoul(body.substr(p + 5), nullptr, 16))));
  }
  CHECK(cases == 5);
  CHECK(body.find("return 0x08100748;") != std::string::npos && body.find("return 0x0000200E;") != std::string::npos);

  // A miss never leaves the caller's word unset, and the ranges registered by a renderer of its own come first.
  const std::string mm = Text("sdk/src/system/mmio_handler.cpp");
  const size_t load = mm.find("bool MMIOHandler::CheckLoad(");
  const std::string l = load == std::string::npos ? "" : mm.substr(load, mm.find("\n}", load) - load);
  CHECK(l.find("mapped_ranges_") < l.find("ReadWithoutGpu(") && l.find("ReadWithoutGpu(") != std::string::npos);

  // The blanks: 60 in a second whatever the calls take, one after a long hold.
  const int64_t p = PeriodNs(60.0);
  CHECK(p == 16666666 && PeriodNs(3000.0) == p && PeriodNs(0.0) == p && PeriodNs(50.0) == 20000000);
  int64_t due = p;
  for (int i = 0; i < 600; ++i) due = NextDue(due, due + (i % 9) * 1000000, p);
  CHECK(due == p * 601);
  CHECK(NextDue(1000, 1000 + p * 100, p) == 1000 + p * 101);

  // Port 2390: the line counter. The blank begins at the last one given, each line comes once a period and in order, and the
  // game's three waits (for the blank, for its end, for the next one) all end.
  CHECK(LinesOf(720) == 750 && LinesOf(1080) == 1125 && LinesOf(480) == 500 && LinesOf(1) == 2);
  const int64_t blank = 5'000'000'000;
  CHECK(LineAt(blank, blank, p, 720) == 720 && LineAt(blank + p, blank, p, 720) == 720);
  CHECK(LineAt(blank + p * 29 / 750, blank, p, 720) >= 720 && LineAt(blank + p * 31 / 750, blank, p, 720) == 0);
  CHECK(LineAt(blank + p - 1, blank, p, 720) == 719);
  CHECK(LineAt(blank - 1, blank, p, 720) >= 0 && LineAt(blank - 1, blank, p, 720) < 750);  // a clock that went back
  CHECK(LineAt(-5, 0, p, 720) >= 0 && LineAt(7, 7, 0, 720) == 720 && LineAt(7, 7, p, 0) == 1);
  for (uint32_t h : {240u, 480u, 576u, 720u, 1080u, 0xFFFFu}) {
    int in_blank = 0, turns = 0, last = LineAt(blank, blank, p, h);
    const uint32_t height = h > 0xF00 ? 0xF00 : h;
    for (int64_t t = 0; t < p; t += p / 9000) {
      const int line = LineAt(blank + t, blank, p, h);
      CHECK(line >= 0 && line < int(LinesOf(height)) && line <= 0x0FFF);
      if (line < last) ++turns;
      last = line;
      in_blank += line >= int(height);
    }
    CHECK(turns == 1);                          // the picture begins once
    CHECK(in_blank > 200 && in_blank < 500);    // a 25th of the time (9000 / 25 = 360)
  }
  CHECK(Fixed(0x194C, {1280, 720, 12}) == 12 && Fixed(0x194C, {1280, 720, 0}) == 0 && Fixed(0x194C, {1280, 720}) == 720);
  CHECK(Fixed(0x194C, {1280, 720, 0x12345}) == 0x0FFF && Fixed(0x1961, {1280, 720, 12}) == ((1280u << 16) | 720));
  NoteBlank();
  CHECK(g_last_blank_ns.load() > 0 && LineNow(60.0, 720) >= 0 && LineNow(60.0, 720) < 750);
  // Both readers ask for it, and both givers of blanks say when one was.
  CHECK(mm.find("VdDisplayLine(mode)") != std::string::npos && body.find("VdDisplayLine(video_mode)") != std::string::npos);
  CHECK(gs.find("VdNoteBlank();") < gs.find("DispatchInterruptCallback(0, 2);"));
  const std::string vd = Text("sdk/src/kernel/xboxkrnl/xboxkrnl_video.cpp");
  const size_t given = vd.find("VdNoteBlank();  //");
  CHECK(given != std::string::npos && given < vd.find("ExecuteInterrupt(thread->thread_state(), cb", given));

  if (!failed) std::printf("display_registers_test: all passed\n");
  return failed != 0;
}
