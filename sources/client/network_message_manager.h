#pragma once
#include <cstdint>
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
}
