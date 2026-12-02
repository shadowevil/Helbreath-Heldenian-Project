#include "game.h"
#include "event_list_manager.h"
#include "network_message_manager.h"
#include "packet/shared_packets.h"
#include "lan_eng.h"
#include "localization.h"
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
			event_list_manager::get().add_event(hb::client::tr("notice.tutelary_angel.acquisition_failed"), 10);
			break;
		case 2:
			event_list_manager::get().add_event(hb::client::tr("notice.tutelary_angel.insufficient_majesty_points"), 10);
			break;
		case 3:
			event_list_manager::get().add_event(hb::client::tr("notice.tutelary_angel.majesty_required"), 10);
			break;
		}
	}
} // namespace NetworkMessageHandlers
