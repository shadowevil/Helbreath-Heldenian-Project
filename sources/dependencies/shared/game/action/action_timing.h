// action_timing.h: status modifiers on action timing (frozen, attack delay) - the one home for them.
//
// One duration per action (HH-0133, P2), action_duration_ms, read by the client unlock, the tile slide and the
// server's honest minimum alike:
//   - every action: all its frames at the per-frame animation time (animation_frame_time_ms, the 3.82 formula);
//   - Move and Run: the shorter of that and the whole base duration scaled x1.25 frozen, which is what
//     the client played until P2, so walking feels as it did (d-040).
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

/// <summary>Per-frame animation time.</summary>
/// <tags>animation speed, attack delay, frozen</tags>
/// <remarks>Every input is a parameter because NPCs pass their own clip times and the Magic mastery check uses the local
/// player's mastery for every entity (an original-game quirk, kept). The action's frame_mod column picks the status
/// term; an id with no row gets only the frozen term.</remarks>
constexpr int animation_frame_time_ms(int action, int base_frame_time, int attack_delay,
	bool magic_mastered, bool frozen)
{
	const action_def* row = find_def(action);
	const frame_mod_kind::type frame_mod = row != nullptr ? row->frame_mod : frame_mod_kind::none;
	int delay = 0;
	switch (frame_mod)
	{
	case frame_mod_kind::attack_delay:
		delay = attack_delay * balance::delay_per_frame;
		break;
	case frame_mod_kind::magic_mastery:
		delay = magic_mastered ? magic_mastery_frame_delay_ms : 0;
		break;
	case frame_mod_kind::none:
		break;
	}
	if (frozen)
	{
		delay += base_frame_time >> 2;
	}
	return base_frame_time + delay;
}

/// <summary>All of an action's frames at animation_frame_time_ms.</summary>
/// <tags>attack delay, magic mastery, frozen</tags>
/// <remarks>0 for an id with no row.</remarks>
constexpr uint32_t frames_duration_ms(int action, int attack_delay, bool magic_mastered, bool frozen)
{
	const action_def* row = find_def(action);
	if (row == nullptr)
	{
		return 0;
	}
	const int frame_ms = animation_frame_time_ms(action, row->frame_time_ms, attack_delay,
		magic_mastered, frozen);
	return static_cast<uint32_t>(frame_ms > 0 ? frame_ms : 0) * static_cast<uint32_t>(row->max_frame + 1);
}

/// <summary>Tile-crossing time of a moving action (Move, Run, DamageMove, AttackMove): the shorter of its frames (without
/// attack delay) and its base duration scaled x1.25 frozen, truncating after each step as the client did before P2.</summary>
/// <tags>movement speed, tile slide, frozen</tags>
/// <remarks>An action that does not move: its frames. 0 for an id with no row.</remarks>
constexpr uint32_t slide_duration_ms(int action, bool frozen)
{
	const uint32_t frames_ms = frames_duration_ms(action, 0, false, frozen);
	const action_def* row = find_def(action);
	if (row == nullptr || !row->moves)
	{
		return frames_ms;
	}
	uint32_t scaled_ms = duration_ms(*row);
	if (frozen)
	{
		scaled_ms = static_cast<uint32_t>(scaled_ms * 1.25f);
	}
	return scaled_ms < frames_ms ? scaled_ms : frames_ms;
}

/// <summary>How long one play of a player action takes with status modifiers (see the top of the file): the lock, the server's
/// honest minimum and, for a step (Move, Run), the slide.</summary>
/// <tags>server rate check, anti-cheat, speed hack</tags>
/// <remarks>0 for an id with no row.</remarks>
constexpr uint32_t action_duration_ms(int action, int attack_delay, bool magic_mastered, bool frozen)
{
	const action_def* row = find_def(action);
	if (row != nullptr && row->step != step_kind::none)
	{
		return slide_duration_ms(action, frozen);
	}
	return frames_duration_ms(action, attack_delay, magic_mastered, frozen);
}

/// <summary>Status part of the expected swing time: the frozen term over swing_frames frames.</summary>
/// <tags>frozen, swing time, attack rate check</tags>
constexpr int swing_status_adjust_ms(bool frozen)
{
	int adjust = 0;
	if (frozen)
	{
		adjust += balance::swing_frames * (balance::base_frame_time >> 2);
	}
	return adjust;
}

/// <summary>Expected swing duration for the attack-rate checks.</summary>
/// <tags>attack rate, anti-cheat, speed hack, swing</tags>
/// <remarks>Note: uses swing_frames (8) for AttackMove too, although the AttackMove animation plays 13 frames.</remarks>
constexpr int effective_swing_time_ms(int attack_delay, bool frozen)
{
	return calc::swing_time(attack_delay) + swing_status_adjust_ms(frozen);
}

/// <summary>The shortest time an honest client waits after this action before it can send the next one, from the client action
/// controller (client/action/action_controller.cpp): the one rule the client lock and the server's budget read.</summary>
/// <tags>action pacing, speed hack check, input lock</tags>
/// <remarks>The action's budget_rule column picks the rule. 0 = not budgeted, and for an id with no row.</remarks>
constexpr uint32_t honest_minimum_ms(int action, int attack_delay, bool magic_mastered, bool frozen)
{
	const action_def* row = find_def(action);
	if (row == nullptr)
	{
		return 0;
	}
	switch (row->budget_rule)
	{
	case budget_kind::step_chain:
		// With Quick Actions the first step of a chain unlocks quick_chain_percent into its slide (the chain then
		// runs one full duration per step); without them at the slide's end.
		return action_duration_ms(action, attack_delay, magic_mastered, frozen) * quick_chain_percent / 100;
	case budget_kind::swing8:
	{
		// The client's swing floor; AttackMove's longer animation is not counted, as in 3.82.
		const int swing_ms = effective_swing_time_ms(attack_delay, frozen);
		return static_cast<uint32_t>(swing_ms > 0 ? swing_ms : 0);
	}
	case budget_kind::frames:
		return action_duration_ms(action, attack_delay, magic_mastered, frozen);
	case budget_kind::none:
		// stop is a turn in place (100 ms client floor, unchecked in 3.82); DamageMove is bounded by the
		// knockbacks the server sent.
		return 0;
	}
	return 0;
}

// ----------------------------------------------------------------------------
// Regression checks (values as of 2026-11-26).
// ----------------------------------------------------------------------------
static_assert(balance::delay_per_frame == 12);
static_assert(balance::base_frame_time == find_def(Type::Attack)->frame_time_ms);
static_assert(balance::swing_frames == find_def(Type::Attack)->max_frame + 1);

// Frame time: attack frame 78 + delay*12, frozen +19.
static_assert(animation_frame_time_ms(Type::Attack, 78, 2, false, false) == 102);
static_assert(animation_frame_time_ms(Type::Attack, 78, 0, false, true) == 97);
static_assert(animation_frame_time_ms(Type::Magic, 88, 5, true, false) == 71);
static_assert(animation_frame_time_ms(Type::Move, 70, 5, true, false) == 70);

// Walk 560 -> frozen 696; run 312 -> frozen 384 (pre-P2 play within 4 ms).
static_assert(action_duration_ms(Type::Move, 0, false, false) == 560);
static_assert(action_duration_ms(Type::Move, 0, false, true) == 696);
static_assert(action_duration_ms(Type::Run, 0, false, false) == 312);
static_assert(action_duration_ms(Type::Run, 0, false, true) == 384);
static_assert(action_duration_ms(Type::DamageMove, 0, false, false) == 200);

// Slides of the other moving actions, pre-P2 within 6 ms: dash 1014 -> frozen 1261.
// The dash's lock stays its frames with attack delay (1014 at delay 0).
static_assert(slide_duration_ms(Type::AttackMove, false) == 1014);
static_assert(slide_duration_ms(Type::AttackMove, true) == 1261);
static_assert(slide_duration_ms(Type::Move, true) == action_duration_ms(Type::Move, 0, false, true));
static_assert(action_duration_ms(Type::AttackMove, 3, false, false) == 13 * (78 + 36));
static_assert(action_duration_ms(-1, 0, false, false) == 0);

// The swing time equals the Attack duration for every status combination.
namespace action_timing_checks
{
	constexpr bool swing_matches_animation(int attack_delay, bool frozen)
	{
		return action_duration_ms(Type::Attack, attack_delay, false, frozen)
			== static_cast<uint32_t>(effective_swing_time_ms(attack_delay, frozen));
	}
}
static_assert(action_timing_checks::swing_matches_animation(3, false));
static_assert(action_timing_checks::swing_matches_animation(3, true));

// Magic and GetItem frames: Magic 16 frames x 88 ms (mastered -17, frozen +22), GetItem 4 frames x 75 ms (frozen +18).
static_assert(frames_duration_ms(Type::Magic, 0, false, false) == 16 * 88);  // 1408
static_assert(frames_duration_ms(Type::Magic, 0, true, false) == 16 * 71);   // 1136
static_assert(frames_duration_ms(Type::Magic, 0, false, true) == 16 * 110);  // 1760
static_assert(frames_duration_ms(Type::Magic, 0, true, true) == 16 * 93);    // 1488
static_assert(frames_duration_ms(Type::GetItem, 0, false, false) == 4 * 75); // 300
static_assert(frames_duration_ms(Type::GetItem, 0, false, true) == 4 * 93);  // 372

// Honest minimum. Move and Run: 95% of the duration (560 -> 532, frozen 696 -> 661; 312 -> 296, frozen 384 -> 364).
static_assert(honest_minimum_ms(Type::Move, 0, false, false) == 532);
static_assert(honest_minimum_ms(Type::Move, 0, false, true) == 661);
static_assert(honest_minimum_ms(Type::Run, 0, false, false) == 296);
static_assert(honest_minimum_ms(Type::Run, 0, false, true) == 364);
// Attack and AttackMove: the swing time 8 * (78 + 12 * delay), frozen + 8 * 19 = 152 (delay 0: 624, delay 5: 1104).
static_assert(honest_minimum_ms(Type::Attack, 0, false, false) == 624);
static_assert(honest_minimum_ms(Type::Attack, 5, false, false) == 1104);
static_assert(honest_minimum_ms(Type::Attack, 0, false, true) == 776);
static_assert(honest_minimum_ms(Type::Attack, 5, false, true) == 1256);
static_assert(honest_minimum_ms(Type::AttackMove, 0, false, false) == 624);
static_assert(honest_minimum_ms(Type::AttackMove, 5, false, false) == 1104);
static_assert(honest_minimum_ms(Type::AttackMove, 0, false, true) == 776);
static_assert(honest_minimum_ms(Type::AttackMove, 5, false, true) == 1256);
// Magic and GetItem: the whole action (attack delay does not touch them).
static_assert(honest_minimum_ms(Type::Magic, 0, false, false) == 1408);
static_assert(honest_minimum_ms(Type::Magic, 5, true, false) == 1136);
static_assert(honest_minimum_ms(Type::Magic, 0, false, true) == 1760);
static_assert(honest_minimum_ms(Type::Magic, 5, true, true) == 1488);
static_assert(honest_minimum_ms(Type::GetItem, 0, false, false) == 300);
static_assert(honest_minimum_ms(Type::GetItem, 5, false, true) == 372);
// Not budgeted.
static_assert(honest_minimum_ms(Type::stop, 5, true, true) == 0);
static_assert(honest_minimum_ms(Type::DamageMove, 5, true, true) == 0);
static_assert(honest_minimum_ms(Type::Damage, 5, true, true) == 0);
static_assert(honest_minimum_ms(Type::Dying, 5, true, true) == 0);
static_assert(honest_minimum_ms(Type::NullAction, 5, true, true) == 0);
static_assert(honest_minimum_ms(-1, 5, true, true) == 0);

// Frame time by frame_mod (HH-0265 C2), the old switch's results at base 78, attack delay 2, mastered, not frozen:
// Attack and AttackMove 78 + 24, Magic 78 - 17, every other action and an id with no row (NPC clips) 78; frozen
// adds 78 >> 2 = 19 to each.
static_assert(animation_frame_time_ms(Type::stop, 78, 2, true, false) == 78);
static_assert(animation_frame_time_ms(Type::Move, 78, 2, true, false) == 78);
static_assert(animation_frame_time_ms(Type::Run, 78, 2, true, false) == 78);
static_assert(animation_frame_time_ms(Type::Attack, 78, 2, true, false) == 102);
static_assert(animation_frame_time_ms(Type::Magic, 78, 2, true, false) == 61);
static_assert(animation_frame_time_ms(Type::Magic, 78, 2, false, false) == 78);
static_assert(animation_frame_time_ms(Type::GetItem, 78, 2, true, false) == 78);
static_assert(animation_frame_time_ms(Type::Damage, 78, 2, true, false) == 78);
static_assert(animation_frame_time_ms(Type::DamageMove, 78, 2, true, false) == 78);
static_assert(animation_frame_time_ms(Type::AttackMove, 78, 2, true, false) == 102);
static_assert(animation_frame_time_ms(Type::Dying, 78, 2, true, false) == 78);
static_assert(animation_frame_time_ms(Type::NullAction, 78, 2, true, false) == 78);
static_assert(animation_frame_time_ms(14, 78, 2, true, false) == 78);
static_assert(animation_frame_time_ms(14, 78, 2, true, true) == 97);
static_assert(animation_frame_time_ms(Type::AttackMove, 78, 2, true, true) == 121);

// Duration by step: only Move and Run take the slide; DamageMove and AttackMove move but take their frames.
static_assert(action_duration_ms(Type::AttackMove, 3, false, true) == 13 * (78 + 36 + 19)); // the slide is 1261

} // namespace hb::shared::action
