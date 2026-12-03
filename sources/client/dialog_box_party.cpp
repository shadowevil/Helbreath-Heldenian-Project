#include "dialog_box_party.h"
#include "fixed_text.h"
#include "game.h"
#include "panel_kit.h"
#include "packet_send_helpers.h"

#include "lan_eng.h"
#include "localization.h"
#include <cstddef>
#include <string_view>
#include <format>
#include <string>
#include "input.h"
#include "screen_on_game.h"
#include "audio_manager.h"

using namespace hb::shared::net;
using namespace hb::client::sprite_id;
DialogBox_Party::DialogBox_Party(CGame* game)
	: IDialogBox(DialogBoxId::Party, game)
{
	set_default_rect(0 , 0 , 258, 339);
	m_can_close_on_right_click = false;
}

void DialogBox_Party::on_draw()
{
	short sX = m_x;
	short sY = m_y;
	short size_x = m_size_x;

	draw_tall_frame(tall_frame::stone, sX, sY, 3);   // "Party Menu"

	switch (m_mode)
	{
	case mode::main_menu: draw_main_menu(sX, sY, size_x); break;
	case mode::invited: draw_invited(sX, sY, size_x); break;
	case mode::pointing: draw_pointing(sX, sY, size_x); break;
	case mode::join_requested: draw_join_requested(sX, sY, size_x); break;
	case mode::member_list: draw_member_list(sX, sY, size_x); break;
	case mode::leaving: draw_leaving(sX, sY, size_x); break;
	case mode::withdrawn: draw_withdrawn(sX, sY, size_x); break;
	case mode::party_full: draw_party_full(sX, sY, size_x); break;
	case mode::failed: draw_failed(sX, sY, size_x); break;
	case mode::already_in_party: draw_already_in_party(sX, sY, size_x); break;
	case mode::disbanded: draw_disbanded(sX, sY, size_x); break;
	case mode::confirm_leave: draw_confirm_leave(sX, sY, size_x); break;
	}
}

void DialogBox_Party::draw_main_menu(short sX, short sY, short size_x)
{
	draw_menu_link(m_game->on_game()->m_party_status == 0, link_create, sX, sY + 85, size_x, hb::client::tr("ui.party.menu.join"));
	draw_menu_link(m_game->on_game()->m_party_status != 0, link_leave, sX, sY + 105, size_x, hb::client::tr("ui.party.menu.withdraw"));
	draw_menu_link(m_game->on_game()->m_party_status != 0, link_members, sX, sY + 125, size_x, hb::client::tr("ui.party.menu.members"));

	switch (m_game->on_game()->m_party_status)
	{
	case 0:
		put_aligned_string(sX, sX + size_x, sY + 155, hb::client::tr("ui.party.not_in_party.line_1"));
		put_aligned_string(sX, sX + size_x, sY + 170, hb::client::tr("ui.party.not_in_party.line_2"));
		put_aligned_string(sX, sX + size_x, sY + 185, hb::client::tr("ui.party.not_in_party.line_3"));
		break;
	case 1:
	case 2:
		put_aligned_string(sX, sX + size_x, sY + 155, hb::client::tr("ui.party.in_party.line_1"));
		put_aligned_string(sX, sX + size_x, sY + 170, hb::client::tr("ui.party.in_party.line_2"));
		put_aligned_string(sX, sX + size_x, sY + 185, hb::client::tr("ui.party.in_party.line_3"));
		break;
	}

	draw_right_button(sX, sY, 1, 0);
}

void DialogBox_Party::draw_invited(short sX, short sY, short size_x)
{
	put_aligned_string(sX, sX + size_x, sY + 95,
		hb::client::tr("ui.party.invitation.incoming", {{"player_name", m_leader_name}}));
	put_aligned_string(sX, sX + size_x, sY + 110, hb::client::tr("ui.party.invite_benefits.line_1"));
	put_aligned_string(sX, sX + size_x, sY + 125, hb::client::tr("ui.party.invite_benefits.line_2"));
	put_aligned_string(sX, sX + size_x, sY + 140, hb::client::tr("ui.party.invite_benefits.line_3"));
	put_aligned_string(sX, sX + size_x, sY + 155, hb::client::tr("ui.party.invite_benefits.line_4"));
	put_aligned_string(sX, sX + size_x, sY + 175, hb::client::tr("ui.party.invite.confirm"));

	draw_left_button(sX, sY, 19, 18);
	draw_right_button(sX, sY, 3, 2);
}

void DialogBox_Party::draw_pointing(short sX, short sY, short size_x)
{
	put_aligned_string(sX, sX + size_x, sY + 95, hb::client::tr("ui.party.select_inviter_instructions.line_1"));
	put_aligned_string(sX, sX + size_x, sY + 110, hb::client::tr("ui.party.select_inviter_instructions.line_2"));
	put_aligned_string(sX, sX + size_x, sY + 125, hb::client::tr("ui.party.select_inviter_instructions.line_3"));
	put_aligned_string(sX, sX + size_x, sY + 140, hb::client::tr("ui.party.select_inviter_instructions.line_4"));

	draw_right_button(sX, sY, 17, 16);
}

void DialogBox_Party::draw_join_requested(short sX, short sY, short size_x)
{
	std::string partyBuf;
	partyBuf = hb::client::tr("ui.party.invitation.outgoing", {{"player_name", std::format("{}", m_leader_name)}});
	put_aligned_string(sX, sX + size_x, sY + 95, partyBuf.c_str());
	put_aligned_string(sX, sX + size_x, sY + 110, hb::client::tr("ui.party.waiting_for_response.line_1"));
	put_aligned_string(sX, sX + size_x, sY + 125, hb::client::tr("ui.party.waiting_for_response.line_2"));
	put_aligned_string(sX, sX + size_x, sY + 140, hb::client::tr("ui.party.waiting_for_response.line_3"));
	put_aligned_string(sX, sX + size_x, sY + 155, hb::client::tr("ui.party.waiting_for_response.line_4"));

	draw_right_button(sX, sY, 17, 16);
}

void DialogBox_Party::draw_member_list(short sX, short sY, short size_x)
{
	put_aligned_string(sX, sX + size_x, sY + 95, hb::client::tr("ui.party.member_list.line_1"));
	put_aligned_string(sX, sX + size_x, sY + 110, hb::client::tr("ui.party.member_list.line_2"));

	int nth = 0;
	for (int i = 0; i < hb::shared::limits::MaxPartyMembers; i++)
	{
		if (m_name_list[i].name.size() != 0)
		{
			put_aligned_string(sX + 17, sX + 270, sY + 140 + 15 * nth, m_name_list[i].name.c_str(), hb::client::dialog_text::role::label);
			nth++;
		}
	}

	draw_right_button(sX, sY, 1, 0);
}

void DialogBox_Party::draw_leaving(short sX, short sY, short size_x)
{
	put_aligned_string(sX, sX + size_x, sY + 95, hb::client::tr("ui.party.withdrawing.line_1"));
	put_aligned_string(sX, sX + size_x, sY + 110, hb::client::tr("ui.party.withdrawing.line_2"));
}

void DialogBox_Party::draw_withdrawn(short sX, short sY, short size_x)
{
	put_aligned_string(sX, sX + size_x, sY + 95, hb::client::tr("ui.party.withdrawn"));
	draw_right_button(sX, sY, 1, 0);
}

void DialogBox_Party::draw_party_full(short sX, short sY, short size_x)
{
	put_aligned_string(sX, sX + size_x, sY + 95, hb::client::tr("ui.party.withdraw_failed.summary"));
	put_aligned_string(sX, sX + size_x, sY + 110, hb::client::tr("ui.party.withdraw_failed.instructions.line_1"));
	put_aligned_string(sX, sX + size_x, sY + 125, hb::client::tr("ui.party.withdraw_failed.instructions.line_2"));
	put_aligned_string(sX, sX + size_x, sY + 140, hb::client::tr("ui.party.withdraw_failed.instructions.line_3"));
	draw_right_button(sX, sY, 1, 0);
}

void DialogBox_Party::draw_failed(short sX, short sY, short size_x)
{
	put_aligned_string(sX, sX + size_x, sY + 95, hb::client::tr("ui.party.joined.summary"));
	put_aligned_string(sX, sX + size_x, sY + 110, hb::client::tr("ui.party.joined.benefits.line_1"));
	put_aligned_string(sX, sX + size_x, sY + 125, hb::client::tr("ui.party.joined.benefits.line_2"));
	put_aligned_string(sX, sX + size_x, sY + 140, hb::client::tr("ui.party.joined.benefits.line_3"));
	put_aligned_string(sX, sX + size_x, sY + 155, hb::client::tr("ui.party.joined.benefits.line_4"));
	put_aligned_string(sX, sX + size_x, sY + 170, hb::client::tr("ui.party.joined.benefits.line_5"));

	draw_right_button(sX, sY, 1, 0);
}

void DialogBox_Party::draw_already_in_party(short sX, short sY, short size_x)
{
	put_aligned_string(sX, sX + size_x, sY + 95, hb::client::tr("ui.party.join_failed.line_1"));
	put_aligned_string(sX, sX + size_x, sY + 110, hb::client::tr("ui.party.join_failed.line_2"));
	put_aligned_string(sX, sX + size_x, sY + 125, hb::client::tr("ui.party.join_failed.line_3"));
	put_aligned_string(sX, sX + size_x, sY + 140, hb::client::tr("ui.party.join_failed.line_4"));
	put_aligned_string(sX, sX + size_x, sY + 155, hb::client::tr("ui.party.join_failed.line_5"));
	put_aligned_string(sX, sX + size_x, sY + 170, hb::client::tr("ui.party.join_failed.line_6"));

	draw_right_button(sX, sY, 1, 0);
}

void DialogBox_Party::draw_disbanded(short sX, short sY, short size_x)
{
	put_aligned_string(sX, sX + size_x, sY + 95, hb::client::tr("ui.party.dissolved.summary"));
	put_aligned_string(sX, sX + size_x, sY + 110, hb::client::tr("ui.party.dissolved.instructions.line_1"));
	put_aligned_string(sX, sX + size_x, sY + 125, hb::client::tr("ui.party.dissolved.instructions.line_2"));
	draw_right_button(sX, sY, 1, 0);
}

void DialogBox_Party::draw_confirm_leave(short sX, short sY, short size_x)
{
	put_wrapped_string(sX, sX + size_x, sY + 95, hb::client::tr("ui.party.withdraw.confirm"));
	draw_left_button(sX, sY, 19, 18);
	draw_right_button(sX, sY, 3, 2);
}

void DialogBox_Party::draw_menu_link(bool enabled, const ui_rect& area, short sX, int y, short size_x, std::string_view text)
{
	if (enabled)
	{
		if (mouse_in(area))
			put_aligned_string(sX, sX + size_x, y, text, hb::client::dialog_text::role::button_hover);
		else
			put_aligned_string(sX, sX + size_x, y, text, hb::client::dialog_text::role::button);
	}
	else
	{
		put_aligned_string(sX, sX + size_x, y, text, hb::client::dialog_text::role::disabled);
	}
}

void DialogBox_Party::draw_left_button(short sX, short sY, int hover_frame, int frame)
{
	if (mouse_in(btn_left))
		hb::client::draw_text_button(m_game, sX + ui_layout::left_btn_x, sY + ui_layout::btn_y, hover_frame);
	else
		hb::client::draw_text_button(m_game, sX + ui_layout::left_btn_x, sY + ui_layout::btn_y, frame);
}

void DialogBox_Party::draw_right_button(short sX, short sY, int hover_frame, int frame)
{
	if (mouse_in(btn_right))
		hb::client::draw_text_button(m_game, sX + ui_layout::right_btn_x, sY + ui_layout::btn_y, hover_frame);
	else
		hb::client::draw_text_button(m_game, sX + ui_layout::right_btn_x, sY + ui_layout::btn_y, frame);
}

bool DialogBox_Party::on_click()
{
	switch (m_mode)
	{
	case mode::main_menu: return click_main_menu();
	case mode::invited: return click_invited();
	case mode::pointing: return click_back_to_menu();
	case mode::join_requested: return click_join_requested();
	case mode::member_list:
	case mode::withdrawn:
	case mode::party_full:
	case mode::failed:
	case mode::already_in_party:
	case mode::disbanded:
		return click_back_to_menu();
	case mode::confirm_leave: return click_confirm_leave();
	default:
		break;
	}

	return false;
}

bool DialogBox_Party::click_main_menu()
{
	if (m_game->on_game()->m_party_status == 0)
	{
		if (mouse_in(link_create))
		{
			m_mode = mode::pointing;
			m_game->on_game()->m_is_get_pointing_mode = true;
			m_game->on_game()->m_point_command_type = 200;
			audio_manager::get().play_game_sound(sound_type::effect, 14, 5);
			return true;
		}
	}

	if (m_game->on_game()->m_party_status != 0)
	{
		if (mouse_in(link_leave))
		{
			m_mode = mode::confirm_leave;
			audio_manager::get().play_game_sound(sound_type::effect, 14, 5);
			return true;
		}
	}

	if (m_game->on_game()->m_party_status != 0)
	{
		if (mouse_in(link_members))
		{
			send_game_packet(hb::net::make_common_request<hb::net::PacketRequestHeaderOnly>(CommonType::RequestPartyMembers));
			m_mode = mode::member_list;
			audio_manager::get().play_game_sound(sound_type::effect, 14, 5);
			return true;
		}
	}

	if (mouse_in(btn_right))
	{
		m_game->get_dialog_box_manager().disable_dialog_box(DialogBoxId::Party);
		return true;
	}

	return false;
}

bool DialogBox_Party::click_invited()
{
	if (mouse_in(btn_left))
	{
		answer_invitation(1);
		return true;
	}

	if (mouse_in(btn_right))
	{
		answer_invitation(0);
		return true;
	}

	return false;
}

bool DialogBox_Party::click_back_to_menu()
{
	if (mouse_in(btn_right))
	{
		m_mode = mode::main_menu;
		audio_manager::get().play_game_sound(sound_type::effect, 14, 5);
		return true;
	}

	return false;
}

bool DialogBox_Party::click_join_requested()
{
	if (mouse_in(btn_right))
	{
		m_mode = mode::main_menu;
		send_game_packet(hb::net::make_common_request<hb::net::PacketRequestHeaderOnly>(CommonType::RequestPartyLeave));
		m_game->get_dialog_box_manager().disable_dialog_box(DialogBoxId::Party);
		audio_manager::get().play_game_sound(sound_type::effect, 14, 5);
		return true;
	}

	return false;
}

bool DialogBox_Party::click_confirm_leave()
{
	if (mouse_in(btn_left))
	{
		send_game_packet(hb::net::make_common_request<hb::net::PacketRequestHeaderOnly>(CommonType::RequestPartyLeave));
		m_mode = mode::leaving;
		audio_manager::get().play_game_sound(sound_type::effect, 14, 5);
		return true;
	}

	if (mouse_in(btn_right))
	{
		m_mode = mode::main_menu;
		audio_manager::get().play_game_sound(sound_type::effect, 14, 5);
		return true;
	}

	return false;
}

void DialogBox_Party::answer_invitation(uint8_t accept)
{
	{
		auto pkt = hb::net::make_common_request<hb::net::PacketRequestAnswer>(CommonType::RequestAcceptJoinParty);
		pkt.accept = accept;
		send_game_packet(pkt);
	}
	m_game->get_dialog_box_manager().disable_dialog_box(DialogBoxId::Party);
	audio_manager::get().play_game_sound(sound_type::effect, 14, 5);
}

bool DialogBox_Party::on_enable(int type, int64_t v1, int v2, std::string_view string)
{
	if (is_enabled()) return true;
	m_mode = static_cast<mode>(type);
	auto* charDlg = get_dialog_box(DialogBoxId::CharacterInfo);
	if (charDlg) { m_x = charDlg->m_x + 20; m_y = charDlg->m_y + 20; }
	return true;
}

void DialogBox_Party::reset_members()
{
	for (int i = 0; i < hb::shared::limits::MaxPartyMembers; i++)
		m_members[i].status = 0;
}

bool DialogBox_Party::add_member_name(std::string_view name)
{
	for (int i = 0; i < hb::shared::limits::MaxPartyMembers; i++)
	{
		if (m_name_list[i].name.empty())
		{
			m_name_list[i].name = name.substr(0, hb::shared::limits::CharNameLen);
			return true;
		}
	}
	return false;
}

void DialogBox_Party::set_name_list(int count, const char* data, int name_len)
{
	clear_name_list();
	for (int i = 0; i < count && i < hb::shared::limits::MaxPartyMembers; i++)
	{
		m_name_list[i].name = hb::client::read_fixed_text({ data, static_cast<std::size_t>(name_len) });
		data += name_len;
	}
}

bool DialogBox_Party::remove_member_name(std::string_view name)
{
	for (int i = 0; i < hb::shared::limits::MaxPartyMembers; i++)
	{
		if (m_name_list[i].name == name)
		{
			m_name_list[i].name.clear();
			return true;
		}
	}
	return false;
}

void DialogBox_Party::clear_name_list()
{
	for (int i = 0; i < hb::shared::limits::MaxPartyMembers; i++)
		m_name_list[i].name.clear();
}

bool DialogBox_Party::is_party_member(std::string_view name) const
{
	for (int i = 0; i < hb::shared::limits::MaxPartyMembers; i++)
	{
		if (m_name_list[i].name == name)
			return true;
	}
	return false;
}
