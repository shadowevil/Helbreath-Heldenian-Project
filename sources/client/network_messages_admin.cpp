#include "game.h"
#include "network_message_manager.h"
#include "packet/shared_packets.h"
#include "dialog_box_ids.h"
#include "dialog_box_noticement.h"
#include "audio_manager.h"
#include <cstdint>
#include <optional>
#include <string_view>

namespace NetworkMessageHandlers {

void HandleRewardGold(CGame* game, char* data, uint32_t msg_size)
{
	const auto* pkt = hb::net::PacketCast<hb::net::PacketNotifyRewardGold>(data, msg_size);
	if (!pkt) return;
	game->m_player->m_reward_gold = pkt->gold;
}

/// <summary>Opens or updates the shutdown dialog as soon as a validated notice arrives.</summary>
void display_shutdown_notice(CGame* game, std::uint8_t mode, std::uint16_t seconds, std::string_view title_key,
	std::optional<std::int64_t> count, std::string_view default_body_key, std::string_view body)
{
	auto& dialogs = game->get_dialog_box_manager();
	if (!dialogs.is_enabled(DialogBoxId::Noticement))
		dialogs.enable_dialog_box(DialogBoxId::Noticement, mode, seconds, 0);

	if (auto* dialog = dialogs.get_dialog_as<DialogBox_Noticement>(DialogBoxId::Noticement))
		dialog->set_shutdown_info(mode, seconds, title_key, count, default_body_key, body);

	audio_manager::get().play_game_sound(sound_type::effect, 27, 0);
}

} // namespace NetworkMessageHandlers
