#include "action_handlers.h"
#include "action_controller.h"

#include <array>
#include "../action_id_client.h"
#include "../client_magic.h"
#include "../client_skills.h"
#include "../config_manager.h"
#include "../event_list_manager.h"
#include "../floating_text_manager.h"
#include "../game.h"
#include "../game_timer.h"
#include "../inventory_manager.h"
#include "../lan_eng.h"
#include "../localization.h"
#include "../magic.h"
#include "../map_data.h"
#include "../misc.h"
#include "../player.h"
#include "../screen_on_game.h"
#include "../server_text.h"
#include "../teleport_manager.h"
#include "game/action/action_def.h"
#include "game/action/cast_range.h"
#include "input.h"
#include "reconcile.h"

#include <cstdlib>
#include <format>
#include <string>

using namespace hb::shared::action;
using namespace hb::shared::direction;

namespace hb::client::action
{

static void execute_step(CGame* game, uint16_t action_type);
static void execute_swing(CGame* game, uint16_t action_type);
static void execute_dash(CGame* game, uint16_t action_type);
static void execute_get_item(CGame* game, uint16_t action_type);
static void execute_cast(CGame* game, uint16_t action_type);

namespace act = hb::shared::action;
namespace Type = act::Type;
using P = CPlayerRenderer;
using N = CNpcRenderer;

// The executes are the old process_motion_commands command switch (C6); the draws the old
// screen_on_game_draw_objects.cpp switches; the reactions the old apply_entity_event switch; polymorph_ok the old
// process_motion_commands polymorph switch (Run, Magic and GetItem were turned into stop).
constexpr auto handlers = std::to_array<action_handler>({
	//  id               execute                draw_player           draw_npc              focus  on_event             polymorph
	{ Type::stop,        nullptr,               &P::draw_stop,        &N::draw_stop,        true,  nullptr,             true },
	{ Type::Move,        &execute_step,         &P::draw_move,        &N::draw_move,        true,  nullptr,             true },
	{ Type::Run,         &execute_step,         &P::draw_run,         &N::draw_run,         true,  nullptr,             false },
	{ Type::Attack,      &execute_swing,        &P::draw_attack,      &N::draw_attack,      true,  &react_to_swing,     true },
	{ Type::Magic,       &execute_cast,         &P::draw_magic,       &N::draw_magic,       true,  &react_to_cast,      false },
	{ Type::GetItem,     &execute_get_item,     &P::draw_get_item,    &N::draw_get_item,    false, nullptr,             false },
	{ Type::Damage,      nullptr,               &P::draw_damage,      &N::draw_damage,      true,  &react_to_hit,       true },
	{ Type::DamageMove,  &execute_step,         &P::draw_damage_move, &N::draw_damage_move, true,  &react_to_hit,       true },
	{ Type::AttackMove,  &execute_dash,         &P::draw_attack_move, &N::draw_attack_move, true,  &react_to_swing,     true },
	{ Type::Dying,       nullptr,               &P::draw_dying,       &N::draw_dying,       true,  &react_to_dying,     true },
	{ Type::NullAction,  nullptr,               nullptr,              nullptr,              false, nullptr,             true },
});

static constexpr const action_handler* find_in_table(int action)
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
static constexpr bool matches_shared_table()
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
static constexpr bool draws_are_paired()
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
static constexpr bool requests_execute()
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

static constexpr bool row_is(int action, execute_fn execute, player_draw_fn draw_player, npc_draw_fn draw_npc,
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
static_assert(row_is(Type::Move,       &execute_step,        &P::draw_move,        &N::draw_move,        true,  nullptr,            true));
static_assert(row_is(Type::Run,        &execute_step,        &P::draw_run,         &N::draw_run,         true,  nullptr,            false));
static_assert(row_is(Type::Attack,     &execute_swing,       &P::draw_attack,      &N::draw_attack,      true,  &react_to_swing,    true));
static_assert(row_is(Type::Magic,      &execute_cast,        &P::draw_magic,       &N::draw_magic,       true,  &react_to_cast,     false));
static_assert(row_is(Type::GetItem,    &execute_get_item,    &P::draw_get_item,    &N::draw_get_item,    false, nullptr,            false));
static_assert(row_is(Type::Damage,     nullptr,              &P::draw_damage,      &N::draw_damage,      true,  &react_to_hit,      true));
static_assert(row_is(Type::DamageMove, &execute_step,        &P::draw_damage_move, &N::draw_damage_move, true,  &react_to_hit,      true));
static_assert(row_is(Type::AttackMove, &execute_dash,        &P::draw_attack_move, &N::draw_attack_move, true,  &react_to_swing,    true));
static_assert(row_is(Type::Dying,      nullptr,              &P::draw_dying,       &N::draw_dying,       true,  &react_to_dying,    true));
static_assert(row_is(Type::NullAction, nullptr,              nullptr,              nullptr,              false, nullptr,            true));

const action_handler* find_handler(int action)
{
	return find_in_table(action);
}

void process_motion_commands(CGame* game, uint16_t action_type)
{
	if (teleport_manager::get().is_active()) return;

	if (game->m_player->m_Controller.get_command() != Type::stop)
	{
		if (game->m_player->m_hp <= 0) return;
		if (game->m_player->m_Controller.get_command_count() == 5) event_list_manager::get().add_event(hb::client::tr("notice.network.lag"), 10, false);
		if (game->m_player->m_Controller.is_command_available() == false) return;
		if (game->m_player->m_Controller.get_command_count() >= hb::client::action::max_in_flight) return;

		if ((game->m_player->m_player_type >= 0) && (game->m_player->m_player_type > 6))
		{
			const hb::client::action::action_handler* handler =
				hb::client::action::find_handler(game->m_player->m_Controller.get_command());
			if (handler != nullptr && !handler->polymorph_ok)
			{
				game->m_player->m_Controller.set_command(Type::stop);
			}
		}

		hb::client::clear_skill_using_status(game);

		if ((game->m_player->m_damage_move != 0) || (game->m_player->m_damage_move_amount != 0))
		{
			if (game->m_player->m_damage_move != 0)
			{
				game->m_player->m_Controller.set_command(Type::DamageMove);
				game->m_player->m_Controller.set_destination(game->m_player->m_player_x, game->m_player->m_player_y);

				if (game->m_illusion_mvt == true) {
					switch (game->m_player->m_damage_move) {
					case 1: game->m_player->m_Controller.move_destination(0, 1); break;
					case 2: game->m_player->m_Controller.move_destination(-1, 1); break;
					case 3: game->m_player->m_Controller.move_destination(-1, 0); break;
					case 4: game->m_player->m_Controller.move_destination(-1, -1); break;
					case 5: game->m_player->m_Controller.move_destination(0, -1); break;
					case 6: game->m_player->m_Controller.move_destination(1, -1); break;
					case 7: game->m_player->m_Controller.move_destination(1, 0); break;
					case 8: game->m_player->m_Controller.move_destination(1, 1); break;
					}
				}
				else {
					switch (game->m_player->m_damage_move) {
					case 1: game->m_player->m_Controller.move_destination(0, -1); break;
					case 2: game->m_player->m_Controller.move_destination(1, -1); break;
					case 3: game->m_player->m_Controller.move_destination(1, 0); break;
					case 4: game->m_player->m_Controller.move_destination(1, 1); break;
					case 5: game->m_player->m_Controller.move_destination(0, 1); break;
					case 6: game->m_player->m_Controller.move_destination(-1, 1); break;
					case 7: game->m_player->m_Controller.move_destination(-1, 0); break;
					case 8: game->m_player->m_Controller.move_destination(-1, -1); break;
					}
				}
			}

			game->get_floating_text().add_damage_from_value(game->m_player->m_damage_move_amount, damage_flag::none, false, game->m_cur_time,
				game->m_player->m_player_object_id, game->m_map_data.get());
			game->m_player->m_damage_move = 0;
			game->m_player->m_damage_move_amount = 0;
		}

		// The command's execute (action/action_handlers.h); stop, the reactions and an id with no row do nothing
		if (const hb::client::action::action_handler* handler =
			hb::client::action::find_handler(game->m_player->m_Controller.get_command());
			handler != nullptr && handler->execute != nullptr)
		{
			handler->execute(game, action_type);
		}
	}
}

/// <summary>Move, Run and a knockback (DamageMove): one step toward the destination, or stop there.</summary>
/// <tags>action, move, run, step, knockback</tags>
static void execute_step(CGame* game, uint16_t /*action_type*/)
{
	direction move_dir = direction{};
	std::string dest_name;
	short dest_owner_type = 0;
	hb::shared::entity::PlayerStatus dest_owner_status;
	bool has_owner = false;

	if (game->m_player->m_paralyze) return;
	has_owner = game->m_map_data->get_owner(game->m_player->m_Controller.get_destination_x(), game->m_player->m_Controller.get_destination_y(), dest_name, &dest_owner_type, &dest_owner_status, &game->m_comm_object_id); // v1.4

	// Tested before every step, so a bow's walk-in ends on the first tile that has its target in range
	const bool bow_in_range = game->m_player->m_Controller.stops_in_cast_range()
		&& in_cast_range(game->m_player->m_Controller.get_destination_x() - game->m_player->m_player_x,
			game->m_player->m_Controller.get_destination_y() - game->m_player->m_player_y);
	if (bow_in_range || ((game->m_player->m_player_x == game->m_player->m_Controller.get_destination_x()) && (game->m_player->m_player_y == game->m_player->m_Controller.get_destination_y())))
	{
		game->m_player->m_Controller.set_command(Type::stop);
		direction pending_dir = game->m_player->m_Controller.get_pending_stop_dir();
		if (pending_dir != 0)
		{
			game->m_player->m_player_dir = pending_dir;
			send_motion(game, Type::stop, pending_dir);
			game->m_map_data->set_owner(game->m_player->m_player_object_id, game->m_player->m_player_x, game->m_player->m_player_y,
				game->m_player->m_player_type, pending_dir, game->m_player->m_playerAppearance,
				game->m_player->m_playerStatus, game->m_player->m_player_name, Type::stop, 0, 0, 0, 0, 10);
			game->m_player->m_Controller.clear_pending_stop_dir();
		}
	}
	else if ((abs(game->m_player->m_player_x - game->m_player->m_Controller.get_destination_x()) <= 1) && (abs(game->m_player->m_player_y - game->m_player->m_Controller.get_destination_y()) <= 1) &&
		(has_owner == true) && (dest_owner_type != 0))
		game->m_player->m_Controller.set_command(Type::stop);
	else if ((abs(game->m_player->m_player_x - game->m_player->m_Controller.get_destination_x()) <= 2) && (abs(game->m_player->m_player_y - game->m_player->m_Controller.get_destination_y()) <= 2) &&
		game->m_map_data->is_move_blocked(game->m_player->m_Controller.get_destination_x(), game->m_player->m_Controller.get_destination_y()))
		game->m_player->m_Controller.set_command(Type::stop);
	else
	{
		// After a swing or a cast, walking waits out the post-action hold (the command stays, so a held button
		// walks on once it ends). A knockback (DamageMove) never waits.
		if ((game->m_player->m_Controller.get_command() != Type::DamageMove)
			&& !game->m_player->m_Controller.action().can_move(GameClock::get_time_ms()))
			return;
		if (game->m_player->m_Controller.get_command() == Type::Move)
		{
			if (config_manager::get().is_running_mode_enabled() || hb::shared::input::is_shift_down()) game->m_player->m_Controller.set_command(Type::Run);
		}
		if (game->m_player->m_Controller.get_command() == Type::Run)
		{
			if ((config_manager::get().is_running_mode_enabled() == false) && (hb::shared::input::is_shift_down() == false)) game->m_player->m_Controller.set_command(Type::Move);
			if (game->m_player->m_sp < 1) game->m_player->m_Controller.set_command(Type::Move);
		}

		move_dir = game->m_player->m_Controller.get_next_move_dir(game->m_player->m_player_x, game->m_player->m_player_y, game->m_player->m_Controller.get_destination_x(), game->m_player->m_Controller.get_destination_y(), game->m_map_data.get(), true);
		// Illusion movement
		if ((game->m_illusion_mvt == true) && (game->m_player->m_Controller.get_command() != Type::DamageMove))
		{
			move_dir = game->m_player->m_Controller.get_next_move_dir(game->m_player->m_player_x, game->m_player->m_player_y, game->m_player->m_Controller.get_destination_x(), game->m_player->m_Controller.get_destination_y(), game->m_map_data.get(), true, true);
		}
		if (move_dir != 0)
		{
			if ((game->on_game()->m_logout_count > 0) && (game->m_force_disconn == false))
			{
				game->on_game()->m_logout_count = -1;
				event_list_manager::get().add_event(hb::client::tr("notice.logout.countdown_stopped"), 10);
			}

			send_step(game, game->m_player->m_Controller.get_command(), move_dir);
		}
	}

	if (game->m_player->m_Controller.get_command() == Type::DamageMove)
	{
		game->on_game()->m_is_get_pointing_mode = false;
		game->on_game()->m_point_command_type = -1;
		hb::client::clear_skill_using_status(game);
		game->m_player->m_Controller.set_command(Type::stop);
	}
}

/// <summary>Attack: one swing at the destination tile.</summary>
/// <tags>action, attack, combat, ammo, illusion</tags>
static void execute_swing(CGame* game, uint16_t action_type)
{
	direction move_dir = direction{};

	move_dir = CMisc::get_next_move_dir(game->m_player->m_player_x, game->m_player->m_player_y, game->m_player->m_Controller.get_destination_x(), game->m_player->m_Controller.get_destination_y());
	// Illusion movement turns the swing the opposite way
	if (game->m_illusion_mvt == true)
	{
		move_dir = static_cast<direction>(move_dir + 4);
		if (move_dir > 8) move_dir = static_cast<direction>(move_dir - 8);
	}
	if (move_dir != 0)
	{
		if ((game->on_game()->m_logout_count > 0) && (game->m_force_disconn == false))
		{
			game->on_game()->m_logout_count = -1;
			event_list_manager::get().add_event(hb::client::tr("notice.logout.countdown_stopped"), 10);
		}

		if ((action_type == 2) || (action_type == 25))
		{
			if (inventory_manager::get().has_item_with_sub_type(hb::shared::item::item_sub_type::ammo) == false)
				action_type = 0;
		}
		game->m_player->m_player_dir = move_dir;
		game->m_last_attack_target_id = game->m_comm_object_id;
		send_motion(game, Type::Attack, move_dir, motion_payload{
			.target_x = static_cast<int16_t>(game->m_player->m_Controller.get_destination_x()),
			.target_y = static_cast<int16_t>(game->m_player->m_Controller.get_destination_y()),
			.attack_type = static_cast<int16_t>(action_type),
			.target_id = static_cast<uint16_t>(game->m_comm_object_id)});
		game->m_map_data->set_owner(game->m_player->m_player_object_id, game->m_player->m_player_x, game->m_player->m_player_y, game->m_player->m_player_type, game->m_player->m_player_dir,
			game->m_player->m_playerAppearance,
			game->m_player->m_playerStatus, game->m_player->m_player_name,
			Type::Attack,
			game->m_player->m_Controller.get_destination_x() - game->m_player->m_player_x, game->m_player->m_Controller.get_destination_y() - game->m_player->m_player_y, action_type);
		game->m_player->m_Controller.action().begin(Type::Attack, GameClock::get_time_ms(), hb::client::action::action_timing(*game->m_player));
	}
	game->m_player->m_Controller.set_command(Type::stop);
}

/// <summary>AttackMove: a dash one tile toward the destination with a swing.</summary>
/// <tags>action, dash, combat, illusion</tags>
static void execute_dash(CGame* game, uint16_t action_type)
{
	direction move_dir = direction{};
	std::string dest_name;
	short dest_owner_type = 0;
	hb::shared::entity::PlayerStatus dest_owner_status;
	bool has_owner = false;

	if (game->m_player->m_paralyze) return;
	has_owner = game->m_map_data->get_owner(game->m_player->m_Controller.get_destination_x(), game->m_player->m_Controller.get_destination_y(), dest_name, &dest_owner_type, &dest_owner_status, &game->m_comm_object_id);
	if ((game->m_player->m_player_x == game->m_player->m_Controller.get_destination_x()) && (game->m_player->m_player_y == game->m_player->m_Controller.get_destination_y()))
		game->m_player->m_Controller.set_command(Type::stop);
	else if ((abs(game->m_player->m_player_x - game->m_player->m_Controller.get_destination_x()) <= 1) && (abs(game->m_player->m_player_y - game->m_player->m_Controller.get_destination_y()) <= 1) &&
		(has_owner == true) && (dest_owner_type != 0))
		game->m_player->m_Controller.set_command(Type::stop);
	else
	{
		move_dir = game->m_player->m_Controller.get_next_move_dir(game->m_player->m_player_x, game->m_player->m_player_y, game->m_player->m_Controller.get_destination_x(), game->m_player->m_Controller.get_destination_y(), game->m_map_data.get(), true);
		// Illusion movement
		if (game->m_illusion_mvt == true)
		{
			move_dir = game->m_player->m_Controller.get_next_move_dir(game->m_player->m_player_x, game->m_player->m_player_y, game->m_player->m_Controller.get_destination_x(), game->m_player->m_Controller.get_destination_y(), game->m_map_data.get(), true, true);
		}
		if (move_dir != 0)
		{
			if ((game->on_game()->m_logout_count > 0) && (game->m_force_disconn == false))
			{
				game->on_game()->m_logout_count = -1;
				event_list_manager::get().add_event(hb::client::tr("notice.logout.countdown_stopped"), 10);
			}

			game->m_player->m_player_dir = move_dir;
			game->m_last_attack_target_id = game->m_comm_object_id;
			send_motion(game, Type::AttackMove, move_dir, motion_payload{
				.target_x = static_cast<int16_t>(game->m_player->m_Controller.get_destination_x()),
				.target_y = static_cast<int16_t>(game->m_player->m_Controller.get_destination_y()),
				.attack_type = static_cast<int16_t>(action_type),
				.target_id = static_cast<uint16_t>(game->m_comm_object_id)});
			switch (move_dir) {
			case direction::north:	game->m_player->m_player_y--; break;
			case direction::northeast:	game->m_player->m_player_y--; game->m_player->m_player_x++;	break;
			case direction::east:	game->m_player->m_player_x++; break;
			case direction::southeast:	game->m_player->m_player_x++; game->m_player->m_player_y++;	break;
			case direction::south:	game->m_player->m_player_y++; break;
			case direction::southwest:	game->m_player->m_player_x--; game->m_player->m_player_y++;	break;
			case direction::west:	game->m_player->m_player_x--; break;
			case direction::northwest:	game->m_player->m_player_x--; game->m_player->m_player_y--;	break;
			default: break;
			}

			game->m_map_data->set_owner(game->m_player->m_player_object_id, game->m_player->m_player_x, game->m_player->m_player_y, game->m_player->m_player_type, game->m_player->m_player_dir,
				game->m_player->m_playerAppearance,
				game->m_player->m_playerStatus, game->m_player->m_player_name,
				game->m_player->m_Controller.get_command(), game->m_player->m_Controller.get_destination_x() - game->m_player->m_player_x, game->m_player->m_Controller.get_destination_y() - game->m_player->m_player_y, action_type);
			game->m_player->m_Controller.action().begin(Type::AttackMove, GameClock::get_time_ms(), hb::client::action::action_timing(*game->m_player));
			game->m_player->m_Controller.set_prev_move(game->m_player->m_player_x, game->m_player->m_player_y);
		}
	}
	game->m_player->m_Controller.set_command(Type::stop);
}

/// <summary>GetItem: picks up what lies under the player.</summary>
/// <tags>action, pickup, ground item</tags>
static void execute_get_item(CGame* game, uint16_t /*action_type*/)
{
	if ((game->on_game()->m_logout_count > 0) && (game->m_force_disconn == false))
	{
		game->on_game()->m_logout_count = -1;
		event_list_manager::get().add_event(hb::client::tr("notice.logout.countdown_stopped"), 10);
	}

	send_motion(game, Type::GetItem, game->m_player->m_player_dir);
	game->m_map_data->set_owner(game->m_player->m_player_object_id, game->m_player->m_player_x, game->m_player->m_player_y, game->m_player->m_player_type, game->m_player->m_player_dir,
		game->m_player->m_playerAppearance,
		game->m_player->m_playerStatus, game->m_player->m_player_name,
		Type::GetItem, 0, 0, 0);
	game->m_player->m_Controller.action().begin(Type::GetItem, GameClock::get_time_ms(), hb::client::action::action_timing(*game->m_player));
	game->m_player->m_Controller.set_command(Type::stop);
}

/// <summary>Magic: plays the cast animation of the spell being cast.</summary>
/// <tags>action, magic, spell, targeting mode</tags>
static void execute_cast(CGame* game, uint16_t /*action_type*/)
{
	std::string text;

	if ((game->on_game()->m_logout_count > 0) && (game->m_force_disconn == false))
	{
		game->on_game()->m_logout_count = -1;
		event_list_manager::get().add_event(hb::client::tr("notice.logout.countdown_stopped"), 10);
	}

	send_motion(game, Type::Magic, game->m_player->m_player_dir, motion_payload{.magic_type = static_cast<int16_t>(game->m_casting_magic_type)});
	game->m_map_data->set_owner(game->m_player->m_player_object_id, game->m_player->m_player_x, game->m_player->m_player_y, game->m_player->m_player_type, game->m_player->m_player_dir,
		game->m_player->m_playerAppearance,
		game->m_player->m_playerStatus, game->m_player->m_player_name,
		Type::Magic, game->m_casting_magic_type, 0, 0);
	game->m_player->m_Controller.action().begin(Type::Magic, GameClock::get_time_ms(), hb::client::action::action_timing(*game->m_player));
	// Targeting mode starts only when the cast was not interrupted by damage
	if (game->on_game()->m_point_command_type >= 100 && game->on_game()->m_point_command_type < 200)
		game->on_game()->m_is_get_pointing_mode = true;
	game->m_player->m_Controller.set_command(Type::stop);
	game->get_floating_text().remove_by_object_id(game->m_player->m_player_object_id);
	if (const CMagic* magic = hb::client::magic_config(game, game->m_casting_magic_type))
	{
		text = hb::client::tr("floating.magic.cast_name",
			{{"spell", hb::client::server_text::text(magic->m_name_key)}});
		game->get_floating_text().add_notify_text(notify_text_type::magic_cast_name, text, GameClock::get_time_ms(),
			game->m_player->m_player_object_id, game->m_map_data.get());
	}
}

} // namespace hb::client::action
