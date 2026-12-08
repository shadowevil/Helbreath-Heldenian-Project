#include "teleport_list_manager.h"

#include "game.h"
#include "client.h"
#include "map.h"
#include "wire_text.h"
#include "item_manager.h"
#include "item/item_enums.h"
#include "db/content_reader.h"
#include "packet/packet_helpers.h"
#include "packet/packet_request.h"
#include "packet/packet_response.h"
#include "log.h"
#include "notify_sender.h"
#include "packet_guard.h"
#include "entity/owner_type.h"

#include <algorithm>
#include <array>
#include <cstring>
#include <string_view>
#include <utility>
#include "player_stats.h"
#include "teleport_handler.h"

namespace hb::server
{
	namespace net_msg = hb::shared::net;
	namespace sock = hb::shared::net::socket;

	// The client keeps this many list entries (teleport_manager::m_list) and drops the rest.
	constexpr std::size_t max_listed = 20;

	// The refusal reasons the client shows (RESPONSE_CHARGED_TELEPORT1..7).
	namespace reason
	{
		constexpr int16_t level = 1;
		constexpr int16_t hunter = 2;
		constexpr int16_t neutral = 3;
		constexpr int16_t criminal = 4;
		constexpr int16_t side = 5;
		constexpr int16_t gold = 6;
		// 3.82's code for an entry only the last Heldenian's winners may buy
		constexpr int16_t heldenian = 7;
	}

	constexpr char side_neutral = 0;
	constexpr char side_aresden = 1;
	constexpr char side_elvine = 2;

	bool parse_side(std::string_view text, teleport_side::type& side)
	{
		static constexpr std::array<std::pair<std::string_view, teleport_side::type>, 5> names{{
			{"aresden", teleport_side::aresden},
			{"elvine", teleport_side::elvine},
			{"both", teleport_side::both},
			{"all", teleport_side::all},
			{"heldenian", teleport_side::heldenian},
		}};
		for (const auto& [name, value] : names)
		{
			if (name == text)
			{
				side = value;
				return true;
			}
		}
		return false;
	}

	std::string column_string(const hb::server::db::content_statement& stmt, int column)
	{
		const unsigned char* text = stmt.column_text(column);
		return text != nullptr ? std::string(reinterpret_cast<const char*>(text)) : std::string();
	}

	bool teleport_list_manager::load(hb::server::db::content_source& db)
	{
		m_destinations.clear();
		if (!db)
			return false;

		auto stmt = db.prepare("SELECT teleport_id, npc_name, source_location, dest_map, dest_x, dest_y, cost,"
			" min_level, max_level, side, hunter_allowed, neutral_allowed, criminal_allowed"
			" FROM teleport_destinations ORDER BY teleport_id;");
		if (!stmt)
		{
			hb::logger::error("Teleport list not loaded: {}", db.last_error());
			return false;
		}

		while (stmt->step())
		{
			teleport_destination entry;
			entry.teleport_id = stmt->column_int(0);
			entry.npc_name = column_string(*stmt, 1);
			entry.source_location = column_string(*stmt, 2);
			entry.dest_map = column_string(*stmt, 3);
			entry.dest_x = stmt->column_int(4);
			entry.dest_y = stmt->column_int(5);
			entry.cost = stmt->column_int(6);
			entry.min_level = stmt->column_int(7);
			entry.max_level = stmt->column_int(8);
			entry.hunter_allowed = stmt->column_int(10) != 0;
			entry.neutral_allowed = stmt->column_int(11) != 0;
			entry.criminal_allowed = stmt->column_int(12) != 0;
			if (!parse_side(column_string(*stmt, 9), entry.side))
			{
				hb::logger::warn("Teleport destination {} skipped: unknown side", entry.teleport_id);
				continue;
			}
			m_destinations.push_back(std::move(entry));
		}

		hb::logger::log("- {} teleport destinations", m_destinations.size());
		return true;
	}

	const teleport_destination* teleport_list_manager::find(int teleport_id) const
	{
		const auto it = std::find_if(m_destinations.begin(), m_destinations.end(),
			[teleport_id](const teleport_destination& entry) { return entry.teleport_id == teleport_id; });
		return it != m_destinations.end() ? &*it : nullptr;
	}

	/// <summary>Returns true when the entry's source location is the one the client's map is in.</summary>
	/// <tags>city hall</tags>
	/// <remarks>3.82 matches the map's location name where 2.20 used the map name: the 3.82 list names locations (aresden, elvine, lost), and the city halls cityhall_1 / cityhall_2 are located in aresden / elvine.</remarks>
	bool teleport_list_manager::is_on_source(const teleport_destination& entry, const CClient& client) const
	{
		const CMap* map = m_game.m_map_list[client.m_map_index];
		return map != nullptr && wire_text(map->m_location_name) == entry.source_location;
	}

	/// <summary>Returns true when the NPC an entry's npc_name stands for is alive on the player's map (HH-0472, A18).</summary>
	/// <tags>city hall, npc, security</tags>
	/// <remarks>A18 asked for the NPC in view; the map is tested instead, as for the shop menus (HH-0271), because the menu
	/// stays open anywhere on the map and the hall door is out of view of William. The officer stands only in the city halls,
	/// so the town streets are still refused. Neither 2.20 nor 3.82 tests the NPC: 2.20 bound the list to the source map (the
	/// city hall), and 3.82's location name let a player buy from any street of the town. The names in teleport_destinations
	/// are what the client's menu sends ("William", the city hall officer), not the NPC's display name, so they map to the
	/// NPC's type here; an unknown name has no NPC and is refused.</remarks>
	bool teleport_list_manager::is_teleporter_on_map(int client_h, std::string_view npc_name, std::string_view request)
	{
		const short npc_type = (npc_name == "William") ? hb::shared::owner::William : hb::shared::owner::empty;
		return npc_type != hb::shared::owner::empty
			&& hb::server::packet_guard::npc_type_on_map(m_game, client_h, npc_type, request);
	}

	/// <summary>Returns the destination's map index, or -1 when this server has no such map.</summary>
	/// <remarks>Without this check request_teleport_handler would start a server change after the gold was taken.</remarks>
	int teleport_list_manager::dest_map_index(const teleport_destination& entry) const
	{
		char name[hb::shared::limits::MapNameLen]{};
		std::memcpy(name, entry.dest_map.data(), std::min(entry.dest_map.size(), sizeof(name) - 1));
		return hb::server::map::get_map_index(m_game, name);
	}

	/// <summary>Returns true when the player is locked to a map by a crusade.</summary>
	/// <tags>crusade</tags>
	/// <remarks>Any teleport sends such a player back to the locked map, so the gold would buy nothing.</remarks>
	bool teleport_list_manager::is_map_locked(const CClient& client) const
	{
		return std::strcmp(client.m_locked_map_name, "NONE") != 0 && client.m_locked_map_time > 0;
	}

	int16_t teleport_list_manager::refusal(const teleport_destination& entry, const CClient& client) const
	{
		// 3.82: max_level is exclusive (2.20 let max_level itself through).
		if (entry.min_level > client.m_level || entry.max_level <= client.m_level)
			return reason::level;
		if (!entry.hunter_allowed && client.m_is_player_civil)
			return reason::hunter;
		if (!entry.neutral_allowed && client.m_side == side_neutral)
			return reason::neutral;
		if (!entry.criminal_allowed && client.m_player_kill_count > 0)
			return reason::criminal;

		switch (entry.side)
		{
		case teleport_side::all:
			// 3.82: everybody
			return 0;

		case teleport_side::heldenian:
			// 3.82: the last Heldenian's winning side, combatants only, while no Heldenian runs. The winner is 0 or
			// -1 before any Heldenian ended, so only a citizen side can match.
			if ((client.m_side == side_aresden || client.m_side == side_elvine)
				&& client.m_side == m_game.m_last_heldenian_winner && !client.m_is_player_civil
				&& !m_game.m_is_heldenian_mode)
				return 0;
			return reason::heldenian;

		default:
		{
			// 2.20: both, or the player's own side; a neutral gets both or the side of the town they stand in.
			if (entry.side == teleport_side::both)
				return 0;
			const char entry_side = (entry.side == teleport_side::aresden) ? side_aresden : side_elvine;
			char player_side = client.m_side;
			if (player_side == side_neutral)
			{
				const std::string_view location = wire_text(m_game.m_map_list[client.m_map_index]->m_location_name);
				player_side = (location == "aresden") ? side_aresden : (location == "elvine") ? side_elvine : -1;
			}
			return (player_side == entry_side) ? 0 : reason::side;
		}
		}
	}

	void teleport_list_manager::send(int client_h, char* data, std::size_t size)
	{
		const int ret = m_game.m_client_list[client_h]->m_socket->send_msg(data, size);
		switch (ret)
		{
		case sock::Event::QueueFull:
		case sock::Event::SocketError:
		case sock::Event::CriticalError:
		case sock::Event::SocketClosed:
			m_game.delete_client(client_h, true, true);
			break;
		}
	}

	void teleport_list_manager::request_teleport_list_handler(int client_h, const char* data, std::size_t size)
	{
		const CClient* client = m_game.m_client_list[client_h];
		if (client == nullptr || !client->m_is_init_complete || client->m_is_killed || client->m_is_on_waiting_process)
			return;

		const auto* request = hb::net::PacketCast<hb::net::PacketRequestName20>(data, size);
		if (request == nullptr)
			return;
		const std::string_view npc_name = wire_text(request->name).substr(0, hb::shared::limits::NpcNameLen - 1);

		std::vector<hb::net::PacketResponseTeleportListEntry> entries;
		// Off the named NPC's map (HH-0472), or crusade-locked (3.82: with the locked-map notice), the list stays empty and
		// its Reject closes the menu's wait.
		const bool at_npc = is_teleporter_on_map(client_h, npc_name, "Teleport list");
		if (at_npc && is_map_locked(*client))
		{
			notify_sender::send_map_locked(m_game, client_h);
		}
		else if (at_npc)
		{
			for (const teleport_destination& entry : m_destinations)
			{
				if (entries.size() >= max_listed)
					break;
				if (!is_on_source(entry, *client) || entry.npc_name != npc_name || refusal(entry, *client) != 0
					|| dest_map_index(entry) == -1)
					continue;

				hb::net::PacketResponseTeleportListEntry& out = entries.emplace_back();
				out.index = entry.teleport_id;
				std::memcpy(out.map_name, entry.dest_map.data(), std::min(entry.dest_map.size(), sizeof(out.map_name) - 1));
				out.x = entry.dest_x;
				out.y = entry.dest_y;
				out.cost = entry.cost;
			}
		}

		hb::net::PacketResponseTeleportListHeader header{};
		header.header.msg_id = hb::shared::net::MsgId::ResponseTeleportList;
		header.header.msg_type = entries.empty() ? net_msg::MsgType::Reject : net_msg::MsgType::Confirm;
		header.count = static_cast<int32_t>(entries.size());

		hb::net::PacketWriter writer;
		writer.Reserve(sizeof(header) + entries.size() * sizeof(hb::net::PacketResponseTeleportListEntry));
		writer.AppendBytes(&header, sizeof(header));
		writer.AppendBytes(entries.data(), entries.size() * sizeof(hb::net::PacketResponseTeleportListEntry));
		send(client_h, writer.Data(), writer.size());
	}

	void teleport_list_manager::request_charged_teleport_handler(int client_h, const char* data, std::size_t size)
	{
		CClient* client = m_game.m_client_list[client_h];
		if (client == nullptr || !client->m_is_init_complete || client->m_is_killed || client->m_is_on_waiting_process)
			return;

		const auto* request = hb::net::PacketCast<hb::net::PacketRequestTeleportId>(data, size);
		if (request == nullptr)
			return;

		// 2.20: an unknown entry or one for another place is dropped without a reply.
		const teleport_destination* entry = find(request->teleport_id);
		if (entry == nullptr || !is_on_source(*entry, *client))
			return;
		// Nor is one bought off the map of the entry's own NPC (HH-0472): dropped the same way.
		if (!is_teleporter_on_map(client_h, entry->npc_name, "Charged teleport"))
			return;

		const int dest_index = dest_map_index(*entry);
		if (dest_index == -1)
		{
			hb::logger::warn("Teleport destination {} refused: map '{}' is not on this server", entry->teleport_id,
				entry->dest_map);
			return;
		}

		// The cases where request_teleport_handler would not move the player: refused before the gold is taken.
		if (is_map_locked(*client))
		{
			notify_sender::send_map_locked(m_game, client_h);
			return;
		}
		// The recall scroll's 10 s damage lock (A18): no paid way out of a fight either.
		const uint32_t damaged_ms = client->m_last_damage_taken_time;
		const bool recently_damaged = damaged_ms != 0 && GameClock::GetTimeMS() - damaged_ms < teleport_handler::damage_lock_ms;
		if (recently_damaged || (m_game.m_map_list[client->m_map_index]->m_is_recall_impossible && m_game.m_is_apocalypse_mode
			&& client->m_hp > 0))
		{
			m_game.send_notify_msg(0, client_h, net_msg::Notify::NoRecall, 0, 0, 0, nullptr);
			return;
		}

		int16_t refused = refusal(*entry, *client);
		const uint64_t gold = m_game.m_item_manager->get_item_count_by_id(client_h, hb::shared::item::ItemId::Gold);
		if (refused == 0 && gold < static_cast<uint64_t>(entry->cost))
			refused = reason::gold;

		if (refused != 0)
		{
			hb::net::PacketResponseChargedTeleport reply{};
			reply.header.msg_id = hb::shared::net::MsgId::ResponseChargedTeleport;
			reply.header.msg_type = net_msg::MsgType::Reject;
			reply.reason = refused;
			send(client_h, reinterpret_cast<char*>(&reply), sizeof(reply));
			return;
		}

		if (entry->cost > 0)
		{
			m_game.m_item_manager->set_item_count_by_id(client_h, hb::shared::item::ItemId::Gold,
				gold - static_cast<uint64_t>(entry->cost));
			hb::server::player_stats::calc_total_weight(m_game, client_h);
			// v1.4 (2.20): the gold goes to the player's town funds; m_city_status holds neutral, aresden, elvine.
			if (client->m_side >= side_neutral && client->m_side <= side_elvine)
				m_game.m_city_status[static_cast<int>(client->m_side)].funds += entry->cost;
		}

		// A server-made teleport: it calls the handler directly and so needs no RequestTeleportAuth approval
		// (HH-0274, game.cpp's RequestTeleport case).
		hb::server::teleport_handler::request_teleport_handler(m_game, client_h, "2   ", m_game.m_map_list[dest_index]->m_name, entry->dest_x,
			entry->dest_y);
	}

} // namespace hb::server
