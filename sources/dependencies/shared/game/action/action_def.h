// action_def.h: one row of gameplay timing per action (HH-0131, P0 of the action-system overhaul), plus the shared
// rules both sides read by action (HH-0265): clip key, step kind, frame modifier, budget rule, burst, wire op,
// request shape, the client lock rule and whether an offset-id update places the entity by tile.
//
// This table is GAMEPLAY timing: the durations the client and server agree on. Client sprite
// presentation is separate: the client's animation clips (client/animation/, loaded from
// data/general/config/animations.json, HH-0140) start out equal to these rows and use them as the built-in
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

// How the client action controller locks the local player after sending the action (action_controller::begin). The
// server's budget (honest_minimum_ms) assumes these locks.
namespace lock_kind
{
	enum type : uint8_t
	{
		frames = 0,        // the whole action
		turn_floor,        // turn_floor_ms: a turn in place
		step_chain,        // the step's slide; with Quick Actions chained behind the last slide, unlocking early
		swing,             // the whole action, never before the swing time; a moving swing (AttackMove) also slides
		slide_then_frames, // the tile slide, and the lock the whole action (DamageMove)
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
	bool interruptible;           // taking damage cancels it (client controller, spell interrupt; server action_state)
	bool blocking;                // the local player cannot quick-turn while it plays (client action controller)
	uint16_t post_action_hold_ms; // after the action ends, movement (Move, Run) waits this long; other actions do not
	std::string_view name;        // the action's key in data/general/config/animations.json; empty = not a clip key
	step_kind::type step;         // a step (Move, Run) or not
	frame_mod_kind::type frame_mod;
	budget_kind::type budget_rule;
	burst_kind::type burst;
	hb::net::entity_op::type wire_op; // the EntityUpdates op the action travels as
	request_shape_kind::type request_shape;
	lock_kind::type lock_rule;
	// An offset-id update (EntityUpdates pos) of this action places the entity on the tile it names instead of stepping
	// it by dir (client map_data set_owner). Deliberately not the wire pos part: Damage is in, GetItem is out.
	bool places_by_tile;
};

// The hold after a swing or a cast before the player may walk: keeps a step from cutting the end of the animation
// (HH-0133, user 2026-11-26). Attacks and casts never wait for it. The server does not check it: it only makes the
// client slower.
constexpr uint16_t post_action_move_hold_ms = 100;

// Player action timings (all player types share them). Values are the client literals they replaced (2026-11-26).
// The old client NPC table also held an unused player copy that disagreed on GetItem (150 ms there, 75 here); it was
// never read and is gone (HH-0140).
// Ids are sparse (Dying = 10, NullAction = 100): look rows up with find_def(), never index by id.
// Columns after hold: name, step, frame modifier, budget rule, burst allowance, wire op, request shape, lock rule,
// places by tile.
inline constexpr auto action_defs = []
{
	using hit_timing::instant;
	namespace step = step_kind;
	namespace fmod = frame_mod_kind;
	namespace budget = budget_kind;
	namespace burst = burst_kind;
	namespace op = hb::net::entity_op;
	namespace shape = request_shape_kind;
	namespace lock = lock_kind;
	constexpr uint16_t hold = post_action_move_hold_ms;
	return std::to_array<action_def>({
		//  id               max  ms  loops  moves  hit      intr   block  hold  name           step        frame mod           budget              burst          wire op          request        lock                     by tile
		{ Type::stop,        14, 60, false, false, instant, false, false, 0,    "stop",        step::none, fmod::none,          budget::none,       burst::normal, op::stop,        shape::plain,  lock::turn_floor,        true },
		{ Type::Move,         7, 70, false, true,  instant, false, false, 0,    "move",        step::walk, fmod::none,          budget::step_chain, burst::normal, op::move,        shape::plain,  lock::step_chain,        true },
		{ Type::Run,          7, 39, false, true,  instant, false, false, 0,    "run",         step::run,  fmod::none,          budget::step_chain, burst::normal, op::run,         shape::plain,  lock::step_chain,        true },
		{ Type::Attack,       7, 78, false, false, instant, false, true,  hold, "attack",      step::none, fmod::attack_delay,  budget::swing8,     burst::attack, op::attack,      shape::attack, lock::swing,             false },
		{ Type::Magic,       15, 88, false, false, instant, true,  true,  hold, "magic",       step::none, fmod::magic_mastery, budget::frames,     burst::normal, op::magic,       shape::magic,  lock::frames,            false },
		{ Type::GetItem,      3, 75, false, false, instant, false, true,  0,    "get_item",    step::none, fmod::none,          budget::frames,     burst::normal, op::get_item,    shape::plain,  lock::frames,            false },
		{ Type::Damage,       7, 70, false, false, instant, false, true,  0,    "damage",      step::none, fmod::none,          budget::none,       burst::normal, op::damage,      shape::plain,  lock::frames,            true }, // 3+4
		{ Type::DamageMove,   3, 50, false, true,  instant, false, true,  0,    "damage_move", step::none, fmod::none,          budget::none,       burst::normal, op::damage_move, shape::plain,  lock::slide_then_frames, true },
		{ Type::AttackMove,  12, 78, false, true,  instant, false, true,  hold, "attack_move", step::none, fmod::attack_delay,  budget::swing8,     burst::attack, op::attack_move, shape::attack, lock::swing,             true },
		{ Type::Dying,       12, 80, false, false, instant, false, false, 0,    "dying",       step::none, fmod::none,          budget::none,       burst::normal, op::dying,       shape::plain,  lock::frames,            true },
		// NullAction carries no animation of its own: 0 frames, 0 ms, and no clip key. Consumers must not use this row
		// as stop's timing; the client plays stop for a player action with no clip (hb::client::animation::library::find).
		// On the wire it is the idle state with the whole body.
		{ Type::NullAction,   0,  0, false, false, instant, false, false, 0,    "",            step::none, fmod::none,          budget::none,       burst::normal, op::state,       shape::plain,  lock::frames,            false },
	});
}();

/// <summary>The row for an action id, or nullptr for an id with no row.</summary>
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

/// <summary>The row an EntityUpdates op stands for, or nullptr for an op with no action (appear, leave).</summary>
/// <tags>wire op, entity updates, netcode</tags>
/// <remarks>Each op has at most one row (checked below).</remarks>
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

/// <summary>The row whose clip key is this name, or nullptr; an empty name matches no row.</summary>
/// <tags>clip key, animation clip</tags>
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

// Column reads by id. Ids with no row (-1 for no command, MsgType values in set_owner, NPC-only ids) read false, or
// lock_kind::frames.

/// <summary>A step (Move, Run).</summary>
/// <tags>movement, walk, run</tags>
constexpr bool is_step(int id)
{
	const action_def* row = find_def(id);
	return row != nullptr && row->step != step_kind::none;
}

/// <summary>Crosses one tile while it plays (the moves column).</summary>
/// <tags>movement, moves column, animation</tags>
constexpr bool crosses_tile(int id)
{
	const action_def* row = find_def(id);
	return row != nullptr && row->moves;
}

/// <summary>An offset-id update of it places the entity on the tile it names (the places_by_tile column).</summary>
/// <tags>entity placement, offset id, entity updates</tags>
constexpr bool is_placed_by_tile(int id)
{
	const action_def* row = find_def(id);
	return row != nullptr && row->places_by_tile;
}

/// <summary>Taking damage cancels it (the interruptible column).</summary>
/// <tags>damage cancel, action cancel</tags>
constexpr bool is_interruptible(int id)
{
	const action_def* row = find_def(id);
	return row != nullptr && row->interruptible;
}

/// <summary>How the client locks after sending it.</summary>
/// <tags>action cooldown, input gating</tags>
constexpr lock_kind::type lock_rule_of(int id)
{
	const action_def* row = find_def(id);
	return row != nullptr ? row->lock_rule : lock_kind::frames;
}

/// <summary>Base duration of one play of the action, before status modifiers.</summary>
/// <tags>action timing, animation speed</tags>
constexpr uint32_t duration_ms(const action_def& row)
{
	return static_cast<uint32_t>(row.max_frame + 1) * static_cast<uint32_t>(row.frame_time_ms);
}

/// <summary>Same, by id, at compile time only; an id with no row fails to compile.</summary>
/// <tags>action timing, animation speed</tags>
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
// The client's TotalAction is deduced from the named rows (action_id_client.h); a new row changes this size check.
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

	/// <summary>The reverse map is well defined only while every op has at most one row.</summary>
	/// <tags>static assert, wire op mapping</tags>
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

	/// <summary>The client columns (HH-0265 C4), each read through its by-id helper so the helper is pinned with the column.</summary>
	/// <tags>static assert, action table, hh-0265</tags>
	constexpr bool client_columns_are(int id, bool moves, bool interruptible, lock_kind::type lock_rule,
		bool places_by_tile)
	{
		const action_def* row = find_def(id);
		return row != nullptr && row->moves == moves && crosses_tile(id) == moves &&
			row->interruptible == interruptible && is_interruptible(id) == interruptible &&
			row->lock_rule == lock_rule && lock_rule_of(id) == lock_rule &&
			row->places_by_tile == places_by_tile && is_placed_by_tile(id) == places_by_tile &&
			is_step(id) == (row->step != step_kind::none);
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

	// C4 client folds, each column pinned to the switch or list it replaced (2026-11-28):
	//   moves          - map_data start_tile_slide and the five set_owner ApplyOffset switches, entity_motion
	//                    get_duration_for_action: Move, Run, DamageMove, AttackMove;
	//   interruptible  - network_messages_combat HandleSpellInterrupted, read with the client controller's on_damaged
	//                    and the server's action_state: Magic;
	//   lock_rule      - action_controller begin and unlock_path_of: stop turn_floor, Move and Run step_chain, Attack
	//                    and AttackMove swing, DamageMove slide_then_frames, the default (GetItem, Magic, the rest)
	//                    frames;
	//   places_by_tile - map_data set_owner use_abs_pos: stop, Move, Run, DamageMove, Damage, AttackMove, Dying.
	// is_step (player_controller.cpp mouse handling, apply_entity_event's local-player skip and react_to_hit's while_walking (C5),
	// map_data start_tile_slide chains) is Move and Run, through the step column.
	namespace lock = lock_kind;
	//                                                 moves  intr   lock                     by tile
	static_assert(client_columns_are(Type::stop,       false, false, lock::turn_floor,        true));
	static_assert(client_columns_are(Type::Move,       true,  false, lock::step_chain,        true));
	static_assert(client_columns_are(Type::Run,        true,  false, lock::step_chain,        true));
	static_assert(client_columns_are(Type::Attack,     false, false, lock::swing,             false));
	static_assert(client_columns_are(Type::Magic,      false, true,  lock::frames,            false));
	static_assert(client_columns_are(Type::GetItem,    false, false, lock::frames,            false));
	static_assert(client_columns_are(Type::Damage,     false, false, lock::frames,            true));
	static_assert(client_columns_are(Type::DamageMove, true,  false, lock::slide_then_frames, true));
	static_assert(client_columns_are(Type::AttackMove, true,  false, lock::swing,             true));
	static_assert(client_columns_are(Type::Dying,      false, false, lock::frames,            true));
	static_assert(client_columns_are(Type::NullAction, false, false, lock::frames,            false));
	static_assert(is_step(Type::Move) && is_step(Type::Run) && !is_step(Type::DamageMove) && !is_step(Type::AttackMove));
	static_assert(!is_step(-1) && !crosses_tile(-1) && !is_placed_by_tile(-1) && !is_interruptible(-1));
	static_assert(lock_rule_of(-1) == lock::frames);
}

} // namespace hb::shared::action
