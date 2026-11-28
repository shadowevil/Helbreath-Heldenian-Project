// camera.h: Game camera/viewport management
//
// Handles smooth camera movement, tracking player position, and viewport calculations.
// The camera smoothly interpolates towards its target destination with deceleration.
//
//////////////////////////////////////////////////////////////////////

#pragma once

#include <cstdint>
#include <cstdlib>
#include <cmath>

class CCamera
{
public:
    CCamera();

    // reset camera to initial state
    void reset();

    // update camera position (smooth interpolation towards destination)
    // Call this once per frame with current game time in milliseconds
    void update(uint32_t currentTime);

    //------------------------------------------------------------------
    // Position Accessors
    //------------------------------------------------------------------

    // The camera holds an exact (fractional) position (HH-0239 C3, Helbreath-SDL's camera). get_x/get_y are its
    // whole-pixel origin, FLOORED so the remainder subpixel_x/y is one-signed in [0, 1): the world draws on whole
    // pixels at get_x/get_y and the composite shifts it back by the remainder.
    int get_x() const { return static_cast<int>(std::floor(m_position_x)); }
    int get_y() const { return static_cast<int>(std::floor(m_position_y)); }
    double subpixel_x() const { return m_position_x - std::floor(m_position_x); }
    double subpixel_y() const { return m_position_y - std::floor(m_position_y); }
    // Picking: the composite draws the world subpixel_x/y left/up of the target, so the content under a world-target
    // point is this many whole units further on (the remainder rounded)
    int pick_offset_x() const { return static_cast<int>(std::lround(subpixel_x())); }
    int pick_offset_y() const { return static_cast<int>(std::lround(subpixel_y())); }

    // get target destination in world pixels (its whole-pixel origin)
    int get_destination_x() const { return static_cast<int>(std::floor(m_destination_x)); }
    int get_destination_y() const { return static_cast<int>(std::floor(m_destination_y)); }

    //------------------------------------------------------------------
    // Position Modifiers
    //------------------------------------------------------------------

    // Snap camera immediately to position (no interpolation)
    void set_position(double x, double y);

    // Set target destination (camera will smoothly move there)
    void set_destination(int x, int y);

    // Snap both position and destination (teleport); both keep the fraction, so update() leaves it alone
    void snap_to(double x, double y);

    // Move destination by delta (relative movement)
    void move_destination(int dx, int dy);

    //------------------------------------------------------------------
    // Utility Methods
    //------------------------------------------------------------------

    // Center camera on a tile position
    // viewCenterTileX/Y are the center offsets (typically VIEW_CENTER_TILE_X()/Y)
    void center_on_tile(int tileX, int tileY, int viewCenterTileX, int viewCenterTileY);

    // Convert world coordinates to screen coordinates
    int world_to_screen_x(int worldX) const { return worldX - get_x(); }
    int world_to_screen_y(int worldY) const { return worldY - get_y(); }

    // Convert screen coordinates to world coordinates
    int screen_to_world_x(int screenX) const { return screenX + get_x(); }
    int screen_to_world_y(int screenY) const { return screenY + get_y(); }

    //------------------------------------------------------------------
    // Camera Effects
    //------------------------------------------------------------------

    // Set shake intensity (will decrement over time)
    void set_shake(int degree) { m_shake_degree = degree; }

    // get current shake degree
    int get_shake_degree() const { return m_shake_degree; }

    // Apply and update camera shake effect: a random whole-pixel jolt based on the current degree, which then
    // decrements; the next frame's snap_to replaces it. Returns true if shake was applied.
    bool apply_shake();

private:
    // Current camera position in world pixels, exact (fractional while following a moving player)
    double m_position_x;
    double m_position_y;

    // Target destination in world pixels (fractional after snap_to)
    double m_destination_x;
    double m_destination_y;

    // Last update timestamp for delta time calculation
    uint32_t m_last_update_time;

    // Camera shake degree (decrements each frame)
    int m_shake_degree;
};
