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
#include <string>
#include <string_view>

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

teleport_claim claim_teleport_approval(CClient* client)
{
	if (client == nullptr)
	{
		return teleport_claim::none;
	}
	const teleport_claim claim = client->m_action_state.take_teleport_approval(GameClock::GetTimeMS(), client->m_map_index, client->m_x,
		client->m_y);
	if (claim != teleport_claim::none)
	{
		return claim;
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
	return teleport_claim::none;
}

/// <summary>Index of the loaded map with exactly this name, or -1.</summary>
/// <tags>teleport, map</tags>
/// <remarks>The whole name is compared: a name longer than the map name field, or one that only starts like a loaded map, finds nothing (HH-0492).</remarks>
static int find_loaded_map(const CGame& game, std::string_view name)
{
	for (int i = 0; i < MaxMaps; i++)
	{
		if (game.m_map_list[i] != nullptr && hb::server::wire_text(game.m_map_list[i]->m_name) == name)
			return i;
	}
	return -1;
}

bool is_map_loaded(const CGame& game, std::string_view name)
{
	return find_loaded_map(game, name) != -1;
}

/// <summary>Where a teleport leads, found before anything about the player changes.</summary>
/// <tags>teleport, destination</tags>
struct teleport_destination
{
	enum kind : std::uint8_t
	{
		stay,          // no tile and no recall letter: the player is placed again where they stand
		tile,          // a teleport tile: x, y and facing
		initial_point, // a recall: one of the map's initial points
		point,         // a named map: x, y
	};

	kind how = stay;
	std::string map_name;
	int x = -1;
	int y = -1;
	direction facing{};
	bool locked = false; // the player is locked to a map and is told so
};

/// <summary>Whether the teleport came from the client's own RequestTeleport; the server's own calls pass a letter '0' to '3'.</summary>
/// <tags>teleport, request</tags>
static bool is_client_request(const char* data, const char* map_name)
{
	return map_name == nullptr && !(data[0] >= '0' && data[0] <= '3');
}

/// <summary>Finds the destination of a teleport: the tile under the player, else the recall letter or the named map.</summary>
/// <tags>teleport, recall, locked map</tags>
static teleport_destination resolve_destination(const CGame& game, int client_h, const char* data, const char* map_name, int dX, int dY)
{
	const CClient& client = *game.m_client_list[client_h];
	CMap& map = *game.m_map_list[client.m_map_index];
	const std::string_view location = hb::server::wire_text(client.m_location);
	const std::string_view locked_map = hb::server::wire_text(client.m_locked_map_name);
	const bool is_locked = locked_map != "NONE" && client.m_locked_map_time > 0;

	teleport_destination dest;
	char tile_map_name[sizeof(CMap::m_name)]{};
	int tile_x = -1;
	int tile_y = -1;
	direction tile_facing{};
	bool on_tile = map.search_teleport_dest(client.m_x, client.m_y, tile_map_name, &tile_x, &tile_y, &tile_facing);

	// For client-initiated tile teleports: if the player slightly overshot the
	// teleport tile (walked through it), check the 8 adjacent tiles as a fallback.
	// Force recall calls pass data[0] as '0'-'3'; client packets do not.
	if (!on_tile && is_client_request(data, map_name))
	{
		static const short adj_dx[] = { 1, 1, 0, -1, -1, -1, 0, 1 };
		static const short adj_dy[] = { 0, 1, 1, 1, 0, -1, -1, -1 };
		for (int adj = 0; adj < 8 && !on_tile; adj++)
			on_tile = map.search_teleport_dest(client.m_x + adj_dx[adj], client.m_y + adj_dy[adj], tile_map_name, &tile_x, &tile_y, &tile_facing);
	}

	if (is_locked)
	{
		int map_side = hb::server::map::get_map_location_side(tile_map_name);
		if (map_side > 3) map_side -= 2; // New 18/05/2004
		dest.locked = map_side == 0 || client.m_side != map_side;
	}

	if (on_tile && map_name == nullptr)
	{
		dest.how = teleport_destination::tile;
		dest.map_name = dest.locked ? locked_map : hb::server::wire_text(tile_map_name);
		dest.x = dest.locked ? -1 : tile_x;
		dest.y = dest.locked ? -1 : tile_y;
		dest.facing = tile_facing;
		return dest;
	}

	switch (data[0])
	{
	case '0':
		dest.how = teleport_destination::initial_point;
		if (location.starts_with("NONE"))
			dest.map_name = "default";
		else if (location.starts_with("arehunter"))
			dest.map_name = "arefarm";
		else if (location.starts_with("elvhunter"))
			dest.map_name = "elvfarm";
		else
			dest.map_name = location;
		break;

	case '1':
		dest.how = teleport_destination::initial_point;
		if (location.starts_with("NONE"))
			dest.map_name = "default";
		else if (client.m_level > 80)
			dest.map_name = location.starts_with("are") ? "aresden" : "elvine";
		else
			dest.map_name = location.starts_with("are") ? "arefarm" : "elvfarm";
		break;

	case '2':
		dest.how = teleport_destination::point;
		if (map_name != nullptr)
			dest.map_name = map_name;
		dest.x = is_locked ? -1 : dX;
		dest.y = is_locked ? -1 : dY;
		break;

	default:
		return dest;
	}

	if (is_locked)
	{
		dest.map_name = locked_map;
		dest.locked = true;
	}
	return dest;
}

/// <summary>True when a teleport the server asks for would not be refused for the player's state or the map.</summary>
/// <tags>teleport, refusal</tags>
static bool can_teleport(const CGame& game, int client_h, const char* data, const char* map_name)
{
	const CClient* client = game.m_client_list[client_h];
	if (client == nullptr || client->m_is_killed || client->m_is_on_waiting_process)
		return false;
	const bool recall_banned = game.m_map_list[client->m_map_index]->m_is_recall_impossible && game.m_is_apocalypse_mode && client->m_hp > 0;
	if (recall_banned)
		return false;
	// The destination as teleport_player resolves it: a map lock replaces the named map
	const teleport_destination dest = resolve_destination(game, client_h, data, map_name, -1, -1);
	return dest.how == teleport_destination::stay || is_map_loaded(game, dest.map_name);
}

bool can_teleport_to(const CGame& game, int client_h, std::string_view map_name)
{
	const std::string named(map_name);
	return can_teleport(game, client_h, "2   ", named.c_str());
}

/// <summary>True while a recall from the enemy's town is refused: a force recall is running there, outside a crusade.</summary>
/// <tags>teleport, recall, force recall</tags>
/// <remarks>Only the recall letters '1' and '3' are held, and never a game master.</remarks>
static bool is_held_in_enemy_town(const CGame& game, int client_h, const char* data)
{
	const CClient& client = *game.m_client_list[client_h];
	if (client.m_is_gm_mode || client.m_time_left_force_recall <= 0 || game.m_is_crusade_mode) return false;
	if (data[0] != '1' && data[0] != '3') return false;
	const std::string_view home = hb::server::wire_text(client.m_location);
	const std::string_view here = hb::server::wire_text(game.m_map_list[client.m_map_index]->m_location_name);
	return (home.starts_with("elvine") && here.starts_with("aresden")) || (home.starts_with("aresden") && here.starts_with("elvine"));
}

bool can_recall(const CGame& game, int client_h)
{
	const char* const letter = "1   ";
	return can_teleport(game, client_h, letter, nullptr) && !is_held_in_enemy_town(game, client_h, letter);
}

/// <summary>Moves the player's record to a resolved destination on a loaded map.</summary>
/// <tags>teleport, destination</tags>
static void move_to_destination(CGame& game, int client_h, const teleport_destination& dest, int map_index)
{
	CClient& client = *game.m_client_list[client_h];
	if (dest.how == teleport_destination::initial_point)
	{
		hb::server::map::get_map_initial_point(game, map_index, &client.m_x, &client.m_y, client.m_location);
	}
	else
	{
		client.m_x = static_cast<short>(dest.x);
		client.m_y = static_cast<short>(dest.y);
	}
	if (dest.how == teleport_destination::tile)
		client.m_dir = dest.facing;
	client.m_map_index = static_cast<char>(map_index);
	hb::server::db::copy_text(client.m_map_name, hb::server::wire_text(game.m_map_list[map_index]->m_name));
}

/// <summary>Puts the player's map name back to the map they are on.</summary>
/// <tags>teleport, refusal, revival</tags>
/// <remarks>A revival writes its destination there before it asks, and a saved name that is not loaded locks the character out.</remarks>
static void restore_map_name(CGame& game, int client_h)
{
	CClient& client = *game.m_client_list[client_h];
	hb::server::db::copy_text(client.m_map_name, hb::server::wire_text(game.m_map_list[client.m_map_index]->m_name));
}

/// <summary>Logs a teleport refused because its map is not loaded, and keeps the player's map name on the map they are on.</summary>
/// <tags>teleport, refusal, map not loaded</tags>
/// <remarks>One server holds every map, so this is a data fault (HH-0502). 2.20 saved the character and handed it to another server.
/// The log is capped per player, since a forced recall asks again on every tick.
/// The map name goes back as in restore_map_name.</remarks>
static void note_unloaded_map(CGame& game, int client_h, std::string_view wanted_map)
{
	CClient& client = *game.m_client_list[client_h];
	restore_map_name(game, client_h);

	const hb::server::refusal_log_limiter::verdict logged = client.m_action_state.refusal_log().note(std::chrono::steady_clock::now());
	if (logged.suppressed > 0)
		hb::logger::warn<log_channel::security>("{} further refusal(s) not logged for player={}", logged.suppressed, hb::server::escape_log_text(client.m_char_name));
	if (!logged.log)
		return;
	hb::logger::error<log_channel::security>("Teleport refused, map '{}' is not loaded: player={} map={} x={} y={}", hb::server::escape_log_text(wanted_map),
		hb::server::escape_log_text(client.m_char_name), client.m_map_name, client.m_x, client.m_y);
}

/// <summary>Starts the war-location, force-recall and own-town timers for the map the player has just arrived on.</summary>
/// <tags>teleport, force recall, war</tags>
/// <remarks>Only a teleport that moved the player calls it; a refusal leaves the timers running (HH-0506).</remarks>
static void start_location_timers(CGame& game, int client_h)
{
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
}

/// <summary>Who asks for a teleport, which decides what a refusal does.</summary>
/// <tags>teleport, refusal, revival, force recall</tags>
namespace teleport_origin
{
	enum type : std::uint8_t
	{
		request,       // the player or a one-time event: told of a refusal
		forced_recall, // a recall asked again on every tick: a refusal says nothing
		revival,       // restart or resurrection: placed again even when refused, as the client shows the player dead
		declined,      // the client's RequestTeleport with a stale approval: always refused, answered with the map the player stands on
	};
}

/// <summary>Teleports the player, or refuses and leaves the player where they were; an answered request still ends a trade.</summary>
/// <tags>teleport, recall, revival</tags>
/// <remarks>A refused revival, and a refused RequestTeleport of the client (it waits on a black screen until init data comes), still send the player the map they are on. That holds for every refusal of the client's own request: a death, a waiting process or an apocalypse recall ban that began between the auth and the request, and a map that is not loaded (HH-0506). A dead player gets the map where the corpse lies, and nothing about their tile changes. A declined request (a stale approval) ends a trade, as the client closes its trade window on every init data, but drops no targets, deletes no summons and moves no one.</remarks>
static void teleport_player(CGame& game, int client_h, const char* data, const char* map_name, int dX, int dY, teleport_origin::type origin)
{
	char quest_remain;
	int ret, size, ex_h;
	bool is_recall_refused = false;
	hb::time::local_time SysTime{};

	if (game.m_client_list[client_h] == 0) return;
	// A client that is not in the game yet is not waiting on a teleport
	if (game.m_client_list[client_h]->m_is_init_complete == false) return;

	// The player's own RequestTeleport is always answered, with the map they are on when it is refused
	const bool is_declined = origin == teleport_origin::declined;
	const bool answers_client = is_declined || (origin == teleport_origin::request && is_client_request(data, map_name));
	const bool is_corpse = game.m_client_list[client_h]->m_is_killed;
	if (is_corpse && !answers_client) return;
	if (is_declined) is_recall_refused = true;
	if (game.m_client_list[client_h]->m_is_on_waiting_process)
	{
		if (!answers_client) return;
		is_recall_refused = true;
	}
	if ((game.m_map_list[game.m_client_list[client_h]->m_map_index]->m_is_recall_impossible) &&
		(game.m_client_list[client_h]->m_is_killed == false) && (game.m_is_apocalypse_mode) && (game.m_client_list[client_h]->m_hp > 0)) {
		game.send_notify_msg(0, client_h, Notify::NoRecall, 0, 0, 0, 0);
		if (game.m_client_list[client_h] == nullptr || (origin != teleport_origin::revival && !answers_client)) return;
		is_recall_refused = true;
	}
	if (is_recall_refused || is_corpse) restore_map_name(game, client_h);
	if (is_held_in_enemy_town(game, client_h, data)) return;

	// The destination is settled before the trade, the summons or the tile change, so a refusal changes none of them.
	const teleport_destination dest = (is_recall_refused || is_corpse) ? teleport_destination{} : resolve_destination(game, client_h, data, map_name, dX, dY);
	const int dest_index = dest.how == teleport_destination::stay ? -1 : find_loaded_map(game, dest.map_name);
	const bool is_map_refused = dest.how != teleport_destination::stay && dest_index == -1;
	if (is_map_refused) {
		note_unloaded_map(game, client_h, dest.map_name);
		if (origin != teleport_origin::forced_recall)
			game.send_notify_msg(0, client_h, Notify::TeleportRejected, teleport_reject_reason::unavailable, 0, 0, 0);
		if (game.m_client_list[client_h] == nullptr) return;
		if (origin != teleport_origin::revival && !is_client_request(data, map_name)) return;
	}

	// The client closes its trade window on every init data, so a trade ends on a declined request too
	if (game.m_client_list[client_h]->m_is_exchange_mode) {
		ex_h = game.m_client_list[client_h]->m_exchange_h;
		game.m_item_manager->clear_exchange_status(ex_h);
		game.m_item_manager->clear_exchange_status(client_h);
	}

	// A declined request keeps the player where they are: no one stops targeting them, no summons go
	if (!is_declined) {
		game.m_combat_manager->remove_from_target(client_h, hb::shared::owner_class::Player);

		for (int i = 0; i < MaxNpcs; i++)
			if (game.m_npc_list[i] != 0) {
				if ((game.m_npc_list[i]->m_is_summoned) &&
					(game.m_npc_list[i]->m_follow_owner_index == client_h) &&
					(game.m_npc_list[i]->m_follow_owner_type == hb::shared::owner_class::Player)) {
					game.m_entity_manager->delete_entity(i);
				}
			}
	}

	// A corpse stays where it lies: clearing its tile would also clear its dead owner entry. A declined request leaves the player on their tile.
	const bool is_unmoved = is_corpse || is_declined;
	if (!is_unmoved) {
		game.m_map_list[game.m_client_list[client_h]->m_map_index]->clear_owner(13, client_h, hb::shared::owner_class::Player,
			game.m_client_list[client_h]->m_x,
			game.m_client_list[client_h]->m_y);

		hb::server::entity_stream::send_event_to_near_client_type_a(game, client_h, hb::shared::owner_class::Player, MsgType::Reject, 0, 0, 0);
	}

	if (dest_index != -1) move_to_destination(game, client_h, dest, dest_index);

	hb::server::player_modes::set_playing_status(game, client_h);
	game.m_client_list[client_h]->m_status.pk = (game.m_client_list[client_h]->m_player_kill_count != 0) ? 1 : 0;
	game.m_client_list[client_h]->m_status.citizen = (game.m_client_list[client_h]->m_side != 0) ? 1 : 0;
	game.m_client_list[client_h]->m_status.aresden = (game.m_client_list[client_h]->m_side == 1) ? 1 : 0;
	game.m_client_list[client_h]->m_status.hunter = game.m_client_list[client_h]->m_is_player_civil ? 1 : 0;

	if (dest.locked && !is_map_refused) game.send_notify_msg(0, client_h, Notify::LockedMap, game.m_client_list[client_h]->m_locked_map_time, 0, 0, game.m_client_list[client_h]->m_locked_map_name);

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
	if (!is_unmoved)
	{
		if (game.m_client_list[client_h]->m_x == -1 && game.m_client_list[client_h]->m_y == -1)
		{
			hb::server::map::get_map_initial_point(game, game.m_client_list[client_h]->m_map_index,
				&game.m_client_list[client_h]->m_x, &game.m_client_list[client_h]->m_y,
				game.m_map_list[game.m_client_list[client_h]->m_map_index]->m_location_name);
		}
		hb::server::map::get_empty_position(game, &game.m_client_list[client_h]->m_x, &game.m_client_list[client_h]->m_y, game.m_client_list[client_h]->m_map_index);
	}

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

	if (!is_unmoved)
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

	if (!is_unmoved)
		hb::server::entity_stream::send_event_to_near_client_type_a(game, client_h, hb::shared::owner_class::Player, MsgType::Confirm, 0, 0, 0);
	hb::server::entity_stream::reconcile_viewer(game, client_h);

	// A refusal moved nothing: the war and force-recall timers go on as they were
	if (dest_index != -1) start_location_timers(game, client_h);

	game.send_notify_msg(0, client_h, Notify::SafeAttackMode, 0, 0, 0, 0);
	game.send_notify_msg(0, client_h, Notify::DownSkillIndexSet, game.m_client_list[client_h]->m_down_skill_index, 0, 0, 0);
	game.send_notify_msg(0, client_h, Notify::ItemPosList, 0, 0, 0, 0);
	game.m_quest_manager->send_quest_contents(client_h);
	game.m_quest_manager->check_quest_environment(client_h);

	if (game.m_client_list[client_h]->m_special_ability_time == 0)
		game.send_notify_msg(0, client_h, Notify::SpecialAbilityEnabled, 0, 0, 0, 0);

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
		if (game.m_heldenian_initiated) {
			game.send_notify_msg(0, client_h, Notify::HeldenianStart, 0, 0, 0, 0);
		}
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

	if (game.m_client_list[client_h]->m_quest != 0) {
		quest_remain = (game.m_quest_manager->m_quest_config_list[game.m_client_list[client_h]->m_quest]->m_max_count - game.m_client_list[client_h]->m_cur_quest_count);
		game.send_notify_msg(0, client_h, Notify::QuestCounter, quest_remain, 0, 0, 0);
		game.m_quest_manager->check_is_quest_completed(client_h);
	}

	game.send_notify_msg(0, client_h, Notify::Hunger, game.m_client_list[client_h]->m_hunger_status, 0, 0, 0);
	game.send_notify_msg(0, client_h, Notify::SuperAttackLeft, 0, 0, 0, 0);
}

void request_teleport_handler(CGame& game, int client_h, const char* data, const char* map_name, int dX, int dY)
{
	if (game.m_client_list[client_h] != nullptr && hb::server::forced_logout::is_body(*game.m_client_list[client_h])) return;
	teleport_player(game, client_h, data, map_name, dX, dY, teleport_origin::request);
}

void decline_teleport_request(CGame& game, int client_h)
{
	teleport_player(game, client_h, "    ", nullptr, -1, -1, teleport_origin::declined);
}

void force_recall_teleport(CGame& game, int client_h, const char* data, const char* map_name, int dX, int dY)
{
	if (game.m_client_list[client_h] != nullptr && hb::server::forced_logout::is_body(*game.m_client_list[client_h])) return;
	teleport_player(game, client_h, data, map_name, dX, dY, teleport_origin::forced_recall);
}

void revival_teleport(CGame& game, int client_h, const char* map_name, int dX, int dY)
{
	teleport_player(game, client_h, "2   ", map_name, dX, dY, teleport_origin::revival);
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

	const int dest_map_index = find_loaded_map(game, hb::server::wire_text(dest_map_name));
	if (dest_map_index < 0) {
		note_unloaded_map(game, client_h, hb::server::wire_text(dest_map_name));
		game.send_notify_msg(0, client_h, Notify::TeleportRejected, teleport_reject_reason::unavailable, 0, 0, 0);
		return;
	}

	if (!game.m_client_list[client_h]->m_is_gm_mode) {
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
