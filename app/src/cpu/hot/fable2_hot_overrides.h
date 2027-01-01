// fable2-nx (2027-01-01): Fable II's hand-written natives that stand in front of a machine copy (banjo::hot::TryCustomOverride,
// banjo_hot_guest.h). Included by every file of copies before its list; each answers true when it did the call.
#pragma once

namespace fable2::textures {  // src/fable2/hotfunc/textures/TextureDecoder.cpp
bool DecodeColour(PPCContext& ctx, uint8_t* base, PPCFunc* original);
bool DecodeAlpha(PPCContext& ctx, uint8_t* base, PPCFunc* original);
}  // namespace fable2::textures

#define FABLE2_HOT_OVERRIDE(ID, NATIVE)                                                                              \
  extern "C" REX_FUNC(ID);                                                                                           \
  namespace banjo::hot {                                                                                             \
  namespace n_##ID {                                                                                                 \
  BANJO_HOT_NATIVE_SPEC inline void Native(PPCContext& c, uint8_t* base);                                            \
  }                                                                                                                  \
  template <>                                                                                                        \
  [[gnu::always_inline]] inline bool TryCustomOverride<&n_##ID::Native>(PPCContext & c, uint8_t * base) {            \
    return NATIVE(c, base, &::ID);                                                                                   \
  }                                                                                                                  \
  }

FABLE2_HOT_OVERRIDE(ProcessAndProcessAndProcess2066_82B8C1C8, ::fable2::textures::DecodeColour)
FABLE2_HOT_OVERRIDE(ProcessAndProcessAndProcess2128_82B8D010, ::fable2::textures::DecodeAlpha)
#undef FABLE2_HOT_OVERRIDE
