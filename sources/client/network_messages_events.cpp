#include "game.h"
#include "network_message_manager.h"
#include "packet/shared_packets.h"
#include "lan_eng.h"
#include <cstdio>
#include <cstring>
#include "dialog_box_ids.h"
#include <format>
#include <string>

namespace NetworkMessageHandlers {
	void HandleSpawnEvent(CGame* game, char* data, uint32_t msg_size)
	{
		const auto* pkt = hb::net::PacketCast<hb::net::PacketNotifySpawnEvent>(data, msg_size);
		if (!pkt) return;
		game->m_monster_id = pkt->monster_id;
		game->m_event_x = pkt->x;
		game->m_event_y = pkt->y;
		game->m_monster_event_time = game->m_cur_time;
	}

	void HandleResurrectPlayer(CGame* game, char* data, uint32_t msg_size)
	{
		game->get_dialog_box_manager().enable_dialog_box(DialogBoxId::Resurrect, 0, 0, 0);
	}
} // namespace NetworkMessageHandlers
