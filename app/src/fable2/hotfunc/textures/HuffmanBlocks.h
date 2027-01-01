// fable2-nx (2027-01-01): the block loops of Fable II's two texture decoders (82B8C1C8: DXT1 colour; 82B8D010: alpha as DXT3, DXT5 or bytes),
// written from what they compute. No guest types in here: tools/tests/texture_decoder_test.cpp runs them on the PC against the original's steps.
//
// The stream is 32-bit words, bits taken from the low end. Every value is a Huffman code; the game walks its tree from the root a bit at a
// time: a word fetched and shifted for each bit and a 12-byte node for each step (six bits a symbol, seven symbols a block). Here the first
// kBits bits look the symbol up in a table made from the same tree; longer codes go on from the node they reached.
#pragma once

#include <cstdint>
#include <cstring>

namespace fable2::textures {

inline uint32_t Load32(const uint8_t* p) {
  uint32_t v;
  std::memcpy(&v, p, 4);
  return __builtin_bswap32(v);
}
inline uint32_t Load16(const uint8_t* p) {
  uint16_t v;
  std::memcpy(&v, p, 2);
  return __builtin_bswap16(v);
}
inline void Store16(uint8_t* p, uint32_t v) {
  const uint16_t raw = __builtin_bswap16(uint16_t(v));
  std::memcpy(p, &raw, 2);
}
inline int32_t Clamp(int32_t v, int32_t top) { return v < 0 ? 0 : v > top ? top : v; }

// A tree as the game builds it: nodes of 12 bytes (+0 a leaf: not 0; +8 the leaf's symbol, or the child for bit 0; +10 the child for bit 1)
// and symbols of 16 bytes (+0 the value).
struct Tree {
  const uint8_t* nodes;
  const uint8_t* symbols;
  uint32_t root;
  const uint8_t* Node(uint32_t n) const { return nodes + n * 12; }
  uint32_t Value(const uint8_t* leaf) const { return Load32(symbols + Load16(leaf + 8) * 16); }
};

constexpr uint32_t kBits = 9;
struct Table {
  // A leaf: value << 8 | the code's length. Else kDeeper | node << 8 | kBits. (Values are under 2^23: symbol numbers.)
  static constexpr uint32_t kDeeper = 0x80000000u;
  uint32_t entry[1u << kBits];
  Tree tree;

  void Make(const Tree& t) {
    tree = t;
    struct Open { uint32_t node, code, length; };
    Open open[kBits + 2];
    uint32_t n = 0;
    open[n++] = {t.root, 0, 0};
    while (n) {
      const Open o = open[--n];
      const uint8_t* const node = t.Node(o.node);
      uint32_t value;
      if (node[0])
        value = t.Value(node) << 8 | o.length;
      else if (o.length == kBits)
        value = kDeeper | o.node << 8 | kBits;
      else {
        open[n++] = {Load16(node + 8), o.code, o.length + 1};
        open[n++] = {Load16(node + 10), o.code | 1u << o.length, o.length + 1};
        continue;
      }
      for (uint32_t k = o.code; k < (1u << kBits); k += 1u << o.length)
        entry[k] = value;
    }
  }
};

// The stream from a bit position on. It reads a word ahead only while that word lies in the page it has read from already: the word after
// the stream's last one may be anything.
class Bits {
 public:
  Bits(const uint8_t* stream, uint32_t position) : next_(stream + (position >> 5) * 4) {
    const uint32_t used = position & 31;
    if (used) {
      Word();
      buffer_ >>= used;
      count_ -= used;
    }
  }
  uint32_t Take(uint32_t n) {  // n up to 16
    if (count_ < n)
      Word();
    const uint32_t v = uint32_t(buffer_) & ((1u << n) - 1);
    Drop(n);
    return v;
  }
  uint32_t Symbol(const Table& t) {
    if (count_ < kBits) [[unlikely]] {
      if ((reinterpret_cast<uintptr_t>(next_) & 4095) == 0) [[unlikely]]
        return Walk(t.tree, t.tree.root);
      Word();
    }
    const uint32_t e = t.entry[uint32_t(buffer_) & ((1u << kBits) - 1)];
    Drop(e & 0xFF);
    if (!(e & Table::kDeeper)) [[likely]]
      return e >> 8;
    return Walk(t.tree, (e & ~Table::kDeeper) >> 8);
  }
  uint32_t Symbol(const Tree& t) { return Walk(t, t.root); }

 private:
  void Word() {
    buffer_ |= uint64_t(Load32(next_)) << count_;
    next_ += 4;
    count_ += 32;
  }
  void Drop(uint32_t n) {
    buffer_ >>= n;
    count_ -= n;
  }
  uint32_t Walk(const Tree& t, uint32_t n) {
    const uint8_t* node = t.Node(n);
    while (!node[0]) {
      if (!count_)
        Word();
      node = t.Node(Load16(node + 8 + 2 * (uint32_t(buffer_) & 1)));
      Drop(1);
    }
    return t.Value(node);
  }
  const uint8_t* next_;
  uint64_t buffer_ = 0;
  uint32_t count_ = 0;
};

// 82B8C1C8's blocks. 'types' (62 entries) and 'deltas' (122) are the game's tables: {kind, dx, dy} and {dr, dg, db}, big-endian words.
// Row(y) is called after each row of blocks.
template <class T, class Row>
void ColourBlocks(Bits bits, const T& type, const T& delta, const T& index, const uint8_t* types, const uint8_t* deltas, uint8_t* out,
                  int32_t columns, int32_t rows, int32_t block, int32_t pitch, Row&& row) {
  const auto moved = [&](uint32_t c) {
    const uint8_t* const d = deltas + bits.Symbol(delta) * 12;
    const int32_t r = Clamp(int32_t(c >> 11 & 31) + int32_t(Load32(d)), 31);
    const int32_t g = Clamp(int32_t(c >> 5 & 63) + int32_t(Load32(d + 4)), 63);
    const int32_t b = Clamp(int32_t(c & 31) + int32_t(Load32(d + 8)), 31);
    return uint32_t(r << 11 | g << 5 | b);
  };
  for (int32_t y = 0; y < rows; ++y) {
    uint8_t* p = out + intptr_t(y) * pitch;
    for (int32_t x = 0; x < columns; ++x, p += block) {
      const uint8_t* const t = types + bits.Symbol(type) * 12;
      const uint32_t kind = Load32(t);
      uint32_t c0, c1;
      if (kind == 4) {
        c0 = bits.Take(16);
        c1 = bits.Take(16);
      } else {
        const uint8_t* const from = p + intptr_t(int32_t(Load32(t + 4))) * block + intptr_t(int32_t(Load32(t + 8))) * pitch;
        c0 = Load16(from);
        c1 = Load16(from + 2);
        if (kind == 1 || kind == 3)
          c0 = moved(c0);
        if (kind == 2 || kind == 3)
          c1 = moved(c1);
        if (c0 < c1) {
          const uint32_t c = c0;
          c0 = c1;
          c1 = c;
        }
      }
      Store16(p, c0);
      Store16(p + 2, c1);
      if (c0 == c1) {
        std::memset(p + 4, 0, 4);
        continue;
      }
      const uint32_t v0 = bits.Symbol(index), v1 = bits.Symbol(index), v2 = bits.Symbol(index), v3 = bits.Symbol(index);
      p[4] = uint8_t((v1 & 0xF0) | (v0 >> 4 & 0x0F));
      p[5] = uint8_t((v1 & 0x0F) << 4 | (v0 & 0x0F));
      p[6] = uint8_t((v3 & 0xF0) | (v2 >> 4 & 0x0F));
      p[7] = uint8_t((v3 & 0x0F) << 4 | (v2 & 0x0F));
    }
    row(y);
  }
}

// 82B8D010's tables (made once by 82B8BEA0).
struct AlphaTables {
  const uint8_t* from4;   // 0x834C? +8048: 16 levels to a byte
  const uint8_t* from6;   // +7952: 64 levels to a byte
  const uint8_t* to4;     // +7696: a byte to 16 levels
};

// The eight levels of a block: the two ends and DXT5's six steps between them (the game's rounding).
inline void Levels(int32_t a, int32_t b, uint8_t (&level)[8]) {
  level[0] = uint8_t(a);
  level[1] = uint8_t(b);
  for (int32_t k = 1; k < 7; ++k)
    level[k + 1] = uint8_t(((7 - k) * a + k * b + 3) / 7);
}

// 82B8D010's blocks. mode 1: DXT3's alpha half; 2: DXT5's; 3: a byte a pixel ('block' bytes from one to the next).
template <class T, class Row>
void AlphaBlocks(Bits bits, bool four_bit_values, const T& run_tree, const T& middle, const T& spread, const T& pairs, const AlphaTables& tables,
                 uint8_t* out, int32_t mode, int32_t columns, int32_t rows, int32_t block, int32_t pitch, Row&& row) {
  int32_t run = 0;
  uint32_t type = ~0u;
  uint8_t value = 0;
  const auto pixels = [&](uint8_t* at, uint8_t v) {
    for (int32_t y = 0; y < 4; ++y)
      for (int32_t x = 0; x < 4; ++x)
        at[intptr_t(y) * pitch + intptr_t(x) * block] = v;
  };
  for (int32_t y = 0; y < rows; ++y) {
    for (int32_t x = 0; x < columns; ++x, --run) {
      if (run <= 0) {
        const uint32_t s = bits.Symbol(run_tree);
        const uint32_t extra = s & 7;
        type = s >> 3;
        value = 0;
        run = int32_t((1u << extra) + (extra ? bits.Take(extra) : 0));
        if (type == 2) {
          if (four_bit_values) {
            const uint32_t v = bits.Take(4);
            value = mode == 1 ? uint8_t(v << 4 | v) : tables.from4[v];
          } else {
            const uint32_t v = bits.Take(8);
            value = mode == 1 ? tables.to4[v] : uint8_t(v);
          }
        }
      }
      const intptr_t at = intptr_t(y) * pitch + intptr_t(x) * block;
      uint8_t* const p = out + at;
      uint8_t* const q = out + at * 4;  // mode 3: blocks of 4x4 pixels
      if (type < 2) {
        const uint8_t v = type ? 255 : 0;
        if (mode > 2)
          pixels(q, v);
        else
          std::memset(p, v, 8);
      } else if (type == 2) {
        if (mode == 1)
          std::memset(p, value, 8);
        else if (mode == 2) {  // (the last byte stays as it is)
          p[0] = p[1] = value;
          std::memset(p + 2, 0, 5);
        } else
          pixels(q, value);
      } else {
        const int32_t m = int32_t(bits.Symbol(middle)), d = int32_t(bits.Symbol(spread));
        const int32_t a = tables.from6[Clamp(m + d, 63)], b = tables.from6[Clamp(m - d, 63)];
        uint32_t index[4] = {};  // a column of the block: three bits a pixel, the first row lowest
        for (uint32_t c = 0; c < 4; ++c) {
          const uint32_t s = bits.Symbol(pairs);
          index[c] = (s & 63) | (bits.Symbol(pairs) & 63) << 6;
        }
        if (mode == 2) {
          uint64_t all = 0;  // pixel (row, column) at bit 3 * (4 * row + column)... the game numbers them column by column
          for (uint32_t c = 0; c < 4; ++c)
            all |= uint64_t(index[c]) << (12 * c);
          p[0] = uint8_t(b);
          p[1] = uint8_t(a);
          const uint8_t i[6] = {uint8_t(all), uint8_t(all >> 8), uint8_t(all >> 16), uint8_t(all >> 24), uint8_t(all >> 32), uint8_t(all >> 40)};
          p[2] = i[1], p[3] = i[0], p[4] = i[3], p[5] = i[2], p[6] = i[5], p[7] = i[4];
        } else {
          uint8_t level[8];
          Levels(a, b, level);
          if (mode == 1) {
            for (uint32_t c = 0; c < 4; ++c) {
              const uint32_t v = index[c];
              const uint8_t n0 = tables.to4[level[v & 7]], n1 = tables.to4[level[v >> 3 & 7]];
              const uint8_t n2 = tables.to4[level[v >> 6 & 7]], n3 = tables.to4[level[v >> 9 & 7]];
              p[2 * c] = uint8_t(n1 << 4 | n0);
              p[2 * c + 1] = uint8_t(n3 << 4 | n2);
            }
          } else {
            for (uint32_t c = 0; c < 4; ++c)
              for (uint32_t k = 0; k < 4; ++k)
                q[intptr_t(c) * pitch + intptr_t(k) * block] = level[index[c] >> (3 * k) & 7];
          }
        }
      }
    }
    row(y);
  }
}

}  // namespace fable2::textures
