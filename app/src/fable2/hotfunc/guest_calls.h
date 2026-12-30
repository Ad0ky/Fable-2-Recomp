// guest_calls.h - Fable 2 NX (2026-12-30, the sync to 76053388): calls from the hand-written hot functions into the game's code.
//
// On the Switch the base's generated code finds the PPCContext in x27 and does not take it as an argument any more (game-code idea 267,
// rex/ppc/fixed_ctx.h). The hot functions are host code: the compiler uses x27 in them for whatever it likes. A plain call of a game
// function then hands it a wrong context: the first console run of the sync stopped at its first guest thread, in Dispose_82B39A30 called
// by Release_RefCounted_821C67D8. So in these files
//   - every game function is declared with REX_EXTERN(name), never with extern "C" (its call goes through RexGuestCall, which sets x27 and
//     puts the old one back), and
//   - a call by guest address goes through rex::ppc::CallGuest: the generated header's REX_CALL_INDIRECT_FUNC, whose own call is plain, is
//     defined again here.
// tools/tests/hotfunc_guest_calls_test.py holds both; tools/fixed_ctx_check.py looks through the linked program. On the PC: plain calls.
//
// Include it right behind renut_pch.h.
#pragma once

#include <rex/ppc/func.h>

#undef REX_CALL_INDIRECT_FUNC
#define REX_CALL_INDIRECT_FUNC(x)                                                       \
  do {                                                                                  \
    const uint32_t rex_indirect_target_ = (uint32_t)(x);                                \
    PPCFunc* rex_indirect_func_ = nullptr;                                              \
    if ((uint32_t)(rex_indirect_target_ - REX_CODE_BASE) < REX_DISPATCH_CHECK_SIZE)     \
      rex_indirect_func_ = REX_LOOKUP_FUNC(base, rex_indirect_target_);                 \
    if (!rex_indirect_func_) [[unlikely]] {                                             \
      ctx.last_indirect_target = rex_indirect_target_;                                  \
      rex_indirect_func_ = rex::runtime::ResolveIndirectFunction(rex_indirect_target_); \
    }                                                                                   \
    rex::ppc::CallGuest(rex_indirect_func_, ctx, base);                                 \
  } while (0)
