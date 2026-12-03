// animator.cpp: the time-based animation player (HH-0140).

#include "animator.h"

#include "animation_data.h"
#include "action_id.h"
#include "game/action/action_def.h"
#include "game/action/action_timing.h"

namespace hb::client::animation
{

namespace Type = hb::shared::action::Type;

void animator::reset()
{
	*this = animator{};
}

bool animator::play(short owner_type, int action, hb::shared::direction::direction dir, int8_t start_frame,
	interrupt::type rule)
{
	m_owner_type = owner_type;
	m_dir = dir;
	if (rule == interrupt::if_idle)
	{
		// m_max_frame is 0 only before the first clip on this tile (or for a clip of one frame).
		if (m_max_frame != 0)
		{
			return false;
		}
		action = Type::stop;
		start_frame = 0;
	}

	const library& clips = library::get();
	const clip& next = clips.find(owner_type, action);
	m_action = static_cast<int8_t>(action);
	m_max_frame = next.max_frame;
	m_loop = next.loop;
	m_current_frame = start_frame;
	m_previous_frame = -1;
	m_frames_advanced = 0;
	m_finished = false;
	// The grace follows the clip that plays: a player action without a clip plays stop, which does not hold.
	const hb::shared::action::action_def* row = hb::shared::action::find_def(clips.resolve(owner_type, action));
	m_holds_last_frame = !m_loop && row != nullptr && row->moves;
	m_holding = false;
	m_frame_ms = next.frame_ms;
	m_started = false;
	m_frame_elapsed_ms = 0;
	return true;
}

void animator::play_idle()
{
	play(m_owner_type, Type::stop, m_dir);
}

bool animator::update(uint32_t now, const play_modifiers& modifiers)
{
	m_previous_frame = m_current_frame;
	m_frames_advanced = 0;
	if (m_finished)
	{
		return false;
	}

	const library& clips = library::get();
	m_frame_ms = static_cast<int16_t>(hb::shared::action::animation_frame_time_ms(m_action,
		clips.find(m_owner_type, m_action).frame_ms,
		modifiers.attack_delay, modifiers.magic_mastered, modifiers.frozen));

	// The clock starts on the first update, as in 3.82: a tile outside the processed window does not run its clip.
	const uint32_t elapsed = m_started ? now - m_last_update_ms : 0;
	m_started = true;
	m_last_update_ms = now;
	m_last_elapsed_ms = elapsed;
	if (m_frame_ms <= 0)
	{
		return false;
	}

	const uint32_t frame_ms = static_cast<uint32_t>(m_frame_ms);
	m_frame_elapsed_ms += elapsed;
	if (m_loop)
	{
		// Whole cycles change nothing; keep the phase so the loop below stays short (crossed() cannot see them).
		const uint32_t cycle_ms = frame_ms * static_cast<uint32_t>(m_max_frame + 1);
		if (m_frame_elapsed_ms >= cycle_ms)
		{
			m_frame_elapsed_ms %= cycle_ms;
		}
	}
	while (m_frame_elapsed_ms >= frame_ms)
	{
		m_frame_elapsed_ms -= frame_ms;
		if (m_current_frame < m_max_frame)
		{
			m_current_frame++;
		}
		else if (m_loop)
		{
			m_current_frame = 0;
		}
		else if (m_holds_last_frame && !m_holding)
		{
			// A moving clip stays on its last frame one more frame time, so the next step, landing within it, continues
			// the walk without a stop frame in between.
			m_holding = true;
			continue;
		}
		else
		{
			// One past the last frame, as in 3.82, so a per-frame switch on the last frame does not fire twice.
			m_current_frame = static_cast<int8_t>(m_max_frame + 1);
			m_finished = true;
			m_frame_elapsed_ms = 0;
			m_frames_advanced++;
			break;
		}
		m_frames_advanced++;
	}
	return m_frames_advanced > 0;
}

/// <summary>Whether the last update crossed the frame. On a looping clip update() drops whole cycles
/// before counting, so a cycle's worth of frames is never reported as crossed: a frame event on a
/// looping clip can be skipped when one update spans more than a cycle.</summary>
/// <tags>frame event, loop</tags>
/// <remarks>No clip loops today; revisit this (count the dropped cycles) before one does.</remarks>
bool animator::crossed(int frame) const
{
	if (m_frames_advanced == 0)
	{
		return false;
	}
	if (!m_loop)
	{
		return frame > m_previous_frame && frame <= m_previous_frame + m_frames_advanced;
	}
	const int length = m_max_frame + 1;
	if (frame < 0 || frame >= length)
	{
		return false;
	}
	if (m_frames_advanced >= length)
	{
		return true;
	}
	const int steps = (frame - m_previous_frame + length) % length; // steps from the previous frame to this one
	return steps >= 1 && steps <= m_frames_advanced;
}

} // namespace hb::client::animation
