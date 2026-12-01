#include "health.h"

// The server folder is not on the Visual Studio include path: its headers are reached relative to this file.
#include "../game.h"
#include "../client.h"
#include "../npc.h"

namespace hb::server::action::health
{

/// <summary>Returns a pointer to the target's HP field, or nullptr when the target does not exist.</summary>
int* hp_of(CGame& game, entity_ref target)
{
	switch (target.owner_type)
	{
	case hb::shared::owner_class::Player:
		if (target.handle <= 0 || target.handle >= hb::server::config::MaxClients)
		{
			return nullptr;
		}
		if (CClient* client = game.m_client_list[target.handle])
		{
			return &client->m_hp;
		}
		return nullptr;
	case hb::shared::owner_class::Npc:
		if (target.handle <= 0 || target.handle >= hb::server::config::MaxNpcs)
		{
			return nullptr;
		}
		if (CNpc* npc = game.m_npc_list[target.handle])
		{
			return &npc->m_hp;
		}
		return nullptr;
	default:
		return nullptr;
	}
}

/// <summary>True for the causes that take HP away; hit is reported for these when an entity dealt them.</summary>
constexpr bool is_damage(hp_cause::type cause)
{
	switch (cause)
	{
	case hp_cause::attack:
	case hp_cause::spell:
	case hp_cause::poison:
	case hp_cause::field:
	case hp_cause::spike:
	case hp_cause::meteor:
	case hp_cause::item_curse:
	case hp_cause::weapon_special:
		return true;
	default:
		return false;
	}
}

int apply_delta(CGame& game, entity_ref target, int delta, entity_ref source, hp_cause::type cause, limits lim)
{
	int* hp = hp_of(game, target);
	if (hp == nullptr)
	{
		return 0;
	}

	// The one door of every player's HP: what an untouchable player would lose is no hit and no damage (HH-0465)
	if (delta < 0 && hb::server::forced_logout::is_untouchable(game, target.handle, target.owner_type))
	{
		return *hp;
	}

	const int before = *hp;
	*hp += delta;
	if (lim.max && *hp > *lim.max)
	{
		*hp = *lim.max;
	}
	if (lim.floor && *hp <= 0)
	{
		*hp = *lim.floor;
	}
	const int after = *hp;

	// Listeners may delete the target: nothing reads hp after this point.
	if (source.owner_type != 0 && is_damage(cause))
	{
		reactions().on_hit.emit({game, target, source, -delta, cause});
	}
	if (delta < 0)
	{
		reactions().on_damaged.emit({game, target, source, -delta, before, after, cause});
	}
	return after;
}

int set(CGame& game, entity_ref target, int value, hp_cause::type)
{
	int* hp = hp_of(game, target);
	if (hp == nullptr)
	{
		return 0;
	}
	*hp = value;
	return value;
}

} // namespace hb::server::action::health
