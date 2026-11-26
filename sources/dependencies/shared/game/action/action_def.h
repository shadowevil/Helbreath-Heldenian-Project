// action_def.h: one row of gameplay timing per action (HH-0131, P0 of the action-system overhaul).
//
// This table is GAMEPLAY timing: the durations the client and server agree on. Client sprite
// presentation (PlayerAnim in client/player.h) is a separate client-side mapping that reads from
// these rows, so it can later be replaced by data (HH-0140) without touching this table.
//
// Rows are plain aggregates with no logic so they can later be loaded from data.
// NPC frame tables (client m_stFrame) are not covered here.

#pragma once

#include <array>
#include <cstdint>
#include "action_id.h"

namespace hb::shared::action
{

// When an action's effect lands, relative to its start.
namespace hit_timing
{
	enum type : uint8_t
	{
		instant = 0, // resolves when the request is accepted (all actions today)
	};
}

struct action_def
{
	int id;                       // hb::shared::action::Type value
	int16_t max_frame;            // last frame index; the action plays max_frame + 1 frames
	int16_t frame_time_ms;        // base ms per frame, before status modifiers
	bool loops;                   // animation repeats instead of ending
	bool moves;                   // crosses one tile while it plays
	hit_timing::type hit;         // when the effect lands
	// interruptible and blocking describe today's client behaviour; nothing reads them in P0.
	bool interruptible;           // taking damage cancels it (client game.cpp, Damage handler cancels Magic)
	bool blocking;                // the local player cannot turn in place while it plays (client game.cpp quick-turn guard)
	uint16_t post_action_hold_ms; // hold after the action ends before the next command; 0 in P0, P2 sets it
};

// Player action timings (all player types share them). Values are the client PlayerAnim literals they replaced
// (2026-11-26). The client also fills an unused copy in m_stFrame[1..6] (map_data.cpp:76-98) that disagrees on
// GetItem (150 ms there, 75 here); players never read it.
// Ids are sparse (Dying = 10, NullAction = 100): look rows up with find_def(), never index by id.
inline constexpr std::array<action_def, 11> action_defs = {{
	//  id                 max  ms   loops  moves  hit                   interrupt blocking hold
	{ Type::stop,          14,  60,  false, false, hit_timing::instant,  false,    false,   0 },
	{ Type::Move,           7,  70,  false, true,  hit_timing::instant,  false,    false,   0 },
	{ Type::Run,            7,  39,  false, true,  hit_timing::instant,  false,    false,   0 },
	{ Type::Attack,         7,  78,  false, false, hit_timing::instant,  false,    true,    0 },
	{ Type::Magic,         15,  88,  false, false, hit_timing::instant,  true,     true,    0 },
	{ Type::GetItem,        3,  75,  false, false, hit_timing::instant,  false,    true,    0 },
	{ Type::Damage,         7,  70,  false, false, hit_timing::instant,  false,    true,    0 }, // 3+4
	{ Type::DamageMove,     3,  50,  false, true,  hit_timing::instant,  false,    true,    0 },
	{ Type::AttackMove,    12,  78,  false, true,  hit_timing::instant,  false,    true,    0 },
	{ Type::Dying,         12,  80,  false, false, hit_timing::instant,  false,    false,   0 },
	// NullAction carries no animation of its own: 0 frames, 0 ms. Consumers must not use this row as stop's
	// timing; the client maps NullAction to stop's row explicitly (PlayerAnim::from_action).
	{ Type::NullAction,     0,   0,  false, false, hit_timing::instant,  false,    false,   0 },
}};

// The row for an action id, or nullptr for an id with no row.
constexpr const action_def* find_def(int id)
{
	for (const action_def& row : action_defs)
	{
		if (row.id == id)
		{
			return &row;
		}
	}
	return nullptr;
}

// Base duration of one play of the action, before status modifiers.
constexpr uint32_t duration_ms(const action_def& row)
{
	return static_cast<uint32_t>(row.max_frame + 1) * static_cast<uint32_t>(row.frame_time_ms);
}

// Same, by id, at compile time only; an id with no row fails to compile.
consteval uint32_t duration_ms(int id)
{
	return duration_ms(*find_def(id));
}

// ----------------------------------------------------------------------------
// Regression checks: each row must equal the literal it replaced (client PlayerAnim, 2026-11-26).
// ----------------------------------------------------------------------------
namespace action_def_checks
{
	constexpr bool row_is(int id, int max_frame, int frame_time_ms)
	{
		const action_def* row = find_def(id);
		return row != nullptr && row->max_frame == max_frame && row->frame_time_ms == frame_time_ms && !row->loops;
	}
}

static_assert(action_def_checks::row_is(Type::stop,       14, 60));
static_assert(action_def_checks::row_is(Type::Move,        7, 70));
static_assert(action_def_checks::row_is(Type::Run,         7, 39));
static_assert(action_def_checks::row_is(Type::Attack,      7, 78));
static_assert(action_def_checks::row_is(Type::AttackMove, 12, 78));
static_assert(action_def_checks::row_is(Type::Magic,      15, 88));
static_assert(action_def_checks::row_is(Type::GetItem,     3, 75));
static_assert(action_def_checks::row_is(Type::Damage,      7, 70));
static_assert(action_def_checks::row_is(Type::DamageMove,  3, 50));
static_assert(action_def_checks::row_is(Type::Dying,      12, 80));
static_assert(find_def(-1) == nullptr);

} // namespace hb::shared::action
