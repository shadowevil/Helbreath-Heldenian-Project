#include "action_handlers.h"

#include <array>
#include "../action_id_client.h"
#include "game/action/action_def.h"

namespace hb::client::action
{

namespace
{
	namespace act = hb::shared::action;
	namespace Type = act::Type;
	using P = CPlayerRenderer;
	using N = CNpcRenderer;
	using G = CGame;

	// The executes are the old process_motion_commands command switch (C6); the draws the old
	// screen_on_game_draw_objects.cpp switches; the reactions the old apply_entity_event switch; polymorph_ok the old
	// process_motion_commands polymorph switch (Run, Magic and GetItem were turned into stop).
	constexpr auto handlers = std::to_array<action_handler>({
		//  id               execute                draw_player           draw_npc              focus  on_event             polymorph
		{ Type::stop,        nullptr,               &P::draw_stop,        &N::draw_stop,        true,  nullptr,             true },
		{ Type::Move,        &G::execute_step,      &P::draw_move,        &N::draw_move,        true,  nullptr,             true },
		{ Type::Run,         &G::execute_step,      &P::draw_run,         &N::draw_run,         true,  nullptr,             false },
		{ Type::Attack,      &G::execute_swing,     &P::draw_attack,      &N::draw_attack,      true,  &G::react_to_swing,  true },
		{ Type::Magic,       &G::execute_cast,      &P::draw_magic,       &N::draw_magic,       true,  &G::react_to_cast,   false },
		{ Type::GetItem,     &G::execute_get_item,  &P::draw_get_item,    &N::draw_get_item,    false, nullptr,             false },
		{ Type::Damage,      nullptr,               &P::draw_damage,      &N::draw_damage,      true,  &G::react_to_hit,    true },
		{ Type::DamageMove,  &G::execute_step,      &P::draw_damage_move, &N::draw_damage_move, true,  &G::react_to_hit,    true },
		{ Type::AttackMove,  &G::execute_dash,      &P::draw_attack_move, &N::draw_attack_move, true,  &G::react_to_swing,  true },
		{ Type::Dying,       nullptr,               &P::draw_dying,       &N::draw_dying,       true,  &G::react_to_dying,  true },
		{ Type::NullAction,  nullptr,               nullptr,              nullptr,              false, nullptr,             true },
	});

	constexpr const action_handler* find_in_table(int action)
	{
		for (const action_handler& row : handlers)
		{
			if (row.id == action)
			{
				return &row;
			}
		}
		return nullptr;
	}

	/// <summary>One client row per shared row, and no client row without a shared one.</summary>
	/// <tags>action table, shared</tags>
	constexpr bool matches_shared_table()
	{
		if (handlers.size() != act::action_defs.size())
		{
			return false;
		}
		for (const act::action_def& def : act::action_defs)
		{
			if (find_in_table(def.id) == nullptr)
			{
				return false;
			}
		}
		return true;
	}

	/// <summary>Every action the old draw switch drew (all but NullAction) is drawn, for players and NPCs
	/// alike; a row draws both or neither, and only a drawn row can draw the focus.</summary>
	/// <tags>draw, player, npc, focus</tags>
	constexpr bool draws_are_paired()
	{
		for (const action_handler& row : handlers)
		{
			const bool player = row.draw_player != nullptr;
			const bool npc = row.draw_npc != nullptr;
			if (player != npc || player != (row.id != Type::NullAction) || (row.draws_focus && !player))
			{
				return false;
			}
		}
		return true;
	}

	/// <summary>Every action the local player requests through process_motion_commands has an execute: each
	/// one the server budgets (budget_rule, the client's own requests) plus the knockback
	/// (DamageMove). stop is sent by the turn code instead, and the reactions (Damage, Dying) and
	/// NullAction are never commands.</summary>
	/// <tags>motion command, server budget, knockback</tags>
	constexpr bool requests_execute()
	{
		for (const act::action_def& def : act::action_defs)
		{
			const bool requested = def.budget_rule != act::budget_kind::none || def.id == Type::DamageMove;
			if (requested != (find_in_table(def.id)->execute != nullptr))
			{
				return false;
			}
		}
		return true;
	}

	constexpr bool row_is(int action, execute_fn execute, player_draw_fn draw_player, npc_draw_fn draw_npc,
		bool draws_focus, event_fn on_event, bool polymorph_ok)
	{
		const action_handler* row = find_in_table(action);
		return row != nullptr && row->execute == execute && row->draw_player == draw_player &&
			row->draw_npc == draw_npc && row->draws_focus == draws_focus && row->on_event == on_event &&
			row->polymorph_ok == polymorph_ok;
	}

	static_assert(handlers.size() == 11);
	static_assert(matches_shared_table());
	static_assert(draws_are_paired());
	static_assert(requests_execute());
	static_assert(find_in_table(-1) == nullptr);
	static_assert(find_in_table(hb::client::config::ObjectDead) == nullptr);

	// Each row pinned to the switch cases it replaced (2026-11-28). Move, Run and DamageMove shared one command case
	// (execute_step); stop and the reactions fell to its default. GetItem has no focus draw (the old focus switch had no
	// GetItem case); Run, Magic and GetItem are refused to a polymorph.
	static_assert(row_is(Type::stop,       nullptr,              &P::draw_stop,        &N::draw_stop,        true,  nullptr,            true));
	static_assert(row_is(Type::Move,       &G::execute_step,     &P::draw_move,        &N::draw_move,        true,  nullptr,            true));
	static_assert(row_is(Type::Run,        &G::execute_step,     &P::draw_run,         &N::draw_run,         true,  nullptr,            false));
	static_assert(row_is(Type::Attack,     &G::execute_swing,    &P::draw_attack,      &N::draw_attack,      true,  &G::react_to_swing, true));
	static_assert(row_is(Type::Magic,      &G::execute_cast,     &P::draw_magic,       &N::draw_magic,       true,  &G::react_to_cast,  false));
	static_assert(row_is(Type::GetItem,    &G::execute_get_item, &P::draw_get_item,    &N::draw_get_item,    false, nullptr,            false));
	static_assert(row_is(Type::Damage,     nullptr,              &P::draw_damage,      &N::draw_damage,      true,  &G::react_to_hit,   true));
	static_assert(row_is(Type::DamageMove, &G::execute_step,     &P::draw_damage_move, &N::draw_damage_move, true,  &G::react_to_hit,   true));
	static_assert(row_is(Type::AttackMove, &G::execute_dash,     &P::draw_attack_move, &N::draw_attack_move, true,  &G::react_to_swing, true));
	static_assert(row_is(Type::Dying,      nullptr,              &P::draw_dying,       &N::draw_dying,       true,  &G::react_to_dying, true));
	static_assert(row_is(Type::NullAction, nullptr,              nullptr,              nullptr,              false, nullptr,            true));
}

const action_handler* find_handler(int action)
{
	return find_in_table(action);
}

} // namespace hb::client::action
