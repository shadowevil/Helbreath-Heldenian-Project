// animator.h: the time-based animation player of one entity (HH-0140, d-042).
//
// Plays the clips of animation_data.h. Time is in ms: each update adds the time since the previous one and crosses
// as many frames as fit at the current frame time, carrying the remainder, so playback speed does not depend on the
// update rate. The frame time is the clip's base time through the shared status rule
// (hb::shared::action::animation_frame_time_ms: attack delay, frozen, magic mastery), recomputed every update
// so a status change applies mid-action.
//
// Interrupt rules (3.82, kept as they were):
//   - a server action (interrupt::always) restarts at once, whatever is playing, Dying included;
//   - NullAction, Confirm and Reject (interrupt::if_idle) start stop only while m_max_frame is 0 (no clip set on this
//     tile yet);
//   - a finished action does not continue on its own: the caller turns Dying into a corpse, removes an entity outside
//     the view, or calls play_idle() for stop. stop is one-shot too and restarts the same way.
//
// New in HH-0140 (not a 3.82 rule): the move grace. A clip that moves (Move, Run, DamageMove, AttackMove: the shared
// table's moves column), keyed on the clip that plays rather than the action asked for, holds its last frame one more
// frame time before it finishes, so a next step that lands within that time continues without a stop frame.
//
// A plain value type: CTile holds one and is copied when the map shifts. It refers to its clip by owner type and
// action, never by pointer, so the clip library can be reloaded under it.

#pragma once

#include <cstdint>
#include "direction_helpers.h"

namespace hb::client::animation
{

// The status that scales the frame time, read on every update.
struct play_modifiers
{
	int attack_delay = 0;
	bool frozen = false;
	bool magic_mastered = false; // the local player's magic mastery is 100; applies to every entity (a 3.82 quirk)
};

namespace interrupt
{
	enum type : uint8_t
	{
		always,  // restart now
		if_idle, // start stop only while m_max_frame is 0
	};
}

class animator
{
public:
	// Read by the renderers and the per-frame effect switches. Written by the animator only.
	int8_t m_action = 0;
	hb::shared::direction::direction m_dir = hb::shared::direction::direction{};
	int8_t m_current_frame = 0;

	void reset();

	/// <summary>Asks to play owner_type's action from start_frame; its clock starts on the next update. The
	/// owner type and facing are recorded whatever the rule decides.</summary>
	/// <tags>interrupt rule</tags>
	/// <returns>True when the clip (re)started.</returns>
	bool play(short owner_type, int action, hb::shared::direction::direction dir, int8_t start_frame = 0,
		interrupt::type rule = interrupt::always);

	/// <summary>stop from frame 0 for the recorded owner type and facing, after a finished action.</summary>
	void play_idle();

	/// <summary>Advances by the time since the previous update; the first update after play() only starts the
	/// clock. True when it crossed at least one frame or finished.</summary>
	/// <tags>frame time</tags>
	/// <remarks>A finished clip is left one past its last frame (3.82).</remarks>
	bool update(uint32_t now, const play_modifiers& modifiers);

	[[nodiscard]] bool is_finished() const { return m_finished; }

	/// <summary>The frame time the last update used, after modifiers (can be 0 or negative: the clip does not
	/// advance).</summary>
	[[nodiscard]] int frame_ms() const { return m_frame_ms; }

	/// <summary>The frames the last update crossed run from previous_frame() + 1 for frames_advanced() steps,
	/// wrapping after the last frame when the clip loops; the finish step crosses the frame one past
	/// the last. Frame events fire on them.</summary>
	/// <tags>frame event</tags>
	[[nodiscard]] int8_t previous_frame() const { return m_previous_frame; }
	[[nodiscard]] int frames_advanced() const { return m_frames_advanced; }
	[[nodiscard]] bool crossed(int frame) const;

	/// <summary>The time the last update added (0 for the update that started the clock).</summary>
	[[nodiscard]] uint32_t last_elapsed_ms() const { return m_last_elapsed_ms; }

private:
	short m_owner_type = 0;
	int16_t m_max_frame = 0;  // of the clip at its start; 0 = no clip set (the if_idle rule)
	bool m_loop = false;
	bool m_finished = false;
	bool m_holds_last_frame = false; // a moving clip: one more frame time on the last frame before it finishes
	bool m_holding = false;          // that extra frame time is running
	bool m_started = false;   // the first update after play() starts the clock
	int8_t m_previous_frame = -1;
	uint8_t m_frames_advanced = 0;
	int16_t m_frame_ms = 0;
	uint32_t m_last_update_ms = 0;
	uint32_t m_last_elapsed_ms = 0;
	uint32_t m_frame_elapsed_ms = 0; // time spent on the current frame
};

} // namespace hb::client::animation
