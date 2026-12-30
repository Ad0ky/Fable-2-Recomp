# Fable 2 NX and the ultimate base

**LAST = 76053388** (renut_nx_ultimate_base main, 2026-12-30, "Ports 1993 and 2100-2218: less work for the busiest thread").
The next sync starts there (docs/syncing-a-port-prompt.md). The day-by-day record of this one is docs/fable2-sync-log.md.

## The sync of 2026-12-30: 07d61ae8 -> 76053388

- Where it started: no ultimate-sync.md yet. The port was made from the base at 3182547d (docs/fable2-rebase-plan.md);
  StevensND's merge fbce86f2 brought the code to 07d61ae8 (2026-11-25) without the docs. Measured commit by commit (the share
  of each commit's added lines already here): 80-99 % up to 680dee40, 0-10 % from 0b55adf1 on.
- Taken: the 148 commits 07d61ae8..76053388 (ports 123-2218, Katamari 1.0.2-1.0.4's settings), every one, with the base's own
  tools/ult_port_sync.py in one step (port 1168's --one-step): 530 files clean, 2218 copied, 58 with conflicts, 1 deleted
  (sdk/src/core/math_gcc.cpp, moved to _to_delete/ on the PC), 11 HAND. tools/ and tools/tests/ follow the base.
- Conflicts: the base's form with Fable's part put back, file by file in the sync log (step 3). The ones that change what
  Fable does: Fable's ring constant registers at every way a draw enters (renut_direct makes draws without a capture);
  Fable's bound-input fetch types replaced by the base's port 461; Fable's GLSL constants 980/981 moved to 1600/1601 and its
  pass pcfgather renamed f2pcfgather (the base took 980-984 and the name); the fetch range copy kept beside port 406's lead;
  export write-back in the base's port 408/2147 form with Fable's heap clip and guards; Fable's luminance readback beside the
  base's; the DKSH cache tag uam110-sw8-f2u5 -> f2u6.
- plume (deko3d): the base's new binding (16 bits a stage, packed textures, settled draws, kept shader words) with Fable's
  five stages (hardware tessellation), the tessellation buffers in masks of their own, a tessellation pipeline bound by calls,
  the patch levels, and the GPU breadcrumbs / marker / block table put back (sync log, "plume re-fit").
- HAND: d3d.h, d3d_native.h, d3d_native_state.cpp, hooks/{device,draw,resource,shader,state}.cpp from the base's diffs; the
  base's new device layout constants (ports 1099, 1106, 2178, 2179) set for Fable 2 from Nuts & Bolts TU3 by the port's
  zones; tools/renut_device_offsets_fable2.py over the 50 new katamari-nx lines. The base's port 2179 DrawTessellatedVertices
  hook is not taken: Fable hooks the same function (sub_8221C9C8) with its own patch count.
- Build fixes and the faults the base's checks found are in the sync log (steps 4/5): the stage's tessellation level
  (record::SetTessLevel: it was written into the recorder object under the command stage, the Switch's default), a detached
  thread in DeadlockProbe.cpp (throws on devkitA64), the occlusion note for replayed draws, card_pages' __save helpers, the
  hand functions' global lock counter, fable2_disable_msaa's hook out of a header, the snapshot's 8-byte tail.
- The console found what the PC could not: the hand-written hot functions (app/src/fable2/hotfunc) called the game's code without its
  context in x27 (game-code idea 267), and the first build stopped at its first guest thread. All of them go through REX_EXTERN /
  CallGuest now (hotfunc/guest_calls.h, tools/tests/hotfunc_guest_calls_test.py). From now on tools/fixed_ctx_check.py runs on every
  linked Switch build before it goes to the console.
- And the emulator found the next one: Fable's check in Deko3DSwapChain::present (an image that was not the one acquired is not
  presented) was told of dkQueueAcquireImage's images only. The base takes the image on the CPU now (renut_present_cpu_acquire), so no
  frame was ever presented, the window ran out of buffers and deko3d aborted (2359-0001). Deko3DAcquireImageOnCpu tells it too
  (tools/tests/swapchain_acquired_slot_test.py). NoteDequeueRefused flushes stderr, or its line is lost with the abort.
- Found in the base (fixed here, worth taking back): the pch template's port 2181 comment names a step's script, so
  tools/codegen_stamp.py took every fresh tree for one "processed before, by other versions of the steps" (port 762's
  warning at every code generation; the pristine header not kept). Reworded in sdk/resources/templates/codegen/pch_h.inja.
  And codegen_batch9's i1790r stopped on a loop where idea 1760 had put its lines between the jump back and 1790's stores: it
  was taken back, i5485 with it, and i5487's REX_STACK_*_R words were left without a definition (the build stopped).
  tools/batch9/y.py walks back over 1760's lines (tools/tests/batch9_1790r_behind_1760_test.py); q5487.py puts those macros into
  the header itself when 1790r has not.

## What was made again

- Code: app/generated from scratch (the old tree, mixed, is in out/generated_mixed_presync_2026-12-30 on the PC), all of
  post_codegen; app/generated/card_reach.h there, no card_holes.txt.
- Shaders: uam rebuilt (the base's patches; DXC kept), the shader package (611 shaders, 0 failed: vs 138, ps 451, hs 11,
  ds 11), the DKSH cache of the generic variants. The console's pipeline list of 2026-11-25 is a version 7 list (renamed
  out/console/pipeline_list_v7_2026-11-25.bin); the old console cache (f2u5) is not merged.

## Keys

One added, in app/fable2_switch_defaults.toml (compiled into the NRO; tools/run_pc.ps1 passes the same on the PC):
`fable2_ssasr_renut_host50_always_compare = "0x2E00,0x3180"`, the base's per-game list of device chunks a game writes with no
setter call (port 594; GTA IV has its own). Fable 2's compiler put SetVertexDeclaration (+0x2E2C) and the tile predication
(+0x31A4) into the callers as plain stores (51 stores of the first word in the image, the setter's own among them, 21 of the second). Evidence, PC, the user's save, 5 minutes:

| | without the list | with it |
|---|---|---|
| renut_direct_verify | 23 of 86,327 draws took a stale vertex declaration | 0 of about 450,000 every 10 s, the whole run |
| the marked compare | off for the rest of the run after 5 s in the world | on; learning (16) found no other such chunk |
| frames whose draws keep the short way | 0 of 300 | 301 of 301 |

What it is worth in milliseconds is for the console to say. No other key was turned on. The base's defaults stand, among them renut_direct
= true (port 1800: no render thread) and the Table Tennis drawing (ports 2083-2094). Fable 2 waits for its render thread in
one place only, the ring's WaitForBacklog (2 ms cap). RENUT_WMV3_DECODER stays ON: Fable 2's movies are not checked yet (the
base: a port without WMV movies of its own writes OFF), for the user to decide.

## Natives

None is bound in Fable 2: app/src/cpu/hot/hand.txt has no native line, so neither the base's Katamari / PGR4 natives in the
headers nor the SDK natives run (RENUT_KATAMARI_SDK_NATIVES and RENUT_HAND_CHAIN_STRAIGHT act only through hand.txt). None was
put in, written again or taken out by this sync. tools/natives_find.py (XDK 2.0.7645) finds these 73 library functions of
Fable 2 with an exact native elsewhere (94 more "check by hand"; out/natives_found.txt / .csv on the PC). Each still to look
at: its two cycle counts (tools/native_bench/cycles.py on recorded calls) need play recordings, which wait for the console
(in Ryujinx the game stands still once the world is loaded).

| Fable 2 | words | kind | what | the native it matches | where |
|---|---|---|---|---|---|
| 82179920 | 43 | XDK: Direct3D / XGraphics | memcpy | Project Gotham Racing 4 826A4EA0 (S826A4EA0) | natives/pgr4/sdk/pgr4_sdk_natives.h |
| 821E6388 | 31 | XDK: C runtime | strstr | Beautiful Katamari 827ECAB8 (S827ECAB8) | app/src/cpu/hot/banjo_hand_natives.h |
| 821FDE30 | 55 | game |  | Blur 82954F28 (82954F28) | natives/blur/blur_hand_natives_batch2.h |
| 821FE308 | 27 | XDK: C runtime | C runtime integer classifier for pow | Project Gotham Racing 3 8247A2A0 (8247A2A0) | natives/pgr3/sdk/pgr3_sdk_math_natives.h |
| 8221C908 | 48 | XDK: Direct3D / XGraphics | the state flush: dirty register words into packets | A Kingdom for Keflings 821ED780 (821ED780) | natives/keflings/banjo_hand_natives.h |
| 82239F68 | 56 | game |  | Blur 82954478 (82954478) | natives/blur/blur_hand_natives_jq012.h |
| 822CD828 | 23 | XDK: C runtime |  | Beautiful Katamari 827E81A0 (S827E81A0) | app/src/cpu/hot/banjo_hand_natives.h |
| 82CA2C60 | 332 | XDK: C runtime | memcpy | Banjo-Kazooie: Nuts & Bolts 82C111C0 (82C111C0) | app/src/cpu/hot/banjo_hand_natives.h |
| 82CA30E8 | 42 | XDK: C runtime | memcpy | Blur 82954218 (82954218) | natives/blur/blur_hand_natives_crt.h |
| 82CA3190 | 40 | XDK: C runtime | memset | Beautiful Katamari 827E7A40 (827E7A40) | app/src/cpu/hot/banjo_hand_natives.h |
| 82CA3920 | 19 | XDK: C runtime |  | Beautiful Katamari 827E7C80 (S827E7C80) | app/src/cpu/hot/banjo_hand_natives.h |
| 82CA3980 | 15 | XDK: C runtime |  | Beautiful Katamari 827E7C40 (S827E7C40) | app/src/cpu/hot/banjo_hand_natives.h |
| 82CA3BC0 | 12 | XDK: C runtime |  | Project Gotham Racing 4 828E1240 (S828E1240) | natives/pgr4/sdk/pgr4_sdk_natives.h |
| 82CA3BF0 | 30 | XDK: C runtime | C runtime wcsstr | Project Gotham Racing 3 8247D398 (8247D398) | natives/pgr3/sdk/pgr3_sdk_crt_natives.h |
| 82CA3DE0 | 53 | XDK: C runtime | C runtime _fpclass | Project Gotham Racing 3 82479D88 (82479D88) | natives/pgr3/sdk/pgr3_sdk_crt_natives.h |
| 82CA5E30 | 15 | XDK: C runtime | C runtime memchr | Project Gotham Racing 3 8247B9F0 (8247B9F0) | natives/pgr3/sdk/pgr3_sdk_crt_natives.h |
| 82CA6320 | 21 | XDK: C runtime | _stricmp | Beautiful Katamari 827ED660 (S827ED660) | app/src/cpu/hot/banjo_hand_natives.h |
| 82CA64D0 | 16 | XDK: C runtime |  | Project Gotham Racing 4 828E2DF0 (S828E2DF0) | natives/pgr4/sdk/pgr4_sdk_natives.h |
| 82CA70C0 | 22 | XDK: C runtime | C runtime strrchr | Project Gotham Racing 3 8247C0F0 (8247C0F0) | natives/pgr3/sdk/pgr3_sdk_crt_natives.h |
| 82CA99C8 | 19 | XDK: C runtime |  | Beautiful Katamari 827E8568 (S827E8568) | app/src/cpu/hot/banjo_hand_natives.h |
| 82CA9A18 | 17 | XDK: C runtime | wcscmp | A Kingdom for Keflings 82447298 (82447298) | natives/keflings/banjo_hand_natives.h |
| 82CAA2E0 | 47 | XDK: C runtime | memmove | Bangai-O HD: Missile Fury 82424250 (82424250) | natives/bangai-o/banjo_hand_natives.h |
| 82CAAA68 | 23 | XDK: C runtime |  | Project Gotham Racing 4 828E3B68 (S828E3B68) | natives/pgr4/sdk/pgr4_sdk_natives.h |
| 82CAAAC8 | 23 | XDK: C runtime |  | Beautiful Katamari 827E8200 (S827E8200) | app/src/cpu/hot/banjo_hand_natives.h |
| 82CAAB28 | 14 | XDK: C runtime | C runtime wcscat | Project Gotham Racing 3 8247DBD8 (8247DBD8) | natives/pgr3/sdk/pgr3_sdk_crt_natives.h |
| 82CAAB80 | 20 | XDK: C runtime | C runtime wcsncmp | Project Gotham Racing 3 8247E650 (8247E650) | natives/pgr3/sdk/pgr3_sdk_crt_natives.h |
| 82CADEB8 | 18 | XDK: C runtime |  | Beautiful Katamari 827F4F00 (S827F4F00) | app/src/cpu/hot/banjo_hand_natives.h |
| 82CB0DC0 | 17 | XDK: C runtime | C runtime round to nearest even by the 2^52 trick | Project Gotham Racing 3 82486E80 (82486E80) | natives/pgr3/sdk/pgr3_sdk_crt_natives.h |
| 82CB1120 | 112 | XDK: C runtime |  | Project Gotham Racing 4 828F2EA8 (S828F2EA8) | natives/pgr4/sdk/pgr4_sdk_natives.h |
| 82CB81C8 | 18 | XDK: C runtime |  | Beautiful Katamari 827FA7A0 (S827FA7A0) | app/src/cpu/hot/banjo_hand_natives.h |
| 82CB8210 | 31 | XDK: C runtime |  | Beautiful Katamari 827EB198 (S827EB198) | app/src/cpu/hot/banjo_hand_natives.h |
| 82CC8AE0 | 27 | XDK: XMemDecompress | XMemDecompress: the LZX body | Sonic Unleashed 831D03C0 (831D03C0) | natives/unleashed/lzx_switch.cpp |
| 82CC8D00 | 201 | XDK: Direct3D / XGraphics |  | Beautiful Katamari 824C9000 (S824C9000) | app/src/cpu/hot/banjo_hand_natives.h |
| 82CC9024 | 307 | XDK: Direct3D / XGraphics |  | Project Gotham Racing 4 826B2634 (S826B2634) | natives/pgr4/sdk/pgr4_sdk_natives.h |
| 82CC94F0 | 228 | XDK: Direct3D / XGraphics |  | Beautiful Katamari 824C97F0 (S824C97F0) | app/src/cpu/hot/banjo_hand_natives.h |
| 82CC9880 | 328 | XDK: Direct3D / XGraphics |  | Beautiful Katamari 824C9B80 (S824C9B80) | app/src/cpu/hot/banjo_hand_natives.h |
| 82CC9DA0 | 48 | XDK: Direct3D / XGraphics | 128-byte chunk copy | Project Gotham Racing 3 823C7E70 (823C7E70) | natives/pgr3/sdk/pgr3_sdk_d3d_natives.h |
| 82CCA920 | 61 | XDK: XMemDecompress | XMemDecompress: the LZX frame walker | Sonic Unleashed 831D6DF0 (831D6DF0) | natives/unleashed/lzx_switch.cpp |
| 82CCD730 | 14 | XDK: Direct3D / XGraphics |  | Project Gotham Racing 4 826BDD78 (S826BDD78) | natives/pgr4/sdk/pgr4_sdk_natives.h |
| 82CD1408 | 15 | XDK: C++ runtime | r = | Project Gotham Racing 3 8242EBB8 (8242EBB8) | natives/pgr3/sdk/pgr3_sdk_audio_g3_natives.h |
| 82CD1490 | 27 | XDK: C++ runtime | release of a facet | Project Gotham Racing 3 8242F0A0 (8242F0A0) | natives/pgr3/sdk/pgr3_sdk_audio_g3_natives.h |
| 82CD1CC0 | 15 | XDK: C++ runtime | *this = a new critical section | Project Gotham Racing 3 8242F900 (8242F900) | natives/pgr3/sdk/pgr3_sdk_audio_g3_natives.h |
| 82CD1D00 | 14 | XDK: C++ runtime | deletes the critical section *this | Project Gotham Racing 3 8242F940 (8242F940) | natives/pgr3/sdk/pgr3_sdk_audio_g3_natives.h |
| 82CD1EF0 | 28 | XDK: C++ runtime | XAudio glue | Project Gotham Racing 3 8242EF50 (8242EF50) | natives/pgr3/sdk/pgr3_sdk_audio_g3_natives.h |
| 82CD1F60 | 32 | XDK: C++ runtime | XAudio glue | Project Gotham Racing 3 8242EFC0 (8242EFC0) | natives/pgr3/sdk/pgr3_sdk_audio_g3_natives.h |
| 82CD29A0 | 19 | XDK: XAudio2 / XMA | xaudio glue | Project Gotham Racing 4 82913B28 (S82913B28) | natives/pgr4/sdk/pgr4_sdk_natives.h |
| 82CD2C98 | 22 | XDK: XAudio / XMA | critical section + sub_8241CA70 + leave | Project Gotham Racing 3 82413FB0 (82413FB0) | natives/pgr3/sdk/pgr3_sdk_audio_g1_natives.h |
| 82CD3EE8 | 13 | XDK: XAudio2 / XMA | xaudio glue | Beautiful Katamari 825305B0 (S825305B0) | app/src/cpu/hot/banjo_hand_natives.h |
| 82CD97E0 | 24 | XDK: XAudio2 / XMA | xaudio glue | Project Gotham Racing 4 82913360 (S82913360) | natives/pgr4/sdk/pgr4_sdk_natives.h |
| 82CD9910 | 18 | XDK: XAudio2 / XMA | xaudio glue | Beautiful Katamari 8252E728 (S8252E728) | app/src/cpu/hot/banjo_hand_natives.h |
| 82CDAD08 | 33 | XDK: XAudio / XMA | DrainList | Project Gotham Racing 3 8241DFE8 (8241DFE8) | natives/pgr3/sdk/pgr3_sdk_audio_g2_natives.h |
| 82CDBAF8 | 33 | XDK: XAudio2 / XMA | xaudio glue | Beautiful Katamari 82530D58 (S82530D58) | app/src/cpu/hot/banjo_hand_natives.h |
| 82CDBE08 | 30 | XDK: XAudio2 / XMA | xaudio glue | Beautiful Katamari 82531070 (S82531070) | app/src/cpu/hot/banjo_hand_natives.h |
| 82CDD088 | 28 | XDK: XAudio2 / XMA | xaudio glue | Project Gotham Racing 4 8291F850 (S8291F850) | natives/pgr4/sdk/pgr4_sdk_natives.h |
| 82CDD320 | 26 | XDK: XAudio / XMA | Refresh2 | Project Gotham Racing 3 8241DCB8 (8241DCB8) | natives/pgr3/sdk/pgr3_sdk_audio_g2_natives.h |
| 82CE0890 | 36 | XDK: XAudio2 / XMA | xaudio glue | Project Gotham Racing 4 82918DD8 (S82918DD8) | natives/pgr4/sdk/pgr4_sdk_natives.h |
| 82CE0C20 | 17 | XDK: XAudio2 / XMA | xaudio glue | Project Gotham Racing 4 82919208 (S82919208) | natives/pgr4/sdk/pgr4_sdk_natives.h |
| 82CE3320 | 25 | XDK: XAudio2 / XMA | xaudio glue | Project Gotham Racing 4 82919160 (S82919160) | natives/pgr4/sdk/pgr4_sdk_natives.h |
| 82CE44E0 | 23 | XDK: XAudio / XMA | r = sub_8242EAB8 | Project Gotham Racing 3 8242C668 (8242C668) | natives/pgr3/sdk/pgr3_sdk_audio_g3_natives.h |
| 82CE4728 | 21 | XDK: XAudio / XMA | r = sub_8242DF98 | Project Gotham Racing 3 8242C8B8 (8242C8B8) | natives/pgr3/sdk/pgr3_sdk_audio_g3_natives.h |
| 82CE4D00 | 25 | XDK: XAudio / XMA | deleting thunk of the interface at +4 | Project Gotham Racing 3 8242CF18 (8242CF18) | natives/pgr3/sdk/pgr3_sdk_audio_g3_natives.h |
| 82CE50D0 | 20 | XDK: XAudio / XMA | sub_8242DBE0 | Project Gotham Racing 3 8242D2E8 (8242D2E8) | natives/pgr3/sdk/pgr3_sdk_audio_g3_natives.h |
| 82CE5548 | 50 | XDK: XAudio2 / XMA | xaudio glue | Project Gotham Racing 4 82931680 (S82931680) | natives/pgr4/sdk/pgr4_sdk_natives.h |
| 82CE5D98 | 14 | XDK: XAudio2 / XMA | xaudio glue | Beautiful Katamari 825348C8 (S825348C8) | app/src/cpu/hot/banjo_hand_natives.h |
| 82CE5DD0 | 13 | XDK: XAudio2 / XMA | xaudio glue | Beautiful Katamari 82534900 (S82534900) | app/src/cpu/hot/banjo_hand_natives.h |
| 82CE6898 | 14 | XDK: XAudio / XMA | destructor body | Project Gotham Racing 3 8241E070 (8241E070) | natives/pgr3/sdk/pgr3_sdk_audio_g2_natives.h |
| 82D15BB0 | 73 | XDK: Direct3D / XGraphics | descriptor byte swap | Project Gotham Racing 3 823E9A68 (823E9A68) | natives/pgr3/sdk/pgr3_sdk_d3d_natives.h |
| 82D559A8 | 33 | game |  | Beautiful Katamari 82759C98 (82759C98) | app/src/cpu/hot/banjo_hand_natives.h |
| 82FFFB68 | 15 | XDK: C runtime | "C" locale name check | Project Gotham Racing 3 8247DC30 (8247DC30) | natives/pgr3/sdk/pgr3_sdk_crt_natives.h |
| 83002270 | 31 | XDK: C runtime | C runtime strlen | Project Gotham Racing 3 824820B0 (824820B0) | natives/pgr3/sdk/pgr3_sdk_crt_natives.h |
| 83002680 | 36 | XDK: C runtime | memcmp | Project Gotham Racing 4 828E2C00 (S828E2C00) | natives/pgr4/sdk/pgr4_sdk_natives.h |
| 830031A0 | 15 | XDK: C runtime | strcmp | Project Gotham Racing 4 828E2BC0 (S828E2BC0) | natives/pgr4/sdk/pgr4_sdk_natives.h |
| 8300A370 | 24 | XDK: XAudio / XMA | GetValues | Project Gotham Racing 3 82430AB0 (82430AB0) | natives/pgr3/sdk/pgr3_sdk_audio_g3_natives.h |

## Left for the console

- That it starts and plays at all: the user's one console run so far was of the 21:25 build, which stopped at launch (above).
- An A/B of the synced build against the one before it (2648c9ce, kept on the PC as presync-2648c9ce-*), on Fable's own scenes.
- renut_direct true and false in the heaviest scene, and the input lag of both; write
  renut_direct = false into fable2.toml only if false is faster there.
- The marked compare on the console: the log must not say "changed with no mark" in any scene (a chunk it names joins
  fable2_ssasr_renut_host50_always_compare), and an A/B of that list against "" for what it is worth.
- The Table Tennis checks (ports 2083-2094) in play on the console: what could run on the PC and in Ryujinx's still scene ran clean
  (sync log), but range objects and drop stamps were used by no draw there and are not checked at all yet: tt_texture_page_hashes_verify, tt_fetch_words_kept_verify, tt_range_objects_verify, tt_drop_stamps_verify,
  tt_begin_held_verify = true in one run, banjo_renut_store_cards_verify = true in another (with it the range objects are not used);
  no DIFFERENCE / "differs" / "changed under clean cards" line.
- The start without a render thread: guest threads that spin while the game loads (app/spin_waits.txt).
- A pipeline list recorded by the new build, then the shaders and the DKSH cache made again with it.
- The new menu's buttons (port 1993 and after), once.
- The hardware tessellation (fable2_renut_tess_hw) again: its level now reaches the stage's list.
- The natives above, one by one, with play recordings.
- RENUT_WMV3_DECODER: whether Fable 2 has WMV movies.
