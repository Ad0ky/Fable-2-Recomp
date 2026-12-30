// Port 2166: position_program.h and view_box.h against a plain interpreter of the shader's microcode.
//   clang++ -std=c++20 -O2 -I app/src tools/tests/position_program_test.cpp -static -o t && t [FOLDER of containers...]
// Without a folder: programs assembled here. With one: every vertex shader in it that has a position program. For each, random constants and
// boxes: the clip position of random points of the box, by the interpreter (every instruction of the shader up to the position, the hardware's
// way), must be outside each side that SidesPast says the box is past; and the linear map itself must give the interpreter's position.
#include "renut_engine/gpu/render/view_box.h"

#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <random>
#include <string>

using namespace renut::gpu;
using position_program::Program;
using u32 = uint32_t;

static int g_failed = 0;
static int g_rows = 0, g_rows_differ = 0;  // banjo-nx (2026-12-30): boxes asked by Program::rows, and answers unlike the program's
#define CHECK(x) do { if (!(x)) { std::printf("FAILED line %d: %s\n", __LINE__, #x); ++g_failed; } } while (0)

static u32 Rd(const uint8_t *p) { return position_program::detail::Word(p); }

// ---- The interpreter: its own reading of the containers and the instructions, one vertex at a time.
struct Machine {
  float c[256][4], r[64][4], position[4];
  bool b[256];
  float ps = 0;
  bool p0 = false, exported = false, exported_z = false;
  std::vector<u32> code, elements;
  struct Fixed { u32 reg; float v[4]; };
  std::vector<Fixed> fixed;
  float attribute[256][4];  // by usage << 4 | index

  bool Load(const uint8_t *d, size_t size) {
    const bool old = (Rd(d) >> 8 & 0xFF) == 0x0E;
    const u32 virt = Rd(d + 4), phys = Rd(d + 8), defs = Rd(d + (old ? 12 : 20)), info = Rd(d + (old ? 20 : 24));
    if (size_t(virt) + phys > size)
      return false;
    const u32 at = old ? 0 : Rd(d + info);
    for (u32 i = at; i + 4 <= phys; i += 4)
      code.push_back(Rd(d + virt + i));
    const uint8_t *e = d + info + (old ? 40 : 36) + Rd(d + info + 24) * 4;
    for (u32 i = 0; i < Rd(d + info + 28); ++i)
      elements.push_back(Rd(e + i * 4));
    if (defs) {
      const uint8_t *q = d + defs + (old ? 24 : 20);
      while (Rd(q)) {
        const u32 head = Rd(q);
        const u32 words = head & 0xFFFF, reg = old ? ((head >> 16) - 0x300) / 16 : head >> 16;
        const bool is_float = !old || ((head >> 16) >= 0x300 && (head >> 16) < 0x1300 && !((head >> 16) & 15));
        const uint8_t *from = old ? q + 4 : d + virt + Rd(q + 4);
        for (u32 i = 0; is_float && i < words / 4; ++i) {
          Fixed f{reg + i, {}};
          for (u32 k = 0; k < 4; ++k) {
            const u32 v = Rd(from + i * 16 + k * 4);
            std::memcpy(&f.v[k], &v, 4);
          }
          if (f.reg < 256)
            fixed.push_back(f);
        }
        q += old ? 4 + words * 4 : 8;
      }
    }
    return true;
  }
  static float Mul(float a, float b) { return a == 0.0f || b == 0.0f ? 0.0f : a * b; }
  void Run() {
    std::memset(r, 0, sizeof(r));
    r[0][0] = 1234.0f;  // (the vertex's index: port 2185)
    exported = false;
    u32 done = 0;
    size_t end = code.size();
    for (size_t at = 0; at + 3 <= end; at += 3) {  // (all of it: the position may be written again)
      const uint64_t bits[2] = {code[at] | uint64_t(code[at + 1] & 0xFFFF) << 32, (code[at + 1] >> 16) | uint64_t(code[at + 2]) << 16};
      for (const uint64_t cf : bits) {
        const u32 op = u32(cf >> 44) & 15;
        if (!((op >= 1 && op <= 6) || op == 13 || op == 14))
          continue;
        const u32 address = u32(cf) & 0xFFF, count = u32(cf >> 12) & 7;
        if (address)
          end = std::min<size_t>(end, size_t(address) * 3);
        if ((op == 3 || op == 4 || op == 13 || op == 14) && b[u32(cf >> 34) & 255] != ((cf >> 42 & 1) != 0))
          continue;
        if ((op == 5 || op == 6) && p0 != ((cf >> 42 & 1) != 0))
          continue;
        for (u32 i = 0; i < count && size_t(address + i) * 3 + 3 <= code.size(); ++i) {
          const u32 *w = &code[size_t(address + i) * 3];
          if ((cf >> (16 + i * 2)) & 1)
            FetchOne(w, address + i);
          else
            AluOne(w, done);
        }
      }
    }
    exported = (done & 0xB) == 0xB;
    exported_z = done & 4;
  }
  void FetchOne(const u32 *w, u32 address) {
    if ((w[0] & 31) != 0)
      return;  // (textures: 0; no shader with one in its position has a program)
    if ((w[1] >> 31) && p0 != ((w[2] >> 31) != 0))
      return;
    const float *from = nullptr;
    for (const u32 e : elements)
      if ((e & 0xFFF) == address)
        from = attribute[(e >> 12 & 15) << 4 | (e >> 16 & 15)];
    if (!from)
      return;
    for (u32 i = 0; i < 4; ++i) {
      const u32 s = (w[1] >> (i * 3)) & 7;
      if (s < 6)
        r[(w[0] >> 12) & 63][i] = s < 4 ? from[s] : s == 5 ? 1.0f : 0.0f;
    }
  }
  float Read(u32 reg, bool temp, u32 lane, bool negate, bool absolute) const {
    float v = temp ? r[reg & 63][lane] : c[reg & 255][lane];
    if (temp ? (reg & 0x80) != 0 : absolute)
      v = std::fabs(v);
    return negate ? -v : v;
  }
  void AluOne(const u32 *w, u32 &done) {
    if ((w[1] >> 28 & 1) && p0 != ((w[1] >> 27 & 1) != 0))
      return;
    const bool absolute = w[0] >> 7 & 1, exports = w[0] >> 15 & 1;
    const u32 vm = w[0] >> 16 & 15, sm = w[0] >> 20 & 15, vector = w[2] >> 24 & 31, scalar = w[0] >> 26;
    const auto in = [&](u32 k, u32 lane) {  // operand 1, 2 or 3
      const u32 shift = (3 - k) * 8, swizzle = w[1] >> shift & 255;
      return Read(w[2] >> shift & 255, w[2] >> (32 - k) & 1, ((swizzle >> (lane * 2)) + lane) & 3, w[1] >> (27 - k) & 1, absolute);
    };
    float v[4] = {}, before_ps = ps;
    for (u32 i = 0; i < 4; ++i) {
      const float a = in(1, i), bb = in(2, i), cc = in(3, i);
      switch (vector) {
      case 0: v[i] = a + bb; break;
      case 1: v[i] = Mul(a, bb); break;
      case 2: case 29: v[i] = a >= bb ? a : bb; break;
      case 3: v[i] = a < bb ? a : bb; break;
      case 4: v[i] = a == bb; break;
      case 5: v[i] = a > bb; break;
      case 6: v[i] = a >= bb; break;
      case 7: v[i] = a != bb; break;
      case 8: v[i] = a - std::floor(a); break;
      case 9: v[i] = std::trunc(a); break;
      case 10: v[i] = std::floor(a); break;
      case 11: v[i] = Mul(a, bb) + cc; break;
      case 12: v[i] = a == 0 ? bb : cc; break;
      case 13: v[i] = a >= 0 ? bb : cc; break;
      case 14: v[i] = a > 0 ? bb : cc; break;
      case 15: v[i] = Mul(in(1, 0), in(2, 0)) + Mul(in(1, 1), in(2, 1)) + Mul(in(1, 2), in(2, 2)) + Mul(in(1, 3), in(2, 3)); break;
      case 16: v[i] = Mul(in(1, 0), in(2, 0)) + Mul(in(1, 1), in(2, 1)) + Mul(in(1, 2), in(2, 2)); break;
      case 17: v[i] = Mul(in(1, 0), in(2, 0)) + Mul(in(1, 1), in(2, 1)) + in(3, 0); break;
      default: v[i] = 0; break;
      }
      if (w[0] >> 24 & 1)
        v[i] = std::fmin(std::fmax(v[i], 0.0f), 1.0f);
    }
    if (scalar != 50) {
      const u32 sw = w[1] & 255, reg = w[2] & 255;
      const bool temp = w[2] >> 29 & 1, negate = w[1] >> 24 & 1;
      float a = Read(reg, temp, ((sw >> 6) + 3) & 3, negate, absolute), bb = Read(reg, temp, sw & 3, negate, absolute);
      if (scalar >= 42 && scalar <= 47) {
        a = Read(reg, false, ((sw >> 6) + 3) & 3, negate, absolute);
        bb = Read(((scalar & 1) | (u32(temp) << 1) | (sw & 0x3C)) | (absolute ? 0x80 : 0), true, sw & 3, negate, false);
      }
      float s = 0;
      switch (scalar) {
      case 0: case 44: case 45: s = a + bb; break;
      case 1: s = a + before_ps; break;
      case 2: case 42: case 43: s = Mul(a, bb); break;
      case 3: s = Mul(a, before_ps); break;
      case 5: case 23: case 24: s = a >= bb ? a : bb; break;
      case 6: s = a < bb ? a : bb; break;
      case 7: s = a == 0; break;
      case 8: s = a > 0; break;
      case 9: s = a >= 0; break;
      case 10: s = a != 0; break;
      case 11: s = a - std::floor(a); break;
      case 12: s = std::trunc(a); break;
      case 13: s = std::floor(a); break;
      case 19: s = 1.0f / a; break;
      case 22: s = 1.0f / std::sqrt(a); break;
      case 25: case 46: case 47: s = a - bb; break;
      case 26: s = a - before_ps; break;
      case 40: s = std::sqrt(a); break;
      default: s = 0; break;
      }
      if (w[0] >> 25 & 1)
        s = std::fmin(std::fmax(s, 0.0f), 1.0f);
      ps = s;
    }
    float *vd = exports ? ((w[0] & 63) == 62 ? position : nullptr) : r[w[0] & 63];
    float *sd = exports ? vd : r[w[0] >> 8 & 63];
    for (u32 i = 0; i < 4; ++i) {
      if (vd && (vm >> i & 1))
        vd[i] = v[i];
      if (sd && (sm >> i & 1))
        sd[i] = ps;
    }
    if (exports && vd)
      done |= vm | sm;
  }
};

static std::mt19937 g_random(12345);
static float Any(float most) { return std::uniform_real_distribution<float>(-most, most)(g_random); }

// banjo-nx (2026-12-30): boxes that lie at a side to within some roundings, for the programs that are rows. Two of a million boxes of a game lie there;
// here one of a side's constants is moved until the box does. How far a box is past a side is told in roundings of the sum of the sizes (a part in
// 2^24): what the margin counts. The rows may never say 'past' where the program does not, nor where the shader's own arithmetic keeps a
// vertex; and the margin has to be a good deal more than the most that arithmetic was ever off.
struct Edge {
  int boxes = 0, bolder = 0, timid = 0, wrong = 0;
  double least = 1e9;  // the least a box was past a side when the rows said so
  double off = -1e9;   // the most a box was past a side and the shader's arithmetic had a vertex inside
} static g_edge;
static void AtTheEdge(const Program &p, Machine &m, int rounds) {
  const auto movable = [&](u32 reg) {
    for (const auto &f : m.fixed)
      if (f.reg == reg)
        return false;
    return true;
  };
  for (int round = 0; round < rounds; ++round) {
    const float scale = round % 3 == 0 ? 1.0f : round % 3 == 1 ? 30.0f : 1000.0f;
    for (u32 r = 0; r < 256; ++r)
      for (u32 k = 0; k < 4; ++k)
        m.c[r][k] = Any(k == 3 ? scale : 2.0f);
    for (const auto &f : m.fixed)
      std::memcpy(m.c[f.reg], f.v, 16);
    view_box::Box box;
    for (u32 k = 0; k < 3; ++k) {
      box.center[k] = Any(scale);
      box.extent[k] = round % 7 == 0 ? 0.0f : std::fabs(Any(scale * 0.1f));
    }
    const u32 side = u32(round) % (p.has_z ? 7 : 5), row = side == 5 ? 3 : 2;  // (the row of w is in every side but z's own)
    if (!movable(p.row[row]))
      continue;
    float &one = m.c[p.row[row]][p.bytes[12] / 4];
    const auto constant = [&](u32 r) {
      view_box::V4 v;
      std::memcpy(&v, m.c[r], 16);
      return v;
    };
    const auto kept = [&](u32 k) {
      uint8_t as_kept[16];
      for (u32 i = 0; i < 16; ++i)
        as_kept[i] = reinterpret_cast<const uint8_t *>(m.c[p.row[k]])[i ^ 3];
      return view_box::Row(as_kept, p.bytes);
    };
    // In double precision: how far the box is past the side, and the sizes that the margin is taken of.
    double most = 0, sizes = 0;
    const auto measure = [&] {
      double f[4][4];
      for (u32 k = 0; k < (p.has_z ? 4u : 3u); ++k)
        for (u32 i = 0; i < 4; ++i)
          f[k][i] = kept(k)[i];
      const double plus = side == 5 ? p.z_plus : side == 6 ? -double(p.z_plus) : 0;
      const double center[4] = {box.center[0], box.center[1], box.center[2], 1}, extent[4] = {box.extent[0], box.extent[1], box.extent[2], 0};
      most = plus, sizes = side > 4 ? std::fabs(p.z_plus) : 0;
      for (u32 i = 0; i < 4; ++i) {
        const double x = f[0][i], y = f[1][i], w = f[2][i], z = p.has_z ? f[3][i] : 0;
        const double plane[7] = {w + x, w - x, w + y, w - y, w, z, w - z};
        most += plane[side] * center[i] + std::fabs(plane[side]) * extent[i];
        sizes += (side > 4 ? std::fabs(z) + std::fabs(w) : std::fabs(x) + std::fabs(y) + std::fabs(w)) * (std::fabs(center[i]) + extent[i]);
      }
    };
    const double want = std::uniform_real_distribution<double>(-4.0, round % 2 ? 24.0 : 260.0)(g_random);
    for (int again = 0; again < 4; ++again) {
      measure();
      one = float(one - most - want * sizes / 16777216.0);
    }
    measure();
    const double past = -most * 16777216.0 / sizes;
    const u32 by_program = view_box::SidesPast(p, box, constant, [&](u32 b) { return m.b[b]; });
    const u32 rows = view_box::SidesPastRows(box, kept(0), kept(1), kept(2), kept(p.has_z ? 3 : 0), p.has_z, p.z_plus);
    ++g_edge.boxes;
    g_edge.bolder += (rows & ~by_program) != 0;
    g_edge.timid += (by_program & ~rows) != 0;
    if (rows >> side & 1)
      g_edge.least = std::min(g_edge.least, past);
    for (int corner = 0; corner < 8; ++corner) {
      for (auto &a : m.attribute)
        for (float &v : a)
          v = Any(1.0f);
      for (u32 k = 0; k < 3; ++k)
        m.attribute[0][k] = box.center[k] + (corner >> k & 1 ? 1.0f : -1.0f) * box.extent[k];
      m.attribute[0][3] = 1.0f;
      if (p.third == 3)
        std::swap(m.attribute[0][2], m.attribute[0][3]);
      m.Run();
      const float x = m.position[0], y = m.position[1], z = m.position[2], w = m.position[3];
      const float planes[7] = {w + x, w - x, w + y, w - y, w, z, w - z};
      if (!(planes[side] < 0)) {
        g_edge.off = std::max(g_edge.off, past);
        g_edge.wrong += rows >> side & 1;
      }
    }
  }
}

// A container's program against the interpreter. Returns how many boxes were past a side.
static int Against(const std::vector<uint8_t> &d, const char *name, int rounds) {
  const Program p = position_program::Make(d.data(), d.size());
  if (!p)
    return -1;
  Machine m;
  if (!m.Load(d.data(), d.size())) {
    CHECK(!"the interpreter cannot read it");
    return -1;
  }
  int past = 0;
  for (int round = 0; round < rounds; ++round) {
    const float scale = round % 3 == 0 ? 1.0f : round % 3 == 1 ? 30.0f : 1000.0f;
    for (u32 r = 0; r < 256; ++r)
      for (u32 k = 0; k < 4; ++k)
        m.c[r][k] = round % 5 == 4 && (g_random() & 7) == 0 ? 0.0f : Any(k == 3 ? scale : 2.0f);
    for (bool &b : m.b)
      b = g_random() & 1;
    for (const auto &f : m.fixed)
      std::memcpy(m.c[f.reg], f.v, 16);
    view_box::Box box;
    for (u32 k = 0; k < 3; ++k) {
      box.center[k] = Any(scale);
      box.extent[k] = std::fabs(Any(scale * (round % 2 ? 0.02f : 0.5f)));
    }
    const auto constant = [&](u32 r) {
      view_box::V4 v;
      std::memcpy(&v, m.c[r], 16);
      return v;
    };
    u32 sides = view_box::SidesPast(p, box, constant, [&](u32 b) { return m.b[b]; });
    if (p.rows) {  // banjo-nx (2026-12-30): what that way says has to stand the same test, and to be the same but for the last roundings
      const auto row = [&](u32 k) {
        uint8_t as_kept[16];
        for (u32 i = 0; i < 16; ++i)
          as_kept[i] = reinterpret_cast<const uint8_t *>(m.c[p.row[k]])[i ^ 3];
        return view_box::Row(as_kept, p.bytes);
      };
      const u32 rows = view_box::SidesPastRows(box, row(0), row(1), row(2), row(p.has_z ? 3 : 0), p.has_z, p.z_plus);
      ++g_rows;
      g_rows_differ += rows != sides;
      sides |= rows;
    }
    past += sides != 0;
    for (int point = 0; point < 24; ++point) {
      for (auto &a : m.attribute)
        for (float &v : a)
          v = Any(1.0f);
      for (u32 k = 0; k < 3; ++k) {
        const float t = point < 8 ? ((point >> k & 1) ? 1.0f : -1.0f) : Any(1.0f);
        m.attribute[0][k] = box.center[k] + t * box.extent[k];
      }
      m.attribute[0][3] = 1.0f;
      if (p.third == 3)  // banjo-nx (2026-12-30): the box's third number is the attribute's w, and nothing reads its z
        std::swap(m.attribute[0][2], m.attribute[0][3]), m.attribute[0][2] = NAN;
      for (float &v : m.position)
        v = 0;
      m.Run();
      if (!m.exported) {
        std::printf("%s: the interpreter saw no position\n", name);
        ++g_failed;
        return past;
      }
      const float x = m.position[0], y = m.position[1], z = m.position[2], w = m.position[3];
      CHECK(m.exported_z || !p.has_z);
      const bool wrong = ((sides & 1) && !(w + x < 0)) || ((sides & 2) && !(w - x < 0)) || ((sides & 4) && !(w + y < 0)) || ((sides & 8) && !(w - y < 0)) ||
                         ((sides & 16) && !(w < 0)) || ((sides & 32) && !(z < 0)) || ((sides & 64) && !(w - z < 0));
      if (wrong) {
        std::printf("%s: WRONG: sides %02X, a vertex at %g %g %g %g\n", name, sides, x, y, z, w);
        ++g_failed;
        return past;
      }
      // A box that is this one vertex: past a side when the vertex clearly is, and never when it is not.
      const view_box::Box alone = {{m.attribute[0][0], m.attribute[0][1], m.attribute[0][p.third]}, {0, 0, 0}};
      const u32 one = view_box::SidesPast(p, alone, constant, [&](u32 b) { return m.b[b]; });
      const float planes[7] = {w + x, w - x, w + y, w - y, w, z, w - z};
      for (u32 k = 0; k < (p.has_z ? 7u : 5u); ++k) {
        if ((one >> k & 1) && !(planes[k] < 0)) {
          std::printf("%s: WRONG: one vertex, side %u at %g\n", name, k, planes[k]);
          ++g_failed;
          return past;
        }
        const float clear = 0.02f * (std::fabs(x) + std::fabs(y) + std::fabs(w) + (k > 4 ? std::fabs(z) : 0.0f)) + scale * scale;
        if (!(one >> k & 1) && planes[k] < -clear * 64 && std::isfinite(x + y + w) && (k < 5 || std::isfinite(z))) {
          std::printf("%s: a vertex clearly outside side %u (%g) is not found (%g %g %g)\n", name, k, planes[k], x, y, w);
          ++g_failed;
          return past;
        }
      }
    }
  }
  if (p.rows)
    AtTheEdge(p, m, rounds * 8);
  return past;
}

// ---- A container assembled here: version 0x11, one exec, instructions as given.
struct Assembled {
  std::vector<u32> code;
  std::vector<u32> elements;
  u32 sequence = 0, count = 0, cf_opcode = 2, cf_extra = 0;
  void Fetch(u32 dst, u32 swizzle, u32 usage) {
    elements.push_back((1 + count) | usage << 12);
    sequence |= 1u << (count * 2);
    code.insert(code.end(), {dst << 12 | 1u << 19, swizzle, 0});
    ++count;
  }
  void Alu(u32 a, u32 b, u32 c) {
    code.insert(code.end(), {a, b, c});
    ++count;
  }
  std::vector<uint8_t> Bytes() const {
    std::vector<u32> v = {0x102A1101, 0, 0, 0, 0, 0, 36, 0, 0};  // the shader info at 36
    const u32 words = 9 + 9 + u32(elements.size());
    v.insert(v.end(), {0, 0, 0, 0, 0, 0, 0, u32(elements.size()), 0});
    v.insert(v.end(), elements.begin(), elements.end());
    v[1] = words * 4;
    std::vector<u32> physical = {1 | count << 12 | sequence << 16, cf_opcode << 12 | cf_extra, 0};
    physical.insert(physical.end(), code.begin(), code.end());
    v[2] = u32(physical.size()) * 4;
    v.insert(v.end(), physical.begin(), physical.end());
    std::vector<uint8_t> bytes;
    for (const u32 w : v)
      for (int s = 24; s >= 0; s -= 8)
        bytes.push_back(uint8_t(w >> s));
    return bytes;
  }
};
constexpr u32 kXyz1 = 0 | 1 << 3 | 2 << 6 | 5 << 9;
constexpr u32 Vec(u32 op, bool s1, u32 r1, bool s2, u32 r2, bool s3 = true, u32 r3 = 0) {
  return op << 24 | u32(s1) << 31 | u32(s2) << 30 | u32(s3) << 29 | r1 << 16 | r2 << 8 | r3;
}
constexpr u32 kNoScalar = 50u << 26;
constexpr u32 Dst(u32 reg, u32 mask, bool exports = false) { return reg | mask << 16 | (exports ? 1u << 15 : 0) | kNoScalar; }

static void Assembled4Dots() {  // position = four dots of c0..c3 with the attribute
  Assembled a;
  a.Fetch(1, kXyz1, 0);
  for (u32 i = 0; i < 4; ++i)
    a.Alu(Dst(62, 1u << i, true), 0, Vec(15, true, 1, false, i));
  const auto bytes = a.Bytes();
  const Program p = position_program::Make(bytes.data(), bytes.size());
  CHECK(p);
  CHECK(p.ops.size() <= 6);
  CHECK(!p.uses_w);
  CHECK(p.has_z);
  CHECK(p.constants[0] == 0b1111);
  CHECK(Against(bytes, "four dots", 3000) > 100);
}
static void WrittenAgain() {  // what the shader writes last is the position, however often it wrote it before
  {  // four dots of c0..c3, then x once more from c4, and z from c5
    Assembled a;
    a.Fetch(1, kXyz1, 0);
    for (u32 i = 0; i < 4; ++i)
      a.Alu(Dst(62, 1u << i, true), 0, Vec(15, true, 1, false, i));
    a.Alu(Dst(62, 1, true), 0, Vec(15, true, 1, false, 4));
    const auto bytes = a.Bytes();
    const Program p = position_program::Make(bytes.data(), bytes.size());
    CHECK(p && p.has_z);
    CHECK(p.constants[0] == 0b11110);  // (the first x is not among them)
    CHECK(Against(bytes, "x written again", 3000) > 100);
  }
  {  // x, y and w first, z behind them
    Assembled a;
    a.Fetch(1, kXyz1, 0);
    for (const u32 i : {0u, 1u, 3u, 2u})
      a.Alu(Dst(62, 1u << i, true), 0, Vec(15, true, 1, false, i));
    const auto bytes = a.Bytes();
    const Program p = position_program::Make(bytes.data(), bytes.size());
    CHECK(p && p.has_z);
    CHECK(Against(bytes, "z last", 3000) > 100);
  }
  {  // ... and then x again from another attribute: nothing is known of it
    Assembled a;
    a.Fetch(1, kXyz1, 0);
    a.Fetch(2, kXyz1, 3);
    a.Alu(Dst(62, 15, true), 0, Vec(2, true, 1, true, 1));
    a.Alu(Dst(62, 1, true), 0, Vec(0, true, 1, true, 2));
    const auto b = a.Bytes();
    CHECK(position_program::Make(b.data(), b.size()).refusal == position_program::Refusal::Fetch);
  }
  {  // a z from another attribute: the other sides count, the near and far planes do not
    Assembled a;
    a.Fetch(1, kXyz1, 0);
    a.Fetch(2, kXyz1, 3);
    for (const u32 i : {0u, 1u, 3u})
      a.Alu(Dst(62, 1u << i, true), 0, Vec(15, true, 1, false, i));
    a.Alu(Dst(62, 4, true), 0, Vec(0, true, 1, true, 2));
    const auto bytes = a.Bytes();
    const Program p = position_program::Make(bytes.data(), bytes.size());
    CHECK(p && !p.has_z);
    CHECK(Against(bytes, "z of another attribute", 3000) > 100);
  }
}
static void AddedToZ() {  // banjo-nx (2026-12-30): four dots and a constant of the game's on z: no rows, for only the shader's own numbers are kept
  Assembled a;
  a.Fetch(1, kXyz1, 0);
  for (const u32 i : {0u, 1u, 3u})
    a.Alu(Dst(62, 1u << i, true), 0, Vec(15, true, 1, false, i));
  a.Alu(Dst(2, 4), 0, Vec(15, true, 1, false, 2));
  a.Alu(Dst(62, 4, true), 0, Vec(0, true, 2, false, 9));
  const auto bytes = a.Bytes();
  const Program p = position_program::Make(bytes.data(), bytes.size());
  CHECK(p && p.has_z && !p.rows);
  CHECK(Against(bytes, "a constant on z", 3000) > 100);
}
static void NearAndFar() {  // z in front of the near plane or behind the far one, x and y in the view
  Assembled a;
  a.Fetch(1, kXyz1, 0);
  for (u32 i = 0; i < 4; ++i)
    a.Alu(Dst(62, 1u << i, true), 0, Vec(15, true, 1, false, i));
  const auto bytes = a.Bytes();
  const Program p = position_program::Make(bytes.data(), bytes.size());
  const auto constant = [](u32 r) { return view_box::V4{r == 0 ? 1.0f : 0.0f, r == 1 ? 1.0f : 0.0f, r == 2 ? 1.0f : 0.0f, r == 3 ? 1.0f : 0.0f}; };
  const auto no = [](u32) { return false; };
  CHECK(view_box::SidesPast(p, {{0, 0, -2}, {0.5f, 0.5f, 1}}, constant, no) == 32);
  CHECK(view_box::SidesPast(p, {{0, 0, 3}, {0.5f, 0.5f, 1}}, constant, no) == 64);
  CHECK(view_box::SidesPast(p, {{0, 0, 3}, {0.5f, 0.5f, 2.5f}}, constant, no) == 0);
  float how_far[7];
  view_box::SidesPast(p, {{0, 0, 3}, {0.5f, 0.5f, 1}}, constant, no, how_far);
  CHECK(how_far[6] < 0 && how_far[6] > -1.01f && how_far[0] > 1.4f);
}
static void AssembledHalves() {  // banjo-nx (2026-12-30): four halves behind a swap of whole words: x, y, z are the attribute's y, x, w
  constexpr u32 kYxw1 = 1 | 0 << 3 | 3 << 6 | 5 << 9, kXyzw = 0 | 1 << 3 | 2 << 6 | 3 << 9, kZ = 7 | 7 << 3 | 2 << 6 | 7 << 9;
  const auto dots = [](std::initializer_list<u32> fetches) {
    Assembled a;
    for (const u32 swizzle : fetches)
      a.Fetch(1, swizzle, 0);
    for (u32 i = 0; i < 4; ++i)
      a.Alu(Dst(62, 1u << i, true), 0, Vec(15, true, 1, false, i));
    return a.Bytes();
  };
  const auto swapped = dots({kYxw1});
  const Program p = position_program::Make(swapped.data(), swapped.size());
  CHECK(p && p.third == 3 && !p.uses_w);
  CHECK(Against(swapped, "halves", 3000) > 100);
  const auto whole = dots({kXyzw});  // z and w both: w has to be 1, as before
  const Program q = position_program::Make(whole.data(), whole.size());
  CHECK(q && q.third == 2 && q.uses_w);
  const auto both = dots({kYxw1, kZ});  // one fetch means w, another z: no program
  CHECK(!position_program::Make(both.data(), both.size()));
}
static void AssembledRefusals() {
  {  // a product of two values of the position
    Assembled a;
    a.Fetch(1, kXyz1, 0);
    a.Alu(Dst(2, 15), 0, Vec(1, true, 1, true, 1));
    a.Alu(Dst(62, 15, true), 0, Vec(2, true, 2, true, 2));
    const auto b = a.Bytes();
    CHECK(position_program::Make(b.data(), b.size()).refusal == position_program::Refusal::Product);
  }
  {  // another attribute (NORMAL0)
    Assembled a;
    a.Fetch(1, kXyz1, 0);
    a.Fetch(2, kXyz1, 3);
    a.Alu(Dst(62, 15, true), 0, Vec(0, true, 1, true, 2));
    const auto b = a.Bytes();
    CHECK(position_program::Make(b.data(), b.size()).refusal == position_program::Refusal::Fetch);
  }
  {  // a constant by address
    Assembled a;
    a.Fetch(1, kXyz1, 0);
    a.Alu(Dst(62, 15, true), 1u << 31, Vec(0, true, 1, false, 4));
    const auto b = a.Bytes();
    CHECK(position_program::Make(b.data(), b.size()).refusal == position_program::Refusal::Relative);
  }
  {  // an instruction under the predicate
    Assembled a;
    a.Fetch(1, kXyz1, 0);
    a.Alu(Dst(1, 1), 1u << 28, Vec(0, true, 1, false, 4));
    a.Alu(Dst(62, 15, true), 0, Vec(2, true, 1, true, 1));
    const auto b = a.Bytes();
    CHECK(position_program::Make(b.data(), b.size()).refusal == position_program::Refusal::Predicate);
  }
  {  // no x: only y, z and w are exported
    Assembled a;
    a.Fetch(1, kXyz1, 0);
    a.Alu(Dst(62, 14, true), 0, Vec(2, true, 1, true, 1));
    const auto b = a.Bytes();
    CHECK(position_program::Make(b.data(), b.size()).refusal == position_program::Refusal::NoPosition);
  }
  {  // the absolute value of a position
    Assembled a;
    a.Fetch(1, kXyz1, 0);
    a.Alu(Dst(62, 15, true), 0, Vec(2, true, 0x81, true, 0x81));
    const auto b = a.Bytes();
    CHECK(position_program::Make(b.data(), b.size()).refusal == position_program::Refusal::Opcode);
  }
  {  // cut short anywhere: no program, and nothing read past the end
    Assembled a;
    a.Fetch(1, kXyz1, 0);
    a.Alu(Dst(62, 15, true), 0, Vec(2, true, 1, true, 1));
    const auto b = a.Bytes();
    CHECK(position_program::Make(b.data(), b.size()));
    for (size_t n = 0; n < b.size(); ++n) {
      const std::vector<uint8_t> cut(b.begin(), b.begin() + ptrdiff_t(n));
      CHECK(!position_program::Make(cut.data(), cut.size()));
    }
    for (int i = 0; i < 20000; ++i) {  // and words changed at random
      std::vector<uint8_t> bent = b;
      for (int k = 0; k < 3; ++k)
        bent[g_random() % bent.size()] = uint8_t(g_random());
      position_program::Make(bent.data(), bent.size());
    }
  }
}
static void NotNumbers() {  // a constant that is no number, or an infinity: the draw is drawn
  Assembled a;
  a.Fetch(1, kXyz1, 0);
  for (u32 i = 0; i < 4; ++i)
    a.Alu(Dst(62, 1u << i, true), 0, Vec(15, true, 1, false, i));
  const auto bytes = a.Bytes();
  const Program p = position_program::Make(bytes.data(), bytes.size());
  const view_box::Box box = {{100, 0, 0}, {1, 1, 1}};
  for (const float bad : {NAN, INFINITY, -INFINITY})
    for (u32 where = 0; where < 16; ++where) {
      const auto constant = [&](u32 r) {
        view_box::V4 v = {r == 0 ? 1.0f : 0.0f, r == 1 ? 1.0f : 0.0f, r == 2 ? 1.0f : 0.0f, r == 3 ? 1.0f : 0.0f};
        if (r == where / 4)
          v[where % 4] = bad;
        return v;
      };
      const bool used = where / 4 != 2;  // (z's constants: the near and far planes alone)
      const u32 sides = view_box::SidesPast(p, box, constant, [](u32) { return false; });
      CHECK((sides & 31) == (used ? 0u : 2u));
      CHECK(used || !(sides & view_box::kNearFar));
    }
}

// Port 2185: w is made by 'sges' of |r0.x|, the vertex's index (Project Gotham Racing 4). 'how': 0 so; 1 r0.x is an attribute by then; 2 it may have
// been written; 3 without the absolute value (an index is never less than 0, but a register is: refused as before).
static Program IndexMakesOne(int how, std::vector<uint8_t> &bytes) {
  constexpr u32 kXyzKept = 0 | 1 << 3 | 2 << 6 | 7 << 9;
  Assembled a;
  a.Fetch(1, kXyzKept, 0);
  if (how == 1)
    a.Fetch(0, kXyz1, 3);
  if (how == 2)
    a.Alu(Dst(0, 1), 1u << 28, Vec(0, true, 1, false, 4));
  a.Alu((Dst(0, 0) & ~(63u << 26)) | 9u << 26 | 1u << 8 | 8u << 20, 0x6C, Vec(2, true, 0, true, 0, true, how == 3 ? 0u : 0x80u));
  a.Alu(Dst(62, 15, true), 0, Vec(0, true, 1, false, 4));  // (a place added; six instructions fit in one block)
  bytes = a.Bytes();
  return position_program::Make(bytes.data(), bytes.size());
}
static void MadeOfTheIndex() {
  std::vector<uint8_t> bytes;
  const Program p = IndexMakesOne(0, bytes);
  CHECK(bool(p) && p.ones[0] == 0xFF && !p.uses_w && p.has_z);
  CHECK(Against(bytes, "the index makes w", 400) > 0);
  const Program q = IndexMakesOne(1, bytes);
  CHECK(bool(q) && q.ones[0] == 0x30 && q.ones[1] == 0xFF);
  CHECK(!IndexMakesOne(2, bytes));
  CHECK(!IndexMakesOne(3, bytes));
}

int main(int argc, char **argv) {
  Assembled4Dots();
  AssembledHalves();
  AssembledRefusals();
  WrittenAgain();
  NearAndFar();
  AddedToZ();
  NotNumbers();
  MadeOfTheIndex();
  for (int i = 1; i < argc; ++i) {
    int shaders = 0, programs = 0, past = 0;
    for (const auto &e : std::filesystem::recursive_directory_iterator(argv[i])) {
      if (e.path().extension() != ".bin")
        continue;
      std::ifstream f(e.path(), std::ios::binary);
      const std::vector<char> c((std::istreambuf_iterator<char>(f)), {});
      if (c.size() < 40 || !(c[3] & 1))
        continue;
      ++shaders;
      const int n = Against(std::vector<uint8_t>(c.begin(), c.end()), e.path().filename().string().c_str(), 60);
      programs += n >= 0;
      past += std::max(n, 0);
    }
    std::printf("%s: %d vertex shaders, %d programs, %d boxes past a side; %d boxes by rows, %d answers unlike the program's\n", argv[i], shaders,
                programs, past, g_rows, g_rows_differ);
  }
  std::printf("%d boxes at a side to within roundings: %d past by the rows alone, %d by the program alone; past for the rows from %.1f roundings on, "
              "the shader's arithmetic off by %.1f at the most, %d vertices kept of a box past\n",
              g_edge.boxes, g_edge.bolder, g_edge.timid, g_edge.least, g_edge.off, g_edge.wrong);
  CHECK(g_edge.boxes > 1000 && g_edge.bolder == 0 && g_edge.wrong == 0 && g_edge.least > 4 * g_edge.off);
  std::printf(g_failed ? "position_program_test: %d FAILED\n" : "position_program_test: ok\n", g_failed);
  return g_failed != 0;
}
