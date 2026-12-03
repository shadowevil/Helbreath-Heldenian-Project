// crafting_manager.cpp: Handles client-side crafting/portion network messages.
// Extracted from network_messages_crafting.cpp (Phase B2).

#include "crafting_manager.h"
#include "dialog_box_manufacture.h"
#include "game.h"
#include "event_list_manager.h"
#include "packet/shared_packets.h"
#include "lan_eng.h"
#include "localization.h"
#include "dialog_box_ids.h"
#include "audio_manager.h"
#include <cstdio>
#include <cstring>

void crafting_manager::handle_crafting_success(char* data, uint32_t msg_size)
{
	if (!m_game) return;
	m_game->m_player->m_contribution -= m_game->m_contribution_price;
	m_game->m_contribution_price = 0;
	m_game->get_dialog_box_manager().disable_dialog_box(DialogBoxId::Noticement);
	event_list_manager::get().add_event(hb::client::tr("notice.crafting.manufacture.succeeded"), 10);		// "Item manufacture success!"
	audio_manager::get().play_game_sound(sound_type::effect, 23, 5);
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

void crafting_manager::handle_crafting_fail(char* data, uint32_t msg_size)
{
	if (!m_game) return;
	int v1;
	m_game->m_contribution_price = 0;
	{
		const auto* pkt = hb::net::PacketCast<hb::net::PacketNotifyCraftingFail>(data, msg_size);
		if (!pkt) return;
		v1 = pkt->reason; // Error reason
	}
	switch (v1) {
	case 1:
		event_list_manager::get().add_event(hb::client::tr("notice.crafting.insufficient_materials"), 10);		// "There is not enough material"
		audio_manager::get().play_game_sound(sound_type::effect, 24, 5);
		break;
	case 2:
		event_list_manager::get().add_event(hb::client::tr("notice.crafting.insufficient_contribution"), 10);	// "There is not enough Contribution Point"
		audio_manager::get().play_game_sound(sound_type::effect, 24, 5);
		break;
	default:
	case 3:
		event_list_manager::get().add_event(hb::client::tr("notice.crafting.failed"), 10);		// "Crafting failed"
		audio_manager::get().play_game_sound(sound_type::effect, 24, 5);
		break;
	}
}

void crafting_manager::handle_build_item_success(char* data, uint32_t msg_size)
{
	if (!m_game) return;
	short v1, v2;
	m_game->get_dialog_box_manager().disable_dialog_box(DialogBoxId::Manufacture);
	{
		const auto* pkt = hb::net::PacketCast<hb::net::PacketNotifyBuildItemResult>(data, msg_size);
		if (!pkt) return;
		v1 = pkt->item_id;
		v2 = pkt->item_count;
	}
	// The packet's item_id field carries the product's result value (purity, or completion - 100). 3.82 decoded it
	// with a signed test, so a negative value sent as is stays negative and 10000 + n reads as -n (HH-0184); it is
	// not an object id
	const int result_value = v1 < 10000 ? v1 : -(v1 - 10000);
	m_game->get_dialog_box_manager().enable_dialog_box(DialogBoxId::Manufacture, 6, 1, result_value);
	// the packet's item_count field carries the built item's type (HH-0073)
	m_game->get_dialog_box_manager().get_dialog_as<DialogBox_Manufacture>(DialogBoxId::Manufacture)->m_done_item_type = v2;
	event_list_manager::get().add_event(hb::client::tr("notice.crafting.manufacture.succeeded"), 10);
	audio_manager::get().play_game_sound(sound_type::effect, 23, 5);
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

void crafting_manager::handle_build_item_fail(char* data, uint32_t msg_size)
{
	if (!m_game) return;
	m_game->get_dialog_box_manager().disable_dialog_box(DialogBoxId::Manufacture);
	m_game->get_dialog_box_manager().enable_dialog_box(DialogBoxId::Manufacture, 6, 0, 0);
	event_list_manager::get().add_event(hb::client::tr("notice.crafting.manufacture.failed"), 10);
	audio_manager::get().play_game_sound(sound_type::effect, 24, 5);
}

void crafting_manager::handle_portion_success(char* data, uint32_t msg_size)
{
	if (!m_game) return;
	event_list_manager::get().add_event(hb::client::tr("notice.crafting.alchemy.succeeded"), 10);
}

void crafting_manager::handle_portion_fail(char* data, uint32_t msg_size)
{
	if (!m_game) return;
	event_list_manager::get().add_event(hb::client::tr("notice.crafting.alchemy.failed"), 10);
}

void crafting_manager::handle_low_portion_skill(char* data, uint32_t msg_size)
{
	if (!m_game) return;
	event_list_manager::get().add_event(hb::client::tr("notice.crafting.alchemy.insufficient_skill"), 10);
}

void crafting_manager::handle_no_matching_portion(char* data, uint32_t msg_size)
{
	if (!m_game) return;
	event_list_manager::get().add_event(hb::client::tr("notice.crafting.alchemy.invalid_ingredients"), 10);
}
