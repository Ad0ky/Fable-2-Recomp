// tabletennis-nx (2026-12-29, tt_constants_marked_if_changed): what the effect pass (n_8244A540.h) and the renderer (backend/queued.cpp) agree on.
// The device's two "to be sent" words say which groups of four float constants a draw has to look at. Here half of the groups that a pass
// marks hold their bytes already (recorded calls: 116 of 232): each was copied into the draw's record, compared and copied once more.
#pragma once

#include <cstdint>

namespace tt::native {

// Only the groups that change are marked. The renderer sets it as it starts (its key); false, as in the bench: marked as the original does.
#if defined(TT_BENCH_MARKS_CHANGED)
inline bool g_marks_changed_only = true;
#else
inline bool g_marks_changed_only = false;
#endif
// The device's word that is not 0 while it records a command buffer (d3d.h kDeviceOffsetCommandBuffer): that needs every group set, changed or not.
constexpr uint32_t kDeviceRecordsAt = 13492u;

}  // namespace tt::native
