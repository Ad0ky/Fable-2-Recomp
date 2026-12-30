# Setters in one go, on rr6-nx's layer (XDK 2.0.2099)

Project Gotham Racing 3 (pgr3-nx, 29 and 30 December 2026). The game makes its textures and buffers itself, so its setters go through rr6-nx's `Rr6Set*`
functions: each looks its texture's shadow up in a map under a lock, copies the six fetch words and counts the binds with full barriers. It is
[Table Tennis' way](../../tabletennis/setters/README.md) on this layer: a call for the drawing device does all of it in the hook, and a texture's shadow is
kept beside its address with the words it holds.

**On the Switch:** 2.68 ms a frame of the main thread saved, without a render thread (2.5 to 3.0 in each of three pairs of equal draws, in a race; three
pairs are few). The two later parts (`pgr3_quick_constants`, `pgr3_bind_old_line`) were only timed with the rest of their round.

**Is it for your game?** Only for one on rr6-nx's `Rr6Set*` layer: Ridge Racer 6 and Project Gotham Racing 3. The base has no such layer. A game whose
objects are Renut's own has the base's short setters.

| file | what |
|---|---|
| `pgr3_bindings.h` | the short way: slots, counts, fences, the kept shadows (over the base's `kept_headers_rule.h` and `d3d_native_setters.h`) |
| `pgr3_bind_rules.h` | the rule of the let-go object's line |
| `hooks.diff` | the change to `d3d/hooks/draw.cpp`, `resource.cpp` and `state.cpp`, three commits one behind the other: a model, not a patch |

Keys there: `pgr3_bind_short_way` (in-run A/B 3500), `pgr3_bind_ask_ahead` (3501), `pgr3_quick_constants` (6300), `pgr3_bind_old_line` (6301).
`pgr3_bind_short_way_verify` holds every bind against what the general functions leave: run it first, then measure.
