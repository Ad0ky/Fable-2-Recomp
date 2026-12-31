// Port 2166: position_program.h and view_box.h against a plain interpreter of the shader's microcode.
//   clang++ -std=c++20 -O2 -I app/src tools/tests/position_program_test.cpp -static -o t && t [FOLDER of containers...]
// Without a folder: programs assembled here. With one: every vertex shader in it that has a position program. For each, random constants and
// boxes: the clip position of random points of the box, by the interpreter (every instruction of the shader up to the position, the hardware's
// way), must be outside each side that SidesPast says the box is past; and the linear map itself must give the interpreter's position.
#include "renut_engine/gpu/render/view_bones.h"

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
  std::vector<uint8_t> bones;  // banjo-nx (2026-12-30): what a fetch without an attribute reads (vf85), as the game keeps it
  u32 bones_slot = 85, outside = 0;  // and how many such fetches lay outside of it
  std::vector<uint8_t> mesh;  // what vf95 reads by an index the shader worked out, likewise; empty: each vertex's own attributes
  float index = 1234.0f;      // the vertex's index: r0.x
  int a0 = 0;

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
    r[0][0] = index;  // (port 2185)
    a0 = 0;
    p0 = false;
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
    float row[4];
    if (!from && (w[0] >> 20 & 31) * 3 + (w[0] >> 25 & 3) == bones_slot && (w[1] >> 16 & 63) == 38 && !bones.empty()) {
      const float index = r[w[0] >> 5 & 63][w[0] >> 30];
      const int64_t at = (int64_t(std::floor(index)) * (w[2] & 255) + (w[2] >> 8 & 0x7FFFFF)) * 4;
      if (at < 0 || size_t(at) + 16 > bones.size()) {
        ++outside;
        return;
      }
      for (u32 i = 0; i < 4; ++i) {
        const u32 v = Rd(&bones[size_t(at) + i * 4]);
        std::memcpy(&row[i], &v, 4);
      }
      from = row;
    }
    if (const u32 format = w[1] >> 16 & 63; !mesh.empty() && (w[0] >> 20 & 31) * 3 + (w[0] >> 25 & 3) == 95 && !(w[1] >> 30 & 1) && (format == 32 || format == 57)) {
      const float number = r[w[0] >> 5 & 63][w[0] >> 30];
      const int64_t at = (int64_t(std::floor(number)) * (w[2] & 255) + (w[2] >> 8 & 0x7FFFFF)) * 4;
      if (at < 0 || size_t(at) + (format == 57 ? 12 : 8) > mesh.size()) {
        ++outside;
        return;
      }
      row[3] = 1.0f;
      for (u32 i = 0; i < (format == 57 ? 3u : 2u); ++i) {
        const u32 v = Rd(&mesh[size_t(at) + i * 4]);
        if (format == 57)
          std::memcpy(&row[i], &v, 4);
        else
          for (u32 k = 0; k < 2; ++k) {
            const u32 h = v >> (k * 16) & 0xFFFF;
            row[i * 2 + k] = (h >> 15 ? -1.0f : 1.0f) * std::ldexp(float((h & 1023) + ((h >> 10 & 31) ? 1024 : 0)), int(std::max(h >> 10 & 31, 1u)) - 25);
          }
      }
      from = row;
    }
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
    // (Constants by the address register: the first constant operand by bit 31, any behind it by bit 30.)
    const bool by_a0 = w[1] >> 29 & 1;
    const auto in = [&](u32 k, u32 lane) {  // operand 1, 2 or 3
      const u32 shift = (3 - k) * 8, swizzle = w[1] >> shift & 255;
      const bool temp = w[2] >> (32 - k) & 1;
      u32 reg = w[2] >> shift & 255, before = 0;
      for (u32 i = 1; i < k; ++i)
        before += !(w[2] >> (32 - i) & 1);
      if (!temp && by_a0 && (w[1] >> (before ? 30 : 31) & 1))
        reg = u32(int(reg) + a0) & 255;
      return Read(reg, temp, ((swizzle >> (lane * 2)) + lane) & 3, w[1] >> (27 - k) & 1, absolute);
    };
    float v[4] = {}, before_ps = ps;
    bool next_p0 = p0;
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
      case 27: case 28: case 29: case 30:  // (setp)
        next_p0 = scalar == 27 ? a == 0 : scalar == 28 ? a != 0 : scalar == 29 ? a > 0 : a >= 0;
        s = next_p0 ? 0.0f : 1.0f;
        break;
      default: s = 0; break;
      }
      if (scalar == 23 || scalar == 24)
        a0 = int(std::fmin(std::fmax(std::floor(a + (scalar == 23 ? 0.5f : 0.0f)), -256.0f), 255.0f));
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
    p0 = next_p0;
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

// banjo-nx (2026-12-30): meshes on bones (position_program.h's Skin, view_bones.h) against the interpreter: vertices of up to four bones each, with
// weights of whole bytes that sum to 255. Of some draws a constant is moved until the box that lies farthest in is at a side to within roundings.
struct Rows {
  int shaders = 0, draws = 0, past = 0, vertices = 0, wrong = 0, edges = 0, missed = 0;
  double least = 1e9, off = -1e9;
  uint64_t looked = 0, boxes = 0;
} static g_bones, g_copies;
static void Told(const Rows &g, const char *what) {
  if (!g.shaders)
    return;
  std::printf("%s: %d shaders, %d draws of %d vertices, %d past a side (%d not found though every vertex is), %.1f boxes a draw, %.1f asked; %d at a side "
              "to within roundings: past from %.1f roundings on, the shader's arithmetic off by %.1f at the most; %d vertices kept of a draw past\n",
              what, g.shaders, g.draws, g.vertices, g.past, g.missed, double(g.boxes) / g.draws, double(g.looked) / g.draws, g.edges, g.least, g.off, g.wrong);
  CHECK(g.wrong == 0 && g.past > g.draws / 50 && g.least > 4 * g.off);
}
static void PutWord(uint8_t *to, u32 w) {
  for (u32 i = 0; i < 4; ++i)
    to[i] = uint8_t(w >> (24 - i * 8));
}
static void PutFloat(uint8_t *to, float v) {
  u32 w;
  std::memcpy(&w, &v, 4);
  PutWord(to, w);
}
static u32 HalfOf(float v) {  // (rounded to 0; no number so small or large that a half has none)
  u32 w;
  std::memcpy(&w, &v, 4);
  const int exponent = int(w >> 23 & 255) - 112;
  return (w >> 16 & 0x8000) | (exponent <= 0 ? 0 : std::min(u32(exponent) << 10 | (w >> 13 & 1023), 0x7BFFu));
}
// A shader whose vertices hang on bones, or of copies: random meshes and matrices, half of them moved to where a side is to within some roundings.
static void AgainstRows(const std::vector<uint8_t> &d, const char *name, int rounds, bool bent = false) {
  using namespace view_bones;
  const Program p = position_program::Make(d.data(), d.size(), true);
  if (!p || !p.Put() || !p.rows)
    return;
  const bool copies = p.copies.on;
  Rows &g = copies ? g_copies : g_bones;
  ++g.shaders;
  Machine m;
  CHECK(m.Load(d.data(), d.size()) && (copies ? p.copies.fetch == 95 : p.skin.fetch == 85));
  std::vector<uint8_t> kept(256 * 16);  // the constants as the game keeps them: where the copies' rows are read
  for (int round = 0; round < rounds; ++round) {
    const float scale = round % 3 == 0 ? 1.0f : round % 3 == 1 ? 30.0f : 1000.0f;
    for (u32 r = 0; r < 256; ++r)
      for (u32 k = 0; k < 4; ++k)
        m.c[r][k] = Any(k == 3 ? scale : 2.0f);
    const u32 bones = 1 + g_random() % 40, vertices = 3 + g_random() % 40, most_of = 1 + g_random() % 4;
    const u32 most_copies = std::max(1u, copies ? (256u - p.copies.base) / 3 : 1), several = 1 + g_random() % most_copies;
    if (copies) {
      for (u32 r = p.copies.base; r < 256; ++r)
        for (u32 k = 0; k < 4; ++k)
          m.c[r][k] = Any(k == 3 ? scale : round % 2 ? 1.0f : 0.1f);
      m.c[p.copies.scale][p.copies.vertex_lane] = 1.0f / float(several);
      m.c[p.copies.scale][p.copies.less_lane] = -float(several);
      m.c[p.copies.scale][p.copies.step_lane] = 3.0f;
    }
    for (const auto &f : m.fixed)
      std::memcpy(m.c[f.reg], f.v, 16);
    const auto keep = [&] {
      for (u32 r = 0; r < 256; ++r)
        for (u32 k = 0; k < 4; ++k)
          PutFloat(&kept[r * 16 + k * 4], m.c[r][k]);
    };
    keep();
    m.bones.assign(size_t(bones) * 64 - 16, 0);
    for (u32 b = 0; b < bones; ++b)
      for (u32 k = 0; k < 12; ++k)
        PutFloat(&m.bones[size_t(b) * 64 + k * 4], Any(k % 4 == 3 ? scale : round % 2 ? 1.0f : 0.1f));
    struct Vertex {
      float position[4], number[4], weight[4];
      u32 index;
    };
    std::vector<Vertex> mesh;
    const float place[3] = {Any(scale), Any(scale), Any(scale)};
    Maker maker(p);
    CHECK(maker.Order());
    if (copies) {
      // The buffer, and a draw of some of the indices that name its vertices.
      const u32 stride = p.copies.stride * 4u, bytes = PositionBytes(p.copies);
      m.mesh.assign(size_t(vertices) * std::max(stride, bytes) + p.copies.offset * 4u + bytes, 0);
      for (u32 v = 0; v < vertices; ++v) {
        float at[4] = {1, 1, 1, 1};
        at[0] = place[0] + Any(scale * 0.05f), at[1] = place[1] + Any(scale * 0.05f), at[p.third] = place[2] + Any(scale * 0.05f);
        uint8_t *const to = &m.mesh[size_t(v) * stride + p.copies.offset * 4u];
        if (p.copies.format == 57)
          for (u32 k = 0; k < 3; ++k)
            PutFloat(to + k * 4, at[k]);
        else
          for (u32 k = 0; k < 2; ++k)
            PutWord(to + k * 4, HalfOf(at[k * 2]) | HalfOf(at[k * 2 + 1]) << 16);
      }
      const u32 from = g_random() % several, to = from + 1 + g_random() % (several - from);
      for (u32 v = 0; v < vertices; ++v)
        for (u32 c = from; c < to; ++c) {
          Vertex one{};
          one.index = v * several + c;
          u32 vertex, row;
          if (!CopyOf(p.copies, m.c[p.copies.scale], one.index, vertex, row)) {
            CHECK(float(several) * (1.0f / float(several)) != 1.0f || bent || several > 1);  // (index * (1 / copies) may round down to the vertex before)
            continue;
          }
          if (size_t(vertex) * stride + p.copies.offset * 4u + bytes > m.mesh.size())
            continue;
          CopyPosition(p.copies, &m.mesh[size_t(vertex) * stride + p.copies.offset * 4u], one.position);
          CHECK(maker.AddCopy(one.position, row) == Maker::Why::Taken);
          mesh.push_back(one);
        }
      if (mesh.empty())
        continue;
    } else {
      const auto inputs_of = [&](const Vertex &v) {
        return [&v, &p](uint8_t attribute) { return attribute == p.skin.influence[0].number ? v.number : attribute == p.skin.influence[0].weight ? v.weight : nullptr; };
      };
      mesh.resize(vertices);
      for (Vertex &v : mesh) {
        float at[4] = {};
        for (u32 k = 0; k < 3; ++k)
          at[k] = place[k] + Any(scale * 0.05f);
        v.position[0] = at[0], v.position[1] = at[1], v.position[2] = v.position[3] = 1.0f;
        v.position[p.third] = at[2];
        v.index = 1234;
        u32 left = 255;
        const u32 of = 1 + g_random() % std::min(most_of, u32(p.skin.influences));
        for (u32 i = 0; i < 4; ++i) {
          const u32 w = i + 1 == of ? left : i < of ? g_random() % (left + 1) : 0;
          left -= w;
          const auto &f = p.skin.influence[i];
          if (i < p.skin.influences) {
            v.weight[f.weight_lane] = float(w) / 255.0f;
            v.number[f.number_lane] = w || f.always ? float(g_random() % bones) : 32767.0f;  // (what no weight asks for may be anything)
          }
        }
        CHECK(maker.Add(v.position, inputs_of(v)) == Maker::Why::Taken);
      }
    }
    std::vector<BoneBox> boxes;
    maker.Finish(boxes);
    const std::vector<uint8_t> &rows = copies ? kept : m.bones;
    CHECK(maker.Reach() <= rows.size());
    const auto row = [&](u32 k) {
      uint8_t as_kept[16];
      for (u32 i = 0; i < 16; ++i)
        as_kept[i] = reinterpret_cast<const uint8_t *>(m.c[p.row[k]])[i ^ 3];
      return view_box::Row(as_kept, p.bytes);
    };
    bool movable = !copies || p.row[2] < p.copies.base;
    for (const auto &f : m.fixed)
      movable &= f.reg != p.row[2];
    const u32 side = g_random() % 5;
    double past = 0;
    if (round % 2 && movable) {  // to the edge of a side that the row of w is in
      const double want = std::uniform_real_distribution<double>(-4.0, round % 4 == 1 ? 24.0 : 260.0)(g_random);
      for (int again = 0; again < 5; ++again) {
        double most = -1e300, sizes = 0;
        for (const BoneBox &b : boxes) {
          double value = 0, size = 0;
          const V4 x = row(0), y = row(1), w = row(2);
          const double center[4] = {b.center[0], b.center[1], b.center[2], 1}, extent[4] = {b.extent[0], b.extent[1], b.extent[2], 0};
          for (u32 c = 0; c < 4; ++c) {
            double plane = 0, of = 0;
            for (u32 k = 0; k < 4; ++k) {
              float bone = k == 3 ? (c == 3 ? 1.0f : 0.0f) : 0.0f;
              if (k < 3) {
                const u32 v = Rd(&rows[size_t(b.row + k) * 16 + c * 4]);
                std::memcpy(&bone, &v, 4);
              }
              const double a = side == 0 ? double(w[k]) + x[k] : side == 1 ? double(w[k]) - x[k] : side == 2 ? double(w[k]) + y[k] : side == 3 ? double(w[k]) - y[k] : w[k];
              plane += a * bone;
              of += (std::fabs(double(x[k])) + std::fabs(double(y[k])) + std::fabs(double(w[k]))) * std::fabs(double(bone));
            }
            value += plane * center[c] + std::fabs(plane) * extent[c];
            size += of * (std::fabs(center[c]) + extent[c]);
          }
          if (value + want * size / 16777216.0 > most + want * sizes / 16777216.0)
            most = value, sizes = size;
        }
        past = -most * 16777216.0 / sizes;
        if (again == 4)
          break;
        float &one = m.c[p.row[2]][p.bytes[12] / 4];
        one = float(one - most - want * sizes / 16777216.0);
      }
      ++g.edges;
    }
    u32 looked = 0;
    const u32 sides = SidesPastBones(boxes.data(), u32(boxes.size()), rows.data(), maker.Reach(), row(0), row(1), row(2), row(p.has_z ? 3 : 0), p.has_z, p.z_plus,
                                     127u, &looked);
    ++g.draws;
    g.past += sides != 0;
    g.looked += looked;
    g.boxes += boxes.size();
    if (round % 2 && movable && (sides >> side & 1))
      g.least = std::min(g.least, past);
    if (sides && !bent)  // (a box that names rows behind those that may be read: past none)
      CHECK(SidesPastBones(boxes.data(), u32(boxes.size()), rows.data(), maker.Reach() - 1, row(0), row(1), row(2), row(p.has_z ? 3 : 0), p.has_z, p.z_plus, 127u) == 0);
    u32 all = 127;  // the sides that every vertex is clearly past
    for (const Vertex &v : mesh) {
      if (!copies) {
        std::memcpy(m.attribute[0], v.position, 16);
        std::memcpy(m.attribute[p.skin.influence[0].number], v.number, 16);
        std::memcpy(m.attribute[p.skin.influence[0].weight], v.weight, 16);
      }
      m.index = float(v.index);
      m.outside = 0;
      m.Run();
      ++g.vertices;
      CHECK(m.exported && (!m.outside || bent));  // (a bit less, and a row is read whose weight is 0: it goes nowhere)
      const float x = m.position[0], y = m.position[1], z = m.position[2], w = m.position[3];
      const float planes[7] = {w + x, w - x, w + y, w - y, w, p.has_z ? z : 1.0f, p.has_z ? w - z : 1.0f};
      for (u32 k = 0; k < 7; ++k) {
        if ((sides >> k & 1) && !(planes[k] < 0)) {
          if (!g.wrong++)
            std::printf("%s: WRONG: sides %02X, a vertex at %g %g %g %g\n", name, sides, x, y, z, w);
        }
        if (round % 2 && movable && k == side && !(planes[k] < 0))
          g.off = std::max(g.off, past);
        if (!(planes[k] < 0))
          all &= ~(1u << k);
      }
    }
    g.missed += all && !sides;  // (boxes are no meshes: some are to be expected)
  }
}
// A shader on bones assembled here, as Nuts & Bolts' are: four halves "yxw1", the bones' numbers in NORMAL0, the weights in BLENDWEIGHT0; three rows of
// 64 bytes a bone, those of the second to the fourth under a predicate that their weight is not 0. 'how': 0 so; else what is not as it should be.
enum How { kRight, kOtherWeight, kNotZeroEverywhere, kStride, kTwice, kFirstByPredicate, kRowTwice, kColumns, kRaw, kNegative, kStale, kOtherBones, kHows };
struct Line {
  u32 w[3];
  bool fetch;
};
static std::vector<uint8_t> BytesOf(const std::vector<Line> &lines, const std::vector<u32> &elements) {
  // The blocks of six at the most, two to three words.
  const u32 blocks = u32((lines.size() + 5) / 6), first = (blocks + 1) / 2;
  std::vector<u32> cf;
  for (u32 b = 0; b < blocks; ++b) {
    const u32 count = std::min<u32>(6, u32(lines.size()) - b * 6);
    u32 sequence = 0;
    for (u32 i = 0; i < count; ++i)
      sequence |= u32(lines[b * 6 + i].fetch) << (i * 2);
    cf.insert(cf.end(), {(first + b * 6) | count << 12 | sequence << 16, (b + 1 == blocks ? 2u : 1u) << 12});
  }
  if (blocks & 1)
    cf.insert(cf.end(), {0, 0});
  std::vector<u32> physical;
  for (size_t i = 0; i < cf.size(); i += 4)
    physical.insert(physical.end(), {cf[i], cf[i + 1] | cf[i + 2] << 16, cf[i + 2] >> 16 | cf[i + 3] << 16});
  for (const Line &l : lines)
    physical.insert(physical.end(), l.w, l.w + 3);
  std::vector<u32> v = {0x102A1101, 0, 0, 0, 0, 0, 36, 0, 0, 0, 0, 0, 0, 0, 0, 0, u32(elements.size()), 0};
  for (const u32 e : elements)
    v.push_back(e + first);
  v[1] = u32(v.size()) * 4;
  v[2] = u32(physical.size()) * 4;
  v.insert(v.end(), physical.begin(), physical.end());
  std::vector<uint8_t> bytes;
  for (const u32 w : v)
    for (int s = 24; s >= 0; s -= 8)
      bytes.push_back(uint8_t(w >> s));
  return bytes;
}
struct Code {
  std::vector<Line> lines;
  std::vector<u32> elements;
  void Add(u32 a, u32 b, u32 c) { lines.push_back({{a, b, c}, false}); }
  void Fetch(u32 a, u32 b, u32 c, u32 usage) {
    elements.push_back(u32(lines.size()) | usage << 12);
    lines.push_back({{a, b, c}, true});
  }
  std::vector<uint8_t> Bytes() const { return BytesOf(lines, elements); }
};
static std::vector<uint8_t> OnBones(How how) {
  std::vector<Line> lines;
  std::vector<u32> elements;
  constexpr u32 kYxw1 = 1 | 0 << 3 | 3 << 6 | 5 << 9, kYxwz = 1 | 0 << 3 | 3 << 6 | 2 << 9, kXyzw = 0 | 1 << 3 | 2 << 6 | 3 << 9;
  const auto input = [&](u32 dst, u32 swizzle, u32 usage) {
    elements.push_back(u32(lines.size()) | usage << 12);  // (+ where the first instruction lies: below)
    lines.push_back({{dst << 12 | 1u << 19 | 31u << 20 | 2u << 25, swizzle, 0}, true});
  };
  input(1, kYxw1, 0);
  input(2, kYxwz, 3);
  input(3, kXyzw, 1);
  const auto row = [&](u32 dst, u32 lane, u32 k, bool predicate) {
    const u32 constant = how == kOtherBones && lane == 1 ? 84 : 85;
    lines.push_back({{2u << 5 | dst << 12 | 1u << 19 | constant / 3 << 20 | constant % 3 << 25 | lane << 30, kXyzw | 38u << 16 | (predicate ? 1u << 31 : 0),
                      (how == kStride ? 12u : 16u) | k * 4 << 8 | (predicate ? 1u << 31 : 0)}, true});
  };
  constexpr u32 kPredicate = 1u << 28 | 1u << 27;
  const auto lane_of = [](u32 lane) {  // the swizzle that reads one lane everywhere
    u32 s = 0;
    for (u32 i = 0; i < 4; ++i)
      s |= ((lane - i) & 3) << (i * 2);
    return s;
  };
  for (u32 k = 0; k < 3; ++k)
    row(4 + k, 0, k, false);
  for (u32 k = 0; k < 3; ++k)  // r8 + k = r4 + k * weight x
    lines.push_back({{Dst(8 + k, 15), lane_of(0) << 8, Vec(1, true, 4 + k, true, 3)}, false});
  for (u32 lane = 1; lane < 4; ++lane) {
    const u32 asks = how == kOtherWeight && lane == 2 ? 1 : how == kTwice && lane == 3 ? 2 : lane, scalar = how == kNotZeroEverywhere && lane == 3 ? 29 : 28;
    lines.push_back({{(Dst(0, 0) & ~(63u << 26)) | scalar << 26, ((asks + 1) & 3) << 6 | asks, Vec(2, true, 0, true, 0, true, 3)}, false});  // setp_ne of the weight
    for (u32 k = 0; k < 3; ++k)
      if (!(how == kStale && lane == 3))  // (then the rows are the third's, or the ones before when its weight is 0)
        row(4 + k, how == kTwice && lane == 3 ? 2 : lane, k, true);
    for (u32 k = 0; k < 3; ++k) {
      const u32 weight = how == kTwice && lane == 3 ? 2 : lane;
      lines.push_back({{Dst(8 + k, 15), kPredicate | lane_of(weight) << 8 | (how == kNegative && lane == 2 ? 1u << 26 : 0), Vec(11, true, 4 + k, true, 3, true, 8 + k)}, false});
    }
  }
  if (how == kFirstByPredicate)  // (what is added when some weight is not 0, and has no weight of that name)
    lines.push_back({{Dst(8, 15), kPredicate | lane_of(0) << 8, Vec(11, true, 4, true, 3, true, 8)}, false});
  for (u32 k = 0; k < 3; ++k)
    lines.push_back({{Dst(5, 1u << k), how == kColumns && k == 2 ? (1u | 3u << 2) << 16 : 0u, Vec(15, true, 1, true, 8 + (how == kRowTwice && k == 2 ? 1 : k))}, false});
  lines.push_back({{Dst(5, 8), 0, Vec(2, true, 1, true, 1)}, false});
  for (u32 k = 0; k < 4; ++k)
    lines.push_back({{Dst(62, 1u << k, true), 0, Vec(15, true, how == kRaw && k == 1 ? 1 : 5, false, k)}, false});
  return BytesOf(lines, elements);
}
static void AssembledOnBones() {
  const auto bytes = OnBones(kRight);
  const Program p = position_program::Make(bytes.data(), bytes.size(), true);
  CHECK(p && p.rows && p.skin.influences == 4 && p.skin.fetch == 85 && p.third == 3 && !p.uses_w);
  CHECK(p.skin.from[0] == 1 && p.skin.from[1] == 0 && p.skin.from[2] == 2 && p.skin.from[3] == 3);  // (a row's first column is the mesh's x: the attribute's y)
  CHECK(p.skin.influence[0].always && !p.skin.influence[1].always && !p.skin.influence[3].always);
  CHECK(p.skin.influence[0].number == 0x30 && p.skin.influence[0].number_lane == 1 && p.skin.influence[2].number_lane == 3 && p.skin.influence[2].weight_lane == 2);
  CHECK(!position_program::Make(bytes.data(), bytes.size()));  // (only when asked to)
  AgainstRows(bytes, "assembled on bones", 3000);
  CHECK(g_bones.shaders == 1);
  for (int how = kRight + 1; how < kHows; ++how) {
    const auto b = OnBones(How(how));
    const Program q = position_program::Make(b.data(), b.size(), true);
    if (how == kRowTwice) {  // (such a mean as well, but no matrix's rows behind it)
      CHECK(q && !q.rows);
    } else if (q) {
      std::printf("FAILED: a program of a shader that is not a mean of its bones (%d)\n", how);
      ++g_failed;
    }
  }
  for (int i = 0; i < 20000; ++i) {  // words changed at random: nothing read past the end; and what is taken all the same is right
    std::vector<uint8_t> bent = bytes;
    for (int k = 0; k < 1 + i % 3; ++k)
      bent[72 + g_random() % (bent.size() - 72)] ^= uint8_t(1u << (g_random() & 7));
    const Program q = position_program::Make(bent.data(), bent.size(), true);
    // (AgainstBones makes up vertices whose four numbers and weights are eight numbers.)
    u32 lanes[2] = {};
    bool apart = true;
    for (u32 k = 0; k < q.skin.influences; ++k) {
      const auto &f = q.skin.influence[k], &g = q.skin.influence[0];
      apart &= f.number == g.number && f.weight == g.weight && f.number != f.weight && !(lanes[0] >> f.number_lane & 1) && !(lanes[1] >> f.weight_lane & 1);
      lanes[0] |= 1u << f.number_lane, lanes[1] |= 1u << f.weight_lane;
    }
    if (q && q.rows && q.skin.influences && q.skin.from[3] == 3 && q.skin.fetch == 85 && apart && i < 3000)
      AgainstRows(bent, "assembled on bones, a bit changed", 8, true);
  }
}
static void BonesRefused() {  // what Add says of vertices that are not such means, and of a number that is none
  using namespace view_bones;
  Program p;
  p.refusal = position_program::Refusal::Taken;
  p.skin.influences = 2;
  p.skin.influence[0] = {0x20, 0, 0x10, 0, true};
  p.skin.influence[1] = {0x20, 1, 0x10, 1, false};
  for (u32 k = 0; k < 4; ++k)
    p.skin.from[k] = uint8_t(k);
  const auto ask = [&](float w0, float w1, float n0, float n1, float x = 0) {
    Maker maker(p);
    const float position[4] = {x, 2, 3, 1}, numbers[4] = {n0, n1, 0, 0}, weights[4] = {w0, w1, 0, 0};
    return maker.Add(position, [&](uint8_t a) { return a == 0x20 ? numbers : a == 0x10 ? weights : nullptr; });
  };
  using Why = Maker::Why;
  CHECK(ask(1, 0, 3, 9999) == Why::Taken);
  CHECK(ask(51 / 255.0f, 204 / 255.0f, 3, 4) == Why::Taken);
  CHECK(ask(51 / 255.0f, 203 / 255.0f, 3, 4) == Why::Weight);
  CHECK(ask(51 / 255.0f, 205 / 255.0f, 3, 4) == Why::Weight);
  CHECK(ask(-51 / 255.0f, 306 / 255.0f, 3, 4) == Why::Weight);
  CHECK(ask(0.5f, 0.5f, 3, 4) == Why::Weight);
  CHECK(ask(NAN, 1, 3, 4) == Why::Weight);
  CHECK(ask(1, 0, -1, 0) == Why::Number);
  CHECK(ask(1, 0, 1024, 0) == Why::Number);
  CHECK(ask(1, 0, 1.5f, 0) == Why::Number);
  CHECK(ask(0, 1, 5000, 0) == Why::Number);  // (the first is read whatever its weight is)
  CHECK(ask(1, 0, 3, 0, NAN) == Why::Position);
  p.uses_w = true;
  p.one = 2;
  CHECK(ask(1, 0, 3, 0) == Why::One);  // (the 1 is the third number: 3 here)
}

// A shader of copies assembled here, as Nuts & Bolts' are: what it does with the index is described at position_program.h's Copies.
enum Of { kSo, kOtherScale, kOtherLane, kNoFloor, kStepOfVertex, kNoAddress, kLate, kByLoop, kRowsApart, kTwoFetches, kOwnW, kOfs };
static std::vector<uint8_t> OfCopies(Of how) {
  Code c;
  constexpr u32 kYxw1 = 1 | 0 << 3 | 3 << 6 | 5 << 9, kYxwz = 1 | 0 << 3 | 3 << 6 | 2 << 9;
  const auto lane = [](u32 l) {  // the swizzle that reads one lane everywhere
    u32 s = 0;
    for (u32 i = 0; i < 4; ++i)
      s |= ((l - i) & 3) << (i * 2);
    return s;
  };
  c.Add(Dst(1, 1), lane(0) << 16 | lane(0) << 8, Vec(1, true, 0, false, 132));                                             // r1.x = index * scale.x
  if (how != kNoFloor)
    c.Add(Dst(1, 1), lane(0) << 16, Vec(10, true, 1, true, 0));                                                                       // r1.x = floor
  c.Add(Dst(2, 1), lane(0) << 16 | lane(how == kOtherLane ? 2 : 1) << 8 | lane(0), Vec(11, true, 1, false, how == kOtherScale ? 131 : 132, true, 0));
  c.Add(Dst(0, 15), lane(0) << 16, Vec(10, true, 1, true, 0));
  const auto fetch = [&] {
    c.Fetch(0u << 5 | 3u << 12 | 1u << 19 | 31u << 20 | 2u << 25, (how == kOwnW ? kYxwz : kYxw1) | 32u << 16, 5, 0);
  };
  fetch();
  if (how == kTwoFetches)
    c.Fetch(0u << 5 | 3u << 12 | 1u << 19 | 31u << 20 | 2u << 25, kYxw1 | 32u << 16, 5 | 1 << 8, 0);
  c.Add(Dst(2, 1), lane(0) << 16 | lane(3) << 8, Vec(1, true, how == kStepOfVertex ? 1 : 2, false, 132));                    // r2.x = copy * scale.w
  if (how != kNoAddress)
    c.Add(23u << 26, lane(0), Vec(2, true, 0, true, 0, true, 2));  // a0 = r2.x  (both lanes of the scalar half: x)
  if (how == kLate)
    c.Add(23u << 26, lane(0), Vec(2, true, 0, true, 0, true, 1));
  for (u32 k = 0; k < 3; ++k)
    c.Add(Dst(1, 1u << k), 1u << 31 | (how == kByLoop ? 0 : 1u << 29), Vec(15, true, 3, false, 133 + (how == kRowsApart && k == 2 ? 3 : k)));
  c.Add(Dst(3, 7), 0, Vec(2, true, 1, true, 1));
  for (u32 k = 0; k < 4; ++k)
    c.Add(Dst(62, 1u << k, true), 0, Vec(15, true, 3, false, k));
  return c.Bytes();
}
static void AssembledOfCopies() {
  const auto bytes = OfCopies(kSo);
  const Program p = position_program::Make(bytes.data(), bytes.size(), true);
  CHECK(p && p.rows && p.copies.on && !p.skin.influences && p.copies.scale == 132 && p.copies.vertex_lane == 0 && p.copies.less_lane == 1 && p.copies.step_lane == 3);
  CHECK(p.copies.base == 133 && p.copies.fetch == 95 && p.copies.stride == 5 && p.copies.offset == 0 && p.copies.format == 32 && p.copies.from[0] == 1 && p.copies.from[3] == 3);
  CHECK(!position_program::Make(bytes.data(), bytes.size()));  // (only when asked to)
  AgainstRows(bytes, "assembled of copies", 6000);
  CHECK(g_copies.shaders == 1);
  for (int how = kSo + 1; how < kOfs; ++how) {
    const auto b = OfCopies(Of(how));
    if (how == kOtherLane) {  // (the game's constant in another order: read so)
      const Program q = position_program::Make(b.data(), b.size(), true);
      CHECK(q && q.rows && q.copies.on && q.copies.less_lane == 2);
      continue;
    }
    if (const Program q = position_program::Make(b.data(), b.size(), true); q && (q.rows || q.copies.on)) {
      std::printf("FAILED: a program of a shader that does not take its index apart so (%d)\n", how);
      ++g_failed;
    }
  }
  for (int i = 0; i < 20000; ++i) {  // words changed at random: nothing read past the end; and what is taken all the same is right
    std::vector<uint8_t> bent = bytes;
    for (int k = 0; k < 1 + i % 3; ++k)
      bent[72 + g_random() % (bent.size() - 72)] ^= uint8_t(1u << (g_random() & 7));
    const Program q = position_program::Make(bent.data(), bent.size(), true);
    if (q && q.rows && q.copies.on && q.copies.fetch == 95 && q.copies.from[3] == 3 && q.copies.base >= 8 && i < 6000)
      AgainstRows(bent, "assembled of copies, a bit changed", 8, true);
  }
}
static void CopiesRefused() {  // which vertex and which rows an index names, and what is not by whole numbers
  position_program::Copies c;
  c.on = true;
  c.scale = 132, c.vertex_lane = 0, c.less_lane = 1, c.step_lane = 3, c.base = 133;
  const auto ask = [&](u32 index, float x, float y, float w) {
    const float scale[4] = {x, y, 0, w};
    u32 vertex = 999, row = 999;
    return view_bones::CopyOf(c, scale, index, vertex, row) ? int(vertex * 1000 + row) : -1;
  };
  CHECK(ask(0, 1 / 8.0f, -8, 3) == 133);
  CHECK(ask(8 * 5 + 7, 1 / 8.0f, -8, 3) == 5133 + 21);
  CHECK(ask(41, 1 / 49.0f, -49, 3) == -1);       // (copy 41's rows would end behind the constants)
  CHECK(ask(40, 1 / 49.0f, -49, 3) == 133 + 120);
  CHECK(ask(9, 1 / 8.0f, -8.5f, 3) == -1);
  CHECK(ask(9, 1 / 8.0f, -8, 0.5f) == -1);
  CHECK(ask(9, 1 / 8.0f, -16, 3) == -1);         // (a negative copy)
  CHECK(ask(9, NAN, -8, 3) == -1);
  CHECK(ask(9, 1 / 8.0f, -8, -3) == -1);
  CHECK(ask(1u << 24, 1 / 8.0f, -8, 3) == -1);
}

int main(int argc, char **argv) {
  CopiesRefused();
  BonesRefused();
  AssembledOnBones();
  AssembledOfCopies();
  if (argc == 2 && !std::strcmp(argv[1], "rows")) {  // (view_bones_test.py's planted faults)
    Told(g_bones, "bones");
    Told(g_copies, "copies");
    return g_failed != 0;
  }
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
      AgainstRows(std::vector<uint8_t>(c.begin(), c.end()), e.path().filename().string().c_str(), 400);
    }
    std::printf("%s: %d vertex shaders, %d programs, %d boxes past a side; %d boxes by rows, %d answers unlike the program's\n", argv[i], shaders,
                programs, past, g_rows, g_rows_differ);
  }
  std::printf("%d boxes at a side to within roundings: %d past by the rows alone, %d by the program alone; past for the rows from %.1f roundings on, "
              "the shader's arithmetic off by %.1f at the most, %d vertices kept of a box past\n",
              g_edge.boxes, g_edge.bolder, g_edge.timid, g_edge.least, g_edge.off, g_edge.wrong);
  CHECK(g_edge.boxes > 1000 && g_edge.bolder == 0 && g_edge.wrong == 0 && g_edge.least > 4 * g_edge.off);
  Told(g_bones, "bones");
  Told(g_copies, "copies");
  std::printf(g_failed ? "position_program_test: %d FAILED\n" : "position_program_test: ok\n", g_failed);
  return g_failed != 0;
}
