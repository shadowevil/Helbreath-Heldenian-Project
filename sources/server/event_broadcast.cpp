#include "event_broadcast.h"
#include "game.h"
#include "client.h"
#include "net_messages.h"
#include "db/logistics_log.h"
#include "packet/shared_packets.h"
#include <cstddef>
#include <cstring>

using namespace hb::shared::net;
using namespace hb::server::net;
using namespace hb::server::config;
using namespace hb::shared::action;
using namespace hb::shared::direction;
using namespace hb::shared::item;

namespace hb::server::event_broadcast
{

void broadcast_server_message(CGame& game, const char* message)
{
	if (message == nullptr || message[0] == '\0')
		return;

	// A chat relay (PacketChatRelayHeader) from "Server", chat type 10, then the message and its terminator
	constexpr size_t chat_header_size = sizeof(hb::net::PacketChatRelayHeader);
	char pkt[256];
	std::memset(pkt, 0, sizeof(pkt));

	size_t msgLen = std::strlen(message);
	if (msgLen > sizeof(pkt) - chat_header_size - 1) msgLen = sizeof(pkt) - chat_header_size - 1;

	auto& chatPkt = *reinterpret_cast<hb::net::PacketChatRelayHeader*>(pkt);
	chatPkt.header.msg_id = MsgId::CommandChatMsg;
	chatPkt.header.msg_type = 0;
	std::memcpy(chatPkt.name, "Server", 6);
	chatPkt.chat_type = 10;

	std::memcpy(pkt + chat_header_size, message, msgLen);
	pkt[chat_header_size + msgLen] = '\0';

	uint32_t size = static_cast<uint32_t>(chat_header_size + msgLen + 1);

	for(int i = 1; i < MaxClients; i++)
	{
		if (game.m_client_list[i] != nullptr && game.m_client_list[i]->m_is_init_complete)
			game.m_client_list[i]->m_socket->send_msg(pkt, size);
	}

	hb::server::db::record_chat(hb::server::db::chat_kind::server_broadcast, "Server", {}, {}, message);
}

} // namespace hb::server::event_broadcast
