#include "game.h"
#include "network_message_manager.h"
#include "packet/shared_packets.h"
#include "lan_eng.h"
#include <cstdio>
#include <cstring>
#include "screen_on_game.h"

namespace NetworkMessageHandlers {

void HandleHeldenianTeleport(CGame* game, char* data, uint32_t msg_size)
{
	hb::client::set_top_msg(game, "Teleport to Heldenian field is available from now. Magic casting is forbidden until real battle.", 10);
}

void HandleHeldenianEnd(CGame* game, char* data, uint32_t msg_size)
{
	hb::client::set_top_msg(game, "Heldenian holy war has been closed.", 10);
}

void HandleHeldenianStart(CGame* game, char* data, uint32_t msg_size)
{
	hb::client::set_top_msg(game, "Heldenian real battle has been started form now on.", 10);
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
	hb::client::set_top_msg(game, "Characters will be recalled by force as Heldenian begins.", 10);
}

} // namespace NetworkMessageHandlers
