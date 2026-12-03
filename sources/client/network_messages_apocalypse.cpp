#include "game.h"
#include "fixed_text.h"
#include "network_message_manager.h"
#include "event_list_manager.h"
#include "packet/shared_packets.h"
#include "lan_eng.h"
#include "localization.h"
#include <string_view>
#include <cstdio>
#include <format>
#include <string>
#include "screen_on_game.h"

namespace NetworkMessageHandlers {

void HandleApocGateStart(CGame* game, char* data, uint32_t msg_size)
{
	hb::client::set_top_msg(game, hb::client::tr("notice.apocalypse.portal_opened"), 10);
}

void HandleApocGateEnd(CGame* game, char* data, uint32_t msg_size)
{
	hb::client::set_top_msg(game, hb::client::tr("notice.apocalypse.portal_closed"), 10);
}

void HandleApocGateOpen(CGame* game, char* data, uint32_t msg_size)
{
	const auto* pkt = hb::net::PacketCast<hb::net::PacketNotifyApocGateOpen>(data, msg_size);
	if (!pkt) return;
	game->on_game()->m_gate_posit_x = pkt->gate_x;
	game->on_game()->m_gate_posit_y = pkt->gate_y;
	game->m_gate_map_name = hb::client::read_fixed_text(pkt->map_name);
}

void HandleApocForceRecall(CGame* game, char* data, uint32_t msg_size)
{
	event_list_manager::get().add_event(hb::client::tr("notice.apocalypse.forced_recall"), 10);
}

void HandleAbaddonKilled(CGame* game, char* data, uint32_t msg_size)
{
	std::string txt;
	const auto* pkt = hb::net::PacketCast<hb::net::PacketNotifyAbaddonKilled>(data, msg_size);
	if (!pkt) return;
	const std::string_view killer = hb::client::read_fixed_text(pkt->killer_name);
	
	txt = std::format("Abaddon is destroyed by {}", killer);
	event_list_manager::get().add_event(txt.c_str(), 10);
}

} // namespace NetworkMessageHandlers
