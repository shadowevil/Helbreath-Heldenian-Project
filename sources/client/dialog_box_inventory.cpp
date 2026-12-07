#include "dialog_box_inventory.h"
#include "spectate_view.h"
#include "cursor_target.h"
#include "dialog_box_manufacture.h"
#include "game.h"
#include "number_format.h"
#include "client_items.h"
#include "local_cache_manager.h"
#include "config_sync.h"
#include "inventory_manager.h"
#include "item_name_formatter.h"
#include "item_sprite_metadata.h"
#include "player_controller.h"
#include "input.h"
#include "lan_eng.h"
#include "localization.h"
#include "game_fonts.h"
#include "text_lib_ext.h"
#include <algorithm>
#include <format>
#include <string>
#include <string_view>
#include "packet/shared_packets.h"
#include "packet_send_helpers.h"
#include "screen_on_game.h"
#include "audio_manager.h"


using namespace hb::shared::net;
using namespace hb::shared::item;
using namespace hb::client::sprite_id;

// Margin (in pixels) added around item sprites to make small items easier to click.
// Checks if any opaque pixel exists within this distance of the cursor.
constexpr int item_hit_margin = 8;
namespace hb::client::inventory_layout
{
	// The bag's frame art (game_dialogs sprite 6, frame 0)
	constexpr kit_rect bag_art{0, 0, 226, 188};
}
using hb::client::inventory_layout::bag_art;

static bool check_item_collision(auto&& sprite, int sprite_x, int sprite_y,
	int frame, int point_x, int point_y, int margin)
{
	if (sprite->CheckCollision(sprite_x, sprite_y, frame, point_x, point_y))
		return true;

	if (margin <= 0)
		return false;

	for (int dy = -margin; dy <= margin; dy++)
	{
		for (int dx = -margin; dx <= margin; dx++)
		{
			if (dx == 0 && dy == 0) continue;
			if (dx * dx + dy * dy > margin * margin) continue;
			if (sprite->CheckCollision(sprite_x, sprite_y, frame, point_x + dx, point_y + dy))
				return true;
		}
	}
	return false;
}

DialogBox_Inventory::DialogBox_Inventory(CGame* game)
	: IDialogBox(DialogBoxId::Inventory, game)
{
	m_can_close_on_right_click = true;
	set_default_rect(540 , 210 , 225, 185);
}

hb::client::kit_point DialogBox_Inventory::item_place(const CItem& item, const CItem& cfg) const
{
	const auto draw = hb::client::get_item_draw(m_game, cfg.m_display_id, item_atlas::pack, cfg.sprite_is_female());
	return shown_place(item.m_x, item.m_y, draw.sprite->GetFrameRect(draw.frame));
}

hb::client::kit_rect DialogBox_Inventory::unknown_item_box(const CItem& item) const
{
	constexpr int text_height = 15;
	const int width = hb::shared::text::measure_drawn_width(GameFont::Default, item_name_formatter::get().format(item.m_id_num).name) + 3; // 3 px for the bold and shadow
	hb::shared::sprite::SpriteRect picture{};
	picture.width = static_cast<uint16_t>(width);
	picture.height = text_height;
	const hb::client::kit_point place = shown_place(item.m_x, item.m_y, picture);
	return {place.x, place.y, width, text_height};
}

std::optional<hb::client::kit_point> DialogBox_Inventory::pressed_place(const CItem& item, const CItem* cfg, short mouse_x, short mouse_y) const
{
	if (cfg == nullptr)
	{
		const hb::client::kit_rect box = unknown_item_box(item);
		const int x = mouse_x - m_x - box.x;
		const int y = mouse_y - m_y - box.y;
		if (x < 0 || x >= box.w || y < 0 || y >= box.h) return std::nullopt;
		return hb::client::kit_point{box.x, box.y};
	}

	const auto draw = hb::client::get_item_draw(m_game, cfg, item_atlas::pack);
	const hb::client::kit_point place = item_place(item, *cfg);
	const int draw_x = m_x + place.x;
	const int draw_y = m_y + place.y;

	draw.sprite->CalculateBounds(draw_x, draw_y, draw.frame);
	const auto bounds = draw.sprite->GetBoundRect();
	const bool near_picture = mouse_x > bounds.left - item_hit_margin && mouse_x < bounds.right + item_hit_margin &&
		mouse_y > bounds.top - item_hit_margin && mouse_y < bounds.bottom + item_hit_margin;
	if (!near_picture || !check_item_collision(draw.sprite, draw_x, draw_y, draw.frame, mouse_x, mouse_y, item_hit_margin))
		return std::nullopt;
	return place;
}

hb::client::kit_point DialogBox_Inventory::shown_place(int stored_x, int stored_y,
	const hb::shared::sprite::SpriteRect& picture)
{
	// A picture larger than the art would keep its left and top edge
	const int x = std::max(std::min(ITEM_OFFSET_X + stored_x, bag_art.w - picture.pivotX - picture.width), -picture.pivotX);
	const int y = std::max(std::min(ITEM_OFFSET_Y + stored_y, bag_art.h - picture.pivotY - picture.height), -picture.pivotY);
	return {x, y};
}

void DialogBox_Inventory::draw_inventory_item(CItem* item, int itemIdx, int baseX, int baseY)
{
	CItem* cfg = hb::client::get_item_config(m_game, item->m_id_num);
	const uint8_t item_color = item->m_instance.item_color;
	bool disabled = inventory_manager::get().is_locked(itemIdx);
	// A locked item is translucent: more so when it has no colour
	const float alpha = !disabled ? 1.0f : (item_color == 0) ? 0.25f : 0.7f;

	if (cfg == nullptr)
	{
		const hb::client::kit_rect box = unknown_item_box(*item);
		hb::shared::text::draw_text(GameFont::Default, baseX + box.x, baseY + box.y,
			item_name_formatter::get().format(item->m_id_num).name.c_str(), hb::shared::text::TextStyle::with_drop_shadow(GameColors::UIDescription).with_alpha(alpha));
		return;
	}

	const hb::client::kit_point place = item_place(*item, *cfg);
	int drawX = baseX + place.x;
	int drawY = baseY + place.y;
	auto inv_draw = hb::client::get_item_draw(m_game, cfg->m_display_id, item_atlas::pack, cfg->sprite_is_female());
	auto sprite = inv_draw.sprite;
	int16_t frame = inv_draw.frame;
	uint32_t time = m_game->m_cur_time;

	sprite->draw(drawX, drawY, frame, m_game->m_color_palette.tint(item_color, alpha));

	if (cfg->is_stackable())
	{
		std::string countBuf;
		countBuf = hb::client::format_comma_number(item->m_instance.count);
		// Moved left when it would reach past the bag's edge (a big stack at the right); 2 px for the shadow
		const int count_w = hb::shared::text::measure_drawn_width(GameFont::Default, countBuf);
		const int count_x = std::min(drawX + COUNT_OFFSET_X - ITEM_OFFSET_X, baseX + bag_art.w - 2 - count_w);
		hb::shared::text::draw_text(GameFont::Default, count_x, drawY + COUNT_OFFSET_Y - ITEM_OFFSET_Y, countBuf.c_str(), hb::shared::text::TextStyle::with_shadow(GameColors::UIDescription));
	}
}

void DialogBox_Inventory::on_draw()
{
	short mouse_x = static_cast<short>(hb::shared::input::get_mouse_x());
	short mouse_y = static_cast<short>(hb::shared::input::get_mouse_y());
	if (!hb::client::ensure_config_loaded(m_game, ConfigCacheType::Items)) return;
	short sX = m_x;
	short sY = m_y;

	draw_new_dialog_box(InterfaceNdInventory, sX, sY, 0);
	clip_content(sX, sY, bag_art);

	for (int i = 0; i < hb::shared::limits::MaxItems; i++)
	{
		int itemIdx = m_game->m_item_order[i];
		if (itemIdx == -1) continue;

		if (player().m_item_list[itemIdx] == nullptr)
			continue;

		CItem* item = player().m_item_list[itemIdx].get();
		if (item == nullptr) continue;

		bool selected = (CursorTarget::GetSelectedType() == SelectedObjectType::Item) &&
		                 (CursorTarget::get_selected_id() == itemIdx);
		bool equipped = m_game->m_is_item_equipped[itemIdx];

		if (!selected && !equipped)
		{
			draw_inventory_item(item, itemIdx, sX, sY);
		}
	}

	const auto draw_hover = [&](int left, int right, int frame, std::string_view caption)
	{
		if (mouse_x < sX + left || mouse_x > sX + right || mouse_y < sY + BTN_Y1 || mouse_y > sY + BTN_Y2)
			return;

		const int x = sX + left;
		const int y = sY + BTN_Y1;
		draw_new_dialog_box(InterfaceNdInventory, x, y, frame);

		constexpr hb::shared::render::Color caption_ink{125, 27, 17};
		constexpr int caption_inset = 5;
		constexpr int min_font_px = 7;
		const int width = right - left - 2 * caption_inset;
		auto style = hb::shared::text::TextStyle::from_color(caption_ink)
			.with_weight(hb::shared::text::font_weight::bold).with_font_size(10);
		while (style.fontSize > min_font_px &&
			hb::shared::text::measure_text(GameFont::Default, caption, style).width > width)
			--style.fontSize;
		hb::shared::text::draw_text_aligned(GameFont::Default, x + caption_inset, y,
			width, BTN_Y2 - BTN_Y1 + 2, caption, style, hb::shared::text::Align::Center);
	};
	draw_hover(BTN_UPGRADE_X1, BTN_UPGRADE_X2, 1, hb::client::tr("ui.inventory.button.upgrade"));
	draw_hover(BTN_MANUFACTURE_X1, BTN_MANUFACTURE_X2, 2, hb::client::tr("ui.inventory.button.manufacture"));
}

bool DialogBox_Inventory::on_click()
{
	// A spectating GM watches the sheet: nothing on it is used (HH-0679)
	if (hb::client::spectate::is_active()) return false;
	short mouse_x = static_cast<short>(hb::shared::input::get_mouse_x());
	short mouse_y = static_cast<short>(hb::shared::input::get_mouse_y());
	short sX = m_x;
	short sY = m_y;

	if ((mouse_x >= sX + BTN_UPGRADE_X1) && (mouse_x <= sX + BTN_UPGRADE_X2) &&
	    (mouse_y >= sY + BTN_Y1) && (mouse_y <= sY + BTN_Y2))
	{
		enable_dialog_box(DialogBoxId::ItemUpgrade, 5, 0, 0);
		audio_manager::get().play_game_sound(sound_type::effect, 14, 5);
		return true;
	}

	if ((mouse_x >= sX + BTN_MANUFACTURE_X1) && (mouse_x <= sX + BTN_MANUFACTURE_X2) &&
	    (mouse_y >= sY + BTN_Y1) && (mouse_y <= sY + BTN_Y2))
	{
		if (player().m_skill_mastery[13] == 0)
		{
			add_event_list(hb::client::tr("ui.inventory.manufacture.weapon_armor_skill_required"), 10);
			add_event_list(hb::client::tr("ui.inventory.manufacture.manual_source"), 10);
		}
		else if (m_game->on_game()->m_skill_using_status)
		{
			add_event_list(hb::client::tr("ui.inventory.manufacture.skill_active"), 10);
			return true;
		}
		else if (inventory_manager::get().is_item_on_hand())
		{
			add_event_list(hb::client::tr("ui.inventory.hands_occupied"), 10);
			return true;
		}
		else
		{
			for (int i = 0; i < hb::shared::limits::MaxItems; i++)
			{
				CItem* item = player().m_item_list[i].get();
				if (item == nullptr) continue;
				CItem* cfg = hb::client::get_item_config(m_game, item->m_id_num);
				if (cfg != nullptr &&
				    cfg->get_item_type() == hb::shared::item::item_type::tool &&
				    item->m_id_num == 236 &&
				    item->m_instance.cur_durability > 0)
				{
					enable_dialog_box(DialogBoxId::Manufacture, 3, 0, 0);
					add_event_list(hb::client::tr("ui.inventory.manufacture.started"), 10);
					audio_manager::get().play_game_sound(sound_type::effect, 14, 5);
					return true;
				}
			}
			add_event_list(hb::client::tr("ui.inventory.manufacture.anvil_required"), 10);
		}
		audio_manager::get().play_game_sound(sound_type::effect, 14, 5);
		return true;
	}

	return false;
}

bool DialogBox_Inventory::on_double_click()
{
	// A spectating GM watches the sheet: nothing on it is used (HH-0679)
	if (hb::client::spectate::is_active()) return false;
	short mouse_x = static_cast<short>(hb::shared::input::get_mouse_x());
	short mouse_y = static_cast<short>(hb::shared::input::get_mouse_y());
	if (m_game->on_game()->m_item_using_status)
	{
		add_event_list(hb::client::tr("ui.inventory.item_already_in_use"), 10);
		return true;
	}

	if (CursorTarget::GetSelectedType() != SelectedObjectType::Item) return false;
	int item_id = CursorTarget::get_selected_id();
	if (item_id < 0 || item_id >= hb::shared::limits::MaxItems) return false;
	if (player().m_item_list[item_id] == nullptr) return false;

	inventory_manager::get().set_item_order(0, item_id);

	CItem* cfg = hb::client::get_item_config(m_game, player().m_item_list[item_id]->m_id_num);
	if (cfg == nullptr) return false;

	auto itemInfo = item_name_formatter::get().format(player().m_item_list[item_id].get());

	if (m_game->get_dialog_box_manager().is_enabled(DialogBoxId::SaleMenu) &&
		!m_game->get_dialog_box_manager().is_enabled(DialogBoxId::SellOrRepair) &&
		m_game->get_dialog_box_manager().m_give_item.action_type == 24)
	{
		if (cfg->get_equip_pos() != EquipPos::None)
		{
			{
				auto pkt = hb::net::make_common_request<hb::net::PacketRequestRepairQuote>(CommonType::ReqRepairItem);
				pkt.item_index = static_cast<uint8_t>(item_id);
				pkt.npc_object_id = static_cast<uint16_t>(m_game->get_dialog_box_manager().m_give_item.object_id);
				send_game_packet(pkt);
				inventory_manager::get().lock_for_reply(item_id);
			}
			return true;
		}
	}

	if (m_game->get_dialog_box_manager().is_enabled(DialogBoxId::Bank))
	{
		m_game->get_dialog_box_manager().get_dialog_box(DialogBoxId::Bank)->on_item_drop();
		return true;
	}
	else if (m_game->get_dialog_box_manager().is_enabled(DialogBoxId::SellList))
	{
		m_game->get_dialog_box_manager().get_dialog_box(DialogBoxId::SellList)->on_item_drop();
		return true;
	}
	else if (m_game->get_dialog_box_manager().is_enabled(DialogBoxId::ItemUpgrade))
	{
		m_game->get_dialog_box_manager().get_dialog_box(DialogBoxId::ItemUpgrade)->on_item_drop();
		return true;
	}

	// Handle consumable/depletable items and the map (the original DEF_ITEMTYPE_USE_PERM: sent at once like a scroll,
	// never locked); excludes the target sub-type, which uses pointing mode instead
	const bool is_map = cfg->get_item_type() == hb::shared::item::item_type::tool &&
		cfg->get_item_sub_type() == hb::shared::item::item_sub_type::map;
	if ((cfg->get_item_type() == hb::shared::item::item_type::consumable ||
		cfg->get_item_sub_type() == hb::shared::item::item_sub_type::ammo || is_map) &&
		cfg->get_item_sub_type() != hb::shared::item::item_sub_type::target)
	{
		if (!inventory_manager::get().check_item_operation_enabled(item_id)) return true;
		// within 100 ms of the last use's reply the server would drop a potion or scroll (d-076)
		if ((cfg->get_item_type() == hb::shared::item::item_type::consumable) && !m_game->on_game()->item_use_ready()) return true;

		// No recall scroll within 10 s of taking damage; the server refuses it too (HH-0275, H6). The recall scroll is
		// the Magic item with effect value 1, the case the server's use handler teleports for.
		if ((m_game->m_cur_time - m_game->m_damaged_time) < 10000)
		{
			if ((cfg->get_item_effect_type() == hb::shared::item::ItemEffectType::Magic) && (cfg->m_item_effect_value1 == 1))
			{
				std::string G_cTxt;
				G_cTxt = hb::client::tr("ui.inventory.scroll.damage_cooldown", {{"item_name", std::format("{}", itemInfo.name.c_str())}});
				add_event_list(G_cTxt.c_str(), 10);
				return true;
			}
		}

		{
			auto pkt = hb::net::make_common_request<hb::net::PacketRequestUseItem>(CommonType::ReqUseItem);
			pkt.item_index = static_cast<uint8_t>(item_id);
			pkt.target_x = 0;
			pkt.target_y = 0;
			pkt.dest_item_index = -1;
			send_game_packet(pkt);
		}

		if (cfg->get_item_type() == hb::shared::item::item_type::consumable)
		{
			inventory_manager::get().lock_item(item_id);
			m_game->on_game()->m_item_using_status = true;
		}
	}

	if (cfg->get_item_type() == hb::shared::item::item_type::tool && !is_map && cfg->get_item_sub_type() != hb::shared::item::item_sub_type::target && cfg->get_item_sub_type() != hb::shared::item::item_sub_type::crafting)
	{
		if (inventory_manager::get().is_item_on_hand())
		{
			add_event_list(hb::client::tr("ui.inventory.hands_occupied"), 10);
			return true;
		}
		if (m_game->on_game()->m_skill_using_status)
		{
			add_event_list(hb::client::tr("ui.inventory.manufacture.skill_active"), 10);
			return true;
		}
		if (player().m_item_list[item_id]->m_instance.cur_durability == 0)
		{
			add_event_list(hb::client::tr("ui.inventory.item_exhausted"), 10);
		}
		else
		{
			m_game->on_game()->m_is_get_pointing_mode = true;
			m_game->on_game()->m_point_command_type = item_id;
			std::string txt;
			txt = hb::client::tr("ui.inventory.item.choose_position", {{"item_name", std::format("{}", itemInfo.name.c_str())}});
			add_event_list(txt.c_str(), 10);
		}
	}

	if (cfg->get_item_sub_type() == hb::shared::item::item_sub_type::target)
	{
		if (inventory_manager::get().is_item_on_hand())
		{
			add_event_list(hb::client::tr("ui.inventory.hands_occupied"), 10);
			return true;
		}
		if (m_game->on_game()->m_skill_using_status)
		{
			add_event_list(hb::client::tr("ui.inventory.alchemy.skill_active"), 10);
			return true;
		}
		if (player().m_item_list[item_id]->m_instance.cur_durability == 0)
		{
			add_event_list(hb::client::tr("ui.inventory.item_exhausted"), 10);
		}
		else
		{
			m_game->on_game()->m_is_get_pointing_mode = true;
			m_game->on_game()->m_point_command_type = item_id;
			std::string txt;
			txt = hb::client::tr("ui.inventory.item.choose_target", {{"item_name", std::format("{}", itemInfo.name.c_str())}});
			add_event_list(txt.c_str(), 10);
		}
	}

	if (cfg->get_item_sub_type() == hb::shared::item::item_sub_type::crafting)
	{
		if (inventory_manager::get().is_item_on_hand())
		{
			add_event_list(hb::client::tr("ui.inventory.hands_occupied"), 10);
			return true;
		}
		if (m_game->on_game()->m_skill_using_status)
		{
			add_event_list(hb::client::tr("ui.inventory.manufacture.skill_active"), 10);
			return true;
		}
		if (player().m_item_list[item_id]->m_instance.cur_durability == 0)
		{
			add_event_list(hb::client::tr("ui.inventory.item_exhausted"), 10);
		}
		else
		{
			switch (player().m_item_list[item_id]->m_id_num)
			{
			case 227: // Alchemy Bowl
				if (player().m_skill_mastery[12] == 0)
					add_event_list(hb::client::tr("ui.inventory.alchemy.skill_required"), 10);
				else
				{
					enable_dialog_box(DialogBoxId::Manufacture, 1, 0, 0);
					add_event_list(hb::client::tr("ui.inventory.alchemy.started"), 10);
				}
				break;

			case 236: // Smith's Anvil
				if (player().m_skill_mastery[13] == 0)
					add_event_list(hb::client::tr("ui.inventory.manufacture.skill_required"), 10);
				else
				{
					enable_dialog_box(DialogBoxId::Manufacture, 3, 0, 0);
					add_event_list(hb::client::tr("ui.inventory.manufacture.started"), 10);
				}
				break;

			case 1107: // Crafting Vessel
				enable_dialog_box(DialogBoxId::Manufacture, 7, 0, 0);
				add_event_list(hb::client::tr("ui.inventory.crafting.started"), 10);
				break;

			case 868: // Slate UL
			case 869: // Slate LL
			case 870: // Slate UR
			case 871: // Slate LR
				enable_dialog_box(DialogBoxId::Slates, 1, 0, 0);
				break;
			}
		}
	}

	if (m_game->get_dialog_box_manager().is_enabled(DialogBoxId::Manufacture))
	{
		auto mfg_mode = m_game->get_dialog_box_manager().get_dialog_as<DialogBox_Manufacture>(DialogBoxId::Manufacture)->m_mode;
		if (mfg_mode == DialogBox_Manufacture::mode::alchemy_waiting || mfg_mode == DialogBox_Manufacture::mode::manufacture_waiting || mfg_mode == DialogBox_Manufacture::mode::crafting_waiting)
			m_game->get_dialog_box_manager().get_dialog_box(DialogBoxId::Manufacture)->on_item_drop();
	}

	if (cfg->get_item_type() == hb::shared::item::item_type::equipment)
	{
		CursorTarget::set_selection(SelectedObjectType::Item, static_cast<short>(item_id), 0, 0);
		m_game->get_dialog_box_manager().get_dialog_box(DialogBoxId::CharacterInfo)->on_item_drop();
		CursorTarget::clear_selection();
	}

	return true;
}

bool DialogBox_Inventory::on_enable(int type, int64_t v1, int v2, std::string_view string)
{
	if (hb::client::spectate::is_active()) hb::client::spectate::restore_bag_layout(m_game);
	return true;
}

PressResult DialogBox_Inventory::on_press()
{
	// A spectating GM may pick a bag item up to move it on this screen only (d-180); nothing is pointed at or used
	const bool spectating = hb::client::spectate::is_active();
	short mouse_x = static_cast<short>(hb::shared::input::get_mouse_x());
	short mouse_y = static_cast<short>(hb::shared::input::get_mouse_y());
	if (m_game->get_dialog_box_manager().is_enabled(DialogBoxId::ItemDropExternal)) return PressResult::Normal;
	if (m_game->get_dialog_box_manager().is_enabled(DialogBoxId::ItemDropConfirm)) return PressResult::Normal;

	short sX = m_x;
	short sY = m_y;

	for (int i = 0; i < hb::shared::limits::MaxItems; i++)
	{
		int item_id = m_game->m_item_order[hb::shared::limits::MaxItems - 1 - i];
		if (item_id == -1) continue;

		CItem* item = player().m_item_list[item_id].get();
		if (item == nullptr) continue;

		CItem* cfg = hb::client::get_item_config(m_game, item->m_id_num);
		if (inventory_manager::get().is_locked(item_id)) continue;
		if (m_game->m_is_item_equipped[item_id]) continue;

		const std::optional<hb::client::kit_point> place = pressed_place(*item, cfg, mouse_x, mouse_y);
		if (!place) continue;

		if (spectating) hb::client::spectate::note_bag_move(m_game);
		inventory_manager::get().set_item_order(0, item_id);

		bool handled_pointing = false;
		if (!spectating && m_game->on_game()->m_is_get_pointing_mode &&
			m_game->on_game()->m_point_command_type >= 0 &&
			m_game->on_game()->m_point_command_type < 100 &&
			player().m_item_list[m_game->on_game()->m_point_command_type] != nullptr &&
			m_game->on_game()->m_point_command_type != item_id)
		{
			CItem* point_cfg = hb::client::get_item_config(m_game, player().m_item_list[m_game->on_game()->m_point_command_type]->m_id_num);
			if (point_cfg != nullptr &&
				point_cfg->get_item_sub_type() == hb::shared::item::item_sub_type::target)
			{
				hb::client::point_command_handler(m_game, 0, 0, item_id);
				m_game->on_game()->m_is_get_pointing_mode = false;
				handled_pointing = true;
			}
		}
		if (!handled_pointing)
		{
			CursorTarget::set_selection(SelectedObjectType::Item, item_id,
				mouse_x - sX - place->x, mouse_y - sY - place->y);
		}
		return PressResult::ItemSelected;
	}

	return PressResult::Normal;
}

bool DialogBox_Inventory::on_item_drop()
{
	// A spectating GM moves the watched player's bag items on this screen only: no packet, never an equipped item (d-180)
	const bool spectating = hb::client::spectate::is_active();
	short mouse_x = static_cast<short>(hb::shared::input::get_mouse_x());
	short mouse_y = static_cast<short>(hb::shared::input::get_mouse_y());
	if (player().m_Controller.get_command() < 0) return false;

	int selected_id = CursorTarget::get_selected_id();
	if (selected_id < 0 || selected_id >= hb::shared::limits::MaxItems) return false;
	if (player().m_item_list[selected_id] == nullptr) return false;
	if (spectating && m_game->m_is_item_equipped[selected_id]) return false;

	// Can't move equipped items while using a skill
	if (m_game->on_game()->m_skill_using_status && m_game->m_is_item_equipped[selected_id])
	{
		add_event_list(hb::client::tr("ui.inventory.unequip.skill_active"), 10);
		return false;
	}
	if (inventory_manager::get().warn_if_locked(selected_id)) return false;

	short sX = m_x;
	short sY = m_y;
	short dX = mouse_x - sX - ITEM_OFFSET_X - CursorTarget::get_drag_dist_x();
	short dY = mouse_y - sY - ITEM_OFFSET_Y - CursorTarget::get_drag_dist_y();

	// Put back where its picture was: the stored position stays, though the picture may be drawn off it
	const CItem& dropped = *player().m_item_list[selected_id];
	hb::client::kit_point place;
	if (const CItem* dropped_cfg = hb::client::get_item_config(m_game, dropped.m_id_num))
		place = item_place(dropped, *dropped_cfg);
	else
	{
		const hb::client::kit_rect box = unknown_item_box(dropped);
		place = {box.x, box.y};
	}
	if (dX + ITEM_OFFSET_X == place.x && dY + ITEM_OFFSET_Y == place.y)
	{
		dX = dropped.m_x;
		dY = dropped.m_y;
	}

	dX = static_cast<short>(std::clamp<int>(dX, hb::shared::limits::InventoryPosMinX, hb::shared::limits::InventoryPosMaxX));
	dY = static_cast<short>(std::clamp<int>(dY, hb::shared::limits::InventoryPosMinY, hb::shared::limits::InventoryPosMaxY));

	// Places the item; the server hears of it only when it is the GM's own bag
	const auto place_item = [&](int item_id)
	{
		player().m_item_list[item_id]->m_x = dX;
		player().m_item_list[item_id]->m_y = dY;
		if (spectating) return;
		hb::net::PacketRequestSetItemPos req{};
		req.header.msg_id = MsgId::RequestSetItemPos;
		req.header.msg_type = 0;
		req.dir = static_cast<uint8_t>(item_id);
		req.x = static_cast<int16_t>(dX);
		req.y = static_cast<int16_t>(dY);
		send_game_packet(req, false);
	};

	if (hb::shared::input::is_shift_down())
	{
		player().m_item_list[selected_id]->m_x = dX;
		player().m_item_list[selected_id]->m_y = dY;
		for (int i = 0; i < hb::shared::limits::MaxItems; i++)
		{
			const int item_id = m_game->m_item_order[hb::shared::limits::MaxItems - 1 - i];
			if ((item_id != -1) && (player().m_item_list[item_id] != nullptr) &&
				(player().m_item_list[item_id]->m_id_num == player().m_item_list[selected_id]->m_id_num))
				place_item(item_id);
		}
	}
	else
		place_item(selected_id);

	// If item was equipped, unequip it — server will send Notify::ItemReleased with message + sound
	if (m_game->m_is_item_equipped[selected_id] && !inventory_manager::get().take_off_item(selected_id)) return false;

	return true;
}
