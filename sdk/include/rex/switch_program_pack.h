#pragma once
// Port 2257: what the packed NRO's loader (sdk/switch_pack) and the program tell each other. C as well as C++.
//
// The NRO on the card is a small loader with the real program packed inside (sdk/switch_pack/pack_nro.py). The loader unpacks it onto
// 2 MB blocks and starts it as hbloader would have. This block lies in the program's data; pack_nro.py finds it by its first 16 bytes and
// writes down where, and the loader fills in the rest before the program's first instruction. All zero behind the version: the program
// was not packed.
#include <stdint.h>

#define REX_PROGRAM_PACK_MAGIC "RexProgramPack\x01"  // 16 bytes with the zero behind it
#define REX_PROGRAM_PACK_VERSION 1u

typedef struct RexProgramPack {
  char magic[16];
  uint32_t version;       // the program's: a loader that does not know it does not start it
  uint32_t reserved;
  uint64_t mapped;        // where the program runs: on a 2 MB boundary (0: it was not packed)
  uint64_t source;        // its memory in the heap, on such a boundary too
  uint64_t bytes;         // of both: the whole program with its bss
  uint64_t packed_bytes;  // what it was unpacked from
  uint64_t ticks;         // the time that took, in the system counter's ticks
  uint64_t spare;         // heap in front of 'source' that nobody uses: the packed program's own pages and what follows (0: none)
  uint64_t spare_bytes;
  uint64_t heap_taken;    // without a loader's heap (an emulator): the first bytes of svcSetHeapSize's heap, which are the program's
} RexProgramPack;

#ifdef __cplusplus
static_assert(sizeof(RexProgramPack) == 88, "sdk/switch_pack/loader.c writes this layout");

// The program's side (sdk/src/ui/switch_program_pack.cpp): a copy of the block. Good before the first constructor.
RexProgramPack RexProgramPackInfo();
#endif
