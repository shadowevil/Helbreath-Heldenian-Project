#pragma once
#include <string_view>
#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <utility>
#include "item/item_instance_data.h"

class CGame;
class CItem;

namespace hb::net
{
	struct PacketItemInstance;
	struct PacketNotifyStatSnapshot;
}

class NetworkMessageManager
{
public:
	explicit NetworkMessageManager(CGame* game);
	~NetworkMessageManager() = default;

	/// <summary>Routes one incoming network message to its handler; returns false when the id is not handled.</summary>
	bool process_message(uint32_t msg_id, char* data, uint32_t msg_size);

private:
	CGame* m_game;
};

namespace NetworkMessageHandlers
{
	/// <summary>Copies a received item's instance data (count, durability, colour, special effects, attributes) onto a CItem.</summary>
	/// <tags>item, instance, protocol 5</tags>
	void apply_item_instance(CItem& item, const hb::net::PacketItemInstance& instance);

	/// <summary>Finds the first spot in the inventory area where the item's sprite overlaps no other pack item.</summary>
	/// <tags>inventory, item, position, sprite bounds</tags>
	/// <returns>True and the position in x and y, or false when no spot is free or the sprite is unknown.</returns>
	bool find_free_inventory_spot(CGame* game, short item_id, short& x, short& y);

	/// <summary>Builds the item_instance_data of a received item, for the name formatter.</summary>
	/// <tags>item, instance, name, protocol 5</tags>
	hb::shared::item::item_instance_data to_instance_data(const hb::net::PacketItemInstance& instance);

	/// <summary>Applies the server's stat snapshot: level, stats, attack delay, level-up points and majestic points; clears the pending level-up deltas.</summary>
	/// <tags>stats, level up, majestic points, protocol 5</tags>
	void apply_stat_snapshot(CGame* game, const hb::net::PacketNotifyStatSnapshot& snapshot);

	/// <summary>Builds the enter-game request for the selected character and queues it for the login server; force_login disconnects a session already in the game.</summary>
	/// <tags>login, enter game, force login, protocol 5</tags>
	/// <param name="connect_port">The port the request connects to; 0 means the normal login port.</param>
	void queue_enter_game_request(CGame* game, bool force_login, int connect_port = 0);

	/// <summary>Applies a common world event from the server: a ground item appearing or being dropped, or a magic effect.</summary>
	/// <tags>event, ground item, magic effect, effect</tags>
	void common_event_handler(CGame* game, char* data, uint32_t msg_size);

	/// <summary>Starts the illusion spell's effect on the local view: remembers the owner the player is shown as and copies that owner's appearance and status.</summary>
	/// <tags>illusion, magic effect, appearance</tags>
	void set_ilusion_effect(CGame* game, int owner_h);

	/// <summary>Opens the NPC talk dialog from an NPC-talk reply and, for a quest-giver NPC, fills its text with the quest objective, target map and contribution.</summary>
	/// <tags>npc talk, quest, dialog</tags>
	void npc_talk_handler(CGame* game, char* packet_data, uint32_t msg_size);

	/// <summary>Handles the init-player reply: on confirm sends the config hashes and waits for init data, on reject shows the world-server-full result.</summary>
	/// <tags>login, init player, config hash, protocol</tags>
	void init_player_response_handler(CGame* game, char* data, uint32_t msg_size);

	/// <summary>Handles the city hall citizenship reply: sets the dialog mode and, on success, the player's town and hunter flags from the location.</summary>
	/// <tags>citizenship, city hall, town, hunter</tags>
	void civil_right_admission_handler(CGame* game, char* data, uint32_t msg_size);

	/// <summary>Runs when a link connects: on the game link sends the player-bind request, on the login link sends the pending login packet.</summary>
	/// <tags>connection, login, game link, player bind</tags>
	void connection_establish_handler(CGame* game, char where);

	/// <summary>Handles the noticement reply: saves its text for the text dialog, opens that dialog, and opens the help dialog with a hint to press F1.</summary>
	/// <tags>noticement, news, help, dialog</tags>
	void noticement_handler(CGame* game, char* data, uint32_t msg_size);

	/// <summary>Returns whether the map data block read_map_data walks fits in size bytes: the header, then each entry and the parts its flags name.</summary>
	/// <tags>map data, packet, bounds, validation</tags>
	/// <remarks>Each caller checks its block with this before applying any of its message, so a short message is ignored whole (HH-0211).</remarks>
	bool map_data_fits(const char* data, std::size_t size);

	/// <summary>Reads a map data block into the map: each entry's owner, dead owner, ground item and dynamic object, placed from the pivot tile.</summary>
	/// <tags>map data, packet, owner, ground item, dynamic object</tags>
	void read_map_data(CGame* game, short pivot_x, short pivot_y, const char* packet_data, std::size_t size);

	/// <summary>Places or removes the dynamic object a server message names.</summary>
	/// <tags>dynamic object, map, protocol</tags>
	void dynamic_object_handler(CGame* game, char* data, uint32_t msg_size);

	/// <summary>Applies the init-data reply that enters a map: resets the player's and the world's transient state, takes the player, map, weather and light from the packet, loads the map file, and reads the first map-data window.</summary>
	/// <tags>login, map entry, init data, weather, christmas, guide map, teleport</tags>
	/// <remarks>The map data follows the header: a reply whose block does not fit is ignored before any of it applies. The weather status 4 to 6 starts the music, and ambient light 3 with snow turns on the Christmas bulbs. A teleport waiting for data is told the map has loaded while the screen is still black.</remarks>
	void init_data_response_handler(CGame* game, char* packet_data, uint32_t msg_size);

	/// <summary>Applies the server's changed settings (the level, stat and bank limits among them) and says so in the top message.</summary>
	/// <tags>server config, limits, reload</tags>
	void HandleServerConfigUpdate(CGame* game, char* data, uint32_t msg_size);

	/// <summary>Asks the server for the crusade structure map of a map; only mode 3 sends, the wire request has no mode.</summary>
	/// <tags>crusade, map status, structures, request</tags>
	void request_map_status(CGame* game, std::string_view map_name, int mode);

	/// <summary>Applies the item-list reply: rebuilds the pack and bank lists, the equipped slots, the angelic pendant stats, and the magic and skill mastery.</summary>
	/// <tags>inventory, bank, mastery, angelic pendant, login, item list</tags>
	/// <remarks>The layout is the header, item_count entries, the bank header, bank_item_count entries and the mastery data. A message too short for it, or with more items than the lists hold, is ignored before any of it applies.</remarks>
	void init_item_list(CGame* game, char* packet_data, uint32_t msg_size);

	/// <summary>Handles the bank retrieve reply: moves the taken item from the bank to the pack, tells the server its pack position, and compacts the bank list.</summary>
	/// <tags>bank, retrieve item, inventory, stackable</tags>
	/// <remarks>A stackable item whose pack slot is already occupied is only removed from the bank. The bank dialog returns to its list mode.</remarks>
	void retrieve_item_handler(CGame* game, char* data, uint32_t msg_size);

	/// <summary>Applies the player's character contents reply: hp/mp/sp, combat values, stats, level, exp, kill and PK counts, home town (nation) and the server's limits.</summary>
	/// <tags>login, character, stats, protocol</tags>
	void HandlePlayerCharacterContents(CGame* game, char* data, uint32_t msg_size);

	/// <summary>Handles one message from the game server: offers it to the active screen, then routes the messages every screen shares (configs, login replies, ping, server time).</summary>
	/// <tags>network, protocol, dispatch, config, ping</tags>
	void game_recv_msg_handler(CGame* game, uint32_t msg_size, char* data);

	/// <summary>Clears notices waiting for cache data when a new game session starts.</summary>
	/// <tags>notice, localization, login</tags>
	void clear_pending_notices();

	/// <summary>Displays queued notices in receive order once localization and any required item configuration are ready.</summary>
	/// <tags>notice, localization, cache</tags>
	void flush_pending_notices(CGame* game);

	/// <summary>Presents a validated combat caption in notice order without replaying the reward state.</summary>
	void emit_combat_reward_caption(CGame* game, std::string_view key,
		std::initializer_list<std::pair<std::string_view, std::string_view>> values, bool top_banner = false);

	/// <summary>Presents the death headline and its local instructions in notice order.</summary>
	void emit_death_notice(std::string_view key, std::string_view attacker, bool attacker_is_npc);

	/// <summary>Sets the contribution amount row when the current result's catalog becomes available.</summary>
	void emit_crusade_contribution_caption(CGame* game, std::string_view key, std::int32_t contribution);

	/// <summary>Clears queued special-ability captions at the start of a new login.</summary>
	void clear_pending_ability_captions();

	/// <summary>Discharges captions after the first complete server catalog is published.</summary>
	void flush_pending_ability_captions();

	/// <summary>Handles the server's echo of a CheckConnection: takes the latency from its send time.</summary>
	/// <tags>ping, latency, protocol</tags>
	void check_connection_handler(CGame* game, char* data, uint32_t msg_size);

	/// <summary>Handles the server time reply: feeds it to the server clock as a sample.</summary>
	/// <tags>server time, clock sync, protocol</tags>
	void server_time_handler(CGame* game, char* data, uint32_t msg_size);

	/// <summary>Sends the CheckConnection packet (the ping) with the client release and Build ID once a second while the game link is connected.</summary>
	/// <tags>ping, latency, version, timer</tags>
	void send_connection_check(CGame* game, uint32_t time);

	/// <summary>Asks the server for its time when the server clock is due a sample.</summary>
	/// <tags>server time, clock sync, timer</tags>
	void request_server_time(CGame* game, uint32_t time);

	/// <summary>Every 5 seconds of a crusade, opens the crusade job dialog for a player without a duty.</summary>
	/// <tags>crusade, job, dialog, timer</tags>
	void offer_crusade_job(CGame* game, uint32_t time);
}
