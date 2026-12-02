# Decisions: graphics protocol

## Contents (one line per entry; "Before ..." is WHEN to read it)

- d-038 Display capabilities live in the graphics protocol and every backend, never called on SFML directly. Before adding a display or window feature.
- d-063 Map tile drawing batched through the graphics protocol to under 1 ms a frame (measured). Before changing tile or bulk sprite drawing.
- d-066 Camera moves by sub-pixels; smooth motion kept over crispness while moving (sharp at rest). Before snapping or rounding the camera or composite offset.

## d-038 Display capabilities are part of the graphics protocol; every backend implements them

- Date: 2026-11-25.
- Quote: "Yes real rate, but it should be a graphics protocol addition not implemented for just SFML - all graphic frameworks that use the graphics protocol should implement their own way to match the spec".
- Decided: the display refresh rate is a real display setting, not only a frame cap (in exclusive fullscreen the monitor switches to the chosen rate). It is specified in the engine-neutral graphics protocol (the renderer and window interfaces the client talks to), and each graphics framework behind that protocol (today `sfml_engine`) implements it its own way to meet the spec. The client never calls a backend's own API for it. The same holds for the rest of the display model in HH-0114 (window modes, resolution and refresh lists, apply).
- Hook: B1 (`.claude/hooks/backend_guard.py`, log-only) flags SFML use added to `sources/client/`; see `.claude/hooks/RULES.md`.
- Recorded in: HH-0114 (system menu and display overhaul), HH-0117 (display model).

## d-063 Tile drawing is batched to under 1 ms a frame

- Date: 2026-11-27.
- Quote: "We should batch draw calls to get it below 1ms" (about the measured 6.45 ms tile loop, one draw call per tile, ~700 a frame).
- Decided: the map tile stage is batched through the graphics protocol and must take under 1 ms per frame, measured with frame_trace.
- Recorded in: HH-0239 (cycle C4).

## d-066 The camera moves by sub-pixels: smooth over crisp while moving

- Date: 2026-11-27.
- Quote: "Smooth, keep it" (asked after trying the deployed C3 camera: is it smooth, and is moving at 1x too soft? The options were to keep the continuous sub-pixel shift, or to snap it to whole pixels for sharpness).
- Decided: the world is composited at the camera's sub-pixel offset at every scale. While moving, the scene may be slightly soft (measured about 11% lower edge strength at 1x) and the followed player up to 0.5 output px off whole pixels. At rest the offset is exactly 0 and frames are pixel-sharp. Do not snap the composite offset to the pixel grid.
- Recorded in: HH-0239 (C3, 600b83d1).

## d-142 Everything that can be batched is batched

- Date: 2026-12-02.
- Quote: "Absolutely, everything that can be batched should be batched" (on the HH-0618 survey: text into the UI batch). On the rest of the ranked list: rect fills and lines, "If you want to adopt SDL's lightning method then please do so - it's a more realistic version anyway"; the world sprite vertex queue (weather, effects, lights, inventory items), "Perfect lets do that"; shadows on shared pages drawn in a pre-pass, "Sounds good".
- Decided: every draw that can share a batch goes through one: UI text glyphs, rect fills and lines, world sprites (weather, effects, lights, items) through a vertex queue, and object shadows on shared pages drawn in a pre-pass that keeps their order against trees. Lightning may adopt SDL's method. Draw order and pixels must not change except where the lightning method is replaced.
- Recorded in: HH-0618 (G5).
