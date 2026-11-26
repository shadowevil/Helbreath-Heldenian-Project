#include "reactions.h"

// The server folder is not on the Visual Studio include path: its headers are reached relative to this file.
#include "../game.h"
#include "../client.h"
#include "entity/owner_class.h"
#include "game/action/action_def.h"

namespace hb::server::action
{

namespace
{
	// Today's reactions to damage belong to swings and damage spells only (the three sites in combat_manager.cpp
	// that carried them inline): fields, poison, traps, the meteor and item curses never interrupted a cast.
	constexpr bool interrupts_casting(hp_cause::type cause)
	{
		return cause == hp_cause::attack || cause == hp_cause::spell;
	}

	CClient* damaged_player(const damaged& e)
	{
		if (e.target.owner_type != hb::shared::owner_class::Player || !interrupts_casting(e.cause))
		{
			return nullptr;
		}
		return e.game.m_client_list[e.target.handle];
	}

	// When the player last took damage. The action pipeline reads it on the next request to refund the part of an
	// interruptible action the client cut short (action_state::interrupt).
	void record_damage_time(const damaged& e)
	{
		if (CClient* client = damaged_player(e))
		{
			client->m_last_damage_taken_time = GameClock::GetTimeMS();
		}
	}

	// Damage cancels a spell being cast: the client is told, and the cast it may still send is not counted.
	void interrupt_casting(const damaged& e)
	{
		CClient* client = damaged_player(e);
		if (client == nullptr || !client->m_magic_pause_time)
		{
			return;
		}
		client->m_magic_pause_time = false;
		client->m_spell_count = -1;
		e.game.send_notify_msg(0, e.target.handle, hb::shared::net::Notify::SpellInterrupted, 0, 0, 0, 0);
		reactions().on_interrupted.emit({e.game, e.target.handle, hb::shared::action::Type::Magic, GameClock::GetTimeMS()});
	}
}

reaction_bus& reactions()
{
	static reaction_bus bus;
	return bus;
}

void install_core_listeners()
{
	static bool installed = false;
	if (installed)
	{
		return;
	}
	installed = true;

	// Order matters: the 3.82 code stamped the damage time before interrupting the cast.
	reaction_bus& bus = reactions();
	bus.on_damaged.listen(record_damage_time);
	bus.on_damaged.listen(interrupt_casting);
}

} // namespace hb::server::action
