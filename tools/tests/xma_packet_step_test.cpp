// Port 2392: the next packet of an XMA stream that a frame starts in (sdk/include/rex/audio/xma/packet_step.h). Buffers shared by one
// to four streams, packets without a frame start among them; each stream's walk must see its own packets only, all of them, over
// the buffers' ends too. The rule before the port (by_skip false) must fail the shared ones and be the same for one stream.
//   clang++ -std=c++20 -O2 -I sdk/include tools/tests/xma_packet_step_test.cpp && ./a.exe
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>
#include <random>
#include <string>
#include <vector>

#include <rex/audio/xma/packet_step.h>

using namespace rex::audio::xma;

static int failed = 0;
#define CHECK(x) \
  do { if (!(x)) { if (failed < 10) std::printf("FAILED line %d: %s\n", __LINE__, #x); ++failed; } } while (0)

static std::string Text(const char* path) {
  std::ifstream f(path, std::ios::binary);
  std::string s(std::istreambuf_iterator<char>(f), {}), out;
  for (char c : s) if (c != '\r') out += c;
  return out;
}

static void Header(uint8_t* p, uint32_t first_bit, uint32_t skip) {  // first_bit: from the packet's begin (32 on), 0: no frame start
  const uint32_t v = first_bit ? first_bit - 32 : 0x7FFF;
  p[0] = uint8_t(3 << 2 | v >> 13);
  p[1] = uint8_t(v >> 5);
  p[2] = uint8_t((v & 31) << 3 | 1);
  p[3] = uint8_t(skip);
}

struct Lay { std::vector<uint8_t> bytes; std::vector<int> owner; std::vector<uint32_t> first; uint32_t per_buffer; };
static Lay Make(std::mt19937& rng, int streams, uint32_t packets, uint32_t buffers) {
  Lay l;
  l.per_buffer = packets;
  const uint32_t all = packets * buffers;
  l.bytes.assign(size_t(all) * 2048, 0xAA);
  l.owner.resize(all);
  l.first.resize(all);
  for (uint32_t i = 0; i < all; ++i) {
    l.owner[i] = int(rng() % streams);
    l.first[i] = rng() % 4 == 0 ? 0 : 32 + rng() % (16384 - 32);
  }
  for (uint32_t i = 0; i < all; ++i) {
    uint32_t next = i + 1;
    while (next < all && l.owner[next] != l.owner[i]) ++next;
    uint32_t skip = std::min<uint32_t>(next - i - 1, 0xFE);
    if (l.first[i] == 0 && next == i + 1 && rng() % 5 == 0) skip = 0xFF;  // no skip count: the one behind it
    Header(l.bytes.data() + size_t(i) * 2048, l.first[i], skip);
  }
  return l;
}

// The packets of 'stream' with a frame start, as the decoder's AdvanceInputPacket finds them, from its first packet on.
static bool Walk(const Lay& l, int stream, bool by_skip) {
  const uint32_t all = uint32_t(l.owner.size()), n = l.per_buffer;
  std::vector<uint32_t> want, got;
  uint32_t start = all;
  for (uint32_t i = 0; i < all; ++i) {
    if (l.owner[i] != stream) continue;
    if (start == all) start = i;
    if (l.first[i]) want.push_back(i);
  }
  if (start == all) return true;
  uint32_t buffer = start / n, packet = start % n;
  while (buffer * n < all) {
    if (packet >= n) { packet -= n; ++buffer; continue; }
    const uint8_t* const b = l.bytes.data() + size_t(buffer) * n * 2048;
    const FrameStart f = NextFrameStart(b, packet, n, by_skip);
    if (f.bit == UINT32_MAX) { packet = f.carry; ++buffer; continue; }
    const uint32_t at = f.bit / 16384;
    if (f.bit % 16384 != l.first[buffer * n + at]) return false;
    got.push_back(buffer * n + at);
    packet = at + PacketsToNext(b + size_t(at) * 2048);
  }
  // (past the stream's last packet the skip count says nothing: what is found after it does not count)
  if (got.size() > want.size()) got.resize(want.size());
  return got == want;
}

int main() {
  uint8_t p[2048 * 4] = {};
  Header(p, 32, 1);
  CHECK(PacketsToNext(p) == 2 && NextFrameStart(p, 0, 4, true).bit == 32);
  Header(p, 0, 0xFF);
  CHECK(PacketsToNext(p) == 1);
  Header(p, 0, 2);
  Header(p + 2048, 100, 0);
  Header(p + 4096, 100, 0);
  Header(p + 6144, 16383, 0);
  CHECK(NextFrameStart(p, 0, 4, true).bit == 3 * 16384 + 16383);   // its own, three on; a start in the last bit counts
  CHECK(NextFrameStart(p, 0, 4, false).bit == 16384 + 100);        // before: the next one, another stream's
  Header(p, 0, 9);
  FrameStart f = NextFrameStart(p, 0, 4, true);
  CHECK(f.bit == UINT32_MAX && f.carry == 6);                      // over the end: six into the next buffer
  Header(p + 6144, 0, 0);
  f = NextFrameStart(p, 3, 4, false);
  CHECK(f.bit == UINT32_MAX && f.carry == 0);
  f = NextFrameStart(p, 4, 4, true);
  CHECK(f.bit == UINT32_MAX && f.carry == 0);
  f = NextFrameStart(nullptr, 0, 0, true);                          // an empty buffer is not read
  CHECK(f.bit == UINT32_MAX && f.carry == 0);

  std::mt19937 rng(2392);
  int before_wrong = 0;
  for (int round = 0; round < 60; ++round) {
    const int streams = 1 + round % 4;
    const Lay l = Make(rng, streams, 8 + rng() % 60, 3);
    for (int s = 0; s < streams; ++s) {
      CHECK(Walk(l, s, true));
      if (streams == 1) CHECK(Walk(l, s, false));   // one stream: nothing changes
      else before_wrong += !Walk(l, s, false);
    }
  }
  CHECK(before_wrong > 100);

  // The decoder uses it, and carries what is left of a skip into the other buffer.
  const std::string x = Text("sdk/src/audio/xma_context.cpp");
  const size_t adv = x.find("void XmaContext::AdvanceInputPacket(");
  CHECK(x.find("xma::NextFrameStart(buffer, next_packet_index, current_input_packet_count, by_skip)") < adv);
  CHECK(x.find("next_packet_index, count, &carry)", adv) < x.find("next_packet_index = carry;", adv));
  CHECK(x.find("next_packet_index = 0;") == std::string::npos);

  if (!failed) std::printf("xma_packet_step_test: all passed\n");
  return failed != 0;
}
