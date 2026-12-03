#include "dialog_box_exchange.h"
#include "bitmap1_text_styles.h"
#include "dialog_box_confirm_exchange.h"
#include "dialog_box_item_drop_amount.h"
#include "cursor_target.h"
#include "game.h"
#include "number_format.h"
#include "client_items.h"
#include "local_cache_manager.h"
#include "config_sync.h"
#include "packet_send_helpers.h"

#include "inventory_manager.h"
#include "item_name_formatter.h"
#include "item_sprite_metadata.h"
#include "game_fonts.h"
#include "text_lib_ext.h"
#include "localization.h"
#include <format>
#include <string>
#include "input.h"
#include "audio_manager.h"
#include "panel_kit.h"
#include "ui_edges.h"
#include <algorithm>

using namespace hb::shared::net;
using namespace hb::shared::item;
using hb::shared::item::EquipPos;
using hb::shared::item::to_int;

// The trade window from the panel kit (HH-0098): a 523x356 frame with one inset per side; inside each, a
// name inset spanning the four columns over four column insets, one per item slot (centred on the slots
// at 48 + 58 * i from the dialog's left edge, + 20 for the second side)
constexpr hb::client::kit_point frame_size{523, 356};
constexpr int panel_y = 29;
constexpr int panel_w = 236;
constexpr int panel_h = 179;
constexpr int panel_xs[] = {16, 269};   // yours, then the other player's
constexpr int pad = 4;                  // panel edge to the nested insets
constexpr int header_h = 20;
constexpr int gap = 4;                  // between the nested insets
constexpr int column_w = 54;
constexpr int column_y = panel_y + pad + header_h + gap;
constexpr int column_h = panel_y + panel_h - pad - column_y;

static void draw_exchange_frame(const hb::client::panel_kit& kit, int sX, int sY)
{
	const hb::client::kit_dialog dialog(kit, frame_size, hb::client::kit_point{sX, sY});
	dialog.title(hb::client::tr("ui.exchange.title"), 16, kit_layout::title_fill, "divider_wave", 14);
	for (const int panel_x : panel_xs)
	{
		dialog.inset({panel_x, panel_y, panel_w, panel_h});
		dialog.inset({panel_x + pad, panel_y + pad, panel_w - 2 * pad, header_h});
		for (int i = 0; i < 4; ++i)
			dialog.inset({panel_x + pad + i * (column_w + gap), column_y, column_w, column_h});
	}
}

DialogBox_Exchange::DialogBox_Exchange(CGame* game)
	: IDialogBox(DialogBoxId::Exchange, game)
{
	set_default_rect(140 , 30 , 520, 357);
}

void DialogBox_Exchange::on_draw()
{
	short mouse_x = static_cast<short>(hb::shared::input::get_mouse_x());
	short mouse_y = static_cast<short>(hb::shared::input::get_mouse_y());
	if (!hb::client::ensure_config_loaded(m_game, ConfigCacheType::Items)) return;
	short sX = m_x;
	short sY = m_y;
	short size_x = m_size_x;

	draw_exchange_frame(m_game->get_panel_kit(), sX, sY);
	clip_frame(sX, sY, frame_size);

	switch (m_mode) {
	case mode::pending:
		put_aligned_string(sX + 20, sX + 248, sY + 38, player().m_player_name.c_str(), hb::client::dialog_text::role::positive);
		if (m_slots[4].v1 != -1)
			put_aligned_string(sX + 273, sX + 501, sY + 38, m_slots[4].str2.c_str(), hb::client::dialog_text::role::positive);

		draw_items(sX, sY, mouse_x, mouse_y, 0, 8);

		if ((m_slots[0].v1 != -1) && (m_slots[4].v1 == -1)) {
			put_aligned_string(sX, sX + size_x, sY + 245, hb::client::tr("ui.exchange.awaiting_offer_response.line_1"), hb::client::dialog_text::role::label);
			put_aligned_string(sX, sX + size_x, sY + 260, hb::client::tr("ui.exchange.awaiting_offer_response.line_2"), hb::client::dialog_text::role::label);
			put_aligned_string(sX, sX + size_x, sY + 275, hb::client::tr("ui.exchange.awaiting_offer_response.line_3"), hb::client::dialog_text::role::label);
			hb::shared::text::draw_text(GameFont::Bitmap1, sX + 220, sY + 310, hb::client::tr("ui.exchange.button.submit"), hb::client::bitmap1_text::style(hb::client::bitmap1_text::button_off));
		}
		else if ((m_slots[0].v1 == -1) && (m_slots[4].v1 != -1)) {
			put_aligned_string(sX, sX + size_x, sY + 215, hb::client::tr("ui.exchange.incoming_offer.line_1"), hb::client::dialog_text::role::label);
			put_aligned_string(sX, sX + size_x, sY + 230, hb::client::tr("ui.exchange.incoming_offer.line_2"), hb::client::dialog_text::role::label);
			put_aligned_string(sX, sX + size_x, sY + 245, hb::client::tr("ui.exchange.incoming_offer.line_3"), hb::client::dialog_text::role::label);
			put_aligned_string(sX, sX + size_x, sY + 260, hb::client::tr("ui.exchange.incoming_offer.line_4"), hb::client::dialog_text::role::label);
			put_aligned_string(sX, sX + size_x, sY + 275, hb::client::tr("ui.exchange.incoming_offer.line_5"), hb::client::dialog_text::role::label);
			put_aligned_string(sX, sX + size_x, sY + 290, hb::client::tr("ui.exchange.incoming_offer.line_6"), hb::client::dialog_text::role::label);
			hb::shared::text::draw_text(GameFont::Bitmap1, sX + 220, sY + 310, hb::client::tr("ui.exchange.button.submit"), hb::client::bitmap1_text::style(hb::client::bitmap1_text::button_off));
		}
		else if ((m_slots[0].v1 != -1) && (m_slots[4].v1 != -1)) {
			put_aligned_string(sX, sX + size_x, sY + 215, hb::client::tr("ui.exchange.ready_instructions.line_1"), hb::client::dialog_text::role::label);
			put_aligned_string(sX, sX + size_x, sY + 230, hb::client::tr("ui.exchange.ready_instructions.line_2"), hb::client::dialog_text::role::label);
			put_aligned_string(sX, sX + size_x, sY + 245, hb::client::tr("ui.exchange.ready_instructions.line_3"), hb::client::dialog_text::role::label);
			put_aligned_string(sX, sX + size_x, sY + 260, hb::client::tr("ui.exchange.ready_instructions.line_4"), hb::client::dialog_text::role::label);
			put_aligned_string(sX, sX + size_x, sY + 275, hb::client::tr("ui.exchange.ready_instructions.line_5"), hb::client::dialog_text::role::label);
			put_aligned_string(sX, sX + size_x, sY + 290, hb::client::tr("ui.exchange.ready_instructions.line_6"), hb::client::dialog_text::role::label);
			if (mouse_in(btn_exchange))
				hb::shared::text::draw_text(GameFont::Bitmap1, sX + 220, sY + 310, hb::client::tr("ui.exchange.button.submit"), hb::client::bitmap1_text::style(hb::client::bitmap1_text::button_hover));
			else
				hb::shared::text::draw_text(GameFont::Bitmap1, sX + 220, sY + 310, hb::client::tr("ui.exchange.button.submit"), hb::client::bitmap1_text::style(hb::client::bitmap1_text::button));
		}
		if (mouse_in(btn_cancel)
			&& (m_game->get_dialog_box_manager().is_enabled(DialogBoxId::ConfirmExchange) == false))
			hb::shared::text::draw_text(GameFont::Bitmap1, sX + 450, sY + 310, hb::client::tr("ui.button.cancel"), hb::client::bitmap1_text::style(hb::client::bitmap1_text::button_hover));
		else
			hb::shared::text::draw_text(GameFont::Bitmap1, sX + 450, sY + 310, hb::client::tr("ui.button.cancel"), hb::client::bitmap1_text::style(hb::client::bitmap1_text::button));
		break;

	case mode::confirmed:
		put_aligned_string(sX + 20, sX + 248, sY + 38, player().m_player_name.c_str(), hb::client::dialog_text::role::positive);
		if (m_slots[4].v1 != -1)
			put_aligned_string(sX + 273, sX + 501, sY + 38, m_slots[4].str2.c_str(), hb::client::dialog_text::role::positive);

		draw_items(sX, sY, mouse_x, mouse_y, 0, 8);

		std::string exchangeBuf;
		exchangeBuf = hb::client::tr("ui.exchange.wait_for_acceptance", {{"player_name", std::format("{}", m_slots[4].str2)}});
		put_aligned_string(sX, sX + size_x, sY + 215, exchangeBuf.c_str(), hb::client::dialog_text::role::label);
		put_aligned_string(sX, sX + size_x, sY + 230, hb::client::tr("ui.exchange.agreement.line_1"), hb::client::dialog_text::role::label);
		put_aligned_string(sX, sX + size_x, sY + 245, hb::client::tr("ui.exchange.agreement.line_2"), hb::client::dialog_text::role::label);
		put_aligned_string(sX, sX + size_x, sY + 260, hb::client::tr("ui.exchange.cancellation.line_1"), hb::client::dialog_text::role::label);
		put_aligned_string(sX, sX + size_x, sY + 275, hb::client::tr("ui.exchange.cancellation.line_2"), hb::client::dialog_text::role::label);
		put_aligned_string(sX, sX + size_x, sY + 290, hb::client::tr("ui.exchange.cancellation.line_3"), hb::client::dialog_text::role::label);
		put_aligned_string(sX, sX + size_x, sY + 305, hb::client::tr("ui.exchange.cancellation.line_4"), hb::client::dialog_text::role::label);
		break;
	}
}

void DialogBox_Exchange::draw_items(short sX, short sY, short mouse_x, short mouse_y, int start_index, int end_index)
{
	uint32_t time = m_game->m_cur_time;
	uint8_t item_color;
	short xadd;

	for (int i = start_index; i < end_index; i++) {
		xadd = (58 * i) + 48;
		if (i > 3) xadd += 20;

		if (m_slots[i].v1 != -1) {
			clip_content(sX, sY, {panel_xs[i > 3 ? 1 : 0], panel_y, panel_w, panel_h});
			item_color = m_slots[i].item_color;
			CItem* ex_cfg = hb::client::get_item_config(m_game, m_slots[i].item_id);
			auto ex_draw = hb::client::get_item_draw(m_game, ex_cfg, item_atlas::pack);
			ex_draw.sprite->draw(sX + xadd, sY + 130, ex_draw.frame, m_game->m_color_palette.tint(item_color));

			clip_frame(sX, sY, frame_size);
			draw_item_info(sX, sY, m_size_x, mouse_x, mouse_y, i, xadd);
		}
	}
}

void DialogBox_Exchange::draw_item_info(short sX, short sY, short size_x, short mouse_x, short mouse_y, int item_index, short xadd)
{
	std::string txt, txt2;
	// The hovered item's lines, centred as the original's 15..155 box (the name) and 16..155 (the rest); the boxes are
	// wider, so a line wraps only when it would reach the frame's edge
	const int name_x1 = sX + 7;
	const int name_x2 = sX + 163;
	const int row_x1 = sX + 7;
	const int row_x2 = sX + 164;

	auto itemInfo = item_name_formatter::get().format(static_cast<short>(m_slots[item_index].item_id), m_slots[item_index].item_data);

	if ((mouse_x >= sX + xadd - 6) && (mouse_x <= sX + xadd + 42) && (mouse_y >= sY + 61) && (mouse_y <= sY + 200)) {
		int y = sY + 215;
		txt = itemInfo.name.c_str();
		if (itemInfo.is_special) {
			y = put_wrapped_string(name_x1, name_x2, y, txt, hb::shared::text::TextStyle::with_drop_shadow(GameColors::UIItemName_Special));
		}
		else {
			y = put_wrapped_string(name_x1, name_x2, y, txt, hb::client::dialog_text::role::label);
		}

		y += 5;
		int lines = 0;
		auto effect = itemInfo.effect_text();
		auto extra = itemInfo.extra_text();
		if (!effect.empty()) {
			y = put_wrapped_string(row_x1, row_x2, y, effect, hb::client::dialog_text::role::value);
			lines++;
		}
		if (!extra.empty()) {
			y = put_wrapped_string(row_x1, row_x2, y, extra, hb::client::dialog_text::role::value);
			lines++;
		}

		if (m_slots[item_index].v3 != 1) {
			if (m_slots[item_index].v3 > 1) {
				txt2 = hb::client::format_comma_number(m_slots[item_index].v3);
			}
			else {
				txt2 = hb::client::tr("ui.exchange.item_quantity", {{"quantity", std::format("{}", m_slots[item_index].v3)}});
			}
			y = put_wrapped_string(row_x1, row_x2, y, txt2, hb::client::dialog_text::role::label);
			lines++;
		}

		if (m_slots[item_index].v5 != -1) {
			CItem* magin_cfg = hb::client::get_item_config(m_game, m_slots[item_index].item_id);
			if (magin_cfg && magin_cfg->get_item_sub_type() == hb::shared::item::item_sub_type::accessory && magin_cfg->get_item_type() == hb::shared::item::item_type::equipment) {
				// Magic gems (Diamond/Emerald/Ruby/Sapphire Ware) � show completion %
				txt = hb::client::tr("ui.exchange.item_completion", {{"percent", std::format("{}", (m_slots[item_index].v7 - 100))}});
			}
			else if (magin_cfg && magin_cfg->get_item_type() == hb::shared::item::item_type::material) {
				txt = hb::client::tr("ui.exchange.item_purity", {{"percent", std::format("{}", (m_slots[item_index].v7 - 100))}});
			}
			else {
				txt = hb::client::tr("ui.exchange.item_completion", {{"percent", std::format("{}", m_slots[item_index].v7)}});
			}
			y = put_wrapped_string(row_x1, row_x2, y, txt, hb::client::dialog_text::role::label);
			lines++;
		}

		if (lines < 3) {
			txt = hb::client::tr("ui.exchange.item_durability",
				{{"current_durability", std::format("{}", m_slots[item_index].v5)},
				 {"max_durability", std::format("{}", m_slots[item_index].v6)}});
			y = put_wrapped_string(row_x1, row_x2, y, txt, hb::client::dialog_text::role::label);
		}
	}
}

bool DialogBox_Exchange::on_click()
{
	switch (m_mode) {
	case mode::pending:
		if (mouse_in(btn_exchange)) {
			if ((m_slots[0].v1 != -1) && (m_slots[4].v1 != -1)) {
				audio_manager::get().play_game_sound(sound_type::effect, 14, 5);
				m_mode = mode::confirmed;
				m_game->get_dialog_box_manager().enable_dialog_box(DialogBoxId::ConfirmExchange, 0, 0, 0);
				get_dialog_box_as<DialogBox_ConfirmExchange>(DialogBoxId::ConfirmExchange)->m_mode = DialogBox_ConfirmExchange::mode::question;
			}
			return true;
		}
		if (mouse_in(btn_cancel)
			&& (m_game->get_dialog_box_manager().is_enabled(DialogBoxId::ConfirmExchange) == false)) {
			m_game->get_dialog_box_manager().disable_dialog_box(DialogBoxId::Exchange);
			m_game->get_dialog_box_manager().disable_dialog_box(DialogBoxId::Map);
			send_game_packet(hb::net::make_common_request<hb::net::PacketRequestHeaderOnly>(CommonType::cancel_exchange_item));
			audio_manager::get().play_game_sound(sound_type::effect, 14, 5);
			return true;
		}
		break;

	case mode::confirmed:
		break;
	}

	return false;
}

bool DialogBox_Exchange::on_item_drop()
{
	short mouse_x = static_cast<short>(hb::shared::input::get_mouse_x());
	short mouse_y = static_cast<short>(hb::shared::input::get_mouse_y());
	if (player().m_Controller.get_command() < 0) return false;
	if (m_slots[3].v1 != -1) return false; // Already 4 items

	int item_id = CursorTarget::get_selected_id();
	if (item_id < 0 || item_id >= hb::shared::limits::MaxItems) return false;
	if (player().m_item_list[item_id] == nullptr) return false;
	if (inventory_manager::get().warn_if_locked(item_id)) return false;

	CItem* cfg = hb::client::get_item_config(m_game, player().m_item_list[item_id]->m_id_num);
	if ((!cfg || cfg->is_stackable()) &&
		(player().m_item_list[item_id]->m_instance.count > 1))
	{
		auto* dropDlg = m_game->get_dialog_box_manager().get_dialog_as<DialogBox_ItemDropAmount>(DialogBoxId::ItemDropExternal);
		dropDlg->m_x = mouse_x - 140;
		dropDlg->m_y = static_cast<short>(std::max(mouse_y - 70, hb::client::ui_edges().top));
		dropDlg->m_drop_x = player().m_player_x + 1;
		dropDlg->m_drop_y = player().m_player_y + 1;
		dropDlg->m_drop_target_type = 1000;
		dropDlg->m_target_name = std::string{};
		m_game->get_dialog_box_manager().enable_dialog_box(DialogBoxId::ItemDropExternal, item_id,
			static_cast<int64_t>(player().m_item_list[item_id]->m_instance.count), 0);
	}
	else
	{
		inventory_manager::get().lock_for_reply(item_id);
		{
			auto pkt = hb::net::make_common_request<hb::net::PacketRequestItemAmount>(CommonType::set_exchange_item);
			pkt.item_index = static_cast<uint8_t>(item_id);
			pkt.amount = 1;
			send_game_packet(pkt);
		}
	}

	return true;
}

bool DialogBox_Exchange::on_enable(int type, int64_t v1, int v2, std::string_view string)
{
	if (is_enabled()) return true;
	m_mode = static_cast<mode>(type);
	for (int i = 0; i < 8; i++)
	{
		m_slots[i].v1 = -1;
		m_slots[i].v2 = -1;
		m_slots[i].v3 = -1;
		m_slots[i].item_color = 0;
		m_slots[i].v5 = -1;
		m_slots[i].v6 = -1;
		m_slots[i].v7 = -1;
		m_slots[i].inv_slot = -1;
		m_slots[i].item_data = {};
	}
	disable_dialog_box(DialogBoxId::ItemDropExternal);
	disable_dialog_box(DialogBoxId::NpcActionQuery);
	disable_dialog_box(DialogBoxId::SellOrRepair);
	disable_dialog_box(DialogBoxId::Manufacture);
	return true;
}

bool DialogBox_Exchange::on_disable()
{
	for (int i = 0; i < 8; i++)
	{
		int slot = m_slots[i].inv_slot;
		if (inventory_manager::get().is_locked(slot))
			inventory_manager::get().unlock_item(slot);

		m_slots[i].v1 = -1;
		m_slots[i].v2 = -1;
		m_slots[i].v3 = -1;
		m_slots[i].item_color = 0;
		m_slots[i].v5 = -1;
		m_slots[i].v6 = -1;
		m_slots[i].v7 = -1;
		m_slots[i].item_id = -1;
		m_slots[i].inv_slot = -1;
		m_slots[i].item_data = {};
	}
	return true;
}

void DialogBox_Exchange::reset_slots()
{
	for (int i = 0; i < 8; i++)
	{
		m_slots[i].v1 = -1;
		m_slots[i].v2 = -1;
		m_slots[i].v3 = -1;
		m_slots[i].item_color = 0;
		m_slots[i].v5 = -1;
		m_slots[i].v6 = -1;
		m_slots[i].v7 = -1;
		m_slots[i].item_id = -1;
		m_slots[i].inv_slot = -1;
		m_slots[i].item_data = {};
	}
}

int DialogBox_Exchange::find_empty_slot(int start, int end) const
{
	for (int i = start; i < end; i++)
		if (m_slots[i].v1 == -1) return i;
	return -1;
}
