// Port 2451 (fc4-nx, Steammaker212, 2026-12-30; its hw37 and hw38, reworked): shader objects the game copied itself, with no call the renderer
// hooks (XGRegisterVertexShader, XGRegisterPixelShader): found at their first draw. What of it is no guest memory's and no record's, so that
// tools/tests/adopted_shaders_test.cpp runs this file.
//
// A vertex shader the game's own D3DVertexShader_Bind has bound to a vertex layout has other bytes than the shader in the shader cache: every
// vertex fetch is patched (constant, format, offset, stride, swizzle) and the container's flag 0x40 is set. UnbindContainer takes both back, so
// the bound copy and the shader it was made from give the same hash.
#pragma once
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace renut::gpu::adopted_shaders {

constexpr uint32_t kBoundFlag = 0x40;
constexpr uint32_t kHeaderBytes = 0x24;  // d3d::ShaderContainer

inline uint32_t WordAt(const uint8_t *p) { return uint32_t(p[0]) << 24 | uint32_t(p[1]) << 16 | uint32_t(p[2]) << 8 | p[3]; }

// 'bytes': a vertex shader's container, 'size' of them (its virtual part, then its physical part). False: not one that can be read, untouched.
inline bool UnbindContainer(uint8_t *bytes, size_t size) {
  if (size < kHeaderBytes)
    return false;
  const uint32_t flags = WordAt(bytes), virtual_size = WordAt(bytes + 4), physical_size = WordAt(bytes + 8), shader_offset = WordAt(bytes + 0x18);
  if (virtual_size < kHeaderBytes || uint64_t(virtual_size) + physical_size > size)
    return false;
  uint32_t code_offset = 0;
  if ((flags & 0xFFFFFF00u) == 0x102A1100u) {
    if (uint64_t(shader_offset) + 4 > virtual_size)
      return false;
    code_offset = WordAt(bytes + shader_offset);
  } else if ((flags & 0xFFFFFF00u) != 0x102A0E00u) {
    return false;
  }
  if (code_offset >= physical_size)
    return false;
  uint8_t *const code = bytes + virtual_size + code_offset;
  const uint32_t words = (physical_size - code_offset) / 4;
  const auto word = [code](uint32_t i) { return WordAt(code + size_t(i) * 4); };
  uint32_t flow_end = words;  // the flow's instructions, three words a pair, up to the first instruction they name
  for (uint32_t at = 0; at + 3 <= flow_end; at += 3) {
    const uint32_t w0 = word(at), w1 = word(at + 1), w2 = word(at + 2);
    const uint32_t pair[2][2] = {{w0, w1 & 0xFFFF}, {w1 >> 16 | w2 << 16, w2 >> 16}};
    for (const auto &flow : pair) {
      const uint32_t opcode = flow[1] >> 12 & 0xF;
      if (!((opcode >= 1 && opcode <= 6) || opcode == 13 || opcode == 14))  // exec and its kinds
        continue;
      const uint32_t address = flow[0] & 0xFFF, count = flow[0] >> 12 & 7;
      if (!address)
        continue;
      flow_end = std::min(flow_end, address * 3);
      uint32_t sequence = flow[0] >> 16 & 0xFFF;
      for (uint32_t i = 0; i < count; ++i, sequence >>= 2) {
        const uint32_t instruction = (address + i) * 3;
        if (instruction + 3 > words)
          break;
        if ((sequence & 1) && (word(instruction) & 0x1F) == 0)  // a fetch, and a vertex's
          std::memset(code + size_t(instruction) * 4, 0, 12);
      }
    }
  }
  bytes[3] &= uint8_t(~kBoundFlag);
  return true;
}

// The shaders the cache has by the hash of their unbound containers.
class Originals {
public:
  bool New(uint64_t hash) { return seen_.insert(hash).second; }  // not noted yet
  void Note(uint64_t unbound, uint64_t hash) {
    const auto [it, made] = of_.try_emplace(unbound, hash);
    if (!made && it->second != hash)
      it->second = 0;  // (two shaders that differ in their fetches alone: neither)
  }
  uint64_t Find(uint64_t unbound) const {
    const auto it = of_.find(unbound);
    return it != of_.end() ? it->second : 0;
  }

private:
  std::unordered_set<uint64_t> seen_;
  std::unordered_map<uint64_t, uint64_t> of_;
};

// The addresses that were adopted: nothing says that the game has put something else there (another copy, or none), so their memory is looked
// at: a short look at each once a frame, all of one of them a frame.
class Watch {
public:
  struct Looks {
    uint64_t brief = 0, whole = 0;  // 0: no shader there
  };
  void Add(uint32_t va, bool pixel, Looks looks) {
    Remove(va);
    at_.push_back({va, pixel, looks});
  }
  void Remove(uint32_t va) {
    std::erase_if(at_, [va](const Place &p) { return p.va == va; });
  }
  bool empty() const { return at_.empty(); }
  size_t size() const { return at_.size(); }
  // brief(va, pixel), whole(va, pixel): a Looks member as it is now; gone(va): it is another now, and no longer watched.
  template <typename Brief, typename Whole, typename Gone>
  void Check(Brief brief, Whole whole, Gone gone) {
    if (at_.empty())
      return;
    turn_ = (turn_ + 1) % at_.size();
    std::vector<uint32_t> left;
    for (size_t i = 0; i < at_.size(); ++i) {
      const Place &p = at_[i];
      if (brief(p.va, p.pixel) != p.looks.brief || (i == turn_ && whole(p.va, p.pixel) != p.looks.whole))
        left.push_back(p.va);
    }
    for (const uint32_t va : left) {
      Remove(va);
      gone(va);
    }
  }

private:
  struct Place {
    uint32_t va;
    bool pixel;
    Looks looks;
  };
  std::vector<Place> at_;
  size_t turn_ = 0;
};

// An address where no shader was found is not asked again in the same frame (each of its draws would look).
class Asked {
public:
  bool Again(uint32_t va, uint64_t frame) {
    Look &l = of_[va * 2654435761u >> 28];
    if (l.va == va && l.frame == frame)
      return false;
    l = {va, frame};
    return true;
  }

private:
  struct Look {
    uint32_t va = 0;
    uint64_t frame = 0;
  };
  Look of_[16];
};

}  // namespace renut::gpu::adopted_shaders
