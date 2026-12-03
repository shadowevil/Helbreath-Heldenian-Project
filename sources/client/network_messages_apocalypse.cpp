#include "game.h"
#include "fixed_text.h"
#include "network_message_manager.h"
#include "event_list_manager.h"
#include "packet/shared_packets.h"
#include "localization.h"
#include "screen_on_game.h"

namespace NetworkMessageHandlers {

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

} // namespace NetworkMessageHandlers
