#pragma once

// tuning.h: the Debug animation tuning view (HH-0140 G4 S5, d-042), driven through the agent bridge's anim_tune
// command; the CControls panel over it is G4 S6. Debug builds only (DEF_CLAUDE_TESTING, d-027).
//
// One entity is held by object id. While held, its tile's animator plays the view's clip (an action and a facing) on
// the view's own clock, which runs at a chosen speed or stands paused, so a whole clip can be watched slowly or one
// frame picked (scrub: play from that frame, paused). The world is not slowed: the server and the action controller
// keep real time, and an action the server starts on the held entity is overridden on the next update.
// A held tile fires no frame events (an attack's would spawn effects from the tile's stale values) and skips the
// finish handling (a Dying preview must not turn the real entity into a corpse): at the end of the clip it loops or
// holds the last frame. The local player is never held: its controller keeps its own timeline (d-040).
// The animator measures time by differences, so it changes clocks only at a play(): taking the hold plays the view's
// clip, and the release plays stop before the real clock drives the tile again.
// A hold and a pending stop last only while their entity is there: object_frame_counter reports the end of each pass
// (end_pass), and an id it did not drive in that pass is let go, so an entity removed, replaced or lost with the map
// (forget(), from CMapData::init) never leaves its id to a later entity. A held id that comes back on another owner
// type is a new entity and is let go too.
// Header-only: one view for the process, used from the main thread only.
#include "claude_testing.h"

#ifdef DEF_CLAUDE_TESTING

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

#include "animation_data.h"
#include "animator.h"
#include "../tile.h"

namespace hb::client::animation
{

class tuning
{
public:
	static tuning& get()
	{
		static tuning view;
		return view;
	}

	/// <summary>Holds an entity (releasing the one held before) and plays action facing dir from frame 0</summary>
	/// <tags>animation tuning, anim_tune, hold</tags>
	void hold(uint16_t object_id, int action, hb::shared::direction::direction dir, double speed, bool loop)
	{
		if (object_id != m_object_id)
		{
			release();
			m_owner_type = -1;
		}
		// Held again before its stop played: it keeps the view's clock
		std::erase(m_released, object_id);
		m_object_id = object_id;
		m_action = action;
		m_dir = dir;
		m_speed = speed;
		m_loop = loop;
		m_paused = false;
		m_start_frame = 0;
		m_restart = true;
		m_has_clock = false;
		m_driven = false;
	}

	/// <summary>The held entity plays stop on the next pass and returns to the real clock</summary>
	/// <tags>animation tuning, anim_tune, hold</tags>
	void release()
	{
		if (m_object_id != 0 && std::find(m_released.begin(), m_released.end(), m_object_id) == m_released.end())
		{
			m_released.push_back(m_object_id);
		}
		m_object_id = 0;
	}

	/// <summary>Drops the hold and the pending stops without touching a tile: the map data was cleared</summary>
	/// <tags>animation tuning, map change</tags>
	void forget()
	{
		m_object_id = 0;
		m_released.clear();
		m_driven = false;
	}

	/// <summary>The end of an object_frame_counter pass: an id it did not drive is gone (removed, replaced or
	/// out of the view)</summary>
	/// <tags>animation tuning, object_frame_counter</tags>
	void end_pass()
	{
		m_released.clear();
		if (m_object_id != 0 && !m_seen)
		{
			m_object_id = 0;
		}
		m_driven = m_seen;
		m_seen = false;
	}

	void set_speed(double speed) { m_speed = speed; }
	void set_paused(bool paused) { m_paused = paused; }
	void set_loop(bool loop) { m_loop = loop; }

	/// <summary>Scrub: show frame, paused (unpausing plays on from it)</summary>
	/// <tags>animation tuning, scrub</tags>
	void seek(int frame)
	{
		m_start_frame = static_cast<int8_t>(frame);
		m_paused = true;
		m_restart = true;
	}

	/// <summary>Plays the clip again from the frame last asked for, after the clip library was reloaded</summary>
	/// <tags>animation tuning, clip reload</tags>
	void restart() { m_restart = true; }

	[[nodiscard]] uint16_t object_id() const { return m_object_id; }
	[[nodiscard]] int action() const { return m_action; }
	[[nodiscard]] hb::shared::direction::direction dir() const { return m_dir; }
	[[nodiscard]] double speed() const { return m_speed; }
	[[nodiscard]] bool paused() const { return m_paused; }
	[[nodiscard]] bool loop() const { return m_loop; }
	/// <summary>Whether object_frame_counter drove the held tile in its last pass</summary>
	[[nodiscard]] bool driven() const { return m_driven; }
	[[nodiscard]] int frame() const { return m_frame; }
	[[nodiscard]] int frame_ms() const { return m_frame_ms; }
	[[nodiscard]] double view_ms() const { return m_view_ms; }

	/// <summary>Called by object_frame_counter for each live tile before its own update. True when the tile
	/// is held and this played it: the caller then skips its frame events and finish handling.</summary>
	/// <tags>animation tuning, frame event</tags>
	bool drive(CTile& tile, uint32_t real_ms, const play_modifiers& modifiers)
	{
		if (const auto released = std::find(m_released.begin(), m_released.end(), tile.m_object_id); released != m_released.end())
		{
			tile.m_animation.play_idle();
			m_released.erase(released);
			return false;
		}
		if (m_object_id == 0 || tile.m_object_id != m_object_id)
		{
			return false;
		}
		if (m_owner_type < 0)
		{
			m_owner_type = tile.m_owner_type;
		}
		else if (tile.m_owner_type != m_owner_type)
		{
			// The id went to another entity: it plays its own clip
			m_object_id = 0;
			return false;
		}
		m_seen = true;

		if (m_has_clock && !m_paused)
		{
			m_view_ms += static_cast<double>(real_ms - m_last_real_ms) * m_speed;
		}
		m_has_clock = true;
		m_last_real_ms = real_ms;
		const uint32_t view = static_cast<uint32_t>(static_cast<int64_t>(std::floor(m_view_ms)));

		animator& animation = tile.m_animation;
		const int8_t last = static_cast<int8_t>(std::max<int16_t>(0, library::get().find(tile.m_owner_type, m_action).max_frame));
		if (m_restart || animation.m_action != m_action || animation.m_dir != m_dir)
		{
			// A scrub past the clip's end (or a reload that shortened it) shows its last frame
			animation.play(tile.m_owner_type, m_action, m_dir, std::min(m_start_frame, last));
			m_restart = false;
		}
		animation.update(view, modifiers);
		if (animation.is_finished())
		{
			// Past the last frame: from the start again, or the last frame held (one past it draws nothing of the clip)
			animation.play(tile.m_owner_type, m_action, m_dir, m_loop ? 0 : last);
			animation.update(view, modifiers);
		}
		m_frame = animation.m_current_frame;
		m_frame_ms = animation.frame_ms();
		return true;
	}

private:
	tuning() = default;

	uint16_t m_object_id = 0;
	short m_owner_type = -1;           // of the held entity, from its first pass; -1 before it
	std::vector<uint16_t> m_released;  // entities to play stop on this pass, then the real clock
	bool m_seen = false;               // the held entity was driven in this pass
	int m_action = 0;
	hb::shared::direction::direction m_dir = hb::shared::direction::direction{};
	double m_speed = 1.0;
	bool m_paused = false;
	bool m_loop = true;
	int8_t m_start_frame = 0;
	bool m_restart = false;
	bool m_has_clock = false;
	bool m_driven = false;
	uint32_t m_last_real_ms = 0;
	double m_view_ms = 0.0;
	int m_frame = 0;
	int m_frame_ms = 0;
};

} // namespace hb::client::animation

#endif
