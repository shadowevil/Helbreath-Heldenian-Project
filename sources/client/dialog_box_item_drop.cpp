#include "dialog_box_item_drop.h"
#include "game.h"
#include "client_items.h"
#include "local_cache_manager.h"
#include "config_sync.h"
#include "packet_send_helpers.h"

#include "inventory_manager.h"
#include "item_name_formatter.h"
#include "lan_eng.h"
#include "localization.h"
#include <string>
#include "input.h"

using namespace hb::shared::net;
using namespace hb::client::sprite_id;
DialogBox_ItemDrop::DialogBox_ItemDrop(CGame* game)
	: IDialogBox(DialogBoxId::ItemDropConfirm, game)
{
	set_default_rect(0 , 0 , 270, 105);
}

void DialogBox_ItemDrop::on_update()
{
	if (!m_item.holds(player())) disable_this_dialog();
}

void DialogBox_ItemDrop::on_draw()
{
	if (!m_item.holds(player())) return; // on_update closes it
	if (!hb::client::ensure_config_loaded(m_game, ConfigCacheType::Items)) return;
	short sX = m_x;
	short sY = m_y;
	std::string txt;

	draw_kit_background(kit_frame::gold_box, sX, sY, 270, 104);   // the Game1 frame 2 box's size

	auto itemInfo = item_name_formatter::get().format(player().m_item_list[m_item_index].get());

	if (m_name.empty())
		txt = itemInfo.name.c_str();

	if (itemInfo.is_special)
	{
		put_string_up(sX + 35, sY + 20, txt, hb::shared::text::TextStyle::with_drop_shadow(GameColors::UIItemName_Special));
	}
	else
	{
		put_string_up(sX + 35, sY + 20, txt, hb::client::dialog_text::style(hb::client::dialog_text::role::body));
	}

	put_string(sX + 35, sY + 36, hb::client::tr("ui.item.drop.confirm"), hb::client::dialog_text::role::body);

	if (m_game->m_item_drop)
	{
		if (mouse_in(link_toggle))
		{
			put_string(sX + 35, sY + 80, hb::client::tr("ui.item.drop.skip_confirmation.enabled"), hb::client::dialog_text::role::button_hover);
		}
		else
		{
			put_string(sX + 35, sY + 80, hb::client::tr("ui.item.drop.skip_confirmation.enabled"), hb::client::dialog_text::role::button);
		}
	}
	else
	{
		if (mouse_in(link_toggle))
		{
			put_string(sX + 35, sY + 80, hb::client::tr("ui.item.drop.skip_confirmation.disabled"), hb::client::dialog_text::role::button_hover);
		}
		else
		{
			put_string(sX + 35, sY + 80, hb::client::tr("ui.item.drop.skip_confirmation.disabled"), hb::client::dialog_text::role::button);
		}
	}

	if (mouse_in(btn_yes))
		draw_text_button(sX + 30, sY + 55, 19);
	else
		draw_text_button(sX + 30, sY + 55, 18);

	if (mouse_in(btn_no))
		draw_text_button(sX + 170, sY + 55, 3);
	else
		draw_text_button(sX + 170, sY + 55, 2);
}

bool DialogBox_ItemDrop::on_click()
{
	if (!m_item.holds(player()))
	{
		disable_this_dialog();
		return true;
	}
	if (player().m_Controller.get_command() < 0) return false;

	if (mouse_in(btn_yes))
	{
		m_mode = 3;
		auto pkt = hb::net::make_common_request<hb::net::PacketRequestItemAmount>(CommonType::ItemDrop);
		pkt.item_index = static_cast<uint8_t>(m_item_index);
		pkt.amount = 1;
		send_game_packet(pkt);
		inventory_manager::get().lock_for_reply(m_item_index);
		disable_this_dialog();
		return true;
	}

	if (mouse_in(btn_no))
	{
		disable_this_dialog();
		return true;
	}

	if (mouse_in(link_toggle))
	{
		m_game->m_item_drop = !m_game->m_item_drop;
		return true;
	}

	return false;
}

bool DialogBox_ItemDrop::on_enable(int type, int64_t v1, int v2, std::string_view string)
{
	if (is_enabled()) return true;
	if (!m_item.take(player(), type)) return false;
	m_item_index = type;
	return true;
}

bool DialogBox_ItemDrop::on_disable()
{
	if (m_item.holds(player())) inventory_manager::get().unlock_item(m_item.slot);
	m_item.clear();
	return true;
}
