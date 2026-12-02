#include "config_reload.h"
#include "game.h"
#include "client.h"
#include "item_manager.h"
#include "magic_manager.h"
#include "skill_manager.h"
#include "log.h"
#include "operator_store.h"
#include "db/world_content.h"
#include "db/world_loaders.h"
#include "db/player_store.h"
#include "packet/shared_packets.h"
#include "config_distribution.h"

using namespace hb::shared::net;
using namespace hb::server::net;
using namespace hb::server::config;
using namespace hb::shared::action;
using namespace hb::shared::direction;
using namespace hb::shared::item;

namespace hb::server::config_reload
{

void global_update_configs(CGame& game, char config_type)
{
	local_update_configs(game, config_type);
}

void local_update_configs(CGame& game, char config_type)
{
	hb::server::db::player_db* configDb = hb::server::db::open_player_database();
	if (configDb == nullptr) {
		hb::logger::error("the player database is unavailable, cannot reload configs");
		return;
	}

	if (config_type == 3) {
		if (load_banned_list_config(configDb, &game)) hb::logger::log("BannedList updated successfully!");
		else hb::logger::error("BannedList reload failed!");
	}
}

bool reload_named_configs(CGame& game, bool items, bool magic, bool skills, bool npcs)
{
	auto db = hb::server::db::open_world_content();
	if (!db || !reload_localized_configs(db, game, items, magic, skills, npcs)) return false;

	if (items) hb::server::config_distribution::build_magic_manual_index(game);
	hb::server::config_distribution::compute_config_hashes(game);
	return true;
}

void reload_shop_configs(CGame& game)
{
	hb::server::db::content_source configDb = hb::server::db::open_world_content();
	if (!configDb)
	{
		hb::logger::log("Shop config reload failed: {} unavailable", hb::server::db::world_content_file());
		return;
	}

	game.m_npc_shop_mappings.clear();
	game.m_shop_data.clear();
	game.m_is_shop_data_available = false;

	if (has_game_config_rows(configDb, "npc_shop_mapping") || has_game_config_rows(configDb, "shop_items"))
	{
		load_shop_configs(configDb, &game);
	}

	if (game.m_is_shop_data_available)
		hb::logger::log("Shop configs reloaded successfully ({} shops, {} NPC config mappings)",
			game.m_shop_data.size(), game.m_npc_shop_mappings.size());
	else
		hb::logger::log("Shop configs reloaded (no shop data found)");
}

void send_config_reload_notification(CGame& game, bool items, bool magic, bool skills, bool npcs, bool balance, bool colors, bool attribute_types, bool localization)
{
	hb::net::PacketNotifyConfigReload pkt{};
	pkt.header.msg_id = MsgId::NotifyConfigReload;
	pkt.header.msg_type = MsgType::Confirm;
	pkt.reload_items = items ? 1 : 0;
	pkt.reload_magic = magic ? 1 : 0;
	pkt.reload_skills = skills ? 1 : 0;
	pkt.reload_npcs = npcs ? 1 : 0;
	pkt.reload_balance = balance ? 1 : 0;
	pkt.reload_color_palette = colors ? 1 : 0;
	pkt.reload_attribute_types = attribute_types ? 1 : 0;
	pkt.reload_localization = localization ? 1 : 0;

	for (int client_h = 1; client_h < MaxClients; ++client_h)
	{
		const auto* client = game.m_client_list[client_h];
		if (client == nullptr || !client->m_is_init_complete) continue;

		const int result = client->m_socket->send_msg(reinterpret_cast<char*>(&pkt), sizeof(pkt));
		switch (result)
		{
		case hb::shared::net::socket::Event::QueueFull:
		case hb::shared::net::socket::Event::SocketError:
		case hb::shared::net::socket::Event::CriticalError:
		case hb::shared::net::socket::Event::SocketClosed:
			hb::logger::warn("Config reload notification could not be sent to client {}", client_h);
			game.delete_client(client_h, true, true);
			break;
		}
	}
}

void push_config_reload_to_clients(CGame& game, bool items, bool magic, bool skills, bool npcs, bool balance, bool colors, bool attribute_types, bool localization)
{
	int count = 0;
	for(int i = 1; i < MaxClients; i++)
	{
		if (game.m_client_list[i] != 0 && game.m_client_list[i]->m_is_init_complete)
		{
			if (localization && !hb::server::config_distribution::send_client_localization(game, i)) continue;
			if (items && !game.m_item_manager->send_client_item_configs(i)) continue;
			if (magic && !game.m_magic_manager->send_client_magic_configs(i)) continue;
			if (skills && !game.m_skill_manager->send_client_skill_configs(i)) continue;
			if (npcs && !hb::server::config_distribution::send_client_npc_configs(game, i)) continue;
			if (balance && !hb::server::config_distribution::send_client_balance_config(game, i)) continue;
			if (colors && !hb::server::config_distribution::send_client_color_palette(game, i)) continue;
			if (attribute_types && !hb::server::config_distribution::send_client_attribute_types(game, i)) continue;
			count++;
		}
	}

	hb::logger::log("Config reload pushed to {} client(s)", count);
}

void reload_color_palette(CGame& game)
{
	hb::server::db::content_source configDb = hb::server::db::open_world_content();
	if (!configDb) return;

	game.m_color_palette.clear();
	load_color_palette(configDb, game.m_color_palette);
	hb::server::config_distribution::compute_color_palette_hash(game);
}

} // namespace hb::server::config_reload
