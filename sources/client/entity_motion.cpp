// entity_motion.cpp: Smooth entity movement interpolation implementation

#include "entity_motion.h"
#include "action_id.h"
#include "game/action/action_def.h"
#include "game/action/action_timing.h"


using namespace hb::shared::action;
using namespace hb::shared::direction;

void EntityMotion::start_move(direction dir, uint32_t currentTime, uint32_t duration)
{
    m_direction = dir;
    m_start_time = currentTime;
    m_duration = duration;
    m_progress = 0.0f;
    m_is_moving = true;

    int16_t startX, startY;
    get_direction_start_offset(dir, startX, startY);
    m_start_offset_x = static_cast<float>(startX);
    m_start_offset_y = static_cast<float>(startY);

    m_current_offset_x = m_start_offset_x;
    m_current_offset_y = m_start_offset_y;
}

void EntityMotion::start_move_with_offset(direction dir, uint32_t currentTime, uint32_t end_time, float offsetX, float offsetY)
{
    m_direction = dir;
    m_start_time = currentTime;
    m_duration = end_time - currentTime;
    m_is_moving = true;

    m_start_offset_x = offsetX;
    m_start_offset_y = offsetY;

    m_progress = 0.0f;

    m_current_offset_x = offsetX;
    m_current_offset_y = offsetY;
}

void EntityMotion::glide_from(float off_x, float off_y, uint32_t now, uint32_t duration)
{
    if (duration == 0)
    {
        bump();
        return;
    }
    m_direction = direction{};
    m_start_time = now;
    m_duration = duration;
    m_progress = 0.0f;
    m_is_moving = true;
    m_start_offset_x = off_x;
    m_start_offset_y = off_y;
    m_current_offset_x = off_x;
    m_current_offset_y = off_y;
    m_has_pending = false;
}

void EntityMotion::queue_move(direction dir, uint32_t duration)
{
    m_has_pending = true;
    m_pending_direction = dir;
    m_pending_duration = duration;
}

void EntityMotion::update(uint32_t currentTime, float fraction)
{
    if (!m_is_moving) return;
    if (m_duration == 0) {
        stop();
        return;
    }

    // A step started this update can be a millisecond ahead of the render's time
    // (m_cur_time is read before the frame counter): that is 0 elapsed, not a wrapped one that ends the slide
    if (static_cast<int32_t>(currentTime - m_start_time) < 0) return;
    const uint32_t elapsed = currentTime - m_start_time;

    m_progress = (static_cast<float>(elapsed) + fraction) / static_cast<float>(m_duration);

    if (m_progress >= 1.0f) {
        if (m_has_pending) {
            // The next move starts where this one ends, so the overshoot carries into it
            // (exact even when the fraction rounds the progress up to 1 a millisecond early)
            direction pendDir = m_pending_direction;
            uint32_t pendDur = m_pending_duration;
            m_has_pending = false;
            start_move(pendDir, m_start_time + m_duration, pendDur);
            update(currentTime, fraction);
            return;
        }
        else {
            m_progress = 1.0f;
            m_is_moving = false;
            m_current_offset_x = 0.0f;
            m_current_offset_y = 0.0f;
            return;
        }
    }

    float invProgress = 1.0f - m_progress;
    m_current_offset_x = m_start_offset_x * invProgress;
    m_current_offset_y = m_start_offset_y * invProgress;
}

void EntityMotion::stop()
{
    m_is_moving = false;
}

void EntityMotion::bump()
{
    m_is_moving = false;
    m_progress = 0.0f;
    m_current_offset_x = 0.0f;
    m_current_offset_y = 0.0f;
    m_start_offset_x = 0.0f;
    m_start_offset_y = 0.0f;
    m_has_pending = false;
}

void EntityMotion::reset()
{
    m_is_moving = false;
    m_direction = direction{};
    m_progress = 0.0f;
    m_start_time = 0;
    m_duration = 0;
    m_start_offset_x = 0.0f;
    m_start_offset_y = 0.0f;
    m_current_offset_x = 0.0f;
    m_current_offset_y = 0.0f;
    m_has_pending = false;
    m_pending_direction = direction{};
    m_pending_duration = 0;
}

void EntityMotion::get_direction_start_offset(direction dir, int16_t& outX, int16_t& outY)
{
    constexpr int16_t T = MovementTiming::TILE_SIZE;

    switch (dir) {
        case north: // North - came from South
            outX = 0;
            outY = T;
            break;
        case northeast: // NorthEast - came from SouthWest
            outX = -T;
            outY = T;
            break;
        case east: // East - came from West
            outX = -T;
            outY = 0;
            break;
        case southeast: // SouthEast - came from NorthWest
            outX = -T;
            outY = -T;
            break;
        case south: // South - came from North
            outX = 0;
            outY = -T;
            break;
        case southwest: // SouthWest - came from NorthEast
            outX = T;
            outY = -T;
            break;
        case west: // West - came from East
            outX = T;
            outY = 0;
            break;
        case northwest: // NorthWest - came from SouthEast
            outX = T;
            outY = T;
            break;
        default:
            outX = 0;
            outY = 0;
            break;
    }
}

uint32_t EntityMotion::get_duration_for_action(int action, bool frozen)
{
    if (!crosses_tile(action))
    {
        action = Type::Move;
    }

    return hb::shared::action::slide_duration_ms(action, frozen);
}
