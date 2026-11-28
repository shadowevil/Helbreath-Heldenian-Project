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

	// The draws are the old screen_on_game_draw_objects.cpp switches; the reactions the old apply_entity_event
	// switch; polymorph_ok the old process_motion_commands switch (Run, Magic and GetItem were turned into stop).
	constexpr auto handlers = std::to_array<action_handler>({
		//  id                draw_player          draw_npc             focus  on_event                polymorph
		{ Type::stop,        &P::draw_stop,        &N::draw_stop,        true,  nullptr,                true },
		{ Type::Move,        &P::draw_move,        &N::draw_move,        true,  nullptr,                true },
		{ Type::Run,         &P::draw_run,         &N::draw_run,         true,  nullptr,                false },
		{ Type::Attack,      &P::draw_attack,      &N::draw_attack,      true,  &CGame::react_to_swing, true },
		{ Type::Magic,       &P::draw_magic,       &N::draw_magic,       true,  &CGame::react_to_cast,  false },
		{ Type::GetItem,     &P::draw_get_item,    &N::draw_get_item,    false, nullptr,                false },
		{ Type::Damage,      &P::draw_damage,      &N::draw_damage,      true,  &CGame::react_to_hit,   true },
		{ Type::DamageMove,  &P::draw_damage_move, &N::draw_damage_move, true,  &CGame::react_to_hit,   true },
		{ Type::AttackMove,  &P::draw_attack_move, &N::draw_attack_move, true,  &CGame::react_to_swing, true },
		{ Type::Dying,       &P::draw_dying,       &N::draw_dying,       true,  &CGame::react_to_dying, true },
		{ Type::NullAction,  nullptr,              nullptr,              false, nullptr,                true },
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

	// One client row per shared row, and no client row without a shared one.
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

	// Every action the old draw switch drew (all but NullAction) is drawn, for players and NPCs alike; a row draws
	// both or neither, and only a drawn row can draw the focus.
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

	constexpr bool row_is(int action, player_draw_fn draw_player, npc_draw_fn draw_npc, bool draws_focus,
		event_fn on_event, bool polymorph_ok)
	{
		const action_handler* row = find_in_table(action);
		return row != nullptr && row->draw_player == draw_player && row->draw_npc == draw_npc &&
			row->draws_focus == draws_focus && row->on_event == on_event && row->polymorph_ok == polymorph_ok;
	}

	static_assert(handlers.size() == 11);
	static_assert(matches_shared_table());
	static_assert(draws_are_paired());
	static_assert(find_in_table(-1) == nullptr);
	static_assert(find_in_table(hb::client::config::ObjectDead) == nullptr);

	// Each row pinned to the switch case it replaced (2026-11-28). GetItem has no focus draw (the old focus switch had
	// no GetItem case); Run, Magic and GetItem are refused to a polymorph.
	static_assert(row_is(Type::stop,       &P::draw_stop,        &N::draw_stop,        true,  nullptr,                true));
	static_assert(row_is(Type::Move,       &P::draw_move,        &N::draw_move,        true,  nullptr,                true));
	static_assert(row_is(Type::Run,        &P::draw_run,         &N::draw_run,         true,  nullptr,                false));
	static_assert(row_is(Type::Attack,     &P::draw_attack,      &N::draw_attack,      true,  &CGame::react_to_swing, true));
	static_assert(row_is(Type::Magic,      &P::draw_magic,       &N::draw_magic,       true,  &CGame::react_to_cast,  false));
	static_assert(row_is(Type::GetItem,    &P::draw_get_item,    &N::draw_get_item,    false, nullptr,                false));
	static_assert(row_is(Type::Damage,     &P::draw_damage,      &N::draw_damage,      true,  &CGame::react_to_hit,   true));
	static_assert(row_is(Type::DamageMove, &P::draw_damage_move, &N::draw_damage_move, true,  &CGame::react_to_hit,   true));
	static_assert(row_is(Type::AttackMove, &P::draw_attack_move, &N::draw_attack_move, true,  &CGame::react_to_swing, true));
	static_assert(row_is(Type::Dying,      &P::draw_dying,       &N::draw_dying,       true,  &CGame::react_to_dying, true));
	static_assert(row_is(Type::NullAction, nullptr,              nullptr,              false, nullptr,                true));
}

const action_handler* find_handler(int action)
{
	return find_in_table(action);
}

} // namespace hb::client::action
