// Port 2321 (S4ep2-XBLA-nx's pairs of port 297's family and LP2-nx's, ramonDias07, 2026-12-30): the mode of
// shaders/host/s4ep2_view_bits_ps.hlsl that carries an EDRAM view's pixels to a view of another layout where one side is a 32_FLOAT
// target. The layouts as SyncColorView32bppLocked numbers them: 0 8_8_8_8, 2 2_10_10_10, 3 2_10_10_10_FLOAT, 4 32_FLOAT. 0: none.
#pragma once

namespace renut::gpu {

constexpr int ViewBitsMode(int drawn, int read) {
  if (drawn == 4)
    return read == 0 ? 3 : read == 2 ? 7 : 0;
  if (read == 4)
    return drawn == 3 ? 4 : drawn == 0 ? 5 : drawn == 2 ? 6 : 0;
  return 0;
}

}  // namespace renut::gpu
