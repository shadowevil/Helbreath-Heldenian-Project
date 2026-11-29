#include "game.h"
#include "network_message_manager.h"
#include "packet/shared_packets.h"
#include "dialog_box_ids.h"
#include "dialog_box_noticement.h"
#include "audio_manager.h"
#include <cstddef>
#include <cstdio>
#include <cstring>
#include <string>

namespace NetworkMessageHandlers {

void HandleRewardGold(CGame* game, char* data, uint32_t msg_size)
{
	const auto* pkt = hb::net::PacketCast<hb::net::PacketNotifyRewardGold>(data, msg_size);
	if (!pkt) return;
	game->m_player->m_reward_gold = pkt->gold;
}

void HandleServerShutdown(CGame* game, char* data, uint32_t msg_size)
{
	const auto* pkt = hb::net::PacketCast<hb::net::PacketNotifyServerShutdown>(data, msg_size);
	if (!pkt) return;

	// Enable or update the noticement dialog
	if (!game->get_dialog_box_manager().is_enabled(DialogBoxId::Noticement))
		game->get_dialog_box_manager().enable_dialog_box(DialogBoxId::Noticement, pkt->mode, pkt->seconds, 0);

	// Pass shutdown info to the dialog (seconds + custom message)
	auto* dlg = game->get_dialog_box_manager().get_dialog_as<DialogBox_Noticement>(DialogBoxId::Noticement);
	if (dlg != nullptr)
	{
		dlg->m_mode = pkt->mode;
		dlg->m_countdown_seconds = pkt->seconds;
		dlg->set_shutdown_info(pkt->seconds, pkt->message);
	}

	audio_manager::get().play_game_sound(sound_type::effect, 27, 0);
}

} // namespace NetworkMessageHandlers
