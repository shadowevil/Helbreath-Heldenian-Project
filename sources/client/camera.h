// camera.h: Game camera/viewport management
//
// Handles smooth camera movement, tracking player position, and viewport calculations.
// The camera smoothly interpolates towards its target destination with deceleration.

#pragma once

#include <cstdint>
#include <cstdlib>
#include <cmath>

class CCamera
{
public:
    CCamera();

    void reset();

    /// <summary>Moves the camera position smoothly towards its destination; call once per frame.</summary>
    /// <tags>interpolation, per frame</tags>
    /// <param name="currentTime">Current game time in ms.</param>
    void update(uint32_t currentTime);

    /// <summary>Returns the camera's whole-pixel origin, floored.</summary>
    /// <tags>position, subpixel</tags>
    /// <remarks>The camera holds an exact (fractional) position (HH-0239 C3, Helbreath-SDL's camera). The origin is
    /// FLOORED so the remainder subpixel_x/y is one-signed in [0, 1): the world draws on whole pixels at get_x/get_y
    /// and the composite shifts it back by the remainder.</remarks>
    int get_x() const { return static_cast<int>(std::floor(m_position_x)); }
    int get_y() const { return static_cast<int>(std::floor(m_position_y)); }
    double subpixel_x() const { return m_position_x - std::floor(m_position_x); }
    double subpixel_y() const { return m_position_y - std::floor(m_position_y); }

    /// <summary>Returns how many whole units further on the content under a world-target point is, for picking.</summary>
    /// <tags>picking, subpixel, cursor</tags>
    /// <remarks>The composite draws the world subpixel_x/y left/up of the target, so the offset is the remainder rounded.</remarks>
    int pick_offset_x() const { return static_cast<int>(std::lround(subpixel_x())); }
    int pick_offset_y() const { return static_cast<int>(std::lround(subpixel_y())); }

    // Target destination in world pixels (its whole-pixel origin)
    int get_destination_x() const { return static_cast<int>(std::floor(m_destination_x)); }
    int get_destination_y() const { return static_cast<int>(std::floor(m_destination_y)); }

    /// <summary>Snaps the camera to a position at once, with no interpolation.</summary>
    /// <tags>position, snap</tags>
    void set_position(double x, double y);

    /// <summary>Sets the destination the camera moves to smoothly.</summary>
    /// <tags>destination</tags>
    void set_destination(int x, int y);

    /// <summary>Snaps both position and destination (teleport); both keep the fraction, so update() leaves it alone.</summary>
    /// <tags>snap, teleport</tags>
    void snap_to(double x, double y);

    void move_destination(int dx, int dy);

    /// <summary>Centres the camera on a tile.</summary>
    /// <tags>centre, tile</tags>
    /// <param name="viewCenterTileX">Centre offsets, typically VIEW_CENTER_TILE_X()/Y.</param>
    void center_on_tile(int tileX, int tileY, int viewCenterTileX, int viewCenterTileY);

    int world_to_screen_x(int worldX) const { return worldX - get_x(); }
    int world_to_screen_y(int worldY) const { return worldY - get_y(); }

    int screen_to_world_x(int screenX) const { return screenX + get_x(); }
    int screen_to_world_y(int screenY) const { return screenY + get_y(); }

    // Intensity decrements over time
    void set_shake(int degree) { m_shake_degree = degree; }

    int get_shake_degree() const { return m_shake_degree; }

    /// <summary>Applies the camera shake: a random whole-pixel jolt based on the current degree, which then decrements.</summary>
    /// <tags>shake, earthquake, effect</tags>
    /// <returns>True if a shake was applied.</returns>
    /// <remarks>The next frame's snap_to replaces the jolt.</remarks>
    bool apply_shake();

    /// <summary>Starts a camera shake sized by the distance of the cause, unless reduced motion is on.</summary>
    /// <tags>shake, effect, reduced motion</tags>
    /// <param name="dist">Distance in tiles from the effect; nearer is stronger.</param>
    /// <param name="mul">Optional strength multiplier, 0 for none.</param>
    void set_camera_shaking_effect(short dist, int mul = 0);

private:
    // Exact world pixels (fractional while following a moving player)
    double m_position_x;
    double m_position_y;

    // Fractional after snap_to
    double m_destination_x;
    double m_destination_y;

    uint32_t m_last_update_time;

    // Decrements each frame
    int m_shake_degree;
};
