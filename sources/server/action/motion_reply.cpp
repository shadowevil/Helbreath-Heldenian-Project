#include "motion_reply.h"

#include <chrono>
#include <cstddef>
#include <cstdint>
// The server folder is not on the Visual Studio include path: its headers are reached relative to this file.
#include "../game.h"
#include "../client.h"
#include "../refusal_log.h"
#include "entity/action_id.h"
#include "entity/owner_class.h"
#include "packet/shared_packets.h"
#include "log.h"
#include "../entity_stream.h"

namespace hb::server::action::motion_reply
{

namespace act = hb::shared::action;
namespace sock = hb::shared::net::socket;

/// <summary>Sends one reply to client_h; a socket failure disconnects it.</summary>
bool send_or_drop(CGame& game, int client_h, char* data, std::size_t size)
{
	switch (game.m_client_list[client_h]->m_socket->send_msg(data, size))
	{
	case sock::Event::QueueFull:
	case sock::Event::SocketError:
	case sock::Event::CriticalError:
	case sock::Event::SocketClosed:
		game.delete_client(client_h, true, true);
		return false;
	default:
		return true;
	}
}

/// <summary>Logs one rejected motion on the debug channel, capped across all players.</summary>
/// <tags>motion, refusal log</tags>
/// <remarks>Blocks are frequent in normal play and a client can force a desync reject at will: debug on the main channel, not the security audit (debug lines are not filtered by level).</remarks>
void log_reject(const CClient& client, act::motion_reject::type reason)
{
	static hb::server::refusal_log_limiter reject_log;
	const hb::server::refusal_log_limiter::verdict logged = reject_log.note(std::chrono::steady_clock::now());
	if (logged.suppressed > 0)
	{
		hb::logger::debug("{} further motion reject(s) not logged", logged.suppressed);
	}
	if (logged.log)
	{
		hb::logger::debug("Motion rejected ({}): player={} at {},{}", act::to_string(reason), client.m_char_name,
			client.m_x, client.m_y);
	}
}

bool confirm(CGame& game, int client_h, std::uint16_t seq)
{
	hb::net::PacketResponseMotionConfirm pkt{};
	pkt.header.msg_id = hb::shared::net::MsgId::ResponseMotion;
	pkt.header.msg_type = act::Confirm::MotionConfirm;
	pkt.seq = seq;
	return send_or_drop(game, client_h, reinterpret_cast<char*>(&pkt), sizeof(pkt));
}

bool reject(CGame& game, int client_h, std::uint16_t seq, act::motion_reject::type reason, std::uint16_t wait_ms, bool log)
{
	CClient& client = *game.m_client_list[client_h];
	if (log)
	{
		log_reject(client, reason);
	}

	hb::net::PacketResponseMotionReject pkt{};
	pkt.header.msg_id = hb::shared::net::MsgId::ResponseMotion;
	pkt.header.msg_type = act::Confirm::MotionReject;
	pkt.seq = seq;
	pkt.x = client.m_x;
	pkt.y = client.m_y;
	pkt.dir = static_cast<std::uint8_t>(client.m_dir);
	pkt.reason = reason;
	pkt.wait_ms = wait_ms;
	return send_or_drop(game, client_h, reinterpret_cast<char*>(&pkt), sizeof(pkt));
}

bool reject_step(CGame& game, int client_h, std::uint16_t seq, act::motion_reject::type reason)
{
	if (!reject(game, client_h, seq, reason, 0, true))
	{
		return false;
	}
	hb::server::entity_stream::send_event_to_near_client_type_a(game, client_h, hb::shared::owner_class::Player, act::Type::NullAction, 0, 0, 0);
	return true;
}

} // namespace hb::server::action::motion_reply
