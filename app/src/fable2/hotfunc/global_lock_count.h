// global_lock_count.h - Fable 2 NX (sync 76053388): the count beside the SDK's global critical region that the hand-written hot
// functions keep around the guest's "interrupts off" regions (mtmsrd), as the generated code did.
//
// The base's port 471 gave the generated code a thread's own depth instead and defines ppc_global_lock_count_ only with
// -DREX_MSR_GLOBAL_LOCK (renut_pch.h); with skip_msr on (app/renut_config.toml) the generated code has no such regions at all. These
// functions still take the process-wide mutex (hotfunc_gcr_mutex) and read this count back for mfmsr, as before the sync: the same
// count here, one for the whole program (an inline function's static).
#pragma once

#include <atomic>
#include <cstdint>

#if !defined(REX_MSR_GLOBAL_LOCK)
inline std::atomic<int32_t>& ppc_global_lock_count_() {
  static std::atomic<int32_t> count{0};
  return count;
}
#endif
