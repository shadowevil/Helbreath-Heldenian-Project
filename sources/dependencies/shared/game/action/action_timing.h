// action_timing.h: status modifiers on action timing (haste, frozen, attack delay) - the one home for them.
//
// Three formulas exist today and are kept exactly as they were (ruling d-040: keep today's timings and feel):
//   A. motion_duration_ms        - tile-crossing interpolation (client entity_motion.cpp)
//   B. animation_frame_time_ms   - per-frame animation time (client map_data.cpp)
//   C. effective_swing_time_ms   - expected swing duration for the attack-rate checks (client and server)
// A DISAGREES with B for haste and frozen (A scales the whole duration by x0.7 / x1.25, B adds and subtracts
// per-frame constants), so a moving entity's interpolation and its animation finish at different times under
// those statuses. B and C agree for Attack (checked below). Unifying them changes feel: that is P2's decision.

#pragma once

#include <cstdint>
#include "action_id.h"
#include "action_def.h"
#include "balance_constants.h"
#include "shared_calculations.h"

namespace hb::shared::action
{

// Frame-time change for Magic when the local player has 100 magic mastery (B).
constexpr int magic_mastery_frame_delay_ms = -17;

// A. Tile-crossing interpolation time: haste x0.7, then frozen x1.25, truncating after each step.
constexpr uint32_t motion_duration_ms(uint32_t base_ms, bool haste, bool frozen)
{
	if (haste)
	{
		base_ms = static_cast<uint32_t>(base_ms * 0.7f);
	}
	if (frozen)
	{
		base_ms = static_cast<uint32_t>(base_ms * 1.25f);
	}
	return base_ms;
}

// B. Per-frame animation time. Every input is a parameter because NPCs pass their own m_stFrame times and the
// Magic mastery check uses the local player's mastery for every entity (an original-game quirk, kept).
constexpr int animation_frame_time_ms(int action, int base_frame_time, int run_frame_time, int attack_delay,
	bool magic_mastered, bool frozen, bool haste)
{
	int delay = 0;
	switch (action)
	{
	case Type::Attack:
	case Type::AttackMove:
		delay = attack_delay * balance::delay_per_frame;
		break;
	case Type::Magic:
		delay = magic_mastered ? magic_mastery_frame_delay_ms : 0;
		break;
	default:
		break;
	}
	if (frozen)
	{
		delay += base_frame_time >> 2;
	}
	if (haste)
	{
		delay -= static_cast<int>(run_frame_time / 2.3);
	}
	return base_frame_time + delay;
}

// C. Status part of the expected swing time: B's frozen and haste terms over swing_frames frames.
constexpr int swing_status_adjust_ms(bool frozen, bool haste)
{
	int adjust = 0;
	if (frozen)
	{
		adjust += balance::swing_frames * (balance::base_frame_time >> 2);
	}
	if (haste)
	{
		adjust -= balance::swing_frames * static_cast<int>(balance::run_frame_time / 2.3);
	}
	return adjust;
}

// C. Expected swing duration for the attack-rate checks. Note: uses swing_frames (8) for AttackMove too,
// although the AttackMove animation plays 13 frames.
constexpr int effective_swing_time_ms(int attack_delay, bool frozen, bool haste)
{
	return calc::swing_time(attack_delay) + swing_status_adjust_ms(frozen, haste);
}

// ----------------------------------------------------------------------------
// Regression checks (values as of 2026-11-26).
// ----------------------------------------------------------------------------
static_assert(balance::delay_per_frame == 12);
static_assert(balance::base_frame_time == find_def(Type::Attack)->frame_time_ms);
static_assert(balance::run_frame_time == find_def(Type::Run)->frame_time_ms);
static_assert(balance::swing_frames == find_def(Type::Attack)->max_frame + 1);

// A: walk 560 ms -> haste 392, frozen 700, both 490.
static_assert(motion_duration_ms(560, true, false) == 392);
static_assert(motion_duration_ms(560, false, true) == 700);
static_assert(motion_duration_ms(560, true, true) == 490);

// B: attack frame 78 + delay*12, frozen +19, haste -16.
static_assert(animation_frame_time_ms(Type::Attack, 78, 39, 2, false, false, false) == 102);
static_assert(animation_frame_time_ms(Type::Attack, 78, 39, 0, false, true, true) == 81);
static_assert(animation_frame_time_ms(Type::Magic, 88, 39, 5, true, false, false) == 71);
static_assert(animation_frame_time_ms(Type::Move, 70, 39, 5, true, false, false) == 70);

// B and C agree for Attack: swing_frames frames of B equal C for every status combination.
namespace action_timing_checks
{
	constexpr bool swing_matches_animation(int attack_delay, bool frozen, bool haste)
	{
		const int frames_of_b = balance::swing_frames
			* animation_frame_time_ms(Type::Attack, balance::base_frame_time, balance::run_frame_time, attack_delay, false, frozen, haste);
		return frames_of_b == effective_swing_time_ms(attack_delay, frozen, haste);
	}
}
static_assert(action_timing_checks::swing_matches_animation(3, false, false));
static_assert(action_timing_checks::swing_matches_animation(3, true, false));
static_assert(action_timing_checks::swing_matches_animation(3, false, true));
static_assert(action_timing_checks::swing_matches_animation(3, true, true));

} // namespace hb::shared::action
