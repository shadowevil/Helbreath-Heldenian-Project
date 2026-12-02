#include "dialog_box_slates.h"
#include "bitmap1_text_styles.h"
#include "cursor_target.h"
#include "dialog_box_npc_action_query.h"
#include "game.h"
#include "inventory_manager.h"
#include "game_fonts.h"
#include "localization.h"
#include "sprite_id.h"
#include "text_lib_ext.h"
#include "net_messages.h"
#include <format>
#include <string>
#include <cstdlib>
#include "input.h"
#include "packet/shared_packets.h"
#include "audio_manager.h"
#include "packet_send_helpers.h"

using namespace hb::shared::net;
using namespace hb::shared::item;
using namespace hb::client::sprite_id;

namespace hb::client::slates_layout
{
	/// <summary>The frames of interface/slate_tablet, in its manifest's order (its frame_names).</summary>
	namespace art
	{
		enum type : uint8_t
		{
			frame,
			whole_tablet,
			piece_ul,
			piece_ll,
			piece_ur,
			piece_lr
		};
	}

	// One art pixel is one UI unit. The frame's art is the dialog's whole rect
	constexpr kit_rect slate_art{0, 0, 257, 247};
	// The whole tablet (190 x 211), centred in the frame's recess
	constexpr kit_point tablet_pos{33, 19};
	// The pieces, each where its art matches the whole tablet's
	constexpr kit_point piece_ul_pos{tablet_pos.x - 1, tablet_pos.y};
	constexpr kit_point piece_ll_pos{tablet_pos.x, tablet_pos.y + 87};
	constexpr kit_point piece_ur_pos{tablet_pos.x + 91, tablet_pos.y + 26};
	constexpr kit_point piece_lr_pos{tablet_pos.x + 32, tablet_pos.y + 117};
	// The Casting link, on the stone right of and below the recess
	constexpr ui_rect link_cast{slate_art.w - 72, slate_art.h - 41, 61, 16};
}
using namespace hb::client::slates_layout;

DialogBox_Slates::DialogBox_Slates(CGame* game)
	: IDialogBox(DialogBoxId::Slates, game)
{
	set_default_rect(100, 60, slate_art.w, slate_art.h);
	m_can_close_on_right_click = false;
}

void DialogBox_Slates::on_draw()
{
	int adj_x, adj_y;
	short sX, sY;
	uint32_t time = m_game->m_cur_time;

	adj_x = 5;
	adj_y = 8;

	switch (m_mode) {
	case mode::waiting:
		sX = m_x;
		sY = m_y;
		adj_x = -1;
		adj_y = -7;

		draw_new_dialog_box(InterfaceSlateTablet, sX, sY, art::frame);
		clip_content(sX, sY, slate_art);

		if (m_slot_ul != -1) {
			draw_new_dialog_box(InterfaceSlateTablet, sX + piece_ul_pos.x, sY + piece_ul_pos.y, art::piece_ul);
		}
		if (m_slot_ll != -1) {
			draw_new_dialog_box(InterfaceSlateTablet, sX + piece_ll_pos.x, sY + piece_ll_pos.y, art::piece_ll);
		}
		if (m_slot_ur != -1) {
			draw_new_dialog_box(InterfaceSlateTablet, sX + piece_ur_pos.x, sY + piece_ur_pos.y, art::piece_ur);
		}
		if (m_slot_lr != -1) {
			draw_new_dialog_box(InterfaceSlateTablet, sX + piece_lr_pos.x, sY + piece_lr_pos.y, art::piece_lr);
		}

		if ((m_slot_ul != -1) && (m_slot_ll != -1) && (m_slot_ur != -1) && (m_slot_lr != -1)) {
			if (mouse_in(link_cast))
				hb::shared::text::draw_text(GameFont::Bitmap1, sX + link_cast.x, sY + link_cast.y, hb::client::tr("ui.slates.casting"), hb::client::bitmap1_text::style(hb::client::bitmap1_text::button_hover));
			else hb::shared::text::draw_text(GameFont::Bitmap1, sX + link_cast.x, sY + link_cast.y, hb::client::tr("ui.slates.casting"), hb::client::bitmap1_text::style(hb::client::bitmap1_text::button));
		}
		break;

	case mode::casting:
		audio_manager::get().play_game_sound(sound_type::effect, 16, 0);
		if (m_anim_amplitude != 0)
		{
			sX = m_x + adj_x + (m_anim_amplitude - (rand() % (m_anim_amplitude * 2)));
			sY = m_y + adj_y + (m_anim_amplitude - (rand() % (m_anim_amplitude * 2)));
		}
		else
		{
			sX = m_x;
			sY = m_y;
		}
		m_game->m_sprite[InterfaceSlateTablet]->draw(sX, sY, art::frame);
		clip_content(sX, sY, slate_art);
		m_game->m_sprite[InterfaceSlateTablet]->draw(sX + tablet_pos.x, sY + tablet_pos.y, art::whole_tablet);
		{
			// At a fixed place on the screen, not in the dialog
			const frame_layer screen(*this);
			put_aligned_string(199, 438, 201, hb::client::tr("ui.slates.cast_effect"), GameColors::UISlatesPink);
			put_aligned_string(200, 439, 200, hb::client::tr("ui.slates.cast_effect"), GameColors::UISlatesCyan);
		}

		if ((time - m_anim_tick) > 1000)
		{
			m_anim_tick = time;
			m_anim_amplitude++;
		}
		if (m_anim_amplitude >= 5)
		{
			{
				auto req = hb::net::make_common_request<hb::net::PacketRequestItemSlots>(CommonType::ReqCreateSlate);
				req.item_ids[0] = static_cast<uint8_t>(m_slot_ul);
				req.item_ids[1] = static_cast<uint8_t>(m_slot_ll);
				req.item_ids[2] = static_cast<uint8_t>(m_slot_ur);
				req.item_ids[3] = static_cast<uint8_t>(m_slot_lr);
				req.item_ids[4] = static_cast<uint8_t>(m_slot_extra1);
				req.item_ids[5] = static_cast<uint8_t>(m_slot_extra2);
				send_game_packet(req, false);
			}
			disable_dialog_box(DialogBoxId::Slates);
		}
		break;
	}
}

bool DialogBox_Slates::on_click()
{
	switch (m_mode) {
	case mode::waiting:
		if ((m_slot_ul != -1) && (m_slot_ll != -1) && (m_slot_ur != -1) && (m_slot_lr != -1)) {
			if (mouse_in(link_cast)) {
				m_mode = mode::casting;
				audio_manager::get().play_game_sound(sound_type::effect, 14, 5);
			}
		}
		break;
	}
	return false;
}

bool DialogBox_Slates::on_item_drop()
{
	if (player().m_Controller.get_command() < 0) return false;

	int item_id = CursorTarget::get_selected_id();
	if (item_id < 0 || item_id >= hb::shared::limits::MaxItems) return false;
	if (player().m_item_list[item_id] == nullptr) return false;
	if (inventory_manager::get().warn_if_locked(item_id)) return false;

	if (m_game->get_dialog_box_manager().is_enabled(DialogBoxId::ItemDropExternal))
	{
		add_event_list(hb::client::tr("ui.item.transaction_pending"), 10);
		return false;
	}
	if (m_game->get_dialog_box_manager().is_enabled(DialogBoxId::NpcActionQuery) &&
		(m_game->get_dialog_box_manager().get_dialog_as<DialogBox_NpcActionQuery>(DialogBoxId::NpcActionQuery)->m_mode == DialogBox_NpcActionQuery::mode::give_to_player ||
		 m_game->get_dialog_box_manager().get_dialog_as<DialogBox_NpcActionQuery>(DialogBoxId::NpcActionQuery)->m_mode == DialogBox_NpcActionQuery::mode::sell_to_shop))
	{
		add_event_list(hb::client::tr("ui.item.transaction_pending"), 10);
		return false;
	}
	if (m_game->get_dialog_box_manager().is_enabled(DialogBoxId::SellOrRepair))
	{
		add_event_list(hb::client::tr("ui.item.transaction_pending"), 10);
		return false;
	}

	switch (m_mode) {
	case mode::waiting:
	{
		// Only accept slate items (IDs 868-871)
		short slate_id = player().m_item_list[item_id]->m_id_num;
		if (slate_id >= 868 && slate_id <= 871)
		{
			std::string item_id_text;
			switch (slate_id) {
			case 868: // Slate UL
				if (m_slot_ul == -1) {
					inventory_manager::get().lock_item(item_id);
					m_slot_ul = item_id;
					item_id_text = hb::client::tr("ui.slates.item_id", {{"id", std::format("{}", item_id)}});
					add_event_list(item_id_text.c_str(), 10);
				}
				break;
			case 869: // Slate LL
				if (m_slot_ll == -1) {
					inventory_manager::get().lock_item(item_id);
					m_slot_ll = item_id;
					item_id_text = hb::client::tr("ui.slates.item_id", {{"id", std::format("{}", item_id)}});
					add_event_list(item_id_text.c_str(), 10);
				}
				break;
			case 870: // Slate UR
				if (m_slot_ur == -1) {
					inventory_manager::get().lock_item(item_id);
					m_slot_ur = item_id;
					item_id_text = hb::client::tr("ui.slates.item_id", {{"id", std::format("{}", item_id)}});
					add_event_list(item_id_text.c_str(), 10);
				}
				break;
			case 871: // Slate LR
				if (m_slot_lr == -1) {
					inventory_manager::get().lock_item(item_id);
					m_slot_lr = item_id;
					item_id_text = hb::client::tr("ui.slates.item_id", {{"id", std::format("{}", item_id)}});
					add_event_list(item_id_text.c_str(), 10);
				}
				break;
			}
		}
		break;
	}
	}

	return true;
}

bool DialogBox_Slates::on_enable(int type, int64_t v1, int v2, std::string_view string)
{
	if (is_enabled()) return true;
	m_mode = static_cast<mode>(type);
	m_slot_ul = -1;
	m_slot_ll = -1;
	m_slot_ur = -1;
	m_slot_lr = -1;
	m_slot_extra1 = -1;
	m_slot_extra2 = -1;
	m_anim_amplitude = 0;
	m_anim_tick = 0;
	disable_dialog_box(DialogBoxId::ItemDropExternal);
	disable_dialog_box(DialogBoxId::NpcActionQuery);
	disable_dialog_box(DialogBoxId::SellOrRepair);
	disable_dialog_box(DialogBoxId::Manufacture);
	return true;
}

bool DialogBox_Slates::on_disable()
{
	auto clearSlot = [](int idx) {
		inventory_manager::get().unlock_item(idx);
	};
	clearSlot(m_slot_ul);
	clearSlot(m_slot_ll);
	clearSlot(m_slot_ur);
	clearSlot(m_slot_lr);
	m_slot_ul = -1;
	m_slot_ll = -1;
	m_slot_ur = -1;
	m_slot_lr = -1;
	m_slot_extra1 = -1;
	m_slot_extra2 = -1;
	m_anim_amplitude = 0;
	m_anim_tick = 0;
	return true;
}
