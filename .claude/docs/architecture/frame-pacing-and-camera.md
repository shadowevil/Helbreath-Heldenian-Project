# Frame pacing, tile batch and sub-pixel camera (HH-0239)

*As of 2026-11-27; code is the source of truth. Read before touching the main loop, the frame cap, ground-tile drawing, the camera or the world composite. Rulings: d-063, d-066 (`.claude/docs/decisions.md`).*

## 1. Frame pacing (C0-C2, d6533b73)

- **Loop** (`CGame::on_run`, `sources/client/game.cpp`): `on_update()` every iteration; `on_render()` only when `m_Renderer->frame_due()`; then `m_Renderer->wait_frame()` runs after present.
- **`SFMLRenderer::wait_frame()`** (`sources/sfml_engine/sfml_renderer.cpp`): one deadline sleep per frame. The deadline advances one `m_frame_period` per presented frame. On overrun the deadline resets to now: no catch-up burst, no extra wait. A zero period (no cap) returns at once.
- **`frame_due()`** (`IRenderer`, `sources/dependencies/shared/render/renderer.h`): true unless `wait_frame` woke for an update tick under the background throttle; the loop updates every pass and draws when due.
- **Background throttle:** unfocused, `set_background_fps_limit(5)` (the system-menu toggle, `dialog_box_sys_menu.cpp`) caps drawn frames at 5 fps; `wait_frame` wakes every `background_update_tick` (10 ms, `sfml_renderer.h`) with a plain sleep (no spin) so updates keep running.
- **`precise_sleep_until`** (`sources/dependencies/shared/util/precise_sleep.h`): `sleep_for` until `spin_window` (2 ms) before the deadline, then `yield` in a loop. Returns the spin time (`pace_until` adds it to `m_pacing_spin_ms`). Standard library only; relies on the 1 ms timer resolution `sfml_window.cpp` requests.
- **`display_clock`** (`sources/client/display_clock.h`): `next(pacing)` takes its period from the engine via `get_frame_pacing()` (`frame_pacing::period_ms`, `display_paced`, `frame_age_ms`). Cap set: period = 1000 / `m_fps_limit`. Cap off under vsync: period = 1000 / the measured monitor Hz and `display_paced` is true.
- **Vsync versus cap:** an explicit cap wins (the vsync watch only supplies the period when `m_fps_limit` is 0).

## 2. Tile batch (C4, 75e0333e; d-063)

- **API:** `IRenderer::draw_tile(sheet, x, y, frame)` queues, `flush_tile_batch()` draws. SFML side: `SFMLRenderer::draw_tile` / `tile_bucket_for` / `flush_tile_batch`; vertices from `SFMLSprite::tile_vertices` (`sfml_sprite.cpp`).
- **Shape:** one vertex array (`tile_bucket`) per sheet texture, filled by index and drained every frame; one draw call per sheet, in first-queued order. Caller: the ground loop in `screen_on_game_draw_objects.cpp` (`draw_tile` per cell, then `flush_tile_batch()`).
- **Flush points:** the caller's explicit flush, `begin_world()`, `end_world()` (so also `end_frame()` and `fill_output()`, which call it).
- **Contract:** order inside a flush is lost, so queued tiles must not overlap. Ground frames are exactly 32x32 with pivot 0,0, so sheet order is safe. Flush before any other draw. Do not route overlapping or effect sprites through it.

## 3. Sub-pixel camera (C3, 600b83d1; d-066)

- **Camera** (`sources/client/camera.h`): the position is a float centre. `get_x()/get_y()` are its FLOORED whole-pixel origin; `subpixel_x()/subpixel_y()` the remainder in [0, 1). The world draws on whole pixels.
- **Composite:** `end_world(offset_x, offset_y)` (`sfml_renderer.cpp`) shifts the source texture coordinates by the remainder (clamped to `world_margin`, 1 unit, so nothing bleeds past the world rect); `screen_on_game.cpp` passes `camera_subpixel_x/y`. `end_world()` is `end_world(0, 0)`.
- **Per-entity offset:** `set_world_draw_offset(x, y)` (snapped to target pixels; sprites add it as they draw). `Screen_OnGame::place_entity_draws(data_x, data_y)` sets it to the followed player's motion fraction, cancelling the composite shift, then calls `world_overlay_queue::follow(shift_now(...))`.
- **Overlays:** `world_overlay_queue::shift_now(camera, renderer)` (`world_overlay_queue.h`) = camera remainder minus the offset as applied; names and bubbles queued from then on take it, so they land where their entity draws.
- **Picking:** use `Screen_OnGame::pick_mouse_x()/pick_mouse_y()` (world mouse + `CCamera::pick_offset_x/y()`, the remainder rounded) for tile and object picking, never the raw mouse. `agent_bridge.cpp` applies the same offset.
- **d-066:** smooth motion over crispness while moving, sharp at rest. Do not snap or round the camera or the composite offset.

## 4. Measured results (2026-11-27; from the HH-0239 ticket, not re-measured here)

- Tile stage 6.3 -> 0.35 ms (measured).
- The 100 and 144 fps caps now hold (measured).
- Camera step coefficient of variation about 0.1% (measured).
