// Port 2475 (mirrorsedge-nx, etonedemid, 2026-12-18): the native Vulkan renderer's shader matching
// (app/src/me/me_shader_identity.h, me_vertex_fetch_selection.h) and its rectangle shaders
// (masseffect/me_rectangle_spirv.h). Vertex shaders as Direct3D changes them when it binds one must be told from other
// programs; an expanded rectangle shader is run here instruction by instruction and must give the guest's corners and
// vertex numbers.
// clang++ -std=c++20 -O2 -static -I sdk/include -I app/src/me -I app/src/me/masseffect tools/tests/me_shader_match_test.cpp -o me_shader_match_test
#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <vector>

#include "me_rectangle_spirv.h"
#include "me_shader_identity.h"
#include "me_vertex_fetch_selection.h"

using namespace me::native;
static int g_failed = 0;
#define CHECK(c) do { if (!(c)) { std::printf("FAILED line %d: %s\n", __LINE__, #c); ++g_failed; } } while (0)

// --- Vertex shaders -------------------------------------------------------------------------------------------------
using Words = std::vector<uint32_t>;

// Two control flow words a triple; an exec of `count` instructions at `address`, `fetches` = a bit per instruction.
static void Exec(Words& w, size_t slot, uint32_t opcode, uint32_t address, uint32_t count, uint32_t fetches) {
  uint32_t sequence = 0;
  for (uint32_t i = 0; i < count; ++i) sequence |= ((fetches >> i) & 1u) << (2 * i);
  const uint64_t cf = uint64_t(address | count << 12 | sequence << 16) | uint64_t(opcode << 12) << 32;
  uint32_t* t = &w[slot / 2 * 3];
  if (slot & 1) {
    t[1] = (t[1] & 0xFFFFu) | uint32_t(cf << 16);
    t[2] = uint32_t(cf >> 16);
  } else {
    t[0] = uint32_t(cf);
    t[1] = (t[1] & 0xFFFF0000u) | uint32_t(cf >> 32);
  }
}
static void Fetch(Words& w, uint32_t at, uint32_t source, uint32_t target, uint32_t swizzle, uint32_t rest0 = 0,
                  uint32_t rest1 = 0, uint32_t rest2 = 0) {
  w[at * 3] = source << 5 | target << 12 | rest0;
  w[at * 3 + 1] = swizzle | rest1;
  w[at * 3 + 2] = rest2;
}
static void Alu(Words& w, uint32_t at, uint32_t word0, uint32_t word1, uint32_t word2) {
  w[at * 3] = word0, w[at * 3 + 1] = word1, w[at * 3 + 2] = word2;
}
constexpr uint32_t kXyzw = 0u | 1u << 3 | 2u << 6 | 3u << 9, kXyz1 = 0u | 1u << 3 | 2u << 6 | 5u << 9;
constexpr uint32_t kExport = 0x8000u, kWriteAll = 0xF0000u, kRetain = 50u << 26;
constexpr uint32_t kVectorMul = 1u << 24;

// Control flow in triples 0-1, fetches at 2, 3, 4, ALU at 5, 6, 7.
static Words Library() {
  Words w(8 * 3, 0);
  Exec(w, 0, 1, 2, 6, 0b000111);
  Exec(w, 1, 12, 0, 0, 0);  // alloc
  Exec(w, 2, 2, 0, 0, 0);   // an exec end without instructions
  Fetch(w, 2, 0, 1, kXyzw);
  Fetch(w, 3, 0, 2, kXyzw);
  Fetch(w, 4, 0, 3, kXyz1);
  Alu(w, 5, 62u | kExport | kWriteAll | kRetain, 0x1234, kVectorMul | 0x010203);  // oPos
  Alu(w, 6, 1u | kExport | kWriteAll | kRetain, 0x5678, kVectorMul | 0x040506);   // interpolator 1
  Alu(w, 7, 4u | kWriteAll | kRetain, 0x9ABC, kVectorMul | 0x070809);             // r4
  return w;
}
static const std::vector<uint32_t> kFetches{2, 3, 4};
static const auto kSame = [](uint32_t i) { return i; };
static ShaderIdentityView V(const Words& w) { return {ShaderIdentityStage::Vertex, w}; }
static bool Ordered(const Words& loaded, const Words& library) {
  return VertexShaderIdentityMatches(V(loaded), V(library), kFetches, kSame);
}
static bool Any(const Words& loaded, const Words& library) {
  return VertexShaderIdentityMatchesAnyOrder(V(loaded), V(library), kFetches, kSame);
}
static void Strip(Words& w, uint32_t at) {
  w[at * 3] = kRetain;
  w[at * 3 + 1] = 0;
  w[at * 3 + 2] = 0;
}
static void Swap(Words& w, uint32_t a, uint32_t b) { std::swap_ranges(&w[a * 3], &w[a * 3] + 3, &w[b * 3]); }
// What the loader writes into a fetch: the constant, the format, the stride, the offset.
static void Patch(Words& w) {
  for (uint32_t f : kFetches) w[f * 3] |= 95u << 20 | 1u << 19, w[f * 3 + 1] |= 38u << 16, w[f * 3 + 2] |= 8u | f << 8;
}

static void TestIdentity() {
  const Words library = Library();
  Words same = library;
  Patch(same);
  CHECK(Ordered(same, library) && Any(same, library));

  Words w = same;  // an interpolator nobody reads is stripped
  Strip(w, 6);
  CHECK(Ordered(w, library) && Any(w, library));
  Words next = w;  // and nothing but it is passed over
  next[7 * 3 + 1] ^= 1;
  CHECK(!Ordered(next, library));
  Swap(next, 2, 3);
  CHECK(!Any(next, library));
  Strip(w, 5);  // the position never is
  CHECK(!Ordered(w, library) && !Any(w, library));
  w = same;
  Strip(w, 7);  // nor is a register
  CHECK(!Any(w, library));
  w = same;
  Strip(w, 6);
  w[6 * 3] |= 1u << 16;  // it still writes a component
  CHECK(!Any(w, library));
  w = same;
  Strip(w, 6);
  w[6 * 3] = 0;  // its scalar unit adds
  CHECK(!Any(w, library));
  w = same;
  Strip(w, 6);
  w[6 * 3 + 2] = 24u << 24;  // it kills
  CHECK(!Any(w, library));
  w = same;
  Strip(w, 6);
  w[6 * 3] |= kExport;  // it exports still
  CHECK(!Any(w, library));

  for (const uint32_t scalar : {23u, 24u, 27u, 33u, 39u}) {  // what the library's instruction does beside the export
    Words effects = library;
    effects[6 * 3] = (effects[6 * 3] & 0x03FFFFFFu) | scalar << 26;
    w = effects;
    Patch(w);
    CHECK(Any(w, effects));
    Strip(w, 6);
    CHECK(!Any(w, effects));
  }
  Words effects = library;
  effects[6 * 3 + 2] = 20u << 24;  // setp_eq_push
  w = effects;
  Patch(w);
  Strip(w, 6);
  CHECK(!Any(w, effects));

  Words fetches = library;  // the same words where a fetch runs are no stripped export
  Exec(fetches, 0, 1, 2, 6, 0b010111);
  w = fetches;
  Patch(w);
  CHECK(Any(w, fetches));
  Strip(w, 6);
  CHECK(!Any(w, fetches));
  Words idle = library;  // nor where nothing runs
  Exec(idle, 0, 1, 2, 4, 0b0111);
  w = idle;
  Patch(w);
  Strip(w, 6);
  CHECK(!Any(w, idle));
  Words second = library;  // the block may stand in the second half of a triple
  Exec(second, 0, 12, 0, 0, 0);
  Exec(second, 1, 2, 2, 6, 0b000111);
  w = second;
  Patch(w);
  Strip(w, 6);
  CHECK(Any(w, second));

  w = same;  // another program
  w[7 * 3 + 1] ^= 1;
  CHECK(!Any(w, library));
  g_vs_identity_alu_tolerance = 1;
  CHECK(Any(w, library));
  Swap(w, 2, 3);
  CHECK(Any(w, library));
  w[7 * 3 + 2] ^= 1;
  CHECK(!Any(w, library));
  g_vs_identity_alu_tolerance = 0;
}

static void TestOrder() {
  const Words library = Library();
  Words w = library;
  Patch(w);
  Swap(w, 2, 4);
  CHECK(!Ordered(w, library));
  CHECK(Any(w, library));
  Strip(w, 6);
  CHECK(Any(w, library));
  Swap(w, 2, 3);  // three turned round
  CHECK(Any(w, library));

  Words two = w;  // two loaded fetches into one register
  two[2 * 3] = (two[2 * 3] & ~(63u << 12)) | (two[3 * 3] & (63u << 12));
  CHECK(!Any(two, library));
  Words predicated = w;
  predicated[2 * 3 + 1] ^= 0x80000000u;
  CHECK(!Any(predicated, library));
  Words source = w;
  source[2 * 3] ^= 1u << 5;
  CHECK(!Any(source, library));
  Words swizzle = w;  // a component the library's fetch writes is kept
  swizzle[2 * 3 + 1] |= 7u;
  CHECK(!Any(swizzle, library));

  Words chained = library;  // the third fetch reads what the second wrote: only the same order is the same program
  Fetch(chained, 4, 2, 3, kXyz1);
  Words c = chained;
  Patch(c);
  CHECK(Any(c, chained));
  Swap(c, 2, 3);
  CHECK(!Any(c, chained));
  Words last = library;  // a fetch into its own index register is fine as the last one only
  Fetch(last, 4, 0, 0, kXyz1);
  c = last;
  Patch(c);
  Swap(c, 2, 3);
  CHECK(Any(c, last));
  Swap(c, 3, 4);
  CHECK(!Any(c, last));
  Words relative = library;
  for (const uint32_t f : kFetches) relative[f * 3] |= 1u << 18;
  c = relative;
  Patch(c);
  CHECK(Any(c, relative));
  Swap(c, 2, 3);
  CHECK(!Any(c, relative));

  // An ALU instruction between two fetches: their order may matter.
  Words between(8 * 3, 0);
  Exec(between, 0, 2, 2, 6, 0b001011);
  Fetch(between, 2, 0, 1, kXyzw);
  Fetch(between, 3, 0, 2, kXyzw);
  Alu(between, 4, 4u | 0x30000u | kRetain, 0x9ABC, kVectorMul);
  Fetch(between, 5, 0, 3, kXyz1);
  const std::vector<uint32_t> apart{2, 3, 5};
  c = between;
  CHECK(VertexShaderIdentityMatchesAnyOrder(V(c), V(between), apart, kSame));
  Swap(c, 2, 5);
  CHECK(!VertexShaderIdentityMatchesAnyOrder(V(c), V(between), apart, kSame));

  Words shorter(library.begin(), library.end() - 3);
  CHECK(!Any(shorter, library) && !Any(library, shorter));
  CHECK(!Any({}, {}));
  const std::vector<uint32_t> none, outside{2, 3, 9};
  c = library;
  c[7 * 3] ^= 1;
  CHECK(!VertexShaderIdentityMatchesAnyOrder(V(c), V(library), none, kSame));
  CHECK(!VertexShaderIdentityMatchesAnyOrder(V(library), V(library), outside, kSame));
}

// --- Rectangles -----------------------------------------------------------------------------------------------------
// Ids: 1 void, 2 float, 3 vec4, 4 the number's type, 5 function type, 6-9 pointer types, 10 in, 11 number, 12 position,
// 13 colour, 14 main. position = in; colour = (number, number, number, number).
static Words Shader(bool number, bool is_signed, uint32_t builtin = 42, bool chained = false) {
  Words w{0x07230203, 0x00010500, 0, 40, 0};
  const auto op = [&](uint32_t code, std::vector<uint32_t> a) {
    w.push_back(uint32_t(a.size() + 1) << 16 | code);
    w.insert(w.end(), a.begin(), a.end());
  };
  op(17, {1});
  op(14, {0, 1});
  number ? op(15, {0, 14, 0x6E69616D, 0, 10, 11, 12, 13}) : op(15, {0, 14, 0x6E69616D, 0, 10, 12, 13});
  op(71, {10, 30, 4});
  if (number) op(71, {11, 11, builtin});
  op(71, {12, 11, 0});
  op(71, {13, 30, 2});
  op(19, {1});
  op(22, {2, 32});
  op(23, {3, 2, 4});
  op(21, {4, 32, is_signed ? 1u : 0u});
  op(33, {5, 1});
  op(32, {6, 1, 3});
  op(32, {7, 1, 4});
  op(32, {8, 3, 3});
  op(59, {6, 10, 1});
  if (number) op(59, {7, 11, 1});
  op(59, {8, 12, 3});
  op(59, {8, 13, 3});
  op(54, {1, 14, 0, 5});
  op(248, {15});
  op(61, {3, 16, 10});
  if (number) {
    if (chained) op(65, {7, 20, 11});
    op(61, {4, 17, chained ? 20u : 11u});
    op(is_signed ? 111 : 112, {2, 18, 17});
    op(80, {3, 19, 18, 18, 18, 18});
  }
  op(62, {12, 16});
  op(62, {13, number ? 19u : 16u});
  op(253, {});
  op(56, {});
  return w;
}

struct Value { std::array<float, 4> f{}; int32_t i = 0; bool b = false; };
struct Machine {  // the few instructions these shaders and the wrapper have
  const Words& w;
  std::map<uint32_t, Value> memory, values;  // by variable, by result
  std::map<uint32_t, size_t> functions;
  std::map<uint32_t, uint32_t> kind;  // type: 0 scalar float, 1 vec4, 2 integer, 3 bool
  std::map<uint32_t, uint32_t> location, builtin, storage;
  uint32_t entry = 0;
  bool bad = false;
  explicit Machine(const Words& words) : w(words) {
    for (size_t i = 5; i < w.size(); i += w[i] >> 16) {
      const uint32_t op = w[i] & 0xFFFF;
      if (!(w[i] >> 16)) { bad = true; return; }
      if (op == 15) entry = w[i + 2];
      if (op == 71 && w[i + 2] == 30) location[w[i + 1]] = w[i + 3];
      if (op == 71 && w[i + 2] == 11) builtin[w[i + 1]] = w[i + 3];
      if (op == 22) kind[w[i + 1]] = 0;
      if (op == 23) kind[w[i + 1]] = 1;
      if (op == 21) kind[w[i + 1]] = 2;
      if (op == 20) kind[w[i + 1]] = 3;
      if (op == 43) values[w[i + 2]].i = int32_t(w[i + 3]);
      if (op == 59) storage[w[i + 2]] = w[i + 3];
      if (op == 54) functions[w[i + 2]] = i;
    }
  }
  void Run(uint32_t function) {
    if (!functions.count(function)) { bad = true; return; }
    for (size_t i = functions[function]; i < w.size(); i += w[i] >> 16) {
      const uint32_t op = w[i] & 0xFFFF, n = w[i] >> 16, *a = &w[i] + 1;
      const auto v = [&](uint32_t k) -> Value& {
        if (!values.count(a[k])) bad = true;
        return values[a[k]];
      };
      Value r;
      switch (op) {
        case 54: case 248: continue;
        case 253: return;
        case 57: Run(a[2]); continue;
        case 61:
          if (!memory.count(a[2])) bad = true;
          r = memory[a[2]];
          break;
        case 62: memory[a[0]] = v(1); continue;
        case 80: for (uint32_t k = 0; k < 4 && k + 3 < n; ++k) r.f[k] = v(2 + k).f[0]; break;
        case 81: r.f[0] = v(2).f[a[3]]; break;
        case 111: r.f[0] = float(v(2).i); break;
        case 112: r.f[0] = float(uint32_t(v(2).i)); break;
        case 124: r = v(2); break;
        case 128: r.i = v(2).i + v(3).i; break;
        case 132: r.i = v(2).i * v(3).i; break;
        case 135: r.i = v(2).i / v(3).i; break;
        case 139: r.i = v(2).i % v(3).i; break;
        case 129: for (int k = 0; k < 4; ++k) r.f[k] = v(2).f[k] + v(3).f[k]; break;
        case 131: for (int k = 0; k < 4; ++k) r.f[k] = v(2).f[k] - v(3).f[k]; break;
        case 133: for (int k = 0; k < 4; ++k) r.f[k] = v(2).f[k] * v(3).f[k]; break;
        case 167: r.b = v(2).b && v(3).b; break;
        case 169: r = v(2).b ? v(3) : v(4); break;
        case 170: r.b = v(2).i == v(3).i; break;
        case 186: r.b = v(2).f[0] > v(3).f[0]; break;
        default: std::printf("instruction %u is not known here\n", op); bad = true; return;
      }
      values[a[1]] = r;
    }
  }
};

static void Validate(const Words& words, const char* what) {
  // The Khronos validator, where there is one (a test without it says so).
  static const bool have = std::system("spirv-val --version > NUL 2>&1") == 0;
  static bool told = false;
  if (!have) {
    if (!told) std::printf("skipped in part: no spirv-val\n");
    told = true;
    return;
  }
  const char* name = "me_shader_match_test.spv";
  std::FILE* f = std::fopen(name, "wb");
  if (!f) return;
  std::fwrite(words.data(), 4, words.size(), f);
  std::fclose(f);
  const int rc = std::system("spirv-val --target-env vulkan1.2 me_shader_match_test.spv");
  std::remove(name);
  if (rc) std::printf("%s: refused by spirv-val\n", what);
  CHECK(rc == 0);
}

static void TestRectangle(bool number, bool is_signed) {
  const Words shader = Shader(number, is_signed);
  Validate(shader, "the test's own shader");
  const RectangleShader r = ExpandRectangleShader(shader);
  CHECK(!r.words.empty());
  CHECK(r.vertex_index == number);
  if (r.words.empty()) return;
  Validate(r.words, "the expanded shader");
  CHECK(r.inputs.size() == 1 && r.inputs[0][0] == 4);

  // Two rectangles of three corners each, the right angle at another corner each time.
  for (int turn = 0; turn < 3; ++turn) {
    const float base[2][3][2]{{{1, 1}, {5, 1}, {1, 3}}, {{-2, 7}, {-2, 4}, {6, 7}}};
    for (uint32_t vertex = 0; vertex < 12; ++vertex) {
      const uint32_t q = vertex / 6;
      Machine m(r.words);
      std::array<Value, 3> corner;
      for (uint32_t c = 0; c < 3; ++c) {
        corner[c].f = {base[q][(c + turn) % 3][0], base[q][(c + turn) % 3][1], 0.5f, 1.0f};
      }
      for (const auto& [id, storage] : m.storage) {
        if (storage != 1) continue;
        if (m.builtin.count(id)) {
          CHECK(m.builtin[id] == 42);
          m.memory[id].i = int32_t(vertex);
        } else {
          CHECK(m.location.count(id) && m.location[id] < 3);
          m.memory[id] = corner[m.location[id] % 3];
        }
      }
      m.Run(m.entry);
      CHECK(!m.bad);
      // The corner with the right angle, its two neighbours, and the fourth one, wherever the list starts.
      const uint32_t right = uint32_t(3 - turn) % 3;
      const auto& a = corner[right].f;
      const auto& b = corner[(right + 1) % 3].f;
      const auto& c = corner[(right + 2) % 3].f;
      const std::array<float, 4> fourth{b[0] + c[0] - a[0], b[1] + c[1] - a[1], 0.5f, 1.0f};
      const uint32_t of[6]{0, 1, 2, 2, 1, 3};
      const std::array<float, 4> want[4]{a, b, c, fourth};
      const float n = float(q * 3), numbers[4]{n + float(right), n + float((right + 1) % 3), n + float((right + 2) % 3),
                                               n + float((right + 1) % 3) + float((right + 2) % 3) - float(right)};
      for (const auto& [id, storage] : m.storage) {
        if (storage != 3) continue;
        const Value got = m.memory[id];
        if (m.builtin.count(id)) {
          // The two triangles share the diagonal b-c and wind the same way; which corner comes when is the wrapper's.
          bool one = false;
          for (const auto& p : want) one |= p == got.f;
          CHECK(one);
          CHECK(got.f == want[of[vertex % 6]]);
        } else if (number) {
          CHECK(got.f[0] == numbers[of[vertex % 6]] && got.f[3] == got.f[0]);
        } else {
          CHECK(got.f == want[of[vertex % 6]]);
        }
      }
    }
  }
}

int main() {
  TestIdentity();
  TestOrder();
  TestRectangle(false, false);
  TestRectangle(true, false);
  TestRectangle(true, true);
  CHECK(ExpandRectangleShader(Shader(true, false, 43)).words.empty());        // an instance number is another matter
  CHECK(ExpandRectangleShader(Shader(true, false, 42, true)).words.empty());  // the input's address is taken
  CHECK(ExpandRectangleShader({}).words.empty());
  std::printf(g_failed ? "%d checks failed\n" : "all passed\n", g_failed);
  return g_failed != 0;
}
