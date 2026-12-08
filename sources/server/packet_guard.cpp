#include "packet_guard.h"

#include <chrono>
#include <cmath>
#include <cstdlib>
#include "game.h"
#include "bot_admission.h"
#include "client.h"
#include "npc.h"
#include "entity_manager.h"
#include "refusal_log.h"
#include "entity_stream.h"
#include "object_id_range.h"
#include "packet/shared_packets.h"
#include "log.h"
#include "server_log_channels.h"
#include "time_utils.h"

using hb::log_channel;
using namespace hb::server::config;

namespace hb::server::packet_guard
{

/// <summary>Adds a security line when a bot connection sends what only a probe sends (a short or unknown message) to a server whose bot
/// port did not allow probes (HH-0757): the bot host should have refused to run the probe. Called inside the refusal's capped log branch.</summary>
static void warn_unallowed_probe(const CClient& client, std::string_view kind)
{
	if (!client.m_is_bot_channel || hb::server::bot_admission::probes_allowed()) return;
	hb::logger::warn<log_channel::security>("{} message from a bot connection without bots.allow_probes (a probe would look like this): IP={} player={}",
		kind, client.m_ip_address, hb::server::escape_log_text(client.m_char_name));
}

bool within_view(const CClient& client, short x, short y)
{
	constexpr int reach_x = hb::shared::view::CenterX + hb::shared::view::RangeBuffer;
	constexpr int reach_y = hb::shared::view::CenterY + hb::shared::view::RangeBuffer;
	return (std::abs(x - client.m_x) <= reach_x) && (std::abs(y - client.m_y) <= reach_y);
}

void refuse_short_packet(CGame& game, int client_h, const char* data, std::size_t msg_size, std::size_t expected)
{
	if (game.m_client_list[client_h] == nullptr) return;
	CClient& client = *game.m_client_list[client_h];
	const auto* header = hb::net::PacketCast<hb::net::PacketHeader>(data, msg_size);
	const std::uint32_t msg_id = header ? header->msg_id : 0;
	const std::uint16_t msg_type = header ? header->msg_type : 0;

	const hb::server::refusal_log_limiter::verdict logged =
		client.m_action_state.refusal_log().note(std::chrono::steady_clock::now());
	if (logged.suppressed > 0)
	{
		hb::logger::warn<log_channel::security>("{} further packet refusal(s) not logged for player={}",
			logged.suppressed, client.m_char_name);
	}
	if (logged.log)
	{
		hb::logger::warn<log_channel::security>("Packet refused (short): IP={} player={} msg_id=0x{:X} type=0x{:X} size={} expected={}",
			client.m_ip_address, client.m_char_name, msg_id, msg_type, msg_size, expected);
		warn_unallowed_probe(client, "Short");
	}

	if (client.m_action_state.record_violation(GameClock::GetTimeMS()))
	{
		hb::logger::warn<log_channel::security>("Forged packets: IP={} player={}, sustained short packets, disconnected",
			client.m_ip_address, client.m_char_name);
		hb::server::forced_logout::begin(game, client_h, hb::server::forced_logout::cause::own_fault);
	}
}

void log_target_refusal(CGame& game, int client_h, std::string_view request, std::string_view reason, uint16_t object_id)
{
	CClient& client = *game.m_client_list[client_h];
	const hb::server::refusal_log_limiter::verdict logged =
		client.m_action_state.refusal_log().note(std::chrono::steady_clock::now());
	if (logged.suppressed > 0)
	{
		hb::logger::warn<log_channel::security>("{} further refusal(s) not logged for player={}", logged.suppressed,
			client.m_char_name);
	}
	if (logged.log)
	{
		hb::logger::warn<log_channel::security>("{} refused ({}): IP={} player={} map={} object_id={}", request, reason,
			client.m_ip_address, client.m_char_name, client.m_map_name, object_id);
	}
}

void log_unknown_message(CGame& game, int client_h, std::uint32_t msg_id)
{
	CClient& client = *game.m_client_list[client_h];
	const hb::server::refusal_log_limiter::verdict logged =
		client.m_action_state.refusal_log().note(std::chrono::steady_clock::now());
	if (logged.suppressed > 0)
	{
		hb::logger::warn<log_channel::security>("{} further refusal(s) not logged for player={}", logged.suppressed,
			hb::server::escape_log_text(client.m_char_name));
	}
	if (logged.log)
	{
		hb::logger::warn<log_channel::security>("Unknown message: 0x{:X} IP={} player={}", msg_id, client.m_ip_address,
			hb::server::escape_log_text(client.m_char_name));
		warn_unallowed_probe(client, "Unknown");
	}
}

int find_request_npc(CGame& game, int client_h, uint16_t npc_object_id, bool on_screen, std::string_view request)
{
	const CClient& client = *game.m_client_list[client_h];
	const uint16_t npc_h = hb::shared::object_id::ToNpcIndex(npc_object_id);
	if (!hb::shared::object_id::IsNpcID(npc_object_id) || (npc_h == 0) || (npc_h >= MaxNpcs) ||
		(game.m_npc_list[npc_h] == nullptr) || game.m_npc_list[npc_h]->m_is_killed)
	{
		log_target_refusal(game, client_h, request, "no such npc", npc_object_id);
		return -1;
	}
	const CNpc& npc = *game.m_npc_list[npc_h];
	if (npc.m_map_index != client.m_map_index)
	{
		log_target_refusal(game, client_h, request, "npc on another map", npc_object_id);
		return -1;
	}
	if (on_screen && !within_view(client, npc.m_x, npc.m_y))
	{
		log_target_refusal(game, client_h, request, "npc out of range", npc_object_id);
		return -1;
	}
	return npc_h;
}

bool npc_type_on_map(CGame& game, int client_h, short npc_type, std::string_view request)
{
	const CClient& client = *game.m_client_list[client_h];
	const int* active = game.m_entity_manager->get_active_entity_list();
	const int count = game.m_entity_manager->get_active_entity_count();
	for (int i = 0; i < count; ++i)
	{
		const CNpc* npc = game.m_npc_list[active[i]];
		if ((npc != nullptr) && !npc->m_is_killed && (npc->m_type == npc_type) && (npc->m_map_index == client.m_map_index))
			return true;
	}
	log_target_refusal(game, client_h, request, "no such npc on the map", 0);
	return false;
}

bool find_give_target(CGame& game, int client_h, uint16_t object_id, std::string_view request, short& owner_h, char& owner_type)
{
	if (hb::shared::object_id::IsNpcID(object_id))
	{
		const int npc_h = find_request_npc(game, client_h, object_id, false, request);
		if (npc_h < 0) return false;
		owner_h = static_cast<short>(npc_h);
		owner_type = hb::shared::owner_class::Npc;
		return true;
	}

	const CClient& client = *game.m_client_list[client_h];
	if ((object_id == 0) || (object_id >= MaxClients) || (game.m_client_list[object_id] == nullptr) ||
		(object_id == client_h) || !game.m_client_list[object_id]->m_is_init_complete || game.m_client_list[object_id]->m_is_killed)
	{
		log_target_refusal(game, client_h, request, "no such player", object_id);
		return false;
	}
	const CClient& target = *game.m_client_list[object_id];
	// Nor may anything be given to or traded with a body: nobody is there (HH-0465). Not logged, honest play trips it
	if (hb::server::forced_logout::is_body(target)) return false;
	// Not logged, and no refusal spent: a target that has just hidden trips it in honest play.
	if (hb::server::entity_stream::hidden_from(target, object_id, client, client_h)) return false;
	if ((target.m_map_index != client.m_map_index) || !within_view(client, target.m_x, target.m_y))
	{
		log_target_refusal(game, client_h, request, "player out of range", object_id);
		return false;
	}
	owner_h = static_cast<short>(object_id);
	owner_type = hb::shared::owner_class::Player;
	return true;
}

} // namespace hb::server::packet_guard
