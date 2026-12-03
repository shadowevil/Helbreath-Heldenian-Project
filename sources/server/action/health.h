// health.h: the one HP funnel (HH-0132, P1b of the action-system overhaul).
//
// Every HP change goes through here, so the reaction events (reactions.h) see each one. The funnel only changes the
// number and emits the events; it does not decide deaths or send notifications. Those stay with each caller, in
// the order the 3.82 code ran them, because they differ per site (which killed-handler arguments, whether Notify::Hp
// goes out and when, criminal checks before the kill).
//
// Clamps are the caller's too, since the 3.82 sites differ: damage leaves HP negative for the caller's death check,
// heals floor at 1, regen and spikes floor at 0. limits reproduces each site's own clamp, in its order: the
// maximum first, then the floor.
//
// Converted: players and NPCs (HH-0135). The one direct write left is init_npc_attr's starting HP, which fills in a
// new NPC's attributes from its config through a bare pointer, before it acts; it is not an HP change.

#pragma once

#include <optional>
#include "entity/owner_class.h"
#include "reactions.h"

class CGame;

namespace hb::server::action::health
{

struct limits
{
	std::optional<int> max;   // HP above it is set to it
	std::optional<int> floor; // HP at or below 0 is set to it (0 or 1 in 3.82)
};

/// <summary>Adds delta (negative is damage) to the target's HP, then applies lim; returns the HP after the change, before any listener ran.</summary>
/// <tags>hp, damage, heal</tags>
/// <remarks>After the change it emits hit (a damage cause from an entity source, even for 0) and then damaged (a requested loss above 0). A target that does not exist is left alone and 0 is returned.</remarks>
int apply_delta(CGame& game, entity_ref target, int delta, entity_ref source, hp_cause::type cause, limits lim = {});

/// <summary>Sets the target's HP outright (login load, restores, revives, the killed handler's 0) and returns the HP after; emits nothing.</summary>
/// <tags>hp</tags>
/// <remarks>Setting is not damage, and a death is reported by the killed event.</remarks>
int set(CGame& game, entity_ref target, int value, hp_cause::type cause);

/// <summary>Lowers HP to max when it is above it (a new, smaller maximum); emits nothing.</summary>
inline int limit_to(CGame& game, entity_ref target, int max)
{
	return apply_delta(game, target, 0, {}, hp_cause::max_changed, {.max = max});
}

/// <summary>Sets HP at or below 0 to value; emits nothing.</summary>
/// <remarks>The 3.82 move handler floors HP at 0 after every step.</remarks>
inline int floor_at(CGame& game, entity_ref target, int value)
{
	return apply_delta(game, target, 0, {}, hp_cause::floored, {.floor = value});
}

constexpr entity_ref player(int client_h)
{
	return {client_h, hb::shared::owner_class::Player};
}

constexpr entity_ref npc(int npc_h)
{
	return {npc_h, hb::shared::owner_class::Npc};
}

} // namespace hb::server::action::health
