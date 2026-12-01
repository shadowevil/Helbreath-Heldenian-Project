#include "init_data.h"
#include "game.h"
#include "common_types.h"
#include "net_messages.h"
#include "time_utils.h"
#include "client.h"
#include "npc.h"
#include "map.h"
#include "map_data_compose.h"
#include "login_server.h"
#include "item_manager.h"
#include "quest_manager.h"
#include "guild_manager.h"
#include "war_manager.h"
#include "magic_manager.h"
#include "skill_manager.h"
#include "entity_manager.h"
#include "status_effect_manager.h"
#include "regen_manager.h"
#include "refusal_log.h"
#include "wire_text.h"
#include "db/text_copy.h"
#include "log.h"
#include "server_log_channels.h"
#include "packet/shared_packets.h"
#include <chrono>
#include <cstddef>
#include <format>
#include <string>
#include <cstring>
#include "force_recall.h"
#include "notice_manager.h"
#include "notify_sender.h"
#include "entity_stream.h"
#include "config_distribution.h"
#include "teleport_handler.h"

using namespace hb::shared::net;
using namespace hb::server::net;
using namespace hb::server::config;
using namespace hb::shared::action;
using namespace hb::shared::direction;
using namespace hb::shared::item;
using hb::log_channel;
namespace sock = hb::shared::net::socket;
namespace sdelay = hb::server::delay_event;

namespace hb::server::init_data
{

/// <summary>Tells the player, once a login, how many of his stored items the server keeps but cannot load (HH-0538).</summary>
/// <tags>login, kept items, notice</tags>
static void send_kept_items_notice(CGame& game, int client_h)
{
	const CClient* client = game.m_client_list[client_h];
	if (client == nullptr || client->m_is_init_data_sent) return;
	const std::size_t kept = client->m_kept_items.size() + client->m_kept_bank_items.size();
	if (kept == 0) return;
	const std::string text = std::format("{} stored item(s) are not available now and are kept safe.", kept);
	game.send_notify_msg(0, client_h, Notify::NoticeMsg, 0, 0, 0, text.c_str());
}

/// <summary>Caps the init-data refusal warnings a peer can force on the game port.</summary>
static hb::server::refusal_log_limiter init_data_refusal_log;

void request_init_data_handler(CGame& game, int client_h, char* data, char key, size_t msg_size)
{
	int total_item_a, total_item_b, size, ret, stats;
	hb::time::local_time SysTime{};
	hb::net::PacketWriter writer;
	char initMapData[hb::shared::limits::MsgBufferSize + 1];

	if (game.m_client_list[client_h] == 0) return;

	// Init data describes a loaded character; a connection that never completed init player has none, and its
	// blank name would pass the name check below.
	if (!game.m_client_list[client_h]->m_is_init_complete)
	{
		const hb::server::refusal_log_limiter::verdict logged = init_data_refusal_log.note(std::chrono::steady_clock::now());
		if (logged.suppressed > 0)
			hb::logger::warn<log_channel::security>("{} further init-data refusal(s) not logged", logged.suppressed);
		if (logged.log)
			hb::logger::warn<log_channel::security>("Init data refused: no character loaded on client {} from {}",
				client_h, game.m_client_list[client_h]->m_ip_address);
		game.delete_client(client_h, false, false, false);
		return;
	}

	// The init-data request carries the config cache hashes only (PacketRequestInitDataHashes): the character is the
	// one RequestInitPlayer bound to this connection (m_is_init_complete above), so nothing is resent to match. An
	// empty hash is a cache miss and gets that config sent.
	const auto* exReq = game.packet_or_refuse<hb::net::PacketRequestInitDataHashes>(client_h, data, msg_size);
	if (!exReq) return;

	// Send configs FIRST so the client has item/magic/skill definitions
	// before receiving player data that references them.
	std::string clientItemHash, clientMagicHash, clientSkillHash, clientNpcHash, clientMapHash, clientBalanceHash, clientColorPaletteHash, clientAttributeTypeHash;
	{
		clientItemHash = hb::server::wire_text(exReq->itemConfigHash);
		clientMagicHash = hb::server::wire_text(exReq->magicConfigHash);
		clientSkillHash = hb::server::wire_text(exReq->skillConfigHash);
		clientNpcHash = hb::server::wire_text(exReq->npcConfigHash);
		clientMapHash = hb::server::wire_text(exReq->mapConfigHash);
		clientBalanceHash = hb::server::wire_text(exReq->balanceConfigHash);
		clientColorPaletteHash = hb::server::wire_text(exReq->colorPaletteConfigHash);
		clientAttributeTypeHash = hb::server::wire_text(exReq->attributeTypeConfigHash);
	}

	bool item_cache_valid    = (!clientItemHash.empty() && clientItemHash == game.m_config_hash[0]);
	bool magic_cache_valid   = (!clientMagicHash.empty() && clientMagicHash == game.m_config_hash[1]);
	bool skill_cache_valid   = (!clientSkillHash.empty() && clientSkillHash == game.m_config_hash[2]);
	bool npc_cache_valid     = (!clientNpcHash.empty() && clientNpcHash == game.m_config_hash[3]);
	bool map_cache_valid     = (!clientMapHash.empty() && clientMapHash == game.m_config_hash[4]);
	bool balance_cache_valid = (!clientBalanceHash.empty() && clientBalanceHash == game.m_config_hash[5]);
	bool color_palette_cache_valid = (!clientColorPaletteHash.empty() && clientColorPaletteHash == game.m_config_hash[6]);
	bool attribute_type_cache_valid = (!clientAttributeTypeHash.empty() && clientAttributeTypeHash == game.m_config_hash[7]);

	{
		hb::net::PacketResponseConfigCacheStatus cacheStatus{};
		cacheStatus.header.msg_id = MSGID_RESPONSE_CONFIGCACHESTATUS;
		cacheStatus.header.msg_type = MsgType::Confirm;
		cacheStatus.itemCacheValid = item_cache_valid ? 1 : 0;
		cacheStatus.magicCacheValid = magic_cache_valid ? 1 : 0;
		cacheStatus.skillCacheValid = skill_cache_valid ? 1 : 0;
		cacheStatus.npcCacheValid = npc_cache_valid ? 1 : 0;
		cacheStatus.mapCacheValid = map_cache_valid ? 1 : 0;
		cacheStatus.balanceCacheValid = balance_cache_valid ? 1 : 0;
		cacheStatus.colorPaletteCacheValid = color_palette_cache_valid ? 1 : 0;
		cacheStatus.attributeTypeCacheValid = attribute_type_cache_valid ? 1 : 0;
		game.m_client_list[client_h]->m_socket->send_msg(
			reinterpret_cast<char*>(&cacheStatus), sizeof(cacheStatus));
	}

	if (!item_cache_valid)    game.m_item_manager->send_client_item_configs(client_h);
	if (!magic_cache_valid)   game.m_magic_manager->send_client_magic_configs(client_h);
	if (!skill_cache_valid)   game.m_skill_manager->send_client_skill_configs(client_h);
	if (!npc_cache_valid)     hb::server::config_distribution::send_client_npc_configs(game, client_h);
	if (!map_cache_valid)     hb::server::config_distribution::send_client_map_configs(game, client_h);
	if (!balance_cache_valid) hb::server::config_distribution::send_client_balance_config(game, client_h);
	if (!color_palette_cache_valid) hb::server::config_distribution::send_client_color_palette(game, client_h);
	if (!attribute_type_cache_valid) hb::server::config_distribution::send_client_attribute_types(game, client_h);

	// A failed config send disconnects the client and frees its slot; the senders after it then send nothing
	if (game.m_client_list[client_h] == nullptr) return;

	writer.Reset();
	auto* char_pkt = writer.Append<hb::net::PacketResponsePlayerCharacterContents>();
	char_pkt->header.msg_id = MsgId::PlayerCharacterContents;
	char_pkt->header.msg_type = MsgType::Confirm;
	char_pkt->hp = game.m_client_list[client_h]->m_hp;
	char_pkt->mp = game.m_client_list[client_h]->m_mp;
	char_pkt->sp = game.m_client_list[client_h]->m_sp;
	char_pkt->ac = game.m_client_list[client_h]->m_defense_ratio;
	char_pkt->thac0 = game.m_client_list[client_h]->m_hit_ratio;
	char_pkt->level = game.m_client_list[client_h]->m_level;
	char_pkt->str = game.m_client_list[client_h]->m_str;
	char_pkt->intel = game.m_client_list[client_h]->m_int;
	char_pkt->vit = game.m_client_list[client_h]->m_vit;
	char_pkt->dex = game.m_client_list[client_h]->m_dex;
	char_pkt->mag = game.m_client_list[client_h]->m_mag;
	char_pkt->chr = game.m_client_list[client_h]->m_charisma;

	stats = (game.m_client_list[client_h]->m_str + game.m_client_list[client_h]->m_dex + game.m_client_list[client_h]->m_vit +
		game.m_client_list[client_h]->m_int + game.m_client_list[client_h]->m_mag + game.m_client_list[client_h]->m_charisma);

	game.m_client_list[client_h]->m_levelup_pool = (game.m_client_list[client_h]->m_level - 1) * game.m_levelup_stat_gain - (stats - game.m_base_stat_total);
	char_pkt->lu_point = static_cast<std::uint16_t>(game.m_client_list[client_h]->m_levelup_pool);
	char_pkt->lu_unused[0] = static_cast<std::uint8_t>(game.m_client_list[client_h]->m_var);
	char_pkt->lu_unused[1] = 0;
	char_pkt->lu_unused[2] = 0;
	char_pkt->lu_unused[3] = 0;
	char_pkt->lu_unused[4] = 0;
	char_pkt->exp = game.m_client_list[client_h]->m_exp;
	char_pkt->enemy_kills = game.m_client_list[client_h]->m_enemy_kill_count;
	char_pkt->pk_count = game.m_client_list[client_h]->m_player_kill_count;
	char_pkt->reward_gold = game.m_client_list[client_h]->m_reward_gold;
	hb::server::db::copy_text(char_pkt->location, hb::server::wire_text(game.m_client_list[client_h]->m_location));
	char_pkt->super_attack_left = static_cast<std::uint8_t>(game.m_client_list[client_h]->m_super_attack_left);
	char_pkt->max_stats = game.m_max_stat_value;
	char_pkt->max_level = game.m_max_level;
	char_pkt->max_bank_items = game.m_max_bank_items;

	game.m_client_list[client_h]->is_force_set = false;
	game.m_client_list[client_h]->m_party_id = 0;
	game.m_client_list[client_h]->m_party_status = PartyStatus::Null;
	game.m_client_list[client_h]->m_req_join_party_client_h = 0;

	ret = game.m_client_list[client_h]->m_socket->send_msg(writer.Data(), static_cast<int>(writer.size()));
	switch (ret) {
	case sock::Event::QueueFull:
	case sock::Event::SocketError:
	case sock::Event::CriticalError:
	case sock::Event::SocketClosed:
		game.delete_client(client_h, true, true);
		return;
	}

	writer.Reset();
	auto* item_header = writer.Append<hb::net::PacketResponseItemListHeader>();
	item_header->header.msg_id = MsgId::PlayerItemListContents;
	item_header->header.msg_type = MsgType::Confirm;

	total_item_a = 0;
	for(int i = 0; i < hb::shared::limits::MaxItems; i++)
		if (game.m_client_list[client_h]->m_item_list[i] != 0)
			total_item_a++;

	item_header->item_count = static_cast<std::uint8_t>(total_item_a);

	for(int i = 0; i < total_item_a; i++) {
		if (game.m_client_list[client_h]->m_item_list[i] == 0) {
			hb::logger::log<log_channel::events>("request_init_data_handler error: Client({}) Item({})", game.m_client_list[client_h]->m_char_name, i);

			game.delete_client(client_h, false, true);
			return;
		}
		auto* entry = writer.Append<hb::net::PacketItemListEntry>();
		entry->item = ItemManager::item_instance_of(*game.m_client_list[client_h]->m_item_list[i]);
		entry->is_equipped = static_cast<std::uint8_t>(game.m_client_list[client_h]->m_is_item_equipped[i]);
	}

	total_item_b = 0;
	for(int i = 0; i < hb::shared::limits::MaxBankItems; i++)
		if (game.m_client_list[client_h]->m_item_in_bank_list[i] != 0)
			total_item_b++;

	auto* bank_header = writer.Append<hb::net::PacketResponseBankItemListHeader>();
	bank_header->bank_item_count = static_cast<std::uint16_t>(total_item_b);

	for(int i = 0; i < total_item_b; i++) {
		if (game.m_client_list[client_h]->m_item_in_bank_list[i] == 0) {
			hb::logger::log<log_channel::events>("request_init_data_handler error: Client({}) Bank-Item({})", game.m_client_list[client_h]->m_char_name, i);

			game.delete_client(client_h, false, true);
			return;
		}
		auto* entry = writer.Append<hb::net::PacketBankListEntry>();
		entry->item = ItemManager::item_instance_of(*game.m_client_list[client_h]->m_item_in_bank_list[i]);
	}

	auto* mastery = writer.Append<hb::net::PacketResponseMasteryData>();
	std::memcpy(mastery->magic_mastery, game.m_client_list[client_h]->m_magic_mastery, hb::shared::limits::MaxMagicType);
	std::memcpy(mastery->skill_mastery, game.m_client_list[client_h]->m_skill_mastery, hb::shared::limits::MaxSkillType);

	ret = game.m_client_list[client_h]->m_socket->send_msg(writer.Data(), static_cast<int>(writer.size()));
	switch (ret) {
	case sock::Event::QueueFull:
	case sock::Event::SocketError:
	case sock::Event::CriticalError:
	case sock::Event::SocketClosed:
		game.delete_client(client_h, true, true);
		return;
	}

	// Send item positions right after item list so positions are applied
	// while items are still freshly initialized
	game.send_notify_msg(0, client_h, Notify::ItemPosList, 0, 0, 0, 0);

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
		(memcmp(game.m_map_list[game.m_client_list[client_h]->m_map_index]->m_location_name, "elvine", 6) == 0)
		) {

		game.m_client_list[client_h]->m_war_begin_time = GameClock::GetTimeMS();
		game.m_client_list[client_h]->m_is_war_location = true;
		hb::server::force_recall::set_force_recall_time(game, client_h);
	}
	else if ((memcmp(game.m_client_list[client_h]->m_location, "elv", 3) == 0) &&
		(memcmp(game.m_map_list[game.m_client_list[client_h]->m_map_index]->m_location_name, "aresden", 7) == 0)
		) {

		game.m_client_list[client_h]->m_war_begin_time = GameClock::GetTimeMS();
		game.m_client_list[client_h]->m_is_war_location = true;

		hb::server::force_recall::set_force_recall_time(game, client_h);
	}
	else if (((memcmp(game.m_map_list[game.m_client_list[client_h]->m_map_index]->m_location_name, "arejail", 7) == 0) ||
		(memcmp(game.m_map_list[game.m_client_list[client_h]->m_map_index]->m_location_name, "elvjail", 7) == 0))
		) {
		game.m_client_list[client_h]->m_is_war_location = true;
		game.m_client_list[client_h]->m_war_begin_time = GameClock::GetTimeMS();

		if (game.m_client_list[client_h]->m_time_left_force_recall == 0) {
			game.m_client_list[client_h]->m_time_left_force_recall = 20 * 5;
		}
		else if (game.m_client_list[client_h]->m_time_left_force_recall > 20 * 5) {
			game.m_client_list[client_h]->m_time_left_force_recall = 20 * 5;
		}

	}
	else
	{
		game.m_client_list[client_h]->m_is_war_location = false;
		game.m_client_list[client_h]->m_time_left_force_recall = 0;
		hb::server::force_recall::set_force_recall_time(game, client_h);
	}

	if ((game.m_client_list[client_h]->m_time_left_force_recall > 0) && (game.m_client_list[client_h]->m_is_war_location) && hb::server::map::is_enemy_zone(game, client_h)) {
		game.send_notify_msg(0, client_h, Notify::ForceRecallTime, game.m_client_list[client_h]->m_time_left_force_recall, 0, 0, 0);
	}

	if (game.m_client_list[client_h]->m_gizon_item_upgrade_left < 0) {
		game.m_client_list[client_h]->m_gizon_item_upgrade_left = 0;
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

	game.m_quest_manager->send_quest_contents(client_h);
	game.m_quest_manager->check_quest_environment(client_h);

	if (game.m_client_list[client_h]->m_special_ability_time == 0) {
		game.send_notify_msg(0, client_h, Notify::SpecialAbilityEnabled, 0, 0, 0, 0);
	}

	if (game.m_is_crusade_mode) {
		if (game.m_client_list[client_h]->m_crusade_guid == 0) {
			hb::server::war::drop_unowned_contribution(*game.m_client_list[client_h]);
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
		// An owed crusade reward is paid, and its contribution cleared, before this war's starts
		game.m_client_list[client_h]->m_var = 0;
		game.m_war_manager->check_crusade_result_calculation(client_h);
		const int summon_points = hb::server::war::heldenian_start_points(game, game.m_client_list[client_h]->m_charisma);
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
		hb::server::notify_sender::send_crusade_state(game, client_h, false, 0);
		game.send_notify_msg(0, client_h, Notify::ConstructionPoint, game.m_client_list[client_h]->m_construction_point, game.m_client_list[client_h]->m_war_contribution, 0, 0);
		game.m_war_manager->update_heldenian_status();
	}
	else if ((game.m_client_list[client_h]->m_var == 1) && (game.m_client_list[client_h]->m_crusade_guid == game.m_crusade_guid)) {
		game.m_client_list[client_h]->m_crusade_duty = 0;
		game.m_client_list[client_h]->m_construction_point = 0;
		game.m_client_list[client_h]->m_var = 0; // told of the end: check_crusade_result_calculation may pay him (3.82)
	}
	else {
		hb::server::war::drop_unowned_contribution(*game.m_client_list[client_h]);
		if (game.m_client_list[client_h]->m_crusade_guid == game.m_crusade_guid) {
			if (game.m_client_list[client_h]->m_var == 1) {
				hb::server::notify_sender::send_crusade_contribution(game, client_h, 0);
			}
		}
		else if (game.m_client_list[client_h]->m_heldenian_guid == 0) { // else check_heldenian_result_calculation still pays from it
			// Only a player of an earlier crusade is told it is over (2.20)
			if (game.m_client_list[client_h]->m_crusade_guid != 0)
				hb::server::notify_sender::send_crusade_contribution(game, client_h, 0);
			game.m_client_list[client_h]->m_crusade_guid = 0;
			game.m_client_list[client_h]->m_war_contribution = 0;
			game.m_client_list[client_h]->m_crusade_guid = 0;
		}
	}

	if (memcmp(game.m_client_list[client_h]->m_map_name, "fightzone", 9) == 0) {
		hb::logger::log<log_channel::log_events>("Char({})-Enter({})", game.m_client_list[client_h]->m_char_name, game.m_client_list[client_h]->m_map_name);
	}

	if (game.m_heldenian_initiated) game.send_notify_msg(0, client_h, Notify::HeldenianStart, 0, 0, 0, 0, 0);

	game.send_notify_msg(0, client_h, Notify::ConstructionPoint, game.m_client_list[client_h]->m_construction_point, game.m_client_list[client_h]->m_war_contribution, 1, 0);
	game.send_notify_msg(0, client_h, Notify::GizonItemUpgradeLeft, game.m_client_list[client_h]->m_gizon_item_upgrade_left, 0, 0, 0);

	if ((game.m_is_apocalypse_mode) && (game.m_map_list[game.m_client_list[client_h]->m_map_index]->m_is_apocalypse_map)) {
		hb::server::teleport_handler::request_teleport_handler(game, client_h, "1   ");
		// A failed send in the teleport disconnects the client
		if (game.m_client_list[client_h] == nullptr) return;
	}

	if (game.m_is_apocalypse_mode) {
		game.send_notify_msg(0, client_h, Notify::ApocGateStartMsg, 0, 0, 0, 0, 0);
	}

	game.send_notify_msg(0, client_h, Notify::Hunger, game.m_client_list[client_h]->m_hunger_status, 0, 0, 0);
	game.send_notify_msg(0, client_h, Notify::SuperAttackLeft, 0, 0, 0, 0);

	hb::server::notice_manager::request_noticement_handler(game, client_h); // send noticement when log in

	send_kept_items_notice(game, client_h);

	game.m_client_list[client_h]->m_is_init_data_sent = true;
}

} // namespace hb::server::init_data
