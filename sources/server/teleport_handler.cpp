#include "teleport_handler.h"
#include "game.h"
#include "client.h"
#include "map.h"
#include "entity_stream.h"
#include "map_data_compose.h"
#include "force_recall.h"
#include "notify_sender.h"
#include "player_modes.h"
#include "item_manager.h"
#include "quest_manager.h"
#include "war_manager.h"
#include "combat_manager.h"
#include "entity_manager.h"
#include "net_messages.h"
#include "packet/shared_packets.h"
#include "packet/packet_helpers.h"
#include "refusal_log.h"
#include "wire_text.h"
#include "db/text_copy.h"
#include "time_utils.h"
#include "log.h"
#include "server_log_channels.h"
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>

using namespace hb::shared::net;
using namespace hb::server::net;
using namespace hb::server::config;
using namespace hb::shared::action;
using namespace hb::shared::direction;
using namespace hb::shared::item;
using hb::log_channel;
namespace sock = hb::shared::net::socket;

namespace hb::server::teleport_handler
{

/// <summary>RequestTeleport from a client: true when an approval from RequestTeleportAuth waits for it on the player's tile (action_state::take_teleport_approval).</summary>
/// <tags>teleport, approval</tags>
/// <remarks>A refusal is dropped and logged to the security log, capped per player; the honest client never sends RequestTeleport without one.</remarks>
bool claim_teleport_approval(CClient* client)
{
	if (client == nullptr)
	{
		return false;
	}
	if (client->m_action_state.take_teleport_approval(GameClock::GetTimeMS(), client->m_map_index, client->m_x,
		client->m_y))
	{
		return true;
	}
	const hb::server::refusal_log_limiter::verdict logged =
		client->m_action_state.refusal_log().note(std::chrono::steady_clock::now());
	if (logged.suppressed > 0)
	{
		hb::logger::warn<log_channel::security>("{} further teleport refusal(s) not logged for player={}",
			logged.suppressed, client->m_char_name);
	}
	if (logged.log)
	{
		hb::logger::warn<log_channel::security>("Teleport refused (no approved auth): IP={} player={} map={} x={} y={}",
			client->m_ip_address, client->m_char_name, client->m_map_name, client->m_x, client->m_y);
	}
	return false;
}

void request_teleport_handler(CGame& game, int client_h, const char* data, const char* map_name, int dX, int dY)
{
	char temp_map_name[21];
	char dest_map_name[11], map_index, quest_remain;
	direction dir;
	short sX, sY, summon_points;
	int ret, size, dest_x, dest_y, ex_h, map_side;
	bool    ret_ok, is_locked_map_notify;
	hb::time::local_time SysTime{};

	if (game.m_client_list[client_h] == 0) return;
	if (game.m_client_list[client_h]->m_is_init_complete == false) return;
	if (game.m_client_list[client_h]->m_is_killed) return;
	if (game.m_client_list[client_h]->m_is_on_waiting_process) return;
	if ((game.m_map_list[game.m_client_list[client_h]->m_map_index]->m_is_recall_impossible) &&
		(game.m_client_list[client_h]->m_is_killed == false) && (game.m_is_apocalypse_mode) && (game.m_client_list[client_h]->m_hp > 0)) {
		game.send_notify_msg(0, client_h, Notify::NoRecall, 0, 0, 0, 0);
		return;
	}
	if (!game.m_client_list[client_h]->m_is_gm_mode) {
		if ((memcmp(game.m_client_list[client_h]->m_location, "elvine", 6) == 0)
			&& (game.m_client_list[client_h]->m_time_left_force_recall > 0)
			&& (memcmp(game.m_map_list[game.m_client_list[client_h]->m_map_index]->m_location_name, "aresden", 7) == 0)
			&& ((data[0] == '1') || (data[0] == '3'))
			&& (game.m_is_crusade_mode == false)) return;

		if ((memcmp(game.m_client_list[client_h]->m_location, "aresden", 7) == 0)
			&& (game.m_client_list[client_h]->m_time_left_force_recall > 0)
			&& (memcmp(game.m_map_list[game.m_client_list[client_h]->m_map_index]->m_location_name, "elvine", 6) == 0)
			&& ((data[0] == '1') || (data[0] == '3'))
			&& (game.m_is_crusade_mode == false)) return;
	}

	is_locked_map_notify = false;

	if (game.m_client_list[client_h]->m_is_exchange_mode) {
		ex_h = game.m_client_list[client_h]->m_exchange_h;
		game.m_item_manager->clear_exchange_status(ex_h);
		game.m_item_manager->clear_exchange_status(client_h);
	}

	game.m_combat_manager->remove_from_target(client_h, hb::shared::owner_class::Player);

	for (int i = 0; i < MaxNpcs; i++)
		if (game.m_npc_list[i] != 0) {
			if ((game.m_npc_list[i]->m_is_summoned) &&
				(game.m_npc_list[i]->m_follow_owner_index == client_h) &&
				(game.m_npc_list[i]->m_follow_owner_type == hb::shared::owner_class::Player)) {
				game.m_entity_manager->delete_entity(i);
			}
		}

	game.m_map_list[game.m_client_list[client_h]->m_map_index]->clear_owner(13, client_h, hb::shared::owner_class::Player,
		game.m_client_list[client_h]->m_x,
		game.m_client_list[client_h]->m_y);

	hb::server::entity_stream::send_event_to_near_client_type_a(game, client_h, hb::shared::owner_class::Player, MsgType::Reject, 0, 0, 0);

	sX = game.m_client_list[client_h]->m_x;
	sY = game.m_client_list[client_h]->m_y;

	std::memset(dest_map_name, 0, sizeof(dest_map_name));
	ret_ok = game.m_map_list[game.m_client_list[client_h]->m_map_index]->search_teleport_dest(sX, sY, dest_map_name, &dest_x, &dest_y, &dir);

	// For client-initiated tile teleports: if the player slightly overshot the
	// teleport tile (walked through it), check the 8 adjacent tiles as a fallback.
	// Force recall calls pass data[0] as '0'-'3'; client packets do not.
	if (!ret_ok && map_name == 0 && !(data[0] >= '0' && data[0] <= '3')) {
		static const short adj_dx[] = { 1, 1, 0, -1, -1, -1, 0, 1 };
		static const short adj_dy[] = { 0, 1, 1, 1, 0, -1, -1, -1 };
		for (int adj = 0; adj < 8; adj++) {
			std::memset(dest_map_name, 0, sizeof(dest_map_name));
			ret_ok = game.m_map_list[game.m_client_list[client_h]->m_map_index]->search_teleport_dest(
				sX + adj_dx[adj], sY + adj_dy[adj], dest_map_name, &dest_x, &dest_y, &dir);
			if (ret_ok) break;
		}
	}

	if ((strcmp(game.m_client_list[client_h]->m_locked_map_name, "NONE") != 0) && (game.m_client_list[client_h]->m_locked_map_time > 0)) {
		map_side = hb::server::map::get_map_location_side(dest_map_name);
		if (map_side > 3) map_side -= 2; // New 18/05/2004
		if ((map_side != 0) && (game.m_client_list[client_h]->m_side == map_side)) {
		}
		else {
			dest_x = -1;
			dest_y = -1;
			is_locked_map_notify = true;
			std::memset(dest_map_name, 0, sizeof(dest_map_name));
			strcpy(dest_map_name, game.m_client_list[client_h]->m_locked_map_name);
		}
	}

	if ((ret_ok) && (map_name == 0)) {
		bool map_found = false;
		for(int i = 0; i < MaxMaps; i++)
			if (game.m_map_list[i] != 0) {
				if (memcmp(game.m_map_list[i]->m_name, dest_map_name, 10) == 0) {
					game.m_client_list[client_h]->m_x = dest_x;
					game.m_client_list[client_h]->m_y = dest_y;
					game.m_client_list[client_h]->m_dir = dir;
					game.m_client_list[client_h]->m_map_index = i;
					std::memset(game.m_client_list[client_h]->m_map_name, 0, sizeof(game.m_client_list[client_h]->m_map_name));
					memcpy(game.m_client_list[client_h]->m_map_name, game.m_map_list[i]->m_name, 10);
					map_found = true;
					break;
				}
			}

		if (!map_found) {
			game.m_client_list[client_h]->m_x = dest_x;
			game.m_client_list[client_h]->m_y = dest_y;
			game.m_client_list[client_h]->m_dir = dir;
			std::memset(game.m_client_list[client_h]->m_map_name, 0, sizeof(game.m_client_list[client_h]->m_map_name));
			memcpy(game.m_client_list[client_h]->m_map_name, dest_map_name, 10);

			game.send_notify_msg(0, client_h, Notify::MagicEffectOff, hb::shared::magic::Confuse,
				game.m_client_list[client_h]->m_magic_effect_status[hb::shared::magic::Confuse], 0, 0);
			game.m_item_manager->set_slate_flag(client_h, SlateClearNotify, false);

			game.m_client_list[client_h]->m_is_on_server_change = true;
			game.m_client_list[client_h]->m_is_on_waiting_process = true;
			return;
		}
	}
	else {
		switch (data[0]) {
		case '0':
		{
			std::memset(temp_map_name, 0, sizeof(temp_map_name));
			if (memcmp(game.m_client_list[client_h]->m_location, "NONE", 4) == 0) {
				strcpy(temp_map_name, "default");
			}
			else if (memcmp(game.m_client_list[client_h]->m_location, "arehunter", 9) == 0) {
				strcpy(temp_map_name, "arefarm");
			}
			else if (memcmp(game.m_client_list[client_h]->m_location, "elvhunter", 9) == 0) {
				strcpy(temp_map_name, "elvfarm");
			}
			else strcpy(temp_map_name, game.m_client_list[client_h]->m_location);

			if ((strcmp(game.m_client_list[client_h]->m_locked_map_name, "NONE") != 0) && (game.m_client_list[client_h]->m_locked_map_time > 0)) {
				is_locked_map_notify = true;
				std::memset(temp_map_name, 0, sizeof(temp_map_name));
				strcpy(temp_map_name, game.m_client_list[client_h]->m_locked_map_name);
			}

			bool map_found = false;
			for(int i = 0; i < MaxMaps; i++)
				if (game.m_map_list[i] != 0) {
					if (memcmp(game.m_map_list[i]->m_name, temp_map_name, 10) == 0) {
						hb::server::map::get_map_initial_point(game, i, &game.m_client_list[client_h]->m_x, &game.m_client_list[client_h]->m_y, game.m_client_list[client_h]->m_location);

						game.m_client_list[client_h]->m_map_index = i;
						std::memset(game.m_client_list[client_h]->m_map_name, 0, sizeof(game.m_client_list[client_h]->m_map_name));
						memcpy(game.m_client_list[client_h]->m_map_name, temp_map_name, 10);
						map_found = true;
						break;
					}
				}

			if (!map_found) {
				game.m_client_list[client_h]->m_x = -1;
				game.m_client_list[client_h]->m_y = -1;	  // -1 InitialPoint .

				std::memset(game.m_client_list[client_h]->m_map_name, 0, sizeof(game.m_client_list[client_h]->m_map_name));
				memcpy(game.m_client_list[client_h]->m_map_name, temp_map_name, 10);

				game.send_notify_msg(0, client_h, Notify::MagicEffectOff, hb::shared::magic::Confuse,
					game.m_client_list[client_h]->m_magic_effect_status[hb::shared::magic::Confuse], 0, 0);
				game.m_item_manager->set_slate_flag(client_h, SlateClearNotify, false);


				game.m_client_list[client_h]->m_is_on_server_change = true;
				game.m_client_list[client_h]->m_is_on_waiting_process = true;
				return;
			}
			break;
		}

		case '1':
		{

			std::memset(temp_map_name, 0, sizeof(temp_map_name));
			if (memcmp(game.m_client_list[client_h]->m_location, "NONE", 4) == 0) {
				strcpy(temp_map_name, "default");
			}
			else {
				if (game.m_client_list[client_h]->m_level > 80)
					if (memcmp(game.m_client_list[client_h]->m_location, "are", 3) == 0)
						strcpy(temp_map_name, "aresden");
					else strcpy(temp_map_name, "elvine");
				else {
					if (memcmp(game.m_client_list[client_h]->m_location, "are", 3) == 0)
						strcpy(temp_map_name, "arefarm");
					else strcpy(temp_map_name, "elvfarm");
				}
			}
			if ((strcmp(game.m_client_list[client_h]->m_locked_map_name, "NONE") != 0) && (game.m_client_list[client_h]->m_locked_map_time > 0)) {
				is_locked_map_notify = true;
				std::memset(temp_map_name, 0, sizeof(temp_map_name));
				strcpy(temp_map_name, game.m_client_list[client_h]->m_locked_map_name);
			}

			bool map_found = false;
			for(int i = 0; i < MaxMaps; i++)
				if (game.m_map_list[i] != 0) {
					if (memcmp(game.m_map_list[i]->m_name, temp_map_name, 10) == 0) {

						hb::server::map::get_map_initial_point(game, i, &game.m_client_list[client_h]->m_x, &game.m_client_list[client_h]->m_y, game.m_client_list[client_h]->m_location);

						game.m_client_list[client_h]->m_map_index = i;
						std::memset(game.m_client_list[client_h]->m_map_name, 0, sizeof(game.m_client_list[client_h]->m_map_name));
						memcpy(game.m_client_list[client_h]->m_map_name, game.m_map_list[i]->m_name, 10);
						map_found = true;
						break;
					}
				}

			if (!map_found) {
				game.m_client_list[client_h]->m_x = -1;
				game.m_client_list[client_h]->m_y = -1;	  // -1 InitialPoint .

				std::memset(game.m_client_list[client_h]->m_map_name, 0, sizeof(game.m_client_list[client_h]->m_map_name));
				memcpy(game.m_client_list[client_h]->m_map_name, temp_map_name, 10);

				game.send_notify_msg(0, client_h, Notify::MagicEffectOff, hb::shared::magic::Confuse,
					game.m_client_list[client_h]->m_magic_effect_status[hb::shared::magic::Confuse], 0, 0);
				game.m_item_manager->set_slate_flag(client_h, SlateClearNotify, false);

				game.m_client_list[client_h]->m_is_on_server_change = true;
				game.m_client_list[client_h]->m_is_on_waiting_process = true;
				return;
			}
			break;
		}

		case '2':

			if ((strcmp(game.m_client_list[client_h]->m_locked_map_name, "NONE") != 0) && (game.m_client_list[client_h]->m_locked_map_time > 0)) {
				dX = -1;
				dY = -1;
				is_locked_map_notify = true;
				std::memset(temp_map_name, 0, sizeof(temp_map_name));
				strcpy(temp_map_name, game.m_client_list[client_h]->m_locked_map_name);
			}
			else {
				std::memset(temp_map_name, 0, sizeof(temp_map_name));
				strcpy(temp_map_name, map_name);
			}

			map_index = hb::server::map::get_map_index(game, temp_map_name);
			if (map_index == -1) {
				game.m_client_list[client_h]->m_x = dX; // -1;	  //   .
				game.m_client_list[client_h]->m_y = dY; // -1;	  // -1 InitialPoint .

				std::memset(game.m_client_list[client_h]->m_map_name, 0, sizeof(game.m_client_list[client_h]->m_map_name));
				memcpy(game.m_client_list[client_h]->m_map_name, temp_map_name, 10);

				game.send_notify_msg(0, client_h, Notify::MagicEffectOff, hb::shared::magic::Confuse,
					game.m_client_list[client_h]->m_magic_effect_status[hb::shared::magic::Confuse], 0, 0);
				game.m_item_manager->set_slate_flag(client_h, SlateClearNotify, false);

				game.m_client_list[client_h]->m_is_on_server_change = true;
				game.m_client_list[client_h]->m_is_on_waiting_process = true;
				return;
			}

			game.m_client_list[client_h]->m_x = dX;
			game.m_client_list[client_h]->m_y = dY;
			game.m_client_list[client_h]->m_map_index = map_index;

			std::memset(game.m_client_list[client_h]->m_map_name, 0, sizeof(game.m_client_list[client_h]->m_map_name));
			memcpy(game.m_client_list[client_h]->m_map_name, game.m_map_list[map_index]->m_name, 10);
			break;
		}
	}

	hb::server::player_modes::set_playing_status(game, client_h);
	game.m_client_list[client_h]->m_status.pk = (game.m_client_list[client_h]->m_player_kill_count != 0) ? 1 : 0;
	game.m_client_list[client_h]->m_status.citizen = (game.m_client_list[client_h]->m_side != 0) ? 1 : 0;
	game.m_client_list[client_h]->m_status.aresden = (game.m_client_list[client_h]->m_side == 1) ? 1 : 0;
	game.m_client_list[client_h]->m_status.hunter = game.m_client_list[client_h]->m_is_player_civil ? 1 : 0;

	if (is_locked_map_notify) game.send_notify_msg(0, client_h, Notify::LockedMap, game.m_client_list[client_h]->m_locked_map_time, 0, 0, game.m_client_list[client_h]->m_locked_map_name);

	hb::net::PacketWriter writer;
	char initMapData[hb::shared::limits::MsgBufferSize + 1];

	writer.Reset();
	auto* init_header = writer.Append<hb::net::PacketResponseInitDataHeader>();
	init_header->header.msg_id = MsgId::ResponseInitData;
	init_header->header.msg_type = MsgType::Confirm;

	// When dest is -1,-1 (teleport to initial points), resolve to a random spawn first
	// so get_empty_position searches near a valid point instead of (-1,-1).
	// Use the destination map's location_name (not player's m_location) to ensure
	// randomization even for players with location "NONE".
	if (game.m_client_list[client_h]->m_x == -1 && game.m_client_list[client_h]->m_y == -1)
	{
		hb::server::map::get_map_initial_point(game, game.m_client_list[client_h]->m_map_index,
			&game.m_client_list[client_h]->m_x, &game.m_client_list[client_h]->m_y,
			game.m_map_list[game.m_client_list[client_h]->m_map_index]->m_location_name);
	}
	hb::server::map::get_empty_position(game, &game.m_client_list[client_h]->m_x, &game.m_client_list[client_h]->m_y, game.m_client_list[client_h]->m_map_index);

	init_header->player_object_id = static_cast<std::int16_t>(client_h);
	init_header->pivot_x = static_cast<std::int16_t>(game.m_client_list[client_h]->m_x - hb::shared::view::PlayerPivotOffsetX);
	init_header->pivot_y = static_cast<std::int16_t>(game.m_client_list[client_h]->m_y - hb::shared::view::PlayerPivotOffsetY);
	init_header->player_type = game.m_client_list[client_h]->m_type;
	init_header->appearance = hb::server::map_data_compose::build_broadcast_appearance(game, client_h);
	init_header->status = game.m_client_list[client_h]->m_status;
	hb::server::db::copy_text(init_header->map_name, hb::server::wire_text(game.m_client_list[client_h]->m_map_name));
	hb::server::db::copy_text(init_header->cur_location, hb::server::wire_text(game.m_map_list[game.m_client_list[client_h]->m_map_index]->m_location_name));

	if (game.m_map_list[game.m_client_list[client_h]->m_map_index]->m_is_fixed_day_mode)
		init_header->sprite_alpha = 1;
	else init_header->sprite_alpha = game.m_day_or_night;

	if (game.m_map_list[game.m_client_list[client_h]->m_map_index]->m_is_fixed_day_mode)
		init_header->weather_status = 0;
	else init_header->weather_status = game.m_map_list[game.m_client_list[client_h]->m_map_index]->m_weather_status;

	init_header->contribution = game.m_client_list[client_h]->m_contribution;

	game.m_map_list[game.m_client_list[client_h]->m_map_index]->set_owner(client_h,
		hb::shared::owner_class::Player,
		game.m_client_list[client_h]->m_x,
		game.m_client_list[client_h]->m_y);

	init_header->reserved_slot = 0;
	init_header->rating = game.m_client_list[client_h]->m_rating;
	init_header->hp = game.m_client_list[client_h]->m_hp;
	init_header->discount = 0;

	size = hb::server::map_data_compose::compose_init_map_data(game, game.m_client_list[client_h]->m_x - hb::shared::view::CenterX, game.m_client_list[client_h]->m_y - hb::shared::view::CenterY, client_h, initMapData);
	writer.AppendBytes(initMapData, static_cast<std::size_t>(size));

	ret = game.m_client_list[client_h]->m_socket->send_msg(writer.Data(), static_cast<int>(writer.size()));
	switch (ret) {
	case sock::Event::QueueFull:
	case sock::Event::SocketError:
	case sock::Event::CriticalError:
	case sock::Event::SocketClosed:
		game.delete_client(client_h, true, true);
		return;
	}

	hb::server::entity_stream::send_event_to_near_client_type_a(game, client_h, hb::shared::owner_class::Player, MsgType::Confirm, 0, 0, 0);
	hb::server::entity_stream::reconcile_viewer(game, client_h);

	if ((memcmp(game.m_client_list[client_h]->m_location, "are", 3) == 0) &&
		(memcmp(game.m_map_list[game.m_client_list[client_h]->m_map_index]->m_location_name, "elvine", 6) == 0)) {

		game.m_client_list[client_h]->m_war_begin_time = GameClock::GetTimeMS();
		game.m_client_list[client_h]->m_is_war_location = true;
		hb::server::force_recall::check_force_recall_time(game, client_h);
	}
	else if ((memcmp(game.m_client_list[client_h]->m_location, "elv", 3) == 0) &&
		(memcmp(game.m_map_list[game.m_client_list[client_h]->m_map_index]->m_location_name, "aresden", 7) == 0)) {

		game.m_client_list[client_h]->m_war_begin_time = GameClock::GetTimeMS();
		game.m_client_list[client_h]->m_is_war_location = true;

		hb::server::force_recall::check_force_recall_time(game, client_h);
	}
	else {
		game.m_client_list[client_h]->m_is_war_location = false;
		game.m_client_list[client_h]->m_time_left_force_recall = 0;
		hb::server::force_recall::set_force_recall_time(game, client_h);
	}

	int mapside, mapside2;

	mapside = hb::server::map::get_map_location_side(game.m_map_list[game.m_client_list[client_h]->m_map_index]->m_name);
	if (mapside > 3) mapside2 = mapside - 2;
	else mapside2 = mapside;
	game.m_client_list[client_h]->m_is_inside_own_town = false;
	if ((game.m_client_list[client_h]->m_side != mapside2) && (mapside != 0)) {
		if ((mapside <= 2)) {
			if (game.m_client_list[client_h]->m_side != 0) {
				game.m_client_list[client_h]->m_war_begin_time = GameClock::GetTimeMS();
				game.m_client_list[client_h]->m_is_war_location = true;
				game.m_client_list[client_h]->m_time_left_force_recall = 1;
				game.m_client_list[client_h]->m_is_inside_own_town = true;
			}
		}
	}
	else {
		{
			if (memcmp(game.m_map_list[game.m_client_list[client_h]->m_map_index]->m_location_name, "arejail", 7) == 0 ||
				memcmp(game.m_map_list[game.m_client_list[client_h]->m_map_index]->m_location_name, "elvjail", 7) == 0) {
				game.m_client_list[client_h]->m_is_war_location = true;
				game.m_client_list[client_h]->m_war_begin_time = GameClock::GetTimeMS();
				if (game.m_client_list[client_h]->m_time_left_force_recall == 0)
					game.m_client_list[client_h]->m_time_left_force_recall = 100;
				else if (game.m_client_list[client_h]->m_time_left_force_recall > 100)
					game.m_client_list[client_h]->m_time_left_force_recall = 100;
			}
		}
	}

	game.send_notify_msg(0, client_h, Notify::SafeAttackMode, 0, 0, 0, 0);
	game.send_notify_msg(0, client_h, Notify::DownSkillIndexSet, game.m_client_list[client_h]->m_down_skill_index, 0, 0, 0);
	game.send_notify_msg(0, client_h, Notify::ItemPosList, 0, 0, 0, 0);
	game.m_quest_manager->send_quest_contents(client_h);
	game.m_quest_manager->check_quest_environment(client_h);

	if (game.m_client_list[client_h]->m_special_ability_time == 0)
		game.send_notify_msg(0, client_h, Notify::SpecialAbilityEnabled, 0, 0, 0, 0);

	if (game.m_is_crusade_mode) {
		if (game.m_client_list[client_h]->m_crusade_guid == 0) {
			game.m_client_list[client_h]->m_crusade_duty = 0;
			game.m_client_list[client_h]->m_construction_point = 0;
			game.m_client_list[client_h]->m_crusade_guid = game.m_crusade_guid;
		}
		else if (game.m_client_list[client_h]->m_crusade_guid != game.m_crusade_guid) {
			game.m_client_list[client_h]->m_crusade_duty = 0;
			game.m_client_list[client_h]->m_construction_point = 0;
			game.m_client_list[client_h]->m_war_contribution = 0;
			game.m_client_list[client_h]->m_crusade_guid = game.m_crusade_guid;
			hb::server::notify_sender::send_crusade_contribution(game, client_h, 0);
		}
		game.m_client_list[client_h]->m_var = 1;
		hb::server::notify_sender::send_crusade_state(game, client_h, game.m_is_crusade_mode, game.m_client_list[client_h]->m_crusade_duty);
	}
	else if (game.m_is_heldenian_mode) {
		summon_points = game.m_client_list[client_h]->m_charisma * 300;
		if (summon_points > game.m_max_summon_points) summon_points = game.m_max_summon_points;
		if (game.m_client_list[client_h]->m_heldenian_guid == 0) {
			game.m_client_list[client_h]->m_heldenian_guid = game.m_heldenian_guid;
			game.m_client_list[client_h]->m_construction_point = summon_points;
		}
		else if (game.m_client_list[client_h]->m_heldenian_guid != game.m_heldenian_guid) {
			game.m_client_list[client_h]->m_construction_point = summon_points;
			game.m_client_list[client_h]->m_war_contribution = 0;
			game.m_client_list[client_h]->m_heldenian_guid = game.m_heldenian_guid;
		}
		game.m_client_list[client_h]->m_var = 2;
		if (game.m_is_heldenian_mode) {
			game.send_notify_msg(0, client_h, Notify::HeldenianTeleport, 0, 0, 0, 0);
		}
		if (game.m_heldenian_initiated) {
			game.send_notify_msg(0, client_h, Notify::HeldenianStart, 0, 0, 0, 0);
		}
		game.send_notify_msg(0, client_h, Notify::ConstructionPoint, game.m_client_list[client_h]->m_construction_point, game.m_client_list[client_h]->m_war_contribution, 0, 0);
		game.m_war_manager->update_heldenian_status();
	}
	else if ((game.m_client_list[client_h]->m_var == 1) && (game.m_client_list[client_h]->m_crusade_guid == game.m_crusade_guid)) {
		game.m_client_list[client_h]->m_crusade_duty = 0;
		game.m_client_list[client_h]->m_construction_point = 0;
	}
	else {
		if (game.m_client_list[client_h]->m_crusade_guid == game.m_crusade_guid) {
			if (game.m_client_list[client_h]->m_var == 1) {
				hb::server::notify_sender::send_crusade_contribution(game, client_h, 0);
			}
		}
		else {
			game.m_client_list[client_h]->m_crusade_guid = 0;
			game.m_client_list[client_h]->m_war_contribution = 0;
			game.m_client_list[client_h]->m_crusade_guid = 0;
		}
	}

	if (memcmp(game.m_client_list[client_h]->m_map_name, "fight", 5) == 0) {
		hb::logger::log<log_channel::log_events>("Player '{}' entered map '{}'", game.m_client_list[client_h]->m_char_name, game.m_client_list[client_h]->m_map_name);
	}

	game.send_notify_msg(0, client_h, Notify::ConstructionPoint, game.m_client_list[client_h]->m_construction_point, game.m_client_list[client_h]->m_war_contribution, 1, 0);

	game.send_notify_msg(0, client_h, Notify::GizonItemUpgradeLeft, game.m_client_list[client_h]->m_gizon_item_upgrade_left, 0, 0, 0);

	if (game.m_is_heldenian_mode) {
		game.send_notify_msg(0, client_h, Notify::HeldenianTeleport, 0, 0, 0, 0);
		if (game.m_heldenian_initiated) {
			game.send_notify_msg(0, client_h, Notify::HeldenianStart, 0, 0, 0, 0);
		}
		else {
			game.m_war_manager->update_heldenian_status();
		}
	}

	if (game.m_client_list[client_h]->m_quest != 0) {
		quest_remain = (game.m_quest_manager->m_quest_config_list[game.m_client_list[client_h]->m_quest]->m_max_count - game.m_client_list[client_h]->m_cur_quest_count);
		game.send_notify_msg(0, client_h, Notify::QuestCounter, quest_remain, 0, 0, 0);
		game.m_quest_manager->check_is_quest_completed(client_h);
	}

	game.send_notify_msg(0, client_h, Notify::Hunger, game.m_client_list[client_h]->m_hunger_status, 0, 0, 0);
	game.send_notify_msg(0, client_h, Notify::SuperAttackLeft, 0, 0, 0, 0);
}

/// <summary>Runs the tile teleport checks (player state, enemy town, force recall, tile, level) and records an approval for the RequestTeleport that follows.</summary>
/// <tags>teleport, crusade, force recall</tags>
void request_teleport_auth_handler(CGame& game, int client_h, const char* data)
{
	using namespace hb::shared::net;
	using namespace hb::server::config;

	if (game.m_client_list[client_h] == 0) return;
	if (game.m_client_list[client_h]->m_is_init_complete == false) {
		game.send_notify_msg(0, client_h, Notify::TeleportRejected, teleport_reject_reason::unavailable, 0, 0, 0);
		return;
	}
	if (game.m_client_list[client_h]->m_is_killed) {
		game.send_notify_msg(0, client_h, Notify::TeleportRejected, teleport_reject_reason::unavailable, 0, 0, 0);
		return;
	}
	if (game.m_client_list[client_h]->m_is_on_waiting_process) {
		game.send_notify_msg(0, client_h, Notify::TeleportRejected, teleport_reject_reason::unavailable, 0, 0, 0);
		return;
	}

	if ((game.m_map_list[game.m_client_list[client_h]->m_map_index]->m_is_recall_impossible) &&
		(game.m_client_list[client_h]->m_is_killed == false) && (game.m_is_apocalypse_mode) && (game.m_client_list[client_h]->m_hp > 0)) {
		game.send_notify_msg(0, client_h, Notify::TeleportRejected, teleport_reject_reason::recall_forbidden, 0, 0, 0);
		return;
	}

	// Crusade force-recall restrictions (enemy city) — GMs bypass
	if (!game.m_client_list[client_h]->m_is_gm_mode) {
		if ((memcmp(game.m_client_list[client_h]->m_location, "elvine", 6) == 0)
			&& (game.m_client_list[client_h]->m_time_left_force_recall > 0)
			&& (memcmp(game.m_map_list[game.m_client_list[client_h]->m_map_index]->m_location_name, "aresden", 7) == 0)
			&& (game.m_is_crusade_mode == false)) {
			game.send_notify_msg(0, client_h, Notify::TeleportRejected, teleport_reject_reason::unavailable, 0, 0, 0);
			return;
		}
		if ((memcmp(game.m_client_list[client_h]->m_location, "aresden", 7) == 0)
			&& (game.m_client_list[client_h]->m_time_left_force_recall > 0)
			&& (memcmp(game.m_map_list[game.m_client_list[client_h]->m_map_index]->m_location_name, "elvine", 6) == 0)
			&& (game.m_is_crusade_mode == false)) {
			game.send_notify_msg(0, client_h, Notify::TeleportRejected, teleport_reject_reason::unavailable, 0, 0, 0);
			return;
		}
	}

	short sX = game.m_client_list[client_h]->m_x;
	short sY = game.m_client_list[client_h]->m_y;
	char dest_map_name[11]{};
	int dest_x, dest_y;
	direction dir;
	bool ret_ok = game.m_map_list[game.m_client_list[client_h]->m_map_index]->search_teleport_dest(sX, sY, dest_map_name, &dest_x, &dest_y, &dir);
	// 1-tile margin: if the player walked through a teleport tile, check adjacent tiles
	if (!ret_ok) {
		static const short adj_dx[] = { 1, 1, 0, -1, -1, -1, 0, 1 };
		static const short adj_dy[] = { 0, 1, 1, 1, 0, -1, -1, -1 };
		for (int adj = 0; adj < 8; adj++) {
			std::memset(dest_map_name, 0, sizeof(dest_map_name));
			ret_ok = game.m_map_list[game.m_client_list[client_h]->m_map_index]->search_teleport_dest(
				sX + adj_dx[adj], sY + adj_dy[adj], dest_map_name, &dest_x, &dest_y, &dir);
			if (ret_ok) break;
		}
	}
	if (!ret_ok) {
		game.send_notify_msg(0, client_h, Notify::NoticeMsg, 0, 0, 0, "No teleport at this location");
		game.send_notify_msg(0, client_h, Notify::TeleportRejected, teleport_reject_reason::unavailable, 0, 0, 0);
		return;
	}

	// Crusade locked-map override — redirect destination
	if ((strcmp(game.m_client_list[client_h]->m_locked_map_name, "NONE") != 0) && (game.m_client_list[client_h]->m_locked_map_time > 0)) {
		int map_side = hb::server::map::get_map_location_side(dest_map_name);
		if (map_side > 3) map_side -= 2;
		if (!((map_side != 0) && (game.m_client_list[client_h]->m_side == map_side))) {
			std::memset(dest_map_name, 0, sizeof(dest_map_name));
			strcpy(dest_map_name, game.m_client_list[client_h]->m_locked_map_name);
		}
	}

	int dest_map_index = -1;
	for (int i = 0; i < MaxMaps; i++) {
		if (game.m_map_list[i] != 0 && memcmp(game.m_map_list[i]->m_name, dest_map_name, 10) == 0) {
			dest_map_index = i;
			break;
		}
	}

	// Destination map not on this server — still valid (server change), approve
	if (dest_map_index >= 0 && !game.m_client_list[client_h]->m_is_gm_mode) {
		if (game.m_client_list[client_h]->m_level < game.m_map_list[dest_map_index]->m_level_requirement) {
			char msg[128];
			std::snprintf(msg, sizeof(msg), "You must be at least level %d to enter this area.",
				game.m_map_list[dest_map_index]->m_level_requirement);
			game.send_notify_msg(0, client_h, Notify::NoticeMsg, 0, 0, 0, msg);
			game.send_notify_msg(0, client_h, Notify::TeleportRejected, teleport_reject_reason::unavailable, 0, 0, 0);
			return;
		}
		if ((game.m_map_list[dest_map_index]->m_upper_level_limit != 0) &&
			(game.m_client_list[client_h]->m_level > game.m_map_list[dest_map_index]->m_upper_level_limit)) {
			char msg[128];
			std::snprintf(msg, sizeof(msg), "Your level is too high to enter this area. (Max level: %d)",
				game.m_map_list[dest_map_index]->m_upper_level_limit);
			game.send_notify_msg(0, client_h, Notify::NoticeMsg, 0, 0, 0, msg);
			game.send_notify_msg(0, client_h, Notify::TeleportRejected, teleport_reject_reason::unavailable, 0, 0, 0);
			return;
		}
	}

	// All checks pass — approve teleport. The RequestTeleport that follows needs this approval (HH-0274).
	game.m_client_list[client_h]->m_action_state.note_teleport_approval(GameClock::GetTimeMS(), game.m_client_list[client_h]->m_map_index,
		game.m_client_list[client_h]->m_x, game.m_client_list[client_h]->m_y);
	game.send_notify_msg(0, client_h, Notify::TeleportApproved, 0, 0, 0, 0);
}

} // namespace hb::server::teleport_handler
