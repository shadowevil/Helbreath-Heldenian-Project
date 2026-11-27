#include "motion_reply.h"

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstring>
// The server folder is not on the Visual Studio include path: its headers are reached relative to this file.
#include "../game.h"
#include "../client.h"
#include "../combat_manager.h"
#include "../refusal_log.h"
#include "entity/action_id.h"
#include "entity/owner_class.h"
#include "packet/shared_packets.h"
#include "log.h"

namespace hb::server::action::motion_reply
{

namespace
{
	namespace act = hb::shared::action;
	namespace sock = hb::shared::net::socket;

	// Sends one reply to client_h; a socket failure disconnects it.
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

	// Blocks are frequent in normal play and a client can force a desync reject at will: debug on the main channel,
	// not the security audit, capped across all players (debug lines are not filtered by level).
	hb::server::refusal_log_limiter reject_log;

	void log_reject(const CClient& client, act::motion_reject::type reason)
	{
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
} // namespace

bool confirm(CGame& game, int client_h, int action)
{
	hb::net::PacketResponseMotionHeader pkt{};
	pkt.header.msg_id = hb::shared::net::MsgId::ResponseMotion;
	pkt.header.msg_type = (action == act::Type::Attack) ? act::Confirm::MotionAttackConfirm : act::Confirm::MotionConfirm;
	return send_or_drop(game, client_h, reinterpret_cast<char*>(&pkt), sizeof(pkt));
}

bool reject(CGame& game, int client_h, act::motion_reject::type reason, bool log)
{
	CClient& client = *game.m_client_list[client_h];
	client.m_is_move_blocked = true; // v2.171
	if (log)
	{
		log_reject(client, reason);
	}

	hb::net::PacketResponseMotionReject pkt{};
	pkt.header.msg_id = hb::shared::net::MsgId::ResponseMotion;
	pkt.header.msg_type = act::Confirm::MotionReject;
	pkt.x = client.m_x;
	pkt.y = client.m_y;
	return send_or_drop(game, client_h, reinterpret_cast<char*>(&pkt), sizeof(pkt));
}

bool move_reject(CGame& game, int client_h, act::motion_reject::type reason)
{
	CClient& client = *game.m_client_list[client_h];
	client.m_is_move_blocked = true;
	log_reject(client, reason);

	hb::net::PacketResponseMotionMoveReject pkt{};
	pkt.header.msg_id = hb::shared::net::MsgId::ResponseMotion;
	pkt.header.msg_type = act::Confirm::MoveReject;
	pkt.object_id = static_cast<std::uint16_t>(client_h);
	pkt.x = client.m_x;
	pkt.y = client.m_y;
	pkt.type = client.m_type;
	pkt.dir = static_cast<std::uint8_t>(client.m_dir);
	std::memcpy(pkt.name, client.m_char_name, sizeof(pkt.name));
	pkt.appearance = game.build_broadcast_appearance(client_h);
	auto status = client.m_status;
	status.pk = (client.m_player_kill_count != 0) ? 1 : 0;
	status.citizen = (client.m_side != 0) ? 1 : 0;
	status.aresden = (client.m_side == 1) ? 1 : 0;
	status.hunter = client.m_is_player_civil ? 1 : 0;
	status.relationship = game.m_combat_manager->get_player_relationship(client_h, client_h);
	pkt.status = status;
	pkt.padding = 0;
	if (!send_or_drop(game, client_h, reinterpret_cast<char*>(&pkt), sizeof(pkt)))
	{
		return false;
	}
	// locobans
	game.send_event_to_near_client_type_a(client_h, hb::shared::owner_class::Player, hb::shared::net::MsgId::EventMotion,
		act::Type::NullAction, 0, 0, 0);
	return true;
}

} // namespace hb::server::action::motion_reply
