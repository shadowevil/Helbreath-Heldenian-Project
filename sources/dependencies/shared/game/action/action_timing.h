// action_timing.h: status modifiers on action timing (haste, frozen, attack delay) - the one home for them.
//
// One duration per action (HH-0133, P2), action_duration_ms, read by the client unlock, the tile slide and the
// server's honest minimum alike:
//   - every action: all its frames at the per-frame animation time (animation_frame_time_ms, the 3.82 formula);
//   - Move and Run: the shorter of that and the whole base duration scaled x0.7 haste / x1.25 frozen, which is what
//     the client played until P2 (a hasted walk 392 ms, not 432), so walking feels as it did (d-040).
// slide_duration_ms is that same shorter-of rule for every moving action's tile slide (the dash and the knockback too).
// effective_swing_time_ms, the swing time of the attack-rate checks, equals action_duration_ms for Attack (checked
// below).

#pragma once

#include <cstdint>
#include "action_id.h"
#include "action_def.h"
#include "balance_constants.h"
#include "shared_calculations.h"

namespace hb::shared::action
{

// With Quick Actions the client unlocks a step this share into its slide, so the next one is sent before the slide
// ends; the server's honest minimum for a step is this share of its duration.
constexpr uint32_t quick_chain_percent = 95;

// Frame-time change for Magic when the local player has 100 magic mastery.
constexpr int magic_mastery_frame_delay_ms = -17;

// Per-frame animation time. Every input is a parameter because NPCs pass their own m_stFrame times and the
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

// All of an action's frames at animation_frame_time_ms. 0 for an id with no row.
constexpr uint32_t frames_duration_ms(int action, int attack_delay, bool magic_mastered, bool frozen, bool haste)
{
	const action_def* row = find_def(action);
	const action_def* run = find_def(Type::Run);
	if (row == nullptr || run == nullptr)
	{
		return 0;
	}
	const int frame_ms = animation_frame_time_ms(action, row->frame_time_ms, run->frame_time_ms, attack_delay,
		magic_mastered, frozen, haste);
	return static_cast<uint32_t>(frame_ms > 0 ? frame_ms : 0) * static_cast<uint32_t>(row->max_frame + 1);
}

// Tile-crossing time of a moving action (Move, Run, DamageMove, AttackMove): the shorter of its frames (without
// attack delay) and its base duration scaled x0.7 haste / x1.25 frozen, truncating after each step as the client did
// before P2. An action that does not move: its frames. 0 for an id with no row.
constexpr uint32_t slide_duration_ms(int action, bool frozen, bool haste)
{
	const uint32_t frames_ms = frames_duration_ms(action, 0, false, frozen, haste);
	const action_def* row = find_def(action);
	if (row == nullptr || !row->moves)
	{
		return frames_ms;
	}
	uint32_t scaled_ms = duration_ms(*row);
	if (haste)
	{
		scaled_ms = static_cast<uint32_t>(scaled_ms * 0.7f);
	}
	if (frozen)
	{
		scaled_ms = static_cast<uint32_t>(scaled_ms * 1.25f);
	}
	return scaled_ms < frames_ms ? scaled_ms : frames_ms;
}

// How long one play of a player action takes with status modifiers (see the top of the file): the lock, the server's
// honest minimum and, for Move and Run, the slide. 0 for an id with no row.
constexpr uint32_t action_duration_ms(int action, int attack_delay, bool magic_mastered, bool frozen, bool haste)
{
	if (action == Type::Move || action == Type::Run)
	{
		return slide_duration_ms(action, frozen, haste);
	}
	return frames_duration_ms(action, attack_delay, magic_mastered, frozen, haste);
}

// Status part of the expected swing time: the frozen and haste terms over swing_frames frames.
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

// Expected swing duration for the attack-rate checks. Note: uses swing_frames (8) for AttackMove too,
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

// Frame time: attack frame 78 + delay*12, frozen +19, haste -16.
static_assert(animation_frame_time_ms(Type::Attack, 78, 39, 2, false, false, false) == 102);
static_assert(animation_frame_time_ms(Type::Attack, 78, 39, 0, false, true, true) == 81);
static_assert(animation_frame_time_ms(Type::Magic, 88, 39, 5, true, false, false) == 71);
static_assert(animation_frame_time_ms(Type::Move, 70, 39, 5, true, false, false) == 70);

// Walk 560 -> haste 392, frozen 696, both 490; run 312 -> haste 184, frozen 384, both 256 (pre-P2 play within 4 ms).
static_assert(action_duration_ms(Type::Move, 0, false, false, false) == 560);
static_assert(action_duration_ms(Type::Move, 0, false, false, true) == 392);
static_assert(action_duration_ms(Type::Move, 0, false, true, false) == 696);
static_assert(action_duration_ms(Type::Move, 0, false, true, true) == 490);
static_assert(action_duration_ms(Type::Run, 0, false, false, false) == 312);
static_assert(action_duration_ms(Type::Run, 0, false, false, true) == 184);
static_assert(action_duration_ms(Type::Run, 0, false, true, false) == 384);
static_assert(action_duration_ms(Type::Run, 0, false, true, true) == 256);
static_assert(action_duration_ms(Type::DamageMove, 0, false, false, false) == 200);

// Slides of the other moving actions, pre-P2 within 6 ms: dash 1014 -> haste 709, frozen 1261, both 886;
// knockback 200 -> haste 136. The dash's lock stays its frames with attack delay (1014 at delay 0).
static_assert(slide_duration_ms(Type::AttackMove, false, false) == 1014);
static_assert(slide_duration_ms(Type::AttackMove, false, true) == 709);
static_assert(slide_duration_ms(Type::AttackMove, true, false) == 1261);
static_assert(slide_duration_ms(Type::AttackMove, true, true) == 886);
static_assert(slide_duration_ms(Type::DamageMove, false, true) == 136);
static_assert(slide_duration_ms(Type::Move, true, true) == action_duration_ms(Type::Move, 0, false, true, true));
static_assert(action_duration_ms(Type::AttackMove, 3, false, false, true) == 13 * (78 + 36 - 16));
static_assert(action_duration_ms(-1, 0, false, false, false) == 0);

// The swing time equals the Attack duration for every status combination.
namespace action_timing_checks
{
	constexpr bool swing_matches_animation(int attack_delay, bool frozen, bool haste)
	{
		return action_duration_ms(Type::Attack, attack_delay, false, frozen, haste)
			== static_cast<uint32_t>(effective_swing_time_ms(attack_delay, frozen, haste));
	}
}
static_assert(action_timing_checks::swing_matches_animation(3, false, false));
static_assert(action_timing_checks::swing_matches_animation(3, true, false));
static_assert(action_timing_checks::swing_matches_animation(3, false, true));
static_assert(action_timing_checks::swing_matches_animation(3, true, true));

} // namespace hb::shared::action
