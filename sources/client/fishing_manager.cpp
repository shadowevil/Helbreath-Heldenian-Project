
#include "fishing_manager.h"
#include "game.h"
#include "event_list_manager.h"
#include "packet/shared_packets.h"
#include "lan_eng.h"
#include "localization.h"
#include "dialog_box_ids.h"
#include "dialog_box_fishing.h"
#include "audio_manager.h"

void fishing_manager::handle_fish_chance(char* data, uint32_t msg_size)
{
	if (!m_game) return;
	int fish_chance;
	const auto* pkt = hb::net::PacketCast<hb::net::PacketNotifyFishChance>(data, msg_size);
	if (!pkt) return;
	fish_chance = pkt->chance;
	auto* fish_dlg = m_game->get_dialog_box_manager().get_dialog_as<DialogBox_Fishing>(DialogBoxId::Fishing);
	if (fish_dlg) fish_dlg->m_catch_chance = fish_chance;
}

void fishing_manager::handle_event_fish_mode(char* data, uint32_t msg_size)
{
	if (!m_game) return;
	const auto* pkt = hb::net::PacketCast<hb::net::PacketNotifyEventFishMode>(data, msg_size);
	if (!pkt) return;

	auto& dialogs = m_game->get_dialog_box_manager();
	auto* fish_dialog = dialogs.get_dialog_as<DialogBox_Fishing>(DialogBoxId::Fishing);
	if (fish_dialog != nullptr)
	{
		fish_dialog->set_preview(pkt->item_id, pkt->made_plus);
		dialogs.enable_dialog_box(DialogBoxId::Fishing, 0, 0, pkt->price);
	}

	event_list_manager::get().add_event(hb::client::tr("notice.fishing.started"), 10);
}

void fishing_manager::handle_fish_canceled(char* data, uint32_t msg_size)
{
	if (!m_game) return;
	const auto* pkt = hb::net::PacketCast<hb::net::PacketNotifyFishCanceled>(data, msg_size);
	if (!pkt) return;
	switch (pkt->reason) {
	case 0:
		event_list_manager::get().add_event(hb::client::tr("notice.fishing.interrupted"), 10);
		m_game->get_dialog_box_manager().disable_dialog_box(DialogBoxId::Fishing);
		break;
	case 1:
		event_list_manager::get().add_event(hb::client::tr("notice.fishing.caught_by_other_player"), 10);
		m_game->get_dialog_box_manager().disable_dialog_box(DialogBoxId::Fishing);
		break;
	case 2:
		event_list_manager::get().add_event(hb::client::tr("notice.fishing.fish_escaped"), 10);
		m_game->get_dialog_box_manager().disable_dialog_box(DialogBoxId::Fishing);
		break;
	}
}

void fishing_manager::handle_fish_success(char* data, uint32_t msg_size)
{
	if (!m_game) return;
	event_list_manager::get().add_event(hb::client::tr("notice.fishing.succeeded"), 10);
	audio_manager::get().play_game_sound(sound_type::effect, 23, 5);
	audio_manager::get().play_game_sound(sound_type::effect, 17, 5);
	switch (m_game->m_player->m_player_type) {
	case 1:
	case 2:
	case 3:
		audio_manager::get().play_game_sound(sound_type::character, 21, 0);
		break;
	case 4:
	case 5:
	case 6:
		audio_manager::get().play_game_sound(sound_type::character, 22, 0);
		break;
	}
}

void fishing_manager::handle_fish_fail(char* data, uint32_t msg_size)
{
	if (!m_game) return;
	event_list_manager::get().add_event(hb::client::tr("notice.fishing.failed"), 10);
	audio_manager::get().play_game_sound(sound_type::effect, 24, 5);
}
