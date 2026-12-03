// camera.cpp: Game camera/viewport management implementation

#include "camera.h"
#include "config_manager.h"

CCamera::CCamera()
{
    reset();
}

void CCamera::reset()
{
    m_position_x = 0;
    m_position_y = 0;
    m_destination_x = 0;
    m_destination_y = 0;
    m_last_update_time = 0;
    m_shake_degree = 0;
}

/// <summary>Moves the camera toward its destination with an exponential ease, snapping at once on the first frame,
/// after a gap over 0.5 s, or when the destination is more than 128 pixels away (teleport).</summary>
/// <tags>scroll, smoothing, teleport</tags>
/// <remarks>Steps are whole pixels, as before the camera kept a fraction; the camera snaps when the step rounds to
/// zero so it never stalls short of the destination.</remarks>
void CCamera::update(uint32_t currentTime)
{
    const double dx = m_destination_x - m_position_x;
    const double dy = m_destination_y - m_position_y;

    if (dx == 0.0 && dy == 0.0)
    {
        m_last_update_time = currentTime;
        return;
    }

    float dt = (currentTime - m_last_update_time) * 0.001f;
    m_last_update_time = currentTime;

    if (dt <= 0.0f || dt > 0.5f)
    {
        m_position_x = m_destination_x;
        m_position_y = m_destination_y;
        return;
    }

    if (std::abs(dx) > 128.0 || std::abs(dy) > 128.0)
    {
        m_position_x = m_destination_x;
        m_position_y = m_destination_y;
        return;
    }

    constexpr float SMOOTH_SPEED = 18.0f;
    float t = 1.0f - expf(-SMOOTH_SPEED * dt);

    const double moveX = std::trunc(dx * t);
    const double moveY = std::trunc(dy * t);

    if (moveX == 0.0 && moveY == 0.0)
    {
        m_position_x = m_destination_x;
        m_position_y = m_destination_y;
    }
    else
    {
        m_position_x += moveX;
        m_position_y += moveY;
    }
}

void CCamera::set_position(double x, double y)
{
    m_position_x = x;
    m_position_y = y;
}

void CCamera::set_destination(int x, int y)
{
    m_destination_x = x;
    m_destination_y = y;
}

void CCamera::snap_to(double x, double y)
{
    m_position_x = x;
    m_position_y = y;
    m_destination_x = x;
    m_destination_y = y;
    m_last_update_time = 0;
}

void CCamera::move_destination(int dx, int dy)
{
    m_destination_x += dx;
    m_destination_y += dy;
}

void CCamera::center_on_tile(int tileX, int tileY, int viewCenterTileX, int viewCenterTileY)
{
    int x = (tileX - viewCenterTileX) * 32;
    int y = (tileY - (viewCenterTileY + 1)) * 32;
    snap_to(x, y);
}

bool CCamera::apply_shake()
{
    if (m_shake_degree > 0)
    {
        m_position_x += m_shake_degree - (rand() % (m_shake_degree * 2));
        m_position_y += m_shake_degree - (rand() % (m_shake_degree * 2));
        m_shake_degree--;
        return true;
    }
    return false;
}

void CCamera::set_camera_shaking_effect(short dist, int mul)
{
	if (config_manager::get().is_reduced_motion_enabled()) return;

	int degree = 5 - dist;
	if (degree <= 0) degree = 0;
	degree *= 2;

	if (mul != 0) degree *= mul;

	if (degree <= 2) return;

	set_shake(degree);
}
