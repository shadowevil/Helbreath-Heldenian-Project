#pragma once

#include <cstddef>
#include <cstdint>
#include <string_view>

class CGame;
class CClient;

namespace hb::net
{
	struct entity_entry;
}

/// <summary>/spectate (HH-0679): a GM in GM mode watches another player's game through the player's own outbound stream,
/// mirrored to the GM's socket, with no control.</summary>
/// <remarks>The GM's own stream is muted while it watches (ASIOSocket::set_own_sends_muted), all but its config reloads
/// and pages, a disconnect and the whispers addressed to it; what it gets besides is the watched
/// player's snapshot on each start and switch, then everything the player's socket sends (the send tap), plus the
/// player's own motion entries, which the player never receives (mirror_self_entry). The GM's body stays put, made
/// admin-invisible through the /invis path (admin::set_admin_invisible); its previous invisibility comes back when the
/// spectate ends. While watching, the GM may send only
/// the pings and /spectate (admits).</remarks>
namespace hb::server::spectate
{
	/// <summary>One end of a spectate: a client handle, valid while the slot still holds that connection.</summary>
	/// <tags>spectate, handle, connection id</tags>
	struct link
	{
		int handle = 0;
		std::uint64_t connection_id = 0;
	};

	/// <summary>Whether the client is watching another player.</summary>
	/// <tags>spectate</tags>
	[[nodiscard]] bool is_spectating(const CClient& client);

	/// <summary>The gate of a spectating GM's messages: true for the pings, which are then handled as usual. A /spectate
	/// chat command runs here (command) and is consumed, so a spectating GM's chat never reaches the chat handler or
	/// the relay; anything else is dropped and logged on the security channel (capped). A GM no longer in GM mode or
	/// below GameMaster has its spectate ended first, and the message is dropped.</summary>
	/// <tags>spectate, gate, security</tags>
	[[nodiscard]] bool admits(CGame& game, int client_h, const char* data, std::size_t msg_size);

	/// <summary>The /spectate command: a name starts (or switches to) watching that player; next and prev cycle (and start
	/// when not watching), and a bare /spectate is next; leave ends it. Refusals go back as SpectateEnd with ends = 0, a
	/// GM who may not use /invis (which every start turns on) included (d-180).</summary>
	/// <tags>spectate, chat command, game master</tags>
	void command(CGame& game, int gm_h, std::string_view args);

	/// <summary>Ends the GM's spectate, if any: SpectateEnd(reason), the mute lifted, the previous invisibility restored,
	/// and the GM's own snapshot sent again with its known set rebuilt.</summary>
	/// <tags>spectate, leave</tags>
	void end(CGame& game, int gm_h, std::uint8_t reason);

	/// <summary>The client is leaving the world or losing its connection: as a GM its spectate ends (nothing is sent to
	/// it); as a watched player each GM watching it moves to the next player, or ends with no_players.</summary>
	/// <tags>spectate, logout, disconnect</tags>
	void on_leave(CGame& game, int client_h);

	/// <summary>The GM's admin level or GM mode changed: a GM who may no longer spectate has its spectate ended.</summary>
	/// <tags>spectate, gm mode, admin level</tags>
	void on_privilege_changed(CGame& game, int client_h);

	/// <summary>Whether any GM watches the player.</summary>
	/// <tags>spectate</tags>
	[[nodiscard]] bool has_spectators(const CClient& player);

	/// <summary>Sends the player's own motion entry, which the player itself never receives, to each GM watching it, in
	/// order after everything the player was sent before it, its batch encrypted with the entry's key.</summary>
	/// <tags>spectate, entity stream, motion</tags>
	void mirror_self_entry(CGame& game, int player_h, const hb::net::entity_entry& entry, char key);
}
