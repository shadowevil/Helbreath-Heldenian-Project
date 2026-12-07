#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

class CGame;

namespace hb::client
{
	struct entity_event;
}

/// <summary>/spectate on the client (HH-0679): while the server mirrors another player's stream to this GM, "me" is that
/// player (its name, object id, position and bars, all from the stream) and the client controls nothing.</summary>
/// <remarks>Enforcement is the server's; the client keeps itself from trying: the send path admits only the pings and
/// /spectate, command_processor takes no world input and no item use (a bag item moves on this screen only, d-180), and
/// the spectate cycle dialog sits above the HUD panel.</remarks>
namespace hb::client::spectate
{
	/// <summary>The watched player as SpectateBegin named it.</summary>
	/// <tags>spectate</tags>
	struct watched_player
	{
		std::string name;
		std::uint8_t side = 0;       // 0 Traveller, 1 Aresden, 2 Elvine
		int object_id = 0;
		int position = 0;            // 1-based place among the players the GM can cycle through; 0 unknown
		int count = 0;
	};

	/// <summary>Whether this client is watching another player.</summary>
	/// <tags>spectate</tags>
	[[nodiscard]] bool is_active();

	/// <summary>The watched player; meaningful while is_active.</summary>
	/// <tags>spectate</tags>
	[[nodiscard]] const watched_player& watched();

	/// <summary>True from a spectate start, switch or leave until the snapshot that follows it: "me" has the new name but
	/// still the previous player's appearance, so a change seen now is not the player's own (no combat-mode notice).</summary>
	/// <tags>spectate, appearance, notice</tags>
	[[nodiscard]] bool awaits_snapshot();

	/// <summary>The init data's snapshot has set "me" up: awaits_snapshot ends.</summary>
	/// <tags>spectate, snapshot</tags>
	void on_snapshot();

	/// <summary>Forgets any spectate: a new game session starts with none (Screen_OnGame::on_initialize).</summary>
	/// <tags>spectate, session</tags>
	void reset();

	/// <summary>SpectateBegin: "me" becomes the named player (its snapshot follows), the controls stop, the cycle dialog
	/// comes up.</summary>
	/// <tags>spectate, notify</tags>
	void on_begin(CGame* game, const char* data, std::uint32_t msg_size);

	/// <summary>SpectateEnd: the reason's line in the event list, and when it ends the spectate the GM's own name back (its
	/// own snapshot follows) and the cycle dialog down.</summary>
	/// <tags>spectate, notify</tags>
	void on_end(CGame* game, const char* data, std::uint32_t msg_size);

	/// <summary>The send path's allow-list: while spectating only the pings and a /spectate chat command leave.</summary>
	/// <tags>spectate, send, gate</tags>
	[[nodiscard]] bool admits_packet(const char* data, std::size_t size);

	/// <summary>Whether a notify is dropped while spectating: one that opens a dialog or asks "me" something (a party
	/// invite or result, a trade, a resurrect offer, an NPC talk, a shop quote). Second line behind the server's filter
	/// (HH-0724); a read-only "as theirs" presentation is HH-0726.</summary>
	/// <tags>spectate, notify, dialog</tags>
	[[nodiscard]] bool drops_notify(std::uint16_t notify_type);

	/// <summary>Spectating, remembers the bag's layout (item positions and order) as the server last sent it, before the
	/// GM's first local move; kept until restore_bag_layout.</summary>
	/// <tags>spectate, inventory, read-only</tags>
	void note_bag_move(CGame* game);

	/// <summary>Puts the remembered bag layout back, item by item where the slot still holds the same item: the bag shows
	/// the watched player's real layout again when it opens.</summary>
	/// <tags>spectate, inventory, read-only</tags>
	void restore_bag_layout(CGame* game);

	/// <summary>Keeps "me" on the watched player's tile: an entry about the local object id that names a tile moves the
	/// player there (the client never predicted the move).</summary>
	/// <tags>spectate, entity updates, motion</tags>
	void follow_self(CGame* game, const hb::client::entity_event& ev);

	/// <summary>Once a frame: while spectating the HUD panel and the spectate cycle dialog above it are up; otherwise the cycle dialog is down.</summary>
	/// <tags>spectate, hud, dialog</tags>
	void keep_bar(CGame* game);

	/// <summary>Sends "/spectate sub" (next, prev, leave): the spectate bar's buttons.</summary>
	/// <tags>spectate, chat command</tags>
	void send_command(CGame* game, std::string_view sub);
}
