#include "online_list.h"
#include "game.h"
#include "client.h"
#include "server_command.h"
#include "net_messages.h"
#include "packet/shared_packets.h"
#include "db/text_copy.h"
#include "player_stats.h"
#include "common_types.h"
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <string_view>
#include <vector>

using namespace hb::shared::net;

namespace hb::server::online_list
{

/// <summary>The handles of the viewers sent a snapshot recently: only these are checked for a delta, never all clients. An
/// entry whose subscription lapsed, or whose handle now holds another session, is dropped when next met.</summary>
static std::vector<int> subscribers;

/// <summary>Returns whether the viewer still takes deltas: a snapshot was sent to it less than online_cooldown_ms -
/// online_delta_quiet_ms ago.</summary>
static bool takes_deltas(const CGame& game, const CClient& viewer, std::uint32_t now)
{
	if (!viewer.m_last_online_list_time)
		return false;
	const auto& timing = game.m_loaded_server_config.values.timing;
	const int window = (std::max)(0, timing.online_cooldown_ms - timing.online_delta_quiet_ms);
	// Unsigned subtraction stays correct across the clock's wrap
	return (now - *viewer.m_last_online_list_time) < static_cast<std::uint32_t>(window);
}

/// <summary>Returns whether the viewer lists the player: an admin-invisible GM only for a GameMaster or above.</summary>
static bool lists(const CClient& viewer, bool player_invisible)
{
	return !player_invisible || hb::server::admin::sees_invisible_gms(viewer);
}

/// <summary>Fills the entry of one listed player: the name, the side and the GM flags this viewer may see.</summary>
/// <tags>online list, gm tag, admin invisible</tags>
static hb::net::PacketOnlineListEntry make_entry(const CClient& player, bool sees_hidden)
{
	hb::net::PacketOnlineListEntry entry{};
	hb::server::db::copy_text(entry.name, std::string_view(player.m_char_name, sizeof(player.m_char_name)));
	entry.side = static_cast<std::uint8_t>(player.m_side);
	// A viewer who is sent an admin-invisible GM sees its tag too (d-183); the chat tag stays hidden while invisible
	if (hb::server::admin::gm_tag_visible(player) || (sees_hidden && hb::server::admin::is_gm_viewer(player)))
		entry.flags |= hb::net::online_entry_flag::gm_tag;
	if (sees_hidden && player.m_is_admin_invisible)
		entry.flags |= hb::net::online_entry_flag::admin_invisible;
	return entry;
}

/// <summary>Fills the GM detail entry of one listed player: the entry, then position, vitals, level and stats.</summary>
/// <tags>online list, game master, detail</tags>
static hb::net::PacketOnlineListDetailEntry make_detail_entry(CGame& game, int client_h)
{
	const CClient& player = *game.m_client_list[client_h];
	const auto narrow = [](int value)
	{
		return static_cast<std::int16_t>(std::clamp(value, static_cast<int>(std::numeric_limits<std::int16_t>::min()),
			static_cast<int>(std::numeric_limits<std::int16_t>::max())));
	};

	hb::net::PacketOnlineListDetailEntry detail{};
	detail.entry = make_entry(player, true);
	hb::server::db::copy_text(detail.map_name, std::string_view(player.m_map_name, sizeof(player.m_map_name)));
	detail.x = player.m_x;
	detail.y = player.m_y;
	detail.hp = player.m_hp;
	detail.mp = player.m_mp;
	detail.sp = player.m_sp;
	detail.max_hp = hb::server::player_stats::get_max_hp(game, client_h);
	detail.max_mp = hb::server::player_stats::get_max_mp(game, client_h);
	detail.max_sp = hb::server::player_stats::get_max_sp(game, client_h);
	detail.level = narrow(player.m_level);
	detail.str = narrow(player.m_str);
	detail.intel = narrow(player.m_int);
	detail.vit = narrow(player.m_vit);
	detail.dex = narrow(player.m_dex);
	detail.mag = narrow(player.m_mag);
	detail.charisma = narrow(player.m_charisma);
	return detail;
}

bool send_snapshot(CGame& game, int viewer_h, bool refresh)
{
	const CClient* viewer = game.m_client_list[viewer_h];
	if (viewer == nullptr) return false;

	// Decided here, never on the client: who is listed (any GM sees every GM) and the detail (a GM in GM mode only)
	const bool sees_hidden = hb::server::admin::sees_invisible_gms(*viewer);
	const bool detail = hb::server::admin::is_gm_viewer(*viewer);
	std::vector<int> listed;   // client handles
	for (int i = 1; i < hb::server::config::MaxClients; i++)
	{
		const CClient* player = game.m_client_list[i];
		if (player == nullptr || !player->m_is_init_complete) continue;
		if (!lists(*viewer, player->m_is_admin_invisible)) continue;
		listed.push_back(i);
	}

	if (std::ranges::find(subscribers, viewer_h) == subscribers.end())
		subscribers.push_back(viewer_h);

	const std::size_t entry_size = detail ? sizeof(hb::net::PacketOnlineListDetailEntry) : sizeof(hb::net::PacketOnlineListEntry);
	const auto refresh_ms = static_cast<std::uint32_t>(game.m_loaded_server_config.values.timing.online_cooldown_ms);
	std::size_t sent = 0;
	do
	{
		const std::size_t count = (std::min)(listed.size() - sent, hb::net::online_list_page_entries);
		hb::net::PacketNotifyOnlineList head{};
		head.header.msg_id = MsgId::Notify;
		head.header.msg_type = Notify::OnlineList;
		head.count = static_cast<std::uint16_t>(count);
		head.flags = static_cast<std::uint8_t>((detail ? hb::net::online_list_flag::detail : 0)
			| (refresh ? hb::net::online_list_flag::refresh : 0)
			| (sent == 0 ? hb::net::online_list_flag::first_page : 0)
			| (sent + count == listed.size() ? hb::net::online_list_flag::last_page : 0));
		head.refresh_ms = refresh_ms;

		hb::net::PacketWriter writer;
		writer.Reserve(sizeof(head) + count * entry_size);
		writer.AppendBytes(&head, sizeof(head));
		for (std::size_t i = sent; i < sent + count; i++)
		{
			if (detail)
			{
				const auto entry = make_detail_entry(game, listed[i]);
				writer.AppendBytes(&entry, sizeof(entry));
			}
			else
			{
				const auto entry = make_entry(*game.m_client_list[listed[i]], sees_hidden);
				writer.AppendBytes(&entry, sizeof(entry));
			}
		}
		// A failed send (a full queue, a closed socket) ends the snapshot: the rest would only fail too
		if (viewer->m_socket->send_msg(writer.Data(), static_cast<int>(writer.size())) < 0)
			return false;
		sent += count;
	}
	while (sent < listed.size());
	return true;
}

/// <summary>Sends each subscribed viewer the delta the player's change means to it. invisible_before / invisible_after:
/// none when the player was not or is no longer online, else whether it was and is admin-invisible.</summary>
/// <tags>online list, delta</tags>
static void publish(CGame& game, int client_h, std::optional<bool> invisible_before, std::optional<bool> invisible_after)
{
	const CClient* player = game.m_client_list[client_h];
	if (player == nullptr || !player->m_is_init_complete) return;

	const std::uint32_t now = GameClock::GetTimeMS();
	std::erase_if(subscribers, [&](int viewer_h)
	{
		const CClient* viewer = game.m_client_list[viewer_h];
		if (viewer == nullptr || !takes_deltas(game, *viewer, now))
			return true;   // lapsed, or the session is gone: the next snapshot subscribes again

		const bool before = invisible_before && lists(*viewer, *invisible_before);
		const bool after = invisible_after && lists(*viewer, *invisible_after);
		if (!before && !after)
			return false;

		hb::net::PacketNotifyOnlineListDelta delta{};
		delta.header.msg_id = MsgId::Notify;
		delta.header.msg_type = Notify::OnlineListDelta;
		delta.op = (before && after) ? hb::net::online_delta_op::changed
			: after ? hb::net::online_delta_op::joined : hb::net::online_delta_op::left;
		delta.entry = make_entry(*player, hb::server::admin::sees_invisible_gms(*viewer));
		viewer->m_socket->send_msg(reinterpret_cast<char*>(&delta), sizeof(delta));
		return false;
	});
}

void player_joined(CGame& game, int client_h)
{
	if (game.m_client_list[client_h] == nullptr) return;
	publish(game, client_h, std::nullopt, game.m_client_list[client_h]->m_is_admin_invisible);
}

void player_left(CGame& game, int client_h)
{
	if (game.m_client_list[client_h] == nullptr) return;
	std::erase(subscribers, client_h);
	publish(game, client_h, game.m_client_list[client_h]->m_is_admin_invisible, std::nullopt);
}

void player_changed(CGame& game, int client_h, bool was_invisible)
{
	if (game.m_client_list[client_h] == nullptr) return;
	publish(game, client_h, was_invisible, game.m_client_list[client_h]->m_is_admin_invisible);
}

void viewer_changed(CGame& game, int viewer_h, bool force)
{
	CClient* viewer = game.m_client_list[viewer_h];
	if (viewer == nullptr || !viewer->m_last_online_list_time) return;
	// The client keeps a list at most a cooldown old (the open dialog refreshes at the cooldown, a closed one reuses its
	// cache that long); the grace covers the refresh's margin and its trip
	constexpr std::uint32_t grace_ms = 5000;
	// A burst of changes (/gm on, /gm off, ...) pushes once a second at most; the next refresh brings the last state
	constexpr std::uint32_t min_push_gap_ms = 1000;
	const auto cooldown = static_cast<std::uint32_t>(game.m_loaded_server_config.values.timing.online_cooldown_ms);
	const std::uint32_t now = GameClock::GetTimeMS();
	if (now - *viewer->m_last_online_list_time >= cooldown + grace_ms)
		return;
	if (!force && viewer->m_last_online_push_time && now - *viewer->m_last_online_push_time < min_push_gap_ms)
		return;
	// Only a complete snapshot restarts the cooldown: after a failed one the next refresh is not refused
	if (send_snapshot(game, viewer_h, true))
	{
		viewer->m_last_online_push_time = now;
		viewer->m_last_online_list_time = now;
	}
}

} // namespace hb::server::online_list
