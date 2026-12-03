#include "game.h"
#include "network_message_manager.h"
#include "packet/shared_packets.h"
#include "localization.h"
#include "lan_eng.h"
#include <cstdio>
#include <cstring>
#include "screen_on_game.h"

namespace NetworkMessageHandlers {

void HandleHeldenianTeleport(CGame* game, char* data, uint32_t msg_size)
{
	hb::client::set_top_msg(game, hb::client::tr("notice.heldenian.teleport_available"), 10);
}

void HandleHeldenianEnd(CGame* game, char* data, uint32_t msg_size)
{
	hb::client::set_top_msg(game, hb::client::tr("notice.heldenian.ended"), 10);
}

void HandleHeldenianStart(CGame* game, char* data, uint32_t msg_size)
{
	hb::client::set_top_msg(game, hb::client::tr("notice.heldenian.battle_started"), 10);
}

void HandleHeldenianCount(CGame* game, char* data, uint32_t msg_size)
{
	const auto* pkt = hb::net::PacketCast<hb::net::PacketNotifyHeldenianCount>(data, msg_size);
	if (!pkt) return;
	game->on_game()->m_heldenian_aresden_left_tower = pkt->aresden_tower_left;
	game->on_game()->m_heldenian_elvine_left_tower = pkt->elvine_tower_left;
	game->on_game()->m_heldenian_aresden_flags = pkt->aresden_flags;
	game->on_game()->m_heldenian_elvine_flags = pkt->elvine_flags;
}

void HandleHeldenianRecall(CGame* game, char* data, uint32_t msg_size)
{
	hb::client::set_top_msg(game, hb::client::tr("notice.heldenian.forced_recall"), 10);
}

} // namespace NetworkMessageHandlers
