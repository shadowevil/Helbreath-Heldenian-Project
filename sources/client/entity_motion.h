// entity_motion.h: Smooth entity movement interpolation system
//
// Separates animation frames (sprite selection) from movement position (interpolation)
// Provides smooth per-pixel movement at any framerate

#pragma once

#include <cstdint>
#include "direction_helpers.h"
#include "game/action/action_def.h"

using hb::shared::direction::direction;

//=============================================================================
// Movement Timing Constants
//=============================================================================
namespace MovementTiming {
    // Durations to cross a tile come from the shared table (game/action/action_timing.h, action_duration_ms).

    // Tile size in pixels (matches original offset range of ~30)
    constexpr int16_t TILE_SIZE = 32;
}

//=============================================================================
// EntityMotion - Interpolation state for a single entity
//=============================================================================
struct EntityMotion {
    bool m_is_moving = false;
    direction m_direction = direction{};  // 1-8 cardinal/ordinal directions

    float m_progress = 0.0f;         // 0.0 (start) to 1.0 (complete)

    uint32_t m_start_time = 0;       // When movement started (ms)
    uint32_t m_duration = 0;        // Total movement duration (ms)

    // Pixel offsets from the current tile centre. The start offset is where the entity came FROM; the target is
    // always (0, 0). Floats support seamless tile transitions with non-integer offsets.
    float m_start_offset_x = 0.0f;
    float m_start_offset_y = 0.0f;

    // Output, updated each frame.
    float m_current_offset_x = 0.0f;
    float m_current_offset_y = 0.0f;

    // Next movement, queued for seamless chaining (one slot).
    bool m_has_pending = false;
    direction m_pending_direction = direction{};
    uint32_t m_pending_duration = 0;

    /// <summary>Starts a slide into the current tile from the neighbour opposite dir, over duration ms.</summary>
    /// <tags>movement, interpolation, walk, slide</tags>
    /// <param name="dir">1=N, 2=NE, 3=E, 4=SE, 5=S, 6=SW, 7=W, 8=NW.</param>
    /// <param name="currentTime">Current game time in ms.</param>
    void start_move(direction dir, uint32_t currentTime, uint32_t duration);

    /// <summary>Starts a slide from a custom start offset, reaching the tile centre at end_time.</summary>
    /// <tags>movement, interpolation, chained step, seamless</tags>
    /// <param name="end_time">A chained step ends where the step timeline says, not a full duration after it was received.</param>
    /// <param name="offsetX">Start offset; may lie outside the normal [-32, 0] range for seamless transitions.</param>
    void start_move_with_offset(direction dir, uint32_t currentTime, uint32_t end_time, float offsetX, float offsetY);

    /// <summary>Slides from offset (off_x, off_y) to the tile centre over duration ms from now, with no direction.</summary>
    /// <tags>movement, reconcile, correction, glide</tags>
    /// <remarks>A correction to the server's tile (HH-0134 reconcile). A queued move is dropped. Direction 0 tells a
    /// step that chains from it to keep both axes of the offset (map_data.cpp start_tile_slide). Duration 0 is drawn
    /// at the centre at once.</remarks>
    void glide_from(float off_x, float off_y, uint32_t now, uint32_t duration);

    /// <summary>Queues a follow-up move for when the current one ends.</summary>
    /// <tags>movement, queue, chaining</tags>
    /// <remarks>Called when a move arrives while still interpolating.</remarks>
    void queue_move(direction dir, uint32_t duration);

    /// <summary>Advances the interpolation; call every frame.</summary>
    /// <tags>movement, interpolation, per frame</tags>
    /// <param name="currentTime">Current game time in ms.</param>
    /// <param name="fraction">The part of the next millisecond (the display clock's).</param>
    void update(uint32_t currentTime, float fraction = 0.0f);

    /// <summary>Stops moving at the current position, keeping the offset.</summary>
    /// <tags>movement, stop</tags>
    void stop();

    /// <summary>Hard snap back to the tile centre on a collision.</summary>
    /// <tags>movement, bump, collision</tags>
    /// <remarks>Preserves the classic jarring bump feel.</remarks>
    void bump();

    void reset();

    bool is_complete() const { return !m_is_moving && m_progress >= 1.0f; }
    bool is_moving() const { return m_is_moving; }
    bool has_pending() const { return m_has_pending; }

    /// <summary>Returns, through outX and outY, the pixel offset from the tile centre where a move in dir starts.</summary>
    /// <tags>movement, direction, offset</tags>
    /// <remarks>An entity moving in direction D came FROM the opposite direction.</remarks>
    static void get_direction_start_offset(direction dir, int16_t& outX, int16_t& outY);

    static uint32_t get_duration_for_action(int action, bool frozen = false);
};
