# The packed NRO (port 2257)

The Switch build's `renut.nro` is a small loader (64 KB) with the real program packed inside: about 0.4 of the size. Beautiful Katamari's 48.0 MB
become 18.5 MB. `renut_unpacked.nro` beside it is the plain NRO, as every build before port 2257 made it. Both run the same program.

The idea, and the way through a homebrew loader, are [mf2_nx](https://github.com/recomp-nx/mf2_nx) 0.3.0's (MasaGratoR, GPL-3.0). The loader here is
the base's own (`sdk/switch_pack`), with zstd in place of LZ4 (Katamari: LZ4 27.9 MB, ZXC 27.0, zstd 18.3).

## What happens at the start

1. hbloader reads the NRO, now a third as long, and starts the loader.
2. The loader unpacks the program to a 2 MB boundary of the heap, checks it (zstd's checksum, the NRO's header), clears its bss, and maps it at a random
   address on a 2 MB boundary: the kernel can use 2 MB blocks for code and data. Before, the program copied itself for that
   (`banjo_code_blocks`), and its first copy stayed in memory. A packed program does not, so `banjo_code_blocks` and `ssasr_code_blocks_data` mean
   nothing to it.
3. The pack's own pages go back to the heap: the arena of small C++ blocks (`blur_small_alloc_mb`) lies there. At most 2 MB are lost.
4. The program starts with the environment hbloader made, its heap beginning behind it. Faults are handed on to its handler. When it goes back to
   hbloader (a title that loads itself again, port 205), the loader takes it out and puts everything back as hbloader left it.

The log says it on the `[code blocks]` line: "the NRO was packed: ... unpacked ... in ... ms, on ... blocks of 2 MB".

## Building

`REXGLUE_NRO_PACK` (ON) and `REXGLUE_NRO_PACK_LEVEL` (19: about 15 s a link; 3 for everyday builds: a second, a fifth larger). It needs a zstd for Python:
3.14 has one, else `pip install zstandard`, or the `zstd` program on the PATH. Without one the build warns, and `renut.nro` is the plain NRO.

A port with an own `app/CMakeLists.txt` passes the zstd folder to `rexglue_switch_add_nro` (`ZSTD_DIR`, as the base's does); without it the NRO stays plain.
A port's own romfs, icon and title are kept: they stand behind the pack as they stood behind the program.

By hand, on any NRO of a program that has port 2257:

```
python sdk/switch_pack/pack_nro.py PLAIN.nro PACKED.nro --loader app/out/switch/rex_pack_loader/loader.bin
python sdk/switch_pack/pack_nro.py --unpack PACKED.nro PLAIN.nro        (byte for byte)
python sdk/switch_pack/pack_nro.py --info ANY.nro
```

## Which one to use

- **On a Switch:** the packed one. It has run in Ryujinx (a small program there also through a stand-in for hbloader, and back), but not yet on a console (31 December 2026). If it does
  not start there, `renut_unpacked.nro` under the same name does, and the number on the screen says why (below).
- **In an emulator:** the packed one needs an emulator that takes svcMapProcessCodeMemory for the process itself. Ryujinx refuses that without a patch. Use
  `renut_unpacked.nro` there.
- **Tools that read the program** (`profile_lines.py`, `map_old_profile.py`) take either.

## When it stops

The loader has no log. It ends with 2347-01nn:

| Number | Why |
|---|---|
| 2347-0101 | The NRO is not what pack_nro.py wrote (cut off, or changed) |
| 2347-0102 | The homebrew loader names no heap or no process handle, or the emulator gave no heap |
| 2347-0103 | Too little memory for the program: started as an applet (from the Album) |
| 2347-0104 | The memory it wants is lent to something else (a program before it left it so) |
| 2347-0105 | The pack is damaged: copy the NRO to the card again |
| 2347-0106 | What came out is no program for this loader |
| 2347-0107 | No free address, or the kernel refuses each (an emulator: see above) |
| 2347-0108 | The kernel refuses the program's permissions |

`tools/tests/switch_pack_test.py` packs and unpacks NROs made for it, and runs the loader on the PC against a kernel made for it: twenty cases, each
number above, and the way back with nothing left mapped.
