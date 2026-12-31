// Port 2391: a guest thread's entry frame (sdk/include/rex/system/entry_frame.h): a walk of the back chain ends at a 0 inside
// the stack, whatever the first function stores in its caller's frame stays inside it too, and the callers' lists of the logs
// (rex/system/guest_back_chain.h) read the same functions as before.
//   clang++ -std=c++20 -O2 -I sdk/include tools/tests/entry_frame_test.cpp && ./a.exe
#include <cstdio>
#include <fstream>
#include <iterator>
#include <map>
#include <string>

#include <rex/system/entry_frame.h>
#include <rex/system/guest_back_chain.h>

using namespace rex::system;

static int failed = 0;
#define CHECK(x) \
  do { if (!(x)) { std::printf("FAILED line %d: %s\n", __LINE__, #x); ++failed; } } while (0)

static std::string Text(const char* path) {
  std::ifstream f(path, std::ios::binary);
  std::string s(std::istreambuf_iterator<char>(f), {}), out;
  for (char c : s) if (c != '\r') out += c;
  return out;
}

// A thread that starts at r1, whose function makes a frame of 'frame' bytes (stwu) and calls another with one of its own.
// The game's walk (LEGO's): from r1 up until a link of 0 or -1; true where it ended so without leaving the stack.
static bool WalkEnds(uint32_t r1, uint32_t base, uint32_t limit, int* links) {
  std::map<uint32_t, uint32_t> mem;
  const uint32_t first = r1 - 128, second = first - 96;
  mem[first] = r1;
  mem[second] = first;
  uint32_t sp = second;
  for (*links = 0; *links < 100; ++*links) {
    if (sp < limit || sp + 4 > base) return false;  // the guard page
    const uint32_t up = mem[sp];
    if (up == 0 || up == 0xFFFFFFFF) return true;
    sp = up;
  }
  return false;
}

int main() {
  const uint32_t limit = 0x70010000, base = 0x70050000;
  int links = 0;
  CHECK(!WalkEnds(base, base, limit, &links));  // as it was
  const uint32_t r1 = EntryFrame(base, base, limit);
  CHECK(r1 == base - 176 && (r1 & 15) == 0 && WalkEnds(r1, base, limit, &links) && links == 2);
  CHECK(r1 + 16 + 8 * 8 <= base);            // the homes of r3 to r10 in the caller's frame
  CHECK(kEntryFrameBytes < 240);              // over the KTHREAD's stack_kernel
  // Not a thread at its stack's top, or no stack.
  CHECK(EntryFrame(base - 16, base, limit) == 0 && EntryFrame(0, 0, 0) == 0 && EntryFrame(base, base, 0) == 0);
  CHECK(EntryFrame(limit, limit, base) == 0 && EntryFrame(base, base, base - 0x800) == 0 && EntryFrame(base + 4, base + 4, limit) == 0);
  CHECK(EntryFrame(base, base, base - 0x1000) == base - 176);

  // The logs' list of callers: the entry frame adds none.
  uint32_t out[8];
  std::map<uint32_t, uint32_t> mem;
  const uint32_t first = r1 - 128, second = first - 96;
  mem[second] = first; mem[first - 8] = 0x82001000; mem[first] = r1; mem[r1 - 8] = 0xBCBCBCBC;
  CHECK(WalkGuestBackChain(second, limit, base, [&](uint32_t a) { return mem[a]; }, out, 8) == 2 && out[0] == 0x82001000);

  // The thread's start: after the APCs, before anything reads its context, zeroed first, with its switch.
  const std::string x = Text("sdk/src/system/xthread.cpp");
  const size_t at = x.find("EntryFrame(ctx->r1.u32, stack_base_, stack_limit_)"), exec = x.find("void XThread::Execute() {");
  CHECK(at != std::string::npos && exec < at && x.find("DeliverAPCs();", exec) < at);
  CHECK(at < x.find("RexAppGuestThreadStarting(creation_params_", exec) && at < x.find("rex::ppc::CallGuest(func, *ctx, base)", exec));
  const size_t zero = x.find("std::memset(memory->TranslateVirtual(frame), 0, kEntryFrameBytes);", at), set = x.find("ctx->r1.u64 = frame;", at);
  CHECK(zero != std::string::npos && zero < set);
  CHECK(x.rfind("guest_thread_ && REXCVAR_GET(kernel_thread_entry_frame)", at) > exec);
  // The dispatcher's calls leave as much.
  CHECK(Text("sdk/src/system/function_dispatcher.cpp").find("ctx->r1.u64 -= 64 + 112;") != std::string::npos && kEntryFrameBytes == 64 + 112);

  if (!failed) std::printf("entry_frame_test: all passed\n");
  return failed != 0;
}
