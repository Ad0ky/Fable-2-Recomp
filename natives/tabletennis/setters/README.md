# Setters in one go, for a game that makes its own Direct3D objects

Table Tennis (tabletennis-nx, 2026-12-29). Its Direct3D setters bind the game's own objects (XDK 2.0.2417's headers): count a bind on the new one, bring
its shadow up to date, set the device's words from the shadow, fence and count down the old one. Each step was a general function that asked its own
questions. Here a call for the drawing device does them in one go. On the Switch at 1020 MHz, microseconds a frame of the drawing thread: 1,526 for
the binds, 616 for the states, 304 for the mesh draws.

**Is it for your game?** Only when the game makes its textures and buffers itself (its `CreateTexture` / `XGSetTextureHeader` are not Renut's), and the
drawing thread's profile shows the setters. In Beautiful Katamari the objects are Renut's own, and the base's short setters (`SetterHot::plain`) do the same.

| file | what | knows |
|---|---|---|
| `app/src/renut_engine/gpu/d3d/kept_headers_rule.h` | the kept shadows of the game's headers, the bind count in an object's first word | XDK 2.0.2417's object. One thread binds: the count is a plain load and store |
| `app/src/renut_engine/gpu/d3d/group_seq.h` | a frame's mesh draws in order, as the guess of the next | no game. A draw's key is never 0 |
| `app/src/renut_engine/gpu/d3d/state_list.h` | a list of render and sampler states set in one function | no game, the base's device. Ask the device's own setter table first, as `TtStatesDevice` in `hooks.diff` does: a game that hooks a setter must keep its hook |
| `app/src/renut_engine/gpu/d3d/kept_states.h` | such a list kept, and only what differs set | no game. 0x2904 is the device's; `d3d_native_setters.h` has it too: change both |
| `tt_bindings.h` | this game's setters over the four | Table Tennis: the slots, the offsets, the mesh's structs |
| `hooks.diff` | the change to its `d3d/hooks/draw.cpp`, `resource.cpp` and `state.cpp` | a model, not a patch: the base's copies are Katamari's |
| `effect-marks.txt` | the lines of `tt_constants_marked_if_changed` (106 us) | needs its effect native (`../fast/effect_marks.h`) |

`../fast` calls four functions that `hooks.diff` brings: `TtPassStates`, `TtPassDefaults`, `TtSamplersAnew`, `TtSetTextures`.

## Wire it into a port

1. Find the game's setters and check every offset of `tt_bindings.h` against its XDK (docs/xdk-notes.md, docs/xdk-versions.md).
2. Copy `tt_bindings.h` to the port's `d3d/hooks/` under a name of its own and change the slots, the offsets and the structs. `g_bound`, `g_kept`, `g_groups`,
   `FillShadow` and the `Set...Slow` functions are defined in the port's `resource.cpp` and `state.cpp`, as in `hooks.diff`.
3. Put the calls into the hooks, each behind a key (`tt_bind_short_way`, `tt_states_in_one`, `tt_mesh_draw_in_one`).
4. Run the game with `tt_bind_short_way_verify` and `tt_states_in_one_verify`: the general functions then check every call. Table Tennis had no difference
   in 7 million binds.
5. Only then measure on the console, with `tt_ab_frames = 8`.
