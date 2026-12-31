// Port 2352: ConvertedCopyHash (render/vertex_format.cpp) over random declarations. Built by converted_copy_hash_test.py.
#include <cstdio>
#include <cstring>
#include <map>
#include <random>
#include <vector>

#include "renut_engine/gpu/render/vertex_format.h"

using namespace renut::gpu;
static std::mt19937 rng(5);

// BuildDeclarationLayout's number of the host's input layout (d3d/hooks/shader.cpp).
static uint64_t LayoutHash(const HostVertexLayout &layout) {
  uint64_t hash = 0xCBF29CE484222325ull;
  const auto mix = [&hash](uint64_t v) { hash = (hash ^ v) * 0x100000001B3ull; };
  for (const plume::RenderInputElement &e : layout.input_elements)
    mix(e.location), mix(uint64_t(e.format)), mix(e.slotIndex), mix(e.alignedByteOffset);
  for (u32 s = 0; s < kMaxVertexStreams; ++s)
    mix(layout.streams[s].host_stride);
  return hash;
}
static std::vector<GuestVertexElement> Declaration() {
  // Formats of one to three words, each signed and not, a normalised and an integer one, in both byte orders and with four swizzles.
  static const u32 formats[] = {6, 7, 25, 26, 31, 32, 37, 57};
  static const u32 swizzles[] = {0x2C2000, 0x1A2000, 0x182800, 0x2A2000, 0x2B0000};
  std::vector<GuestVertexElement> v;
  for (u32 i = 0, n = 1 + rng() % 3; i < n; ++i) {
    GuestVertexElement e{};
    e.Stream = u16(rng() % 2);
    e.Offset = u16(rng() % 2 ? 0 : 4 * (rng() % 6));
    e.Type = formats[rng() % std::size(formats)] | (1 + rng() % 2) << 6 | (rng() % 4) << 8 | swizzles[rng() % std::size(swizzles)];
    e.Usage = i ? 5 : 0;  // POSITION0, TEXCOORD0, TEXCOORD1
    e.UsageIndex = u8(i ? i - 1 : 0);
    v.push_back(e);
  }
  return v;
}

int main() {
  constexpr u32 kStride = 48, kCount = 8;
  std::vector<u8> guest(kStride * kCount);
  for (u8 &b : guest)
    b = u8(rng());
  const auto converted = [&](const HostVertexLayout &layout) {
    std::vector<u8> out;
    for (u32 s = 0; s < 2; ++s) {
      const HostVertexStream &hs = layout.streams[s];
      const size_t at = out.size();
      out.resize(at + size_t(hs.host_stride) * kCount);
      if (hs.host_stride)
        ConvertVertices(hs.elements.data(), u32(hs.elements.size()), hs.host_stride, guest.data(), kStride, kCount, 2, out.data() + at);
    }
    return out;
  };
  struct Seen {
    uint64_t copy;
    std::vector<u8> vertices;
  };
  std::map<uint64_t, std::vector<Seen>> by_layout;
  std::map<uint64_t, uint64_t> of_copy;
  int shared_wrong = 0, wrong = 0, apart = 0, same = 0;
  for (int i = 0; i < 30000; ++i) {
    const auto elements = Declaration();
    const HostVertexLayout layout = BuildHostVertexLayout(elements.data(), u32(elements.size()));
    const uint64_t of = LayoutHash(layout), copy = ConvertedCopyHash(layout, of);
    if (copy != ConvertedCopyHash(BuildHostVertexLayout(elements.data(), u32(elements.size())), of))
      return std::puts("FAILED: another number for the same declaration"), 1;
    if (const auto [it, first] = of_copy.try_emplace(copy, of); !first && it->second != of)
      return std::puts("FAILED: one number for two host layouts"), 1;
    const auto vertices = converted(layout);
    auto &seen = by_layout[of];
    for (const Seen &s : seen) {
      const bool equal = s.vertices == vertices;
      shared_wrong += !equal;                  // by the layout's number alone (as before the port)
      wrong += !equal && s.copy == copy;       // by both
      apart += equal && s.copy != copy;
      same += equal && s.copy == copy;
    }
    if (seen.size() < 24)
      seen.push_back({copy, vertices});
  }
  std::printf("pairs of one host layout: %d converted differently (%d of them under one number), %d the same (%d under two)\n", shared_wrong,
              wrong, same + apart, apart);
  return wrong != 0 || shared_wrong < 10000 || same < 1000;
}
