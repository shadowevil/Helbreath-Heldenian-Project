#include "game.h"
#include "teleport_manager.h"
#include "event_list_manager.h"
#include "network_message_manager.h"
#include "packet/shared_packets.h"
#include "lan_eng.h"
#include "dialog_box_ids.h"
#include <algorithm>
#include <cstddef>
#include <cstdio>
#include <cstring>
#include <cmath>
#include <format>
#include <string>
#include <cstdlib>
#include "screen_on_game.h"
#include "audio_manager.h"

namespace NetworkMessageHandlers {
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
					game->request_map_status("middleland", 3);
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
		game->crusade_war_result(pkt->winner_side);
	}

	void HandleCrusadeContribution(CGame* game, char* data, uint32_t msg_size)
	{
		const auto* pkt = hb::net::PacketCast<hb::net::PacketNotifyCrusadeContribution>(data, msg_size);
		if (!pkt) return;
		game->crusade_contribution_result(pkt->contribution);
	}

	void HandleGrandMagicResult(CGame* game, char* data, uint32_t msg_size)
	{
		const auto* pkt = hb::net::PacketCast<hb::net::PacketNotifyGrandMagicReport>(data, msg_size);
		if (!pkt) return;
		char txt[hb::shared::limits::MapNameLen + 1]{};
		memcpy(txt, pkt->map_name, sizeof(pkt->map_name));

		// Only the strike points the server set are read; the rest stay 0.
		int values[4]{};
		const int set_points = std::min<int>(pkt->strike_point_count, 4);
		for (int i = 0; i < set_points; i++)
			values[i] = pkt->structure_hp[i];

		game->grand_magic_result(txt, pkt->crashed_structures, pkt->structure_damage, pkt->casualties,
			pkt->active_structures, values[0], values[1], values[2], values[3]);
	}

	void HandleMeteorStrikeComing(CGame* game, char* data, uint32_t msg_size)
	{
		int v1;
		const auto* pkt = hb::net::PacketCast<hb::net::PacketNotifyMeteorStrikeComing>(data, msg_size);
		if (!pkt) return;
		v1 = pkt->phase;
		game->meteor_strike_coming(v1);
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
		game->cannot_construct(v1);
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
		char name[120]{};
		std::string txt;
		const auto* pkt = hb::net::PacketCast<hb::net::PacketNotifyEnergySphereGoal>(data, msg_size);
		if (!pkt) return;
		v2 = pkt->side;
		v3 = pkt->goal;
		memcpy(name, pkt->name, sizeof(pkt->name));

		if (v2 == v3)
		{
			audio_manager::get().play_game_sound(sound_type::effect, 24, 0);
			if (strcmp(name, game->m_player->m_player_name.c_str()) == 0)
			{
				event_list_manager::get().add_event(NOTIFY_MSG_HANDLER33, 10);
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
			if (strcmp(name, game->m_player->m_player_name.c_str()) == 0)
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
				event_list_manager::get().add_event(NOTIFY_MSG_HANDLER35, 10);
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
		event_list_manager::get().add_event(NOTIFY_MSG_HANDLER39, 10);
	}
}
