// Port 2322 (TD-nx's finding): app/src/renut_engine/gpu/render/own_shader_rule.h. Objects as XGRegisterPixelShader and
// XGRegisterVertexShader leave them are known, anything else in guest memory is not; and a model of the hooks: a game that lays
// its objects out itself, puts another shader's microcode into an object and frees objects, draws with the right shader every time.
//
// clang++ -std=c++20 -O2 -static tools/tests/own_shader_rule_test.cpp
#include "../../app/src/renut_engine/gpu/render/own_shader_rule.h"

#include <cstdio>
#include <cstring>
#include <map>
#include <random>
#include <vector>

using namespace renut::gpu;

namespace {
int bad = 0;
void Check(bool ok, const char *what) {
  if (!ok && ++bad < 12)
    std::printf("FAIL: %s\n", what);
}
constexpr OwnShaderLayout kVertex{6, 0x20, 0x368}, kPixel{7, 0x18, 0x28};
constexpr uint32_t kLeast = 0x24;
struct Object {
  std::vector<uint8_t> bytes = std::vector<uint8_t>(0x400);
  void Put(uint32_t at, uint32_t v) {
    for (int i = 0; i < 4; ++i)
      bytes[at + i] = uint8_t(v >> (24 - 8 * i));
  }
  void Lay(bool pixel, uint32_t physical, uint32_t virtual_size = 0x120, uint32_t physical_size = 0x90) {
    const OwnShaderLayout &l = pixel ? kPixel : kVertex;
    Put(0, l.type);
    Put(4, 1);
    Put(0x14, 0xFFFF0000u);
    Put(l.physical, physical);
    Put(l.container, pixel ? 0x102A1100u : 0x102A1101u);
    Put(l.container + 4, virtual_size);
    Put(l.container + 8, physical_size);
  }
  uint32_t Ask(bool pixel) const { return OwnShaderPhysical(bytes.data(), pixel ? kPixel : kVertex, pixel, kLeast); }
};
}  // namespace

int main() {
  for (const bool pixel : {false, true}) {
    const OwnShaderLayout &l = pixel ? kPixel : kVertex;
    Object o;
    o.Lay(pixel, 0xA1234560u);
    Check(o.Ask(pixel) == 0xA1234560u, "an object as XGRegister*Shader leaves it");
    Check(o.Ask(!pixel) == 0, "not one of the other kind");
    for (const uint32_t maker : {0x102A0E00u, 0x102A1000u, 0x102A1100u}) {
      o.Put(l.container, maker | !pixel);
      Check(o.Ask(pixel) != 0, "each maker's containers");
      o.Put(l.container, maker | pixel);
      Check(o.Ask(pixel) == 0, "a container of the other kind");
    }
    const auto with = [&](uint32_t at, uint32_t v) { Object x; x.Lay(pixel, 0xA1234560u); x.Put(at, v); return x.Ask(pixel); };
    Check(with(0, l.type | 0x00400000u) != 0, "Common's other bits do not count");
    Check(with(0, 5) == 0 && with(0, 0) == 0, "another resource");
    Check(with(l.physical, 0) == 0 && with(l.physical, 0xA1234561u) == 0, "no address of microcode");
    Check(with(l.container, 0x102B1100u | !pixel) == 0, "no container");
    Check(with(l.container + 4, 0x23) == 0 && with(l.container + 4, 0x24) != 0, "a virtual part shorter than its header");
    Check(with(l.container + 4, 0x10000) != 0 && with(l.container + 4, 0x10001) == 0, "a virtual part too long");
    Check(with(l.container + 8, 0) == 0 && with(l.container + 8, 0x100000) != 0 && with(l.container + 8, 0x100001) == 0, "a physical part's size");
    Check(OwnShaderBytes(l) == l.container + 12, "the bytes read");
  }
  std::mt19937 rng(7);
  uint32_t taken = 0;
  for (int i = 0; i < 200000; ++i) {  // garbage: never taken for an object
    Object o;
    for (uint32_t at : {0u, 0x18u, 0x20u, 0x28u, 0x2Cu, 0x30u, 0x368u, 0x36Cu, 0x370u})
      o.Put(at, rng());
    taken += o.Ask(true) != 0 || o.Ask(false) != 0;
  }
  Check(taken == 0, "garbage taken for a shader object");

  // The hooks: what is registered (g_in_place: address -> physical), by the first draw nobody knew and by every draw from then on.
  for (const bool looks_again : {true, false}) {
    std::map<uint32_t, Object> memory;
    std::map<uint32_t, uint32_t> registered;
    bool seen = false;
    uint32_t wrong = 0, lost = 0;
    for (int n = 0; n < 50000; ++n) {
      const uint32_t va = 0x40000000u + (rng() % 40) * 0x400;
      const uint32_t what = rng() % 100;
      if (what < 3)
        memory[va].Lay(true, 0xA0000000u + (rng() % 500) * 0x100);  // laid out, or other microcode for it
      else if (what < 4 && memory.count(va)) {
        memory.erase(va);  // D3DResource_Destroy
        registered.erase(va);
      }
      const auto it = memory.find(va);
      if (it == memory.end())
        continue;
      const uint32_t now = it->second.Ask(true);
      const auto known = registered.find(va);
      if (seen && (known == registered.end() || (looks_again && known->second != now)))
        registered[va] = now;  // TakeOwnShaders
      const auto drawn = registered.find(va);
      if (drawn == registered.end()) {
        ++lost;
        seen = seen || now != 0;  // NoteUnknownShader
      } else
        wrong += drawn->second != now;
    }
    if (looks_again)
      Check(wrong == 0 && lost == 1, "every draw but the first has the shader its object holds");
    else
      Check(wrong > 0, "(planted: an object looked at once only is found out by the model)");
  }
  std::printf("own_shader_rule_test: %s\n", bad ? "FAILED" : "all hold");
  return bad != 0;
}
