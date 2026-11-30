#include "game.h"
#include "fixed_text.h"
#include "event_list_manager.h"
#include "dialog_box_party.h"
#include "network_message_manager.h"
#include "packet/shared_packets.h"

#include "lan_eng.h"
#include "dialog_box_ids.h"
#include <string_view>
#include <cstddef>
#include <cstdio>
#include <algorithm>
#include <format>
#include <string>
#include "screen_on_game.h"

using namespace hb::shared::net;
namespace NetworkMessageHandlers {

/// <summary>Handles the party results that carry no member: the create result, a disband, a refusal because someone is already in a party, and a cleared party.</summary>
/// <tags>party, notify, protocol 5</tags>
void HandleParty(CGame* game, char* data, uint32_t msg_size)
{
	const auto* pkt = hb::net::PacketCast<hb::net::PacketNotifyPartyResult>(data, msg_size);
	if (!pkt) return;

	switch (pkt->event) {
	case party_event::create_result:
		switch (pkt->result) {
		case 0:
			game->get_dialog_box_manager().enable_dialog_box(DialogBoxId::Party, 0, 0, 0);
			game->get_dialog_box_manager().get_dialog_as<DialogBox_Party>(DialogBoxId::Party)->m_mode = DialogBox_Party::mode::already_in_party;
			break;

		case 1:
		{
			game->on_game()->m_party_status = 1;
			game->on_game()->m_total_party_member = 0;
			game->get_dialog_box_manager().get_dialog_as<DialogBox_Party>(DialogBoxId::Party)->clear_name_list();
			game->get_dialog_box_manager().enable_dialog_box(DialogBoxId::Party, 0, 0, 0);
			game->get_dialog_box_manager().get_dialog_as<DialogBox_Party>(DialogBoxId::Party)->m_mode = DialogBox_Party::mode::failed;
			hb::net::PacketRequestHeaderOnly req{};
			req.header.msg_id = MsgId::CommandCommon;
			req.header.msg_type = CommonType::RequestPartyMembers;
			game->send_game_packet(req);
			break;
		}
		}
		break;

	case party_event::disbanded:
		game->on_game()->m_party_status = 0;
		game->on_game()->m_total_party_member = 0;
		game->get_dialog_box_manager().get_dialog_as<DialogBox_Party>(DialogBoxId::Party)->clear_name_list();
		game->get_dialog_box_manager().enable_dialog_box(DialogBoxId::Party, 0, 0, 0);
		game->get_dialog_box_manager().get_dialog_as<DialogBox_Party>(DialogBoxId::Party)->m_mode = DialogBox_Party::mode::disbanded;
		break;

	case party_event::already_in_party:
		game->get_dialog_box_manager().enable_dialog_box(DialogBoxId::Party, 0, 0, 0);
		game->get_dialog_box_manager().get_dialog_as<DialogBox_Party>(DialogBoxId::Party)->m_mode = DialogBox_Party::mode::already_in_party;
		break;

	case party_event::cleared:
		game->on_game()->m_party_status = 0;
		game->on_game()->m_total_party_member = 0;
		game->get_dialog_box_manager().get_dialog_as<DialogBox_Party>(DialogBoxId::Party)->clear_name_list();
		break;
	}
}

/// <summary>Handles a member joining or leaving the party, with the member's name.</summary>
/// <tags>party, member, notify, protocol 5</tags>
void HandlePartyMember(CGame* game, char* data, uint32_t msg_size)
{
	const auto* pkt = hb::net::PacketCast<hb::net::PacketNotifyPartyMember>(data, msg_size);
	if (!pkt) return;
	const std::string_view txt = hb::client::read_fixed_text(pkt->name);

	switch (pkt->event) {
	case party_event::member_joined:
		switch (pkt->result) {
		case 0:
			game->get_dialog_box_manager().enable_dialog_box(DialogBoxId::Party, 0, 0, 0);
			game->get_dialog_box_manager().get_dialog_as<DialogBox_Party>(DialogBoxId::Party)->m_mode = DialogBox_Party::mode::already_in_party;
			break;

		case 1:
			if (txt == game->m_player->m_player_name) {
				game->on_game()->m_party_status = 2;
				game->get_dialog_box_manager().enable_dialog_box(DialogBoxId::Party, 0, 0, 0);
				game->get_dialog_box_manager().get_dialog_as<DialogBox_Party>(DialogBoxId::Party)->m_mode = DialogBox_Party::mode::failed;
			}
			else {
				std::string partyMsgBuf;
				partyMsgBuf = std::format(NOTIFY_MSG_HANDLER1, txt);
				event_list_manager::get().add_event(partyMsgBuf.c_str(), 10);
			}

			game->on_game()->m_total_party_member++;
			game->get_dialog_box_manager().get_dialog_as<DialogBox_Party>(DialogBoxId::Party)->add_member_name(txt);
			break;
		}
		break;

	case party_event::member_left:
		switch (pkt->result) {
		case 0:
			game->get_dialog_box_manager().enable_dialog_box(DialogBoxId::Party, 0, 0, 0);
			game->get_dialog_box_manager().get_dialog_as<DialogBox_Party>(DialogBoxId::Party)->m_mode = DialogBox_Party::mode::party_full;
			break;

		case 1:
			if (txt == game->m_player->m_player_name) {
				// 2.20 removes only his own name here, and the rest show again in his next party
				game->on_game()->m_party_status = 0;
				game->on_game()->m_total_party_member = 0;
				game->get_dialog_box_manager().get_dialog_as<DialogBox_Party>(DialogBoxId::Party)->clear_name_list();
				game->get_dialog_box_manager().enable_dialog_box(DialogBoxId::Party, 0, 0, 0);
				game->get_dialog_box_manager().get_dialog_as<DialogBox_Party>(DialogBoxId::Party)->m_mode = DialogBox_Party::mode::withdrawn;
			}
			else {
				std::string partyMsgBuf;
				partyMsgBuf = std::format(NOTIFY_MSG_HANDLER2, txt);
				event_list_manager::get().add_event(partyMsgBuf.c_str(), 10);
			}
			if (game->get_dialog_box_manager().get_dialog_as<DialogBox_Party>(DialogBoxId::Party)->remove_member_name(txt))
				game->on_game()->m_total_party_member--;
			break;
		}
		break;
	}
}

/// <summary>Handles the member list: count names of CharNameLen bytes follow the header, and an empty list resets it.</summary>
/// <tags>party, member list, notify, protocol 5</tags>
/// <remarks>A list too short for its names is ignored (HH-0211).</remarks>
void HandlePartyMembers(CGame* game, char* data, uint32_t msg_size)
{
	const auto* pkt = hb::net::PacketCast<hb::net::PacketNotifyPartyMembers>(data, msg_size);
	if (!pkt) return;
	const int count = std::clamp(static_cast<int>(pkt->count), 0, hb::shared::limits::MaxPartyMembers);
	if (msg_size < sizeof(hb::net::PacketNotifyPartyMembers) + static_cast<std::size_t>(count) * hb::shared::limits::CharNameLen) return;
	game->on_game()->m_total_party_member = count;
	game->get_dialog_box_manager().get_dialog_as<DialogBox_Party>(DialogBoxId::Party)->set_name_list(
		count, data + sizeof(hb::net::PacketNotifyPartyMembers), hb::shared::limits::CharNameLen);
}

void HandleQueryJoinParty(CGame* game, char* data, uint32_t msg_size)
{
	const auto* pkt = hb::net::PacketCast<hb::net::PacketNotifyQueryJoinParty>(data, msg_size);
	if (!pkt) return;
	game->get_dialog_box_manager().enable_dialog_box(DialogBoxId::Party, 0, 0, 0);
	auto* party_dlg = game->get_dialog_box_manager().get_dialog_as<DialogBox_Party>(DialogBoxId::Party);
	if (!party_dlg) return;
	party_dlg->m_mode = DialogBox_Party::mode::invited;
	// The name runs to its NUL or the message's end, whichever comes first (HH-0211).
	party_dlg->m_leader_name = hb::client::read_fixed_text({ pkt->name, msg_size - offsetof(hb::net::PacketNotifyQueryJoinParty, name) }).substr(0, 31);
}

} // namespace NetworkMessageHandlers
