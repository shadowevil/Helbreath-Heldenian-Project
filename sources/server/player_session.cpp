#include "player_session.h"
#include "db/text_copy.h"
#include "game.h"
#include "notify_sender.h"
#include "client.h"
#include "map.h"
#include "log.h"
#include "server_log_channels.h"
#include "action/health.h"
#include "string_compat.h"
#include <cstring>
#include "player_stats.h"
#include "teleport_handler.h"
#include "random_util.h"
#include "party_manager.h"
#include "item_manager.h"
#include "fishing_manager.h"
#include "combat_manager.h"
#include "entity_manager.h"
#include "delay_event_manager.h"
#include "entity_stream.h"
#include "packet/packet_party_op.h"
#include "online_list.h"
#include "spectate.h"

using namespace hb::shared::net;
using namespace hb::server::net;
using namespace hb::server::config;
using namespace hb::shared::action;
using namespace hb::shared::direction;
using namespace hb::shared::item;
using hb::log_channel;
namespace health = hb::server::action::health;
namespace hp_cause = hb::server::action::hp_cause;

namespace hb::server::player_session
{

int force_player_disconnect(CGame& game, int num)
{
	int cnt;

	cnt = 0;
	for(int i = 1; i < MaxClients; i++)
		if (game.m_client_list[i] != 0) {
			if (game.m_client_list[i]->m_is_init_complete)
				game.delete_client(i, true, true);
			else game.delete_client(i, false, false);
			cnt++;
			if (cnt >= num) break;
		}

	return cnt;
}

void force_disconnect_account(CGame& game, char* account_name, uint16_t count)
{
	

	for(int i = 1; i < MaxClients; i++)
		if ((game.m_client_list[i] != 0) && (hb_strnicmp(game.m_client_list[i]->m_account_name, account_name, hb::shared::limits::AccountNameLen - 1) == 0)) {
			hb::logger::log("Client {}: force disconnect char={} account={} count={}", i, game.m_client_list[i]->m_char_name, game.m_client_list[i]->m_account_name, count);


			game.send_notify_msg(0, i, Notify::ForceDisconn, count, 0, 0, 0);
		}
}

/// <summary>Ends Pretend Corpse for a player who is being revived.</summary>
/// <tags>revival, pretend corpse, skill</tags>
/// <remarks>Death does not end it, and a stand-up then finds the revived player on their own tile and disconnects them
/// (action_pipeline.cpp).</remarks>
static void end_pretend_corpse(CClient& client)
{
	constexpr int pretend_corpse_skill = 19;
	client.m_skill_using_status[pretend_corpse_skill] = false;
	client.m_skill_using_time_id[pretend_corpse_skill] = 0;
}

/// <summary>How long a resurrection offer can be answered: the offer ends with it, with the death it was made for, or with a restart.</summary>
static constexpr uint32_t resurrect_offer_ms = 60000;

void request_restart_handler(CGame& game, int client_h)
{
	char  tmp_map[32];

	if (game.m_client_list[client_h] == 0) return;

	// Pressing Restart gives up an offer that was made before it (HH-0451)
	game.m_client_list[client_h]->m_is_being_resurrected = false;

	if (game.m_client_list[client_h]->m_is_killed) {

		strcpy(tmp_map, game.m_client_list[client_h]->m_map_name);
		std::memset(game.m_client_list[client_h]->m_map_name, 0, sizeof(game.m_client_list[client_h]->m_map_name));

		if (strcmp(game.m_client_list[client_h]->m_location, "NONE") == 0) {
			strcpy(game.m_client_list[client_h]->m_map_name, "default");
		}
		else {
			if ((strcmp(game.m_client_list[client_h]->m_location, "aresden") == 0) || (strcmp(game.m_client_list[client_h]->m_location, "arehunter") == 0)) {
				if (game.m_is_crusade_mode) {
					if (game.m_client_list[client_h]->m_dead_penalty_time > 0) {
						hb::server::db::copy_text(game.m_client_list[client_h]->m_locked_map_name, "aresden");
						game.m_client_list[client_h]->m_locked_map_time = 60 * 5;
						game.m_client_list[client_h]->m_dead_penalty_time = 60 * 10; // v2.04
					}
					else {
						memcpy(game.m_client_list[client_h]->m_map_name, "resurr1", 7);
						game.m_client_list[client_h]->m_dead_penalty_time = 60 * 10;
					}
				}
				if (strcmp(tmp_map, "elvine") == 0) {
					memcpy(game.m_client_list[client_h]->m_map_name, "elvjail", 7);
					hb::server::db::copy_text(game.m_client_list[client_h]->m_locked_map_name, "elvjail");
					game.m_client_list[client_h]->m_locked_map_time = 60 * 3;
				}
				else if (game.m_client_list[client_h]->m_level > 80)
					memcpy(game.m_client_list[client_h]->m_map_name, "resurr1", 7);
				else memcpy(game.m_client_list[client_h]->m_map_name, "arefarm", 7);
			}
			else {
				if (game.m_is_crusade_mode) {
					if (game.m_client_list[client_h]->m_dead_penalty_time > 0) {
						hb::server::db::copy_text(game.m_client_list[client_h]->m_locked_map_name, "elvine");
						game.m_client_list[client_h]->m_locked_map_time = 60 * 5;
						game.m_client_list[client_h]->m_dead_penalty_time = 60 * 10; // v2.04
					}
					else {
						memcpy(game.m_client_list[client_h]->m_map_name, "resurr2", 7);
						game.m_client_list[client_h]->m_dead_penalty_time = 60 * 10;
					}
				}
				if (strcmp(tmp_map, "aresden") == 0) {
					memcpy(game.m_client_list[client_h]->m_map_name, "arejail", 7);
					hb::server::db::copy_text(game.m_client_list[client_h]->m_locked_map_name, "arejail");
					game.m_client_list[client_h]->m_locked_map_time = 60 * 3;

				}
				else if (game.m_client_list[client_h]->m_level > 80)
					memcpy(game.m_client_list[client_h]->m_map_name, "resurr2", 7);
				else memcpy(game.m_client_list[client_h]->m_map_name, "elvfarm", 7);
			}
		}

		game.m_client_list[client_h]->m_is_killed = false;
		end_pretend_corpse(*game.m_client_list[client_h]);
		health::set(game, health::player(client_h), hb::server::player_stats::get_max_hp(game, client_h), hp_cause::revive);
		game.m_client_list[client_h]->m_hunger_status = 100;

		std::memset(tmp_map, 0, sizeof(tmp_map));
		strcpy(tmp_map, game.m_client_list[client_h]->m_map_name);
		hb::server::teleport_handler::revival_teleport(game, client_h, tmp_map, -1, -1);
	}
}

void request_resurrect_player(CGame& game, int client_h, bool resurrect)
{
	short sX, sY;

	if (game.m_client_list[client_h] == 0) return;

	sX = game.m_client_list[client_h]->m_x;
	sY = game.m_client_list[client_h]->m_y;

	if (resurrect == false) {
		game.m_client_list[client_h]->m_is_being_resurrected = false;
		return;
	}

	// A Yes with no open offer does nothing and costs no one a disconnect: Restart, a revival or a newer offer
	// can end the offer while the client's dialog is still on screen, so it is an ordinary click (HH-0451)
	if (game.m_client_list[client_h]->m_is_being_resurrected == false) return;

	// The offer ends with the death it was made for: an answer from a player who is alive again, or one that
	// comes after the time limit, finds nothing to accept
	game.m_client_list[client_h]->m_is_being_resurrected = false;
	if (!game.m_client_list[client_h]->m_is_killed) return;
	if ((GameClock::GetTimeMS() - game.m_client_list[client_h]->m_resurrect_offer_time) > resurrect_offer_ms)
	{
		hb::server::notify_sender::send_notice(game, client_h, "notice.resurrection.offer_expired");
		return;
	}

	hb::logger::log("Resurrect Player! {}", game.m_client_list[client_h]->m_char_name);

	game.m_client_list[client_h]->m_is_killed = false;
	end_pretend_corpse(*game.m_client_list[client_h]);
	health::set(game, health::player(client_h), hb::server::player_stats::get_max_hp(game, client_h) / 2, hp_cause::revive);
	game.m_client_list[client_h]->m_mp = hb::server::player_stats::get_max_mp(game, client_h);
	game.m_client_list[client_h]->m_sp = hb::server::player_stats::get_max_sp(game, client_h);
	game.send_notify_msg(0, client_h, Notify::Sp, 0, 0, 0, 0);
	game.m_client_list[client_h]->m_hunger_status = 100;

	hb::server::teleport_handler::revival_teleport(game, client_h, game.m_client_list[client_h]->m_map_name, game.m_client_list[client_h]->m_x, game.m_client_list[client_h]->m_y);
}

void remove_summons(CGame& game, int client_h)
{
	for (int i = 0; i < MaxNpcs; i++)
		if (game.m_npc_list[i] != 0) {
			if ((game.m_npc_list[i]->m_is_summoned) &&
				(game.m_npc_list[i]->m_follow_owner_index == client_h) &&
				(game.m_npc_list[i]->m_follow_owner_type == hb::shared::owner_class::Player)) {
				game.m_entity_manager->delete_entity(i);
			}
		}
}

void delete_client_leave_world(CGame& game, int client_h, bool notify)
{
	int ex_h;

	// Its spectate ends; the GMs watching it move on (HH-0679)
	hb::server::spectate::on_leave(game, client_h);

	if (game.m_client_list[client_h]->m_is_init_complete) {
		hb::server::online_list::player_left(game, client_h);

		if (memcmp(game.m_client_list[client_h]->m_map_name, "fight", 5) == 0) {
			hb::logger::log<log_channel::log_events>("Player '{}' exited map '{}'", game.m_client_list[client_h]->m_char_name, game.m_client_list[client_h]->m_map_name);
		}

		if (game.m_client_list[client_h]->m_is_exchange_mode) {
			ex_h = game.m_client_list[client_h]->m_exchange_h;
			game.m_item_manager->clear_exchange_status(ex_h);
			game.m_item_manager->clear_exchange_status(client_h);
		}

		game.m_fishing_manager->release_fish_engagement(client_h);

		if (notify)
			hb::server::entity_stream::send_event_to_near_client_type_a(game, client_h, hb::shared::owner_class::Player, MsgType::Reject, 0, 0, 0);

		game.m_combat_manager->remove_from_target(client_h, hb::shared::owner_class::Player);

		remove_summons(game, client_h);

		for(int i = 1; i < MaxClients; i++)
			if ((game.m_client_list[i] != 0) && (game.m_client_list[i]->m_whisper_player_index == client_h)) {
				game.m_client_list[i]->m_whisper_player_index = -1;
				hb::server::notify_sender::send_notice(game, i, "notice.whisper.mode_disabled");
			}

		game.m_map_list[game.m_client_list[client_h]->m_map_index]->clear_owner(2, client_h, hb::shared::owner_class::Player,
			game.m_client_list[client_h]->m_x,
			game.m_client_list[client_h]->m_y);

		game.m_delay_event_manager->remove_from_delay_event_list(client_h, hb::shared::owner_class::Player, 0);
	}
}

void delete_client_relocate(CGame& game, int client_h, bool force_close_conn)
{
	char tmp_map[30];

	if (game.m_client_list[client_h]->m_is_killed) {
		game.m_client_list[client_h]->m_x = -1;
		game.m_client_list[client_h]->m_y = -1;

		strcpy(tmp_map, game.m_client_list[client_h]->m_map_name);

		std::memset(game.m_client_list[client_h]->m_map_name, 0, sizeof(game.m_client_list[client_h]->m_map_name));

		if (game.m_client_list[client_h]->m_side == 0) {
			strcpy(game.m_client_list[client_h]->m_map_name, "default");
		}
		else {
			if (memcmp(game.m_client_list[client_h]->m_location, "are", 3) == 0) {
				if (game.m_is_crusade_mode) {
					if (game.m_client_list[client_h]->m_dead_penalty_time > 0) {
						hb::server::db::copy_text(game.m_client_list[client_h]->m_locked_map_name, "aresden");
						game.m_client_list[client_h]->m_locked_map_time = 60 * 5;
						game.m_client_list[client_h]->m_dead_penalty_time = 60 * 10;
					}
					else {
						game.m_client_list[client_h]->m_dead_penalty_time = 60 * 10;
					}
				}

				if (strcmp(tmp_map, "elvine") == 0) {
					hb::server::db::copy_text(game.m_client_list[client_h]->m_locked_map_name, "elvjail");
					game.m_client_list[client_h]->m_locked_map_time = 60 * 3;
					memcpy(game.m_client_list[client_h]->m_map_name, "elvjail", 7);
				}
				else if (game.m_client_list[client_h]->m_level > 80)
					memcpy(game.m_client_list[client_h]->m_map_name, "resurr1", 7);
				else memcpy(game.m_client_list[client_h]->m_map_name, "arefarm", 7);
			}
			else {
				if (game.m_is_crusade_mode) {
					if (game.m_client_list[client_h]->m_dead_penalty_time > 0) {
						hb::server::db::copy_text(game.m_client_list[client_h]->m_locked_map_name, "elvine");
						game.m_client_list[client_h]->m_locked_map_time = 60 * 5;
						game.m_client_list[client_h]->m_dead_penalty_time = 60 * 10;
					}
					else {
						game.m_client_list[client_h]->m_dead_penalty_time = 60 * 10;
					}
				}
				if (strcmp(tmp_map, "aresden") == 0) {
					hb::server::db::copy_text(game.m_client_list[client_h]->m_locked_map_name, "arejail");
					game.m_client_list[client_h]->m_locked_map_time = 60 * 3;
					memcpy(game.m_client_list[client_h]->m_map_name, "arejail", 7);

				}
				else if (game.m_client_list[client_h]->m_level > 80)
					memcpy(game.m_client_list[client_h]->m_map_name, "resurr2", 7);
				else memcpy(game.m_client_list[client_h]->m_map_name, "elvfarm", 7);
			}
		}
	}
	else if (force_close_conn) {
		std::memset(game.m_client_list[client_h]->m_map_name, 0, sizeof(game.m_client_list[client_h]->m_map_name));
		memcpy(game.m_client_list[client_h]->m_map_name, "bisle", 5);
		game.m_client_list[client_h]->m_x = -1;
		game.m_client_list[client_h]->m_y = -1;

		hb::server::db::copy_text(game.m_client_list[client_h]->m_locked_map_name, "bisle");
		game.m_client_list[client_h]->m_locked_map_time = 10 * 60;
	}
}

void delete_client_leave_fight_map(CGame& game, int client_h)
{
	if (memcmp(game.m_client_list[client_h]->m_map_name, "fight", 5) == 0) {
		std::memset(game.m_client_list[client_h]->m_map_name, 0, sizeof(game.m_client_list[client_h]->m_map_name));
		if (game.m_client_list[client_h]->m_side == 0) {
			switch (hb::server::random_util::dice(1, 2)) {
			case 1:
				memcpy(game.m_client_list[client_h]->m_map_name, "aresden", 7);
				break;
			case 2:
				memcpy(game.m_client_list[client_h]->m_map_name, "elvine", 6);
				break;
			}
		}
		else {
			memcpy(game.m_client_list[client_h]->m_map_name, game.m_client_list[client_h]->m_location, 10);
		}
		game.m_client_list[client_h]->m_x = -1;
		game.m_client_list[client_h]->m_y = -1;
	}
}

/// <summary>Takes the player out of the party table, then tells the party he left.</summary>
/// <remarks>In 2.20 the gate server's reply came after the client was deleted. Here it comes inside party_operation, so
/// the slot goes first (the leaver is not told) and the status is Processing (the dismissal runs).</remarks>
static void send_party_leave(CGame& game, int client_h)
{
	const int party_id = game.m_client_list[client_h]->m_party_id;
	if (party_id == 0) return;

	delete_client_clear_party_slot(game, client_h);
	game.m_client_list[client_h]->m_party_status = PartyStatus::Processing;

	hb::net::PartyOpPayload partyOp{};
	partyOp.op_type = 4;
	partyOp.client_h = static_cast<uint16_t>(client_h);
	std::memcpy(partyOp.name, game.m_client_list[client_h]->m_char_name, sizeof(partyOp.name));
	partyOp.party_id = static_cast<uint16_t>(party_id);
	game.m_party_manager->party_operation(reinterpret_cast<char*>(&partyOp));
}

void delete_client_party_exit_on_save(CGame& game, int client_h)
{
	if (game.m_client_list[client_h]->m_is_init_complete) {
		send_party_leave(game, client_h);
	}
}

void delete_client_party_exit_on_detach(CGame& game, int client_h)
{
	if (game.m_client_list[client_h]->m_is_on_server_change == false) {
		send_party_leave(game, client_h);
	}
	else {
		if (game.m_client_list[client_h]->m_party_id != 0) {
			hb::net::PartyOpPayload partyOp{};
			partyOp.op_type = 7;
			partyOp.client_h = 0;
			std::memcpy(partyOp.name, game.m_client_list[client_h]->m_char_name, sizeof(partyOp.name));
			partyOp.party_id = static_cast<uint16_t>(game.m_client_list[client_h]->m_party_id);
			game.m_party_manager->party_operation(reinterpret_cast<char*>(&partyOp));
		}
	}
}

void delete_client_clear_party_slot(CGame& game, int client_h)
{
	game.m_party_manager->release_join_request(client_h);

	const int party_id = game.m_client_list[client_h]->m_party_id;
	game.m_client_list[client_h]->m_party_id = 0;
	game.m_client_list[client_h]->m_party_status = PartyStatus::Null;
	game.m_party_manager->clear_party_slot(party_id, client_h);
}

} // namespace hb::server::player_session
