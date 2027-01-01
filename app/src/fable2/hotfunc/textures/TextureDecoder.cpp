// fable2-nx (2027-01-01): Fable II's texture decoder (its .tex streams: Huffman-coded DXT blocks) as native code.
//
// The console's CPU profile of build 2338, the bridge and the village of Bower Lake, where the three game cores are full: 174 ms of every
// second in 82B8D010 (107: alpha blocks), 82B8C1C8 (49: colour blocks) and 82B8BC08 (18: a Huffman tree made from its frequencies), all
// while the game streams textures in. The two decoders walk each code's tree a bit at a time.
//   1. What they compute: HuffmanBlocks.h. 2. Real calls: one for each mip, 4x4 up to 1024x1024 pixels. 3. Their time: their own loops.
//   4. Different here: nine bits of a code at once from a table, the stream in a register, no word fetched twice. 5. Blocks depend on earlier
//   ones (a block is a neighbour's with small changes): the order stays. 6. About 60 steps a block for 300. 7. Refused: nothing.
//   8. Exact: whole numbers only.
// The trees are made by the game's own code (82B8BA70, 82B8BC08), in its memory, as before. tools/tests/texture_decoder_test.py runs the
// original's instructions against the block loops.
#include "renut_pch.h"  // fable2-nx: the generated project is "renut"
#include "../guest_calls.h"

#include <atomic>
#include <cstdint>
#include <cstring>
#include <vector>

#include <rex/cvar.h>
#include <rex/logging.h>
#include <rex/system/xmemory.h>  // MarkStoreCardsAt

#include "HuffmanBlocks.h"

REXCVAR_DEFINE_BOOL(fable2_native_texture_decoder, true, "Fable2",
                    "The game's texture decoder (Huffman-coded DXT blocks, while textures stream in) as native code: the same bytes "
                    "(false: the game's own code)")
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);
REXCVAR_DEFINE_BOOL(fable2_native_texture_decoder_verify, false, "Fable2/Diagnostics",
                    "Every texture decoded twice, by the native code into a buffer of its own and by the game's: the bytes compared "
                    "(\"[fable2] texture decoder\")")
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);

REX_EXTERN(ProcessAndProcessAndProcess1653_82B8BA70);  // (symbols, count): the symbols numbered, their frequencies 0
REX_EXTERN(ProcessAndProcessAndProcess1654_82B8BC08);  // (tree, queue): the tree from its symbols' frequencies
REX_EXTERN(ProcessAndProcessAndProcess1872_82B8BEA0);  // the level tables, once

namespace {

using namespace fable2::textures;

constexpr uint32_t kTypes = 0x83316898, kDeltas = 0x833162E0;                            // C1C8's tables
constexpr uint32_t kMiddle = 0x834BE188, kSpread = 0x834BE1AC, kPairs = 0x834BE1D0;      // D010's own trees
constexpr uint32_t kFrom4 = 0x83491F70, kFrom6 = 0x83491F10, kTo4 = 0x83491E10;          // its level tables
constexpr int64_t kTableBlocks = 32;  // fewer blocks than this do not pay for the tables

thread_local bool t_original = false;  // verify: the game's own code runs now

struct Frame {  // the callees save below r1: a frame of this call's own, as the original has one
  Frame(PPCContext& c, uint8_t* base, uint32_t size) : ctx(c), r1(c.r1.u64), lr(c.lr) {
    REX_STORE_U32(c.r1.u32 - size, c.r1.u32);
    c.r1.u64 = c.r1.u32 - size;
  }
  ~Frame() {
    ctx.r1.u64 = r1;
    ctx.lr = lr;
  }
  PPCContext& ctx;
  const uint64_t r1;
  const decltype(PPCContext::lr) lr;
};

const uint8_t* Host(uint8_t* base, uint32_t address) { return reinterpret_cast<const uint8_t*>(REX_RAW_ADDR(address)); }

// 'count' symbols of the tree at 'tree' with the frequencies the stream has next (a byte each: four bits shifted by the other four).
void Frequencies(PPCContext& ctx, uint8_t* base, uint32_t tree, uint32_t count) {
  ctx.r3.u64 = tree;
  ctx.r4.u64 = count;
  ProcessAndProcessAndProcess1653_82B8BA70(ctx, base);
}
void ReadFrequencies(uint8_t* base, uint32_t tree, Bits& bits) {
  const uint32_t begin = REX_LOAD_U32(tree + 4), end = REX_LOAD_U32(tree + 8);
  for (uint32_t at = begin; at != end; at += 16) {
    const uint32_t v = bits.Take(8);
    REX_STORE_U32_C(at + 4, (v & 15) << (v >> 4));
  }
}
Tree Made(PPCContext& ctx, uint8_t* base, uint32_t tree, uint32_t queue) {
  ctx.r3.u64 = tree;
  ctx.r4.u64 = queue;
  ProcessAndProcessAndProcess1654_82B8BC08(ctx, base);
  return {Host(base, REX_LOAD_U32(tree + 20)), Host(base, REX_LOAD_U32(tree + 4)), REX_LOAD_U16(tree + 32)};
}

// Where the blocks go: the game's memory (its store cards marked a row at a time, after the row's stores), or verify's own copy of it.
struct Output {
  uint8_t* base;
  uint32_t address;
  int32_t pitch;      // from a row of blocks to the next
  uint32_t length;    // bytes from a row's first to its last
  int32_t lines, line;  // lines of pixels in a row (bytes a pixel: 4), and from one to the next
  uint8_t* host;
  bool guest;
  void operator()(int32_t y) const {
    if (!guest)
      return;
    for (int32_t k = 0; k < lines; ++k)
      rex::memory::MarkStoreCardsAt(base, address + uint32_t(y * pitch + k * line), length);
  }
};

struct Verify {
  std::vector<uint8_t> copy;
  uint32_t first = 0;
  // Everything a call may read or write, as it is before the call: up to five rows and five blocks before the image (a neighbour's colours).
  uint8_t* Take(uint8_t* base, uint32_t address, uint32_t before, uint32_t size) {
    first = address - before;
    copy.assign(Host(base, first), Host(base, first) + before + size);
    return copy.data() + before;
  }
};
std::atomic<uint64_t> g_same{0}, g_different{0};

// The game's own code after the native one, and the two results compared. (The original of this call: t_original makes the override decline.)
void Compare(PPCContext& ctx, uint8_t* base, PPCFunc* original, const Verify& v, const char* what, int32_t columns, int32_t rows) {
  t_original = true;
  rex::ppc::CallGuest(original, ctx, base);
  t_original = false;
  const bool same = !std::memcmp(v.copy.data(), Host(base, v.first), v.copy.size());
  const uint64_t n = (same ? g_same : g_different).fetch_add(1) + 1;
  if (!same && n <= 20) {
    size_t at = 0;
    while (v.copy[at] == Host(base, v.first)[at])
      ++at;
    REXLOG_ERROR("[fable2] texture decoder: DIFFERENT: {}, {} x {} blocks, at byte {} of {}", what, columns, rows, at, v.copy.size());
  } else if (same && (n & (n - 1)) == 0) {
    REXLOG_INFO("[fable2] texture decoder: {} textures the same, {} different", n, g_different.load());
  }
}

struct Args {
  uint32_t source, out, mode, width, height, block, pitch, trees[3], queue;
};

void Colour(PPCContext& ctx, uint8_t* base, const Args& a, Verify* verify) {
  Bits head(Host(base, a.source), 0);
  const int32_t columns = int32_t(head.Take(16) >> 2), rows = int32_t(head.Take(16) >> 2);
  const uint32_t index_tree = a.trees[0], delta_tree = a.trees[1], type_tree = a.trees[2];
  Tree index, delta, type;
  {
    Frame frame(ctx, base, 240);
    Frequencies(ctx, base, index_tree, 256);
    Frequencies(ctx, base, delta_tree, 122);
    Frequencies(ctx, base, type_tree, 62);
    ReadFrequencies(base, index_tree, head);
    ReadFrequencies(base, type_tree, head);
    ReadFrequencies(base, delta_tree, head);
    index = Made(ctx, base, index_tree, a.queue);
    delta = Made(ctx, base, delta_tree, a.queue);
    type = Made(ctx, base, type_tree, a.queue);
  }
  if (columns <= 0 || rows <= 0)
    return;
  const Bits bits(Host(base, a.source), 32 + 8 * (256 + 62 + 122));
  const int32_t pitch = int32_t(a.pitch), block = int32_t(a.block);
  const uint32_t length = uint32_t((columns - 1) * block) + 8;
  Output out{base, a.out, pitch, length, 1, 0, reinterpret_cast<uint8_t*>(REX_RAW_ADDR(a.out)), true};
  if (verify)
    out.guest = false, out.host = verify->Take(base, a.out, uint32_t(5 * pitch + 5 * block), uint32_t((rows - 1) * pitch) + length);
  if (int64_t(columns) * rows >= kTableBlocks) {
    Table t, d, i;
    t.Make(type), d.Make(delta), i.Make(index);
    ColourBlocks(bits, t, d, i, Host(base, kTypes), Host(base, kDeltas), out.host, columns, rows, block, pitch, out);
  } else {
    ColourBlocks(bits, type, delta, index, Host(base, kTypes), Host(base, kDeltas), out.host, columns, rows, block, pitch, out);
  }
}

void Alpha(PPCContext& ctx, uint8_t* base, const Args& a, Verify* verify) {
  Bits head(Host(base, a.source), 32);
  const bool four_bit_values = head.Take(4) == 1;
  head.Take(8);
  const int32_t columns = int32_t(a.width) >> 2, rows = int32_t(a.height) >> 2;
  const uint32_t run_tree = a.trees[0];
  Tree run, middle, spread, pairs;
  {
    Frame frame(ctx, base, 352);
    ProcessAndProcessAndProcess1872_82B8BEA0(ctx, base);
    Frequencies(ctx, base, kMiddle, 64);
    Frequencies(ctx, base, kSpread, 32);
    Frequencies(ctx, base, kPairs, 64);
    ReadFrequencies(base, kMiddle, head);
    ReadFrequencies(base, kSpread, head);
    ReadFrequencies(base, kPairs, head);
    middle = Made(ctx, base, kMiddle, a.queue);
    spread = Made(ctx, base, kSpread, a.queue);
    pairs = Made(ctx, base, kPairs, a.queue);
    Frequencies(ctx, base, run_tree, 32);
    ReadFrequencies(base, run_tree, head);
    run = Made(ctx, base, run_tree, a.queue);
  }
  if (columns <= 0 || rows <= 0)
    return;
  const Bits bits(Host(base, a.source), 44 + 8 * (64 + 32 + 64 + 32));
  const AlphaTables levels{Host(base, kFrom4), Host(base, kFrom6), Host(base, kTo4)};
  const int32_t mode = int32_t(a.mode), pitch = int32_t(a.pitch), block = int32_t(a.block);
  Output out{base, a.out, pitch, uint32_t((columns - 1) * block) + 8, 1, 0, reinterpret_cast<uint8_t*>(REX_RAW_ADDR(a.out)), true};
  if (mode > 2)
    out.pitch = pitch * 4, out.length = uint32_t((columns * 4 - 1) * block) + 1, out.lines = 4, out.line = pitch;
  if (verify)
    out.guest = false, out.host = verify->Take(base, a.out, 0, uint32_t((rows - 1) * out.pitch + (out.lines - 1) * out.line) + out.length);
  if (int64_t(columns) * rows >= kTableBlocks) {
    Table r, m, s, p;
    r.Make(run), m.Make(middle), s.Make(spread), p.Make(pairs);
    AlphaBlocks(bits, four_bit_values, r, m, s, p, levels, out.host, mode, columns, rows, block, pitch, out);
  } else {
    AlphaBlocks(bits, four_bit_values, run, middle, spread, pairs, levels, out.host, mode, columns, rows, block, pitch, out);
  }
}

template <class Decode>
bool Run(PPCContext& ctx, uint8_t* base, const Args& a, PPCFunc* original, const char* what, Decode&& decode) {
  static const bool on = REXCVAR_GET(fable2_native_texture_decoder), check = REXCVAR_GET(fable2_native_texture_decoder_verify);
  if (!on || t_original)
    return false;
  if (!check) [[likely]] {
    decode(nullptr);
    return true;
  }
  const PPCRegister r[8] = {ctx.r3, ctx.r4, ctx.r5, ctx.r6, ctx.r7, ctx.r8, ctx.r9, ctx.r10};
  Verify verify;
  decode(&verify);
  ctx.r3 = r[0], ctx.r4 = r[1], ctx.r5 = r[2], ctx.r6 = r[3], ctx.r7 = r[4], ctx.r8 = r[5], ctx.r9 = r[6], ctx.r10 = r[7];
  Compare(ctx, base, original, verify, what, int32_t(a.width) >> 2, int32_t(a.height) >> 2);
  return true;
}

}  // namespace

// The copies' hooks ask these first (app/src/cpu/hot/fable2_hot_overrides.h). false: the copy runs.
namespace fable2::textures {

// (source, out, ?, ?, bytes from a block to the next, bytes from a row of blocks to the next, index tree, colour change tree; on the stack
// the block type tree and the trees' queue)
bool DecodeColour(PPCContext& ctx, uint8_t* base, PPCFunc* original) {
  const uint32_t sp = ctx.r1.u32;
  const Args a{ctx.r3.u32, ctx.r4.u32, 0, ctx.r5.u32, ctx.r6.u32, ctx.r7.u32, ctx.r8.u32,
               {ctx.r9.u32, ctx.r10.u32, REX_LOAD_U32(sp + 84)}, REX_LOAD_U32(sp + 92)};
  return Run(ctx, base, a, original, "colour", [&](Verify* v) { Colour(ctx, base, a, v); });
}

// (source, out, mode, width, height, bytes from a block to the next, from a row to the next, ?; on the stack the run tree and the queue)
bool DecodeAlpha(PPCContext& ctx, uint8_t* base, PPCFunc* original) {
  const uint32_t sp = ctx.r1.u32;
  const Args a{ctx.r3.u32, ctx.r4.u32, ctx.r5.u32, ctx.r6.u32, ctx.r7.u32, ctx.r8.u32, ctx.r9.u32, {REX_LOAD_U32(sp + 100), 0, 0}, REX_LOAD_U32(sp + 108)};
  return Run(ctx, base, a, original, a.mode == 1 ? "alpha of DXT3" : a.mode == 2 ? "alpha of DXT5" : "alpha in bytes",
             [&](Verify* v) { Alpha(ctx, base, a, v); });
}

}  // namespace fable2::textures
