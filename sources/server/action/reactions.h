// reactions.h: typed reaction events and their listeners (HH-0132, P1b of the action-system overhaul).
//
// A small synchronous event bus. The action pipeline and the HP funnel (health.h) emit typed events; listeners
// registered once at startup react to them, in registration order, before emit returns. Nothing is queued or
// delayed: resolution stays instant (3.82 feel).
//
// Events carry handles, never pointers to the entity: a listener re-reads m_client_list / m_npc_list, since a
// notify or a kill earlier in the chain can delete the client. A channel refuses new listeners while it is
// dispatching (channel::listen).

#pragma once

#include <cassert>
#include <cstdint>
#include <functional>
#include <utility>
#include <vector>

class CGame;

namespace hb::server::action
{

// An entity by handle: owner_type is hb::shared::owner_class (Player, Npc); owner_type 0 = none (the environment).
struct entity_ref
{
	int handle = 0;
	char owner_type = 0;
};

// Why an HP change happened. Listeners filter on it: today's reactions belong to particular causes only.
namespace hp_cause
{
	enum type : uint8_t
	{
		attack,          // a melee or ranged swing (calculate_attack_effect)
		spell,           // a damage spell (effect_damage_spot, effect_damage_spot_damage_move)
		poison,          // the poison tick
		field,           // a dynamic object on the tile: poison cloud, ice storm, fire
		spike,           // a spike trap stepped on
		meteor,          // the crusade meteor strike
		item_curse,      // a unique-owner item worn by someone else
		weapon_special,  // StormBringer's special attack
		life_drain,      // an attacker's HP gain from a special ability
		heal_spell,      // effect_hp_up_spot
		potion,          // an HP potion or item effect
		regen,           // the natural HP regeneration tick
		max_changed,     // HP lowered to a new, smaller maximum (stats, equipment, formulas)
		floored,         // HP at or below 0 raised to a floor, with no damage of its own
		restore,         // HP set outright: level change, stat reset, admin regen
		revive,          // resurrection or a respawn
		load,            // read from the character database at login
		death,           // set to 0 by the killed handler
	};
}

// A player's accepted motion or an NPC's AI motion began (action_pipeline.h).
struct action_started
{
	CGame& game;
	entity_ref actor;
	int action;  // hb::shared::action::Type
	uint32_t at; // server ms
};

// A motion left the actor on another tile or another map (players: Move, Run, DamageMove, AttackMove; NPCs: Move,
// and DamageMove for a knockback).
struct moved
{
	CGame& game;
	entity_ref actor;
	int action;
	char from_map;
	short from_x, from_y;
	char to_map;
	short to_x, to_y;
};

// An entity's damage reached a target. Emitted only where the hit is known for certain: the HP funnel, for damage
// with an entity as its source. A swing's miss is the missed event.
struct hit
{
	CGame& game;
	entity_ref target;
	entity_ref source;
	int damage; // as requested, before any clamp; can be 0
	hp_cause::type cause;
};

// A swing or shot failed its hit roll (calculate_attack_effect). The source and target existed at the roll.
struct missed
{
	CGame& game;
	entity_ref target;
	entity_ref source;
};

// A target lost HP (the HP funnel, for a requested loss above 0).
struct damaged
{
	CGame& game;
	entity_ref target;
	entity_ref source;
	int amount; // as requested, before any clamp
	int hp_before;
	int hp_after;
	hp_cause::type cause;
};

// A player was killed (client_killed_handler, once its guards pass and HP is set to 0).
struct killed
{
	CGame& game;
	entity_ref target;
	entity_ref killer; // empty (handle 0, owner_type 0) when the environment killed, including a victim the
	                   // caller passed as its own attacker (fields, traps)
	int damage;
};

// A player's action was cut short by damage (today: a spell being cast).
struct interrupted
{
	CGame& game;
	int client_h;
	int action; // hb::shared::action::Type that was cut short
	uint32_t at;
};

// One event type's listeners, called in registration order.
template <typename event>
class channel
{
public:
	using listener = std::function<void(const event&)>;

	/// <summary>Registers a listener; returns false (and asserts in Debug) while this channel is dispatching.</summary>
	/// <remarks>Growing the list while dispatching would move the listener that is running.</remarks>
	bool listen(listener fn)
	{
		if (m_dispatch_depth != 0)
		{
			assert(!"reaction listener registered during dispatch");
			return false;
		}
		m_listeners.push_back(std::move(fn));
		return true;
	}

	/// <summary>Calls every listener, in registration order, with e.</summary>
	/// <remarks>A listener may emit further events, this type included; the dispatch depth counts the nesting.</remarks>
	void emit(const event& e) const
	{
		const dispatch_scope scope{m_dispatch_depth};
		for (const listener& fn : m_listeners)
		{
			fn(e);
		}
	}

private:
	struct dispatch_scope
	{
		int& depth;
		explicit dispatch_scope(int& d) : depth(d) { depth++; }
		~dispatch_scope() { depth--; }
		dispatch_scope(const dispatch_scope&) = delete;
		dispatch_scope& operator=(const dispatch_scope&) = delete;
	};

	std::vector<listener> m_listeners;
	mutable int m_dispatch_depth = 0;
};

struct reaction_bus
{
	// Named on_<event>: a member may not reuse its own type's name (GCC rejects it).
	channel<action_started> on_action_started;
	channel<moved> on_moved;
	channel<hit> on_hit;
	channel<missed> on_missed;
	channel<damaged> on_damaged;
	channel<killed> on_killed;
	channel<interrupted> on_interrupted;
};

// The server's one bus.
reaction_bus& reactions();

/// <summary>Registers the built-in listeners (reactions moved off inline code).</summary>
/// <remarks>Runs once; later calls do nothing. The order is the order the 3.82 code ran them: the damage time is stamped before the cast is interrupted, and calculate_attack_effect's reactions (HH-0135) follow those two.</remarks>
void install_core_listeners();

} // namespace hb::server::action
