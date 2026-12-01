#include "reactions.h"

// The server folder is not on the Visual Studio include path: its headers are reached relative to this file.
#include "../game.h"
#include "../client.h"
#include "../npc.h"
#include "entity/owner_class.h"
#include "game/action/action_def.h"
#include "../random_util.h"
#include "../player_stats.h"

namespace hb::server::action
{

/// <summary>Returns whether a damage cause interrupts a cast.</summary>
/// <remarks>Today's reactions to damage belong to swings and damage spells only (the three sites in combat_manager.cpp that carried them inline): fields, poison, traps, the meteor and item curses never interrupted a cast.</remarks>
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

/// <summary>Records when the player last took damage.</summary>
/// <remarks>The action pipeline reads it on the next request to refund the part of an interruptible action the client cut short (action_state::interrupt).</remarks>
void record_damage_time(const damaged& e)
{
	if (CClient* client = damaged_player(e))
	{
		client->m_last_damage_taken_time = GameClock::GetTimeMS();
	}
}

/// <summary>Records when the player was last hurt, by any cause.</summary>
/// <tags>damage, logout</tags>
/// <remarks>For the forced logout (d-119: all damage counts). Kept apart from m_last_damage_taken_time, which the motion refund and the recall read.</remarks>
void record_hurt_time(const damaged& e)
{
	if (e.target.owner_type != hb::shared::owner_class::Player)
	{
		return;
	}
	if (CClient* client = e.game.m_client_list[e.target.handle])
	{
		client->m_last_hurt_time = GameClock::GetTimeMS();
	}
}

/// <summary>Cancels a spell being cast on damage: the client is told, and the cast it may still send is not counted.</summary>
/// <tags>magic, damage, interrupt</tags>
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

/// <summary>Gives a player who survives a swing that hurt its trans mana return and charge critical effects.</summary>
/// <tags>trans mana, charge critical, damage</tags>
/// <remarks>Trans mana returns a share of the damage as mana; charge critical may add a critical attack. Moved verbatim from calculate_attack_effect, where it ran right after the HP change, before Notify::Hp.</remarks>
void grant_damage_charges(const damaged& e)
{
	if (e.cause != hp_cause::attack || e.target.owner_type != hb::shared::owner_class::Player || e.hp_after <= 0)
	{
		return;
	}
	CGame& game = e.game;
	const int target_h = e.target.handle;
	if (game.m_client_list[target_h] == nullptr)
	{
		return;
	}
	const int iAP_SM = e.amount;
	double tmp1, tmp2, tmp3;
	int temp, max_super_attack;

	if (game.m_client_list[target_h]->m_add_trans_mana > 0) {
		tmp1 = (double)game.m_client_list[target_h]->m_add_trans_mana;
		tmp2 = (double)iAP_SM;
		tmp3 = (tmp1 / 100.0f) * tmp2;
		temp = hb::server::player_stats::get_max_mp(game, target_h);
		game.m_client_list[target_h]->m_mp += (int)tmp3;
		if (game.m_client_list[target_h]->m_mp > temp) game.m_client_list[target_h]->m_mp = temp;
	}
	if (game.m_client_list[target_h]->m_add_charge_critical > 0) {
		if (hb::server::random_util::dice(1, 100) <= static_cast<uint32_t>(game.m_client_list[target_h]->m_add_charge_critical)) {
			max_super_attack = (game.m_client_list[target_h]->m_level / 10);
			if (game.m_client_list[target_h]->m_super_attack_left < max_super_attack) game.m_client_list[target_h]->m_super_attack_left++;
			game.send_notify_msg(0, target_h, hb::shared::net::Notify::SuperAttackLeft, 0, 0, 0, 0);
		}
	}
}

/// <summary>Lets an NPC that survives a swing turn on the attacker: one time in three, when the attacker is no farther than its current target.</summary>
/// <tags>npc, retaliate, target</tags>
/// <remarks>Moved verbatim from calculate_attack_effect, where it ran right after the HP change.</remarks>
void npc_retaliate(const hit& e)
{
	if (e.cause != hp_cause::attack || e.target.owner_type != hb::shared::owner_class::Npc)
	{
		return;
	}
	CGame& game = e.game;
	const int target_h = e.target.handle;
	if (game.m_npc_list[target_h] == nullptr || game.m_npc_list[target_h]->m_hp <= 0)
	{
		return;
	}
	const int attacker_h = e.source.handle;
	const char attacker_type = e.source.owner_type;
	char attacker_side;
	if (attacker_type == hb::shared::owner_class::Player && game.m_client_list[attacker_h] != nullptr)
	{
		attacker_side = game.m_client_list[attacker_h]->m_side;
	}
	else if (attacker_type == hb::shared::owner_class::Npc && game.m_npc_list[attacker_h] != nullptr)
	{
		attacker_side = game.m_npc_list[attacker_h]->m_side;
	}
	else
	{
		return;
	}
	int tX, tY, dst1, dst2;
	using namespace hb::server::npc;

	bool skip_counter =
		((game.m_npc_list[target_h]->m_type != 21) && (game.m_npc_list[target_h]->m_type != 55) && (game.m_npc_list[target_h]->m_type != 56)
			&& (game.m_npc_list[target_h]->m_side == attacker_side))
		|| (game.m_npc_list[target_h]->m_action_limit != 0)
		|| (game.m_npc_list[target_h]->m_is_perm_attack_mode)
		|| ((game.m_npc_list[target_h]->m_is_summoned) && (game.m_npc_list[target_h]->m_summon_control_mode == 1))
		|| (game.m_npc_list[target_h]->m_type == 51);

	if (!skip_counter) {
		if (hb::server::random_util::dice(1, 3) == 2) {
			if (game.m_npc_list[target_h]->m_behavior == Behavior::Attack) {
				tX = tY = 0;
				switch (game.m_npc_list[target_h]->m_target_type) {
				case hb::shared::owner_class::Player:
					if (game.m_client_list[game.m_npc_list[target_h]->m_target_index] != 0) {
						tX = game.m_client_list[game.m_npc_list[target_h]->m_target_index]->m_x;
						tY = game.m_client_list[game.m_npc_list[target_h]->m_target_index]->m_y;
					}
					break;

				case hb::shared::owner_class::Npc:
					if (game.m_npc_list[game.m_npc_list[target_h]->m_target_index] != 0) {
						tX = game.m_npc_list[game.m_npc_list[target_h]->m_target_index]->m_x;
						tY = game.m_npc_list[game.m_npc_list[target_h]->m_target_index]->m_y;
					}
					break;
				}

				dst1 = (game.m_npc_list[target_h]->m_x - tX) * (game.m_npc_list[target_h]->m_x - tX) + (game.m_npc_list[target_h]->m_y - tY) * (game.m_npc_list[target_h]->m_y - tY);

				tX = tY = 0;
				switch (attacker_type) {
				case hb::shared::owner_class::Player:
					if (game.m_client_list[attacker_h] != 0) {
						tX = game.m_client_list[attacker_h]->m_x;
						tY = game.m_client_list[attacker_h]->m_y;
					}
					break;

				case hb::shared::owner_class::Npc:
					if (game.m_npc_list[attacker_h] != 0) {
						tX = game.m_npc_list[attacker_h]->m_x;
						tY = game.m_npc_list[attacker_h]->m_y;
					}
					break;
				}

				dst2 = (game.m_npc_list[target_h]->m_x - tX) * (game.m_npc_list[target_h]->m_x - tX) + (game.m_npc_list[target_h]->m_y - tY) * (game.m_npc_list[target_h]->m_y - tY);

				if (dst2 <= dst1) {
					game.m_npc_list[target_h]->m_behavior = Behavior::Attack;
					game.m_npc_list[target_h]->m_behavior_turn_count = 0;
					game.m_npc_list[target_h]->m_target_index = attacker_h;
					game.m_npc_list[target_h]->m_target_type = attacker_type;
				}
			}
			else {
				game.m_npc_list[target_h]->m_behavior = Behavior::Attack;
				game.m_npc_list[target_h]->m_behavior_turn_count = 0;
				game.m_npc_list[target_h]->m_target_index = attacker_h;
				game.m_npc_list[target_h]->m_target_type = attacker_type;
			}
		}
	}
}

/// <summary>Breaks the combo when a player's swing misses.</summary>
/// <tags>combo, miss</tags>
/// <remarks>Moved from calculate_attack_effect's miss branch.</remarks>
void reset_combo(const missed& e)
{
	if (e.source.owner_type != hb::shared::owner_class::Player)
	{
		return;
	}
	if (CClient* client = e.game.m_client_list[e.source.handle])
	{
		client->m_combo_attack_count = 0;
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
	bus.on_damaged.listen(record_hurt_time);
	bus.on_damaged.listen(interrupt_casting);
	bus.on_damaged.listen(grant_damage_charges);
	bus.on_hit.listen(npc_retaliate);
	bus.on_missed.listen(reset_combo);
}

} // namespace hb::server::action
