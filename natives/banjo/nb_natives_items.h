// From banjo-nx's app/src/cpu/hot/nb_natives_items.h (30 December 2026). Reference code, not built: see natives/README.md.
// banjo-nx (2026-12-29): hand-written natives for the job threads that record the scene (sub_823ADD80's jobs): the lists of drawn items.
// The recording functions are short of memory, not of arithmetic: three samples of four in them stood on the first load of a record another
// record points to, one after the other (console profile r4_directprof, 2026-12-29). So a native here looks ahead: it asks for the records of the
// items that come next while the current one is recorded, and hands Direct3D the same calls in the same order.
// Keys, list and tests as nb_natives_scene.h's (own_natives.h, hand.txt); in-run A/B numbers 4451 and up;
// tools/tests/nb_natives_items_test.py runs each against the recompiled original on made-up lists, every Direct3D call and every byte compared.
#pragma once

REX_EXTERN(sub_821F58A8);  // SetPixelShader
REX_EXTERN(sub_821F90D8);  // SetVertexShader
REX_EXTERN(sub_821F9438);  // SetStreamSource
REX_EXTERN(sub_821FE558);  // SetTexture
REX_EXTERN(sub_821FE6D8);  // SetSamplerState_MaxMipLevel
REX_EXTERN(sub_8223D118);  // SetRenderState_BlendFactor
REX_EXTERN(sub_821DE438);  // SetIndices
REX_EXTERN(sub_8263F358);  // DrawIndexedVertices
REX_EXTERN(sub_82376768);  // an item's weighted vertex streams
REX_EXTERN(sub_821FE108);  // the shader constants' two writers: a call the natives' own way does not take
REX_EXTERN(sub_821FE230);
// What the two part loops below call, in their order. (__imp__: functions nothing replaces. By their other name tools/direct_calls.py would take them
// for replaced ones and keep them out of every copy that has them in it.)
REX_EXTERN(sub_82200498);  // the view and the projection into the recording's own state
REX_EXTERN(sub_82239C18);
REX_EXTERN(sub_823744C0);  // two numbers of it: the mirror's or the shadow's
REX_EXTERN(__imp__sub_82374858);
REX_EXTERN(sub_8237CE80);  // the shadow cameras' matrices
REX_EXTERN(sub_823A8798);  // a list of commands begins
REX_EXTERN(sub_82373EB8);  // the pass's own states
REX_EXTERN(sub_821F2090);  // SetScissorRect and what goes with it
REX_EXTERN(__imp__sub_824A0190);  // the camera's stencil and depth-only bits: all off
REX_EXTERN(__imp__sub_8249FE70);  // ... on, two kinds
REX_EXTERN(__imp__sub_824A0010);
REX_EXTERN(__imp__sub_8249FF38);  // ... off
REX_EXTERN(__imp__sub_824A00C8);
REX_EXTERN(__imp__sub_8237D158);  // is a part's ball in front of a plane
REX_EXTERN(sub_8237ACC0);  // the lights of a group of parts
REX_EXTERN(sub_8237D080);  // a part's states on
REX_EXTERN(sub_8237D1B8);  // a part drawn
REX_EXTERN(sub_8237D268);  // its states off
REX_EXTERN(__imp__sub_823A8910);  // the list of commands ends

namespace banjo::hand {
namespace nb_items {
using namespace nb_scene;

NB_INLINE uint64_t L64(const uint8_t* p) {
  uint64_t v;
  std::memcpy(&v, p, 8);
  return __builtin_bswap64(v);
}
#if defined(__aarch64__)
NB_INLINE void Ask(uint8_t* base, uint32_t ea) { __asm__ volatile("prfm pldl1keep, [%0, %w1, uxtw]" : : "r"(base), "r"(ea)); }
#else
NB_INLINE void Ask(uint8_t*, uint32_t) {}
#endif
// Direct3D's bits for the constants from number `start` to `last` (at most 255): one for each group of four.
NB_INLINE uint64_t Groups(uint32_t start, uint32_t last) { return (~uint64_t(0) >> (start >> 2)) & uint64_t(int64_t(uint64_t(1) << 63) >> (last >> 2)); }

// A list of drawn items is groups of items; a group belongs to parts of the object and is drawn if this camera sees them.
// group, 16 bytes: count and address of its parts' numbers, count and address of its items (32 bytes each).
struct Walk {
  uint8_t* const base;
  const uint8_t* const self;
  const uint8_t* const list;
  const uint8_t* group;
  uint32_t groups;            // still to come
  uint32_t left = 0;          // items of the current group
  uint32_t item = 0;
  const uint8_t* seen = nullptr;  // a bit a part, for this camera: read when the first part asks

  NB_INLINE bool Seen(uint32_t part) {
    if (!seen) [[unlikely]] seen = At(base, L32(At(base, L32(list + 4) + ((L32(self + 43096) + 2) << 2))));
    return (seen[part >> 3] & (0x80u >> (part & 7))) != 0;
  }
  // self + 48: only the groups with the part self + 52, whose other parts are seen (-1: no part); else all whose parts are seen.
  NB_INLINE bool Drawn() {
    const uint32_t count = L32(group);
    const uint8_t* part = At(base, L32(group + 4));
    if (!L32(self + 48)) [[likely]] {
      if (L32(part) == ~0u) return true;
      for (uint32_t k = 0; k < count; ++k, part += 4)
        if (!Seen(L32(part))) return false;
      return true;
    }
    const uint32_t only = L32(self + 52);
    bool has = false;
    for (uint32_t k = 0; k < count; ++k, part += 4) {
      const uint32_t p = L32(part);
      if (p == only) has = true;
      else if (p != ~0u && !Seen(p)) return false;
    }
    return has;
  }
  // The next item to draw, 0 at the end.
  [[gnu::noinline]] uint32_t Next() {
    while (!left) {
      if (!groups) return 0;
      --groups;
      if (groups) {  // the group behind this one
        Ask(base, L32(group + 20));
        Ask(base, L32(group + 28));
      }
      Prefetch(group + 64);
      if (Drawn()) {
        left = L32(group + 8);
        item = L32(group + 12);
      }
      group += 16;
    }
    --left;
    const uint32_t at = item;
    item += 32;
    return at;
  }
};

// The records an item points to, two items ahead.
NB_INLINE void AskItem(uint8_t* base, const uint8_t* it) {
  Prefetch(it + 64);
  Ask(base, L32(it));              // vertex buffer and stride
  Ask(base, L32(it + 4));          // weighted streams
  Ask(base, L32(it + 8));          // vertex shader
  Ask(base, L32(it + 12));         // pixel shader
  Ask(base, L32(it + 20));         // constants
  Ask(base, L32(it + 20) + 208);   // ... the pixel shader's
  Ask(base, L32(it + 24));         // textures
  Ask(base, L32(it + 28));         // index buffer and count
}
// What those records point to, one item ahead. Reads only what the item's own turn reads: a record the item before it has too is left out.
[[gnu::noinline]] inline void AskRecords(uint8_t* base, const uint8_t* it, const uint8_t* before, const uint8_t* table) {
  Ask(base, L32(At(base, L32(it))) + 24);   // the buffers' headers
  Ask(base, L32(At(base, L32(it + 28))));
  if (const uint32_t t = L32(it + 24); t != L32(before + 24)) {
    const uint8_t* e = At(base, t);
    for (const uint8_t* const end = e + size_t(L32(e)) * 16; e != end; e += 16) {
      const uint32_t both = L32(e + 12);  // two numbers of 16 bits
      Ask(base, L32(table + size_t(both >> 16) * 4) + 48);
      Ask(base, L32(table + size_t(both & 0xFFFF) * 4) + 48);
    }
  }
  if (const uint32_t c = L32(it + 20); c != L32(before + 20)) {
    const uint8_t* const r = At(base, c);
    const auto set = [&](uint32_t k) {
      const uint32_t n = L32(r + k * 4);
      if (!n) return;
      const uint8_t* e = r + 16 + k * 96;
      for (const uint8_t* const end = e + size_t(n) * 12; e != end; e += 12) Ask(base, L32(e + 4));
    };
    set(0), set(1), set(2), set(3);
  }
}
// And behind the textures' records Direct3D's headers, while the item before is drawn.
[[gnu::noinline]] inline void AskHeaders(uint8_t* base, const uint8_t* it, const uint8_t* table) {
  const uint8_t* e = At(base, L32(it + 24));
  for (const uint8_t* const end = e + size_t(L32(e)) * 16; e != end; e += 16) {
    const uint32_t both = L32(e + 12), fine = L32(table + size_t(both >> 16) * 4);
    Ask(base, L32(At(base, fine ? fine : L32(table + size_t(both & 0xFFFF) * 4)) + 52) + 28);
  }
}

// The device's own words (its constants end at 10,112): their store cards looked at together, once behind a batch of stores.
NB_INLINE void CardDevice(uint8_t* base, uint32_t device) {
  uint32_t four;  // pages of 4 KB, a byte each
  std::memcpy(&four, base + (device >> 12), 4);
  if (four) [[unlikely]] ::banjo::hot::Card(base, device, 10112);
}

#define NB_CALL(function)            \
  do {                               \
    if (s.Open()) return true;       \
    ::function(ctx, base);           \
  } while (0)

// sub_82376878: an item's textures. record: count, where the list says which picture, then 16 bytes each: sampler, two numbers in the object's
// table, two clamps.
template <class S>
[[gnu::noinline]] static bool Textures(PPCContext& __restrict ctx, uint8_t* base, S& s, uint32_t device, const uint8_t* record, const uint8_t* table,
                                       const uint8_t* list) {
  uint8_t* const d3d = At(base, device);
  const uint8_t* e = record;
  for (const uint8_t* const end = e + size_t(L32(e)) * 16; e != end; e += 16) {
    const uint32_t sampler = L32(e + 8), both = L32(e + 12);
    const uint32_t fine = L32(table + size_t(both >> 16) * 4), coarse = L32(table + size_t(both & 0xFFFF) * 4);
    const uint32_t fetch = 1152 + sampler * 24;
    const uint64_t bit = uint64_t(0x80000000u) >> (sampler & 63);  // (Direct3D has 26 samplers)
    if (!s.Note(device + fetch, 4) || !s.Note(device + 24, 8)) return true;
    uint32_t clamp;  // bits 10-12 and 13-15 of a word the guest's way round
    std::memcpy(&clamp, d3d + fetch, 4);
    clamp = (clamp & ~0x00FC0000u) | (e[19] & 7u) << 18 | (e[23] & 7u) << 21;
    std::memcpy(d3d + fetch, &clamp, 4);
    uint64_t pending;
    std::memcpy(&pending, d3d + 24, 8);
    pending |= __builtin_bswap64(bit);
    std::memcpy(d3d + 24, &pending, 8);
    CardDevice(base, device);
    // The fine texture once it is as far loaded as the coarse one, else that one and its smaller sizes only.
    const uint8_t* x = At(base, coarse);
    uint32_t least = 1;
    if (fine) {
      const uint8_t* const y = At(base, fine);
      if (y[48] == x[48]) x = y, least = 0;
    }
    ctx.r3.u64 = device;
    ctx.r4.u64 = sampler;
    ctx.r5.u64 = least;
    NB_CALL(sub_821FE6D8);
    uint32_t texture = L32(x + 52);
    if (L32(x + 28) == 4) [[unlikely]] {
      const uint8_t* const pick = At(base, L32(At(base, L32(record + 4))) + L32(list + 4));
      texture = L32(At(base, texture + *At(base, L32(pick + 12) + sampler) * 4u));
    }
    ctx.r3.u64 = device;
    ctx.r4.u64 = sampler;
    ctx.r5.u64 = texture;
    ctx.r6.u64 = bit;
    NB_CALL(sub_821FE558);
  }
  return true;
}

// sub_823769E8: an item's shader constants, into the device's own copy (at 120: the vertex shader's, at 376: the pixel shader's). record: four counts,
// then room for eight each of: first constant, address, count. The second and the fourth set's address is that of an offset into this frame's data.
template <class S>
[[gnu::noinline]] static bool Constants(PPCContext& __restrict ctx, uint8_t* base, S& s, uint32_t device, const uint8_t* record, const uint8_t* list) {
  uint8_t* const d3d = At(base, device);
  uint64_t pending[2] = {0, 0};
  const auto bits = [&] {
    if (!s.Note(device, 16)) return false;
    uint64_t raw[2];
    std::memcpy(raw, d3d, 16);
    raw[0] |= __builtin_bswap64(pending[0]);
    raw[1] |= __builtin_bswap64(pending[1]);
    std::memcpy(d3d, raw, 16);
    return true;
  };
  const auto put = [&](uint32_t set) {
    const uint32_t n = L32(record + set * 4);
    if (!n) return true;
    const uint8_t* e = record + 16 + set * 96;
    for (const uint8_t* const end = e + size_t(n) * 12; e != end; e += 12) {
      const uint32_t start = L32(e), count = L32(e + 8), last = start + count - 1;
      const uint32_t source = set & 1 ? L32(At(base, L32(e + 4))) + L32(list + 4) : L32(e + 4);
      const uint32_t place = set < 2 ? 120 : 376;
      // Some, within the shader's 256, and from a source not near the device (its constants end below 12 KB, 4 KB are read at most). Else the
      // game's own writer, with its bits by the game's shifts: seven bits of a number count, 64 and more leave nothing, or the sign.
      if (bool(last > 255) | bool(start > last) | bool(source - (device - 0x1000) < 0x4000)) [[unlikely]] {
        if (!bits()) return false;
        const uint32_t first = start >> 2, more = (last >> 2) - first;
        const uint64_t run = uint64_t(int64_t(uint64_t(1) << 63) >> (more & 64 ? 63 : more & 63));
        ctx.r3.u64 = device;
        ctx.r4.u64 = start;
        ctx.r5.u64 = source;
        ctx.r6.u64 = count;
        ctx.r7.u64 = first & 64 ? 0 : run >> (first & 63);
        if (s.Open()) return false;
        if (set < 2) ::sub_821FE108(ctx, base);
        else ::sub_821FE230(ctx, base);
        continue;
      }
      if (!s.Note(device + (start + place) * 16, count * 16)) return false;
      uint8_t* d = d3d + (start + place) * 16;
      const uint8_t* p = At(base, source);
      const uint8_t* const until = p + count * 16;
      do {
        StRaw(d, LdRaw(p));
        d += 16;
        p += 16;
      } while (p != until);
      pending[set >> 1] |= Groups(start, last);
    }
    return true;
  };
  if (put(0) && put(1) && put(2) && put(3) && bits()) CardDevice(base, device);
  return true;
}

// sub_82375768: one drawn thing's matrix (rows x, y, z, w at self + 80 + 64 k), turned, to constant 120, and turned after its product with the
// camera's (self + 42464) to constant `place`. Each of the product's turned rows is (x column * P0k + y column * P1k) + (z column * P2k + w column *
// P3k): the original's dot products with the same roundings in the same order.
template <class S>
[[gnu::noinline]] static bool PutMatrices(PPCContext& __restrict ctx, uint8_t* base, S& s, uint32_t self_at, uint32_t device, uint32_t k, uint32_t place) {
  const uint8_t* const m = At(base, self_at + 80 + (k << 6));
  const uint8_t* const p = At(base, self_at + 42464);
  const uint32_t to = device + (240 << 4), also = device + ((place + 120) << 4);
  if (!s.Note(to, 64) || !s.Note(also, 64) || !s.Note(device, 8)) return false;
  const f4 m0 = LdRaw(m), m1 = LdRaw(m + 16), m2 = LdRaw(m + 32), m3 = LdRaw(m + 48);
  const f4 a = simde_mm_unpacklo_ps(m0, m2), b = simde_mm_unpacklo_ps(m1, m3), c = simde_mm_unpackhi_ps(m0, m2), d = simde_mm_unpackhi_ps(m1, m3);
  const f4 x = simde_mm_unpacklo_ps(a, b), y = simde_mm_unpackhi_ps(a, b), z = simde_mm_unpacklo_ps(c, d), w = simde_mm_unpackhi_ps(c, d);
  const f4 p0 = Ld(p), p1 = Ld(p + 16), p2 = Ld(p + 32), p3 = Ld(p + 48);
  uint8_t* const o = At(base, to);
  StRaw(o, x);
  StRaw(o + 16, y);
  StRaw(o + 32, z);
  StRaw(o + 48, w);
  ctx.fpscr.enableFlushMode();
  f4 mx = Swap(x), my = Swap(y), mz = Swap(z), mw = Swap(w);
#if !defined(__aarch64__)
  __asm__ volatile("" : "+x"(mx), "+x"(my), "+x"(mz), "+x"(mw));  // the PC: no multiply in front of the change of mode
#endif
  uint8_t* const q = At(base, also);
  St(q, Row(MulK<0>(mx, p0), MulK<0>(my, p1), MulK<0>(mz, p2), MulK<0>(mw, p3)));
  St(q + 16, Row(MulK<1>(mx, p0), MulK<1>(my, p1), MulK<1>(mz, p2), MulK<1>(mw, p3)));
  St(q + 32, Row(MulK<2>(mx, p0), MulK<2>(my, p1), MulK<2>(mz, p2), MulK<2>(mw, p3)));
  St(q + 48, Row(MulK<3>(mx, p0), MulK<3>(my, p1), MulK<3>(mz, p2), MulK<3>(mw, p3)));
  uint8_t* const pending = At(base, device);
  const uint64_t raw = __builtin_bswap64(L64(pending) | Groups(120, 123) | Groups(place, place + 3));
  std::memcpy(pending, &raw, 8);
  CardDevice(base, device);
  return true;
}

// The rows (three each) of n things from number `at` on to constants 133 and up, unless they are the ones there.
template <class S>
[[gnu::noinline]] static bool PutRows(uint8_t* base, S& s, uint32_t self_at, uint32_t device, uint32_t at, int32_t n) {
  uint8_t* const self = At(base, self_at);
  if (L32(self + 44) == at) return true;
  if (!s.Note(self_at + 44, 4)) return false;
  S32(self + 44, at);
  if (n <= 0) return true;
  const uint32_t to = device + (253 << 4);
  if (!s.Note(to, uint32_t(n) * 48) || !s.Note(device, 8)) return false;
  const uint8_t* m = self + 80 + (size_t(at) << 6);
  uint8_t* o = At(base, to);
  uint64_t bits = 0;
  for (int32_t k = 0; k < n; ++k, m += 64, o += 48) {
    const f4 r0 = LdRaw(m), r1 = LdRaw(m + 16), r2 = LdRaw(m + 32);
    StRaw(o, r0);
    StRaw(o + 16, r1);
    StRaw(o + 32, r2);
    bits |= Groups(133 + 3 * uint32_t(k), 135 + 3 * uint32_t(k));
  }
  uint8_t* const pending = At(base, device);
  const uint64_t raw = __builtin_bswap64(L64(pending) | bits);
  std::memcpy(pending, &raw, 8);
  CardDevice(base, device);
  return true;
}
}  // namespace nb_items

// sub_82376450(self r3, list r4, which r5): records the items of one of an object's lists: the groups the camera sees, for each item what is not
// bound yet (shaders, textures, constants, blend factor, streams), its vertex buffer, its index buffer, its matrices and its draws.
// THE IDEA: the walk over the groups runs two items ahead of the recording; an item's eight records are asked for together two items early, what
// they point to (texture objects, constants, buffer headers) one item early, Direct3D's texture headers while the item before is drawn. What is
// bound is kept in registers and compared two words at a time, not read back from self for each; the pending bits and the counters are stored once
// for all an item's constants and a whole list; the matrix product is made from the turned matrix that is uploaded anyway: 16 multiplies by a lane
// and 12 adds, no second turn and no dot products.
// In it: sub_82376510 and sub_82223E68 (is a group seen), sub_82376630 (an item), sub_82376878 (its textures), sub_823769E8 (its constants),
// sub_82376B98 and sub_82375768 (its draws and matrices), sub_821FE108 and sub_821FE230. Weighted streams (sub_82376768) stay a call.
// Whole runs of 40 usual lists by llvm-mca (Cortex-A57, every load in the first cache, Direct3D's own time left out): 373 cycles an item against the
// copies' 517, and 286 against 409 where most items share their textures or constants with the one before. The look-ahead is a quarter of the
// native's instructions and shows as cost there; what it is for, the misses, llvm-mca does not know.
namespace n_82376450 {
template <class S>
[[gnu::always_inline]] inline bool Native(PPCContext& __restrict ctx, uint8_t* base, S& s) {
  using namespace nb_items;
  if (!On(nb_scene::OwnId(0x82376450)) || Off(4451)) [[unlikely]] return false;
  const uint32_t self_at = ctx.r3.u32, list_at = ctx.r4.u32, which = ctx.r5.u32;
  uint8_t* const self = At(base, self_at);
  const uint8_t* const list = At(base, list_at);
  const uint8_t* const groups = At(base, L32(list + 24) + (which << 3));
  const uint32_t group_count = L32(groups + 4);
  if (!group_count) return true;
  const uint32_t device = L32(self);
  const uint8_t* const object = At(base, L32(list));
  const uint32_t place = L32(object + 144);  // the constant its matrix times the camera's goes to
  if (bool((device | self_at) & 15) | bool(place > 252)) [[unlikely]] return false;
  const uint8_t* const table = At(base, L32(object + 124));  // the object's textures
  Walk walk{base, self, list, At(base, L32(groups)), group_count};
  uint64_t bound[3];  // as they lie in self and in an item: (streams, vertex shader), (pixel shader, blend factor), (constants, textures)
  std::memcpy(bound, self + 20, 24);
  const bool many = L32(self + 56) != 0;
  const uint32_t places = L32(self + 64);  // matrices one draw takes
  const int32_t draws = int32_t(L32(self + 68)), rest = int32_t(L32(self + 72));
  uint32_t primitives = 0, items = 0;
  const uint8_t* i0 = nullptr;  // the item recorded now
  const uint8_t* i1 = nullptr;  // the next one
  for (;;) {
    const uint32_t next = walk.Next();
    const uint8_t* const i2 = next ? At(base, next) : nullptr;
    if (i2) AskItem(base, i2);
    if (i1) AskRecords(base, i1, i0 ? i0 : self + 16, table);
    if (i0) {
      uint64_t want[3];
      std::memcpy(want, i0 + 4, 24);
      const uint64_t change[3] = {want[0] ^ bound[0], want[1] ^ bound[1], want[2] ^ bound[2]};
      bound[0] = want[0], bound[1] = want[1], bound[2] = want[2];
      const auto first = [](uint64_t two) { return __builtin_bswap32(uint32_t(two)); };
      const auto second = [](uint64_t two) { return __builtin_bswap32(uint32_t(two >> 32)); };
      const auto bind = [&](uint32_t at, uint32_t value) {
        if (s.Note(self_at + at, 4)) S32(self + at, value);
      };
      if (uint32_t(change[1])) {
        ctx.r3.u64 = device;
        ctx.r4.u64 = L32(At(base, first(want[1])));
        NB_CALL(sub_821F58A8);
        bind(28, first(want[1]));
      }
      if (change[2] >> 32) {
        Textures(ctx, base, s, device, At(base, second(want[2])), table, list);
        if (s.Stopped()) return true;
        bind(40, second(want[2]));
      }
      if (change[1] >> 32) {
        if (which == 3) {
          ctx.r3.u64 = device;
          ctx.r4.u64 = L32(At(base, second(want[1])));
          NB_CALL(sub_8223D118);
        }
        bind(32, second(want[1]));
      }
      if (uint32_t(change[2])) {
        Constants(ctx, base, s, device, At(base, first(want[2])), list);
        if (s.Stopped()) return true;
        bind(36, first(want[2]));
      }
      if (change[0] >> 32) {
        ctx.r3.u64 = device;
        ctx.r4.u64 = L32(At(base, second(want[0])));
        NB_CALL(sub_821F90D8);
        bind(24, second(want[0]));
      }
      if (uint32_t(change[0])) {
        if (L32(At(base, first(want[0])) + 4)) [[unlikely]] {
          ctx.r3.u64 = self_at;
          ctx.r4.u64 = list_at;
          ctx.r5.u64 = first(want[0]);
          ctx.r1.u64 -= 288;  // where the original calls it from: it uploads weights by fours out of its frame, the last ones as the stack had them
          NB_CALL(sub_82376768);
          ctx.r1.u64 += 288;
        }
        bind(20, first(want[0]));
      }
      if (i1 && L32(i1 + 24) != L32(i0 + 24)) AskHeaders(base, i1, table);
      const uint8_t* const vertices = At(base, L32(i0));
      ctx.r3.u64 = device;
      ctx.r4.u64 = 0;
      ctx.r5.u64 = L32(vertices);
      ctx.r6.u64 = 0;
      ctx.r7.u64 = L32(vertices + 4);
      ctx.r8.u64 = 1;
      NB_CALL(sub_821F9438);

      const uint8_t* const indices = At(base, L32(i0 + 28));
      const uint32_t count = L32(indices + 4);
      primitives += count;
      ++items;
      ctx.r3.u64 = device;
      ctx.r4.u64 = L32(indices);
      NB_CALL(sub_821DE438);
      const auto draw = [&](uint32_t times) {
        ctx.r3.u64 = device;
        ctx.r4.u64 = 4;
        ctx.r5.u64 = 0;
        ctx.r6.u64 = 0;
        ctx.r7.u64 = uint32_t(count * times);
      };
      if (!many) [[likely]] {
        for (int32_t k = 0; k < draws; ++k) {
          if (int32_t(L32(self + 44)) != k) {
            if (!s.Note(self_at + 44, 4)) return true;
            S32(self + 44, uint32_t(k));
            if (!PutMatrices(ctx, base, s, self_at, device, uint32_t(k), place)) return true;
          }
          draw(places);
          NB_CALL(sub_8263F358);
        }
      } else {  // many of the same, as many in a draw as the shader takes, then the rest
        uint32_t at = 0;
        for (int32_t k = 0; k < draws; ++k, at += places) {
          if (!PutRows(base, s, self_at, device, at, int32_t(places))) return true;
          draw(places);
          NB_CALL(sub_8263F358);
        }
        if (rest > 0) {
          if (!PutRows(base, s, self_at, device, at, rest)) return true;
          draw(uint32_t(rest));
          NB_CALL(sub_8263F358);
        }
      }
    }
    i0 = i1;
    i1 = i2;
    if (!i0 && !i1) break;
  }
  if (items) {
    if (!s.Note(self_at + 43132, 8)) return true;
    S32(self + 43132, L32(self + 43132) + primitives * L32(self + 60));
    S32(self + 43136, L32(self + 43136) + items * (uint32_t(draws) + (rest > 0)));
    ::banjo::hot::Card(base, self_at + 20, 28);
    ::banjo::hot::Card(base, self_at + 43132, 8);
  }
  return true;
}
}  // namespace n_82376450

// The two passes below draw a camera's list of parts. Three pointers one behind the other lead from a list's entry to what a draw reads first (the
// part, the thing it shows, that one's model), and nearly half of the passes' samples, and 14 of 20 of sub_822E4F98's under them, stood on just those
// loads (console profile r4_directprof, 2026-12-29).
namespace nb_parts {
using namespace nb_items;

// An entry is 28 bytes: the part, +12: is it drawn at all, +24: which lights.
struct Entries {
  uint8_t* const base;
  const uint8_t* const list;
  const int32_t count, step;  // step: 1, or -1 where a pass goes from the last one to the first

  Entries(uint8_t* b, const uint8_t* self, uint32_t camera, int32_t s)
      : base(b), list(At(b, L32(At(b, L32(self + 44) + (camera + 4) * 4)))), count(int32_t(L32(At(b, L32(self + 44) + (camera + 2) * 4)))), step(s) {}
  NB_INLINE const uint8_t* operator[](int32_t i) const { return list + ptrdiff_t(i) * 28; }
  NB_INLINE bool Shown(int32_t i) const { return i >= 0 && i < count && L32((*this)[i] + 12); }
  // The part; the thing it shows; that one's model's first lines: each step reads what the one before asked for. wanted(part) says whether the pass
  // will draw it (a guess: asked again when it is its turn): a part it leaves out is not looked into.
  NB_INLINE void AskPart(int32_t i) const {
    if (!Shown(i)) return;
    const uint32_t part = L32((*this)[i]);
    Ask(base, part);
    Ask(base, part + 64);
  }
  template <class Wanted>
  NB_INLINE bool AskThing(int32_t i, Wanted wanted) const {
    if (!Shown(i) || !wanted(L32((*this)[i]))) return false;
    Ask(base, L32(At(base, L32((*this)[i]))));
    return true;
  }
  NB_INLINE void AskModel(int32_t i) const {
    const uint32_t model = L32(At(base, L32(At(base, L32((*this)[i])))) + 8);
    Ask(base, model);
    Ask(base, model + 112);
    Ask(base, model + 432);
  }
  bool next = false;  // the entry behind this one is wanted
  template <class Wanted>
  NB_INLINE void Ahead(int32_t i, Wanted wanted) {
    AskPart(i + 3 * step);
    const bool then = AskThing(i + 2 * step, wanted);
    if (next) AskModel(i + step);
    next = then;
  }
};

// The guard compares up to the first call it cannot repeat. The original's copy gets further than these natives do (it has its first callees in it),
// so under the guard the copy runs.
template <class S>
NB_INLINE bool Guarded() { return !std::is_same_v<S, ::banjo::hot::Fast> || ::banjo::hot::GuardBusy(); }

NB_INLINE void Matrix(uint8_t* base, uint32_t to, uint32_t from) {
  const uint8_t* const p = At(base, from & ~15u);
  const f4 a = LdRaw(p), b = LdRaw(p + 16), c = LdRaw(p + 32), d = LdRaw(p + 48);
  uint8_t* const o = At(base, to);
  StRaw(o, a);
  StRaw(o + 16, b);
  StRaw(o + 32, c);
  StRaw(o + 48, d);
}

// A pass over a camera's parts: what both have in common. Calls are the original's, in its order; ctx.r1 is the pass's frame.
struct Pass {
  PPCContext& __restrict ctx;
  uint8_t* const base;
  const uint32_t self_at, sp;
  const uint8_t* const self = At(base, self_at);
  const uint32_t scene = L32(self + 40), camera = L32(self + 52), eye = L32(self + 72), state = L32(self + 68);
  const uint32_t device = L32(At(base, state)), view = scene + (camera << 9);

  NB_INLINE void Args(uint32_t a, uint32_t b) const { ctx.r3.u64 = a, ctx.r4.u64 = b; }
  NB_INLINE void Args(uint32_t a, uint32_t b, uint32_t c) const { Args(a, b), ctx.r5.u64 = c; }
  NB_INLINE void Args(uint32_t a, uint32_t b, uint32_t c, uint32_t d) const { Args(a, b, c), ctx.r6.u64 = d; }

  // What a part is drawn with (sub_8237D1B8's second argument), in the frame.
  NB_INLINE void How(uint32_t at, uint32_t kind) const {
    uint8_t* const o = At(base, at);
    S32(o, state);
    S32(o + 4, kind);
    S32(o + 8, L32(At(base, scene + 3652)));
    S32(o + 12, camera);
    simde_mm_store_si128((simde__m128i*)(o + 16), simde_mm_shuffle_epi8(simde_mm_load_si128((simde__m128i*)ctx.v75.u8), simde_mm_load_si128((simde__m128i*)VectorMaskL)));
    S32(o + 32, 1);
    S32(o + 36, 0);
    S32(o + 40, 0);
  }
  NB_INLINE void Camera() const {
    S32(At(base, state + 43096), camera);
    ::banjo::hot::Card(base, state + 43096, 4);
  }
  // The list of commands begins; the pass's states; the device's render states in one word: its stencil's kind if there is a stencil surface, `more`,
  // compare 6. The original stores that word two or three times and the waiting bits four or five times on the way there.
  NB_INLINE void Begin(uint32_t kind, uint32_t cleared, uint32_t more) const {
    ctx.r3.u64 = self_at;
    ::sub_8237CE80(ctx, base);
    Args(L32(self + 56), device, 0, cleared);
    ::sub_823A8798(ctx, base);
    Args(view + 356, state, kind);
    ::sub_82373EB8(ctx, base);
    Args(device, view + 356);
    ::sub_821F2090(ctx, base);
    uint8_t* const d3d = At(base, device);
    S32(d3d + 11884, 1);
    S32(d3d + 10548, (((L32(d3d + 10548) & ~2u) | (L32(d3d + 12464) ? 2u : 0u) | more) & ~0x70u) | 0x60u);
    const uint64_t waiting = __builtin_bswap64(L64(d3d + 16) | 0x20800);
    std::memcpy(d3d + 16, &waiting, 8);
    ::banjo::hot::Card(base, device + 11884, 4);
    ::banjo::hot::Card(base, device + 10548, 4);
    ::banjo::hot::Card(base, device + 16, 8);
    Args(device, eye);
    ::__imp__sub_824A0190(ctx, base);
  }
  NB_INLINE void Lights(uint32_t key) const {
    Args(L32(self + 48), state, 4, key);
    ::sub_8237ACC0(ctx, base);
  }
  // A part's three stencil bits (4, 128, 2) on before its draws and off behind them. The game has two words of them a camera, kept in its image: a bit
  // goes to one or the other as the part's flags say, the device gets the one and both joined, as bytes. (sub_8237D080 and sub_8237D268 with three
  // calls each: every call reads, joins and stores all of it again, and looks whether the stencil test itself goes on or off. That happens where both
  // words are 0, never in a pass, which has a bit of its own set all the time: left to the original.)
  static constexpr uint32_t kBoth = 0x82E100F0, kOne = kBoth + 120;
  template <bool kOn>
  NB_INLINE void States(uint32_t part) const {
    const uint32_t flags = L32(At(base, part + (camera + 21) * 4));
    const uint32_t one = (flags >> 9 & 4) | (flags >> 8 & 128) | (~flags >> 18 & 2), both = 134 & ~one;
    uint8_t* const at_one = At(base, kOne + eye * 4);
    uint8_t* const at_both = At(base, kBoth + eye * 4);
    uint32_t a = L32(at_one), b = L32(at_both);
    if constexpr (!kOn) a &= ~one, b &= ~both;
    if (!(a | b)) [[unlikely]] {
      Args(self_at, part);
      if constexpr (kOn) ::sub_8237D080(ctx, base);
      else ::sub_8237D268(ctx, base);
      return;
    }
    if constexpr (kOn) a |= one, b |= both;
    S32(at_one, a);
    S32(at_both, b);
    uint8_t* const d3d = At(base, device);
    if (one) d3d[10499] = uint8_t(a);
    d3d[10497] = uint8_t(a | b);
    uint64_t waiting;
    std::memcpy(&waiting, d3d + 16, 8);
    waiting |= __builtin_bswap64(uint64_t(0x10000000));
    std::memcpy(d3d + 16, &waiting, 8);
    ::banjo::hot::Card(base, kBoth, 240);
    ::banjo::hot::Card(base, device + 10497, 3);
    ::banjo::hot::Card(base, device + 16, 8);
  }
  NB_INLINE void Draw(uint32_t part, uint32_t how) const {
    Args(part, how);
    ::sub_8237D1B8(ctx, base);
  }
  NB_INLINE void End() const {
    Args(L32(self + 56), device);
    ::__imp__sub_823A8910(ctx, base);
    ctx.r3.u64 = 1;
  }
};
}  // namespace nb_parts

// sub_8237E4C0(pass r3): one camera's parts from the first to the last; where a mirror cuts the scene only those on the pass's side of its plane.
// THE IDEA: the entries' three pointers are followed ahead of the loop, a step an entry (Entries); a part's stencil bits are made in registers and
// stored once, in place of six calls that store them again and again (Pass::States). The ball test is asked for only where a mirror cuts the scene.
// 83 cycles a part against the copy's 211 (llvm-mca, Cortex-A57, every load in the first cache; sub_8237D1B8 in both, the draw under it in neither).
namespace n_8237E4C0 {
template <class S>
[[gnu::always_inline]] inline bool Native(PPCContext& __restrict ctx, uint8_t* base, S&) {
  using namespace nb_parts;
  if (!On(nb_scene::OwnId(0x8237E4C0)) || Off(4452) || Guarded<S>()) [[unlikely]] return false;
  const uint32_t r1 = ctx.r1.u32;
  const Pass pass{ctx, base, ctx.r3.u32, r1 - 352};
  const uint8_t* const scene = At(base, pass.scene);
  const uint32_t side = L32(pass.self + 80), sp = pass.sp;
  const bool cut = L32(scene + 44) == 1 && L32(At(base, pass.scene + pass.eye * 20 + 3688)) != 0;
  if (!cut && side != 2) [[unlikely]] return false;  // nothing to draw, the picture cleared: the copy's
  Entries entries(base, pass.self, pass.camera, 1);
  for (int32_t k = 0; k < 3; ++k) entries.AskPart(k);

  ctx.r1.u64 -= 352;
  S32(At(base, sp), r1);
  pass.How(sp + 144, 4);
  Matrix(base, sp + 192, pass.view + 64);
  Matrix(base, sp + 80, pass.view + (side == 0 ? 192 : side == 1 ? 256 : 128));
  pass.Args(pass.state, sp + 192);
  ::sub_82200498(ctx, base);
  pass.Args(pass.state, sp + 80);
  ::sub_82239C18(ctx, base);
  ctx.r3.u64 = pass.state;
  ctx.f1.f64 = rex::ppc::SingleToDoubleAnyMode(L32(scene + 3660));
  ::sub_823744C0(ctx, base);
  pass.Camera();
  const uint8_t* const of_camera = At(base, pass.scene + (pass.camera << 5));
  ctx.r3.u64 = pass.state;
  simde_mm_store_si128((simde__m128i*)ctx.v1.u8, simde_mm_shuffle_epi8(simde_mm_load_si128((simde__m128i*)At(base, (pass.scene + ((pass.camera + 112) << 5)) & ~15u)),
                                                                       simde_mm_load_si128((simde__m128i*)VectorMaskL)));
  ctx.f1.f64 = rex::ppc::SingleToDoubleAnyMode(L32(of_camera + 3604));
  ctx.f2.f64 = rex::ppc::SingleToDoubleAnyMode(L32(of_camera + 3608));
  ::__imp__sub_82374858(ctx, base);
  pass.Begin(4, side == 2, 4);
  pass.Args(pass.device, 32, pass.eye);
  ::__imp__sub_8249FE70(ctx, base);

  const auto wanted = [&](uint32_t part) {  // (registers no call takes anything from, and 16 bytes below the frame)
    if (!cut) return true;
    pass.Args(part, pass.view + 320);
    ::__imp__sub_8237D158(ctx, base);
    return ctx.r3.u32 == side;
  };
  entries.AskThing(0, wanted);
  entries.next = entries.AskThing(1, wanted);
  bool first = true;
  uint32_t lights = 0;
  for (int32_t i = 0; i < entries.count; ++i) {
    entries.Ahead(i, wanted);
    if (!entries.Shown(i)) continue;
    const uint32_t part = L32(entries[i]), key = L32(entries[i] + 24);
    if (!wanted(part)) continue;
    if (first || key != lights) pass.Lights(key);
    lights = key;
    first = false;
    pass.States<true>(part);
    const uint8_t* const p = At(base, part);
    if (!(L32(p + (pass.camera + 21) * 4) & 0x20) || !(LF(p + 60) < 1.0f)) pass.Draw(part, sp + 144);
    pass.States<false>(part);
  }
  pass.Args(pass.device, 32, pass.eye);
  ::__imp__sub_8249FF38(ctx, base);
  pass.End();
  ctx.r1.u64 += 352;
  return true;
}
}  // namespace n_8237E4C0

// sub_82380C18(pass r3): one camera's parts from the last to the first, those that show a little (part + 60 over 0.35, or all by a switch of the game);
// one with the see-through bit is drawn twice then. THE IDEA is sub_8237E4C0's. 86 cycles a part against the copy's 193, counted the same way.
namespace n_82380C18 {
template <class S>
[[gnu::always_inline]] inline bool Native(PPCContext& __restrict ctx, uint8_t* base, S&) {
  using namespace nb_parts;
  if (!On(nb_scene::OwnId(0x82380C18)) || Off(4453) || Guarded<S>()) [[unlikely]] return false;
  constexpr uint32_t kAll = 0x82E19934;  // the switch, a byte
  const uint32_t r1 = ctx.r1.u32;
  const Pass pass{ctx, base, ctx.r3.u32, r1 - 416};
  const uint32_t sp = pass.sp;
  Entries entries(base, pass.self, pass.camera, -1);
  const int32_t last = entries.count - 1;
  for (int32_t k = 0; k < 3; ++k) entries.AskPart(last - k);

  ctx.r1.u64 -= 416;
  S32(At(base, sp), r1);
  pass.How(sp + 128, 64);
  pass.How(sp + 80, 8);
  Matrix(base, sp + 176, pass.view + 64);
  Matrix(base, sp + 240, pass.view + 128);
  pass.Args(pass.state, sp + 176);
  ::sub_82200498(ctx, base);
  pass.Args(pass.state, sp + 240);
  ::sub_82239C18(ctx, base);
  pass.Camera();
  pass.Begin(8, 1, 0);
  pass.Args(pass.device, 64, pass.eye);
  ::__imp__sub_824A0010(ctx, base);

  const auto wanted = [&](uint32_t part) { return LF(At(base, part + 60)) > 0.35f || *At(base, kAll) != 0; };
  entries.AskThing(last, wanted);
  entries.next = entries.AskThing(last - 1, wanted);
  uint32_t lights = 0;
  for (int32_t i = last; i >= 0; --i) {
    entries.Ahead(i, wanted);
    if (!entries.Shown(i)) continue;
    const uint32_t part = L32(entries[i]), key = L32(entries[i] + 24);
    if (!wanted(part)) continue;
    if (i == last || key != lights) pass.Lights(key);
    lights = key;
    pass.States<true>(part);
    if (L32(At(base, part + (pass.camera + 21) * 4)) & 0x20 && *At(base, kAll)) pass.Draw(part, sp + 128);
    pass.Draw(part, sp + 80);
    pass.States<false>(part);
  }
  pass.Args(pass.device, 64, pass.eye);
  ::__imp__sub_824A00C8(ctx, base);
  pass.End();
  ctx.r1.u64 += 416;
  return true;
}
}  // namespace n_82380C18
}  // namespace banjo::hand
