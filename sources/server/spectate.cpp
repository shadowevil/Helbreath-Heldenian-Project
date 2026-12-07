#include "spectate.h"
#include "game.h"
#include "client.h"
#include "init_data.h"
#include "item_manager.h"
#include "party_manager.h"
#include "server_messages.h"
#include "entity_stream.h"
#include "online_list.h"
#include "server_command.h"
#include "forced_logout.h"
#include "refusal_log.h"
#include "admin_level.h"
#include "game_cmd_invis.h"
#include "log.h"
#include "server_log_channels.h"
#include "net_messages.h"
#include "packet/shared_packets.h"
#include "packet/packet_config_cache.h"
#include "packet/packet_entity.h"
#include "db/text_copy.h"
#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstring>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

using namespace hb::shared::net;
using hb::log_channel;

namespace hb::server::spectate
{

/// <summary>Caps the security lines a spectating GM's client can force by sending what the gate drops.</summary>
static hb::server::refusal_log_limiter gate_refusal_log;

/// <summary>The client a link names, or nullptr when its slot is empty or now holds another connection.</summary>
static CClient* resolve(CGame& game, const link& l)
{
	if ((l.handle <= 0) || (l.handle >= hb::server::config::MaxClients)) return nullptr;
	CClient* client = game.m_client_list[l.handle];
	return ((client != nullptr) && (client->m_connection_id == l.connection_id)) ? client : nullptr;
}

/// <summary>The link naming the client in its slot now: its handle and connection id.</summary>
static link link_of(const CGame& game, int client_h)
{
	return {client_h, game.m_client_list[client_h]->m_connection_id};
}

/// <summary>Whether the client may spectate: GameMaster or above, with GM mode on (the /goto gate).</summary>
static bool may_spectate(const CClient& client)
{
	return client.m_is_gm_mode && (client.m_admin_level >= hb::shared::admin::GameMaster);
}

/// <summary>Whether the player is listed for the GM under the /online rule: an admin-invisible player only for a GM who
/// sees invisible GMs.</summary>
static bool listed_for(const CClient& gm, const CClient& player)
{
	return !player.m_is_admin_invisible || hb::server::admin::sees_invisible_gms(gm);
}

/// <summary>Whether the GM may watch the player: a logged-in player with a connection, not the GM, not a GM who is
/// spectating itself (no chains), not above the GM's own admin level, and listed for the GM under the /online rule.</summary>
static bool watchable(const CGame& game, const CClient& gm, int gm_h, int player_h)
{
	if ((player_h <= 0) || (player_h >= hb::server::config::MaxClients) || (player_h == gm_h)) return false;
	const CClient* player = game.m_client_list[player_h];
	if ((player == nullptr) || !player->m_is_init_complete || player->m_spectating
		|| hb::server::forced_logout::is_body(*player) || (player->m_admin_level > gm.m_admin_level)) return false;
	return listed_for(gm, *player);
}

/// <summary>The handles the GM can cycle through, ascending; excluded_h (a player leaving) is left out.</summary>
static std::vector<int> watchable_players(const CGame& game, int gm_h, int excluded_h)
{
	std::vector<int> players;
	const CClient& gm = *game.m_client_list[gm_h];
	for (int h = 1; h < hb::server::config::MaxClients; h++)
	{
		if ((h != excluded_h) && watchable(game, gm, gm_h, h)) players.push_back(h);
	}
	return players;
}

/// <summary>The player after (step 1) or before (step -1) from_h in the list, wrapping; none for an empty list.</summary>
static std::optional<int> step_from(const std::vector<int>& players, int from_h, int step)
{
	if (players.empty()) return std::nullopt;
	if (step > 0)
	{
		const auto next = std::upper_bound(players.begin(), players.end(), from_h);
		return (next != players.end()) ? *next : players.front();
	}
	const auto at = std::lower_bound(players.begin(), players.end(), from_h);
	return (at != players.begin()) ? *(at - 1) : players.back();
}

/// <summary>Sends the GM SpectateEnd past its mute: the reason's notice, and with ends set the spectate is over.</summary>
static void send_end(CGame& game, int gm_h, std::uint8_t reason, bool ends)
{
	hb::net::PacketNotifySpectateEnd pkt{};
	pkt.header.msg_id = MsgId::Notify;
	pkt.header.msg_type = Notify::SpectateEnd;
	pkt.reason = reason;
	pkt.ends = ends ? 1 : 0;
	game.m_client_list[gm_h]->m_socket->send_past_mute(reinterpret_cast<const char*>(&pkt), sizeof(pkt));
}

/// <summary>Sends the GM SpectateBegin past its mute: the watched player's name, side and object id, and its place
/// among the players the GM can cycle through.</summary>
static void send_begin(CGame& game, int gm_h, int player_h)
{
	const CClient& player = *game.m_client_list[player_h];
	const std::vector<int> players = watchable_players(game, gm_h, 0);
	const auto at = std::find(players.begin(), players.end(), player_h);

	hb::net::PacketNotifySpectateBegin pkt{};
	pkt.header.msg_id = MsgId::Notify;
	pkt.header.msg_type = Notify::SpectateBegin;
	hb::server::db::copy_text(pkt.name, std::string_view(player.m_char_name, sizeof(player.m_char_name)));
	pkt.side = static_cast<std::uint8_t>(player.m_side);
	pkt.object_id = static_cast<std::int16_t>(player_h);
	pkt.position = static_cast<std::uint16_t>((at != players.end()) ? (at - players.begin()) + 1 : 0);
	pkt.count = static_cast<std::uint16_t>(players.size());
	game.m_client_list[gm_h]->m_socket->send_past_mute(reinterpret_cast<const char*>(&pkt), sizeof(pkt));
}

/// <summary>The chat relay's send mode for a whisper (chat_handler).</summary>
constexpr std::uint8_t whisper_chat_type = 20;

/// <summary>Whether the message is a config reload, a config page or the config cache status: the session's own
/// config, never another player's.</summary>
static bool is_config_message(std::uint32_t msg_id)
{
	switch (msg_id)
	{
	case MSGID_RESPONSE_CONFIGCACHESTATUS:
	case MsgId::NotifyConfigReload:
	case MsgId::ItemConfigContents:
	case MsgId::MagicConfigContents:
	case MsgId::SkillConfigContents:
	case MsgId::NpcConfigContents:
	case MsgId::BalanceConfigContents:
	case MsgId::ColorPaletteConfigContents:
	case MsgId::AttributeTypeConfigContents:
	case MsgId::RecipeConfigContents:
	case MsgId::LocalizationConfigContents:
		return true;
	default:
		return false;
	}
}

/// <summary>Whether a notify opens a dialog or asks the watched player something (a party invite or result, a trade, a
/// resurrect offer, an NPC talk, a shop quote): a spectator never sees it, so none of it pops up on its screen (HH-0724).</summary>
/// <remarks>The party member list (PartyMembers) is not here: it only feeds a name list and opens nothing.</remarks>
static bool opens_personal_dialog(std::uint16_t notify_type)
{
	switch (notify_type)
	{
	case Notify::Party:
	case Notify::PartyMember:
	case Notify::QueryJoinParty:
	case Notify::OpenExchangeWindow:
	case Notify::set_exchange_item:
	case Notify::ExchangeItemComplete:
	case Notify::cancel_exchange_item:
	case Notify::ResurrectPlayer:
	case Notify::NpcTalk:
	case Notify::SellItemPrice:
	case Notify::RepairItemPrice:
	case Notify::RepairAllPrices:
		return true;
	default:
		return false;
	}
}

/// <summary>Whether a payload of the watched player's stream goes to its GMs: not what would act on the GM's own
/// connection or session (login, config caches, a disconnect or server change, the player's own /online list) and not a
/// personal dialog or query.</summary>
static bool mirrored(const char* data, std::size_t size)
{
	if (size < sizeof(hb::net::PacketHeader)) return true;
	hb::net::PacketHeader header{};
	std::memcpy(&header, data, sizeof(header));
	if (is_config_message(header.msg_id)) return false;
	switch (header.msg_id)
	{
	case MsgId::ResponseInitPlayer:
		return false;
	case MsgId::Notify:
		return (header.msg_type != Notify::ForceDisconn) && (header.msg_type != Notify::ServerChange)
			&& (header.msg_type != Notify::OnlineList) && (header.msg_type != Notify::OnlineListDelta)
			&& !opens_personal_dialog(header.msg_type);
	default:
		return true;
	}
}

/// <summary>What a spectating GM's own muted socket still sends: its config reloads and pages, a disconnect, and the
/// whispers addressed to it.</summary>
static bool passes_own_mute(const char* data, std::size_t size)
{
	if (size < sizeof(hb::net::PacketHeader)) return false;
	hb::net::PacketHeader header{};
	std::memcpy(&header, data, sizeof(header));
	if (is_config_message(header.msg_id)) return true;
	if (header.msg_id == MsgId::Notify) return header.msg_type == Notify::ForceDisconn;
	if ((header.msg_id != MsgId::CommandChatMsg) || (size < sizeof(hb::net::PacketChatRelayHeader))) return false;
	hb::net::PacketChatRelayHeader relay{};
	std::memcpy(&relay, data, sizeof(relay));
	return relay.chat_type == whisper_chat_type;
}

/// <summary>The send tap of a watched player's socket: each payload it sends goes to every GM watching it.</summary>
/// <remarks>Runs inside the player's send: it never ends a session; a failed send to a GM is that GM's socket's own
/// business (its read path cleans a dead one up).</remarks>
static void forward(CGame& game, int player_h, const char* data, std::size_t size, char key)
{
	const CClient* player = game.m_client_list[player_h];
	if ((player == nullptr) || !mirrored(data, size)) return;
	for (const link& watcher : player->m_spectators)
	{
		CClient* gm = resolve(game, watcher);
		if ((gm != nullptr) && gm->m_spectating && (gm->m_spectating->handle == player_h))
			gm->m_socket->send_past_mute(data, size, key);
	}
}

/// <summary>Takes the GM off the player it watches; the player's tap goes when its last GM does.</summary>
static void detach(CGame& game, int gm_h)
{
	CClient& gm = *game.m_client_list[gm_h];
	if (!gm.m_spectating) return;
	if (CClient* player = resolve(game, *gm.m_spectating))
	{
		std::erase_if(player->m_spectators, [gm_h](const link& watcher) { return watcher.handle == gm_h; });
		if (player->m_spectators.empty()) player->m_socket->set_send_tap({});
	}
	gm.m_spectating.reset();
}

/// <summary>Holds a socket's divert while it lives, so nothing (a throw included) leaves the socket diverted.</summary>
struct divert_scope
{
	divert_scope(std::shared_ptr<hb::shared::net::ASIOSocket> diverted, hb::shared::net::SendTap divert)
		: socket(std::move(diverted))
	{
		socket->set_divert(std::move(divert));
	}
	~divert_scope() { socket->set_divert({}); }
	divert_scope(const divert_scope&) = delete;
	divert_scope& operator=(const divert_scope&) = delete;

	std::shared_ptr<hb::shared::net::ASIOSocket> socket;
};

/// <summary>After a spectate, the GM's own state its client forgot or missed while muted: its party (the member list, or
/// cleared when it has none) and its /online list when it holds a fresh one.</summary>
/// <remarks>The whisper targets are not sent: the client keeps its own list across the spectate (the server holds only
/// the current target, which the list already has, and a second WhisperModeOn would list it twice).</remarks>
static void send_own_state(CGame& game, int gm_h)
{
	CClient& gm = *game.m_client_list[gm_h];
	if ((gm.m_party_id != 0) && (gm.m_party_status == hb::server::net::PartyStatus::Confirm))
		game.m_party_manager->get_party_info(gm_h, gm.m_char_name, gm.m_party_id);
	else
		game.send_notify_msg(0, gm_h, Notify::Party, party_event::cleared, 0, 0, 0);
	hb::server::online_list::viewer_changed(game, gm_h, true);
}

/// <summary>Logs a spectate start or switch on the commands channel: the GM and the player it now watches.</summary>
static void audit(const CGame& game, int gm_h, std::string_view what, int player_h)
{
	hb::logger::log<log_channel::commands>("{}: spectate {} '{}'", game.m_client_list[gm_h]->m_char_name, what,
		(player_h > 0) ? game.m_client_list[player_h]->m_char_name : "");
}

static void move_watchers_on(CGame& game, int player_h);
static void move_on(CGame& game, int gm_h, int player_h, std::string_view why);

/// <summary>Starts watching the player, or switches to it: SpectateBegin, then the player's snapshot diverted to the
/// GM, then the GM joins the player's mirror.</summary>
/// <remarks>A start turns on the GM's admin invisibility through the /invis path; when the GM may not use /invis the
/// watch does not start and nothing about the GM changes (d-180).</remarks>
static void start(CGame& game, int gm_h, int player_h, std::string_view why)
{
	CClient& gm = *game.m_client_list[gm_h];
	CClient& player = *game.m_client_list[player_h];
	if (!gm.m_spectating)
	{
		if (!gm.m_is_admin_invisible && !hb::server::admin::may_use_invis(game, gm))
		{
			send_end(game, gm_h, hb::net::spectate_end_reason::invis_refused, false);
			return;
		}
		// A spectating GM is nobody's target: whoever watched it moves on
		move_watchers_on(game, gm_h);
		// An open trade would hold its partner while the GM can answer nothing: it is cancelled for both, the GM still
		// unmuted so its client hears it too
		if (gm.m_is_exchange_mode || (gm.m_exchange_h != 0)) game.m_item_manager->cancel_exchange_item(gm_h);
		gm.m_spectate_was_invisible = gm.m_is_admin_invisible;
		hb::server::admin::set_admin_invisible(game, gm_h, true);
		gm.m_socket->set_own_sends_muted(true, passes_own_mute);
	}
	else
	{
		detach(game, gm_h);
	}

	gm.m_spectating = link_of(game, player_h);
	send_begin(game, gm_h, player_h);

	// The player's view as it stands, with everything already owed to it sent first (to its other GMs too)
	hb::server::entity_stream::reconcile_viewer(game, player_h);
	player.m_socket->close_batch();
	{
		const auto gm_socket = gm.m_socket;
		const divert_scope divert(player.m_socket, [gm_socket](const char* data, std::size_t size, char key)
		{
			gm_socket->send_past_mute(data, size, key);
		});
		hb::server::init_data::send_snapshot(game, player_h, false);
	}

	player.m_spectators.push_back(link_of(game, gm_h));
	if (!player.m_socket->has_send_tap())
	{
		CGame* owner = &game;
		player.m_socket->set_send_tap([owner, player_h](const char* data, std::size_t size, char key)
		{
			forward(*owner, player_h, data, size, key);
		});
	}
	audit(game, gm_h, why, player_h);
}

/// <summary>Every GM watching the player (which is leaving, or starting to spectate itself) moves to the next player,
/// or has its spectate ended when there is none.</summary>
static void move_watchers_on(CGame& game, int player_h)
{
	CClient& player = *game.m_client_list[player_h];
	const std::vector<link> watchers = std::exchange(player.m_spectators, {});
	player.m_socket->set_send_tap({});
	for (const link& watcher : watchers)
	{
		CClient* gm = resolve(game, watcher);
		if ((gm == nullptr) || !gm->m_spectating || (gm->m_spectating->handle != player_h)) continue;
		move_on(game, watcher.handle, player_h, "switch (player left)");
	}
}

/// <summary>Moves a GM already taken off player_h on to the next player it may watch, or ends its spectate when there
/// is none.</summary>
static void move_on(CGame& game, int gm_h, int player_h, std::string_view why)
{
	game.m_client_list[gm_h]->m_spectating = link{};   // still spectating: start switches rather than begins, end still ends
	const std::optional<int> next = step_from(watchable_players(game, gm_h, player_h), player_h, 1);
	if (next)
		start(game, gm_h, *next, why);
	else
		end(game, gm_h, hb::net::spectate_end_reason::no_players);
}

/// <summary>Re-checks every GM watching the player against watchable (the player promoted above a GM, gone invisible to
/// a GM who cannot see invisible GMs): each that may no longer watch it moves on or has its spectate ended.</summary>
static void recheck_watchers(CGame& game, int player_h)
{
	CClient& player = *game.m_client_list[player_h];
	const std::vector<link> watchers = player.m_spectators;
	for (const link& watcher : watchers)
	{
		CClient* gm = resolve(game, watcher);
		if ((gm == nullptr) || !gm->m_spectating || (gm->m_spectating->handle != player_h)) continue;
		if (watchable(game, *gm, watcher.handle, player_h)) continue;
		detach(game, watcher.handle);
		move_on(game, watcher.handle, player_h, "switch (player no longer watchable)");
	}
}

bool is_spectating(const CClient& client)
{
	return client.m_spectating.has_value();
}

bool has_spectators(const CClient& player)
{
	return !player.m_spectators.empty();
}

/// <summary>The arguments of a CommandChatMsg that is a /spectate command ("/spectate" alone or followed by a blank),
/// leading blanks dropped; none for any other chat.</summary>
/// <remarks>Reads the text as received, up to its NUL or the message's end and never past the chat limit, so a
/// missing terminator cannot change the command.</remarks>
static std::optional<std::string_view> spectate_args(const char* data, std::size_t msg_size)
{
	constexpr std::size_t header_size = sizeof(hb::net::PacketRequestHeaderOnly);
	constexpr std::size_t max_text_size = 91;   // chat_handler's limit
	if (msg_size <= header_size) return std::nullopt;
	std::string_view text(data + header_size, std::min(msg_size - header_size, max_text_size));
	text = text.substr(0, text.find('\0'));
	constexpr std::string_view command = "/spectate";
	if (text.size() < command.size()) return std::nullopt;
	const bool same = std::equal(command.begin(), command.end(), text.begin(), [](char a, char b)
	{
		return a == std::tolower(static_cast<unsigned char>(b));
	});
	if (!same || ((text.size() > command.size()) && (text[command.size()] != ' ') && (text[command.size()] != '\t')))
		return std::nullopt;
	text.remove_prefix(command.size());
	while (!text.empty() && ((text.front() == ' ') || (text.front() == '\t'))) text.remove_prefix(1);
	return text;
}

bool admits(CGame& game, int client_h, const char* data, std::size_t msg_size)
{
	CClient* client = game.m_client_list[client_h];
	if ((client == nullptr) || !client->m_spectating) return true;
	if (!may_spectate(*client))
	{
		end(game, client_h, hb::net::spectate_end_reason::gm_mode_off);
		return false;
	}

	std::uint32_t msg_id = 0;
	std::memcpy(&msg_id, data, sizeof(msg_id));   // the caller has checked the header is there
	if ((msg_id == MsgId::CommandCheckConnection) || (msg_id == MsgId::RequestServerTime)) return true;
	// A spectating GM's chat never reaches the chat handler or the relay: a /spectate command runs here, the rest drops
	if (msg_id == MsgId::CommandChatMsg)
	{
		if (const std::optional<std::string_view> args = spectate_args(data, msg_size))
		{
			command(game, client_h, *args);
			return false;
		}
	}

	const hb::server::refusal_log_limiter::verdict logged = gate_refusal_log.note(std::chrono::steady_clock::now());
	if (logged.suppressed > 0)
		hb::logger::warn<log_channel::security>("{} further spectating-GM message(s) not logged", logged.suppressed);
	if (logged.log)
		hb::logger::warn<log_channel::security>("Spectating GM's message dropped: 0x{:X} IP={} player={}", msg_id,
			client->m_ip_address, hb::server::escape_log_text(client->m_char_name));
	return false;
}

/// <summary>Whether a /spectate argument is the keyword, ignoring case.</summary>
static bool is_keyword(std::string_view arg, std::string_view keyword)
{
	return std::equal(arg.begin(), arg.end(), keyword.begin(), keyword.end(), [](char a, char b)
	{
		return std::tolower(static_cast<unsigned char>(a)) == b;
	});
}

/// <summary>/spectate next or prev: the player after or before the one watched (the first or last when not watching).</summary>
static void cycle(CGame& game, int gm_h, int step)
{
	const CClient& gm = *game.m_client_list[gm_h];
	const int from_h = gm.m_spectating ? gm.m_spectating->handle : ((step > 0) ? 0 : hb::server::config::MaxClients);
	const std::optional<int> next = step_from(watchable_players(game, gm_h, 0), from_h, step);
	if (!next)
	{
		send_end(game, gm_h, hb::net::spectate_end_reason::no_players, false);
		return;
	}
	if (gm.m_spectating && (gm.m_spectating->handle == *next)) return;   // the only one: nothing to switch to
	start(game, gm_h, *next, gm.m_spectating ? "switch" : "start");
}

void command(CGame& game, int gm_h, std::string_view args)
{
	CClient* gm = game.m_client_list[gm_h];
	if (gm == nullptr) return;
	// Whatever level the command's permission row is set to, only a GM in GM mode spectates
	if (!may_spectate(*gm))
	{
		send_end(game, gm_h, hb::net::spectate_end_reason::gm_mode_off, false);
		return;
	}
	while (!args.empty() && ((args.back() == ' ') || (args.back() == '\t'))) args.remove_suffix(1);

	// Bare, it watches the first player it may (the next one while watching), in the order next takes
	if (args.empty() || is_keyword(args, "next") || is_keyword(args, "prev"))
	{
		cycle(game, gm_h, is_keyword(args, "prev") ? -1 : 1);
		return;
	}
	if (is_keyword(args, "leave"))
	{
		if (gm->m_spectating)
			end(game, gm_h, hb::net::spectate_end_reason::left);
		else
			send_end(game, gm_h, hb::net::spectate_end_reason::usage, false);
		return;
	}
	const int player_h = hb::server::admin::find_client_by_name(game, std::string(args).c_str());
	// A player the GM's /online list would not show is not found either, so a hidden admin does not leak
	if ((player_h == 0) || (game.m_client_list[player_h] == nullptr) || !listed_for(*gm, *game.m_client_list[player_h]))
	{
		send_end(game, gm_h, hb::net::spectate_end_reason::not_found, false);
		return;
	}
	if (!watchable(game, *gm, gm_h, player_h))
	{
		send_end(game, gm_h, hb::net::spectate_end_reason::cannot_watch, false);
		return;
	}
	if (gm->m_spectating && (gm->m_spectating->handle == player_h)) return;
	start(game, gm_h, player_h, gm->m_spectating ? "switch" : "start");
}

void end(CGame& game, int gm_h, std::uint8_t reason)
{
	CClient* gm = game.m_client_list[gm_h];
	if ((gm == nullptr) || !gm->m_spectating) return;
	detach(game, gm_h);
	send_end(game, gm_h, reason, true);
	gm->m_socket->set_own_sends_muted(false);
	if (!gm->m_spectate_was_invisible) hb::server::admin::set_admin_invisible(game, gm_h, false);
	// The GM's own view again, its known set rebuilt from it
	hb::server::init_data::send_snapshot(game, gm_h, true);
	hb::server::entity_stream::reconcile_viewer(game, gm_h);
	send_own_state(game, gm_h);
	hb::logger::log<log_channel::commands>("{}: spectate end (reason {})", gm->m_char_name, static_cast<int>(reason));
}

void on_leave(CGame& game, int client_h)
{
	CClient* client = game.m_client_list[client_h];
	if (client == nullptr) return;
	if (client->m_spectating)
	{
		detach(game, client_h);
		client->m_socket->set_own_sends_muted(false);
		if (!client->m_spectate_was_invisible) hb::server::admin::set_admin_invisible(game, client_h, false);
		hb::logger::log<log_channel::commands>("{}: spectate end (left the game)", client->m_char_name);
	}
	if (!client->m_spectators.empty()) move_watchers_on(game, client_h);
}

void on_privilege_changed(CGame& game, int client_h)
{
	const CClient* client = game.m_client_list[client_h];
	if (client == nullptr) return;
	if (client->m_spectating)
	{
		if (!may_spectate(*client))
		{
			end(game, client_h, hb::net::spectate_end_reason::gm_mode_off);
		}
		else if (const int player_h = client->m_spectating->handle;
			(resolve(game, *client->m_spectating) != nullptr) && !watchable(game, *client, client_h, player_h))
		{
			// Its own level fell below the player it watches
			detach(game, client_h);
			move_on(game, client_h, player_h, "switch (player no longer watchable)");
		}
	}
	if (!client->m_spectators.empty()) recheck_watchers(game, client_h);
}

void mirror_self_entry(CGame& game, int player_h, const hb::net::entity_entry& entry, char key)
{
	CClient* player = game.m_client_list[player_h];
	if ((player == nullptr) || player->m_spectators.empty()) return;

	hb::net::entity_entry_bytes bytes;
	const std::size_t size = hb::net::encode_entity_entry(entry, bytes);
	if (size == 0) return;

	// Everything the player was sent before this entry reaches its GMs first (the step's MoveConfirm and new edge)
	player->m_socket->close_batch();

	hb::net::PacketHeader header{};
	header.msg_id = MsgId::EntityUpdates;
	header.msg_type = 1;   // the entry count
	std::vector<char> message(sizeof(header) + size);
	std::memcpy(message.data(), &header, sizeof(header));
	std::memcpy(message.data() + sizeof(header), bytes.data(), size);
	forward(game, player_h, message.data(), message.size(), key);
}

} // namespace hb::server::spectate
