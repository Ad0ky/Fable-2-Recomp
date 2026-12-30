/**
 * @file    d3d/hooks/tt_bindings.h of tabletennis-nx (not built here: README.md beside it)
 * @brief   The setters' short way for Table Tennis' own objects: SetTexture, SetStreamSource, SetIndices, SetVertexDeclaration and the shaders on
 *          the drawing device.
 *
 * tabletennis-nx (2026-12-29): this game's setters bind the game's objects (XDK 2.0.2417's headers): count a bind on the new one, bring its shadow
 * header up to date, set the device's words from the shadow, fence and count down the old one. Each step was a general function that asked
 * its own questions (whose object, which device, which switches): a tenth of a core in a match. Here a call for the drawing device
 * (SetterHot::plain) does them in one go: the shadow's words are kept beside its address (kept_headers_rule.h), so the shadow itself is not
 * touched while the game's header is the same, and the device's words come from the game's header. The general functions stay for the rest.
 */
#pragma once

#include "renut_engine/gpu/d3d/d3d_native.h"
#include "renut_engine/gpu/d3d/d3d_native_setters.h"
#include "renut_engine/gpu/d3d/group_seq.h"
#include "renut_engine/gpu/d3d/kept_headers_rule.h"
#include "renut_engine/gpu/guest/command_buffers.h"  // AskLastBinding
#include "renut_engine/gpu/guest/guest_memory.h"

namespace renut::gpu::native::tt {

// What each slot holds as the game knows it (one device: this game has one CreateDevice call), and whose device the short way is for.
struct alignas(64) Bindings {
  u32 device = 0;  // 0: the short way is shut (RefreshBindings, at the Swap)
  u32 heap_va = 0, heap_bytes = 0;  // the records' block: an object in it is Renut's own, any other the game's
  u32 indices = 0, declaration = 0, vertex_shader = 0, pixel_shader = 0;
  u32 mesh_device = 0;  // 'device' too, for the mesh draws in one (tt_mesh_draw_in_one)
  u32 states_device = 0;  // the drawing device while its states can be set several at once (tt_states_in_one), or 0
  u32 states_checked = 0;  // tt_states_in_one_verify
  u32 lists_kept = 0;      // tt_state_lists_kept
  u32 starts_device = 0;   // 'states_device' too, for the states at the start of a way of drawing (sub_8215B638, the samplers of sub_82226048)
  u32 asks_meshes = 0;     // the lines of the next mesh are asked for
  u32 textures_device = 0;  // 'device' too, for the textures of an effect's pass (TtSetTextures)
  u32 streams[16] = {};
  u32 textures[26] = {};
  u32 targets[4] = {};
  u32 depth = 0;
  u32 checked = 0;  // tt_bind_short_way_verify: the device, and 'device' stays 0: the general functions check each call (hooks/state.cpp)
};
#if defined(__SWITCH__)
#define TT_NEAR [[gnu::visibility("hidden")]]  // (reached without the GOT)
#else
#define TT_NEAR
#endif
TT_NEAR extern Bindings g_bound;    // hooks/resource.cpp, as all below
TT_NEAR extern KeptHeaders g_kept;
TT_NEAR extern GroupSeq g_groups;
void RefreshBindings();             // once a frame, at the Swap: opens or shuts the short way
u32 StatesDevice(u64 plain);        // hooks/state.cpp
u32 FillShadow(u32 key);            // the shadow of the game's object made or filled, and kept; 0: the heap is full
void DestroyUnbound(u32 resource);  // the last bind of an object without references went
TT_NEAR [[gnu::noinline]] bool SetIndicesSlow(u64 plain, u8 *base, u32 to);  // hooks/state.cpp: the same setters with nothing kept to go by
TT_NEAR [[gnu::noinline]] bool SetStreamSourceSlow(u64 plain, u8 *base, u32 stream, u32 to, u32 offset, u32 stride);
TT_NEAR [[gnu::noinline]] bool SetTextureSlow(u64 plain, u8 *base, u32 sampler, u32 to);

using setters::PlainDevice;

// (0 is not in the block: it lies below 4 GB less its size.)
[[gnu::always_inline]] inline bool Ours(u32 va) { return va - g_bound.heap_va < g_bound.heap_bytes; }

// The header a later call will read, by its key in the setters' list (d3d/header_seq.h): both its ends (the first will be written: the count),
// and where its shadow is kept.
[[gnu::always_inline]] inline void AskForObject(PlainDevice d, u32 key) {
  const u8 *const at = d.Guest<u8>(key & ~3u);
  __builtin_prefetch(at, 1);
  __builtin_prefetch(at + ((key & 3) == u32(KeptKind::kTexture) ? 39 : 19));
  __builtin_prefetch(&g_kept.set[KeptHeaders::SetOf(key)]);
}

// How a setter gets the shadow. Usual: the call is where the setters' list of the last frame has it and the shadow is up to date, or nothing is
// done. Slow: the list's place is looked for, the shadow filled. Unlisted: for a caller that asks for the lines itself, those of the old object too.
enum class Way { kUsual, kSlow, kUnlisted };
// The shadow of the game's object 'to' (not 0), holding what its header holds now. 0: not to be had this way.
template <KeptKind kKind, Way kWay>
[[gnu::always_inline]] inline u32 ShadowOf(PlainDevice d, u32 to, const HeaderImage &image) {
  const u32 key = KeptHeaders::KeyOf(to, kKind);
  u32 shadow = g_kept.Shadow<kKind>(key, image);
  HeaderSeq &seq = setters::g_header_seq;
  if constexpr (kWay == Way::kUnlisted) {
    return shadow;
  } else if constexpr (kWay == Way::kSlow) {
    const HeaderSeq::Ahead ahead = seq.Note(key);
    if (ahead.next)
      AskForObject(d, ahead.next);
    if (ahead.next2)
      AskForObject(d, ahead.next2);
    if (!shadow)
      shadow = FillShadow(key);
  } else {
    u32 ahead;  // (not asked for: measured on the console, it gains nothing here)
    if (!shadow || !seq.Step(key, &ahead)) [[unlikely]]
      return 0;
  }
  return shadow;
}

// The old object, after its slot has the new one: XDK 2.0.2417's unbind. Its fence takes the device's, so that the game's wait before it frees
// the object covers the draws made with it, and the last one of an object without references destroys it.
[[gnu::always_inline]] inline void Unbind(PlainDevice d, u32 old) {
  if (!BothInOne(old)) [[unlikely]] {
    Rr6Unbind(old);
    return;
  }
  if (!(CountUnbind(const_cast<u8 *>(d.Guest<u8>(old)), d.Raw(off::FenceTag)) & kBindsAndReferences)) [[unlikely]]
    DestroyUnbound(old);
}

// What a setter does for the game's object and its slot, before the device's words: false, and nothing done: the general way has to.
#define TT_SETTER_BEGIN(kind, slot, slow_call)                                              \
  const u32 old = slot;                                                                     \
  if (Ours(to) || Ours(old) || (to & 3)) [[unlikely]]                                       \
    return false;                                                                           \
  if (kWay != Way::kUnlisted && old && old != to)                                           \
    __builtin_prefetch(d.Guest<u8>(old), 1);                                                \
  u32 shadow = 0;                                                                           \
  HeaderImage image;                                                                        \
  if (to) {                                                                                 \
    u8 *const header = const_cast<u8 *>(d.Guest<u8>(to));                                   \
    image = ImageOf<kind>(header);                                                          \
    shadow = ShadowOf<kind, kWay>(d, to, image);                                           \
    if (!shadow) [[unlikely]] {                                                             \
      if constexpr (kWay == Way::kSlow)                                                     \
        return false;                                                                       \
      else                                                                                  \
        return slow_call;                                                                   \
    }                                                                                       \
    if (to != old && !CountBind(header)) [[unlikely]]                                       \
      return false;                                                                         \
  }                                                                                         \
  slot = to;

// (No fence into an old buffer's shadow, here and at the streams: only a lock would wait for it, and the locks take the game's own buffer.)
template <Way kWay = Way::kUsual>
[[gnu::always_inline]] inline bool SetIndices(PlainDevice d, u32 to) {
  TT_SETTER_BEGIN(KeptKind::kIndices, g_bound.indices, SetIndicesSlow(d.id, d.base, to))
  if (d.ChangeW(off::IndexBuffer, shadow) && to && setters::AsksForRecords())
    ask_ahead::IndexHeader(d.Guest<u8>(shadow));
  if (old && old != to)
    Unbind(d, old);
  return true;
}

template <Way kWay = Way::kUsual>
[[gnu::always_inline]] inline bool SetStreamSource(PlainDevice d, u32 stream, u32 to, u32 offset, u32 stride) {
  if (stream >= std::size(g_bound.streams)) [[unlikely]]
    return false;
  TT_SETTER_BEGIN(KeptKind::kVertices, g_bound.streams[stream], SetStreamSourceSlow(d.id, d.base, stream, to, offset, stride))
  if (to) {
    // Stream n is VertexFetch[17 - n]: its two words, 8-aligned, as one.
    const u32 fetch = off::VertexFetch + (17 - stream) * 8;
    static_assert(off::VertexFetch % 8 == 0);
    const u64 words = __builtin_bswap64(image.word[0]);
    const u64 pair = u64(GpuAddress(u32(words >> 32) + offset)) << 32 | (u32(words) - offset);
    if (d.Q(fetch) != pair) {
      *reinterpret_cast<be_u64 *>(d.bytes + fetch) = pair;
      d.Mark(setters::TouchBitInChunks(fetch));
    }
  }
  d.SetW(off::StreamSources + stream * 4, shadow);
  d.SetB(off::StreamStrides + stream, u8(stride >> 2));
  if (old && old != to)
    Unbind(d, old);
  return true;
}

template <Way kWay = Way::kUsual>
[[gnu::always_inline]] inline bool SetTexture(PlainDevice d, u32 sampler, u32 to) {
  static_assert(std::size(decltype(g_bound.textures){}) == setters::kTextureSamplers);
  if (sampler >= setters::kTextureSamplers || (!to && g_setter_hot.null_clears)) [[unlikely]]  // (asura_renut_set_texture_null_clears_fetch: the general way)
    return false;
  TT_SETTER_BEGIN(KeptKind::kTexture, g_bound.textures[sampler], SetTextureSlow(d.id, d.base, sampler, to))
  if (to) {
    const u32 fetch = setters::Fetch(sampler, 0);
    u8 *const at = d.bytes + fetch;
    // (The six words lie at +28 in the header ChangedFetchWords knows, at +16 in the game's.)
    const TextureFetchChange change = ChangedFetchWords(d.Guest<u8>(to) + 16 - 28, at, d.B(setters::kMaxMipLevel + sampler),
                                                        d.B(setters::kMinMipLevel + sampler));
    if (change.pair[0] | change.pair[1] | change.pair[2]) {
      u64 marks = 0;
      static_assert(off::TextureFetch % 8 == 0);
      for (u32 k = 0; k < 3; ++k) {
        reinterpret_cast<u64 *>(at)[k] ^= change.pair[k];
        marks |= change.pair[k] ? setters::TouchBitInChunks(fetch + 8 * k) : 0;
      }
      d.Mark(marks);
      if (setters::AsksForRecords()) [[likely]] {
        ask_ahead::Texture(shadow, d.W(fetch), d.W(fetch + 4));
        ask_ahead::Line(d.Guest<u8>(shadow) + 28);  // the content check reads the shadow's words, once a texture and frame
      }
    }
  }
  const u32 slot = off::Textures + sampler * 4;
  const u32 previous = d.W(slot);
  d.SetWordFrom(slot, previous, shadow);
  if (previous)
    setters::TagPrevious(d, previous);  // (a texture's lock waits for its shadow's fence)
  if (old && old != to)
    Unbind(d, old);
  return true;
}
#undef TT_SETTER_BEGIN

// Shaders and declarations are Renut's own records in this game: a bind is a reference. 'words' sets the device's.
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
    if (d.ChangeW(setters::kVertexDeclaration, to) && setters::AsksForRecords())
      ask_ahead::Declaration(to);
  });
}
// The device's words of a vertex shader (what the game's own bind calls: it counts the references itself).
[[gnu::always_inline]] inline void BindVertexShader(PlainDevice d, u32 to) {
  const bool other = d.ChangeW(setters::kVertexShader, to);
  d.SetB(off::Flags2, d.B(off::Flags2) & 0x7F);
  if (g_setter_hot.round4 & kRound4AskBinding)
    AskLastBinding(to);
  if (other && setters::AsksForRecords())
    ask_ahead::Shader(to);
}
[[gnu::always_inline]] inline bool SetVertexShader(PlainDevice d, u32 to) {
  return SetRecord(d, g_bound.vertex_shader, to, [&] { BindVertexShader(d, to); });
}
constexpr u32 kGamesPixelShader = 12944;  // the game reads its current pixel shader there (hooks/draw.cpp, Rr6SetPixelShader)
[[gnu::always_inline]] inline bool SetPixelShader(PlainDevice d, u32 to) {
  return SetRecord(d, g_bound.pixel_shader, to, [&] {
    if (d.ChangeW(setters::kPixelShader, to) && setters::AsksForRecords())
      ask_ahead::Shader(to);
    d.Raw(kGamesPixelShader) = __builtin_bswap32(to);
  });
}

// sub_820EE710: a mesh drawn. r3: its group (+0, +4: two sets of vertices, +16, +20: their indices, +48: other vertices; +54, +64 halfwords: how
// many indices, the primitive), r4: which set, r5: the second stream's vertices or 0, r6's low byte: the other vertices. A vertex buffer has
// its Direct3D header at +16 and its stride at +212, an index buffer its header at +12.
struct MeshDraw {
  u32 key;
  u32 index_struct, vertex_struct, second;
  u32 indices, vertices, stride, second_vertices, second_stride;
  u32 primitive, count;
};
template <class Guest>
[[gnu::always_inline]] inline MeshDraw ReadMeshDraw(const PPCContext &ctx, Guest guest) {
  MeshDraw m;
  const u32 group = ctx.r3.u32, set = group + 4 * ctx.r4.u32;
  const bool other = (ctx.r6.u32 & 0xFF) != 0;
  const auto half = [&](u32 va) { return u32(__builtin_bswap16(*reinterpret_cast<const u16 *>(guest(va)))); };
  const auto word = [&](u32 va) { return __builtin_bswap32(*reinterpret_cast<const u32 *>(guest(va))); };
  m.key = set | u32(other);
  m.vertex_struct = word(other ? group + 48 : set);
  m.index_struct = word(set + 16);
  m.count = half(group + 54);
  m.primitive = half(group + 64);
  m.second = ctx.r5.u32;
  m.indices = word(m.index_struct + 12);
  m.vertices = word(m.vertex_struct + 16);
  m.stride = word(m.vertex_struct + 212);
  m.second_vertices = m.second ? word(m.second + 16) : 0;
  m.second_stride = m.second ? word(m.second + 212) : 0;
  return m;
}
// The lines a mesh draw reads, from the last frame's list: this one's into the first cache, all at once, before the first is looked at
// (they were asked for a draw ago, into the second) ..
[[gnu::always_inline]] inline void AskForMesh(PlainDevice d, const GroupDraw *e) {
  const auto ask = [&](u32 va) { __builtin_prefetch(d.Guest<u8>(va)); };
  const auto ask_kept = [](u32 set) { __builtin_prefetch(&g_kept.set[set % std::size(g_kept.set)]); };
  ask(e->index_struct + 12), ask(e->vertex_struct + 16), ask(e->vertex_struct + 212);
  __builtin_prefetch(d.Guest<u8>(e->index_header), 1);
  __builtin_prefetch(d.Guest<u8>(e->vertex_header), 1);
  ask_kept(e->kept), ask_kept(e->kept >> 16);
}
// .. and the next one's, when this one's are done with.
[[gnu::always_inline]] inline void AskForNextMesh(PlainDevice d, const GroupDraw *e) {
  const GroupDraw &n = e[1];
  if (!n.key) [[unlikely]]
    return;
  const auto ask = [&](u32 va) { ask_ahead::Line(d.Guest<u8>(va)); };
  ask(n.key), ask(n.key + 60);
  ask(n.index_struct + 12), ask(n.vertex_struct + 16), ask(n.vertex_struct + 212);
  ask(n.index_header), ask(n.index_header + 19), ask(n.vertex_header), ask(n.vertex_header + 19);
  ask_ahead::Line(&g_kept.set[n.kept % std::size(g_kept.set)]);
  ask_ahead::Line(&g_kept.set[(n.kept >> 16) % std::size(g_kept.set)]);
  if (n.second) {
    ask(n.second + 16), ask(n.second + 212);
    ask(n.second_header), ask(n.second_header + 19);
  }
}

// Whether a call for 'device' may go the short way.
[[gnu::always_inline]] inline bool ShortWay(u64 plain, u32 device) { return u32(plain) == device && g_bound.device == device; }

// The same for our own code between two of the game's calls (the mid-asm hooks), which has no guest base at hand.
[[gnu::always_inline]] inline PlainDevice ShortDevice(u64 plain) { return PlainDevice(plain, detail::GuestVirtualBase()); }

// A hook's short way (banjo_renut_select.h: QuickHook), as RENUT_QUICK_HOOK, while the game's objects may go it.
#define TT_QUICK_HOOK(function, ...)                                                        \
  template <>                                                                               \
  struct QuickHook<function> {                                                              \
    static constexpr bool kHas = true;                                                      \
    [[gnu::always_inline]] static bool Run(PPCContext &ctx, uint8_t *base) {                \
      const u64 plain = ::renut::gpu::native::g_setter_hot.plain;                           \
      if (!::renut::gpu::native::tt::ShortWay(plain, ctx.r3.u32)) [[unlikely]]              \
        return false;                                                                       \
      const ::renut::gpu::native::setters::PlainDevice d(plain, base);                      \
      __VA_ARGS__                                                                           \
    }                                                                                       \
  };

}  // namespace renut::gpu::native::tt
