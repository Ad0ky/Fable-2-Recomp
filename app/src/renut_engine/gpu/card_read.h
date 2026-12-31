/**
 * @file    gpu/card_read.h
 * @brief   Port 2480 (mirrorsedge-nx, etonedemid, 2026-11-30): a read of an SD card file that fails is tried again.
 *
 * On its console one start of 218 ended at a read from the card that failed while another thread's failed too; the same bytes
 * read well at the next start. What failed there was a renderer's own library; here it would be the compiled shaders, which a
 * failed read made LoadCache start over (banjo_renut_deko3d.cpp). For reads inside a file's length only: a short one is a
 * failure, not the file's end. Tested by tools/tests/dksh_card_read_test.py.
 */
#pragma once

#include <cstddef>
#include <cstdio>

namespace renut::gpu {

// 'size' bytes at 'at' into 'out', 'tries' times at most, 'wait'(1), 'wait'(2) ... between them. False: none of them read it all.
template <class Wait>
bool ReadAtAgain(std::FILE *f, long at, void *out, size_t size, int tries, Wait &&wait) {
  if (!f || at < 0)
    return false;
  for (int attempt = 1;; ++attempt) {
    if (std::fseek(f, at, SEEK_SET) == 0 && (!size || std::fread(out, 1, size, f) == size))
      return true;
    std::clearerr(f);
    if (attempt >= tries)
      return false;
    wait(attempt);
  }
}

}  // namespace renut::gpu
