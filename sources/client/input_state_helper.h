#pragma once

#include "input_state.h"
#include "game_geometry.h"

namespace hb::client {

// The mouse in world-target units (UI units -> window -> world rect), unclamped: also the units of
// anything drawn inside push/pop_world_rect_view. Equals the UI mouse when the rects coincide.
hb::shared::geometry::GamePoint mouse_in_world_units();

// mouse_in_world_units() clamped to the logical area:
// for world picking (tiles, objects, edge scroll). Equals the UI mouse when the rects coincide.
hb::shared::geometry::GamePoint world_mouse();

/// <summary>True while the left or right mouse button is physically down, input suppression or not.</summary>
/// <tags>mouse button, suppression, held</tags>
bool mouse_button_held();

/// <summary>Fills a cc::input_state from the engine input: mouse, keyboard, modifier and text keys, and typed characters.</summary>
/// <tags>ccontrols, menu input</tags>
/// <remarks>Call once per frame in on_update() before m_controls.update().</remarks>
void fill_input_state(cc::input_state& input);

/// <summary>Ends a presented frame's wheel input: folds the engine's wheel delta into the running total that fill_input_state reports, then resets it.</summary>
/// <tags>mouse wheel, scrolling, frame skip</tags>
/// <remarks>The delta accumulates across the skipped frames before a presented one. CGame calls it once per presented frame, in place of reset_mouse_wheel_delta().</remarks>
void commit_mouse_wheel();

} // namespace hb::client
