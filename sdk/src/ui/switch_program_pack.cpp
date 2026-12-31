// Port 2257: the block the packed NRO's loader fills in (sdk/switch_pack/loader.c) before this program's first instruction. A program started
// without it (the unpacked NRO) keeps it as it is here: nothing mapped, nothing spare.
#ifdef __SWITCH__
#include <rex/switch_program_pack.h>

// volatile: nothing in the program writes it, and what is read must not be what the compiler saw here. pack_nro.py looks for the 16 bytes of
// the magic in the program's data and wants them there once: they stand nowhere else.
extern "C" {
alignas(16) __attribute__((used)) volatile RexProgramPack g_rex_program_pack = {REX_PROGRAM_PACK_MAGIC, REX_PROGRAM_PACK_VERSION};
}

RexProgramPack RexProgramPackInfo() {
  const volatile RexProgramPack& b = g_rex_program_pack;
  RexProgramPack p = {};
  p.version = b.version;
  p.mapped = b.mapped;
  p.source = b.source;
  p.bytes = b.bytes;
  p.packed_bytes = b.packed_bytes;
  p.ticks = b.ticks;
  p.spare = b.spare;
  p.spare_bytes = b.spare_bytes;
  p.heap_taken = b.heap_taken;
  return p;
}
#endif  // __SWITCH__
