#include "game.h"
#include "fixed_text.h"
#include "teleport_manager.h"
#include "event_list_manager.h"
#include "network_message_manager.h"
#include "packet/shared_packets.h"
#include "lan_eng.h"
#include "localization.h"
#include "dialog_box_ids.h"
#include "dialog_box_constructor.h"
#include "dialog_box_manager.h"
#include "packet_send_helpers.h"
#include <string_view>
#include <algorithm>
#include <cstddef>
#include <cstdio>
#include <cmath>
#include <format>
#include <string>
#include <cstdlib>
#include "screen_on_game.h"
#include "audio_manager.h"

using namespace hb::shared::net;

namespace NetworkMessageHandlers {
	static void crusade_contribution_result(CGame* game, int war_contribution);
	static void crusade_war_result(CGame* game, int winner_side);
	static void meteor_strike_coming(CGame* game, int code);
	static void grand_magic_result(CGame* game, std::string_view map_name, int ares_crusade_points, int elv_crusade_points, int ares_industry_points, int elv_industry_points, int ares_crusade_casualties, int ares_industry_casualties, int elv_crusade_casualties, int elv_industry_casualties);

	void HandleCrusade(CGame* game, char* data, uint32_t msg_size)
	{
		const auto* pkt = hb::net::PacketCast<hb::net::PacketNotifyCrusadeState>(data, msg_size);
		if (!pkt) return;
		const bool active = (pkt->active != 0);
		const int duty = pkt->duty;

		if (game->on_game()->m_is_crusade_mode == false)
		{
			if (active) // begin crusade
			{
				game->on_game()->m_is_crusade_mode = true;
				game->m_player->m_crusade_duty = duty;
				if ((game->m_player->m_crusade_duty != 3) && (game->m_player->m_citizen == true))
					request_map_status(game, "middleland", 3);
				if (game->m_player->m_crusade_duty != 0)
					game->get_dialog_box_manager().enable_dialog_box(DialogBoxId::CrusadeJob, 2, duty, 0);
				else game->get_dialog_box_manager().enable_dialog_box(DialogBoxId::CrusadeJob, 1, 0, 0);

				if (game->m_player->m_citizen == false) game->get_dialog_box_manager().enable_dialog_box(DialogBoxId::Text, 800, 0, 0);
				else if (game->m_player->m_aresden == true) game->get_dialog_box_manager().enable_dialog_box(DialogBoxId::Text, 801, 0, 0);
				else if (game->m_player->m_aresden == false) game->get_dialog_box_manager().enable_dialog_box(DialogBoxId::Text, 802, 0, 0);

				if (game->m_player->m_citizen == false) hb::client::set_top_msg(game, NOTIFY_MSG_CRUSADESTART_NONE, 10);
				else if (!game->m_game_msg_list[9].empty()) hb::client::set_top_msg(game, game->m_game_msg_list[9].c_str(), 10);
				audio_manager::get().play_game_sound(sound_type::effect, 25, 0, 0);
			}
		}
		else
		{
			if (!active) // crusade finished: the winner arrives as CrusadeResult
			{
				game->on_game()->m_is_crusade_mode = false;
				game->m_player->m_crusade_duty = 0;
				if (!game->m_game_msg_list[57].empty()) hb::client::set_top_msg(game, game->m_game_msg_list[57].c_str(), 8);
			}
			else if (game->m_player->m_crusade_duty != duty)
			{
				game->m_player->m_crusade_duty = duty;
				game->get_dialog_box_manager().enable_dialog_box(DialogBoxId::CrusadeJob, 2, duty, 0);
				audio_manager::get().play_game_sound(sound_type::effect, 25, 0, 0);
			}
		}
	}

	void HandleCrusadeResult(CGame* game, char* data, uint32_t msg_size)
	{
		const auto* pkt = hb::net::PacketCast<hb::net::PacketNotifyCrusadeResult>(data, msg_size);
		if (!pkt) return;
		crusade_war_result(game, pkt->winner_side);
	}

	void HandleCrusadeContribution(CGame* game, char* data, uint32_t msg_size)
	{
		const auto* pkt = hb::net::PacketCast<hb::net::PacketNotifyCrusadeContribution>(data, msg_size);
		if (!pkt) return;
		crusade_contribution_result(game, pkt->contribution);
	}

	void HandleGrandMagicResult(CGame* game, char* data, uint32_t msg_size)
	{
		const auto* pkt = hb::net::PacketCast<hb::net::PacketNotifyGrandMagicReport>(data, msg_size);
		if (!pkt) return;
		const std::string_view txt = hb::client::read_fixed_text(pkt->map_name);

		// Only the strike points the server set are read; the rest stay 0.
		int values[4]{};
		const int set_points = std::min<int>(pkt->strike_point_count, 4);
		for (int i = 0; i < set_points; i++)
			values[i] = pkt->structure_hp[i];

		grand_magic_result(game, txt, pkt->crashed_structures, pkt->structure_damage, pkt->casualties,
			pkt->active_structures, values[0], values[1], values[2], values[3]);
	}

	void HandleMeteorStrikeComing(CGame* game, char* data, uint32_t msg_size)
	{
		int v1;
		const auto* pkt = hb::net::PacketCast<hb::net::PacketNotifyMeteorStrikeComing>(data, msg_size);
		if (!pkt) return;
		v1 = pkt->phase;
		meteor_strike_coming(game, v1);
		audio_manager::get().play_game_sound(sound_type::effect, 25, 0, 0);
	}

	void HandleMeteorStrikeHit(CGame* game, char* data, uint32_t msg_size)
	{
		int i;
		if (!game->m_game_msg_list[17].empty()) hb::client::set_top_msg(game, game->m_game_msg_list[17].c_str(), 5);
		for (i = 0; i < 36; i++)
			game->m_effect_manager->add_effect(EffectType::METEOR_FLYING, game->m_Camera.get_x() + (rand() % LOGICAL_MAX_X()), game->m_Camera.get_y() + (rand() % LOGICAL_MAX_Y()), 0, 0, -(rand() % 80));
	}

	void HandleCannotConstruct(CGame* game, char* data, uint32_t msg_size)
	{
		short v1;
		const auto* pkt = hb::net::PacketCast<hb::net::PacketNotifyCannotConstruct>(data, msg_size);
		if (!pkt) return;
		v1 = static_cast<short>(pkt->reason);
		hb::client::cannot_construct(game, v1);
		audio_manager::get().play_game_sound(sound_type::effect, 25, 0, 0);
	}

	void HandleConstructionPoint(CGame* game, char* data, uint32_t msg_size)
	{
		short v1, v2, v3;
		std::string txt;
		const auto* pkt = hb::net::PacketCast<hb::net::PacketNotifyConstructionPoint>(data, msg_size);
		if (!pkt) return;
		v1 = static_cast<short>(pkt->construction_point);
		v2 = static_cast<short>(pkt->war_contribution);
		v3 = static_cast<short>(pkt->notify_type);

		if (v3 == 0) {
			if ((v1 > game->m_player->m_construction_point) && (v2 > game->m_player->m_war_contribution)) {
				if (!game->m_game_msg_list[13].empty() && !game->m_game_msg_list[21].empty()) {
					txt = std::format("{} +{}, {} +{}", game->m_game_msg_list[13], (v1 - game->m_player->m_construction_point), game->m_game_msg_list[21], (v2 - game->m_player->m_war_contribution));
					hb::client::set_top_msg(game, txt.c_str(), 5);
				}
				audio_manager::get().play_game_sound(sound_type::effect, 23, 0, 0);
			}

			if ((v1 > game->m_player->m_construction_point) && (v2 == game->m_player->m_war_contribution)) {
				if (game->m_player->m_crusade_duty == 3) {
					if (!game->m_game_msg_list[13].empty()) {
						txt = std::format("{} +{}", game->m_game_msg_list[13], v1 - game->m_player->m_construction_point);
						hb::client::set_top_msg(game, txt.c_str(), 5);
					}
					audio_manager::get().play_game_sound(sound_type::effect, 23, 0, 0);
				}
			}

			if ((v1 == game->m_player->m_construction_point) && (v2 > game->m_player->m_war_contribution)) {
				if (!game->m_game_msg_list[21].empty()) {
					txt = std::format("{} +{}", game->m_game_msg_list[21], v2 - game->m_player->m_war_contribution);
					hb::client::set_top_msg(game, txt.c_str(), 5);
				}
				audio_manager::get().play_game_sound(sound_type::effect, 23, 0, 0);
			}

			if (v1 < game->m_player->m_construction_point) {
				if (game->m_player->m_crusade_duty == 3) {
					if (!game->m_game_msg_list[13].empty()) {
						txt = std::format("{} -{}", game->m_game_msg_list[13], game->m_player->m_construction_point - v1);
						hb::client::set_top_msg(game, txt.c_str(), 5);
					}
					audio_manager::get().play_game_sound(sound_type::effect, 25, 0, 0);
				}
			}

			if (v2 < game->m_player->m_war_contribution) {
				if (!game->m_game_msg_list[21].empty()) {
					txt = std::format("{} -{}", game->m_game_msg_list[21], game->m_player->m_war_contribution - v2);
					hb::client::set_top_msg(game, txt.c_str(), 5);
				}
				audio_manager::get().play_game_sound(sound_type::effect, 24, 0, 0);
			}
		}

		game->m_player->m_construction_point = v1;
		game->m_player->m_war_contribution = v2;
	}

	void HandleNoMoreCrusadeStructure(CGame* game, char* data, uint32_t msg_size)
	{
		if (!game->m_game_msg_list[12].empty()) hb::client::set_top_msg(game, game->m_game_msg_list[12].c_str(), 5);
		audio_manager::get().play_game_sound(sound_type::effect, 25, 0, 0);
	}

	void HandleEnergySphereGoalIn(CGame* game, char* data, uint32_t msg_size)
	{
		int v2, v3;
		std::string txt;
		const auto* pkt = hb::net::PacketCast<hb::net::PacketNotifyEnergySphereGoal>(data, msg_size);
		if (!pkt) return;
		v2 = pkt->side;
		v3 = pkt->goal;
		const std::string_view name = hb::client::read_fixed_text(pkt->name);

		if (v2 == v3)
		{
			audio_manager::get().play_game_sound(sound_type::effect, 24, 0);
			if (name == game->m_player->m_player_name)
			{
				event_list_manager::get().add_event(hb::client::tr("notice.crusade.sphere.enemy_portal_penalty"), 10);
				game->m_player->m_contribution = std::max(static_cast<int>(pkt->contribution), 0);
				game->m_contribution_price = 0;
			}
			else {
				if (game->m_player->m_aresden == true) txt = std::format(NOTIFY_MSG_HANDLER34, name);
				else if (game->m_player->m_aresden == false) txt = std::format(NOTIFY_MSG_HANDLER34_ELV, name);
				if (!txt.empty()) event_list_manager::get().add_event(txt.c_str(), 10);
			}
		}
		else
		{
			audio_manager::get().play_game_sound(sound_type::effect, 23, 0);
			if (name == game->m_player->m_player_name)
			{
				switch (game->m_player->m_player_type) {
				case 1:
				case 2:
				case 3:
					audio_manager::get().play_game_sound(sound_type::character, 21, 0);
					break;
				case 4:
				case 5:
				case 6:
					audio_manager::get().play_game_sound(sound_type::character, 22, 0);
					break;
				}
				event_list_manager::get().add_event(hb::client::tr("notice.crusade.sphere.portal_reward"), 10);
				game->m_player->m_contribution = std::max(static_cast<int>(pkt->contribution), 0);
			}
			else
			{
				if (v3 == 1)
				{
					txt = std::format(NOTIFY_MSG_HANDLER36, name);
					event_list_manager::get().add_event(txt.c_str(), 10);
				}
				else if (v3 == 2)
				{
					txt = std::format(NOTIFY_MSG_HANDLER37, name);
					event_list_manager::get().add_event(txt.c_str(), 10);
				}
			}
		}
	}

	void HandleEnergySphereCreated(CGame* game, char* data, uint32_t msg_size)
	{
		int v1, v2;
		std::string txt;
		const auto* pkt = hb::net::PacketCast<hb::net::PacketNotifyEnergySphereCreated>(data, msg_size);
		if (!pkt) return;
		v1 = pkt->x;
		v2 = pkt->y;
		txt = std::format(NOTIFY_MSG_HANDLER38, v1, v2);
		event_list_manager::get().add_event(txt.c_str(), 10);
		event_list_manager::get().add_event(hb::client::tr("notice.crusade.sphere.reward_instructions"), 10);
	}

	static void crusade_contribution_result(CGame* game, int war_contribution)
	{
		game->get_dialog_box_manager().disable_dialog_box(DialogBoxId::Text);
		for (int i = 0; i < game_limits::max_text_dlg_lines; i++)
		{
			game->on_game()->m_msg_text_list[i].clear();
		}
		if (war_contribution > 0)
		{
			audio_manager::get().play_game_sound(sound_type::effect, 23, 0, 0);
			audio_manager::get().play_game_sound(sound_type::character, 21, 0, 0);
			audio_manager::get().play_game_sound(sound_type::character, 22, 0, 0);
			game->on_game()->m_msg_text_list[0] = game->m_game_msg_list[22]; // Congratulations! Your nation
			game->on_game()->m_msg_text_list[1] = game->m_game_msg_list[23]; // was victory in the battle!
			game->on_game()->m_msg_text_list[2] = " ";
			game->on_game()->m_msg_text_list[3] = game->m_game_msg_list[24]; // As a victorious citizen
			game->on_game()->m_msg_text_list[4] = game->m_game_msg_list[25]; // You will receive
			game->on_game()->m_msg_text_list[5] = game->m_game_msg_list[26]; // a prize
			game->on_game()->m_msg_text_list[6] = " ";
			game->on_game()->m_msg_text_list[7] = game->m_game_msg_list[27]; // Experience point of the battle contribution:
			game->on_game()->m_msg_text_list[8] = std::format("+{} exp Points!", war_contribution);
			for (int i = 9; i < 18; i++)
				game->on_game()->m_msg_text_list[i] = " ";

		}
		else if (war_contribution < 0)
		{
			audio_manager::get().play_game_sound(sound_type::effect, 24, 0, 0);
			audio_manager::get().play_game_sound(sound_type::character, 12, 0, 0);
			audio_manager::get().play_game_sound(sound_type::character, 13, 0, 0);
			game->on_game()->m_msg_text_list[0] = game->m_game_msg_list[28]; // Unfortunately! Your country
			game->on_game()->m_msg_text_list[1] = game->m_game_msg_list[29]; // have lost the all out war.
			game->on_game()->m_msg_text_list[2] = " ";
			game->on_game()->m_msg_text_list[3] = game->m_game_msg_list[30]; // As a losser citizen;
			game->on_game()->m_msg_text_list[4] = game->m_game_msg_list[31]; // the prize that accomplishes
			game->on_game()->m_msg_text_list[5] = game->m_game_msg_list[32]; // will not be given.
			game->on_game()->m_msg_text_list[6] = " ";
			game->on_game()->m_msg_text_list[7] = game->m_game_msg_list[33]; // I hope you to win
			game->on_game()->m_msg_text_list[8] = game->m_game_msg_list[34]; // in the next battle
			for (int i = 9; i < 18; i++)
				game->on_game()->m_msg_text_list[i] = " ";
		}
		else if (war_contribution == 0)
		{
			audio_manager::get().play_game_sound(sound_type::effect, 25, 0, 0);
			game->on_game()->m_msg_text_list[0] = game->m_game_msg_list[50]; // The battle that you have participated
			game->on_game()->m_msg_text_list[1] = game->m_game_msg_list[51]; // is already finished;
			game->on_game()->m_msg_text_list[2] = game->m_game_msg_list[52]; //
			game->on_game()->m_msg_text_list[3] = " ";
			game->on_game()->m_msg_text_list[4] = game->m_game_msg_list[53]; // You must connect after finishing
			game->on_game()->m_msg_text_list[5] = game->m_game_msg_list[54]; // the previous and before starting
			game->on_game()->m_msg_text_list[6] = game->m_game_msg_list[55]; // the next battle so you can receive
			game->on_game()->m_msg_text_list[7] = game->m_game_msg_list[56]; // the prize
			for (int i = 8; i < 18; i++)
				game->on_game()->m_msg_text_list[i] = " ";
		}
		game->get_dialog_box_manager().enable_dialog_box(DialogBoxId::Text, 0, 0, 0);
	}

	static void crusade_war_result(CGame* game, int winner_side)
	{
		int player_side = 0;
		game->get_dialog_box_manager().disable_dialog_box(DialogBoxId::Text);
		for (int i = 0; i < game_limits::max_text_dlg_lines; i++)
		{
			game->on_game()->m_msg_text_list[i].clear();
		}
		if (game->m_player->m_citizen == false) player_side = 0;
		else if (game->m_player->m_aresden == true) player_side = 1;
		else if (game->m_player->m_aresden == false) player_side = 2;
		if (player_side == 0)
		{
			switch (winner_side) {
			case 0:
				audio_manager::get().play_game_sound(sound_type::effect, 25, 0, 0);
				game->on_game()->m_msg_text_list[0] = game->m_game_msg_list[35]; // All out war finished!
				game->on_game()->m_msg_text_list[1] = game->m_game_msg_list[36]; // There was a draw in the
				game->on_game()->m_msg_text_list[2] = game->m_game_msg_list[37]; // battle
				game->on_game()->m_msg_text_list[3] = " ";
				break;
			case 1:
				audio_manager::get().play_game_sound(sound_type::effect, 25, 0, 0);
				game->on_game()->m_msg_text_list[0] = game->m_game_msg_list[35]; // All out war finished!
				game->on_game()->m_msg_text_list[1] = game->m_game_msg_list[38]; // Aresden was victorious
				game->on_game()->m_msg_text_list[2] = game->m_game_msg_list[39]; // and put an end to the war
				game->on_game()->m_msg_text_list[3] = " ";
				break;
			case 2:
				audio_manager::get().play_game_sound(sound_type::effect, 25, 0, 0);
				game->on_game()->m_msg_text_list[0] = game->m_game_msg_list[35]; // All out war finished!
				game->on_game()->m_msg_text_list[1] = game->m_game_msg_list[40]; // Elvine was victorious
				game->on_game()->m_msg_text_list[2] = game->m_game_msg_list[41]; // and put an end to the war
				game->on_game()->m_msg_text_list[3] = " ";
				break;
			}
			for (int i = 4; i < 18; i++)
				game->on_game()->m_msg_text_list[i] = " ";
		}
		else
		{
			if (winner_side == 0)
			{
				audio_manager::get().play_game_sound(sound_type::effect, 25, 0, 0);
				game->on_game()->m_msg_text_list[0] = game->m_game_msg_list[35]; // All out war finished!
				game->on_game()->m_msg_text_list[1] = game->m_game_msg_list[36]; // There was a draw in the
				game->on_game()->m_msg_text_list[2] = game->m_game_msg_list[37]; // battle
				game->on_game()->m_msg_text_list[3] = " ";
				for (int i = 4; i < 18; i++)
					game->on_game()->m_msg_text_list[i] = " ";
			}
			else
			{
				if (winner_side == player_side)
				{
					audio_manager::get().play_game_sound(sound_type::effect, 23, 0, 0);
					audio_manager::get().play_game_sound(sound_type::character, 21, 0, 0);
					audio_manager::get().play_game_sound(sound_type::character, 22, 0, 0);
					switch (winner_side) {
					case 1:
						game->on_game()->m_msg_text_list[0] = game->m_game_msg_list[35]; // All out war finished!;
						game->on_game()->m_msg_text_list[1] = game->m_game_msg_list[38]; // Aresden was victorious;
						game->on_game()->m_msg_text_list[2] = game->m_game_msg_list[39]; // and put an end to the war
						game->on_game()->m_msg_text_list[3] = " ";
						game->on_game()->m_msg_text_list[4] = game->m_game_msg_list[42]; // Congratulations!
						game->on_game()->m_msg_text_list[5] = game->m_game_msg_list[43]; // As a victorious citizen
						game->on_game()->m_msg_text_list[6] = game->m_game_msg_list[44]; // You will receive
						game->on_game()->m_msg_text_list[7] = game->m_game_msg_list[45]; // a prize
						break;
					case 2:
						game->on_game()->m_msg_text_list[0] = game->m_game_msg_list[35]; // All out war finished!
						game->on_game()->m_msg_text_list[1] = game->m_game_msg_list[40]; // Elvine was victorious
						game->on_game()->m_msg_text_list[2] = game->m_game_msg_list[41]; // and put an end to the war
						game->on_game()->m_msg_text_list[3] = " ";
						game->on_game()->m_msg_text_list[4] = game->m_game_msg_list[42]; // Congratulations!
						game->on_game()->m_msg_text_list[5] = game->m_game_msg_list[43]; // As a victorious citizen
						game->on_game()->m_msg_text_list[6] = game->m_game_msg_list[44]; // You will receive
						game->on_game()->m_msg_text_list[7] = game->m_game_msg_list[45]; // a prize
						break;
					}
					for (int i = 8; i < 18; i++)
						game->on_game()->m_msg_text_list[i] = " ";
				}
				else if (winner_side != player_side)
				{
					audio_manager::get().play_game_sound(sound_type::effect, 24, 0, 0);
					audio_manager::get().play_game_sound(sound_type::character, 12, 0, 0);
					audio_manager::get().play_game_sound(sound_type::character, 13, 0, 0);
					switch (winner_side) {
					case 1:
						game->on_game()->m_msg_text_list[0] = game->m_game_msg_list[35]; // All out war finished!
						game->on_game()->m_msg_text_list[1] = game->m_game_msg_list[38]; // Aresden was victorious;
						game->on_game()->m_msg_text_list[2] = game->m_game_msg_list[39]; // and put an end to the war
						game->on_game()->m_msg_text_list[3] = " ";
						game->on_game()->m_msg_text_list[4] = game->m_game_msg_list[46]; // Unfortunately,
						game->on_game()->m_msg_text_list[5] = game->m_game_msg_list[47]; // As a losser citizen
						game->on_game()->m_msg_text_list[6] = game->m_game_msg_list[48]; // the prize that accomplishes
						game->on_game()->m_msg_text_list[7] = game->m_game_msg_list[49]; // will not be given.
						break;
					case 2:
						game->on_game()->m_msg_text_list[0] = game->m_game_msg_list[35]; // All out war finished!
						game->on_game()->m_msg_text_list[1] = game->m_game_msg_list[40]; // Elvine was victorious
						game->on_game()->m_msg_text_list[2] = game->m_game_msg_list[41]; // and put an end to the war
						game->on_game()->m_msg_text_list[3] = " ";
						game->on_game()->m_msg_text_list[4] = game->m_game_msg_list[46]; // Unfortunately,
						game->on_game()->m_msg_text_list[5] = game->m_game_msg_list[47]; // As a losser citizen
						game->on_game()->m_msg_text_list[6] = game->m_game_msg_list[48]; // the prize that accomplishes
						game->on_game()->m_msg_text_list[7] = game->m_game_msg_list[49]; // will not be given.
						break;
					}
					for (int i = 8; i < 18; i++)
						game->on_game()->m_msg_text_list[i] = " ";
				}
			}
		}
		game->get_dialog_box_manager().enable_dialog_box(DialogBoxId::Text, 0, 0, 0);
		game->get_dialog_box_manager().disable_crusade_dialogs();
	}

	static void meteor_strike_coming(CGame* game, int code)
	{
		switch (code) {
		case 1: //
			hb::client::set_top_msg(game, game->m_game_msg_list[0].c_str(), 5);
			break;
		case 2: //
			hb::client::set_top_msg(game, game->m_game_msg_list[10].c_str(), 10);
			break;
		case 3: //
			hb::client::set_top_msg(game, game->m_game_msg_list[91].c_str(), 5);
			break;
		case 4: //
			hb::client::set_top_msg(game, game->m_game_msg_list[11].c_str(), 10);
			break;
		}
	}

	/// <summary>Builds the crusade result text for a map (aresden or elvine): each side's crusade and industry points and structure casualties, with a victory or defeat message and sound for citizens, then opens the text dialog.</summary>
	/// <tags>crusade, grand magic, war result, aresden, elvine</tags>
	static void grand_magic_result(CGame* game, std::string_view map_name, int ares_crusade_points, int elv_crusade_points, int ares_industry_points, int elv_industry_points, int ares_crusade_casualties, int ares_industry_casualties, int elv_crusade_casualties, int elv_industry_casualties)
	{
		int text_index = 0;

		for (int i = 0; i < game_limits::max_text_dlg_lines; i++)
		{
			game->on_game()->m_msg_text_list[i].clear();
		}

		for (int i = 0; i < 92; i++)
			if (game->m_game_msg_list[i].empty()) return;

		if (map_name == "aresden")
		{
			game->on_game()->m_msg_text_list[text_index++] = game->m_game_msg_list[2];
			game->on_game()->m_msg_text_list[text_index++] = game->m_game_msg_list[3];
			game->on_game()->m_msg_text_list[text_index++] = " ";

			game->on_game()->m_msg_text_list[text_index++] = std::format("{} {}", game->m_game_msg_list[4], ares_crusade_points);

			game->on_game()->m_msg_text_list[text_index++] = std::format("{} {}", game->m_game_msg_list[5], elv_crusade_points);

			game->on_game()->m_msg_text_list[text_index++] = std::format("{} {}", game->m_game_msg_list[6], ares_industry_points);

			game->on_game()->m_msg_text_list[text_index++] = std::format("{} {}", game->m_game_msg_list[58], elv_industry_points);
			game->on_game()->m_msg_text_list[text_index++] = " ";

			game->on_game()->m_msg_text_list[text_index++] = std::format("{} {} {} {} {}", NOTIFY_MSG_STRUCTURE_HP, ares_crusade_casualties, ares_industry_casualties, elv_crusade_casualties, elv_industry_casualties);
			game->on_game()->m_msg_text_list[text_index++] = " ";

			if (elv_crusade_points == 0) {
				if ((game->m_player->m_citizen == true) && (game->m_player->m_aresden == false))
				{
					audio_manager::get().play_game_sound(sound_type::effect, 25, 0, 0);
					game->on_game()->m_msg_text_list[text_index++] = game->m_game_msg_list[59];
					game->on_game()->m_msg_text_list[text_index++] = game->m_game_msg_list[60];
					game->on_game()->m_msg_text_list[text_index++] = game->m_game_msg_list[61];
					game->on_game()->m_msg_text_list[text_index++] = game->m_game_msg_list[62];
					for (int i = text_index; i < 18; i++) game->on_game()->m_msg_text_list[i] = " ";
				}
				else if ((game->m_player->m_citizen == true) && (game->m_player->m_aresden == true))
				{
					audio_manager::get().play_game_sound(sound_type::effect, 25, 0, 0);
					game->on_game()->m_msg_text_list[text_index++] = game->m_game_msg_list[69];
					game->on_game()->m_msg_text_list[text_index++] = game->m_game_msg_list[70];
					game->on_game()->m_msg_text_list[text_index++] = game->m_game_msg_list[71];
					game->on_game()->m_msg_text_list[text_index++] = game->m_game_msg_list[72];
					game->on_game()->m_msg_text_list[text_index++] = game->m_game_msg_list[73];
					game->on_game()->m_msg_text_list[text_index++] = game->m_game_msg_list[74];
					for (int i = text_index; i < 18; i++) game->on_game()->m_msg_text_list[i] = " ";
				}
				else audio_manager::get().play_game_sound(sound_type::effect, 25, 0, 0);
			}
			else
			{
				if (ares_crusade_points != 0)
				{
					if ((game->m_player->m_citizen == true) && (game->m_player->m_aresden == false))
					{
						audio_manager::get().play_game_sound(sound_type::effect, 23, 0, 0);
						audio_manager::get().play_game_sound(sound_type::character, 21, 0, 0);
						audio_manager::get().play_game_sound(sound_type::character, 22, 0, 0);
						game->on_game()->m_msg_text_list[text_index++] = game->m_game_msg_list[63];
						game->on_game()->m_msg_text_list[text_index++] = game->m_game_msg_list[64];
						game->on_game()->m_msg_text_list[text_index++] = game->m_game_msg_list[65];
						for (int i = text_index; i < 18; i++) game->on_game()->m_msg_text_list[i] = " ";
					}
					else if ((game->m_player->m_citizen == true) && (game->m_player->m_aresden == true))
					{
						audio_manager::get().play_game_sound(sound_type::effect, 24, 0, 0);
						audio_manager::get().play_game_sound(sound_type::character, 12, 0, 0);
						audio_manager::get().play_game_sound(sound_type::character, 13, 0, 0);
						game->on_game()->m_msg_text_list[text_index++] = game->m_game_msg_list[75];
						game->on_game()->m_msg_text_list[text_index++] = game->m_game_msg_list[76];
						game->on_game()->m_msg_text_list[text_index++] = game->m_game_msg_list[77];
						game->on_game()->m_msg_text_list[text_index++] = game->m_game_msg_list[78];
						game->on_game()->m_msg_text_list[text_index++] = game->m_game_msg_list[79];
						game->on_game()->m_msg_text_list[text_index++] = game->m_game_msg_list[80];
						game->on_game()->m_msg_text_list[text_index++] = game->m_game_msg_list[81];
						game->on_game()->m_msg_text_list[text_index++] = game->m_game_msg_list[82];
						for (int i = text_index; i < 18; i++) game->on_game()->m_msg_text_list[i] = " ";
					}
					else audio_manager::get().play_game_sound(sound_type::effect, 25, 0, 0);
				}
				else
				{
					if ((game->m_player->m_citizen == true) && (game->m_player->m_aresden == false))
					{
						audio_manager::get().play_game_sound(sound_type::effect, 23, 0, 0);
						game->on_game()->m_msg_text_list[text_index++] = game->m_game_msg_list[66];
						game->on_game()->m_msg_text_list[text_index++] = game->m_game_msg_list[67];
						game->on_game()->m_msg_text_list[text_index++] = game->m_game_msg_list[68];
						for (int i = text_index; i < 18; i++) game->on_game()->m_msg_text_list[i] = " ";
					}
					else if ((game->m_player->m_citizen == true) && (game->m_player->m_aresden == true))
					{
						audio_manager::get().play_game_sound(sound_type::effect, 24, 0, 0);
						game->on_game()->m_msg_text_list[text_index++] = game->m_game_msg_list[83];
						game->on_game()->m_msg_text_list[text_index++] = game->m_game_msg_list[84];
						game->on_game()->m_msg_text_list[text_index++] = game->m_game_msg_list[85];
						game->on_game()->m_msg_text_list[text_index++] = game->m_game_msg_list[86];
						game->on_game()->m_msg_text_list[text_index++] = game->m_game_msg_list[87];
						game->on_game()->m_msg_text_list[text_index++] = game->m_game_msg_list[88];
						game->on_game()->m_msg_text_list[text_index++] = game->m_game_msg_list[89];
						game->on_game()->m_msg_text_list[text_index++] = game->m_game_msg_list[90];
						for (int i = text_index; i < 18; i++) game->on_game()->m_msg_text_list[i] = " ";
					}
					else audio_manager::get().play_game_sound(sound_type::effect, 25, 0, 0);
				}
			}
		}
		else if (map_name == "elvine")
		{
			game->on_game()->m_msg_text_list[text_index++] = game->m_game_msg_list[7];
			game->on_game()->m_msg_text_list[text_index++] = game->m_game_msg_list[8];
			game->on_game()->m_msg_text_list[text_index++] = " ";

			game->on_game()->m_msg_text_list[text_index++] = std::format("{} {}", game->m_game_msg_list[4], ares_crusade_points);

			game->on_game()->m_msg_text_list[text_index++] = std::format("{} {}", game->m_game_msg_list[5], elv_crusade_points);

			game->on_game()->m_msg_text_list[text_index++] = std::format("{} {}", game->m_game_msg_list[6], ares_industry_points);

			game->on_game()->m_msg_text_list[text_index++] = std::format("{} {}", game->m_game_msg_list[58], elv_industry_points);
			game->on_game()->m_msg_text_list[text_index++] = " ";

			game->on_game()->m_msg_text_list[text_index++] = std::format("{} {} {} {} {}", NOTIFY_MSG_STRUCTURE_HP, ares_crusade_casualties, ares_industry_casualties, elv_crusade_casualties, elv_industry_casualties);
			game->on_game()->m_msg_text_list[text_index++] = " ";

			if (elv_crusade_points == 0) {
				if ((game->m_player->m_citizen == true) && (game->m_player->m_aresden == true))
				{
					audio_manager::get().play_game_sound(sound_type::effect, 25, 0, 0);
					game->on_game()->m_msg_text_list[text_index++] = game->m_game_msg_list[59];
					game->on_game()->m_msg_text_list[text_index++] = game->m_game_msg_list[60];
					game->on_game()->m_msg_text_list[text_index++] = game->m_game_msg_list[61];
					game->on_game()->m_msg_text_list[text_index++] = game->m_game_msg_list[62];
					for (int i = text_index; i < 18; i++) game->on_game()->m_msg_text_list[i] = " ";
				}
				else if ((game->m_player->m_citizen == true) && (game->m_player->m_aresden == false))
				{
					audio_manager::get().play_game_sound(sound_type::effect, 25, 0, 0);
					game->on_game()->m_msg_text_list[text_index++] = game->m_game_msg_list[69];
					game->on_game()->m_msg_text_list[text_index++] = game->m_game_msg_list[70];
					game->on_game()->m_msg_text_list[text_index++] = game->m_game_msg_list[71];
					game->on_game()->m_msg_text_list[text_index++] = game->m_game_msg_list[72];
					game->on_game()->m_msg_text_list[text_index++] = game->m_game_msg_list[73];
					game->on_game()->m_msg_text_list[text_index++] = game->m_game_msg_list[74];
					for (int i = text_index; i < 18; i++) game->on_game()->m_msg_text_list[i] = " ";
				}
				else audio_manager::get().play_game_sound(sound_type::effect, 25, 0, 0);
			}
			else
			{
				if (ares_crusade_points != 0) {
					if ((game->m_player->m_citizen == true) && (game->m_player->m_aresden == true))
					{
						audio_manager::get().play_game_sound(sound_type::effect, 23, 0, 0);
						audio_manager::get().play_game_sound(sound_type::character, 21, 0, 0);
						audio_manager::get().play_game_sound(sound_type::character, 22, 0, 0);
						game->on_game()->m_msg_text_list[text_index++] = game->m_game_msg_list[63];
						game->on_game()->m_msg_text_list[text_index++] = game->m_game_msg_list[64];
						game->on_game()->m_msg_text_list[text_index++] = game->m_game_msg_list[65];
						for (int i = text_index; i < 18; i++) game->on_game()->m_msg_text_list[i] = " ";
					}
					else if ((game->m_player->m_citizen == true) && (game->m_player->m_aresden == false))
					{
						audio_manager::get().play_game_sound(sound_type::effect, 24, 0, 0);
						audio_manager::get().play_game_sound(sound_type::character, 12, 0, 0);
						audio_manager::get().play_game_sound(sound_type::character, 13, 0, 0);
						game->on_game()->m_msg_text_list[text_index++] = game->m_game_msg_list[75];
						game->on_game()->m_msg_text_list[text_index++] = game->m_game_msg_list[76];
						game->on_game()->m_msg_text_list[text_index++] = game->m_game_msg_list[77];
						game->on_game()->m_msg_text_list[text_index++] = game->m_game_msg_list[78];
						game->on_game()->m_msg_text_list[text_index++] = game->m_game_msg_list[79];
						game->on_game()->m_msg_text_list[text_index++] = game->m_game_msg_list[80];
						game->on_game()->m_msg_text_list[text_index++] = game->m_game_msg_list[81];
						game->on_game()->m_msg_text_list[text_index++] = game->m_game_msg_list[82];
						for (int i = text_index; i < 18; i++) game->on_game()->m_msg_text_list[i] = " ";
					}
					else audio_manager::get().play_game_sound(sound_type::effect, 25, 0, 0);
				}
				else
				{
					if ((game->m_player->m_citizen == true) && (game->m_player->m_aresden == true))
					{
						audio_manager::get().play_game_sound(sound_type::effect, 23, 0, 0);
						game->on_game()->m_msg_text_list[text_index++] = game->m_game_msg_list[66];
						game->on_game()->m_msg_text_list[text_index++] = game->m_game_msg_list[67];
						game->on_game()->m_msg_text_list[text_index++] = game->m_game_msg_list[68];
						for (int i = text_index; i < 18; i++) game->on_game()->m_msg_text_list[i] = " ";
					}
					else if ((game->m_player->m_citizen == true) && (game->m_player->m_aresden == false))
					{
						audio_manager::get().play_game_sound(sound_type::effect, 24, 0, 0);
						game->on_game()->m_msg_text_list[text_index++] = game->m_game_msg_list[83];
						game->on_game()->m_msg_text_list[text_index++] = game->m_game_msg_list[84];
						game->on_game()->m_msg_text_list[text_index++] = game->m_game_msg_list[85];
						game->on_game()->m_msg_text_list[text_index++] = game->m_game_msg_list[86];
						game->on_game()->m_msg_text_list[text_index++] = game->m_game_msg_list[87];
						game->on_game()->m_msg_text_list[text_index++] = game->m_game_msg_list[88];
						game->on_game()->m_msg_text_list[text_index++] = game->m_game_msg_list[89];
						game->on_game()->m_msg_text_list[text_index++] = game->m_game_msg_list[90];
						for (int i = text_index; i < 18; i++) game->on_game()->m_msg_text_list[i] = " ";
					}
					else audio_manager::get().play_game_sound(sound_type::effect, 25, 0, 0);
				}
			}
		}

		game->get_dialog_box_manager().enable_dialog_box(DialogBoxId::Text, 0, 0, 0);
	}

	void request_map_status(CGame* game, std::string_view map_name, int mode)
	{
		if (mode != 3) return;

		auto pkt = hb::net::make_common_request<hb::net::PacketRequestCrusadeMap>(CommonType::RequestMapStatus);
		hb::client::write_fixed_text(pkt.map_name, map_name);
		game->send_game_packet(pkt);
	}

	void offer_crusade_job(CGame* game, uint32_t time)
	{
		if ((time - game->m_check_conn_time) > 5000)
		{
			game->m_check_conn_time = time;
			if ((game->on_game()->m_is_crusade_mode) && (game->m_player->m_crusade_duty == 0)) game->get_dialog_box_manager().enable_dialog_box(DialogBoxId::CrusadeJob, 1, 0, 0);
		}
	}
}
