// action_def.h: one row of gameplay timing per action (HH-0131, P0 of the action-system overhaul), plus the shared
// rules both sides read by action (HH-0265): clip key, step kind, frame modifier, budget rule, burst, wire op and
// request shape.
//
// This table is GAMEPLAY timing: the durations the client and server agree on. Client sprite
// presentation is separate: the client's animation clips (client/animation/, loaded from
// contents/animations.json, HH-0140) start out equal to these rows and use them as the built-in
// player clips, but tuning the clips never touches this table.
//
// Rows are plain aggregates with no logic so they can later be loaded from data.
// NPC animation timing (the client's animation clips) is not covered here.

#pragma once

#include <array>
#include <cstdint>
#include <string_view>
#include "action_id.h"
#include "packet/packet_entity.h"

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

// The kind of step a player sends to cross a tile. Only steps take the slide as their duration (action_timing.h).
namespace step_kind
{
	enum type : uint8_t
	{
		none = 0, // not a step (DamageMove and AttackMove move, but are not steps)
		walk,
		run,
	};
}

// Which status term changes the per-frame time on top of the frozen term (animation_frame_time_ms).
namespace frame_mod_kind
{
	enum type : uint8_t
	{
		none = 0,
		attack_delay,  // + attack delay * balance::delay_per_frame
		magic_mastery, // + magic_mastery_frame_delay_ms when the local player has full magic mastery
	};
}

// How the server's honest minimum is counted (honest_minimum_ms).
namespace budget_kind
{
	enum type : uint8_t
	{
		none = 0,   // not budgeted
		step_chain, // quick_chain_percent of the step's duration
		swing8,     // the 8-frame swing time, whatever the animation's length (AttackMove plays 13)
		frames,     // the whole action
	};
}

// Which burst allowance the server's budget grants (action_state.h).
namespace burst_kind
{
	enum type : uint8_t
	{
		normal = 0, // burst_allowance_ms
		attack,     // the tighter attack_burst_allowance_ms
	};
}

// Which CommandMotion struct the request arrives as (packet_motion.h); the server reads the extra fields by it.
namespace request_shape_kind
{
	enum type : uint8_t
	{
		plain = 0, // PacketCommandMotionBase only
		attack,    // PacketCommandMotionAttack: target tile, attack type, target id
		magic,     // PacketCommandMotionMagic: the spell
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
	bool interruptible;           // taking damage cancels it (client action controller, server action_state)
	bool blocking;                // the local player cannot quick-turn while it plays (client action controller)
	uint16_t post_action_hold_ms; // after the action ends, movement (Move, Run) waits this long; other actions do not
	std::string_view name;        // the action's key in contents/animations.json; empty = not a clip key
	step_kind::type step;         // a step (Move, Run) or not
	frame_mod_kind::type frame_mod;
	budget_kind::type budget_rule;
	burst_kind::type burst;
	hb::net::entity_op::type wire_op; // the EntityUpdates op the action travels as
	request_shape_kind::type request_shape;
};

// The hold after a swing or a cast before the player may walk: keeps a step from cutting the end of the animation
// (HH-0133, user 2026-11-26). Attacks and casts never wait for it. The server does not check it: it only makes the
// client slower.
constexpr uint16_t post_action_move_hold_ms = 100;

// Player action timings (all player types share them). Values are the client literals they replaced (2026-11-26).
// The old client NPC table also held an unused player copy that disagreed on GetItem (150 ms there, 75 here); it was
// never read and is gone (HH-0140).
// Ids are sparse (Dying = 10, NullAction = 100): look rows up with find_def(), never index by id.
// Columns after hold: name, step, frame modifier, budget rule, burst allowance, wire op, request shape.
inline constexpr auto action_defs = []
{
	using hit_timing::instant;
	namespace step = step_kind;
	namespace fmod = frame_mod_kind;
	namespace budget = budget_kind;
	namespace burst = burst_kind;
	namespace op = hb::net::entity_op;
	namespace shape = request_shape_kind;
	constexpr uint16_t hold = post_action_move_hold_ms;
	return std::to_array<action_def>({
		//  id               max  ms  loops  moves  hit      intr   block  hold  name           step        frame mod           budget              burst          wire op          request
		{ Type::stop,        14, 60, false, false, instant, false, false, 0,    "stop",        step::none, fmod::none,          budget::none,       burst::normal, op::stop,        shape::plain },
		{ Type::Move,         7, 70, false, true,  instant, false, false, 0,    "move",        step::walk, fmod::none,          budget::step_chain, burst::normal, op::move,        shape::plain },
		{ Type::Run,          7, 39, false, true,  instant, false, false, 0,    "run",         step::run,  fmod::none,          budget::step_chain, burst::normal, op::run,         shape::plain },
		{ Type::Attack,       7, 78, false, false, instant, false, true,  hold, "attack",      step::none, fmod::attack_delay,  budget::swing8,     burst::attack, op::attack,      shape::attack },
		{ Type::Magic,       15, 88, false, false, instant, true,  true,  hold, "magic",       step::none, fmod::magic_mastery, budget::frames,     burst::normal, op::magic,       shape::magic },
		{ Type::GetItem,      3, 75, false, false, instant, false, true,  0,    "get_item",    step::none, fmod::none,          budget::frames,     burst::normal, op::get_item,    shape::plain },
		{ Type::Damage,       7, 70, false, false, instant, false, true,  0,    "damage",      step::none, fmod::none,          budget::none,       burst::normal, op::damage,      shape::plain }, // 3+4
		{ Type::DamageMove,   3, 50, false, true,  instant, false, true,  0,    "damage_move", step::none, fmod::none,          budget::none,       burst::normal, op::damage_move, shape::plain },
		{ Type::AttackMove,  12, 78, false, true,  instant, false, true,  hold, "attack_move", step::none, fmod::attack_delay,  budget::swing8,     burst::attack, op::attack_move, shape::attack },
		{ Type::Dying,       12, 80, false, false, instant, false, false, 0,    "dying",       step::none, fmod::none,          budget::none,       burst::normal, op::dying,       shape::plain },
		// NullAction carries no animation of its own: 0 frames, 0 ms, and no clip key. Consumers must not use this row
		// as stop's timing; the client plays stop for a player action with no clip (hb::client::animation::library::find).
		// On the wire it is the idle state with the whole body.
		{ Type::NullAction,   0,  0, false, false, instant, false, false, 0,    "",            step::none, fmod::none,          budget::none,       burst::normal, op::state,       shape::plain },
	});
}();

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

// The row an EntityUpdates op stands for, or nullptr for an op with no action (appear, leave). Each op has at most
// one row (checked below).
constexpr const action_def* find_def_by_wire_op(hb::net::entity_op::type op)
{
	for (const action_def& row : action_defs)
	{
		if (row.wire_op == op)
		{
			return &row;
		}
	}
	return nullptr;
}

// The row whose clip key is this name, or nullptr; an empty name matches no row.
constexpr const action_def* find_def_by_name(std::string_view name)
{
	if (name.empty())
	{
		return nullptr;
	}
	for (const action_def& row : action_defs)
	{
		if (row.name == name)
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
// Regression checks: each row must equal the client literal it replaced (2026-11-26).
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

// The shared columns (HH-0265 C2), each pinned to the switch or literal it replaced (2026-11-28): the names are the
// old animations.json keys, wire_op the old server op_for / client action_of maps, and frame_mod, budget_rule and
// burst the cases of the old animation_frame_time_ms, honest_minimum_ms and burst_allowance_for switches.
// C7 shrinks TotalAction to this count; change the size check then.
static_assert(action_defs.size() == 11);

namespace action_def_checks
{
	constexpr bool columns_are(int id, std::string_view name, step_kind::type step, frame_mod_kind::type frame_mod,
		budget_kind::type budget_rule, burst_kind::type burst, hb::net::entity_op::type wire_op,
		request_shape_kind::type request_shape)
	{
		const action_def* row = find_def(id);
		return row != nullptr && row->name == name && row->step == step && row->frame_mod == frame_mod &&
			row->budget_rule == budget_rule && row->burst == burst && row->wire_op == wire_op &&
			row->request_shape == request_shape;
	}

	// The reverse map is well defined only while every op has at most one row.
	constexpr bool wire_ops_unique()
	{
		for (const action_def& row : action_defs)
		{
			if (find_def_by_wire_op(row.wire_op) != &row)
			{
				return false;
			}
		}
		return true;
	}

	constexpr bool op_maps_to(hb::net::entity_op::type op, int id)
	{
		const action_def* row = find_def_by_wire_op(op);
		return row != nullptr && row->id == id;
	}

	constexpr bool name_maps_to(std::string_view name, int id)
	{
		const action_def* row = find_def_by_name(name);
		return row != nullptr && row->id == id;
	}
}

namespace action_def_checks::pins
{
	namespace step = step_kind;
	namespace fmod = frame_mod_kind;
	namespace budget = budget_kind;
	namespace burst = burst_kind;
	namespace op = hb::net::entity_op;
	namespace shape = request_shape_kind;

	// request_shape (HH-0265 C3): the old server client_motion_handler parse, Attack and AttackMove read the attack
	// struct, Magic the magic struct, everything else the base.
	static_assert(columns_are(Type::stop,       "stop",        step::none, fmod::none,          budget::none,       burst::normal, op::stop,        shape::plain));
	static_assert(columns_are(Type::Move,       "move",        step::walk, fmod::none,          budget::step_chain, burst::normal, op::move,        shape::plain));
	static_assert(columns_are(Type::Run,        "run",         step::run,  fmod::none,          budget::step_chain, burst::normal, op::run,         shape::plain));
	static_assert(columns_are(Type::Attack,     "attack",      step::none, fmod::attack_delay,  budget::swing8,     burst::attack, op::attack,      shape::attack));
	static_assert(columns_are(Type::Magic,      "magic",       step::none, fmod::magic_mastery, budget::frames,     burst::normal, op::magic,       shape::magic));
	static_assert(columns_are(Type::GetItem,    "get_item",    step::none, fmod::none,          budget::frames,     burst::normal, op::get_item,    shape::plain));
	static_assert(columns_are(Type::Damage,     "damage",      step::none, fmod::none,          budget::none,       burst::normal, op::damage,      shape::plain));
	static_assert(columns_are(Type::DamageMove, "damage_move", step::none, fmod::none,          budget::none,       burst::normal, op::damage_move, shape::plain));
	static_assert(columns_are(Type::AttackMove, "attack_move", step::none, fmod::attack_delay,  budget::swing8,     burst::attack, op::attack_move, shape::attack));
	static_assert(columns_are(Type::Dying,      "dying",       step::none, fmod::none,          budget::none,       burst::normal, op::dying,       shape::plain));
	static_assert(columns_are(Type::NullAction, "",            step::none, fmod::none,          budget::none,       burst::normal, op::state,       shape::plain));

	// Client action_of: every op with an action maps back to it; appear, leave and count have no row.
	static_assert(wire_ops_unique());
	static_assert(op_maps_to(op::stop, Type::stop));
	static_assert(op_maps_to(op::move, Type::Move));
	static_assert(op_maps_to(op::run, Type::Run));
	static_assert(op_maps_to(op::attack, Type::Attack));
	static_assert(op_maps_to(op::magic, Type::Magic));
	static_assert(op_maps_to(op::get_item, Type::GetItem));
	static_assert(op_maps_to(op::damage, Type::Damage));
	static_assert(op_maps_to(op::damage_move, Type::DamageMove));
	static_assert(op_maps_to(op::attack_move, Type::AttackMove));
	static_assert(op_maps_to(op::dying, Type::Dying));
	static_assert(op_maps_to(op::state, Type::NullAction));
	static_assert(find_def_by_wire_op(op::appear) == nullptr);
	static_assert(find_def_by_wire_op(op::leave) == nullptr);
	static_assert(find_def_by_wire_op(op::count) == nullptr);

	// animations.json keys: the ten old keys, and NullAction is not one (an empty or unknown key matches no row).
	static_assert(name_maps_to("stop", Type::stop));
	static_assert(name_maps_to("move", Type::Move));
	static_assert(name_maps_to("run", Type::Run));
	static_assert(name_maps_to("attack", Type::Attack));
	static_assert(name_maps_to("magic", Type::Magic));
	static_assert(name_maps_to("get_item", Type::GetItem));
	static_assert(name_maps_to("damage", Type::Damage));
	static_assert(name_maps_to("damage_move", Type::DamageMove));
	static_assert(name_maps_to("attack_move", Type::AttackMove));
	static_assert(name_maps_to("dying", Type::Dying));
	static_assert(find_def_by_name("") == nullptr);
	static_assert(find_def_by_name("null_action") == nullptr);
}

} // namespace hb::shared::action
