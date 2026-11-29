#include "game.h"
#include "network_message_manager.h"
#include "packet/shared_packets.h"
#include "lan_eng.h"
#include <cstdio>
#include <cstring>

namespace NetworkMessageHandlers {
	void HandleAngelFailed(CGame* game, char* data, uint32_t msg_size)
	{
		int v1;
		const auto* pkt = hb::net::PacketCast<hb::net::PacketNotifyAngelFailed>(data, msg_size);
		if (!pkt) return;
		v1 = pkt->reason;
		switch (v1) {
		case 1:
			game->add_event_list(DEF_MSG_NOTIFY_ANGEL_FAILED, 10);
			break;
		case 2:
			game->add_event_list(DEF_MSG_NOTIFY_ANGEL_MAJESTIC, 10);
			break;
		case 3:
			game->add_event_list(DEF_MSG_NOTIFY_ANGEL_LOW_LVL, 10);
			break;
		}
	}
} // namespace NetworkMessageHandlers
