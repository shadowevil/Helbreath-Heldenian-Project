#include "game.h"
#include "fixed_text.h"
#include "action/action_handlers.h"
#include "action/action_controller.h"
#include "client_items.h"
#include "magic_casting_system.h"
#include "player_controller.h"
#include "map_data.h"
#include "misc.h"
#include "direction_helpers.h"
#include "action/intent_resolver.h"
#include "action/reconcile.h"
#include "action_id.h"
#include "audio_manager.h"
#include "client_skills.h"
#include "config_manager.h"
#include "cursor_target.h"
#include "dialog_box_ids.h"
#include "dialog_box_item_drop_amount.h"
#include "dialog_box_manager.h"
#include "dialog_box_npc_action_query.h"
#include "dialog_box_party.h"
#include "event_list_manager.h"
#include "game_mode_manager.h"
#include "game_timer.h"
#include "global_def.h"
#include "input.h"
#include "input_state_helper.h"
#include "lan_eng.h"
#include "localization.h"
#include "owner_type.h"
#include "packet/shared_packets.h"
#include "packet_send_helpers.h"
#include "screen_on_game.h"
#include "spectate_view.h"
#include "teleport_manager.h"
#include "text_field_renderer.h"
#include "text_input_manager.h"
#include "ui_edges.h"

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string>

using namespace hb::shared::net;
using namespace hb::shared::action;
using namespace hb::shared::direction;
using namespace hb::shared::item;

CPlayerController::CPlayerController()
{
	reset();
}

void CPlayerController::reset()
{
	clear_destination();
	m_command = 0;
	m_action.reset();
	m_prev_move_x = -1;
	m_prev_move_y = -1;
	m_is_prev_move_blocked = false;
	m_player_turn = 0;
	m_pending_stop_dir = direction{};
}

direction CPlayerController::get_next_move_dir(short sX, short sY, short dstX, short dstY,
                                        CMapData* map_data, bool move_check, bool mim)
{
	direction dir, tmp_dir;
	int aX, aY, dX, dY;
	int i;

	if ((sX == dstX) && (sY == dstY)) return direction{};

	dX = sX;
	dY = sY;

	if (mim == false)
		dir = CMisc::get_next_move_dir(dX, dY, dstX, dstY);
	else
		dir = CMisc::get_next_move_dir(dstX, dstY, dX, dY);

	if (dir < 1 || dir > 8) return direction{};

	if (m_player_turn == 0)
	{
		for (i = dir; i <= dir + 2; i++)
		{
			tmp_dir = static_cast<direction>(i);
			if (tmp_dir > 8) tmp_dir = static_cast<direction>(tmp_dir - 8);
			aX = hb::shared::direction::OffsetX[tmp_dir];
			aY = hb::shared::direction::OffsetY[tmp_dir];
			if (((dX + aX) == m_prev_move_x) && ((dY + aY) == m_prev_move_y) && (m_is_prev_move_blocked == true) && (move_check == true))
			{
				m_is_prev_move_blocked = false;
			}
			else if (map_data->get_is_locatable(dX + aX, dY + aY) == true)
			{
				if (map_data->is_teleport_loc(dX + aX, dY + aY) == true)
				{
					return tmp_dir;
				}
				else return tmp_dir;
			}
		}
	}

	if (m_player_turn == 1)
	{
		for (i = dir; i >= dir - 2; i--)
		{
			tmp_dir = static_cast<direction>(i);
			if (tmp_dir < 1) tmp_dir = static_cast<direction>(tmp_dir + 8);
			aX = hb::shared::direction::OffsetX[tmp_dir];
			aY = hb::shared::direction::OffsetY[tmp_dir];
			if (((dX + aX) == m_prev_move_x) && ((dY + aY) == m_prev_move_y) && (m_is_prev_move_blocked == true) && (move_check == true))
			{
				m_is_prev_move_blocked = false;
			}
			else if (map_data->get_is_locatable(dX + aX, dY + aY) == true)
			{
				if (map_data->is_teleport_loc(dX + aX, dY + aY) == true)
				{
					return tmp_dir;
				}
				else return tmp_dir;
			}
		}
	}

	return direction{};
}

void CPlayerController::calculate_player_turn(short playerX, short playerY, CMapData* map_data)
{
	direction dir;
	short sX, sY, cnt1, cnt2;

	sX = playerX;
	sY = playerY;
	cnt1 = 0;
	m_player_turn = 0;

	while (1)
	{
		dir = get_next_move_dir(sX, sY, m_dest_x, m_dest_y, map_data);
		if (dir == 0) break;
		hb::shared::direction::ApplyOffset(dir, sX, sY);
		cnt1++;
		if (cnt1 > 30) break;
	}

	sX = playerX;
	sY = playerY;
	cnt2 = 0;
	m_player_turn = 1;

	while (1)
	{
		dir = get_next_move_dir(sX, sY, m_dest_x, m_dest_y, map_data);
		if (dir == 0) break;
		hb::shared::direction::ApplyOffset(dir, sX, sY);
		cnt2++;
		if (cnt2 > 30) break;
	}

	if (cnt1 > cnt2)
		m_player_turn = 0;
	else
		m_player_turn = 1;
}

namespace hb::client
{
	namespace act = hb::client::action;

	void point_command_handler(CGame* game, int indexX, int indexY, char item_id)
	{
		if ((game->on_game()->m_point_command_type >= 100) && (game->on_game()->m_point_command_type < 200))
		{
			// The object under the cursor, for auto-aim (lag compensation): the server snaps the aim to its current tile
			uint16_t target_object_id = 0;
			const FocusedObject& focused = CursorTarget::GetFocusedObject();
			if (focused.m_valid && (focused.m_type == FocusedObjectType::Player || focused.m_type == FocusedObjectType::NPC))
			{
				target_object_id = focused.m_object_id;
			}
			hb::client::send_cast_magic(game, static_cast<int16_t>(indexX), static_cast<int16_t>(indexY),
				static_cast<int16_t>(game->on_game()->m_point_command_type - 100), target_object_id);
		}
		else if ((game->on_game()->m_point_command_type >= 0) && (game->on_game()->m_point_command_type < 50))
		{
			{
				auto pkt = hb::net::make_common_request<hb::net::PacketRequestUseItem>(CommonType::ReqUseItem);
				pkt.item_index = static_cast<uint8_t>(game->on_game()->m_point_command_type);
				pkt.target_x = static_cast<int16_t>(indexX);
				pkt.target_y = static_cast<int16_t>(indexY);
				pkt.dest_item_index = item_id;
				game->send_game_packet(pkt);
			}

			const CItem* point_item = game->m_player->m_item_list[game->on_game()->m_point_command_type].get();
			CItem* cfg_pt = (point_item != nullptr) ? hb::client::get_item_config(game, point_item->m_id_num) : nullptr;
			if (cfg_pt && cfg_pt->get_item_type() == hb::shared::item::item_type::tool)
				game->on_game()->m_skill_using_status = true;
		}
		else if (game->on_game()->m_point_command_type == 200) // Normal Hand
		{
			if ((game->m_mc_name.size() == 0) || (game->m_mc_name == game->m_player->m_player_name) || (game->m_mc_name[0] == '_'))
			{
				game->get_dialog_box_manager().get_dialog_as<DialogBox_Party>(DialogBoxId::Party)->m_mode = DialogBox_Party::mode::main_menu;
				audio_manager::get().play_game_sound(sound_type::effect, 14, 5);
				event_list_manager::get().add_event(hb::client::tr("notice.party.no_inviter_selected"), 10);
			}
			else
			{
				game->get_dialog_box_manager().get_dialog_as<DialogBox_Party>(DialogBoxId::Party)->m_mode = DialogBox_Party::mode::join_requested;
				audio_manager::get().play_game_sound(sound_type::effect, 14, 5);
				game->get_dialog_box_manager().get_dialog_as<DialogBox_Party>(DialogBoxId::Party)->m_leader_name = game->m_mc_name.substr(0, 31);
				{
					auto pkt = hb::net::make_common_request<hb::net::PacketRequestPartyInvite>(CommonType::RequestPartyInvite);
					hb::client::write_fixed_text(pkt.name, game->m_mc_name);
					game->send_game_packet(pkt);
				}
				return;
			}
		}
	}

	/// <summary>Handles a left click in the world: ends a spell-targeting click, picks up from the player's own tile, opens an NPC's action menu, or sets an attack or move command; returns true when nothing more runs this frame.</summary>
	/// <tags>click, pointing mode, npc menu, pickup, attack, move</tags>
	/// <remarks>Held-click actions wait 750 ms after a magic cast.</remarks>
	static bool process_left_click(CGame* game, short mouse_x, short mouse_y, short tile_x, short tile_y, uint32_t current_time, uint16_t& action_type)
	{
		std::string name;
		short object_type = 0, dialog_x = 0, dialog_y = 0;
		hb::shared::entity::PlayerStatus object_status;

		if (game->on_game()->m_is_get_pointing_mode == true)
		{
			if ((game->m_mcx != 0) || (game->m_mcy != 0))
				point_command_handler(game, game->m_mcx, game->m_mcy);
			else point_command_handler(game, tile_x, tile_y);

			game->m_player->m_Controller.action().begin_point_command(GameClock::get_time_ms());
			game->on_game()->m_is_get_pointing_mode = false;
			game->on_game()->m_magic_cast_time = current_time;  // Track when magic was cast
			return true;
		}

		if (game->on_game()->m_magic_cast_time > 0 && (current_time - game->on_game()->m_magic_cast_time) < 750) return true;

		if ((game->m_mcx != 0) || (game->m_mcy != 0))
			game->m_map_data->get_owner(game->m_mcx, game->m_mcy - 1, name, &object_type, &object_status, &game->m_comm_object_id); // v1.4
		const auto own_tile_has_item = [game]()
		{
			const int cell_x = game->m_player->m_player_x - game->m_map_data->m_pivot_x;
			const int cell_y = game->m_player->m_player_y - game->m_map_data->m_pivot_y;
			if (cell_x < 0 || cell_x >= hb::client::config::MapDataSizeX || cell_y < 0 || cell_y >= hb::client::config::MapDataSizeY) return false;
			return hb::client::get_item_config(game, game->m_map_data->m_data[cell_x][cell_y].m_item_id) != nullptr;
		};
		if (game->m_mc_name == game->m_player->m_player_name && (object_type <= 6 || own_tile_has_item()))
		{
			if ((game->m_player->m_player_type >= 1) && (game->m_player->m_player_type <= 6)/* && (!m_player->m_playerAppearance.is_walking)*/)
			{
				game->m_player->m_Controller.set_command(Type::GetItem);
				game->m_player->m_Controller.set_destination(game->m_player->m_player_x, game->m_player->m_player_y);
			}
		}
		else
		{
			if (game->m_mc_name == game->m_player->m_player_name) game->m_mcy -= 1;
			if ((game->m_mcx != 0) && (game->m_mcy != 0)) // m_mcx, m_mcy
			{
				if (hb::shared::input::is_ctrl_down() == true)
				{
					game->m_map_data->get_owner(game->m_mcx, game->m_mcy, name, &object_type, &object_status, &game->m_comm_object_id);
					if (object_status.invisibility) return true;
					if ((object_type == 15) || (object_type == 20) || (object_type == 24)) return true;
					act::attack_target(*game, act::click_kind::ctrl_left, object_type, action_type);
				}
				else // CTRL not pressed
				{
					short npc_config_id = -1;
					game->m_map_data->get_owner(game->m_mcx, game->m_mcy, name, &object_type, &object_status, &game->m_comm_object_id, &npc_config_id);
					if (object_type >= 10 || ((object_type >= 1) && (object_type <= 6)))
					{
						switch (object_type) { 	// CLEROTH - NPC TALK
						case hb::shared::owner::ShopKeeper: // ShopKeeper-W�
						{
							auto* npcDlg = game->get_dialog_box_manager().get_dialog_as<DialogBox_NpcActionQuery>(DialogBoxId::NpcActionQuery);
							npcDlg->enable_with_target(5, 11, npc_config_id, 15, game->m_comm_object_id, 0, 0, npc_config_id);
							dialog_x = mouse_x - 117;
							dialog_y = mouse_y - 50;
							hb::client::ui_edges().place_inside(dialog_x, dialog_y, 235, 100);
							npcDlg->m_x = dialog_x;
							npcDlg->m_y = dialog_y;
						}	break;

						case hb::shared::owner::Gandalf: // Gandlf
						{
							auto* npcDlg = game->get_dialog_box_manager().get_dialog_as<DialogBox_NpcActionQuery>(DialogBoxId::NpcActionQuery);
							npcDlg->enable_with_target(0, 16, 0, 19, game->m_comm_object_id, 0, 0, npc_config_id);
							dialog_x = mouse_x - 117;
							dialog_y = mouse_y - 50;
							hb::client::ui_edges().place_inside(dialog_x, dialog_y, 235, 100);
							npcDlg->m_x = dialog_x;
							npcDlg->m_y = dialog_y;
						}	break;

						case hb::shared::owner::Howard: // Howard
						{
							auto* npcDlg = game->get_dialog_box_manager().get_dialog_as<DialogBox_NpcActionQuery>(DialogBoxId::NpcActionQuery);
							npcDlg->enable_with_target(0, 14, 0, 20, game->m_comm_object_id, 0, 0, npc_config_id);
							dialog_x = mouse_x - 117;
							dialog_y = mouse_y - 50;
							hb::client::ui_edges().place_inside(dialog_x, dialog_y, 235, 100);
							npcDlg->m_x = dialog_x;
							npcDlg->m_y = dialog_y;
							game->get_dialog_box_manager().m_give_item.action_type = 20;
							game->get_dialog_box_manager().m_give_item.object_id = game->m_comm_object_id;
							game->get_dialog_box_manager().m_give_item.target_x = game->m_mcx;
							game->get_dialog_box_manager().m_give_item.target_y = game->m_mcy;
						}	break;

						case hb::shared::owner::Tom: // Tom
						{
							auto* npcDlg = game->get_dialog_box_manager().get_dialog_as<DialogBox_NpcActionQuery>(DialogBoxId::NpcActionQuery);
							npcDlg->enable_with_target(5, 11, npc_config_id, 24, game->m_comm_object_id, 0, 0, npc_config_id);
							dialog_x = mouse_x - 117;
							dialog_y = mouse_y - 50;
							hb::client::ui_edges().place_inside(dialog_x, dialog_y, 235, 100);
							npcDlg->m_x = dialog_x;
							npcDlg->m_y = dialog_y;
							game->get_dialog_box_manager().m_give_item.action_type = 24;
							game->get_dialog_box_manager().m_give_item.object_id = game->m_comm_object_id;
							game->get_dialog_box_manager().m_give_item.target_x = game->m_mcx;
							game->get_dialog_box_manager().m_give_item.target_y = game->m_mcy;
						}	break;

						case hb::shared::owner::William: // William
						{
							auto* npcDlg = game->get_dialog_box_manager().get_dialog_as<DialogBox_NpcActionQuery>(DialogBoxId::NpcActionQuery);
							npcDlg->enable_with_target(0, 13, 0, 25, game->m_comm_object_id, 0, 0, npc_config_id);
							dialog_x = mouse_x - 117;
							dialog_y = mouse_y - 50;
							hb::client::ui_edges().place_inside(dialog_x, dialog_y, 235, 100);
							npcDlg->m_x = dialog_x;
							npcDlg->m_y = dialog_y;
						}	break;

						case hb::shared::owner::Kennedy: // Kennedy
						{
							auto* npcDlg = game->get_dialog_box_manager().get_dialog_as<DialogBox_NpcActionQuery>(DialogBoxId::NpcActionQuery);
							npcDlg->enable_with_target(0, 7, 0, 26, game->m_comm_object_id, 0, 0, npc_config_id);
							dialog_x = mouse_x - 117;
							dialog_y = mouse_y - 50;
							hb::client::ui_edges().place_inside(dialog_x, dialog_y, 235, 100);
							npcDlg->m_x = dialog_x;
							npcDlg->m_y = dialog_y;
						}	break;

						case hb::shared::owner::Guard: // Guard
							if (!IsHostile(object_status.relationship) && (!game->m_player->m_is_combat_mode))
							{
								auto* npcDlg = game->get_dialog_box_manager().get_dialog_as<DialogBox_NpcActionQuery>(DialogBoxId::NpcActionQuery);
								npcDlg->enable_with_target(4, 0, 0, 21, game->m_comm_object_id, 0, 0, npc_config_id);
								dialog_x = mouse_x - 117;
								dialog_y = mouse_y - 50;
								hb::client::ui_edges().place_inside(dialog_x, dialog_y, 235, 100);
								npcDlg->m_x = dialog_x;
								npcDlg->m_y = dialog_y;
							}
							break;
						case hb::shared::owner::McGaffin: // McGaffin
						case hb::shared::owner::Perry: // Perry
						case hb::shared::owner::Devlin: // Devlin
							if (!game->m_player->m_is_combat_mode)
							{
								auto* npcDlg = game->get_dialog_box_manager().get_dialog_as<DialogBox_NpcActionQuery>(DialogBoxId::NpcActionQuery);
								npcDlg->enable_with_target(4, 0, 0, object_type, game->m_comm_object_id, 0, 0, npc_config_id);
								dialog_x = mouse_x - 117;
								dialog_y = mouse_y - 50;
								hb::client::ui_edges().place_inside(dialog_x, dialog_y, 235, 100);
								npcDlg->m_x = dialog_x;
								npcDlg->m_y = dialog_y;
							}
							break;

						case hb::shared::owner::Unicorn: // Unicorn
							if (!game->m_player->m_is_combat_mode)
							{
								auto* npcDlg = game->get_dialog_box_manager().get_dialog_as<DialogBox_NpcActionQuery>(DialogBoxId::NpcActionQuery);
								npcDlg->enable_with_target(4, 0, 0, 32, game->m_comm_object_id, 0, 0, npc_config_id);
								dialog_x = mouse_x - 117;
								dialog_y = mouse_y - 50;
								hb::client::ui_edges().place_inside(dialog_x, dialog_y, 235, 100);
								npcDlg->m_x = dialog_x;
								npcDlg->m_y = dialog_y;
							}
							break;

						case hb::shared::owner::Gail: // Snoopy: Gail
						{
							auto* npcDlg = game->get_dialog_box_manager().get_dialog_as<DialogBox_NpcActionQuery>(DialogBoxId::NpcActionQuery);
							npcDlg->enable_with_target(6, 0, 0, 90, game->m_comm_object_id, 0, 0, npc_config_id);
							dialog_x = mouse_x - 117;
							dialog_y = mouse_y - 50;
							hb::client::ui_edges().place_inside(dialog_x, dialog_y, 235, 100);
							npcDlg->m_x = dialog_x;
							npcDlg->m_y = dialog_y;
						}	break;

						default: // Other mobs
							if (!IsHostile(object_status.relationship)) break;
							if ((object_type >= 1) && (object_type <= 6) && (game->m_player->m_force_attack == false)) break;
							act::attack_target(*game, act::click_kind::left, object_type, action_type);
							break;
						}
					}
					else {
						act::walk_to(*game, game->m_mcx, game->m_mcy, action_type);
					}
				}
			}
			else
			{
				act::walk_to(*game, tile_x, tile_y, action_type);
			}
		}
		return false;
	}

	/// <summary>Handles a right click in the world: with quick actions a right click on self picks up; otherwise it stops, leaves spell-targeting mode and turns, attacks or acts on what is under the cursor.</summary>
	/// <tags>right click, quick actions, pickup, turn, pointing mode</tags>
	static bool process_right_click(CGame* game, short mouse_x, short mouse_y, short tile_x, short tile_y, uint32_t current_time, uint16_t& action_type)
	{
		std::string name;
		short object_type = 0;
		hb::shared::entity::PlayerStatus object_status;
		direction move_dir = direction{};
		char abs_x = 0, abs_y = 0;

		if (config_manager::get().is_quick_actions_enabled() &&
			game->m_mc_name == game->m_player->m_player_name &&
			(game->m_player->m_player_type >= 1) && (game->m_player->m_player_type <= 6))
		{
			game->m_player->m_Controller.set_command(Type::GetItem);
			game->m_player->m_Controller.set_destination(game->m_player->m_player_x, game->m_player->m_player_y);
			return false;
		}
		else
		{
			game->m_player->m_Controller.set_command(Type::stop);
			if (game->on_game()->m_is_get_pointing_mode == true)
			{
				game->on_game()->m_is_get_pointing_mode = false;
				event_list_manager::get().add_event(hb::client::tr("notice.action.canceled"), 10);
			}
			if (game->m_player->m_Controller.is_command_available() == false) return true;
			if (game->m_player->m_Controller.get_command_count() >= hb::client::action::max_in_flight) return true;

			if ((game->m_mcx != 0) && (game->m_mcy != 0))
			{
				abs_x = abs(game->m_player->m_player_x - game->m_mcx);
				abs_y = abs(game->m_player->m_player_y - game->m_mcy);
				if (abs_x == 0 && abs_y == 0) return true;

				if (hb::shared::input::is_ctrl_down() == true)
				{
					game->m_map_data->get_owner(game->m_mcx, game->m_mcy, name, &object_type, &object_status, &game->m_comm_object_id);
					if (object_status.invisibility) return true;
					if ((object_type == 15) || (object_type == 20) || (object_type == 24)) return true;

					act::attack_target(*game, act::click_kind::right, object_type, action_type);
				}
				else // CTRL not pressed
				{
					game->m_map_data->get_owner(game->m_mcx, game->m_mcy, name, &object_type, &object_status, &game->m_comm_object_id);
					if (object_type >= 10 || ((object_type >= 1) && (object_type <= 6))) {
						switch (object_type) {
						case hb::shared::owner::ShopKeeper:
						case hb::shared::owner::Gandalf:
						case hb::shared::owner::Howard:
						case hb::shared::owner::Tom:
						case hb::shared::owner::William:
						case hb::shared::owner::Kennedy: // npcs
							break;

						default: // All "normal mobs"
							if (!IsHostile(object_status.relationship)) break;
							if ((object_type >= 1) && (object_type <= 6) && (game->m_player->m_force_attack == false)) break;
							act::attack_target(*game, act::click_kind::right, object_type, action_type);
							break;
						}
					}
				}
			}
			else
			{
				move_dir = CMisc::get_next_move_dir(game->m_player->m_player_x, game->m_player->m_player_y, tile_x, tile_y);
				if (game->m_player->m_hp <= 0) return true;
				if (move_dir == 0) return true;
				if (game->m_player->m_player_dir == move_dir) return true;
				hb::client::clear_skill_using_status(game);
				game->m_player->m_player_dir = move_dir;
				hb::client::action::send_motion(game, Type::stop, game->m_player->m_player_dir);

				game->m_map_data->set_owner(game->m_player->m_player_object_id, game->m_player->m_player_x, game->m_player->m_player_y, game->m_player->m_player_type, game->m_player->m_player_dir,
					game->m_player->m_playerAppearance,
					game->m_player->m_playerStatus, game->m_player->m_player_name,
					game->m_player->m_Controller.get_command(), 0, 0, 0, 0,
					10);
				game->m_player->m_Controller.action().begin(Type::stop, GameClock::get_time_ms(), hb::client::action::action_timing(*game->m_player));
				return true;
			}
		} // close else block for "not clicking on self"
		return false;
	}

	/// <summary>True when this update sends the teleport request: a living, free player with no motion in flight and no teleport under way, on a teleport tile the server has not refused.</summary>
	/// <tags>teleport tile, request, rejected tile</tags>
	static bool teleport_awaits_request(const CGame* game)
	{
		const short x = game->m_player->m_player_x;
		const short y = game->m_player->m_player_y;
		const auto& controller = game->m_player->m_Controller;
		const auto& teleport = teleport_manager::get();
		return game->m_map_data->is_teleport_loc(x, y)
			&& controller.is_command_available()
			&& controller.get_command_count() == 0
			&& game->m_player->m_hp > 0
			&& game->m_player->m_damage_move == 0
			&& !teleport.is_active()
			&& !teleport.is_requested()
			&& !teleport.is_rejected_tile(x, y);
	}

	/// <summary>Ends a dialog drag where it is: the drop amount dialog takes text again and the guide map docks to the nearest corner.</summary>
	/// <tags>dialog drag, drop amount, guide map, dock</tags>
	static void finish_dialog_drag(CGame* game, short mouse_x, short mouse_y)
	{
		if ((CursorTarget::GetSelectedType() == SelectedObjectType::DialogBox) &&
			(CursorTarget::get_selected_id() == 17) && game->get_dialog_box_manager().is_enabled(DialogBoxId::ItemDropExternal) && (game->get_dialog_box_manager().get_dialog_as<DialogBox_ItemDropAmount>(DialogBoxId::ItemDropExternal)->m_mode == DialogBox_ItemDropAmount::mode::selected))
		{	// Query Drop Item Amount
			const short dialog_x = game->get_dialog_box_manager().get_dialog_box(DialogBoxId::ItemDropExternal)->m_x;
			const short dialog_y = game->get_dialog_box_manager().get_dialog_box(DialogBoxId::ItemDropExternal)->m_y;
			text_input_manager::get().start_input(dialog_x + 40, dialog_y + 57, CGame::AmountStringMaxLen, game->m_amount_string, false, hb::client::digits_only);
			game->get_dialog_box_manager().get_dialog_as<DialogBox_ItemDropAmount>(DialogBoxId::ItemDropExternal)->m_mode = DialogBox_ItemDropAmount::mode::input;
		}

		if (CursorTarget::get_selected_id() == 9)
		{
			// Snap to the nearest corner the guide map docks to (widget_origin): the window's side edges, the
			// window's top, the HUD's top
			auto* guide_map = game->get_dialog_box_manager().get_dialog_box(DialogBoxId::GuideMap);
			const hb::client::window_edges edges = hb::client::ui_edges();
			guide_map->m_x = static_cast<short>((mouse_x < LOGICAL_WIDTH() / 2) ? edges.left : edges.right - guide_map->m_size_x);
			guide_map->m_y = static_cast<short>((mouse_y < LOGICAL_HEIGHT() / 2) ? edges.top : (LOGICAL_HEIGHT() - ICON_PANEL_HEIGHT()) - guide_map->m_size_y);
		}
	}

	/// <summary>Drops the dialog press or drag the teleport interrupts; an item goes back to its place. The held button reaches nothing until it is released.</summary>
	/// <tags>dialog drag, teleport, item drag, mouse button</tags>
	static void cancel_dialog_drag(CGame* game, short mouse_x, short mouse_y)
	{
		if (CursorTarget::GetCursorStatus() == CursorStatus::Dragging && CursorTarget::GetSelectedType() == SelectedObjectType::DialogBox)
			finish_dialog_drag(game, mouse_x, mouse_y);
		CursorTarget::clear_selection();
		CursorTarget::set_cursor_status(CursorStatus::AwaitRelease);
	}

	/// <summary>Dialog input only, nothing pressed: a left press goes to the dialogs (read_only: only the bag and the
	/// character sheet may pick an item up, d-180; anywhere else it is let go at once), a right press closes the dialog
	/// under it.</summary>
	/// <tags>mouse, dialog input, spectate, text input</tags>
	static void dialog_input_idle(CGame* game, char left_button, char right_button, bool read_only)
	{
		DialogBoxManager& dialogs = game->get_dialog_box_manager();
		if (left_button != 0)
		{
			const int pressed_dialog = dialogs.dialog_at_mouse();
			const int result = dialogs.handle_mouse_down();
			if (read_only && (CursorTarget::GetSelectedType() == SelectedObjectType::Item)
				&& (pressed_dialog != DialogBoxId::Inventory) && (pressed_dialog != DialogBoxId::CharacterInfo))
			{
				CursorTarget::clear_selection();
				CursorTarget::set_cursor_status(CursorStatus::AwaitRelease);
			}
			else
				CursorTarget::set_cursor_status((result != 0) ? CursorStatus::Selected : CursorStatus::Pressed);
		}
		else if (right_button != 0)
			dialogs.handle_right_click(GameClock::get_time_ms());
	}

	/// <summary>Dialog input only, a held item let go: it lands on the dialog under the mouse, or goes back; never on the
	/// world.</summary>
	/// <tags>mouse, dialog input, item drag, text input</tags>
	static void dialog_input_release_item(CGame* game)
	{
		if (CursorTarget::GetSelectedType() == SelectedObjectType::Item)
			game->get_dialog_box_manager().handle_dragging_item_release();
	}

	/// <summary>Spectating, a held item let go (d-180): a bag item dropped on the bag moves there on this screen only (the
	/// bag sends nothing while spectating); anything else, an equipped item included, goes back where it was.</summary>
	/// <tags>mouse, dialog input, item drag, spectate, read-only</tags>
	static void dialog_input_release_item_local(CGame* game)
	{
		if (CursorTarget::GetSelectedType() != SelectedObjectType::Item) return;
		const int item_id = CursorTarget::get_selected_id();
		if ((item_id < 0) || (item_id >= hb::shared::limits::MaxItems) || game->m_is_item_equipped[item_id]) return;
		DialogBoxManager& dialogs = game->get_dialog_box_manager();
		if (dialogs.dialog_at_mouse() == DialogBoxId::Inventory)
			dialogs.handle_item_drop(DialogBoxId::Inventory);
	}

	/// <summary>Dialog input only, a press on a dialog: released, a click (a double-click too unless read_only, as the full
	/// processor reads it); moved, a dialog or item drag.</summary>
	/// <tags>mouse, dialog input, dialog drag</tags>
	static void dialog_input_selected(CGame* game, short mouse_x, short mouse_y, char left_button, bool read_only)
	{
		DialogBoxManager& dialogs = game->get_dialog_box_manager();
		if (left_button == 0)
		{
			CursorTarget::set_cursor_status(CursorStatus::Null);
			const uint32_t current_time = GameClock::get_time_ms();
			const bool stat_dialog = (dialogs.is_enabled(DialogBoxId::LevelUpSetting) && (CursorTarget::get_selected_id() == 12))
				|| (dialogs.is_enabled(DialogBoxId::ChangeStatsMajestic) && (CursorTarget::get_selected_id() == 42));
			const bool double_click = !read_only && !stat_dialog
				&& ((current_time - CursorTarget::get_selection_click_time()) < input_config::double_click_time_ms)
				&& (abs(mouse_x - CursorTarget::get_selection_click_x()) <= input_config::double_click_tolerance)
				&& (abs(mouse_y - CursorTarget::get_selection_click_y()) <= input_config::double_click_tolerance);
			bool double_click_consumed = false;
			if (double_click)
			{
				CursorTarget::reset_selection_click_time();
				double_click_consumed = dialogs.handle_double_click();
			}
			if (!double_click_consumed)
				dialogs.handle_click();
			CursorTarget::record_selection_click(mouse_x, mouse_y, current_time);
			if (!read_only && !double_click_consumed)
				dialog_input_release_item(game);
			CursorTarget::clear_selection();
			return;
		}
		const bool draggable = (CursorTarget::GetSelectedType() == SelectedObjectType::DialogBox)
			|| (CursorTarget::GetSelectedType() == SelectedObjectType::Item);
		if (draggable &&
			((abs(CursorTarget::get_prev_x() - mouse_x) > input_config::double_click_tolerance) ||
			(abs(CursorTarget::get_prev_y() - mouse_y) > input_config::double_click_tolerance)))
		{
			CursorTarget::set_cursor_status(CursorStatus::Dragging);
			CursorTarget::set_prev_position(mouse_x, mouse_y);
		}
	}

	/// <summary>Dialog input only, a drag: held, a dialog follows the mouse (not the fixed HUD panel); released, the dialog
	/// lands, or the item lands on a dialog (read_only: only a bag item on the bag, locally) or goes back.</summary>
	/// <tags>mouse, dialog input, dialog drag, item drag</tags>
	static void dialog_input_dragging(CGame* game, short mouse_x, short mouse_y, char left_button, bool read_only)
	{
		DialogBoxManager& dialogs = game->get_dialog_box_manager();
		if (left_button != 0)
		{
			if ((CursorTarget::GetSelectedType() == SelectedObjectType::DialogBox) && (CursorTarget::get_selected_id() != DialogBoxId::HudPanel))
			{
				if (auto* drag_dlg = dialogs.get_dialog_box(CursorTarget::get_selected_id()))
				{
					drag_dlg->m_x = mouse_x - CursorTarget::get_drag_dist_x();
					drag_dlg->m_y = mouse_y - CursorTarget::get_drag_dist_y();
					dialogs.clamp_position(drag_dlg);
				}
			}
			CursorTarget::set_prev_position(mouse_x, mouse_y);
			return;
		}
		CursorTarget::set_cursor_status(CursorStatus::Null);
		if (CursorTarget::GetSelectedType() == SelectedObjectType::DialogBox)
			finish_dialog_drag(game, mouse_x, mouse_y);
		if (read_only)
			dialog_input_release_item_local(game);
		else
			dialog_input_release_item(game);
		CursorTarget::clear_selection();
	}

	/// <summary>command_processor when only dialogs take input: while spectating (HH-0679, read_only: no double-click,
	/// item drags local to the bag, d-180) and while a chat or other text input is active (d-178). Dialogs take presses,
	/// clicks and right-clicks and their windows drag; nothing reaches the world.</summary>
	/// <tags>mouse, dialog input, spectate, text input, read-only</tags>
	static void dialog_input_only(CGame* game, short mouse_x, short mouse_y, char left_button, char right_button, bool read_only)
	{
		switch (CursorTarget::GetCursorStatus())
		{
		case CursorStatus::Null: dialog_input_idle(game, left_button, right_button, read_only); return;
		case CursorStatus::AwaitRelease: if (!hb::client::mouse_button_held()) CursorTarget::set_cursor_status(CursorStatus::Null); return;
		case CursorStatus::Pressed: if (left_button == 0) CursorTarget::set_cursor_status(CursorStatus::Null); return;
		case CursorStatus::Selected: dialog_input_selected(game, mouse_x, mouse_y, left_button, read_only); return;
		case CursorStatus::Dragging: dialog_input_dragging(game, mouse_x, mouse_y, left_button, read_only); return;
		}
	}

	/// <summary>The world input and the motion of command_processor, after the cursor states: a click while a step runs
	/// (quick actions), a turn while locked, a knockback, a waiting teleport, a world click, then the motion under way.
	/// With no buttons down it only plays what is already under way.</summary>
	/// <tags>mouse, world input, motion</tags>
	static void process_world_input_and_motion(CGame* game, short mouse_x, short mouse_y, short tile_x, short tile_y,
		char left_button, char right_button, uint32_t current_time)
	{
		uint16_t action_type = 0;
		direction move_dir = direction{};

		if (game->m_player->m_Controller.is_command_available() == false)
		{
			char cmd = game->m_player->m_Controller.get_command();
			if (config_manager::get().is_quick_actions_enabled() && is_step(cmd))
			{
				if (left_button != 0)
				{
					if (game->m_mc_name == game->m_player->m_player_name)
					{
						if ((game->m_player->m_player_type >= 1) && (game->m_player->m_player_type <= 6))
						{
							game->m_player->m_Controller.set_command(Type::GetItem);
							game->m_player->m_Controller.set_destination(game->m_player->m_player_x, game->m_player->m_player_y);
							return;
						}
					}
					// A bow's walk-in keeps its target while the button is still down on it, so a click that outlasts its
					// first frame still stops at range
					const uint16_t walk_target_id = game->m_player->m_Controller.get_walk_target_id();
					if (game->m_player->m_Controller.stops_in_cast_range() && (walk_target_id != 0)
						&& (CursorTarget::GetFocusedObject().m_object_id == walk_target_id))
						game->m_player->m_Controller.set_destination(game->m_mcx, game->m_mcy, true, walk_target_id);
					else
						game->m_player->m_Controller.set_destination(tile_x, tile_y);
					game->m_player->m_Controller.action().reset_retries();
				}
				else if (right_button != 0)
				{
					if (game->m_mc_name == game->m_player->m_player_name)
					{
						if ((game->m_player->m_player_type >= 1) && (game->m_player->m_player_type <= 6))
						{
							game->m_player->m_Controller.set_command(Type::GetItem);
							game->m_player->m_Controller.set_destination(game->m_player->m_player_x, game->m_player->m_player_y);
							return;
						}
					}
					game->m_player->m_Controller.set_destination(game->m_player->m_player_x, game->m_player->m_player_y);
					direction pending_dir = CMisc::get_next_move_dir(game->m_player->m_player_x, game->m_player->m_player_y, tile_x, tile_y);
					if (pending_dir != 0) game->m_player->m_Controller.set_pending_stop_dir(pending_dir);
				}
			}
			else if (config_manager::get().is_quick_actions_enabled() && right_button != 0 && cmd == Type::stop && !game->on_game()->m_is_get_pointing_mode)
			{
				// The shared table's blocking rows (attack, cast, pickup, hit) are the actions a turn may not cut
				if (!game->m_player->m_Controller.action().can_turn_while_locked())
					return;
				move_dir = CMisc::get_next_move_dir(game->m_player->m_player_x, game->m_player->m_player_y, tile_x, tile_y);
				if (move_dir != 0 && game->m_player->m_player_dir != move_dir)
				{
					game->m_player->m_player_dir = move_dir;
					hb::client::action::send_motion(game, Type::stop, move_dir);
					game->m_map_data->set_owner(game->m_player->m_player_object_id, game->m_player->m_player_x, game->m_player->m_player_y,
						game->m_player->m_player_type, move_dir, game->m_player->m_playerAppearance,
						game->m_player->m_playerStatus, game->m_player->m_player_name, Type::stop, 0, 0, 0, 0, 10);
					game->m_player->m_Controller.action().begin_turn_while_locked(current_time);
				}
			}
			return;
		}
		if (game->m_player->m_hp <= 0) return;

		if (teleport_manager::get().is_active())
			return;

		if (game->m_player->m_damage_move != 0)
		{
			game->m_player->m_Controller.set_command(Type::DamageMove);
			hb::client::action::process_motion_commands(game, action_type); return;
		}

		if (teleport_awaits_request(game))
			teleport_manager::get().request_teleport_and_wait_data();

		if (left_button != 0)
		{
			if (process_left_click(game, mouse_x, mouse_y, tile_x, tile_y, current_time, action_type)) return;
		}
		else if (right_button != 0)
		{
			if (process_right_click(game, mouse_x, mouse_y, tile_x, tile_y, current_time, action_type)) return;
		}

		hb::client::action::process_motion_commands(game, action_type);
	}

	void command_processor(CGame* game, short mouse_x, short mouse_y, short tile_x, short tile_y, char left_button, char right_button)
	{
		// Spectating: only the dialogs take input, and nothing of the watched player's moves here (HH-0679)
		if (spectate::is_active())
		{
			dialog_input_only(game, mouse_x, mouse_y, left_button, right_button, true);
			return;
		}
		uint32_t current_time = GameClock::get_time_ms();
		// Typing in chat or another text field: only the dialogs take input (d-178); a walk, knockback or teleport already
		// under way still plays
		if (text_input_manager::get().is_active())
		{
			dialog_input_only(game, mouse_x, mouse_y, left_button, right_button, false);
			process_world_input_and_motion(game, mouse_x, mouse_y, tile_x, tile_y, 0, 0, current_time);
			return;
		}
		uint16_t action_type = 0;
		int result = 0;

		if (hb::shared::input::is_alt_down()) // [ALT]
			game->m_player->m_super_attack_mode = true;
		else game->m_player->m_super_attack_mode = false;

		switch (CursorTarget::GetCursorStatus()) {
		case CursorStatus::Null:
			if (left_button != 0)
			{
				result = game->get_dialog_box_manager().handle_mouse_down();
				if (result == 1)
				{
					CursorTarget::set_cursor_status(CursorStatus::Selected);
					return;
				}
				else if (result == -1)
				{
					// A scroll or slider claimed the press: Selected stops it being processed again
					CursorTarget::set_cursor_status(CursorStatus::Selected);
					return;
				}
				else if (result == 0)
				{
					CursorTarget::set_cursor_status(CursorStatus::Pressed);
				}
			}
			else if (right_button != 0)
			{
				if (game->get_dialog_box_manager().handle_right_click(current_time)) return;
			}
			break;
		case CursorStatus::AwaitRelease:
			if (!hb::client::mouse_button_held())
				CursorTarget::set_cursor_status(CursorStatus::Null);
			left_button = 0;
			right_button = 0;
			break;
		case CursorStatus::Pressed:
			if (left_button == 0) // Normal Click
			{
				CursorTarget::set_cursor_status(CursorStatus::Null);
			}
			break;
		case CursorStatus::Selected:
			if (left_button == 0)
			{
				CursorTarget::set_cursor_status(CursorStatus::Null);
				bool double_click_consumed = false;
				if (((game->get_dialog_box_manager().is_enabled(DialogBoxId::LevelUpSetting) != true) || (CursorTarget::get_selected_id() != 12))
					&& ((game->get_dialog_box_manager().is_enabled(DialogBoxId::ChangeStatsMajestic) != true) || (CursorTarget::get_selected_id() != 42)))
				{
					if (((current_time - CursorTarget::get_selection_click_time()) < input_config::double_click_time_ms) 	// Double Click
						&& (abs(mouse_x - CursorTarget::get_selection_click_x()) <= input_config::double_click_tolerance)
						&& (abs(mouse_y - CursorTarget::get_selection_click_y()) <= input_config::double_click_tolerance))
					{
						CursorTarget::reset_selection_click_time(); // reset to prevent triple-click
						double_click_consumed = game->get_dialog_box_manager().handle_double_click();
						if (!double_click_consumed)
							game->get_dialog_box_manager().handle_click();
					}
					else // Click
					{
						game->get_dialog_box_manager().handle_click();
					}
				}
				else
				{
					game->get_dialog_box_manager().handle_click();
				}
				CursorTarget::record_selection_click(mouse_x, mouse_y, current_time);
				if (!double_click_consumed && CursorTarget::GetSelectedType() == SelectedObjectType::Item)
				{
					if (!game->get_dialog_box_manager().handle_dragging_item_release())
					{
						if (auto* on_game = GameModeManager::get_active_screen_as<Screen_OnGame>())
							on_game->item_drop_external_screen(static_cast<char>(CursorTarget::get_selected_id()), mouse_x, mouse_y);
					}
				}
				CursorTarget::clear_selection();
				return;
			}
			else 			// v2.05 01-11-30
			{
				if (teleport_awaits_request(game))
				{
					cancel_dialog_drag(game, mouse_x, mouse_y);
					left_button = 0;
					right_button = 0;
					break;
				}

				if ((abs(CursorTarget::get_prev_x() - mouse_x) > input_config::double_click_tolerance) ||
					(abs(CursorTarget::get_prev_y() - mouse_y) > input_config::double_click_tolerance))
				{
					CursorTarget::set_cursor_status(CursorStatus::Dragging);
					CursorTarget::set_prev_position(mouse_x, mouse_y);
					if ((CursorTarget::GetSelectedType() == SelectedObjectType::DialogBox) &&
						(CursorTarget::get_selected_id() == 30))
					{
					}

					if ((CursorTarget::GetSelectedType() == SelectedObjectType::DialogBox) &&
						(CursorTarget::get_selected_id() == 17) && (game->get_dialog_box_manager().get_dialog_as<DialogBox_ItemDropAmount>(DialogBoxId::ItemDropExternal)->m_mode == DialogBox_ItemDropAmount::mode::input))
					{
						text_input_manager::get().end_input();
						game->get_dialog_box_manager().get_dialog_as<DialogBox_ItemDropAmount>(DialogBoxId::ItemDropExternal)->m_mode = DialogBox_ItemDropAmount::mode::selected;
					}
					return;
				}
				if (is_step(game->m_player->m_Controller.get_command())) { hb::client::action::process_motion_commands(game, action_type); return; }
				return;
			}
			break;
		case CursorStatus::Dragging:
			if (left_button != 0)
			{
				if (teleport_awaits_request(game))
				{
					cancel_dialog_drag(game, mouse_x, mouse_y);
					left_button = 0;
					right_button = 0;
					break;
				}
				if (CursorTarget::GetSelectedType() == SelectedObjectType::DialogBox)
				{
					// HudPanel is fixed and cannot be moved
					if (CursorTarget::get_selected_id() != DialogBoxId::HudPanel)
					{
						auto* drag_dlg = game->get_dialog_box_manager().get_dialog_box(CursorTarget::get_selected_id());
						if (drag_dlg) {
							drag_dlg->m_x = mouse_x - CursorTarget::get_drag_dist_x();
							drag_dlg->m_y = mouse_y - CursorTarget::get_drag_dist_y();
							game->get_dialog_box_manager().clamp_position(drag_dlg);
						}
					}
				}
				CursorTarget::set_prev_position(mouse_x, mouse_y);

				if (is_step(game->m_player->m_Controller.get_command())) { hb::client::action::process_motion_commands(game, action_type); return; }
				return;
			}
			if (left_button == 0) {
				CursorTarget::set_cursor_status(CursorStatus::Null);
				switch (CursorTarget::GetSelectedType()) {
				case SelectedObjectType::DialogBox:
					finish_dialog_drag(game, mouse_x, mouse_y);
					CursorTarget::clear_selection();
					break;

				case SelectedObjectType::Item:
					if (!game->get_dialog_box_manager().handle_dragging_item_release())
					{
						if (auto* on_game = GameModeManager::get_active_screen_as<Screen_OnGame>())
							on_game->item_drop_external_screen(static_cast<char>(CursorTarget::get_selected_id()), mouse_x, mouse_y);
					}
					CursorTarget::clear_selection();
					break;

				default:
					CursorTarget::clear_selection();
					break;
				}
				return;
			}
			break;
		}

		process_world_input_and_motion(game, mouse_x, mouse_y, tile_x, tile_y, left_button, right_button, current_time);
	}
}
