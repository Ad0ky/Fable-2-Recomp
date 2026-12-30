/**
 * @file    gpu/d3d/hooks/pgr3_bindings.h
 * @brief   The setters' short way for PGR3's own Direct3D objects (XDK 2.0.2099): SetTexture, SetStreamSource, SetIndices,
 *          SetVertexDeclaration and the shaders, on the drawing device.
 *
 * pgr3-nx perf slice 5 (2026-12-29), Table Tennis' setters (natives/tabletennis/setters) on this game's layer. PGR3 makes its textures and
 * buffers itself; its setters (rr6-nx's Rr6Set*, hooks/state.cpp and draw.cpp) count a bind on the new object, look its texture's shadow up
 * in a map under a lock and copy the six fetch words into it, set the device's words through the general functions (every word through
 * StoreWord, five questions each, and a note in the header list), fence the old one and count it down: each count an Rr6IsRenutObject
 * look-up and an acquire-release exchange. 2.8 ms a frame of the Main XThread without the render thread (the console's c2094p runs).
 *
 * Here a call for the drawing device (SetterHot::plain) does them in one go, in the hook itself (QuickHook):
 *  - Renut's own objects (shaders, declarations, surfaces' records, the shadows) lie in its record heap, the game's anywhere else: an
 *    address in the heap's block goes the general way, any other is the game's (Rr6IsRenutObject is false for it: nothing outside the
 *    block is ever marked, AllocHeader and CreateRecord take the block's memory).
 *  - A texture's shadow is kept beside its address with the words it holds (kept_headers_rule.h): while the game's header has the same
 *    words the shadow is neither looked up nor written. The device's words come from the game's header (the words the shadow holds).
 *  - One thread binds (the drawing device's): a bind is one more on the count's byte, a plain load and store; the references' byte
 *    beside it, which other threads count with whole-word exchanges, is not touched, and a store of another thread's makes theirs try
 *    again. An unbind stays an exclusive pair, without barriers: the count and the references are read together, for the destroy.
 *  - A buffer's fence (+4) and its count (+0) in one exclusive store when the old buffer is the device's previous one, as XDK 2099's
 *    SetStreamSource and SetIndices leave them (TagBufferFence2099, then the unbind).
 * Everything else, and every call the short way leaves (an argument out of range, an object of Renut's, a count that would run over),
 * takes the general way as before. XDK 2099's offsets: d3d.h (BufferResource, VertexBuffer, IndexBuffer) and hooks/resource.cpp
 * (Rr6ShadowTexture: the texture's fetch words at +16 into the shadow's +28; Rr6Bind / Rr6Unbind: Common's binds in bits 19-23, the
 * references in its low byte).
 *
 * Round 3, slice 5 (2026-12-30; 1.0 ms a frame of these setters left on the console, c_r2_ab3 and 4): sub_823D8E08's float constants in
 * the hook (BeginConstantsF4, A/B 6300), and the line of the object a setter lets go of asked for as it begins (AskForOld, A/B 6301).
 */
#pragma once

#include "renut_engine/gpu/d3d/d3d_native.h"
#include "renut_engine/gpu/d3d/d3d_native_setters.h"
#include "renut_engine/gpu/d3d/hooks/pgr3_bind_rules.h"  // round 3, slice 5
#include "renut_engine/gpu/d3d/kept_headers_rule.h"
#include "renut_engine/gpu/guest/command_buffers.h"  // AskLastBinding
#include "renut_engine/gpu/guest/guest_memory.h"

namespace renut::gpu::native::p3 {

// What each slot holds as the game knows it (one device: the game has one CreateDevice call), and whose device the short way is for.
// The general functions keep the same slots (hooks/state.cpp's g_rr6_*, hooks/draw.cpp's g_rr6_vs / g_rr6_ps are these).
struct alignas(64) Bindings {
  u32 device = 0;                   // 0: the short way is shut (RefreshBindings, at the Swap)
  u32 heap_va = 0, heap_bytes = 0;  // Renut's record heap: an object in it is Renut's own, any other the game's
  u32 checked = 0;                  // pgr3_bind_short_way_verify: the device; 'device' stays 0, the general functions check each call
  u32 asks = 0;                     // the header list's step, and the next call's object asked for (pgr3_bind_ask_ahead)
  u32 quick = 0;                    // round 3, slice 5: kQuick* below (RefreshBindings; each its key and in-run A/B)
  u32 old_mask = 0;                 // round 3, slice 5: ~0u while kQuickOldLine (AskForOld)
  u32 indices = 0, declaration = 0, vertex_shader = 0, pixel_shader = 0;
  u32 depth = 0;
  u32 streams[16] = {};
  u32 textures[26] = {};
  u32 targets[4] = {};
};
// pgr3-nx round 3, slice 5 (2026-12-30; the Main XThread without a render thread): Bindings::quick's bits, set at the Swap.
//  kQuickConstants (pgr3_quick_constants, A/B 6300): sub_823D8E08, the float constants through the ring, done in its hook for the drawing
//    device (BeginConstantsF4 below). It does not need the short way of the binds.
//  kQuickOldLine (pgr3_bind_old_line, A/B 6301): a setter that lets the game's object go asks for that object's line as it begins.
constexpr u32 kQuickConstants = 1, kQuickOldLine = 2;
#if defined(__SWITCH__)
#define P3_NEAR [[gnu::visibility("hidden")]]  // (reached without the GOT)
#else
#define P3_NEAR
#endif
P3_NEAR extern Bindings g_bound;  // hooks/resource.cpp, as all below
P3_NEAR extern KeptHeaders g_kept;
void RefreshBindings();             // once a frame, at the Swap: opens or shuts the short way
u32 FillShadow(u32 texture);        // the texture's shadow made or filled (Rr6ShadowTexture), and kept; 0: none to be had
void DestroyUnbound(u32 resource);  // the last bind of an object without references went: Rr6Unbind's destroy
// hooks/state.cpp: the same setters for a call whose object the header list does not have where it is due (or with no list).
P3_NEAR [[gnu::noinline]] bool SetTextureSlow(u64 plain, u8 *base, u32 sampler, u32 to);
P3_NEAR [[gnu::noinline]] bool SetStreamSourceSlow(u64 plain, u8 *base, u32 stream, u32 to, u32 offset, u32 stride);
P3_NEAR [[gnu::noinline]] bool SetIndicesSlow(u64 plain, u8 *base, u32 to);

using setters::PlainDevice;

// Renut's own (the heap's block; 0 is not in it: the block lies above 0).
[[gnu::always_inline]] inline bool Ours(u32 va) { return va - g_bound.heap_va < g_bound.heap_bytes; }

// The header list (d3d/header_seq.h, the setters' g_header_seq): a key a call that reads a game's header (the address and its kind).
// Its lines at both ends asked for, for a write (the count), and a texture's kept entry.
[[gnu::always_inline]] inline void AskForObject(PlainDevice d, u32 key) {
  const u8 *const at = d.Guest<u8>(key & ~3u);
  const bool texture = (key & 3) == u32(KeptKind::kTexture);
  __builtin_prefetch(at, 1);
  __builtin_prefetch(at + (texture ? 39 : 19), 1);  // a texture's fetch words end at +40, a buffer's at +20
  if (texture)
    __builtin_prefetch(&g_kept.set[KeptHeaders::SetOf(key)]);
}
// How a setter takes its place in the list. Usual: the call is where the last frame's list has it, and the object of the call after
// the next is asked for; else nothing is done (false), and the setter's Slow form runs. Slow: the place looked for, the next two asked for.
enum class Way { kUsual, kSlow };
template <Way kWay>
[[gnu::always_inline]] inline bool ListStep(PlainDevice d, u32 key) {
  if (!g_bound.asks)
    return true;
  HeaderSeq &seq = setters::g_header_seq;
  if constexpr (kWay == Way::kSlow) {
    const HeaderSeq::Ahead ahead = seq.Note(key);
    if (ahead.next)
      AskForObject(d, ahead.next);
    if (ahead.next2)
      AskForObject(d, ahead.next2);
    return true;
  } else {
    u32 ahead;
    if (!seq.Step(key, &ahead)) [[unlikely]]
      return false;
    if (ahead)
      AskForObject(d, ahead);
    return true;
  }
}

// One bind less on the game's object at 'header' (Common's binds, bits 19-23): an exclusive pair without barriers (no other memory is
// ordered by it: a texture's fence is its shadow's, and the drawing thread alone binds). The count's new word, host order.
[[gnu::always_inline]] inline u32 CountUnbindWord(u8 *header) {
#if defined(__SWITCH__)
  u32 raw, now, failed;
  __asm__ __volatile__(
      "1: ldxr %w[raw], %[word]\n"
      "   rev %w[now], %w[raw]\n"
      "   sub %w[now], %w[now], #0x80, lsl #12\n"
      "   rev %w[raw], %w[now]\n"
      "   stxr %w[failed], %w[raw], %[word]\n"
      "   cbnz %w[failed], 1b\n"
      : [raw] "=&r"(raw), [now] "=&r"(now), [failed] "=&r"(failed), [word] "+Q"(*reinterpret_cast<u32 *>(header)));
  return now;
#else
  auto *const word = reinterpret_cast<u32 *>(header);
  u32 raw = __atomic_load_n(word, __ATOMIC_RELAXED), now;
  do
    now = __builtin_bswap32(raw) - kOneBind;
  while (!__atomic_compare_exchange_n(word, &raw, __builtin_bswap32(now), true, __ATOMIC_RELAXED, __ATOMIC_RELAXED));
  return now;
#endif
}
// The same with the buffer's fence: Common and Fence (+4) in one store, 'fence' as the device holds it (guest order, not 0), so whoever
// sees the count sees the fence. Needs a buffer on 8 bytes (BothInOne).
[[gnu::always_inline]] inline u32 CountUnbindFenced(u8 *header, u32 fence) {
#if defined(__SWITCH__)
  u64 raw;
  u32 now, failed;
  __asm__ __volatile__(
      "1: ldxr %[raw], %[both]\n"
      "   rev %w[now], %w[raw]\n"
      "   sub %w[now], %w[now], #0x80, lsl #12\n"
      "   rev %w[raw], %w[now]\n"
      "   orr %[raw], %[raw], %[fence], lsl #32\n"
      "   stxr %w[failed], %[raw], %[both]\n"
      "   cbnz %w[failed], 1b\n"
      : [raw] "=&r"(raw), [now] "=&r"(now), [failed] "=&r"(failed), [both] "+Q"(*reinterpret_cast<u64 *>(header))
      : [fence] "r"(u64(fence)));
  return now;
#else
  auto *const both = reinterpret_cast<u64 *>(header);
  u64 raw = __atomic_load_n(both, __ATOMIC_RELAXED);
  u32 now;
  do
    now = __builtin_bswap32(u32(raw)) - kOneBind;
  while (!__atomic_compare_exchange_n(both, &raw, u64(fence) << 32 | __builtin_bswap32(now), true, __ATOMIC_RELAXED, __ATOMIC_RELAXED));
  return now;
#endif
}
// Round 3, slice 5 (2026-12-30; pgr3_bind_old_line, A/B 6301): the line of the game's object 'old' that the call will let go of, asked
// for to write as the setter begins. Its count's exclusive pair at the end (CountUnbindWord, CountUnbindFenced) wants the line unique in
// the cache; the object was bound one or more draws ago, and the draws between may push it out of the first cache: on the console
// (c_r2_ab3 and 4) a quarter of SetStreamSource's samples stood at its exclusive pairs. A hint: nothing is read through it. The switch
// is a mask on the address (Bindings::old_mask, all ones or 0), so the off half has the test and no ask. (Also when the call keeps the
// object, one test less: a texture's and a vertex buffer's call read that line first anyway.)
[[gnu::always_inline]] inline void AskForOld(PlainDevice d, u32 old) {
  if (const u32 ask = old & g_bound.old_mask)
    __builtin_prefetch(d.Guest<u8>(ask), 1);
}

// Rr6Unbind for the game's object 'old': the last bind of an object without references destroys it.
[[gnu::always_inline]] inline void UnbindGame(PlainDevice d, u32 old) {
  if (!(CountUnbindWord(const_cast<u8 *>(d.Guest<u8>(old))) & kBindsAndReferences)) [[unlikely]]
    DestroyUnbound(old);
}
// A buffer's: TagBufferFence2099 on the device's previous buffer, then the unbind of the old one (the slot's), as the general functions.
[[gnu::always_inline]] inline void FenceAndUnbindBuffer(PlainDevice d, u32 previous, u32 old, u32 to) {
  const u32 fence = d.Raw(off::FenceTag);  // (guest order)
  if (old && old != to) {
    if (previous == old && fence && BothInOne(old)) [[likely]] {
      if (!(CountUnbindFenced(const_cast<u8 *>(d.Guest<u8>(old)), fence) & kBindsAndReferences)) [[unlikely]]
        DestroyUnbound(old);
      return;
    }
    if (previous && fence)
      const_cast<u32 *>(d.Guest<u32>(previous))[1] = fence;
    UnbindGame(d, old);
    return;
  }
  if (previous && fence)  // (the same buffer again: its fence moves on all the same)
    const_cast<u32 *>(d.Guest<u32>(previous))[1] = fence;
}

// SetTexture (Rr6SetTexture: the game's texture on its shadow). False, and nothing done: the general way has to.
template <Way kWay = Way::kUsual>
[[gnu::always_inline]] inline bool SetTexture(PlainDevice d, u32 sampler, u32 to) {
  static_assert(std::size(decltype(g_bound.textures){}) == setters::kTextureSamplers);
  if (sampler >= setters::kTextureSamplers || (!to && g_setter_hot.null_clears)) [[unlikely]]  // (asura_renut_set_texture_null_clears_fetch)
    return false;
  u32 &slot_of_game = g_bound.textures[sampler];
  const u32 old = slot_of_game;
  if (Ours(to) || Ours(old) || (to & 3)) [[unlikely]]
    return false;
  if constexpr (kWay == Way::kUsual)
    AskForOld(d, old);  // (round 3, A/B 6301)
  u32 shadow = 0;
  // The six fetch words as a shadow has them (+28, where ChangedFetchWords reads a header's): the game's header's (+16), read once, so
  // the shadow kept for them and the device's words are made of the same read.
  alignas(8) u8 copy[64];
  u8 *const words = copy + 4;  // (+28 on 8 bytes)
  if (to) {
    u8 *const header = const_cast<u8 *>(d.Guest<u8>(to));
    const u32 key = KeptHeaders::KeyOf(to, KeptKind::kTexture);
    std::memcpy(words + 28, header + 16, 24);
    shadow = g_kept.Shadow<KeptKind::kTexture>(key, ImageOfShadow<KeptKind::kTexture>(words));
    if constexpr (kWay == Way::kUsual) {
      if (!shadow || !ListStep<kWay>(d, key)) [[unlikely]]
        return SetTextureSlow(d.id, d.base, sampler, to);
    } else {
      ListStep<kWay>(d, key);
      if (!shadow) {
        shadow = FillShadow(to);
        if (!shadow)
          return false;
        std::memcpy(words + 28, d.Guest<u8>(shadow) + 28, 24);  // (what the shadow holds now: the general way reads it there)
      }
    }
    if (to != old && !CountBind(header)) [[unlikely]]
      return false;
  }
  slot_of_game = to;
  if (to) {
    const u32 fetch = setters::Fetch(sampler, 0);
    u8 *const at = d.bytes + fetch;
    const TextureFetchChange change = ChangedFetchWords(words, at, d.B(setters::kMaxMipLevel + sampler), d.B(setters::kMinMipLevel + sampler));
    if (change.pair[0] | change.pair[1] | change.pair[2]) {
      u64 marks = 0;  // (a line ends between two pairs or nowhere: the constants are 8-aligned)
      static_assert(off::TextureFetch % 8 == 0);
      for (u32 k = 0; k < 3; ++k) {
        reinterpret_cast<u64 *>(at)[k] ^= change.pair[k];
        marks |= change.pair[k] ? setters::TouchBitInChunks(fetch + 8 * k) : 0;
      }
      d.Mark(marks);
      if (setters::AsksForRecords()) [[likely]] {  // port 1831's hints, as the base's short way gives them
        ask_ahead::Texture(shadow, d.W(fetch), d.W(fetch + 4));
        ask_ahead::Line(d.Guest<u8>(shadow) + 28);  // the draw reads the shadow's words, which this way did not
      }
    }
  }
  const u32 slot = off::Textures + sampler * 4;
  const u32 previous = d.W(slot);
  d.SetWordFrom(slot, previous, shadow);
  if (previous)
    setters::TagPrevious(d, previous);  // TagResourceFence: the shadow's (or Renut texture's) Fence, +8
  if (old && old != to)
    UnbindGame(d, old);
  return true;
}

// SetStreamSource (XDK 2099's buffer is the device's own: its fetch words at +12, its fence at +4).
template <Way kWay = Way::kUsual>
[[gnu::always_inline]] inline bool SetStreamSource(PlainDevice d, u32 stream, u32 to, u32 offset, u32 stride) {
  if (stream >= std::size(g_bound.streams)) [[unlikely]]
    return false;
  u32 &slot_of_game = g_bound.streams[stream];
  const u32 old = slot_of_game;
  if (Ours(to) || Ours(old)) [[unlikely]]
    return false;
  if constexpr (kWay == Way::kUsual)
    AskForOld(d, old);  // (round 3, A/B 6301)
  u64 pair = 0;
  if (to) {
    if (!ListStep<kWay>(d, KeptHeaders::KeyOf(to, KeptKind::kVertices))) [[unlikely]]
      return SetStreamSourceSlow(d.id, d.base, stream, to, offset, stride);
    u8 *const header = const_cast<u8 *>(d.Guest<u8>(to));
    const u64 words = __builtin_bswap64(RawAt<u64>(header + d3d::kVertexBufferFetchOffset));
    pair = u64(GpuAddress(u32(words >> 32) + offset)) << 32 | u32(u32(words) - offset);
    if (to != old && !CountBind(header)) [[unlikely]]
      return false;
  }
  slot_of_game = to;
  if (to) {
    // Stream n is VertexFetch[17 - n]: its two words, 8-aligned, as one.
    const u32 fetch = off::VertexFetch + (17 - stream) * 8;
    static_assert(off::VertexFetch % 8 == 0);
    if (d.Q(fetch) != pair) {
      *reinterpret_cast<be_u64 *>(d.bytes + fetch) = pair;
      d.Mark(setters::TouchBitInChunks(fetch));
    }
  }
  const u32 slot = off::StreamSources + stream * 4;
  const u32 previous = d.W(slot);
  d.SetWordFrom(slot, previous, to);
  d.SetB(off::StreamStrides + stream, u8(stride >> 2));
  FenceAndUnbindBuffer(d, previous, old, to);
  return true;
}

// SetIndices. (The device's previous buffer is fenced; only a new one's header is read, for its count.)
template <Way kWay = Way::kUsual>
[[gnu::always_inline]] inline bool SetIndices(PlainDevice d, u32 to) {
  u32 &slot_of_game = g_bound.indices;
  const u32 old = slot_of_game;
  if (Ours(to) || Ours(old)) [[unlikely]]
    return false;
  if constexpr (kWay == Way::kUsual)
    AskForOld(d, old);  // (round 3, A/B 6301)
  if (to && to != old) {
    if (!ListStep<kWay>(d, KeptHeaders::KeyOf(to, KeptKind::kIndices))) [[unlikely]]
      return SetIndicesSlow(d.id, d.base, to);
    if (!CountBind(const_cast<u8 *>(d.Guest<u8>(to)))) [[unlikely]]
      return false;
  }
  slot_of_game = to;
  const u32 previous = d.W(off::IndexBuffer);
  d.SetWordFrom(off::IndexBuffer, previous, to);
  if (setters::AsksForRecords() && previous != to && to)  // port 1831's hint
    ask_ahead::IndexHeader(d.Guest<u8>(to));
  FenceAndUnbindBuffer(d, previous, old, to);
  return true;
}

// Declarations and shaders are Renut's own records in this game: a bind is a reference (AddRef / Release, the count at +4). 'words' sets
// the device's. The first reference and the last go the general way (AddRefResource; Rr6Unbind, which destroys).
template <class Words>
[[gnu::always_inline]] inline bool SetRecord(PlainDevice d, u32 &slot, u32 to, Words words) {
  const u32 old = slot;
  if (old == to) {
    words();
    return true;
  }
  if ((to && !Ours(to)) || (old && !Ours(old))) [[unlikely]]
    return false;
  if (old)
    __builtin_prefetch(d.Guest<u8>(old), 1);
  if (to && !CountReferenceOf<true>(const_cast<u8 *>(d.Guest<u8>(to)))) [[unlikely]]
    AddRefResource(to);
  slot = to;
  words();
  if (old && !CountReferenceOf<false>(const_cast<u8 *>(d.Guest<u8>(old)))) [[unlikely]]
    Rr6Unbind(old);
  return true;
}
[[gnu::always_inline]] inline bool SetVertexDeclaration(PlainDevice d, u32 to) {
  return SetRecord(d, g_bound.declaration, to, [&] {
    if (d.ChangeW(setters::kVertexDeclaration, to) && setters::AsksForRecords())  // port 1831's hint
      ask_ahead::Declaration(to);
  });
}
// native::SetVertexShader's words, with the base's short way's hints (hooks/draw.cpp, D3DDevice_SetVertexShader_hook's).
[[gnu::always_inline]] inline bool SetVertexShader(PlainDevice d, u32 to) {
  return SetRecord(d, g_bound.vertex_shader, to, [&] {
    const bool other = d.ChangeW(setters::kVertexShader, to);
    d.SetB(off::Flags2, d.B(off::Flags2) & 0x7F);
    if (g_setter_hot.round4 & kRound4AskBinding)  // port 1591
      AskLastBinding(to);
    if (other && setters::AsksForRecords())  // port 1831
      ask_ahead::Shader(to);
  });
}
[[gnu::always_inline]] inline bool SetPixelShader(PlainDevice d, u32 to) {
  return SetRecord(d, g_bound.pixel_shader, to, [&] {
    if (d.ChangeW(setters::kPixelShader, to) && setters::AsksForRecords())  // port 1831
      ask_ahead::Shader(to);
  });
}

// Round 3, slice 5 (2026-12-30; pgr3_quick_constants, A/B 6300): Pgr3BeginShaderConstantF4_hook (hooks/state.cpp: the game's sub_823D8E08,
// XDK 2099's float constants through the ring) for the drawing device. The registers' groups pending (m_Pending word 0 for the vertex
// shader's, 1 for the pixel shader's), and in '*at' the address the game writes the values to, the device's own constants. The general
// hook looked for the device (DeviceAt), set the groups one by one in a loop and called DirtyPending, which compared and called StoreQuad,
// which marked: about 110 instructions and two calls for the game's usual 4x4 matrix, 0.13 ms a frame of the Main XThread with
// DirtyPending's and most of StoreQuad's samples besides (c_r2_ab3 and 4). The same word, compared and written when it is another; no
// mark (m_Pending lies before the chunks: StoreQuad's is nothing too). False, nothing done: a count out of range, the general hook's (it
// warns).
[[gnu::always_inline]] inline bool BeginConstantsF4(PlainDevice d, u32 pixel, u32 start, u32 count, u32 *at) {
  const u32 reg = (start - pixel * 256) & 0x1FF, first = reg & 255;
  if (!ConstantsInRange(first, count)) [[unlikely]]
    return false;
  const u64 groups = ConstantGroups(first, count);
  constexpr u32 kVertexAt = Device::PendingAt(0), kPixelAt = Device::PendingAt(1);
  static_assert(TouchBits(kVertexAt, 16) == 0, "m_Pending lies before the chunks: no mark");
  constexpr u32 kConstants = u32(offsetof(d3d::Device, m_Constants));
  const u32 pending = reg < 256 ? kVertexAt : kPixelAt;
  const u64 is = d.Q(pending), now = is | groups;
  if (now != is)
    *reinterpret_cast<be_u64 *>(d.bytes + pending) = now;
  *at = u32(d.id) + kConstants + u32(reg < 256 ? offsetof(d3d::Constants, VertexShaderF) : offsetof(d3d::Constants, PixelShaderF)) +
        first * 16;
  return true;
}

// Whether a call for 'device' may go the short way.
[[gnu::always_inline]] inline bool ShortWay(u64 plain, u32 device) { return u32(plain) == device && g_bound.device == device; }
// The same for our own code, which has no guest base at hand.
[[gnu::always_inline]] inline PlainDevice ShortDevice(u64 plain) { return PlainDevice(plain, detail::GuestVirtualBase()); }

// A hook's short way (banjo_renut_select.h: QuickHook), as RENUT_QUICK_HOOK, while the game's objects may go it.
#define P3_QUICK_HOOK(function, ...)                                                        \
  template <>                                                                               \
  struct QuickHook<function> {                                                              \
    static constexpr bool kHas = true;                                                      \
    [[gnu::always_inline]] static bool Run(PPCContext &ctx, uint8_t *base) {                \
      const u64 plain = ::renut::gpu::native::g_setter_hot.plain;                           \
      if (!::renut::gpu::native::p3::ShortWay(plain, ctx.r3.u32)) [[unlikely]]              \
        return false;                                                                       \
      const ::renut::gpu::native::setters::PlainDevice d(plain, base);                      \
      __VA_ARGS__                                                                           \
    }                                                                                       \
  };

}  // namespace renut::gpu::native::p3
