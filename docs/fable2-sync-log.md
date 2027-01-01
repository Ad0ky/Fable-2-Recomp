# Fable 2 NX: sync with the ultimate base, progress log

Started 2026-12-30 (docs/syncing-a-port-prompt.md at the base's 76053388).

## Step 1: where the port is

- No docs/ultimate-sync.md yet. The port was made from the base at 3182547d (ports 1-122, docs/fable2-rebase-plan.md);
  StevensND's merge fbce86f2 (2026-11-25, his 62735428) ran tools/ult_port_sync.py again but did not update the docs.
- Measured from the code (each base commit: its added lines found in the port): 80-99 % up to 680dee40 (ports 282-283),
  0-10 % from 0b55adf1 (ports 284-333) on. Docs-only commits 0 %. So the code is at 07d61ae8 (2026-11-25), the docs at 3182547d.
- LAST (docs, prompts) = 3182547d; LAST (code) = 07d61ae8. NEWEST = 76053388 (2026-12-30, ports 1993 and 2100-2218).
- Left out of 3182547d..07d61ae8 by the earlier sync (net change against the port): Katamari's WMV/FFmpeg movie (port 264-268,
  katamari-nx 1.0.2: katamari_wmv_ffmpeg.cpp, sdk/thirdparty/FFmpeg config), the per-XDK hook files (HAND), and a few lines
  in CMakeLists.txt, queued.cpp, device.cpp, virtual_file_system.cpp, run_pc.ps1, plume_deko3d.cpp, switch_hot_bulk.py,
  hooks/draw.cpp, host_path_entry.cpp, banjo_renut_deko3d.cpp, surfaces.cpp, draw.h, d3d.h: checked by hand in step 3.

## Step 2: the commits (oldest first; presence = share of the commit's added code lines already in the port)

- 8de5d51a 2026-11-13 Ports 123-128 and an index for docs/ [75.6%]
- 93892326 2026-11-13 Port 129: the deferred depth decompress keeps the command list's state (sasrt-nx's finding) [80.0%]
- db07304a 2026-11-13 Ports 130-137: SASRT's resolve batch, CG-13 on in the Switch build with its census, Blur's XMA and CPU cycles 1-2 [90.0%]
- 37cf2fc9 2026-11-14 Ports 138-141: blur-nx's cycle 3 and near-exact wave 2 [92.6%]
- 3e6ae026 2026-11-14 docs: M-38 also hangs blur-nx's boot (cause unknown) [0.0%]
- c84f7c33 2026-11-16 Port 142: kernel_timestamp_timer_on_import removed [70.0%]
- bf6ccc1e 2026-11-16 Ports 143-147: tw2de_nx's speed-ups (on), fixes and accuracy options (off) [98.1%]
- edddb73c 2026-11-17 Ports 148-154: blur-nx's universal packages of 2026-11-17 [98.9%]
- 53bc36a3 2026-11-17 Ports 155-156: blur-nx's menu backdrop fixes and the frame count at Swap [82.6%]
- 956824b9 2026-11-18 Port 157: blur-nx's map-load crash fix (refused GPU submissions sent again in halves) [96.8%]
- 2f5cd495 2026-11-18 Ports 158-178: fnxf_xiii's and rehatched-nx's universal fixes and speed-ups, Blur's host batch and game menu [96.2%]
- 66bb4eb6 2026-11-18 Ports 179-181: fnxf_xiii's EDRAM carry (off), the game menu's background opacity, the texture park off [90.3%]
- 69873d14 2026-11-18 Port 182 and port 181's reason corrected: the game menu's combo once a press across pads; the texture park off for no gain [60.7%]
- 1a5764f1 2026-11-18 Ports 183-185 from blur-nx's release round: no logs with logging off, the self-check's near-exact reference, two tools [88.8%]
- 5622bd24 2026-11-19 Ports 186-188 from sasrt-nx's sync with the base: generated files by project name, the extra builders' namespace, A/B 256-511 for ports [91.9%]
- 332e77ec 2026-11-19 Port 189 from sasrt-nx: the game menu leaves out a settings row whose key the build does not define [57.1%]
- efe4cfb9 2026-11-19 docs: a fill-in prompt for rebasing an existing port on the base [0.0%]
- 48d0ba6b 2026-11-20 Ports 190-235 from sa2-nx, S4ep1-nx (with TFU-nx's work), deadpool-nx, sims3-nx, culdcept-nx and banjo-nx [89.9%]
- 7c24c4b5 2026-11-20 docs: render-thread-turn-offs.md, the render thread's keys a port can turn off (blur-nx's) [0.0%]
- bb677227 2026-11-20 Ports 236-241: banjo-nx's render-thread round against renut-nx 1.0.2 [82.2%]
- 478e99ed 2026-11-21 Ports 242-249: banjo-nx's lean render-thread batch [85.9%]
- 3f93050d 2026-11-21 Port 250: banjo_deko3d_copy_run_barriers off by default (Blur's bisect) [31.6%]
- 83b7e242 2026-11-22 Ports 251-254: banjo-nx's command stage on core 3, compiles on core 2 [94.8%]
- 0fa64b28 2026-11-22 docs: how to check the inexact forms on a game [0.0%]
- fb61be6c 2026-11-22 Port 255: dynamic resolution with a switch for each mode [98.5%]
- 1a886e40 2026-11-22 Ports 256-260: sasrt-nx's handoff base_1122 [99.8%]
- cc96a7c7 2026-11-22 Port 261: the alias's earlier destination leaves depth words alone [63.6%]
- abf40265 2026-11-23 Port 262: the handheld GPU boost changes nothing when the clocks read 0 [70.0%]
- 55a432d3 2026-11-23 Port 263: sasrt_gpu_seed_cpu_direct off by default [71.4%]
- ca4c804f 2026-11-23 docs: media-compression.md, sasrt-nx's media guide (H.265 movies, Opus audio, LZ4 / ZXC) [0.0%]
- 2a8919ac 2026-11-24 Ports 264-268 and katamari-nx 1.0.2 [43.2%]
- cc036452 2026-11-24 Port 269: the app's dialogs are released in OnShutdown, while the SDK's drawer still exists [78.6%]
- e092d8b1 2026-11-24 Ports 270-273: sasrt-nx 1.0.1's memory fixes [96.2%]
- 41ab21fc 2026-11-24 Ports 274-277: banjo-nx's 2026-11-24 graphics handoff [98.1%]
- 65c8ebc7 2026-11-24 Ports 278-279: 22,050 Hz XMA from 24 kHz Opus; the hand-over's two destinations [66.7%]
- 1cde4171 2026-11-24 Port 280: port 275's tile-twin compare from d3d.h's layout, not Katamari's numbers [64.7%]
- 20db7080 2026-11-24 docs: port 279's row corrected: banjo-nx's hand-over losses are another cause [0.0%]
- f31461c2 2026-11-24 Port 281: a resolve left in the UI target's image is settled before the UI scale pass writes it [94.2%]
- 680dee40 2026-11-24 Ports 282-283: blur-nx's boot-crash work (GPU pin / mapping retries and abort reports, audout's refused buffers) [98.2%]
- 07d61ae8 2026-11-25 docs: the game menu's Cousine font is SIL OFL 1.1, not Apache 2.0 [0.0%]
- 0b55adf1 2026-11-26 Ports 284-333: ilomilo-nx's, asura-nx's, deadpool-nx's, S4ep2-XBLA-nx's and blur-nx's fixes, hardened [9.9%]
- 4fa61c67 2026-11-27 Ports 334-369: dmc_devil-nx's and pokersmash-nx's fixes and optimisations, hardened [2.5%]
- d5a2ecc0 2026-11-27 Port 370: tools/state_block_scan.py, whether a game uses Direct3D state blocks [0.0%]
- 15ec1002 2026-11-27 Port 371: per-XDK signature tables of Renut's hooks (XDK 2.0.5632 and 2.0.6534) [0.4%]
- 866b3dc8 2026-11-27 Ports 372-386: ssasr-nx's sync up to 75ccac3d, hardened and audited; the porting prompt's censuses and media step [3.6%]
- be2267f9 2026-11-28 Port 387: the data on 2 MB blocks on by default; the rebasing prompt's censuses and media step [0.0%]
- a152255e 2026-11-28 Port 388: ssasr-nx's N18 (941eac99), named state tags narrowed by a per-port map [0.7%]
- f75594af 2026-11-28 Port 389: the porting and rebasing prompts take ssasr-nx's console results [0.0%]
- 45ea052c 2026-11-28 Port 390: asura_renut_generic_keeps_clamps off by default [0.0%]
- a4f01f8a 2026-11-28 Port 391: the delta chain's float constant layout guard [0.7%]
- b724b9f6 2026-11-28 Ports 392-393: the prompts' first census run takes the other censuses [0.0%]
- 643a73d7 2026-11-30 Ports 394-399: Sonic & SEGA All-Stars Racing 1.0.0, Gears-NX, Fable 2 NX, tekken6-nx, sleeping-dogs-nx 1.0.3 [28.4%]
- dadaf9c2 2026-11-30 Ports 400-412: threading from Sleeping Dogs and Tekken 6, their census, Fable 2's exact fixes, itc-nx [4.7%]
- 24b21a3b 2026-11-30 Ports 413-459: Theft4-NX's round, the shader round, cheaper exact forms, a memo-key audit and a hot-path sweep [4.4%]
- 3c2c86b3 2026-11-30 Port 460: the porting and rebasing prompts check what ports 413-459 added [0.0%]
- 0699a24e 2026-12-01 Ports 461-462: ssasr-nx's shader-cost batches 1 and 2, merged with port 419 [4.5%]
- 317864d6 2026-12-01 Ports 463-465: rr6-nx's three older generic fixes [1.7%]
- 3909acc2 2026-12-01 Port 466: the colour hand-over and the drawn resolves hardened, keys staying on [6.9%]
- 9162ad78 2026-12-01 Ports 467-469: upstream ReXGlue SDK v0.12's instruction fixes, stub warnings, tail calls [5.2%]
- bb50eb3d 2026-12-01 Port 470: tools/swap_sink_census.py, an analysis-only census of whole-function swap sinking [0.0%]
- e19a0848 2026-12-01 Ports 471-477: the SwitchPorts survey's items 2-8, on by default [6.3%]
- 9dde1bde 2026-12-01 Ports 478-480: ssasr-nx's exact optimisations (its hand-over of 2026-12-01) [7.7%]
- 1cd748a4 2026-12-02 Ports 481-483: sleeping-dogs-nx v1.0.4 / v1.0.5's fixes for every port [3.2%]
- e191ff64 2026-12-02 Ports 484-504: pgr3-nx's hand-off for the base, hardened [1.6%]
- babe1c77 2026-12-02 Ports 505-508: dmc_devil-nx v1.0.1's fixes for every port [10.6%]
- ac786c30 2026-12-02 Ports 509-510: ssasr-nx's shader variant predictor and compressed DKSH cache [1.3%]
- e2bded0c 2026-12-02 Ports 511-512: vivapinata-nx's findings after its sync to port 510 [4.0%]
- d7df3344 2026-12-03 Ports 513-518: sasrt-nx's 2026-12-03 hand-off, hardened [5.6%]
- 5c8a4130 2026-12-03 Ports 519-526: sasrt-nx's patches 5 and 6, lp3-nx v0.1's fixes and guest fibers, hardened [1.7%]
- 5983e29c 2026-12-03 Ports 527-530: mw3-nx v1.0.1's general fixes, hardened [1.1%]
- d8f94fc4 2026-12-03 Ports 531-532: threads on their creator's hardware thread (off); the preshader off by default [1.0%]
- adff9949 2026-12-03 Ports 533-544: wwe2k14-nx's fixes and options, sasrt-nx patch 7, pgr3-nx's hand-off [4.7%]
- f78a0420 2026-12-03 Port 545: ssasr_gpu_fetch_scale_spec and ssasr_gpu_texel_step_size off by default [0.0%]
- 7507c207 2026-12-04 Ports 546-549 from fnxf_xiii-2; shader_equiv.py fixes; port 545's note corrected [2.5%]
- 805a1c90 2026-12-04 Port 550: fnxf_xiii-2's EDRAM stencil taken from the colour over it [8.1%]
- 71a9c0b9 2026-12-04 Ports 551-552: vivapinata-nx's uam 32 vertex inputs and input_single_player [0.5%]
- 4ebbe019 2026-12-04 Port 553: achievements/names.toml beside the unlock file (issue 2) [0.5%]
- 4c76f1c0 2026-12-05 Ports 554-561: watchdogs-nx's and me2a-nx's fixes and speed-ups, hardened [6.5%]
- 11060c0a 2026-12-06 Ports 562-568: fnv-nx's fixes, hardened [4.8%]
- ef354a4c 2026-12-06 Port 569: integer-format textures read their stored integers exactly [1.2%]
- d57a41a7 2026-12-07 Ports 570-578: pgr4-nx's render-thread round and general fixes, hardened [6.3%]
- 66feb2b9 2026-12-07 Ports 579-589: upstream ReXGlue SDK v0.13.0's fixes and ds2-nx's, hardened [2.0%]
- 5b725ac4 2026-12-07 Port 590: upstream ReXGlue's transcendental rounding as a translator switch, off [0.0%]
- 91ddd391 2026-12-08 Ports 591-600: Theft4-NX's and BigTheftNX-4's fixes and optimisations; ssasr_oob_triangles off [2.9%]
- abdebe5b 2026-12-08 Ports 601-610: kanelynch-nx's fixes and optimisations; exact PulseEvent stays per game [5.1%]
- 5b77cd4d 2026-12-08 Port 611: census of the per-draw features that act on few games [0.3%]
- 8c5e6146 2026-12-09 Ports 612-623: f3-nx's fixes and optimisations [5.6%]
- 2bedbc56 2026-12-09 Ports 624-637: nier-nx's fixes and tools [9.3%]
- 95bd48ab 2026-12-09 Port 638: the audit of ports 366-637 [1.6%]
- 4aecf2e2 2026-12-09 Ports 639-656: pgr4-nx's second render-thread round [6.6%]
- 46a0609e 2026-12-09 Port 657: prompts remind the user of PGO + LTO before a release [0.0%]
- 4e6a2970 2026-12-09 Ports 658-662: pgr4-nx's third render-thread round [2.6%]
- b05c38ad 2026-12-11 Ports 663-708: game-code batch 1, blacklight, Street12-NX, pgr4-nx's fourth round [2.8%]
- 275b28b1 2026-12-11 Port 709: batch 1's console fix: closure growth off, card mark inline [0.0%]
- b827ce13 2026-12-11 Ports 710-715: pgr4-nx's hand-off 5 (main thread and core 3); dev windows off by default [4.9%]
- ddb417ee 2026-12-11 Port 716: batch 1's per-game data in the porting and rebasing prompts [0.0%]
- e8569cd4 2026-12-11 Ports 717-722: FNV-NX v1.1's universal fixes, audited and hardened [3.8%]
- cf89afa5 2026-12-11 Port 723: docs/xdk-versions.md, the XDK build of 35 ported games [0.0%]
- 33610f26 2026-12-11 Ports 724-727: upstream ReXGlue v0.14.0's kernel fixes, audited and hardened [9.6%]
- b864801b 2026-12-11 Ports 728-731: pgr4-nx's hand-off 6 (FXAA, FSR 1, half-precision uam, cube resolve, LSFG) [1.5%]
- a1c2aec3 2026-12-11 Port 732: LSFG's shader cache from sdmc:/config/lsfg, shared by every port and emulator [0.0%]
- 1b8b23c8 2026-12-11 Port 733: LSFG's shared cache under sdmc:/config/lsfg/Cache/Deko3D (naga's layout) [0.0%]
- e612b969 2026-12-11 Ports 734-735: ds2-nx 0.0.6 / 0.0.7's general pieces [0.0%]
- 8ebba818 2026-12-11 Port 736: prompts: natives until 10 % of the limiting thread on the console [0.0%]
- 6c8f6754 2026-12-12 Ports 737-738: LLVM BOLT for Switch NROs; the SDK's exception entry next to crt0 [0.0%]
- 7b347fc3 2026-12-12 Ports 739-749: N_PLUS-NX, blacklight_reswitch 1.2.1, Project G.E.C.K.; BOLT in the prompts [0.8%]
- 4e9d85c2 2026-12-12 Ports 750-753: LSFG fixes, early depth, drawn resolves, PGO profile paths; console results [11.1%]
- 4bb17ffb 2026-12-12 Port 754: natives/, every port's hand-written natives, and a finder [0.0%]
- dd96787a 2026-12-13 natives/: Blur's sound update (822D2378) taken out [0.0%]
- 19fb8399 2026-12-13 Ports 755-757: game-code batch 3, the memory predictor, rr6_frames_ahead = 2 [20.2%]
- e4a9ef00 2026-12-13 Prompts: BOLT is no step any more (the user: 5 % of the render thread is not worth its time) [0.0%]
- c6a1beaa 2026-12-13 The memory predictor is fitted to each game's code patterns; its search shows its progress [0.0%]
- 9c65be3c 2026-12-14 Ports 758-763: NFSMW-Renut's hand-off, and the memory predictor's additions from Project Gotham Racing 4 [1.3%]
- 6e6a3cf0 2026-12-14 The rebasing prompt: take every commit of the base, even what does not look important [0.0%]
- a9af3967 2026-12-14 Ports 764-765: game-code batch 4, less code for the same work and polls without the wait layers [1.2%]
- 225f7fa4 2026-12-14 Port 766: the LTO link works again after port 764 [0.0%]
- 67a15767 2026-12-14 Ports 767-773: ReXGlue v0.15.0's fixes, game-code batch 5, and a check for an unbound Direct3D hook [0.5%]
- a822b289 2026-12-15 Ports 774-790: game code, the trail (a memory predictor that learns the game's order), pgr3-nx's render thread work, fixes [54.4%]
- 21f24c88 2026-12-15 Port 791: smaller tables for the trail's helper, and a rule out that ended Ryujinx [0.0%]
- 82908e86 2026-12-15 Ports 792-793: the profile's intervals from its last read, and the trail judges its own asks (both from pgr3-nx's console runs) [0.0%]
- f4ee8fea 2026-12-15 Ports 794-795: pgr3-nx's GPU round and its other universal changes, and its profile tools [4.6%]
- c9cc4171 2026-12-17 Ports 796-901: the tiled-frame resolves, the prefetcher's trail made cheaper and judged stricter, the natives library with PGR3 and PGR4, Katamari's job-root -O2 list, and five peer ports (pes13-nx, chaves-kart-nx, tekken6-nx 2.0.0, MUA-NX 0.8.0, watchdogs-nx, ncaa14-nx) [1.3%]
- 16a656e8 2026-12-17 Port 902 and the docs for ports 797-902: LSFG frame generation's GPU work a third smaller [0.0%]
- e25bae25 2026-12-17 Natives library: PGR3's and PGR4's copied library natives replaced by hand-written ones [0.0%]
- f0d4fb1a 2026-12-17 Port 903: LSFG's docked copies cut, the same output [0.0%]
- 8f48c3d5 2026-12-17 Ports 904 and 905: the D-form address shared, and LSFG's menu rows for flow scale and frame size [2.4%]
- 4b09b30e 2026-12-18 Ports 906 and 907: game-code batch 8's 27 codegen edits, and PGR4's SDK natives on Beautiful Katamari [0.0%]
- 906d6a25 2026-12-18 Ports 908 and 909, and two fixes to port 906 [0.0%]
- d800cb15 2026-12-18 Ports 910-948: The Evil Within's and MUA2's fixes, MAKO Scaler, uam patch 19, Katamari's composite hook; prompts [2.1%]
- 14672d47 2026-12-18 The sync prompt; ult_port_sync.py --range takes every commit [0.0%]
- c3b6d22b 2026-12-19 Ports 949-960, 971-973: uam's colour-output check, Katamari's draw-thread host code, the Hydro Thunder and Space Marine ports, a Switch fault-handler fix; Table Tennis's natives [0.9%]
- 65840983 2026-12-19 Port 950 fix: PrefetchLinesForWrite, not PrefetchForWrite (a Windows SDK macro that stopped the PC build) [0.0%]
- 7c023d2f 2026-12-19 Port 974: the machine copies' raw rule ends a register's raw pair at a macro that writes it (REX_STACK_FWD4) [0.0%]
- a362ebfb 2026-12-19 Ports 975-976: game-code idea 6 (call_reloads.py) off by default, and its tool sees every call [0.0%]
- cbb77d8b 2026-12-19 Ports 977-984: idea 6 on again with its fix; rr6-nx's, banjo-nx's and tabletennis-nx's sync findings [0.5%]
- 4618885d 2026-12-19 Ports 985-987: pull request 4 (BanhMi93P, spacemarine-nx), reworked so every port stays safe [2.0%]
- ed55b295 2026-12-20 Stop leaking clkrst sessions [42.9%]
- 9cfd28dd 2026-12-20 Update switch_perf.cpp [0.0%]
- 1eb9c2b5 2026-12-20 Stop leaking ts sessions [10.0%]
- bc830e30 2026-12-20 Remove unused bool [0.0%]
- 5c5e409a 2026-12-21 Merge pull request #5 from masagrator/main [0.0%]
- 9c895ec8 2026-12-29 Ports 988-2079: 28 released Switch ports' fixes and optimisations, no render thread, new menu, TAA, CMAA2, FSR 3.1 [2.6%]
- 1626d3d0 2026-12-29 Port 2080: the cycle counter leaves its own call table out of the comparison [0.0%]
- f06d9eab 2026-12-29 Ports 2081 and 2082, and Katamari 1.0.4's settings and profile [1.0%]
- b1394624 2026-12-29 Ports 2083-2094: cheaper drawing without a render thread (from Table Tennis) [2.9%]
- 4f5258ad 2026-12-29 README: the input lag counted to the finished picture [0.0%]
- 4ed568fb 2026-12-29 Ports 2095-2099: the code generator's checks, from five ports' syncs [0.0%]
- 76053388 2026-12-30 Ports 1993 and 2100-2218: less work for the busiest thread, from the ports' own work on it [1.6%]

## Step 2: what the range asks (read: the sync prompt, the porting prompt's changed steps, ultimate-fixes / changelog /
## off-by-default rows 123-2218, parsed row by row into key, default and area)

- It changes the code generator (sdk/src/codegen, post_codegen, codegen_batch, localize_native, prefetch_ahead), the shader
  translator (XenosRecomp, shader_common.h), uam and the device layout (d3d.h, d3d_native.h): code tree, shader package,
  uam, DKSH cache all made again (step 4 a, b).
- ON by default and changing pictures (step 4c, to look at in this game): 1800 renut_direct (no render thread), 2083-2094
  (Table Tennis's drawing), 417 Xenos LOD rules (shader translation), 155, 251 (command stage), 1285 early-depth programs,
  1866-1977 TAA rows (a choice, not the default AA), 2060-2067 CMAA2, 2081, 2178 clear keeps to the scissor, 2210.
- OFF keys for faults of Fable's kind (A/B before any toml change): RENUT_RECOMP_DOT_ORDER (passes that flicker against
  each other: the sky and trees), renut_clear_repeat_keeps_zcull / renut_zcull_clear_at_bind (1256).
- Fable 2 NX's own work the base took (ports 394-412 and after): 406 fetch lead bytes, 407 whole hash after a lock, 408
  export changed words, 415 declaration guest fields, 397 lock textures always checked, 453 the upload ring's guard,
  Fable's image pool (renut_deko3d_image_pool_mb), PreservedNonVolatiles (RunInactiveHook), the export z-word mask.

## Step 3: the code (tools/ult_port_sync.py of the base at 76053388)

- One step, 07d61ae8..76053388 (port 1168's --one-step; the per-commit way over 148 commits merges over its own conflict
  marks): 530 files clean, 2218 copied, 58 with conflicts, 1 deleted (sdk/src/core/math_gcc.cpp, unchanged here), 11 HAND.
- Checked: every file's ancestor is 07d61ae8 (587 files closer to it than to 3182547d or equal; only THIRD_PARTY_NOTICES.md,
  which the old tool skipped, is older).
- HAND (per-XDK): d3d.h, d3d_native.h, d3d_native_state.cpp, hooks/{device,draw,resource,shader,state}.cpp merged three
  ways from the base's diff and every hunk checked for Fable's layout; shader_order.h and shared_shaders.h copied (new).
  New layout constants (ports 1099, 1106, 2178, 2179) set for Fable 2 from N&B TU3 by the port's zones (TU3 -4 from 0x2AC4,
  -8 from 0x2E34 to 0x338F, the same from 0x3390): OwnDeclaration 0x2FA0, PrivateStates 0x2E00-0x2F00, ScissorRect 0x3184,
  ScissorTestEnable 0x2E50 (the port's kScissorTestEnable already 0x2E50), VBlank 0x40A0 / 0x40A4, NoTilePredication
  0x2F9B (as the port's UpdateTilePredicated), OnePassZFunc 0x31A0, TilingState 0x31B0, TilingSurface 0x31B4,
  OnePassTileIndex 0x3338, OnePassPitch 0x3374 (as the port's), OnePassSurfacePitch 0x3378, TilingFlags 0x3384,
  SwapParameters 0x3548. To check from Fable's own code (step 4a): TilingClearColor/Z/Stencil (0x3388/0x3398/0x339C, TU3
  0x3390-0x33A4 at the zone edge), SegmentWrite (0x3448; post_codegen's unhooked_d3d_check names it), VBlank, ScissorTestEnable.
- Conflict blocks: the base's form with Fable's part put back (each file in this log's table below when done).
  Decisions that change Fable's code:
  * Fable's ring constant registers (ApplyRingRegisters) run at every way a draw enters (QueueDraw, QueuePlainDraw,
    QueueDeferredDraw, FlushDeferredVertices) as well as at the capture: with renut_direct (port 1800, on) a draw is made
    from the device without a capture, and Fable writes its shader constants into the ring.
  * Fable's bound-input fetch types (bound_index, constants 1300+i) out: the base's port 461 (types_hi, rows 4-15,
    ssasr_gpu_vfetch_types_hi) specialises the same inputs, and the base uses 1300+r itself (ssasr_gpu_fetch_conversion_hi).
  * Fable's GLSL spec constants 980 (pointnative) and 981 (pcfgather) moved to 1600 and 1601: the base's port 419 uses
    980-984 for bound fetch types 4-8 (pipeline.cpp and tools/deko3d_glsl_opt.py).
  * The fetch range copy (fable2_fetch_range_vs) kept beside port 406's lead: slot = offset + lead - skip; the lead not for
    a range copy. Fable's fetch copy census out (pgr4-nx's renut_fetch_copy_census counts the same by vertex shader).
  * The tessellator's bit in the fast pipeline's misc: not carried (the fast path refuses tessellated draws, as before);
    the whole way sets the patches' level (Deko3DSetTessLevel) before its draw.
  * Export write-back: the base's port 408 seeds and port 2147 write-once, with Fable's heap clip (fable2_export_heap_clip:
    a clipped window goes the changed words' way, up to the next heap block header), heap guard and header check.
  * Fable's surface readback (the luminance its CPU reads) kept beside the base's 1x1 and 16 KB readbacks (port 1251).
  * The sampler memo (port 1438's one-word key): fable2_diag_cycle's LOD bias bypasses it while not 0.
  * The DKSH cache tag uam110-sw8-f2u5 -> f2u6 (the base's uam patches since; its own tag is bnx7).
  * Duplicates the clean merge made where the base had taken Fable's code (PreservedNonVolatiles, SameDataOrTwin,
    g_export_snapshots' old form, the lock ranges) removed; tools/../dups.py finds none left in the resolved files.

### Step 3: plume (deko3d) re-fit of the hardware tessellator and the GPU diagnostics

The base restructured plume's binding (ports 1450, 1452, 1456, 1662, 1663, 1667): the per-stage buffer masks became one 64-bit
mask of 16 bits a stage, the texture bindings one packed array, the shader binds kept command words, and most draws are
recorded without looking at any diagnostic (settled draws). Every conflict block took the base's form, and Fable's own
changes were re-fitted on top:

- Five stages again (3 = tessellation evaluation, 4 = control) in `Deko3DGraphicsPipeline` (stageShaders, shaders, txqMask,
  texCount, tsxMask, texBindings, summarise()) and in the command list (boundShaders, boundTex, boundTexCount), the
  pipeline's stage loop, markBoundSampled and bindTexturesNow.
- Buffers: five stages of 16 bits do not fit in 64, so the tessellation stages have their own masks (`tessUboSlots`,
  `tessSsboSlots`, `Deko3DSlots::boundTess`), bound by a cold `bindTessBuffers` only for a pipeline that has them; the
  base's hot loop is unchanged.
- Shader binds: a pipeline with tessellation stages (and the one bound after it) is bound by calls (`setPipelineByCalls`,
  five stages); the base's kept-words path stays for the rest.
- Levels: `setTessLevels` at a patch draw in both prepared draw paths; a patch pipeline never settles (settleDraw) and
  never joins the pre-pass (prePassDraw, pipeline facts kNoJoin).
- The 2026-12-01 dark-terrain fix (every stage's bound texture count reset at begin) kept, also in condMade and the
  pre-pass's reset.
- Breadcrumbs, the marker's texture dump and the block table re-added (`Deko3DSetGpuCrumbs`, `Deko3DCrumbLabel`,
  `Deko3DDumpNextDraw`, `Deko3DMark*`, `Deko3DDescribeGpuAddr`, `noteBlockMade` in makeBlock and makeIsolatedBlock).
  With crumbs on, or once the marker has dumped a draw, every draw goes by drawOther / drawIndexedOther and no list
  settles (`g_drawDiag`, sticky). Known edge: the very first marked draw can be missed if its list was already settled.
- `Deko3DShaderHasSpec`, `Deko3DShaderReadsInput`, `Recycled` for Deko3DTexture and Deko3DFramebuffer. plume_recycled.h now
  asks for the aligned global new for a class aligned past malloc's (the base made Deko3DFramebuffer alignas(64)).
- Not carried (the base has its own): Fable's image pool hunks in collectRetired and the 128 KB warp scratch (the base's
  `banjo_deko3d_warp_scratch_kb` defaults to 128).

### Step 3: the SDK's and the tools' conflicts

- SDK, both kept: rexglue_switch.cmake (Fable's nvGpuChannelGetErrorNotification wrap and the base's nvMapClose), chrono.h (the
  base's form, which keeps Fable's note), cvar.cpp (the fable2_ names, now also in the base's SaveConfig with
  rex::filesystem::Missing; a second copy of FormatTomlString / FormatTomlNode the merge made was taken out), xam_enum.cpp,
  xam_user.cpp (the input_diag_users lines, cold, beside the base's TraceSigninCaller), xam_input.cpp (the marker combo in the
  base's fast path, the keystroke log around the base's any-user keystrokes), xboxkrnl_io.cpp (the save journal and the load
  profile around the base's port 1012 status stores and port 549 read hooks), xboxkrnl_threading.cpp (the load profile's wait
  scopes and diag_guest_sleeps beside the base's RunGuestBlockHook, wait spans and observers), switch_perf.cpp (Fable's raw
  sample dump; its per-thread 'hot' flag is now 'cold', false first, as port 1928 wants every first value zero).
- SDK, the base's form: xam_net.cpp (port 1222 handles a handle that is no socket, which Fable's lines did by hand),
  virtual_file_system.cpp, xmemory.cpp (port 1507 took Fable's allocation failure report in), xam_content.cpp (port 1763's
  set-aside on CREATE_ALWAYS replaces Fable's delete-or-ACCESS_DENIED; Fable's two XSUCCEEDED -> SUCCESS lines stay).
- Tools: the base's form with Fable's own parts put back: DEKO3D_TOOLS and ZSTD from the environment (the Docker build), the
  PC fallbacks (VS 2022 Community, Python 3.10, LLVM paths) in pc_env.bat / build_switch.bat, JOBS 5 in build_host.bat,
  GCOV_TOOL in pgo_merge.py, -Renderer / -GameDir in run_pc.ps1 (-Game and RENUT_GAME_ROOT now feed -GameDir),
  --mnk_mode in run_pc_verify.ps1, named functions in switch_hot_bulk.py.
- post_codegen.py keeps Fable's app/config/switch_goto_functions.txt: the base's step now threads Katamari's five interpreter
  addresses whenever init.cpp names sub_8299D480, and in Fable that address is some other function.
- deko3d_glsl_opt.py: the base's nine fetch slots (rows 66-74, constants 920-923 and 980-984) replace Fable's sixteen
  (1300 + k), as the renderer's side already took the base's form; Fable's pointnative and pcfgather moved from 980 / 981 to
  1600 / 1601 (pipeline.cpp gives those), and Fable's pass pcfgather is now f2pcfgather (the base's port 1173 has a pass of the
  same name). The base's parallel paths (dmc_devil-nx's file workers and ssasr-nx's process pool) now go through
  optimise_named, which keeps Fable's tessellation stages: the file-worker path, on by default, listed only vs_ and ps_ files,
  so the package would have lost every hs_ / ds_ stage.
- The DKSH cache tag is uam110-sw8-f2u6 in banjo_renut_deko3d.cpp, deko3d_variant_cache.py and deko3d_cache_index.py (the
  base went from bnx4 to bnx7 in the range: uam patches 9, 10 and 14).
- Device offsets: tools/renut_device_offsets_fable2.py rewrote the 50 new `katamari-nx:` lines (d3d_native_setters.h, the
  hooks, d3d_native_state.cpp, d3d.h, d3d_native.h). renut_offset_sites.py finds no other new literal in the device's range.
- Base docs the port carries copied at 76053388 (building, changelog, codegen-crash-fixes, the optimising guides,
  off-by-default, the porting prompt, ultimate-fixes, xdk-notes, katamari-notes), with the syncing and rebasing prompts added.
- Checks: no conflict marks left; dups.py over every changed file (one real duplicate, cvar.cpp, taken out); netmiss over
  the range: what is missing now is Fable's own choices only (the five-stage plume lines, Fable's device values and hook
  tables, Katamari's WMV hook and tools, the tag).

### Step 4 (in progress)

- The tree is on the PC (the WIP commit's files written over the work tree; the index set to it; HEAD still 2648c9ce until the
  sync's one commit). sdk/src/core/math_gcc.cpp, which the base deleted, moved to _to_delete/ (no deletes here).
- 4a/4b: zz-sync.bat runs `run-switch-build.bat shaders`, then `run-switch-build.bat codegen` (the generator, its register
  audits, post_codegen and the NRO). tools/nx/build-shader-tools.sh keeps the DXC it has when only uam changed (it fetched DXC
  again on any change of the stamp). The console's pipeline list of 2026-11-25 is a version 7 list: renamed
  (out/console/pipeline_list_v7_2026-11-25.bin), so the DKSH cache is the generic variants only this time; the console's
  cache (tag f2u5) is not merged (another compiler's). Before the console's next measurement: a pipeline list recorded by the
  new build, then the shaders again. The SD-card staging folder's previous NRO, ELF and cache are kept as presync-2648c9ce-*.
- 4c: keys. No key turned on in fable2.toml. RENUT_WMV3_DECODER stays ON (the base: a port with no WMV movies of its own
  writes OFF; Fable 2's movies are not checked yet: for the user to decide).
- 4e: natives. Fable has none bound (hand.txt is empty; the base's Katamari / PGR4 natives in banjo_hand_natives.h and the
  SDK natives are bound only by hand.txt lines, so none runs). natives_find (XDK 2.0.7645): 73 library natives whose
  original is in Fable 2 (out/natives_found.txt / .csv). None put in: each has to be counted on recorded calls
  (tools/native_bench/cycles.py, two programs) and needs play recordings, which wait for the console (in Ryujinx the game stands still after the
  world load). The list is in docs/ultimate-sync.md.

### Step 4/5: the first builds and what they found

- Codegen run 1 stopped in the host generator: xam_info.cpp's static_assert on a constexpr u16string, which the Docker image's
  host libstdc++ 12 cannot evaluate. The assert is kept where the library is 13 or newer (or not libstdc++).
- Build 2: a second `poolKey` line in plume_deko3d.h (the merge). Taken out.
- Build 3, 12 errors, each fixed in the base's form:
  * textures.cpp: NoteTextureUnlocked's closing brace (the merge). surfaces.cpp: the base's ScaleHeightForLines, not rounded().
  * hooks/shader.cpp: AdoptGuestShaderLocked (Fable's: a shader no hook saw) rewritten on port 2169's GuestShaders (Find, Put,
    ReleaseGuestShaderLocked) with all the fields RegisterGuestShader gives a record; it returns the record.
  * hooks/draw.cpp: the base's port 2179 DrawTessellatedVertices hook out (Fable hooks the same function, sub_8221C9C8, with its
    own patch count; the base's line is a comment there now); Active(device) and VerticesScratchSize() as the base has them.
    hooks/device.cpp: RingSinkSize().
  * backend/queued.cpp PutRecord: Fable's snapshot is 0x31A8 bytes, the short touch's last chunk 8 bytes, not 16: the loop
    takes 16-byte chunks while they fit and one 8-byte NEON tail (static_assert: a multiple of 8).
  * Four hand functions in app/src/fable2/hotfunc used ppc_global_lock_count_, which port 471 defines only with
    REX_MSR_GLOBAL_LOCK: hotfunc/global_lock_count.h gives them the same counter without it.
  * fable2_disable_msaa.h defined its hook in a header that the generated code includes (idea 267's fixed context declares
    each guest function as a RexGuestFunction there): the hook is now fable2_disable_msaa.cpp (REX_EXTERN + REX_HOOK_RAW, no
    generated header), the .h a stub.
  * The generated tree was mixed (post_codegen: "processed before, by other versions of the steps"; a REX_STACK_LANE_PLAIN_R
    no current step writes). app/generated was moved to out/generated_mixed_presync_2026-12-30 and made again from scratch.
- card_holes.txt named two places in n_8222D600.h: a member that calls __savevmx_124 was taken for a call out (the save helpers
  are not in card_pages' function info). tools/card_pages.py: a __savegprlr_ / __savefpr_ / __savevmx_ helper is quiet;
  tools/tests/card_pages_test.py has the case (and one that calls out after it); it fails without the fix.
- tools/nx/build-shader-tools.sh fetched DXC again whenever the tools' stamp changed (only uam did): it keeps the DXC it has
  when DXC's own tag is the same (no download this sync).
- The shaders: 611 compiled, 0 failed (vs 138, ps 451, hs 11, ds 11); the DKSH cache the generic variants.

### Step 5: the python tests, against the base's own tree at 76053388

Run the same way in both trees (one at a time; two at once gave false failures). 87 fail in both (this machine: no devkitA64,
no game data, Linux's mt19937): not the sync's. 23 failed only here; each was looked at:

- Real faults, fixed in the code:
  * stage_routing: render/draw.cpp called plume::Deko3DSetTessLevel on the command list directly. With the command stage on
    (the Switch's default) the list is the stage's recorder, so plume wrote the level into the recorder object, not into the
    list the stage plays (Fable's, 2026-11-27, fable2_renut_tess_hw). Now record::SetTessLevel: a kD3NextPrimitive word with
    its top bit set (the Op enum is at its 64), played as Deko3DSetTessLevel in the list's order.
  * no_detach_on_switch: DeadlockProbe.cpp's periodic report thread was detach()ed; devkitA64 has no pthread_detach (port
    1770: it throws). The thread is kept (new std::thread), only with fable2_probe_report_s > 0.
  * steady_draw: DrawStateLocked tells an open occlusion query of a dropped draw (Fable's, 2026-11-23); the base's straight
    way for a replayed buffer (banjo_renut_replay_direct, on) does not come through it. DrawReplayedLocked does the same now.
  * fast_parts: AdoptGuestShaderLocked's record out by the base's ReleaseGuestShaderLocked (its rule: a record in place goes
    by GuestShaders::Remove in two places only).
- Tests that read the base's tree where Fable has its own (each change marked fable2-nx in the test):
  ab_reports_apart (the fable2_ name of log_file_writer), clear_ways and handover_share / swap_target, sunk_clear_list,
  sunk_stencil, depth_marks (HostSurface / Deko3DTexture derive from Recycled), declined_body and port_natives (no Katamari
  natives in Fable's hand.txt: those checks skip), fetch_kept (the range copy's skip), fill_binds (the marker's lines),
  localize_batch1 (this game's hook table: its D3DResource_Release and KickOff hooks are named functions, which
  pure_hook_reach does not read; they stay refused copies, as before), shared_declarations (AdoptGuestDeclarationLocked),
  short_draw (the crumbs' label), switch_hot_bulk_pgo (a bulk list from a console profile only, functions by name), taa (a
  third way a shader record is made), tile_pass (the crumbs' report).
- nxvideo_less, qpeldsp_one, wmv3_switch: FFmpeg's config.h / avconfig.h, which this port copies in at build time
  (tools/nx/ffmpeg, build-switch.sh); with them in place all three pass.
- begin_held, direct_draw: passed when run alone.

### Step 4/5: the fresh code generation and build 4

- card_reach.h there, no card_holes.txt; unhooked_d3d_check: none that needs a hook of its own.
- post_codegen still said "processed before, by other versions of the steps" over a tree the generator had just written.
  The base's pch template (port 2181's comment) names a step's script on a comment line, which tools/codegen_stamp.py's
  TOUCHED takes for a step's mark: every fresh tree looks processed (in every port), post_codegen.pch is never kept and the
  stamp says "mixed". The comment no longer names the path (sdk/resources/templates/codegen/pch_h.inja).
- codegen_batch9 took i1790r back ("no jump back in front of the store at f_sub_82A89DA0") and with it i5485 (it needs
  i1790r's REX_STACK_WORD_R). In Fable's loop idea 1760 (after 1790 in batch9/order.txt) had put what it takes out of the
  loop between the jump back and 1790's stores, with an empty statement. tools/batch9/y.py: i1790r walks back over straight
  code there (the first fix took only 1760's lines and the empty statement, and the next run stopped again: other rules put
  lines there too); a label, a jump, a block or a line that touches the slot still stops it, and a jump found behind such code
  must have its label in front (a jump back). tools/tests/batch9_1790r_behind_1760_test.py (fails without the fix). i5487 had already written
  REX_STACK_LANE_PLAIN_R into n_ProcessAndProcessAndProcess758_82C52A80.h, and with i1790r taken back nothing defined it:
  that was build 3's and build 4's REX_STACK_LANE_PLAIN_R. tools/batch9/q5487.py now puts 1790r's block of those macros into
  the header itself when it wrote such a word and the header has none (a stop there instead failed the base's
  codegen_batch9_scratch_slots_test). The run in progress had taken q5487.py's first form (a stop) at its start (the tools'
  stamp), the rule itself in this form.
- Build 4's source errors: a second closing brace behind TextureCpuRead in textures.cpp (the old NoteTextureUnlocked's, left
  by the merge; build 3's fix had added the right one); AdoptGuestShaderLocked used Fetch3DMask, ContainerIsExportOnly and
  ViewProgramOf before their definitions (declared above it now). A brace count over every C/C++ file the sync changed: the
  rest as the base's.
- app/generated moved to out/generated_sync_run1_2026-12-30 and made again from scratch (zz-sync-codegen.bat).
- Build 5 (the second fresh generation, with i1790r still taken back and i5487's macros in the header): the NRO built,
  0 errors. y.py's wider walk then went in, and the code was generated a third time from scratch (out/generated_sync_run2_...).
- The whole python test folder again after these fixes (three at a time): 83 fail here, 87 in the base's own tree; none
  fails here alone but FFmpeg's three (its generated headers come at build time, above), and shader_order and direct_batch,
  which pass alone (shader_order needed the forward declarations out of the block it reads: they are a block of their own now).
- Third generation: no "processed before" warning (the pristine header kept as post_codegen.pch, the stamp not "mixed");
  codegen_batch9 227 edits, none taken back (i1790r 0 places + its header block, i5485 94 places, i5487 15); card_reach.h
  there, no card_holes.txt. Build 6: the NRO, 0 errors.

### Step 4a: the checks on the built tree

- copy_writeback_check: 681 copies, 0 leave a register in its local at a return (2 looked at again: right).
- hidden_args_test: 681 copies, 32 calls with hidden arguments, 0 on the wrong parameter. duplicate_hooks_test: ok.
- dead_way_test, windows_names_test, setting_scope_test: ok. section_tables_test (devkitA64 15.2): ALL OK; nm: the
  __start_rex_* / __stop_rex_* sections are there, none weak.
- cold_callers: one, Fable's own: HasGameShader (banjo_renut_deko3d.cpp; three times a patch draw with fable2_renut_tess_hw)
  always called the cold OpenInstalled. It opens the packages once now, and asks whether either opened before its Find
  calls (the tool takes any Find for mods.h's cold one). cold_callers: 0.
- unhooked_d3d_check: none that needs a hook of its own (BeginZPass / EndZPass not reached by Fable 2; SegmentWrite
  0x3448 agrees with its D3D).
- The tiling clear values, from Fable 2's BeginTiling (ProcessAndProcessAndProcess1500_822A5F80): Flags at 0x3384, the
  colour at 0x3390 (stvx at 0x822A618C, or two std of 0), ClearZ at 0x33A0 (stfs f31), a word at 0x33A4. d3d_native.h had
  0x3388 / 0x3398 / 0x339C (the -8 zone applied past its end): now 0x3390 / 0x33A0 / 0x33A4, as TU3. Renut's own
  BeginTilingImpl writes them into the device (hooks/draw.cpp) and EndTiling reads them: with the old values it wrote over
  0x3388-0x338F, two words of the game's device. VBlank 0x40A0 / 0x40A4: not used here (Fable's setter is not hooked).
  ScissorTestEnable 0x2E50: its static_assert holds.
- leftover_addresses (against the base at 76053388): 298 addresses of the base in 25 files, 295 / 24 before the sync; the
  new ones are Katamari's BeginZPass / EndZPass in the unhooked lines (named so there) and one in a Katamari SDK native
  header that hand.txt does not bind.
- built_ptr_scan: 28 candidates, the same 28 over the tree from before the sync (out/generated_mixed_presync_2026-12-30):
  none new. Looked at: all are code (vtable thunks such as 0x83057088 `lwz r12,0(r3); lwz r11,600(r12); mtctr; bctr`, passed
  in r4 to sub_8305FDD8, and small leaves such as 0x823AB0E0). Not registered in this sync (the scan is port 191's, from
  before 07d61ae8, and no run has stopped at one): to register in app/overrides.toml, each with its use, and generate again.

### Step 5: the PC build and its runs

- run-pc-build.bat: OK, 0 errors. Its CMake runs the code generator again (its own rexglue.exe) over the shared app/generated;
  the tree it makes is not quite the Docker one's: besides what y.py's fix changed since the kept run 2, some 14 hot copies hand
  over other sets of floating-point registers. So the console's NRO is always built from a tree the Docker script generated:
  after a PC build, `run-switch-build.bat codegen` (done here; the PC's tree is in out/generated_pc_2026-12-30).
- Run 1 (syncverify; into the save by MASSEFFECT_AUTO_INPUT, 5 minutes, 720p; the picture right: terrain, trees, hero, dog):
  renut_direct_verify: 23 of 86,327 draws differ, all at +0x2E2C, the vertex declaration, in the first second in the world;
  then "device chunk +0x3180 changed with no mark (+0x24)", the tile predication, and the marked compare off for the rest
  of the run (the draws' short way kept by 0 of 300 whole copies). The game writes both words with plain stores (51 and 21 in
  the image: SetVertexDeclaration and the predication inlined by its compiler).
- Run 2 (syncverify3): with ssasr_renut_host50_always_compare = "0x2E00,0x3180" (the base's per-game list) and learning on (16) to
  find any other: 0 differ of some 450,000 looks every 10 s for the whole run, no other chunk learnt, the short way kept by 301
  of 301. texture page hashes: 54,576 verified, 0 wrong. The fetch data's verify: 0 differ. Range objects, drop stamps and held
  Begins do not run on the PC: their checks looked at nothing, and wait for the console.
  Kept: app/fable2_switch_defaults.toml and tools/run_pc.ps1.
- Run 3 (syncverify2, banjo_renut_store_cards_verify, with the list from run_pc.ps1): some 620,000 copies and 79,000 textures
  proven by their cards every 10 s, 0 changed under clean cards.
- Ryujinx: run last, after the first console run (below).
- The python tests once more after the last source changes: 79 fail, 87 in the base's tree; here alone only FFmpeg's three and
  direct_batch (its 100 s limit with others beside it; it passes alone).

### The first console run (the user's, build of 21:25, before the list of unmarked chunks): stopped at the first guest thread

- rex_crash.log: a memory fault at 0x700DFD30, a guest address without the host base, in __imp__Dispose_82B39A30 called by
  Release_RefCounted_821C67D8 (app/src/fable2/hotfunc). The base's generated code finds the PPCContext in x27 on the Switch
  (game-code idea 267, in this range); host code has to call it through RexGuestCall, which REX_EXTERN's names and
  rex::ppc::CallGuest do. Fable's hand-written hot functions declared the game's functions extern "C" and called them plainly, with
  x27 holding whatever the compiler kept there. The PC has no such register, so its runs could not show it.
- tools/fixed_ctx_check.py, the base's check for just this, had not been run on the linked program. Run on it now (with LLVM's
  objdump its columns have to be GNU's, or it finds nothing and says 0): six of the hot functions change x27 and three more call the
  game plainly. (sub_823B7338 is a false one: widescreen.cpp's Katamari hook of that address is not compiled here.)
- Fixed for the whole folder: hotfunc/guest_calls.h (the rule, and a REX_CALL_INDIRECT_FUNC through CallGuest), 123 declarations made
  REX_EXTERN, NativeInflate's four calls through its table by CallGuest. tools/tests/hotfunc_guest_calls_test.py holds it.

### Ryujinx (the base's fork, ryubing-build; the stock 1.4.0 fails at the memory setup, 0xE401)

- fable2.toml on the emulator's card: banjo_deko3d_command_stage_any_core and _verify = true (the emulator only); the user's own file put
  back afterwards, the older logs, shader cache and pipeline list renamed, the saves copied first.
- Runs 1-3: the x27 fix holds (Main XThread runs), then diagAbortWithResult 2359-0001 in acquireImage after some 9 s. The dequeue's own line did
  not reach rex_stderr.log (now flushed). The log's last lines had it: "present: image 0 was not the one acquired (-1); not
  presented". Fable's check of 2026-11-18 in Deko3DSwapChain::present knew acquireTexture's images only; the base's
  Deko3DAcquireImageOnCpu (renut_present_cpu_acquire) never set acquiredSlot. No frame was presented, three images dequeued, the fourth
  refused. It would have stopped on the console too. Fixed there; tools/tests/swapchain_acquired_slot_test.py.
- Run 4 (240 s, no input): intro, title, the attract scenes, 30 / 60 fps, 0 aborts; shared copies checked 49,673, differ 0.
- Run 5 (600 s; input_script into the save, Westcliff): the title, the menu, the load, then the world drawn right on deko3d (terrain,
  trees, grass, hero, dog, rain), 2,091 draws a frame at about 9.7 fps (an emulated GPU), over 5 million draws, no abort. All the checks at
  0: shared copies 203,232 checked; renut_direct_verify 163,296 looks every 10 s, no "changed with no mark"; fetch data 982,762;
  texture page hashes 16,549; store cards none changed under clean cards. 420 uam compiles, 0 failed.
  But the game stands still there: its main thread says nothing after 22:58:01 (game clock 0 steps, right after opening
  data/scripts/recomp/console_run.lua) and the 3D Engine draws the same frame on. The build from before the sync stood still at the same
  place in this emulator (its logs of 2026-12-01: 0 steps in the last report of all five) and plays on the console, so it is taken for the
  emulator's; where the thread waits was not looked into. So nothing that needs the game to move was checked here.
- Run 6 (270 s, as run 5 without banjo_renut_store_cards_verify, with which the range objects are not used): the same picture, all at 0
  (shared copies 210,300 checked; fetch data 656,245), no DIFFERENCE line. The range objects' report did not appear in either
  run (no draw of the still scene took one), so tt_range_objects_verify and tt_drop_stamps_verify have still looked at nothing.
- tools/fixed_ctx_check.py on the final ELF (with GNU-like objdump columns): 60,510 functions of the game, 6 change x27 and all six are
  our own hooks (host code may), 1 plain call, the false one (sub_823B7338). The crashed build: 4.
- The whole python suite once more on the final tree (561 tests; 120 s each, six at once): 89 fail here, 88 in the base's own tree in the same
  place (no devkitA64 or uam there, and time limits). Failing here alone, run again by themselves: FFmpeg's three (nxvideo_less, qpeldsp_one,
  wmv3_switch: headers copied at build time). oob_first_test failed for want of a stand-in for Fable's dropped-draw note; added, ok.

## 2026-12-31: the meshes that go wild on the console (build after 3c1343cc)

- The user's runs of 07:41 and 08:08: large triangles over most of the picture, the GPU at 400 to 780 ms a frame. Both times they begin in the second of the
  first "[guard] memory export of 86740 bytes ... written up to +3968 / +8128 only" and "kept export ... written over by the CPU" lines (07:42:49, 08:12:51).
  An in-run A/B of targets 100000, 22, 47, 14, 20, 25 and 3300: the bad picture came in both halves; none of them is the cause.
- The stream's constant says 86,740 bytes, the shader writes them all each frame, and the heap block holds less (the header 24 bytes before the
  buffer has the size: 0xF80, 0x840, 0x4D40, the places the write-backs stop). fable2_export_heap_clip stopped the write-back only. The kept results
  then differed from guest memory past the block, so the object was drawn from guest memory (other data as positions); and other
  buffers in the window were read from the window.
- fable2_export_owned_part (on; fable2_export_owner_rule.h, tools/tests/fable2_export_owner_test.py): a window knows the bytes that are its buffer's. A read that
  begins past them is guest memory's; the kept results are compared over them alone.
- CONFIRMED on the console (09:57-10:12, about 15 minutes, build 3c1343cc+changes): the same export was drawn over 1,000 times (10:01-10:04, its block's end at +10688) and no
  mesh went wild; the GPU's time a frame stayed at 37 to 176 ms; no "written over by the CPU" line. No "lie past the block" line either: no
  other buffer was read from the window, so what was seen was the exported object itself drawn from guest memory. Why the November builds did not
  show it is not known. (Ryujinx: starts, loads the save, draws the world; no such export in that scene.)
- Still open: black triangles in the ground on steep rock (fable2_renut_tess_hw = false too).

## 2026-12-31, evening: the GPU's time in the main pass (not confirmed on the console yet)

- Measured (console, 20:10-20:17, the census of 15 scenes): draws with depth writes, blending and stencil (the ground's, cliffs', roads' and water's layers)
  shade 5.07 million pixels a frame and keep 0.82 million, 19 ms a frame on average. The game's 3D thread waits for the GPU in a third of its samples.
- Cause: the vertex kill (constant 914) ends in a discard in the pixel shader; with depth writes the GPU then tests depth and stencil after the shader.
- fable2_vs_kill_clip (on): constant 914 = 2, the kill as a distance of clip slot 1 (-1 killed, 1e18 not), no discard. The first distances
  (-1e-30, 1) drew a killed ground cell in Ryujinx.
  On the GPU slot 1 is set to cull (SET_USER_CLIP_OP 0x1940, NVIDIA's clb197.h): no primitive is cut.
- FIXED, a regression of the sync, on the console too: the exposure stood still. Fable 2's CPU reads its 280x180 luminance every frame; the base's
  LeaveUsualLocked (port 1629) left that resolve in the target's image after the first 3 or 4 (it knew only the 1x1 one the CPU reads), so the exposure
  stayed what the loading left: bright or dark by the timing of a run. Now it asks SurfaceReadbackDestination. Console logs before the sync have thousands of
  "surface readback", after it 3 or 4. Ryujinx: 11,264 in a run, the lake's brightness steady (40-48) with fable2_vs_kill_clip on.
- fable2_diag_vs_kill_late (off): the discard kept beside the clip slot, for telling the two apart.
- tools/renut_early_alpha.py reads named constants, bools and samplers: 389 of 451 pixel shaders get the early alpha test (5 before). The shaders image has
  no numpy: the copies checked elsewhere are listed in tools/early_alpha_checked.txt (--record). Constant 976 = 0 where no colour is written.
- MEASURED on the console (22:25-22:32, build 3112-2151): the ground's, cliffs', roads' and water's layers 19.3 -> 5.4 ms a frame on average over 14 scenes, nearly
  every shaded pixel kept (964k of 963k in one scene, 5,642k for 857k before). A ground scene of 1,800-2,000 draws: 87 -> 57 ms a frame (11.5 -> 17.6 fps). The
  busiest (3,600 draws): the GPU 55-63 -> 46 ms, the frame still 71 ms: the game's 3D thread is the limit there, its time spread over hundreds of guest
  functions (PGO is next). The surface readback runs all through (over 4,096). The early alpha test: leaves 11.4 -> 11.1 ms, little.
- CONFIRMED by the user on the console (22:38): nothing missing in the ground, cliffs or water, the brightness right.

## Machine copies, second batch (2026-12-31)

- List from the console profiles of 20:17 (build 1955) and 22:32 (build 2151), `--from-report 3 --min-samples 10 --merge`: 682 -> 902
  lines with samples (221 new; from 5 samples it would be 451, for 12 % more samples and twice the code). 821D8B60 stays out.
- `tools/switch_hot_bulk.py` counted the copies of functions the manifest names as generated code (288 of 683): fixed.
- Build 3112-2338 (postcodegen, about 60 minutes): NRO 25.9 -> 26.1 MB. NOT checked yet: no guard run, no emulator run, no console run.
- `run-switch-build.bat guard` (new) puts the guard build in out\guard. First try: the compiler was killed for memory (a build of another
  port ran at the same time), then Docker stopped answering. To do again alone, with fewer jobs (JOBS=2).
- Before the PGO build: a clean `codegen` run (the passes' "processed before" warning; here only shader tools and the list tool had changed).
- Guard build made alone with JOBS=2 (2027-01-01; 26 minutes). Ryujinx: menus and videos 300 million calls compared, then the user played (light guard,
  256 / 512): 892 of 902 copies reached (219 of the 221 new; not 82C578D8, 82E07B78), 123 million compared, 0 differences; stack forwards 1.26 million, 0.
- Build 2338 itself in Ryujinx, the lake save, 4.5 minutes: no crash, the picture right, 48-56 fps as before.
- OPEN: the guard build crashes about 3 s after the start when its copies run unguarded (banjo_cpu_verify off), also with no poison and with the old copies alone;
  one is enough (CsGuarded_HandlerDispatch_82B43CF0). All copies off: runs. The same copies in place (2338) run. So the poison run on the Switch side is not
  possible for now; the guides do it on the PC build.
- Console run of build 2338 (2027-01-01 10:47, census off): no crash; busiest scenes 71-78 -> 67-75 ms, open ground the same (GPU limited), the 1-3 fps dips gone
  (they were the census' saves).
- Its CPU profile, busiest scene (3,500+ draws, 70 ms): the three game cores are FULL (about 290 of 300 %), so CPU saved on any thread counts. Per second of CPU
  (2,896 ms in all, 65 % game code): texture streaming 82B8D010 107 + 82B8C1C8 49 + 82B8BC08 18 ms (Lionhead's Huffman DXT decoder: trees walked bit by bit);
  the audio thread's 82C62548 80, 82CD6010 48, 82C60180 42, 82C5F810 27 ms; the voices' update 82C52A80 102, 82C55160 41 ms.
  The 3D thread: 54 ms a frame, 16 of them this port's own code.
- Done in the source, not built: the ring's constant loads in one copy (20,000 words a frame were set one by one), a light lock for the ring's reader,
  the ring census behind a key (fable2_diag_ring_census, off).
- 82236EE8 (in the list since November) stood in front of the scene pass hook of 2026-12-31 (draw.cpp): a duplicate symbol on the PC, dropped without a word on the
  Switch (the hook won there: the log's "scene depth first" lines). Out of the list. tools/tests/duplicate_hooks_test.py does not look at the copies' list.
- The poison run on the PC build (8 minutes, a save in Bower Lake): no crash, the picture right. Two differences, both a scratch register that the original leaves alone
  on a path where the copy writes it (82B27C78 f2, taken out of the list; 82A2D040 r11).
- Native texture decoder (app/src/fable2/hotfunc/textures): tools/tests/texture_decoder_test.py 1,440 random streams against the original's instructions, and
  more than 1,024 real textures on the PC (fable2_native_texture_decoder_verify): 0 different. A quarter of the time a block (x86).
- Looked at and left: 82C52A80 (voices) and 82CD6010 (reverb): their samples stand on loads that miss the cache. 82C62548 (audio filter) has a form with eight taps at
  once, fable2_native_audio_filter_wide, off: the last bit of a sample can differ.

## 2027-01-01 17:48: build 0101-1748 (native texture decoder)

- Built with 7 jobs (14.7 GB free), 6 minutes, exit code 0. NRO 26,089,381 bytes; the shaders are 3112-2338's.
- Ryujinx, lake save, 4.5 minutes: no crash, picture right, about 45 to 52 fps with `fable2_native_texture_decoder_verify` on:
  more than 1,024 textures the same as the original's, 0 different.
- For the console: `fable2-measure-D.toml` = measure-C with the in-run A/B 238 (thread wakes) and its key
  `blur_renut_wake_batch_all = true` (the target alone does nothing while the key is off).

## 2027-01-01 18:24: console run of build 0101-1748 (10 minutes, 720p, GPU 460.8 MHz)

- No crash, no error lines beyond the two usual `update:` ones.
- Texture decoder: 22.7 s of CPU in the run of 3112-2338 (4.5 min), 2.3 s in this one (10 min). Scaled by the texture
  thread's unchanged functions (about 0.7 of the earlier run's load), that is roughly 7 times faster. Different routes.
- In-run A/B 238 (thread wakes): 11 windows with the same scene in both halves: +0.08 fps, render thread -0.08 ms,
  GPU -0.09 ms. No effect: `blur_renut_wake_batch_all` stays off.
- The GPU is now the limit in every game scene: 47 to 63 ms a frame, equal to the frame time. In the busiest window
  (3,150 draws) GPU 61 ms, main thread 49 ms, render thread 43 to 45 ms.
- GPU, busiest window (61.0 ms): main scene 1120x720 39.5, ground pictures 256x256 5.2, shadow maps 3.5, depth
  resolves 3.2, 1280x720 colour 1.9, SMAA 1.9, other resolves 1.5.

## 2027-01-01, evening: the guides' GPU items, in Ryujinx (build 0101-1748, the lake save)

- `renut_pre_pass` with its check: 0 draws chosen in 4 minutes. `fable2_scene_depth_first` already draws the opaque things' depth first; the
  rest (562 draws a frame refused by the rule on stencil / memory / the depth test's direction) do not qualify. Not for this game: stays off.
- `renut_view_cull` with its check: 83,291 draws found outside, 0 with a triangle left: exact. About 6 to 15 draws and 6,000 to 20,000 indices a
  frame: little to gain at the lake. To be timed on the console (A/B 1310).
- Dynamic resolution (540 to 720 in test mode): no error, the picture right at 540 and 720, the interface sharp at both; 27 shader variants compiled in the background, none waited for.
- For the console: `fable2-gpu-E.toml` (720 / 540 every 30 s, A/B 1310) and `fable2-dynamic-F.toml` (dynamic by load, budget 33 ms, quicker steps by
  F3NX's values).

## 2027-01-01 19:06: console run of fable2-gpu-E.toml (720 / 540 lines every 30 s, view cull A/B)

- No crash. The first two periods at 540 were slower (80 and 71 ms): the 540 shader variants were not in the cache, 147 were compiled in the
  background (0.6 s each, over about 3 minutes) and the generic ones cost the main pass about twice the time. A release with dynamic
  resolution needs them in the DKSH cache (tools/deko3d_variant_cache.py's resolution copies).
- Warm: the main pass takes 0.59 to 0.81 of its time per draw at 540 (the middle 0.75) for 0.56 of the pixels. The whole frame, neighbouring windows: 51.8 -> 42.4,
  54.3 -> 47.6 ms. The renderer's own line: 20 to 59 % of the GPU's time follows the pixels (the middle about 43). So 540 alone does not reach 33 ms; the rest is
  geometry, draws and fixed-size passes.
- The 256x256 ground pictures: 5 to 9 ms, the same at 540.
- `renut_view_cull`: 3 matched windows, render thread +1.0 ms, GPU +1.6 ms: no gain, stays off.
- `fable2_renut_tess_small_target_px = 256` (4 segments for 16) in Ryujinx, the lake at night: the picture the same to the eye. By day not looked at yet. NOT timed.
  `fable2-test-G.toml` has it with dynamic resolution.

## 2027-01-01, evening: geometry. Things that show nothing are drawn once, not twice (fable2_scene_twins, A/B 100101)

- From the draw census of 31 December (16 captures with the scene): the scene is drawn for its depth, then for its picture. 63 to 898 draws a frame passed no sample
  the first time; none of them passed one the second time. Their second draws cost 0.7 to 4.6 ms of GPU a frame, mostly 3.3 to 4.6.
- `fable2_scene_twins` (on): the GPU counts each draw's samples in the depth's pass and skips its draw in the picture's where there were none (conditional
  rendering, as banjo_gpu2_repeat_resolves). The draws of both passes are paired by their number in the list, which the same thread runs twice, and a mark (kind, start,
  count, base vertex, index buffer, pixel shader); at the first that differs, the rest of the scene is drawn whole.
  Code: plume_deko3d_scene_twins_rules.h and .inl, d3d/hooks/draw.cpp, DrawCall::scene_tag, record::NextDrawTwin. Test: tools/tests/scene_twins_test.cpp.
- `fable2_scene_twins_check` in Ryujinx (the lake): 802,646 draws counted, 448,162 with nothing in the depth's pass, 0 of those showed something; 0 scenes out of step.
  Of 876,288 pairs, 88,557 had other vertex constants the second time (not looked into: the count of samples is what decides).
- With it on: two runs. The second: the picture right, 44 to 51 fps, 56 of 100 draws left out. In the first the game stood still from the start of play (the picture went on, the
  game's own clock line stopped, the hero had his sword out, which the script does not do). Two runs from before (logs-d3cc, logs-sun) have the same stop; not explained.
- Build 0101-1953, `fable2-test-H.toml` for the console. NOT timed there yet.
- Next: leaves and grass (alpha test) shade 0.6 to 2.4 million pixels a frame in the picture's pass and keep 4 to 16 in 100 of them: 3.5 to 9 ms in most scenes.

## 2027-01-01 20:41: console run of fable2-test-H.toml (build 0101-1953, fable2_scene_twins on and off every 4 s)

- No crash, the game's steps went on, 0 scenes out of step, 60 to 67 in 100 of the scene's second draws empty.
- The user walked: no window with the same draws in both halves. Corrected for the count of draws over 10 windows: GPU -2.0 +- 1.8 ms, render thread +1.1 +- 0.6,
  command stage +0.30 +- 0.05 (core 3). NOT a proof yet. Next: `fable2-test-I.toml`, the same by 12 frames (`tt_ab_frames`).

## 2027-01-01, 20:50: v0.1.0

- The app's version 0.1.0 (was 1.5.0, the PC recomp's) and author Ad0ky; the README and docs/release-notes/v0.1.0.md.
- `fable2_scene_twins` off by default: exact, but its gain is not shown on the console yet (test I asks for it in its toml).
- No PGO and LTO in this version: its recording session has not been played.
