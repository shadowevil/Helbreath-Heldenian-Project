#include "game.h"
#include "network_message_manager.h"
#include "event_list_manager.h"
#include "packet/shared_packets.h"
#include "lan_eng.h"
#include <cstdio>
#include <cstring>
#include <format>
#include <string>
#include "screen_on_game.h"

namespace NetworkMessageHandlers {

void HandleApocGateStart(CGame* game, char* data, uint32_t msg_size)
{
	hb::client::set_top_msg(game, "The portal to the Apocalypse is opened.", 10);
}

void HandleApocGateEnd(CGame* game, char* data, uint32_t msg_size)
{
	hb::client::set_top_msg(game, "The portal to the Apocalypse is closed.", 10);
}

void HandleApocGateOpen(CGame* game, char* data, uint32_t msg_size)
{
	const auto* pkt = hb::net::PacketCast<hb::net::PacketNotifyApocGateOpen>(data, msg_size);
	if (!pkt) return;
	game->on_game()->m_gate_posit_x = pkt->gate_x;
	game->on_game()->m_gate_posit_y = pkt->gate_y;
	game->m_gate_map_name.assign(pkt->map_name, strnlen(pkt->map_name, sizeof(pkt->map_name)));
}

void HandleApocForceRecall(CGame* game, char* data, uint32_t msg_size)
{
	event_list_manager::get().add_event("You are recalled by force, because the Apocalypse is started.", 10);
}

void HandleAbaddonKilled(CGame* game, char* data, uint32_t msg_size)
{
	std::string txt;
	char killer[21]{};
	const auto* pkt = hb::net::PacketCast<hb::net::PacketNotifyAbaddonKilled>(data, msg_size);
	if (!pkt) return;
	memcpy(killer, pkt->killer_name, sizeof(pkt->killer_name));
	
	txt = std::format("Abaddon is destroyed by {}", killer);
	event_list_manager::get().add_event(txt.c_str(), 10);
}

} // namespace NetworkMessageHandlers
