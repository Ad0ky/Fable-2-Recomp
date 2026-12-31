#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <span>
#include <vector>

// Port 2166 (2026-12-30; the idea of leaving a draw out that lies outside the view is pgr3-nx's, pgr3_gpu_view_cull, for its own shaders, and
// Sonic Unleashed's port has it for its list of shaders, gpu/draw_bounds.h): what a vertex shader does to its position, read out of its own
// microcode, for any game. A shader whose clip position is a sum of products of the POSITION0 attribute's components with constants (whatever
// the way there: four dots, multiply-adds, several matrices one after the other, a scale and a place) gives a short program over its
// constants; every other one (bones, a texture, a wave, a jump before the position) gives none and says why. No renderer in here
// (tools/tests/position_program_test.cpp).
//
// The program is the part of the shader that the exported x, y and w need, in the shader's order. Each of its values is 'wide': what the
// component is made of, a number for each of px, py, pz and 1. A product has one operand without any of the three (Make checks it, splitting an
// instruction whose lanes differ), so a value stays such a sum. The z of the position is left out: it says nothing about the four sides.
namespace renut::gpu::position_program {

enum class Refusal : uint8_t {
  Taken,
  Container,   // not a vertex shader's container, or its parts do not fit
  NoPosition,  // it exports no position, or not all of x, y and w at one place
  Fetch,       // a value of the position comes from another attribute, a texture or memory
  Index,       // the attribute is read by another index than the vertex's
  Flow,        // a jump, a loop or a call before the position
  Predicate,   // an instruction of it runs under a predicate
  Relative,    // a register or a constant by address (bones)
  Product,     // a product of two values of the position
  Opcode,      // another instruction, on a value of the position
  Long,        // more instructions or registers than are kept
  Count
};
inline const char *Name(Refusal r) {
  static constexpr const char *kNames[] = {"taken", "container", "no position", "another attribute", "another index", "a jump", "a predicate",
                                           "by address", "a product of two", "an instruction", "too long"};
  return uint32_t(r) < uint32_t(Refusal::Count) ? kNames[uint32_t(r)] : "?";
}

enum class Kind : uint8_t {
  MulAdd,  // dst.lanes = a * b + c  (b: the one without a position in it)
  Mul,
  Add,
  Move,
  Dot,     // every lane of dst = the sum over 'terms' lanes of a * b, + c.x with 'plus'
  // Of values without a position alone (of lane 'at' of each):
  One,     // 1 where 'a' is a number (the compilers' way to make a 1 of any value they have at hand: |a| >= 0)
  Max, Min, Rcp, Rsq, Sqrt, Seq, Sgt, Sge, Sne, Frc, Floor, Trunc, CndEq, CndGe, CndGt,
};
struct Source {
  uint8_t reg = 0;        // a constant, a register, or (place Literal) a number of 'literals'
  uint8_t place = 0;      // 0 a register, 1 a constant, 2 one of the shader's own numbers
  uint8_t swizzle = 0xE4; // the lane each lane reads
  uint8_t sign = 0;       // 1 negated, 2 absolute (before the negation)
};
struct Op {
  Kind kind = Kind::Move;
  uint8_t dst = 0, lanes = 0;
  uint8_t terms = 0;      // Dot
  uint8_t plus = 0;       // Dot: c is there
  uint8_t condition = 0;  // 0 always; else it runs when bool constant 'boolean' is (condition == 2)
  uint8_t boolean = 0;
  uint8_t own_w = 0;      // Move: the lanes that read the attribute's own w (the others of its last lane: 1)
  Source a, b, c;
};
static_assert(sizeof(Op) == 20);
inline uint32_t Operands(const Op &o) {
  switch (o.kind) {
  case Kind::Move: case Kind::One: case Kind::Rcp: case Kind::Rsq: case Kind::Sqrt: case Kind::Frc: case Kind::Floor: case Kind::Trunc:
    return 1;
  case Kind::MulAdd: case Kind::CndEq: case Kind::CndGe: case Kind::CndGt:
    return 3;
  case Kind::Dot:
    return o.plus ? 3 : 2;
  default:
    return 2;
  }
}

// banjo-nx (2026-12-30): what a shader does first whose vertices hang on bones, and which Make reads only when it is asked to: the position is
// put by a matrix that is the sum of up to four, each times a weight of the vertex's. The matrices lie in memory, 64 bytes from one to the next, three
// rows of four floats each, by a fetch constant and a number that the vertex has. A weight other than the first counts for nothing when it is 0
// (the shader asks). The rest of the program is of the position so put: x, y and z are the sum's rows with the attribute.
// Such a place is a mean of what each bone alone makes of the vertex as long as the weights are not negative and sum to 1, which whoever reads
// the vertices has to see to; and that the numbers lie inside the memory.
struct Skin {
  struct Influence {
    uint8_t number = 0xFF, number_lane = 0;  // the attribute (usage << 4 | index) and the component of it that is the bone's number
    uint8_t weight = 0xFF, weight_lane = 0;
    bool always = false;                     // it is added whatever the weight is
  };
  uint8_t influences = 0;  // 0: none, the program is of the attribute itself
  uint8_t fetch = 0;       // the vertex fetch constant that says where the bones are (0 to 95)
  uint8_t from[4] = {};    // the component of the attribute (0 to 2, 3 the 1) that column i of a row is multiplied with
  Influence influence[4];
};

// And a shader that draws many of one mesh at once, by indices alone (1,610 of Showdown Town's 4,400 draws a frame): vertex v of copy c has the
// index v * copies + c. It takes the two apart with a constant 'scale' of the game's: v = floor(index * scale.x), c = v * scale.y + index (-copies
// there), and puts the vertex by the rows that begin at the constant base + round(c * scale.w). The vertex it fetches itself.
struct Copies {
  bool on = false;
  uint8_t scale = 0, vertex_lane = 0, less_lane = 0, step_lane = 0;  // the constant and the lanes of it: x, y and w above
  uint8_t base = 0;
  uint8_t fetch = 0, stride = 0, offset = 0;  // the vertex fetch constant, and in it: words from one to the next, and where the position lies
  uint8_t format = 0;                         // 32: four halves, 57: three floats
  uint8_t from[4] = {};                       // as Skin::from
};

struct alignas(64) Program {  // (banjo-nx, 2026-12-30: what a draw reads of one that is rows is its first line)
  static constexpr uint32_t kMostOps = 48, kRegisters = 24;
  uint8_t x = 0, y = 0, z = 0, w = 0;  // register * 4 + lane of the exported position's
  bool has_z = false;              // z too (without it nothing is known of the near and far planes)
  uint8_t registers = 0;           // how many it has (0 is the attribute: x, y, z and 1)
  bool uses_w = false;             // it reads the attribute's w, which has to be 1 at every vertex
  // banjo-nx (2026-12-30): which component of the attribute the program's third number is: 2 the z, 3 the w. Four halves whose words are
  // swapped by 32 bits arrive as y, x, w, z, so a fetch of "yxw1" (178 of Nuts & Bolts' 409 programs) has the mesh's z in w and reads no z.
  uint8_t third = 2;
  // banjo-nx (2026-12-30): and which one has to be 1 with uses_w: 3 the w; 2 where such a fetch reads "zyxw" (18 shaders with bones).
  uint8_t one = 3;
  // The attributes it makes a 1 of (usage << 4 | index; 0xFF: none): what they hold has to be numbers.
  uint8_t ones[2] = {0xFF, 0xFF};
  // banjo-nx (2026-12-30): x, y, w (and z with has_z) are nothing but a dot of the attribute with a constant each, a matrix's rows (363 of
  // Nuts & Bolts' 409 programs): the constants 'row' in that order, and which byte of such a register, as the game keeps it, goes to each byte
  // of its factors of px, py, pz and 1; and a number of the shader's own that is added to z (137 of them take 0.0001 to 0.0008 off it).
  // view_box::SidesPastRows does these without going through 'ops'.
  bool rows = false;
  uint8_t row[4] = {};
  uint8_t bytes[16] = {};
  float z_plus = 0.0f;
  std::vector<Op> ops;
  std::vector<float> literals;     // four each
  uint32_t constants[8] = {};      // the ones it reads
  Refusal refusal = Refusal::Container;
  uint8_t why = 0;                 // Opcode: the instruction's number (vector, or 64 + scalar)
  Skin skin;                       // banjo-nx (2026-12-30): at the most one of the two
  Copies copies;
  bool Put() const { return skin.influences || copies.on; }  // the program is of the position after that, not of the attribute
  explicit operator bool() const { return refusal == Refusal::Taken; }
};

namespace detail {
inline uint32_t Word(const uint8_t *p) {
  uint32_t v;
  std::memcpy(&v, p, 4);
  return __builtin_bswap32(v);
}
inline float Float(uint32_t v) {
  float f;
  std::memcpy(&f, &v, 4);
  return f;
}

// What a register's component is made of, while the shader is walked.
enum : uint8_t { kPlain = 0, kWide = 1, kUnknown = 2 };  // without a position in it; a sum of the position's; neither
struct Lane {
  uint8_t type = kPlain;
  Refusal why = Refusal::Taken;  // kUnknown: what made it so
  uint8_t what = 0;
  uint8_t attribute = 0xFF;      // kUnknown: an attribute's component, as it was fetched; kVertexIndex
  // banjo-nx (2026-12-30), for Skin; a value that anything was done to has none of these.
  enum Tag : uint8_t { kNone, kPosition, kInput, kBone, kBlend, kIndex, kScaled, kVertex, kCopy, kStep };
  Tag tag = kNone;
  uint8_t component = 0;  // kPosition: of the program's register 0; kInput: of 'attribute'; kBone, kBlend: the row's column
  uint8_t row = 0;        // kBone, kBlend
  uint8_t influence = 0;  // kBone: the attribute's component that is its number; kBlend: the influences in it, a bit each
  uint8_t under = 0;      // it is this only while the predicate of that number holds (0: always)
  bool own_w = false;     // kPosition: the attribute's own w
  // kScaled (index * scale.x), kVertex (floor of it), kCopy, kStep (times scale.w): 'attribute' the constant, 'component' the lane of x, 'row' of y,
  // 'influence' of w.
  bool put = false;       // kWide: of the position the bones have put, not of the attribute
};
// Port 2185: the vertex's index, as the hardware leaves it in r0.x (no usage has the number). Always a number, so a 1 can be made of it: a
// 'sges' of |r0.x| gives w in the vertex shaders of half of Project Gotham Racing 4's draws.
inline constexpr uint8_t kVertexIndex = 0xFE;

class Maker {
public:
  Program Run(const uint8_t *container, size_t size, bool skin, bool one_is_z = false) {
    skins_ = skin;
    one_is_z_ = one_is_z;
    p_.refusal = Parse(container, size);
    if (p_.refusal != Refusal::Taken) {
      p_.ops.clear();
      p_.literals.clear();
    }
    return p_;
  }

private:
  Refusal Parse(const uint8_t *data, size_t size) {
    if (size < 36)
      return Refusal::Container;
    const uint32_t flags = Word(data), version = flags & 0xFFFFFF00u;
    // 0x0E (XDK 2135 and 2571) is laid out otherwise: XenosRecomp/container_0e.h. (0x10 has 0x11's shader info: d3d/hooks/shader.cpp.)
    const bool old = version == 0x102A0E00u;
    if ((!old && version != 0x102A1100u && version != 0x102A1000u) || (flags & 1) == 0)
      return Refusal::Container;
    const uint64_t virt = Word(data + 4), phys = Word(data + 8);
    const uint32_t definitions = Word(data + (old ? 12 : 20)), shader = Word(data + (old ? 20 : 24));
    if (virt + phys > size || uint64_t(shader) + 40 > virt)
      return Refusal::Container;
    const uint32_t code_at = old ? 0 : Word(data + shader), names = old ? 40 : 36;
    if (code_at >= phys)
      return Refusal::Container;
    const uint8_t *const code = data + virt + code_at;
    const uint32_t dwords = uint32_t((phys - code_at) / 4);
    // The attributes its fetches read.
    const uint32_t first = Word(data + shader + 24), count = Word(data + shader + 28);
    if (count > 64 || first > 256 || uint64_t(shader) + names + (uint64_t(first) + count) * 4 > virt)
      return Refusal::Container;
    for (uint32_t i = 0; i < count; ++i)
      elements_.push_back(Word(data + shader + names + (first + i) * 4));
    if (!(old ? Definitions0E(data, definitions, virt) : Definitions(data, definitions, virt, phys)))
      return Refusal::Container;

    for (uint32_t r = 0; r < 64; ++r)
      for (auto &lane : temps_[r])
        lane = Unknown(Refusal::Fetch);  // (nothing wrote it: the vertex's index and what the hardware leaves there)
    temps_[0][0].attribute = kVertexIndex;
    temps_[0][0].tag = Lane::kIndex;
    exports_left_ = PositionExports(code, dwords);
    bool flow = false, index = true;
    uint32_t end = dwords;
    for (uint32_t at = 0; at + 3 <= end; at += 3) {
      const uint32_t c0 = Word(code + at * 4), c1 = Word(code + at * 4 + 4), c2 = Word(code + at * 4 + 8);
      const uint32_t pair[2][2] = {{c0, c1 & 0xFFFF}, {(c1 >> 16) | (c2 << 16), c2 >> 16}};
      for (const auto &cf : pair) {
        const uint32_t opcode = (cf[1] >> 12) & 0xF;
        if (opcode >= 7 && opcode <= 11) {  // a loop, a call, a jump
          flow = true;
          continue;
        }
        if (!((opcode >= 1 && opcode <= 6) || opcode == 13 || opcode == 14))
          continue;
        const uint32_t address = cf[0] & 0xFFF, number = (cf[0] >> 12) & 7;
        if (address)
          end = std::min(end, address * 3);
        uint8_t condition = 0, boolean = 0;
        if (opcode == 3 || opcode == 4 || opcode == 13 || opcode == 14) {  // by a bool constant
          boolean = uint8_t((cf[1] >> 2) & 0xFF);
          condition = ((cf[1] >> 10) & 1) ? 2 : 1;
        }
        predicate_ = opcode == 5 || opcode == 6;  // by the predicate
        predicate_other_ = predicate_ && !((cf[1] >> 10) & 1);  // (where it does not hold)
        uint32_t sequence = (cf[0] >> 16) & 0xFFF;
        for (uint32_t i = 0; i < number; ++i, sequence >>= 2) {
          const uint32_t instruction = (address + i) * 3;
          if (instruction + 3 > dwords)
            return Refusal::Container;
          const uint32_t w[3] = {Word(code + instruction * 4), Word(code + instruction * 4 + 4), Word(code + instruction * 4 + 8)};
          if (sequence & 1)
            Fetch(w, address + i, index, condition, boolean);
          else
            Alu(w, index, condition, boolean);
          if (!(sequence & 1) && ExportsPosition(w[0]))
            --exports_left_;
          if (export_seen_ && !exports_left_)
            break;
        }
        if (export_seen_ && !exports_left_) {  // (whole, and nothing writes any of it again)
          if (flow)
            return Refusal::Flow;
          return Finish();
        }
      }
    }
    return flow ? Refusal::Flow : Refusal::NoPosition;
  }

  static bool ExportsPosition(uint32_t w0) { return ((w0 >> 15) & 1) && (w0 & 63) == 62 && ((w0 >> 16) & 0xFF); }
  // How many of the shader's instructions write the position: the walk ends behind the last one.
  static uint32_t PositionExports(const uint8_t *code, uint32_t dwords) {
    uint32_t count = 0, end = dwords;
    for (uint32_t at = 0; at + 3 <= end; at += 3) {
      const uint32_t c0 = Word(code + at * 4), c1 = Word(code + at * 4 + 4), c2 = Word(code + at * 4 + 8);
      const uint32_t pair[2][2] = {{c0, c1 & 0xFFFF}, {(c1 >> 16) | (c2 << 16), c2 >> 16}};
      for (const auto &cf : pair) {
        const uint32_t opcode = (cf[1] >> 12) & 0xF, address = cf[0] & 0xFFF, number = (cf[0] >> 12) & 7;
        if (!((opcode >= 1 && opcode <= 6) || opcode == 13 || opcode == 14))
          continue;
        if (address)
          end = std::min(end, address * 3);
        for (uint32_t i = 0; i < number; ++i)
          if (!((cf[0] >> (16 + i * 2)) & 1) && (address + i) * 3 + 3 <= dwords && ExportsPosition(Word(code + (address + i) * 12)))
            ++count;
      }
    }
    return count;
  }

  bool Definitions(const uint8_t *data, uint32_t at, uint64_t virt, uint64_t phys) {
    if (!at)
      return true;
    uint64_t d = uint64_t(at) + 20;
    while (d + 4 <= virt && Word(data + d)) {
      if (d + 8 > virt)
        return false;
      const uint32_t reg = Word(data + d) >> 16, count = Word(data + d) & 0xFFFF, from = Word(data + d + 4);
      if (uint64_t(from) + count * 4ull > phys)
        return false;
      for (uint32_t i = 0; i < (count + 3) / 4; ++i) {
        if (reg + i >= 256 || from + (i + 1) * 16ull > phys)
          continue;
        literal_at_[reg + i] = int16_t(p_.literals.size() / 4);
        for (uint32_t k = 0; k < 4; ++k)
          p_.literals.push_back(Float(Word(data + virt + from + i * 16 + k * 4)));
      }
      d += 8;
    }
    return d + 4 <= virt;
  }

  // {u16 offset from the device's constants, u16 words}, the values behind it; float registers from 0x300 on.
  bool Definitions0E(const uint8_t *data, uint32_t at, uint64_t virt) {
    if (!at)
      return true;
    if (uint64_t(at) + 24 > virt)
      return false;
    uint64_t d = uint64_t(at) + 24;
    const uint64_t end = std::min<uint64_t>(uint64_t(at) + 20 + Word(data + at + 16), virt);
    while (d + 4 <= end && Word(data + d)) {
      const uint32_t field = Word(data + d) >> 16, words = Word(data + d) & 0xFFFF;
      if (d + 4 + words * 4ull > virt)
        return false;
      if (!(field & 15) && field >= 0x300 && field < 0x1300)
        for (uint32_t i = 0; i < words / 4; ++i) {
          const uint32_t reg = ((field - 0x300) >> 4) + i;
          if (reg >= 256)
            break;
          literal_at_[reg] = int16_t(p_.literals.size() / 4);
          for (uint32_t k = 0; k < 4; ++k)
            p_.literals.push_back(Float(Word(data + d + 4 + i * 16 + k * 4)));
        }
      d += 4 + words * 4ull;
    }
    return true;
  }

  static Lane Unknown(Refusal why, uint8_t what = 0) {
    Lane l;
    l.type = kUnknown;
    l.why = why;
    l.what = what;
    return l;
  }
  // A lane written: by an instruction that may not run, what was there may still be.
  void Write(uint32_t reg, uint32_t lane, Lane value, bool sure) {
    Lane &to = temps_[reg][lane];
    if (!sure && value.under && value.tag == Lane::kBone) {  // (read only where the predicate holds: Of)
      to = value;
      return;
    }
    if (!sure && value.under && value.tag == Lane::kBlend && to.tag == Lane::kBlend && !to.under && to.row == value.row && to.component == value.component &&
        (value.influence & ~to.influence) == predicate_now_.adds && (to.influence & ~value.influence) == 0) {
      value.under = 0;  // (without the one whose weight is 0, or with it)
      to = value;
      return;
    }
    if (!sure) {
      value.tag = Lane::kNone;
      value.under = 0;
      if (value.type == kWide && to.type == kWide && value.put != to.put)
        value = Unknown(Refusal::Fetch);
      value.put |= to.type == kWide && to.put;
      if (to.type == kUnknown) {
        value = Unknown(to.why, to.what);  // (port 2185: it may be the new one, of which nothing is known)
      } else if (value.type != kUnknown)
        value.type = std::max(value.type, to.type);
    }
    to = value;
  }

  void Fetch(const uint32_t (&w)[3], uint32_t address, bool &index, uint8_t condition, uint8_t boolean) {
    const uint32_t opcode = w[0] & 0x1F, dst = (w[0] >> 12) & 0x3F, swizzle = w[1] & 0xFFF;
    const bool vertex = opcode == 0, mini = (w[1] >> 30) & 1, sure = !condition && !predicate_ && !(w[1] >> 31);
    if (vertex && !mini) {
      by_what_ = temps_[(w[0] >> 5) & 0x3F][(w[0] >> 30) & 3];
      if ((w[0] >> 11) & 1)
        by_what_ = {};
      constant_ = uint8_t(((w[0] >> 20) & 31) * 3 + ((w[0] >> 25) & 3));
      stride_ = uint8_t(w[2] & 0xFF);
    }
    if (vertex && !mini)
      by_index_ = ((w[0] >> 5) & 0x3F) == 0 && ((w[0] >> 30) & 3) == 0 && index && !((w[0] >> 11) & 1);
    if (opcode >= 24)  // (texture gradients and levels: no register)
      return;
    if ((w[0] >> 18) & 1) {  // to a register by address
      for (auto &r : temps_)
        for (auto &l : r)
          l = Unknown(Refusal::Relative);
      return;
    }
    uint8_t attribute = 0xFF;  // usage and index
    if (vertex)
      for (const uint32_t e : elements_)
        if ((e & 0xFFF) == address)
          attribute = uint8_t(((e >> 12) & 0xF) << 4 | ((e >> 16) & 0xF));
    const bool position = attribute == 0;  // POSITION0
    Refusal why = Refusal::Taken;
    if (!position)
      why = Refusal::Fetch;
    else if (!by_index_ && !(skins_ && !condition && FetchOfCopies(w)))
      why = Refusal::Index;
    else if (predicate_ || (w[1] >> 31))
      why = Refusal::Predicate;
    // banjo-nx (2026-12-30): a fetch that reads the attribute's w and not its z: the w is the program's third number (Program::third), as any
    // other component a box can hold. All of a shader's fetches of the position have to mean the same one.
    bool reads_z = false, reads_w = false;
    for (uint32_t i = 0; i < 4; ++i) {
      reads_z |= ((swizzle >> (i * 3)) & 7) == 2;
      reads_w |= ((swizzle >> (i * 3)) & 7) == 3;
    }
    if (why == Refusal::Taken && one_is_z_) {
      if (!reads_z || !reads_w)
        why = Refusal::Fetch;
      third_known_ = true;
      p_.third = 3;
      p_.one = 2;
    } else if (why == Refusal::Taken) {
      if (!third_known_ && (reads_z || reads_w)) {
        third_known_ = true;
        p_.third = reads_z ? 2 : 3;
      }
      if (reads_z && p_.third == 3)
        why = Refusal::Fetch;
    }
    const bool w_is_third = p_.third == 3;
    // The attribute is register 0 of the program (x, y, z, and 1 in the last lane); what the fetch gives is a move of its lanes, and zeros.
    Op move, zeros;
    move.kind = zeros.kind = Kind::Move;
    move.dst = zeros.dst = uint8_t(dst + 1);
    move.condition = zeros.condition = condition;
    move.boolean = zeros.boolean = boolean;
    move.a.swizzle = zeros.a.swizzle = 0;
    zeros.a.place = 2;
    zeros.a.reg = uint8_t(ZeroOne());
    uint32_t wide = 0;
    for (uint32_t i = 0; i < 4; ++i) {
      const uint32_t s = (swizzle >> (i * 3)) & 7;
      if (s == 7)
        continue;
      if (s == 4 || s == 6) {
        zeros.lanes |= uint8_t(1u << i);
      } else {
        const uint32_t from = s == 3 && w_is_third ? 2 : s == 2 && one_is_z_ ? 3 : std::min(s, 3u);  // (5: the one)
        move.lanes |= uint8_t(1u << i);
        move.a.swizzle |= uint8_t(from << (i * 2));
        move.own_w |= uint8_t(((s == 3 && !w_is_third) || (s == 2 && one_is_z_) ? 1u : 0u) << i);
        wide |= from != 3 ? 1u << i : 0;
      }
      if (dst == 0 && i == 0)
        index = false;
    }
    const Lane bone = vertex && attribute == 0xFF && !condition ? Bone(w) : Lane{};
    if (why == Refusal::Taken) {
      if (move.lanes)
        ops_.push_back(move);
      if (zeros.lanes)
        ops_.push_back(zeros);
    }
    for (uint32_t i = 0; i < 4; ++i) {
      if (!(((move.lanes | zeros.lanes) >> i) & 1))
        continue;
      Lane l;
      if (why == Refusal::Taken) {
        l.type = (wide >> i) & 1 ? kWide : kPlain;
        if ((move.lanes >> i) & 1) {
          l.tag = Lane::kPosition;
          l.component = (move.a.swizzle >> (i * 2)) & 3;
          l.own_w = (move.own_w >> i) & 1;
        }
      } else {
        l = Unknown(why);
        if (vertex && by_index_ && attribute != 0xFF && !condition && !predicate_ && !(w[1] >> 31))
          l.attribute = attribute;
        if (l.attribute != 0xFF && ((swizzle >> (i * 3)) & 7) < 4) {
          l.tag = Lane::kInput;
          l.component = (swizzle >> (i * 3)) & 7;
        }
        if (bone.tag == Lane::kBone && ((swizzle >> (i * 3)) & 7) < 4) {
          l = bone;
          l.component = (swizzle >> (i * 3)) & 7;
        }
      }
      Write(dst, i, l, sure);
    }
  }
  // banjo-nx (2026-12-30): what a fetch of a bone's row gives; without a tag when it is something else.
  Lane Bone(const uint32_t (&w)[3]) {
    const uint32_t offset = (w[2] >> 8) & 0x7FFFFF;
    if (!skins_ || by_what_.tag != Lane::kInput || !Holds(by_what_) || stride_ != 16 || ((w[1] >> 16) & 63) != 38 || ((w[1] >> 24) & 63) != 0 ||
        offset % 4 || offset > 8)
      return {};
    if (p_.skin.fetch != constant_ && fetches_)
      return {};
    fetches_ = true;
    p_.skin.fetch = constant_;
    Lane l = Unknown(Refusal::Fetch);
    l.tag = Lane::kBone;
    l.attribute = by_what_.attribute;
    l.influence = by_what_.component;
    l.row = uint8_t(offset / 4);
    if (predicate_ || (w[1] >> 31)) {
      if (predicate_other_ || ((w[1] >> 31) && !(w[2] >> 31)) || !predicate_now_.good)
        return {};
      l.under = predicate_now_.number;
    }
    return l;
  }
  // The position of a mesh drawn many times over, by the number of its vertex.
  bool FetchOfCopies(const uint32_t (&w)[3]) {
    const uint32_t format = (w[1] >> 16) & 63, offset = (w[2] >> 8) & 0x7FFFFF;
    if (by_what_.tag != Lane::kVertex || predicate_ || (w[1] >> 31) || (format != 32 && format != 57) || ((w[1] >> 24) & 63) != 0 || offset > 255 || !stride_)
      return false;
    Copies c = p_.copies;
    c.scale = by_what_.attribute;
    c.vertex_lane = by_what_.component;
    c.fetch = constant_;
    c.stride = stride_;
    c.offset = uint8_t(offset);
    c.format = uint8_t(format);
    if (fetches_ && std::memcmp(&c, &p_.copies, sizeof(c)) != 0)  // (one place for the position, and no bones beside it)
      return false;
    fetches_ = true;
    p_.copies = c;
    return true;
  }
  // Whether a value is what its tag says where the walk is now.
  bool Holds(const Lane &l) const { return !l.under || (predicate_now_.on && l.under == predicate_now_.number); }
  // A bone's row times a weight, and that added to the ones before (c: with 'plus').
  Lane Blend(const Lane &a, const Lane &b, const Lane &c, bool plus) {
    const Lane &bone = a.tag == Lane::kBone ? a : b, &weight = a.tag == Lane::kBone ? b : a;
    if (bone.tag != Lane::kBone || weight.tag != Lane::kInput)
      return {};
    Skin::Influence made{bone.attribute, bone.influence, weight.attribute, weight.component, !predicate_now_.on};
    uint32_t at = 0;
    while (at < p_.skin.influences && (p_.skin.influence[at].number != made.number || p_.skin.influence[at].number_lane != made.number_lane ||
                                       p_.skin.influence[at].weight != made.weight || p_.skin.influence[at].weight_lane != made.weight_lane))
      ++at;
    if (at == 4)
      return {};
    if (at == p_.skin.influences)
      p_.skin.influence[p_.skin.influences++] = made;
    p_.skin.influence[at].always |= made.always;
    Lane l = Unknown(Refusal::Fetch);
    l.tag = Lane::kBlend;
    l.component = bone.component;
    l.row = bone.row;
    l.influence = uint8_t(1u << at);
    if (plus) {
      if (c.tag != Lane::kBlend || c.under || c.row != l.row || c.component != l.component || (c.influence & l.influence))
        return {};
      l.influence |= c.influence;
    }
    if (predicate_now_.on) {  // (only by its own weight: nothing is lost where that is 0)
      if (!plus || !predicate_now_.good || predicate_now_.attribute != weight.attribute || predicate_now_.component != weight.component)
        return {};
      l.under = predicate_now_.number;
      predicate_now_.adds = uint8_t(1u << at);
    }
    return l;
  }
  // Four such in a dot with the position: what the bones make of it, one of its three numbers.
  bool Put(const Lane (&a)[4], const Lane (&b)[4], uint32_t mask, uint8_t to, uint8_t condition, Lane &result) {
    if (condition || predicate_)
      return false;
    uint8_t from[4] = {}, seen = 0, seen_of = 0;
    bool own_w = false;
    const Lane *first = nullptr;
    for (uint32_t i = 0; i < 4; ++i) {
      const Lane &row = a[i].tag == Lane::kBlend ? a[i] : b[i], &of = a[i].tag == Lane::kBlend ? b[i] : a[i];
      if (row.tag != Lane::kBlend || row.under || of.tag != Lane::kPosition || of.put)
        return false;
      if (first && (row.row != first->row || row.influence != first->influence))
        return false;
      first = &row;
      from[row.component] = of.component;
      seen |= uint8_t(1u << row.component);
      seen_of |= uint8_t(1u << of.component);
      own_w |= of.own_w;
    }
    if (seen != 15 || seen_of != 15 || (put_ && (put_ != first->influence || std::memcmp(from, p_.skin.from, 4) != 0)))
      return false;
    put_ = first->influence;
    std::memcpy(p_.skin.from, from, 4);
    put_w_ |= own_w;
    Op move;
    move.kind = Kind::Move;
    move.dst = to;
    move.lanes = uint8_t(mask);
    move.a.swizzle = uint8_t(first->row * 0x55);  // (register 0 is the position so put from here on)
    ops_.push_back(move);
    result = {};
    result.type = kWide;
    result.put = true;
    return true;
  }
  uint32_t ZeroOne() {
    if (zero_one_ < 0) {
      zero_one_ = int32_t(p_.literals.size() / 4);
      p_.literals.insert(p_.literals.end(), {0.0f, 1.0f, 0.0f, 0.0f});
    }
    return uint32_t(zero_one_);
  }

  bool Attribute(uint8_t attribute) {
    for (uint8_t &one : p_.ones)
      if (one == 0xFF || one == attribute) {
        one = attribute;
        return true;
      }
    return false;
  }

  // An operand: where it is, and the lane of it that lane i reads.
  struct Operand {
    Source s;
    bool relative = false;
  };
  Operand Register(uint32_t reg, bool select, uint32_t swizzle, bool negate, bool absolute, bool relative) const {
    Operand o;
    o.s.swizzle = 0;
    for (uint32_t i = 0; i < 4; ++i)
      o.s.swizzle |= uint8_t((((swizzle >> (i * 2)) + i) & 3) << (i * 2));
    if (select) {
      absolute = (reg & 0x80) != 0;
      o.relative = (reg & 0x40) != 0;
      o.s.reg = uint8_t((reg & 0x3F) + 1);
    } else {
      o.relative = relative;
      const int16_t literal = relative ? int16_t(-1) : literal_at_[reg & 0xFF];
      o.s.place = literal >= 0 ? 2 : 1;
      o.s.reg = uint8_t(literal >= 0 ? literal : int16_t(reg));
    }
    o.s.sign = uint8_t((negate ? 1 : 0) | (absolute ? 2 : 0));
    return o;
  }
  Lane Of(const Operand &o, uint32_t lane) const {
    if (o.relative)
      return Unknown(Refusal::Relative);
    if (o.s.place)
      return {};
    Lane l = temps_[(o.s.reg - 1) & 63][(o.s.swizzle >> (lane * 2)) & 3];
    if (l.type == kWide && (o.s.sign & 2))
      return Unknown(Refusal::Opcode, 127);
    if (o.s.sign || !Holds(l)) {
      l.tag = Lane::kNone;
      l.under = 0;
    }
    return l;
  }

  // The index taken apart: what lane i of an addition or a product is.
  Lane OfIndex(uint32_t opcode, const Operand &a, const Operand &b, const Operand &c, uint32_t i) const {
    const Lane la = Of(a, i), lb = Of(b, i);
    const Lane &l = la.tag ? la : lb;
    const Operand &k = la.tag ? b : a;
    if (k.relative || k.s.place != 1 || k.s.sign)
      return {};
    const uint8_t lane = (k.s.swizzle >> (i * 2)) & 3;
    Lane to = Unknown(Refusal::Index);
    to.attribute = k.s.reg;
    if (opcode == 1 && l.tag == Lane::kIndex) {
      to.tag = Lane::kScaled;
      to.component = lane;
    } else if (opcode == 11 && l.tag == Lane::kVertex && l.attribute == k.s.reg && Of(c, i).tag == Lane::kIndex) {
      to.tag = Lane::kCopy;
      to.component = l.component;
      to.row = lane;
    } else if (opcode == 1 && l.tag == Lane::kCopy && l.attribute == k.s.reg) {
      to.tag = Lane::kStep;
      to.component = l.component;
      to.row = l.row;
      to.influence = lane;
    } else {
      return {};
    }
    return to;
  }
  // A dot of the position with a copy's row: one of the numbers of where it is put.
  bool PutCopy(const Lane (&of)[4], const Operand &row, uint32_t mask, uint8_t to, uint8_t condition, Lane &result) {
    if (condition || predicate_ || !row.relative || row.s.place != 1 || row.s.sign || address_.tag != Lane::kStep || !by_a0_ || p_.skin.influences)
      return false;
    Copies c = p_.copies;
    if (!fetches_ || c.scale != address_.attribute || c.vertex_lane != address_.component)
      return false;
    c.less_lane = address_.row;
    c.step_lane = address_.influence;
    if (!c.on)
      c.base = row.s.reg;
    c.on = true;
    const uint32_t k = uint32_t(row.s.reg) - c.base;
    uint8_t seen = 0, seen_of = 0;
    for (uint32_t i = 0; i < 4; ++i) {
      if (of[i].tag != Lane::kPosition || of[i].put || of[i].own_w)
        return false;
      const uint32_t column = (row.s.swizzle >> (i * 2)) & 3;
      c.from[column] = of[i].component;
      seen |= uint8_t(1u << column);
      seen_of |= uint8_t(1u << of[i].component);
    }
    if (k > 2 || seen != 15 || seen_of != 15 || (p_.copies.on && std::memcmp(&c, &p_.copies, sizeof(c)) != 0))
      return false;
    p_.copies = c;
    put_ = 1;
    Op move;
    move.kind = Kind::Move;
    move.dst = to;
    move.lanes = uint8_t(mask);
    move.a.swizzle = uint8_t(k * 0x55);
    ops_.push_back(move);
    result = {};
    result.type = kWide;
    result.put = true;
    return true;
  }

  struct Result {
    Lane lane[4];
  };
  static Lane Join(const Lane &a, const Lane &b) {
    if (a.type == kUnknown)
      return Unknown(a.why, a.what);
    if (b.type == kUnknown)
      return Unknown(b.why, b.what);
    if (a.type == kWide && b.type == kWide && a.put != b.put)
      return Unknown(Refusal::Fetch);
    Lane l;
    l.type = std::max(a.type, b.type);
    l.put = (a.type == kWide && a.put) || (b.type == kWide && b.put);
    return l;
  }
  static Lane Product(const Lane &a, const Lane &b) {
    Lane l = Join(a, b);
    if (l.type != kUnknown && a.type == kWide && b.type == kWide)
      return Unknown(Refusal::Product);
    return l;
  }

  // The result of a vector instruction in lanes 'mask', written to 'to' (a register of the program).
  Result Vector(uint32_t opcode, const Operand &a, const Operand &b, const Operand &c, uint32_t mask, uint8_t to, uint8_t condition,
                uint8_t boolean) {
    Result r;
    Op op;
    op.dst = to;
    op.condition = condition;
    op.boolean = boolean;
    const auto set = [&](uint32_t lanes, Lane value) {
      for (uint32_t i = 0; i < 4; ++i)
        if ((lanes >> i) & 1)
          r.lane[i] = value;
    };
    const auto swapped = [](Op o) {
      std::swap(o.a, o.b);
      return o;
    };
    op.a = a.s;
    op.b = b.s;
    op.c = c.s;
    switch (opcode) {
    case 0:   // add
    case 1:   // mul
    case 11: { // mad
      const bool product = opcode != 0;
      op.kind = opcode == 0 ? Kind::Add : opcode == 1 ? Kind::Mul : Kind::MulAdd;
      uint32_t straight = 0, other = 0;
      for (uint32_t i = 0; i < 4; ++i) {
        if (!((mask >> i) & 1))
          continue;
        const Lane la = Of(a, i), lb = Of(b, i);
        r.lane[i] = product ? Product(la, lb) : Join(la, lb);
        if (opcode == 11)
          r.lane[i] = Join(r.lane[i], Of(c, i));
        if (product && (la.tag == Lane::kBone || lb.tag == Lane::kBone) && !condition)
          if (const Lane blend = Blend(la, lb, opcode == 11 ? Of(c, i) : Lane{}, opcode == 11); blend.tag)
            r.lane[i] = blend;
        if (skins_ && product && !condition && !predicate_)
          if (const Lane part = OfIndex(opcode, a, b, c, i); part.tag)
            r.lane[i] = part;
        (product && lb.type == kWide ? other : straight) |= 1u << i;
      }
      for (uint32_t turn = 0; turn < 2; ++turn) {
        const uint32_t lanes = turn ? other : straight;
        if (!lanes)
          continue;
        Op o = turn ? swapped(op) : op;
        o.lanes = uint8_t(lanes);
        ops_.push_back(o);
      }
      return r;
    }
    case 15: case 16: case 17: {  // dp4, dp3, dp2add
      op.kind = Kind::Dot;
      op.terms = opcode == 15 ? 4 : opcode == 16 ? 3 : 2;
      op.plus = opcode == 17;
      Lane all;
      if (op.terms == 4 && skins_) {
        const Lane rows[2][4] = {{Of(a, 0), Of(a, 1), Of(a, 2), Of(a, 3)}, {Of(b, 0), Of(b, 1), Of(b, 2), Of(b, 3)}};
        if (Put(rows[0], rows[1], mask, to, condition, all) || PutCopy(rows[0], b, mask, to, condition, all) || PutCopy(rows[1], a, mask, to, condition, all)) {
          set(mask, all);
          return r;
        }
      }
      bool wide_a = false, wide_b = false;
      for (uint32_t i = 0; i < op.terms; ++i) {
        const Lane la = Of(a, i), lb = Of(b, i);
        all = Join(all, Product(la, lb));
        wide_a |= la.type == kWide;
        wide_b |= lb.type == kWide;
      }
      if (op.plus)
        all = Join(all, Of(c, 0));
      if (all.type != kUnknown && wide_a && wide_b)  // (each lane one, but not the same one: not split)
        all = Unknown(Refusal::Product);
      if (wide_b)
        op = swapped(op);
      op.lanes = uint8_t(mask);
      ops_.push_back(op);
      set(mask, all);
      return r;
    }
    default:
      break;
    }
    // banjo-nx (2026-12-30): a choice by numbers of the shader's own: which operand each lane takes is known (the compilers' way to put two
    // registers together in one instruction). Only of a skin's program, as Several is.
    if (skins_ && opcode == 12 && a.s.place == 2) {
      for (uint32_t turn = 0; turn < 2; ++turn) {
        uint32_t lanes = 0;
        for (uint32_t i = 0; i < 4; ++i)
          if (((mask >> i) & 1) && (p_.literals[a.s.reg * 4u + ((a.s.swizzle >> (i * 2)) & 3)] == 0.0f) == (turn == 0)) {
            lanes |= 1u << i;
            r.lane[i] = Of(turn ? c : b, i);
          }
        op.kind = Kind::Move;
        op.lanes = uint8_t(lanes);
        op.a = turn ? c.s : b.s;
        op.b = op.c = {};
        if (lanes)
          ops_.push_back(op);
      }
      return r;
    }
    static constexpr struct { uint8_t opcode; Kind kind; uint8_t operands; } kPlainOnes[] = {
        {2, Kind::Max, 2}, {29, Kind::Max, 2}, {3, Kind::Min, 2}, {4, Kind::Seq, 2}, {5, Kind::Sgt, 2}, {6, Kind::Sge, 2}, {7, Kind::Sne, 2},
        {8, Kind::Frc, 1}, {9, Kind::Trunc, 1}, {10, Kind::Floor, 1}, {12, Kind::CndEq, 3}, {13, Kind::CndGe, 3}, {14, Kind::CndGt, 3}};
    for (const auto &k : kPlainOnes) {
      if (k.opcode != opcode)
        continue;
      const bool move = k.operands == 2 && (opcode == 2 || opcode == 3 || opcode == 29) && std::memcmp(&op.a, &op.b, sizeof(Source)) == 0;
      op.kind = move ? Kind::Move : k.kind;
      op.lanes = uint8_t(mask);
      ops_.push_back(op);
      for (uint32_t i = 0; i < 4; ++i) {
        if (!((mask >> i) & 1))
          continue;
        Lane l = Of(a, i);
        if (!move) {
          if (k.operands > 1)
            l = Join(l, Of(b, i));
          if (k.operands > 2)
            l = Join(l, Of(c, i));
          if (l.type == kWide)
            l = Unknown(Refusal::Opcode, uint8_t(opcode));
          if (const Lane from = Of(a, i); opcode == 10 && (from.tag == Lane::kScaled || from.tag == Lane::kVertex) && !condition) {
            l = from;  // (of a whole number once more: the same)
            l.tag = Lane::kVertex;
          }
        }
        r.lane[i] = l;
      }
      return r;
    }
    set(mask, Unknown(Refusal::Opcode, uint8_t(opcode)));
    return r;
  }

  static constexpr uint8_t kPrevious = 66;  // the register the last scalar result is kept in
  static constexpr uint8_t kScratch = 67;   // and one for a vector result while the scalar half reads what was there

  // The scalar half: its one result, in the register kPrevious.
  void Scalar(uint32_t opcode, const uint32_t (&w)[3], bool const1_relative, bool const0_relative, bool saturate, uint8_t condition,
              uint8_t boolean) {
    const uint32_t swizzle = w[1] & 0xFF, src3 = w[2] & 0xFF;
    const bool select3 = (w[2] >> 29) & 1, negate = (w[1] >> 24) & 1, absolute = (w[0] >> 7) & 1;
    const bool sure = !condition && !predicate_;
    Lane result = Unknown(Refusal::Opcode, uint8_t(64 + opcode));
    // As lane 0 of an operand: the swizzle's lane there is what the translator's SCALAR_0 and SCALAR_1 read.
    const auto lane_of = [&](uint32_t reg, bool select, uint32_t lane, bool abs, bool relative) {
      Operand o = Register(reg, select, 0, negate, abs, relative);
      o.s.swizzle = uint8_t(lane * 0x55);
      return o;
    };
    const uint32_t before = uint32_t(!((w[2] >> 31) & 1)) + uint32_t(!((w[2] >> 30) & 1));  // the constants the vector half reads
    const bool relative = before == 0 ? const0_relative : const1_relative;
    Operand a = lane_of(src3, select3, ((swizzle >> 6) + 3) & 3, absolute, relative);
    Operand b = lane_of(src3, select3, swizzle & 3, absolute, relative);
    if (opcode >= 42 && opcode <= 47) {  // a constant and a register
      a = lane_of(src3, false, ((swizzle >> 6) + 3) & 3, absolute, relative);
      b = lane_of((opcode & 1) | (uint32_t(select3) << 1) | (swizzle & 0x3C), true, swizzle & 3, absolute, false);
      if (absolute)
        b.s.sign |= 2;
    }
    Operand previous;
    previous.s.reg = kPrevious;
    previous.s.swizzle = 0;
    const Lane last = previous_;
    Op op;
    op.dst = kPrevious;
    op.lanes = 1;
    op.condition = condition;
    op.boolean = boolean;
    op.a = a.s;
    op.b = b.s;
    const Lane la = Of(a, 0), lb = Of(b, 0);
    const auto take = [&](Kind kind, Lane l) {
      op.kind = kind;
      result = l;
      if (result.type != kUnknown)
        ops_.push_back(op);
    };
    const auto plain = [&](Kind kind, bool two) {
      const Lane l = two ? Join(la, lb) : la;
      if (l.type == kWide)
        return;
      take(kind, l);
    };
    switch (opcode) {
    case 0: case 44: case 45: take(Kind::Add, Join(la, lb)); break;
    case 25: case 46: case 47: op.b.sign ^= 1; take(Kind::Add, Join(la, lb)); break;
    case 1: op.b = previous.s; take(Kind::Add, Join(la, last)); break;
    case 26: op.b = previous.s; op.b.sign = 1; take(Kind::Add, Join(la, last)); break;
    case 2: case 42: case 43:
      if (lb.type == kWide)
        std::swap(op.a, op.b);
      take(Kind::Mul, Product(la, lb));
      break;
    case 3:
      op.b = previous.s;
      if (last.type == kWide)
        std::swap(op.a, op.b);
      take(Kind::Mul, Product(la, last));
      break;
    case 5: case 6: case 23: case 24:
      if (std::memcmp(&op.a, &op.b, sizeof(Source)) == 0)
        take(Kind::Move, la);
      else
        plain(opcode == 6 ? Kind::Min : Kind::Max, true);
      break;
    case 9:  // sges: |a| >= 0 is 1 for every number, whatever 'a' is made of
      if ((op.a.sign & 3) == 2) {
        Operand bare = a;
        bare.s.sign = 0;
        const Lane of = Of(bare, 0);
        if (of.type != kUnknown) {
          op.a.sign = 0;
          take(Kind::One, {});
        } else if (of.attribute == kVertexIndex || (of.attribute != 0xFF && Attribute(of.attribute))) {
          op.kind = Kind::Move;
          op.a = {};
          op.a.place = 2;
          op.a.reg = uint8_t(ZeroOne());
          op.a.swizzle = 0x55;
          take(Kind::Move, {});
        }
      }
      break;
    case 11: plain(Kind::Frc, false); break;
    case 12: plain(Kind::Trunc, false); break;
    case 13: plain(Kind::Floor, false); break;
    case 19: plain(Kind::Rcp, false); break;
    case 22: plain(Kind::Rsq, false); break;
    case 40: plain(Kind::Sqrt, false); break;
    default: break;
    }
    if (opcode >= 27 && opcode <= 34) {  // (it sets the predicate, for the instructions behind this one)
      predicate_next_ = {};
      predicate_next_.set = true;
      if (opcode == 28 && sure && la.tag == Lane::kInput && !la.under) {
        predicate_next_.good = true;
        predicate_next_.attribute = la.attribute;
        predicate_next_.component = la.component;
      }
    }
    if (opcode == 23 || opcode == 24)  // (the address: round to the nearest, or down)
      address_ = opcode == 23 && sure && la.tag == Lane::kStep && lb.tag == Lane::kStep && std::memcmp(&a.s, &b.s, sizeof(Source)) == 0 ? la : Lane{};
    if (saturate)
      result = Unknown(Refusal::Opcode, uint8_t(64 + opcode));
    if (!sure && result.type == kWide && last.type == kWide && result.put != last.put)
      result = Unknown(Refusal::Fetch);
    if (!sure) {
      if (predicate_)
        result = Unknown(Refusal::Predicate);
      else if (last.type == kUnknown)
        result = last;
      else if (result.type != kUnknown) {
        result.type = std::max(result.type, last.type);
        result.put |= last.type == kWide && last.put;
        result.tag = Lane::kNone;
      }
    }
    previous_ = result;
  }

  void Alu(const uint32_t (&w)[3], bool &index, uint8_t condition, uint8_t boolean) {
    const uint32_t vector_dst = w[0] & 0x3F, scalar_dst = (w[0] >> 8) & 0x3F;
    const bool exports = (w[0] >> 15) & 1;
    uint32_t vector_mask = (w[0] >> 16) & 0xF, scalar_mask = (w[0] >> 20) & 0xF;
    const bool vector_saturate = (w[0] >> 24) & 1, scalar_saturate = (w[0] >> 25) & 1;
    const uint32_t scalar = w[0] >> 26, vector = (w[2] >> 24) & 0x1F;
    const bool predicated = (w[1] >> 28) & 1, absolute = (w[0] >> 7) & 1;
    const bool const1_relative = (w[1] >> 30) & 1, const0_relative = (w[1] >> 31) & 1;
    if (exports && vector_dst != 62)  // another output: only what the scalar half leaves behind counts
      vector_mask = scalar_mask = 0;
    const bool sel1 = (w[2] >> 31) & 1, sel2 = (w[2] >> 30) & 1, sel3 = (w[2] >> 29) & 1;
    uint32_t constants = 0;
    const auto relative = [&](bool select) { return select ? false : constants++ == 0 ? const0_relative : const1_relative; };
    const bool rel1 = relative(sel1), rel2 = relative(sel2), rel3 = relative(sel3);
    const Operand a = Register((w[2] >> 16) & 0xFF, sel1, (w[1] >> 16) & 0xFF, (w[1] >> 26) & 1, absolute, rel1);
    const Operand b = Register((w[2] >> 8) & 0xFF, sel2, (w[1] >> 8) & 0xFF, (w[1] >> 25) & 1, absolute, rel2);
    const Operand c = Register(w[2] & 0xFF, sel3, w[1] & 0xFF, (w[1] >> 24) & 1, absolute, rel3);
    const bool was = predicate_;
    predicate_ |= predicated;
    const bool sure = !condition && !predicate_;
    predicate_now_.on = predicate_ && predicate_now_.good && !predicate_other_ && !(predicated && !((w[1] >> 27) & 1));
    predicate_now_.adds = 0;
    predicate_next_ = {};
    by_a0_ = (w[1] >> 29) & 1;

    // Both halves read the registers as they were before the instruction: the vector's result goes to a register of its own first.
    Result v;
    if (vector_mask) {
      v = Vector(vector, a, b, c, vector_mask, kScratch, condition, boolean);
      for (uint32_t i = 0; i < 4; ++i)
        if ((vector_mask >> i) & 1) {
          if (vector_saturate)
            v.lane[i] = Unknown(Refusal::Opcode, uint8_t(vector));
          if (predicate_ && (v.lane[i].tag != Lane::kBlend || !v.lane[i].under))
            v.lane[i] = Unknown(Refusal::Predicate);
        }
    }
    if (vector == 29)
      address_ = {};
    if (scalar != 50)
      Scalar(scalar, w, const1_relative, const0_relative, scalar_saturate, condition, boolean);
    const auto store = [&](uint32_t reg, uint32_t mask, uint8_t from, auto lane) {
      Op move;
      move.kind = Kind::Move;
      move.dst = uint8_t(reg + 1);
      move.lanes = uint8_t(mask);
      move.a.reg = from;
      move.a.swizzle = from == kPrevious ? 0 : 0xE4;
      move.condition = condition;
      move.boolean = boolean;
      ops_.push_back(move);
      for (uint32_t i = 0; i < 4; ++i)
        if ((mask >> i) & 1)
          Write(reg, i, lane(i), sure);
    };
    if (!exports && ((vector_mask && ((w[0] >> 6) & 1)) || (scalar_mask && ((w[0] >> 14) & 1)))) {  // to a register by address
      for (auto &r : temps_)
        for (auto &l : r)
          l = Unknown(Refusal::Relative);
    } else {
      const uint32_t to = exports ? kExport : vector_dst, scalar_to = exports ? kExport : scalar_dst;
      if (exports && (vector_mask & scalar_mask)) {  // (a lane of both is 1 there: not looked at)
        for (auto &l : temps_[kExport])
          l = Unknown(Refusal::NoPosition);
        vector_mask = scalar_mask = 0;
      }
      if (vector_mask)
        store(to, vector_mask, kScratch, [&](uint32_t i) { return v.lane[i]; });
      if (scalar_mask)
        store(scalar_to, scalar_mask, kPrevious, [&](uint32_t) { return previous_; });
      if (!exports && ((vector_dst == 0 && (vector_mask & 1)) || (scalar_dst == 0 && (scalar_mask & 1))))
        index = false;
      if (exports && vector_dst == 62) {
        exported_ |= (vector_mask | scalar_mask) & 0xF;
        conditional_export_ |= !sure;
      }
    }
    // The position is whole when x, y and w are there; one that a bool constant chooses between two instructions goes on.
    if ((exported_ & 0xB) == 0xB && !conditional_export_)
      export_seen_ = true;
    predicate_ = was;
    predicate_now_.on = false;
    if (predicate_next_.set || (vector >= 20 && vector <= 23 && vector_mask)) {
      const uint8_t number = uint8_t(predicate_now_.number + 1);
      predicate_now_ = predicate_next_;
      predicate_now_.number = number;
      if (!number)  // (none has 255 of them)
        skins_ = false;
    }
  }

  // ---- From the instructions as they came to the program: what x, y, w and z need of them, without the moves.
  static uint32_t LanesRead(const Op &o, uint32_t operand) {  // of its lanes, before the swizzle
    return o.kind != Kind::Dot ? o.lanes : operand == 2 ? 1u : (1u << o.terms) - 1;
  }
  static uint32_t LanesOf(const Source &s, uint32_t lanes) {  // the register's
    uint32_t of = 0;
    for (uint32_t i = 0; i < 4; ++i)
      if ((lanes >> i) & 1)
        of |= 1u << ((s.swizzle >> (i * 2)) & 3);
    return of;
  }
  static Source *Operand3(Op &o, uint32_t k) { return k == 0 ? &o.a : k == 1 ? &o.b : &o.c; }
  static const Source &Operand3(const Op &o, uint32_t k) { return k == 0 ? o.a : k == 1 ? o.b : o.c; }

  // Each instruction keeps the lanes that are read of it; one that is not read goes. The last register written is the position's.
  static void Trim(std::vector<Op> &ops, uint8_t out, uint32_t lanes) {
    std::vector<uint8_t> live(ops.size(), 0);
    struct Want {
      uint32_t at;
      uint8_t reg, lanes;
    };
    std::vector<Want> stack = {{uint32_t(ops.size()), out, uint8_t(lanes)}};
    while (!stack.empty()) {
      const Want want = stack.back();
      stack.pop_back();
      uint32_t left = want.lanes;
      for (uint32_t m = want.at; m-- > 0 && left;) {
        const Op &o = ops[m];
        const uint32_t take = o.dst == want.reg ? o.lanes & left : 0;
        if (!take)
          continue;
        if (!o.condition)
          left &= ~take;
        if ((take & ~uint32_t(live[m])) == 0)
          continue;
        live[m] |= uint8_t(take);
        Op part = o;
        part.lanes = live[m];
        for (uint32_t k = 0; k < Operands(o); ++k)
          if (const Source &s = Operand3(o, k); !s.place && s.reg)
            stack.push_back({m, s.reg, uint8_t(LanesOf(s, LanesRead(part, k)))});
      }
    }
    size_t n = 0;
    for (size_t m = 0; m < ops.size(); ++m)
      if (live[m]) {
        Op o = ops[m];
        o.lanes = live[m];
        ops[n++] = o;
      }
    ops.resize(n);
  }

  // The instruction that wrote all of 'lanes' of 'reg' last before 'at', for certain; -1: several, or perhaps not.
  static int Writer(const std::vector<Op> &ops, size_t at, uint8_t reg, uint32_t lanes) {
    for (size_t m = at; m-- > 0;)
      if (ops[m].dst == reg && (ops[m].lanes & lanes))
        return !ops[m].condition && (ops[m].lanes & lanes) == lanes ? int(m) : -1;
    return -1;
  }
  static bool Written(const std::vector<Op> &ops, size_t from, size_t to, uint8_t reg, uint32_t lanes) {
    for (size_t m = from; m < to; ++m)
      if (ops[m].dst == reg && (ops[m].lanes & lanes))
        return true;
    return false;
  }

  // banjo-nx (2026-12-30): the same where each lane has a move of its own, all of one register's (the three numbers of a position that bones put).
  static bool Several(const std::vector<Op> &ops, size_t n, Source &s, uint32_t read, uint32_t lanes) {
    Source to;
    uint8_t of[4] = {};
    bool first = true;
    for (uint32_t lane = 0; lane < 4; ++lane) {
      if (!((lanes >> lane) & 1))
        continue;
      const int m = Writer(ops, n, s.reg, 1u << lane);
      if (m < 0 || ops[size_t(m)].kind != Kind::Move || ((ops[size_t(m)].own_w >> lane) & 1))
        return false;
      const Source &from = ops[size_t(m)].a;
      of[lane] = (from.swizzle >> (lane * 2)) & 3;
      if (!first && (from.place != to.place || from.reg != to.reg || from.sign != to.sign))
        return false;
      if (!from.place && Written(ops, size_t(m), n, from.reg, 1u << of[lane]))
        return false;
      to = from;
      first = false;
    }
    if (first)
      return false;
    to.swizzle = 0;
    for (uint32_t i = 0; i < 4; ++i)
      to.swizzle |= uint8_t((((read >> i) & 1) ? of[(s.swizzle >> (i * 2)) & 3] : 0) << (i * 2));
    to.sign = (s.sign & 2) ? s.sign : uint8_t(to.sign ^ (s.sign & 1));
    s = to;
    return true;
  }

  // An operand that a move made is read where the move read it.
  bool Through(std::vector<Op> &ops) {
    bool any = false;
    for (size_t n = 0; n < ops.size(); ++n)
      for (uint32_t k = 0; k < Operands(ops[n]); ++k) {
        Source &s = *Operand3(ops[n], k);
        if (s.place || !s.reg)
          continue;
        const uint32_t read = LanesRead(ops[n], k), lanes = LanesOf(s, read);
        const int m = Writer(ops, n, s.reg, lanes);
        if (m < 0 && p_.Put() && Several(ops, n, s, read, lanes)) {
          any = true;
          continue;
        }
        if (m < 0 || ops[size_t(m)].kind != Kind::Move)
          continue;
        const Source &from = ops[size_t(m)].a;
        const uint32_t behind = LanesOf(from, lanes);
        if (!from.place && Written(ops, size_t(m), n, from.reg, behind))  // (the move itself counts: r1.xy = r1.yx)
          continue;
        Source to = from;
        to.swizzle = 0;
        uint32_t own_w = 0;
        for (uint32_t i = 0; i < 4; ++i) {
          const uint32_t lane = (s.swizzle >> (i * 2)) & 3;
          to.swizzle |= uint8_t(((from.swizzle >> (lane * 2)) & 3) << (i * 2));
          own_w |= ((read >> i) & 1) && ((ops[size_t(m)].own_w >> lane) & 1) ? 1u << i : 0;
        }
        to.sign = (s.sign & 2) ? s.sign : uint8_t(from.sign ^ (s.sign & 1));
        s = to;
        // (An instruction that reads the attribute's own w through a move: the program does, whichever instruction it is.)
        ops[n].own_w |= uint8_t(own_w);
        any = true;
      }
    return any;
  }

  // An instruction whose result a move only hands on writes there itself.
  static bool Back(std::vector<Op> &ops) {
    for (size_t n = 0; n < ops.size(); ++n) {
      const Op move = ops[n];
      if (move.kind != Kind::Move || move.a.place || !move.a.reg || move.a.sign || move.condition || move.a.reg == move.dst)
        continue;
      const uint32_t lanes = LanesOf(move.a, move.lanes);
      const int m = Writer(ops, n, move.a.reg, lanes);
      if (m < 0 || ops[size_t(m)].lanes != lanes)
        continue;
      Op made = ops[size_t(m)];
      const bool dot = made.kind == Kind::Dot;
      // Every lane of a dot is the same; of the others lane i goes where the move takes it, once.
      uint32_t to[4] = {4, 4, 4, 4}, twice = 0;
      for (uint32_t i = 0; i < 4; ++i)
        if ((move.lanes >> i) & 1) {
          uint32_t &t = to[(move.a.swizzle >> (i * 2)) & 3];
          twice |= t != 4;
          t = i;
        }
      if (twice && !dot)
        continue;
      // Nobody else reads the result, and nobody reads or writes the new place in between.
      bool ok = !Written(ops, size_t(m) + 1, n, move.dst, move.lanes);
      for (size_t k = size_t(m) + 1; ok && k < n; ++k)
        ok = !Reads(ops[k], move.dst, move.lanes);
      for (size_t k = size_t(m) + 1; ok && k < ops.size(); ++k) {
        ok = k == n || !Reads(ops[k], made.dst, lanes);
        if (k > n && ops[k].dst == made.dst && !ops[k].condition && (ops[k].lanes & lanes) == lanes)
          break;
      }
      if (!ok)
        continue;
      if (!dot)
        for (uint32_t k = 0; k < Operands(made); ++k) {
          Source &s = *Operand3(made, k);
          uint32_t swizzle = 0;
          for (uint32_t i = 0; i < 4; ++i)
            if (to[i] != 4)
              swizzle |= ((s.swizzle >> (i * 2)) & 3u) << (to[i] * 2);
          s.swizzle = uint8_t(swizzle);
        }
      uint32_t own_w = 0;
      for (uint32_t i = 0; i < 4; ++i)
        own_w |= to[i] != 4 && ((made.own_w >> i) & 1) ? 1u << to[i] : 0;
      made.own_w = uint8_t(dot ? made.own_w : own_w);
      made.dst = move.dst;
      made.lanes = move.lanes;
      ops[size_t(m)] = made;
      ops.erase(ops.begin() + ptrdiff_t(n));
      return true;
    }
    return false;
  }
  static bool Reads(const Op &o, uint8_t reg, uint32_t lanes) {
    for (uint32_t k = 0; k < Operands(o); ++k)
      if (const Source &s = Operand3(o, k); !s.place && s.reg == reg && (LanesOf(s, LanesRead(o, k)) & lanes))
        return true;
    return false;
  }
  // A 1 made of a value that the position needs anyway: a value that is no number makes the position none too, and the draw is drawn.
  void Ones(std::vector<Op> &ops) {
    for (size_t n = 0; n < ops.size(); ++n) {
      Op &o = ops[n];
      if (o.kind != Kind::One || o.a.place)
        continue;
      const uint32_t lanes = LanesOf(o.a, o.lanes);
      const int m = o.a.reg ? Writer(ops, n, o.a.reg, lanes) : -1;
      bool other = !o.a.reg;  // (the attribute: its box is of numbers)
      for (size_t k = size_t(m) + 1; m >= 0 && !other && k < ops.size(); ++k) {
        other = k != n && ops[k].kind != Kind::One && Reads(ops[k], o.a.reg, lanes);
        if (ops[k].dst == o.a.reg && (ops[k].lanes & lanes))
          break;
      }
      if (!other)
        continue;
      o.kind = Kind::Move;
      o.a = {};
      o.a.reg = 0;
      o.a.swizzle = 0xFF;  // (the attribute register's last lane: 1)
    }
  }

  Refusal Finish() {
    for (const uint32_t lane : {0, 1, 3}) {
      const Lane &l = temps_[kExport][lane];
      if (l.type == kUnknown) {
        p_.why = l.what;
        return l.why;
      }
    }
    // banjo-nx (2026-12-30): all of it of the position that the bones have put, or none.
    bool put = false, own = false;
    for (const uint32_t lane : {0, 1, 3}) {
      const Lane &l = temps_[kExport][lane];
      put |= l.type == kWide && l.put;
      own |= l.type == kWide && !l.put;
    }
    if (put && own)
      return Refusal::Fetch;
    if (const Lane &l = temps_[kExport][2]; (exported_ & 4) && l.type == kWide && l.put != put)
      temps_[kExport][2] = Unknown(Refusal::Fetch);
    if (put && !p_.copies.on && !Influences())
      return Refusal::Fetch;
    if (!put || p_.copies.on)
      p_.skin = {};
    if (!put)
      p_.copies = {};
    // z as well where it can be told; a program that is too long with it goes without.
    const bool z = (exported_ & 4) && temps_[kExport][2].type != kUnknown;
    const Refusal with = z ? Shorten(ops_, 0xF) : Refusal::Long;
    return with == Refusal::Long ? Shorten(ops_, 0xB) : with;
  }
  // The influences that the position is of, without the others (none of the game's shaders has any).
  bool Influences() {
    Skin &k = p_.skin;
    uint8_t n = 0;
    for (uint32_t i = 0; i < k.influences; ++i)
      if ((put_ >> i) & 1)
        k.influence[n++] = k.influence[i];
    for (uint32_t i = n; i < 4; ++i)
      k.influence[i] = {};
    k.influences = n;
    return n != 0;
  }
  // 'position_lanes': 0xF, or 0xB without z.
  Refusal Shorten(std::vector<Op> ops, uint32_t position_lanes) {
    p_.uses_w = false;
    std::fill(std::begin(p_.constants), std::end(p_.constants), 0u);
    constexpr uint8_t kOut = uint8_t(kExport + 1);
    for (Op &o : ops) {  // (what an instruction does not have is empty)
      if (Operands(o) < 2)
        o.b = {};
      if (Operands(o) < 3)
        o.c = {};
    }
    Trim(ops, kOut, position_lanes);
    for (uint32_t turn = 0; turn < 4; ++turn) {
      Through(ops);
      Trim(ops, kOut, position_lanes);
      Ones(ops);
      while (Back(ops)) {
      }
      Trim(ops, kOut, position_lanes);
    }
    if (ops.empty())
      return Refusal::NoPosition;
    // A move at the very end only says where x, y, z and w are.
    uint8_t position = kOut, lane_of[4] = {0, 1, 2, 3};
    if (const Op &last = ops.back(); ops.size() > 1 && last.kind == Kind::Move && !last.condition && last.lanes == position_lanes && !last.a.place && !last.a.sign && !last.own_w) {
      position = last.a.reg;
      for (uint32_t i = 0; i < 4; ++i)
        lane_of[i] = (last.a.swizzle >> (i * 2)) & 3;
      ops.pop_back();
    }
    if (ops.size() > Program::kMostOps)
      return Refusal::Long;
    // The registers numbered anew, and what it reads.
    uint8_t number[128];
    std::memset(number, 0xFF, sizeof(number));
    number[0] = 0;
    uint32_t registers = 1;
    const auto name = [&](uint8_t &reg) {
      if (number[reg] == 0xFF)
        number[reg] = uint8_t(registers++);
      reg = number[reg];
    };
    for (Op &o : ops) {
      for (uint32_t k = 0; k < Operands(o); ++k) {
        Source &s = *Operand3(o, k);
        if (s.place == 1)
          p_.constants[s.reg / 32] |= 1u << (s.reg % 32);
        else if (!s.place)
          name(s.reg);
      }
      p_.uses_w |= o.own_w != 0;
      name(o.dst);
    }
    name(position);
    if (registers > Program::kRegisters)
      return Refusal::Long;
    p_.registers = uint8_t(registers);
    p_.x = uint8_t(position * 4 + lane_of[0]);
    p_.y = uint8_t(position * 4 + lane_of[1]);
    p_.z = uint8_t(position * 4 + lane_of[2]);
    p_.has_z = position_lanes == 0xF;
    p_.w = uint8_t(position * 4 + lane_of[3]);
    p_.ops = ops;
    p_.uses_w |= p_.skin.influences && put_w_;  // (of copies none reads its own w: PutCopy)
    p_.rows = Rows();
    return Refusal::Taken;
  }
  bool Rows() {
    uint8_t out[4] = {p_.x, p_.y, p_.w, p_.z};
    const uint32_t count = p_.has_z ? 4 : 3;
    float plus = 0.0f;
    if (const Op &last = p_.ops.back(); p_.ops.size() == 5 && p_.has_z && last.kind == Kind::Add && last.dst == p_.z / 4 && last.lanes == 1u << (p_.z % 4) &&
                                        !last.condition && !last.a.place && !last.a.sign && last.b.place == 2) {
      const uint32_t shift = p_.z % 4 * 2;
      out[3] = uint8_t(last.a.reg * 4 + ((last.a.swizzle >> shift) & 3));
      plus = p_.literals[last.b.reg * 4u + ((last.b.swizzle >> shift) & 3)];
      plus = last.b.sign & 2 ? std::fabs(plus) : plus;
      plus = last.b.sign & 1 ? -plus : plus;
    } else if (p_.ops.size() != count) {
      return false;
    }
    uint8_t lanes[4] = {};
    for (uint32_t k = 0; k < count; ++k) {
      const Op *o = nullptr;
      for (const Op &op : std::span(p_.ops).first(count))  // (the four dots: the number may be added in the register that has z)
        if (op.dst == out[k] / 4 && ((op.lanes >> (out[k] % 4)) & 1))
          o = &op;
      if (!o || o->kind != Kind::Dot || o->terms != 4 || o->plus || o->condition || o->a.place || o->a.reg || o->a.sign || o->b.place != 1 || o->b.sign)
        return false;
      uint8_t lane[4] = {};
      uint32_t seen = 0;
      for (uint32_t i = 0; i < 4; ++i) {
        const uint32_t of = (o->a.swizzle >> (i * 2)) & 3;
        lane[of] = (o->b.swizzle >> (i * 2)) & 3;
        seen |= 1u << of;
      }
      if (seen != 15 || (k && std::memcmp(lane, lanes, 4) != 0))
        return false;
      std::memcpy(lanes, lane, 4);
      p_.row[k] = o->b.reg;
    }
    for (uint32_t i = 0; i < 16; ++i)
      p_.bytes[i] = uint8_t(lanes[i / 4] * 4 + 3 - i % 4);  // (the game's words lie the other way round)
    p_.z_plus = plus;
    return true;
  }

  static constexpr uint32_t kExport = 64;  // the position output, behind the shader's 64 registers
  Program p_;
  std::vector<Op> ops_;
  std::vector<uint32_t> elements_;
  Lane temps_[65][4];
  Lane previous_ = Unknown(Refusal::Opcode, 114);
  int16_t literal_at_[256] = {};
  int32_t zero_one_ = -1;
  uint32_t exported_ = 0, exports_left_ = 0;
  bool export_seen_ = false, conditional_export_ = false, predicate_ = false, by_index_ = false, third_known_ = false;
  // banjo-nx (2026-12-30), for Skin: the predicate as the walk has it (its number; whether it is that an input is not 0, and which one).
  struct Predicate {
    bool set = false, good = false, on = false;
    uint8_t number = 0, attribute = 0xFF, component = 0, adds = 0;
  };
  Predicate predicate_now_, predicate_next_;
  bool one_is_z_ = false;  // the attribute's z is the 1 (Program::one)
  bool skins_ = false, predicate_other_ = false, fetches_ = false, put_w_ = false;
  uint8_t put_ = 0;        // the influences of the matrix the position was put by; 0: it was not
  Lane address_;           // for Copies: what the address register was made of
  bool by_a0_ = false;     // the instruction's constants by address go by it (or by the loop's counter)
  Lane by_what_;           // what the last full fetch read by, its constant and its stride
  uint8_t constant_ = 0, stride_ = 0;

public:
  Maker() { std::fill(std::begin(literal_at_), std::end(literal_at_), int16_t(-1)); }
};
}  // namespace detail

// 'container': as the game gives it to CreateVertexShader (header, then the code), 'size' bytes that may be read. 'skin': a program may be of
// what bones make of the position (Program::skin); else a shader with bones has none.
inline Program Make(const uint8_t *container, size_t size, bool skin = false) {
  Program p = detail::Maker().Run(container, size, skin);
  if (skin && !p) {  // (the attribute's z may be the 1: only for a program of bones)
    if (Program other = detail::Maker().Run(container, size, true, true); other && other.skin.influences)
      return other;
  }
  return p;
}

}  // namespace renut::gpu::position_program
