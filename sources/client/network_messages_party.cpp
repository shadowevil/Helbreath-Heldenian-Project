#include "game.h"
#include "dialog_box_party.h"
#include "network_message_manager.h"
#include "packet/shared_packets.h"
#include "packet_send_helpers.h"

#include "lan_eng.h"
#include "dialog_box_ids.h"
#include <cstddef>
#include <cstring>
#include <cstdio>
#include <algorithm>
#include <format>
#include <string>
#include "screen_on_game.h"

using namespace hb::shared::net;
namespace NetworkMessageHandlers {

void HandleParty(CGame* game, char* data, uint32_t msg_size)
{
	int v1, v2;
	char txt[120];

	// Every party message opens with the header, type and v2 (10 bytes): the dispatch reads only that prefix, and each
	// case checks its own layout. PartyBasic itself (14 bytes) is longer than an empty type 5 list (12 bytes) (HH-0211).
	if (msg_size < offsetof(hb::net::PacketNotifyPartyBasic, v3)) return;
	int16_t type = 0, sub_type = 0;
	std::memcpy(&type, data + offsetof(hb::net::PacketNotifyPartyBasic, type), sizeof(type));
	std::memcpy(&sub_type, data + offsetof(hb::net::PacketNotifyPartyBasic, v2), sizeof(sub_type));
	v1 = type;
	v2 = sub_type;

	switch (v1) {
	case 1: //
		switch (v2) {
		case 0:
			game->get_dialog_box_manager().enable_dialog_box(DialogBoxId::Party, 0, 0, 0);
			game->get_dialog_box_manager().get_dialog_as<DialogBox_Party>(DialogBoxId::Party)->m_mode = DialogBox_Party::mode::already_in_party;
			break;

		case 1:
			game->on_game()->m_party_status = 1;
			game->on_game()->m_total_party_member = 0;
			game->get_dialog_box_manager().enable_dialog_box(DialogBoxId::Party, 0, 0, 0);
			game->get_dialog_box_manager().get_dialog_as<DialogBox_Party>(DialogBoxId::Party)->m_mode = DialogBox_Party::mode::failed;
			{
				auto pkt = hb::net::make_common_command_str(CommonType::RequestJoinParty, game->m_player->m_player_x, game->m_player->m_player_y);
				pkt.v1 = 2;
				std::snprintf(pkt.text, sizeof(pkt.text), "%s", game->m_mc_name.c_str());
				game->send_game_packet(pkt);
			}
			break;
		}
		break;

	case 2: //
		game->on_game()->m_party_status = 0;
		game->on_game()->m_total_party_member = 0;
		game->get_dialog_box_manager().enable_dialog_box(DialogBoxId::Party, 0, 0, 0);
		game->get_dialog_box_manager().get_dialog_as<DialogBox_Party>(DialogBoxId::Party)->m_mode = DialogBox_Party::mode::disbanded;
		break;

	case 4:
	{
		const auto* pkt = hb::net::PacketCast<hb::net::PacketNotifyPartyName>(data, msg_size);
		if (!pkt) return;
		std::memset(txt, 0, sizeof(txt));
		memcpy(txt, pkt->name, sizeof(pkt->name));

		switch (v2) {
		case 0: //
			game->get_dialog_box_manager().enable_dialog_box(DialogBoxId::Party, 0, 0, 0);
			game->get_dialog_box_manager().get_dialog_as<DialogBox_Party>(DialogBoxId::Party)->m_mode = DialogBox_Party::mode::already_in_party;
			break;

		case 1: //
			if (strcmp(txt, game->m_player->m_player_name.c_str()) == 0) {
				game->on_game()->m_party_status = 2;
				game->get_dialog_box_manager().enable_dialog_box(DialogBoxId::Party, 0, 0, 0);
				game->get_dialog_box_manager().get_dialog_as<DialogBox_Party>(DialogBoxId::Party)->m_mode = DialogBox_Party::mode::failed;
			}
			else {
				std::string partyMsgBuf;
				partyMsgBuf = std::format(NOTIFY_MSG_HANDLER1, txt);
				game->add_event_list(partyMsgBuf.c_str(), 10);
			}

			game->on_game()->m_total_party_member++;
			game->get_dialog_box_manager().get_dialog_as<DialogBox_Party>(DialogBoxId::Party)->add_member_name(txt);
			break;

		case 2: //
			break;
		}
	}
	break;

	case 5: //
		{
			// count 11-byte names follow at offset 12, as 3.82 sends them; an empty list is 12 bytes and resets the list.
			// A list too short for its names is ignored (HH-0211).
			constexpr std::size_t names_offset = offsetof(hb::net::PacketNotifyPartyList, names);
			if (msg_size < names_offset) return;
			int16_t listed = 0;
			std::memcpy(&listed, data + offsetof(hb::net::PacketNotifyPartyList, count), sizeof(listed));
			const int count = std::clamp(static_cast<int>(listed), 0, hb::shared::limits::MaxPartyMembers);
			if (msg_size < names_offset + static_cast<std::size_t>(count) * hb::shared::limits::CharNameLen) return;
			game->on_game()->m_total_party_member = count;
			game->get_dialog_box_manager().get_dialog_as<DialogBox_Party>(DialogBoxId::Party)->set_name_list(
				count, data + names_offset, hb::shared::limits::CharNameLen);
		}
		break;

	case 6:
	{
		const auto* pkt = hb::net::PacketCast<hb::net::PacketNotifyPartyName>(data, msg_size);
		if (!pkt) return;
		std::memset(txt, 0, sizeof(txt));
		memcpy(txt, pkt->name, sizeof(pkt->name));

		switch (v2) {
		case 0: //
			game->get_dialog_box_manager().enable_dialog_box(DialogBoxId::Party, 0, 0, 0);
			game->get_dialog_box_manager().get_dialog_as<DialogBox_Party>(DialogBoxId::Party)->m_mode = DialogBox_Party::mode::party_full;
			break;

		case 1: //
			if (strcmp(txt, game->m_player->m_player_name.c_str()) == 0) {
				game->on_game()->m_party_status = 0;
				game->get_dialog_box_manager().enable_dialog_box(DialogBoxId::Party, 0, 0, 0);
				game->get_dialog_box_manager().get_dialog_as<DialogBox_Party>(DialogBoxId::Party)->m_mode = DialogBox_Party::mode::withdrawn;
			}
			else {
				std::string partyMsgBuf;
				partyMsgBuf = std::format(NOTIFY_MSG_HANDLER2, txt);
				game->add_event_list(partyMsgBuf.c_str(), 10);
			}
			if (game->get_dialog_box_manager().get_dialog_as<DialogBox_Party>(DialogBoxId::Party)->remove_member_name(txt))
					game->on_game()->m_total_party_member--;
			break;
		}
	}
	break;

	case 7: //
		game->get_dialog_box_manager().enable_dialog_box(DialogBoxId::Party, 0, 0, 0);
		game->get_dialog_box_manager().get_dialog_as<DialogBox_Party>(DialogBoxId::Party)->m_mode = DialogBox_Party::mode::already_in_party;
		break;

	case 8: //
		game->on_game()->m_party_status = 0;
		game->on_game()->m_total_party_member = 0;
		break;
	}
}

void HandleQueryJoinParty(CGame* game, char* data, uint32_t msg_size)
{
	const auto* pkt = hb::net::PacketCast<hb::net::PacketNotifyQueryJoinParty>(data, msg_size);
	if (!pkt) return;
	game->get_dialog_box_manager().enable_dialog_box(DialogBoxId::Party, 0, 0, 0);
	auto* party_dlg = game->get_dialog_box_manager().get_dialog_as<DialogBox_Party>(DialogBoxId::Party);
	if (!party_dlg) return;
	party_dlg->m_mode = DialogBox_Party::mode::invited;
	std::memset(party_dlg->m_leader_name, 0, sizeof(party_dlg->m_leader_name));
	// The name runs to its NUL or the message's end, whichever comes first (HH-0211).
	const std::size_t name_length = strnlen(pkt->name, msg_size - offsetof(hb::net::PacketNotifyQueryJoinParty, name));
	std::snprintf(party_dlg->m_leader_name, sizeof(party_dlg->m_leader_name), "%.*s", static_cast<int>(name_length), pkt->name);
}

void HandleResponseCreateNewParty(CGame* game, char* data, uint32_t msg_size)
{
	const auto* pkt = hb::net::PacketCast<hb::net::PacketNotifyResponseCreateNewParty>(data, msg_size);
	if (!pkt) return;
	if ((bool)pkt->result == true)
	{
		game->get_dialog_box_manager().get_dialog_as<DialogBox_Party>(DialogBoxId::Party)->m_mode = DialogBox_Party::mode::pointing;
	}
	else
	{
		game->get_dialog_box_manager().get_dialog_as<DialogBox_Party>(DialogBoxId::Party)->m_mode = DialogBox_Party::mode::join_requested;
	}
}

} // namespace NetworkMessageHandlers
