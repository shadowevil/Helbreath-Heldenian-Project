#include "dialog_box_shop.h"
#include "game.h"
#include "client_items.h"
#include "dialog_text_styles.h"
#include "panel_kit.h"
#include "event_list_manager.h"
#include "packet_send_helpers.h"

#include "shop_manager.h"
#include "inventory_manager.h"
#include "item_name_formatter.h"
#include "item_sprite_metadata.h"
#include "input.h"
#include "localization.h"
#include <algorithm>
#include <string_view>
#include <string>
#include <format>
#include "game_fonts.h"
#include "text_lib_ext.h"
#include "audio_manager.h"
#include "balance_constants.h"

using namespace hb::shared::net;
using namespace hb::shared::item;
using namespace hb::client::sprite_id;

/// <summary>An item field's name style.</summary>
/// <tags>shop dialog, field label</tags>
static hb::shared::text::TextStyle field_style()
{
	return hb::client::dialog_text::style(hb::client::dialog_text::role::label)
		.with_weight(hb::shared::text::font_weight::semi_bold);
}

// The item page's columns: the names at 90 ("Speed(Min.~Max.)" at speed_name_x) end 2 px left of the values
constexpr int speed_name_x = 30;
constexpr int value_x = 148;
// The quantity's name ends 2 px left of its first digit
constexpr int quantity_x = 141;
constexpr int quantity_step = 14;

DialogBox_Shop::DialogBox_Shop(CGame* game)
    : IDialogBox(DialogBoxId::SaleMenu, game)
{
    set_default_rect(70 , 50 , 258, 339);
}

void DialogBox_Shop::on_draw()
{
	short mouse_x = static_cast<short>(hb::shared::input::get_mouse_x());
	short mouse_y = static_cast<short>(hb::shared::input::get_mouse_y());
	short z = static_cast<short>(hb::shared::input::get_mouse_wheel_delta());
	char lb = hb::shared::input::is_mouse_button_down(hb::shared::input::MouseButton::Left) ? 1 : 0;
    short sX = m_x;
    short sY = m_y;

    draw_tall_frame(tall_frame::rivet, sX, sY, 11, tall_panel::scrollbar);   // "Item for Sale"

    switch (m_mode) {
    case 0:
        draw_item_list(sX, sY);
        break;
    default:
        draw_item_details(sX, sY, mouse_x, mouse_y, z);
        break;
    }
}

void DialogBox_Shop::draw_item_list(short sX, short sY)
{
	short mouse_x = static_cast<short>(hb::shared::input::get_mouse_x());
	short mouse_y = static_cast<short>(hb::shared::input::get_mouse_y());
	short z = static_cast<short>(hb::shared::input::get_mouse_wheel_delta());
	char lb = hb::shared::input::is_mouse_button_down(hb::shared::input::MouseButton::Left) ? 1 : 0;
    int total_lines = 0;
    double d1, d2, d3;
    std::string temp;
    int cost, discount_cost, discount_ratio;
    double tmp1, tmp2, tmp3;

    for (int i = 0; i < game_limits::max_menu_items; i++)
        if (shop_manager::get().get_item_list()[i] != 0) total_lines++;

    if (total_lines > 13) {
        d1 = static_cast<double>(m_scroll_offset);
        d2 = static_cast<double>(total_lines - 13);
        draw_tall_scrollbar(sX, sY, static_cast<float>(d1 / d2));
    }

    if (lb != 0 && total_lines > 13) {
        if ((m_game->get_dialog_box_manager().get_top_id() == DialogBoxId::SaleMenu)) {
            if ((mouse_x >= sX + 235) && (mouse_x <= sX + 260) && (mouse_y >= sY + 10) && (mouse_y <= sY + 330)) {
                d1 = static_cast<double>(mouse_y - (sY + 35));
                d2 = static_cast<double>(total_lines - 13);
                d3 = (d1 * d2) / 274.0f;
                m_scroll_offset = static_cast<int>(d3 + 0.5);
            }
        }
    }
    else m_is_scroll_selected = false;

    if (m_game->get_dialog_box_manager().get_top_id() == DialogBoxId::SaleMenu && z != 0) {
        m_scroll_offset = m_scroll_offset - z / 60;

    }

    if (total_lines > 13 && m_scroll_offset > total_lines - 13)
        m_scroll_offset = total_lines - 13;
    if (m_scroll_offset < 0 || total_lines < 13)
        m_scroll_offset = 0;

    hb::shared::text::draw_text_aligned(GameFont::Default, sX + 22, sY + 45, (sX + 165) - (sX + 22), 15, hb::client::tr("ui.shop.item_column"), hb::client::dialog_text::style(hb::client::dialog_text::role::value), hb::shared::text::Align::TopCenter); // "ITEM"
    hb::shared::text::draw_text_aligned(GameFont::Default, sX + 153, sY + 45, (sX + 250) - (sX + 153), 15, hb::client::tr("ui.shop.price_column"), hb::client::dialog_text::style(hb::client::dialog_text::role::value), hb::shared::text::Align::TopCenter);

    for (int i = 0; i < 13; i++)
        if (((i + m_scroll_offset) < game_limits::max_menu_items) &&
            (shop_manager::get().get_item_list()[i + m_scroll_offset] != 0)) {
            auto itemInfo = item_name_formatter::get().format(shop_manager::get().get_item_list()[i + m_scroll_offset].get());
            if ((mouse_x >= sX + 20) && (mouse_x <= sX + 220) && (mouse_y >= sY + i * 18 + 65) && (mouse_y <= sY + i * 18 + 79)) {
                put_aligned_string(sX + 10, sX + 190, sY + i * 18 + 65, itemInfo.name, hb::client::dialog_text::role::selected);
            }
            else put_aligned_string(sX + 10, sX + 190, sY + i * 18 + 65, itemInfo.name, hb::client::dialog_text::role::body);
        }

    for (int i = 0; i < 13; i++)
        if (((i + m_scroll_offset) < game_limits::max_menu_items) &&
            (shop_manager::get().get_item_list()[i + m_scroll_offset] != 0)) {
            discount_ratio = ((player().m_charisma - 10) / 4);
            tmp1 = static_cast<double>(discount_ratio);
            tmp2 = tmp1 / 100.0f;
            tmp1 = static_cast<double>(shop_manager::get().get_item_list()[i + m_scroll_offset]->m_sell_price);
            tmp3 = tmp1 * tmp2;
            discount_cost = static_cast<int>(tmp3);
            cost = static_cast<int>(shop_manager::get().get_item_list()[i + m_scroll_offset]->m_sell_price * ((100 + m_game->m_discount) / 100.));
            cost = cost - discount_cost;

            if (cost < static_cast<int>(shop_manager::get().get_item_list()[i + m_scroll_offset]->m_sell_price / 2))
                cost = static_cast<int>(shop_manager::get().get_item_list()[i + m_scroll_offset]->m_sell_price / 2) - 1;

            temp = std::format("{:6}", cost);
            if ((mouse_x >= sX + 20) && (mouse_x <= sX + 220) && (mouse_y >= sY + i * 18 + 65) && (mouse_y <= sY + i * 18 + 79))
                put_aligned_string(sX + 148, sX + 260, sY + i * 18 + 65, temp, hb::client::dialog_text::role::selected);
            else put_aligned_string(sX + 148, sX + 260, sY + i * 18 + 65, temp, hb::client::dialog_text::role::body);
        }
}

int DialogBox_Shop::calculate_discounted_price(int item_index)
{
    int discount_ratio = ((player().m_charisma - 10) / 4);
    double tmp1 = static_cast<double>(discount_ratio);
    double tmp2 = tmp1 / 100.0f;
    tmp1 = static_cast<double>(shop_manager::get().get_item_list()[item_index]->m_sell_price);
    double tmp3 = tmp1 * tmp2;
    int discount_cost = static_cast<int>(tmp3);
    int cost = static_cast<int>(shop_manager::get().get_item_list()[item_index]->m_sell_price * ((100 + m_game->m_discount) / 100.));
    cost = cost - discount_cost;

    if (cost < static_cast<int>(shop_manager::get().get_item_list()[item_index]->m_sell_price / 2))
        cost = static_cast<int>(shop_manager::get().get_item_list()[item_index]->m_sell_price / 2) - 1;

    return cost;
}

void DialogBox_Shop::draw_item_details(short sX, short sY, short mouse_x, short mouse_y, short z)
{
    uint32_t time = m_game->m_cur_time;
    int item_index = m_mode - 1;
    bool flag_stat_low = false;
    bool flag_red_shown = false;

    auto shop_draw = hb::client::get_item_draw(m_game, shop_manager::get().get_item_list()[item_index]->m_display_id, item_atlas::pack, shop_manager::get().get_item_list()[item_index]->sprite_is_female());
    shop_draw.sprite->draw(sX + 62 + 30 - 35, sY + 84 + 30 - 10, shop_draw.frame);

    auto itemInfo2 = item_name_formatter::get().format(shop_manager::get().get_item_list()[item_index].get());

    put_aligned_string(sX + 25, sX + 240, sY + 50, itemInfo2.name, hb::client::dialog_text::role::value);

    hb::shared::text::draw_text(GameFont::Default, sX + 90, sY + 78 + 30 - 10, hb::client::tr("ui.shop.price"), field_style());
    hb::shared::text::draw_text(GameFont::Default, sX + 90, sY + 93 + 30 - 10, hb::client::tr("ui.shop.weight"), field_style());

    int cost = calculate_discounted_price(item_index);
    auto shopPrice = hb::client::tr("ui.shop.price_value", {{"gold", std::format("{}", cost)}});
    put_string(sX + value_x, sY + 98, shopPrice, hb::client::dialog_text::role::label);

    float weight = CItem::weight_to_stones(shop_manager::get().get_item_list()[item_index]->m_weight);
    auto shopWeight = hb::client::tr("ui.shop.weight_value", {{"weight", std::format("{:.2f}", weight)}});
    put_string(sX + value_x, sY + 113, shopWeight, hb::client::dialog_text::role::label);

    switch (shop_manager::get().get_item_list()[item_index]->get_equip_pos()) {
    case EquipPos::RightHand:
    case EquipPos::TwoHand:
        draw_weapon_stats(sX, sY, item_index, flag_red_shown);
        break;

    case EquipPos::LeftHand:
        draw_shield_stats(sX, sY, item_index, flag_red_shown);
        break;

    case EquipPos::Head:
    case EquipPos::Body:
    case EquipPos::Boots:
    case EquipPos::Arms:
    case EquipPos::Leggings:
        draw_armor_stats(sX, sY, item_index, flag_stat_low, flag_red_shown);
        break;

    case EquipPos::None:
        break;
    }

    // Consumable restore display
    auto* shop_item = shop_manager::get().get_item_list()[item_index].get();
    auto shop_effect = shop_item->get_item_effect_type();
    if (is_consumable_effect_type(shop_effect))
    {
        auto range = parse_dice(shop_item->m_item_effect_value1, shop_item->m_item_effect_value2, shop_item->m_item_effect_value3);
        std::string restoreStr;
        if (shop_effect == ItemEffectType::HP)
            restoreStr = hb::client::tr("ui.item.tooltip.restores_hp",
                {{"minimum", std::format("{}", range.min)},
                 {"maximum", std::format("{}", range.max)}});
        else if (shop_effect == ItemEffectType::MP)
            restoreStr = hb::client::tr("ui.item.tooltip.restores_mp",
                {{"minimum", std::format("{}", range.min)},
                 {"maximum", std::format("{}", range.max)}});
        else if (shop_effect == ItemEffectType::SP)
            restoreStr = hb::client::tr("ui.item.tooltip.restores_sp",
                {{"minimum", std::format("{}", range.min)},
                 {"maximum", std::format("{}", range.max)}});
        else
            restoreStr = hb::client::tr("ui.item.tooltip.restores_hunger",
                {{"minimum", std::format("{}", range.min)},
                 {"maximum", std::format("{}", range.max)}});
        put_string(sX + 40, sY + 145, restoreStr, hb::client::dialog_text::role::label);
    }

    draw_level_requirement(sX, sY, item_index, flag_red_shown);
    draw_quantity_selector(sX, sY, mouse_x, mouse_y, z);

    if (mouse_in(btn_buy))
        hb::client::draw_text_button(m_game, sX + ui_layout::left_btn_x, sY + ui_layout::btn_y, 31);
    else hb::client::draw_text_button(m_game, sX + ui_layout::left_btn_x, sY + ui_layout::btn_y, 30);

    if (mouse_in(btn_cancel))
        hb::client::draw_text_button(m_game, sX + ui_layout::right_btn_x, sY + ui_layout::btn_y, 17);
    else hb::client::draw_text_button(m_game, sX + ui_layout::right_btn_x, sY + ui_layout::btn_y, 16);
}

void DialogBox_Shop::draw_weapon_stats(short sX, short sY, int item_index, bool& flag_red_shown)
{
    int temp;

    hb::shared::text::draw_text(GameFont::Default, sX + 90, sY + 145, hb::client::tr("ui.shop.damage"), field_style());
    hb::shared::text::draw_text(GameFont::Default, sX + speed_name_x, sY + 160, hb::client::tr("ui.shop.speed"), field_style());

    auto range = shop_manager::get().get_item_list()[item_index]->get_damage_range();
    auto damage_str = hb::client::tr("ui.shop.damage_range", {{"minimum", std::format("{}", range.min)}, {"maximum", std::format("{}", range.max)}});
    put_string(sX + value_x, sY + 145, damage_str, hb::client::dialog_text::role::label);

    int str_divisor = hb::shared::balance::swing_str_divisor;
    temp = CItem::required_strength(shop_manager::get().get_item_list()[item_index]->m_weight);
    const auto swing_speed = shop_manager::get().get_item_list()[item_index]->m_swing_speed;
    const auto temp_buf = hb::client::tr("ui.shop.speed_range", {
        {"speed", std::to_string(static_cast<int>(swing_speed))},
        {"minimum", std::to_string(temp)},
        {"maximum", std::format("{}", swing_speed * str_divisor)},
    });
    put_string(sX + value_x, sY + 160, temp_buf, hb::client::dialog_text::role::label);

    if (CItem::required_strength(shop_manager::get().get_item_list()[item_index]->m_weight) > player().m_str + player().m_angelic_str) {
        auto strWarn = hb::client::tr("ui.shop.minimum_strength_warning", {{"strength", std::format("{}", CItem::required_strength(shop_manager::get().get_item_list()[item_index]->m_weight))}});
        put_wrapped_string(sX + 25, sX + 240, sY + 258, strWarn, hb::client::dialog_text::role::warning);
        flag_red_shown = true;
    }
}

void DialogBox_Shop::draw_shield_stats(short sX, short sY, int item_index, bool& flag_red_shown)
{
    hb::shared::text::draw_text(GameFont::Default, sX + 90, sY + 145, hb::client::tr("ui.shop.defence"), field_style());
    const std::string temp = hb::client::tr("ui.shop.defence_percent", {{"percent", std::format("{}", shop_manager::get().get_item_list()[item_index]->m_item_effect_value1)}});
    put_string(sX + value_x, sY + 145, temp, hb::client::dialog_text::role::label);

    if (CItem::required_strength(shop_manager::get().get_item_list()[item_index]->m_weight) > player().m_str + player().m_angelic_str) {
        auto strWarn = hb::client::tr("ui.shop.minimum_strength_warning", {{"strength", std::format("{}", CItem::required_strength(shop_manager::get().get_item_list()[item_index]->m_weight))}});
        put_wrapped_string(sX + 25, sX + 240, sY + 258, strWarn, hb::client::dialog_text::role::warning);
        flag_red_shown = true;
    }
}

void DialogBox_Shop::draw_armor_stats(short sX, short sY, int item_index, bool& flag_stat_low, bool& flag_red_shown)
{
    hb::shared::text::draw_text(GameFont::Default, sX + 90, sY + 145, hb::client::tr("ui.shop.defence"), field_style());
    const std::string temp = hb::client::tr("ui.shop.defence_percent", {{"percent", std::format("{}", shop_manager::get().get_item_list()[item_index]->m_item_effect_value1)}});
    put_string(sX + value_x, sY + 145, temp, hb::client::dialog_text::role::label);
    flag_stat_low = false;

    std::string statReq;
    switch (shop_manager::get().get_item_list()[item_index]->m_item_effect_value4) {
    case 10://"Available for above Str %d"
        statReq = hb::client::tr("ui.shop.strength_requirement", {{"strength", std::format("{}", shop_manager::get().get_item_list()[item_index]->m_item_effect_value5)}});
        if (player().m_str >= shop_manager::get().get_item_list()[item_index]->m_item_effect_value5) {
            put_aligned_string(sX + 25, sX + 240, sY + 160, statReq, hb::client::dialog_text::role::label);
        }
        else {
            put_aligned_string(sX + 25, sX + 240, sY + 160, statReq, hb::client::dialog_text::role::warning);
            flag_stat_low = true;
        }
        break;
    case 11: // "Available for above Dex %d"
        statReq = hb::client::tr("ui.shop.dexterity_requirement", {{"dexterity", std::format("{}", shop_manager::get().get_item_list()[item_index]->m_item_effect_value5)}});
        if (player().m_dex >= shop_manager::get().get_item_list()[item_index]->m_item_effect_value5) {
            put_aligned_string(sX + 25, sX + 240, sY + 160, statReq, hb::client::dialog_text::role::label);
        }
        else {
            put_aligned_string(sX + 25, sX + 240, sY + 160, statReq, hb::client::dialog_text::role::warning);
            flag_stat_low = true;
        }
        break;
    case 12: // "Available for above Vit %d"
        statReq = hb::client::tr("ui.shop.vitality_requirement", {{"vitality", std::format("{}", shop_manager::get().get_item_list()[item_index]->m_item_effect_value5)}});
        if (player().m_vit >= shop_manager::get().get_item_list()[item_index]->m_item_effect_value5) {
            put_aligned_string(sX + 25, sX + 240, sY + 160, statReq, hb::client::dialog_text::role::label);
        }
        else {
            put_aligned_string(sX + 25, sX + 240, sY + 160, statReq, hb::client::dialog_text::role::warning);
            flag_stat_low = true;
        }
        break;
    case 13: // "Available for above Int %d"
        statReq = hb::client::tr("ui.shop.intelligence_requirement", {{"intelligence", std::format("{}", shop_manager::get().get_item_list()[item_index]->m_item_effect_value5)}});
        if (player().m_int >= shop_manager::get().get_item_list()[item_index]->m_item_effect_value5) {
            put_aligned_string(sX + 25, sX + 240, sY + 160, statReq, hb::client::dialog_text::role::label);
        }
        else {
            put_aligned_string(sX + 25, sX + 240, sY + 160, statReq, hb::client::dialog_text::role::warning);
            flag_stat_low = true;
        }
        break;
    case 14: // "Available for above Mag %d"
        statReq = hb::client::tr("ui.shop.magic_requirement", {{"magic", std::format("{}", shop_manager::get().get_item_list()[item_index]->m_item_effect_value5)}});
        if (player().m_mag >= shop_manager::get().get_item_list()[item_index]->m_item_effect_value5) {
            put_aligned_string(sX + 25, sX + 240, sY + 160, statReq, hb::client::dialog_text::role::label);
        }
        else {
            put_aligned_string(sX + 25, sX + 240, sY + 160, statReq, hb::client::dialog_text::role::warning);
            flag_stat_low = true;
        }
        break;
    case 15: // "Available for above Chr %d"
        statReq = hb::client::tr("ui.shop.charisma_requirement", {{"charisma", std::format("{}", shop_manager::get().get_item_list()[item_index]->m_item_effect_value5)}});
        if (player().m_charisma >= shop_manager::get().get_item_list()[item_index]->m_item_effect_value5) {
            put_aligned_string(sX + 25, sX + 240, sY + 160, statReq, hb::client::dialog_text::role::label);
        }
        else {
            put_aligned_string(sX + 25, sX + 240, sY + 160, statReq, hb::client::dialog_text::role::warning);
            flag_stat_low = true;
        }
        break;
    default:
        break;
    }

    // One warning at a time, two rows at y 258 and 273, clear of the buttons at 292
    if (CItem::required_strength(shop_manager::get().get_item_list()[item_index]->m_weight) > player().m_str + player().m_angelic_str) {
        auto strWarn2 = hb::client::tr("ui.shop.minimum_strength_warning", {{"strength", std::format("{}", CItem::required_strength(shop_manager::get().get_item_list()[item_index]->m_weight))}});
        put_wrapped_string(sX + 25, sX + 240, sY + 258, strWarn2, hb::client::dialog_text::role::warning);
        flag_red_shown = true;
    }
    else if (flag_stat_low == true) {
        put_wrapped_string(sX + 25, sX + 240, sY + 258, hb::client::tr("ui.shop.stat_too_low"), hb::client::dialog_text::role::warning);
        flag_red_shown = true;
    }
    else if ((shop_manager::get().get_item_list()[item_index]->m_gender_requirement == 1)
        && (player().m_player_type > 3)) {
        hb::shared::text::draw_text_aligned(GameFont::Default, sX + 25, sY + 258, (sX + 240) - (sX + 25), 15, hb::client::tr("ui.shop.male_only"), hb::client::dialog_text::style(hb::client::dialog_text::role::warning), hb::shared::text::Align::TopCenter);
        flag_red_shown = true;
    }
    else if ((shop_manager::get().get_item_list()[item_index]->m_gender_requirement == 2)
        && (player().m_player_type <= 3)) {
        hb::shared::text::draw_text_aligned(GameFont::Default, sX + 25, sY + 258, (sX + 240) - (sX + 25), 15, hb::client::tr("ui.shop.female_only"), hb::client::dialog_text::style(hb::client::dialog_text::role::warning), hb::shared::text::Align::TopCenter);
        flag_red_shown = true;
    }
}

void DialogBox_Shop::draw_level_requirement(short sX, short sY, int item_index, bool& flag_red_shown)
{
    if (shop_manager::get().get_item_list()[item_index]->m_level_requirement != 0) {
        if (player().m_level >= shop_manager::get().get_item_list()[item_index]->m_level_requirement) {
            hb::shared::text::draw_text(GameFont::Default, sX + 90, sY + 190, hb::client::tr("ui.shop.level"), field_style());
            auto lvlReq = hb::client::tr("ui.shop.level_requirement", {{"level", std::format("{}", shop_manager::get().get_item_list()[item_index]->m_level_requirement)}});
            put_string(sX + value_x, sY + 190, lvlReq, hb::client::dialog_text::role::label);
        }
        else {
            hb::shared::text::draw_text(GameFont::Default, sX + 90, sY + 190, hb::client::tr("ui.shop.level"), field_style());
            auto lvlReq = hb::client::tr("ui.shop.level_requirement", {{"level", std::format("{}", shop_manager::get().get_item_list()[item_index]->m_level_requirement)}});
            put_string(sX + value_x, sY + 190, lvlReq, hb::client::dialog_text::role::warning);
            if (flag_red_shown == false) {
                put_wrapped_string(sX + 25, sX + 240, sY + 258, hb::client::tr("ui.shop.level_too_low"), hb::client::dialog_text::role::warning);
                flag_red_shown = true;
            }
        }
    }
}

/// <summary>Pack slots without an item.</summary>
/// <tags>shop, quantity, inventory</tags>
static int free_slots()
{
	return hb::shared::limits::MaxItems - inventory_manager::get().get_total_item_count();
}

int DialogBox_Shop::get_max_quantity() const
{
	return std::max(1, free_slots());
}

void DialogBox_Shop::draw_quantity_selector(short sX, short sY, short mouse_x, short mouse_y, short z)
{
    int max_qty = get_max_quantity();

    // The kit's square + / - at the old frames' places (their placement offset is -6, -5)
    const hb::client::panel_kit& kit = m_game->get_panel_kit();
    constexpr int offset_x = -6;
    constexpr int offset_y = -5;
    constexpr int button_x[] = {quantity_x - 9, quantity_x - 9 + quantity_step, quantity_x - 9 + 2 * quantity_step,
        quantity_x - 9 + 3 * quantity_step};

    for (int x : button_x)
    {
        kit.piece("btn_sq_plus", sX + x + offset_x, sY + 219 + offset_y);
    }

    hb::shared::text::draw_text(GameFont::Default, sX + 80, sY + 227, hb::client::tr("ui.shop.quantity"), field_style());

    if (m_game->get_dialog_box_manager().get_top_id() == DialogBoxId::SaleMenu && z != 0) {
        m_quantity = m_quantity + z / 60;
    }

    if (m_quantity > max_qty)
        m_quantity = max_qty;
    if (m_quantity < 1)
        m_quantity = 1;

    const std::string temp = std::format("{:04}", m_quantity);
    for (int i = 0; i < 4; i++)
    {
        const std::string_view digit = std::string_view(temp).substr(i, 1);
        hb::shared::text::draw_text(GameFont::Default, sX + quantity_x + quantity_step * i, sY + 227, digit, hb::client::dialog_text::style(hb::client::dialog_text::role::label));
    }

    for (int x : button_x)
    {
        kit.piece("btn_sq_minus", sX + x + offset_x, sY + 244 + offset_y);
    }
}

bool DialogBox_Shop::on_click()
{
	short mouse_x = static_cast<short>(hb::shared::input::get_mouse_x());
	short mouse_y = static_cast<short>(hb::shared::input::get_mouse_y());
    short sX = m_x;
    short sY = m_y;

    switch (m_mode) {
    case 0:
        return on_click_item_list(sX, sY);
    default:
        return on_click_item_details(sX, sY);
    }
    return false;
}

bool DialogBox_Shop::on_click_item_list(short sX, short sY)
{
	short mouse_x = static_cast<short>(hb::shared::input::get_mouse_x());
	short mouse_y = static_cast<short>(hb::shared::input::get_mouse_y());
    for (int i = 0; i < 13; i++)
        if ((mouse_x >= sX + 20) && (mouse_x <= sX + 220) && (mouse_y >= sY + i * 18 + 65) && (mouse_y <= sY + i * 18 + 79)) {
            if (free_slots() <= 0) {
                event_list_manager::get().add_event(hb::client::tr("ui.shop.bag_full"), 10);//"You cannot buy anything because your bag is full."
                return true;
            }

            audio_manager::get().play_game_sound(sound_type::effect, 14, 5);
            if (shop_manager::get().get_item_list()[m_scroll_offset + i] != 0)
                m_mode = m_scroll_offset + i + 1;
            return true;
        }
    return false;
}

bool DialogBox_Shop::on_click_item_details(short sX, short sY)
{
    int max_qty = get_max_quantity();

    if (mouse_in(btn_qty_up_1000)) {
        m_quantity += 1000;
        if (m_quantity > max_qty) m_quantity = max_qty;
        return true;
    }

    if (mouse_in(btn_qty_down_1000)) {
        m_quantity -= 1000;
        if (m_quantity < 1) m_quantity = 1;
        return true;
    }

    if (mouse_in(btn_qty_up_100)) {
        m_quantity += 100;
        if (m_quantity > max_qty) m_quantity = max_qty;
        return true;
    }

    if (mouse_in(btn_qty_down_100)) {
        m_quantity -= 100;
        if (m_quantity < 1) m_quantity = 1;
        return true;
    }

    if (mouse_in(btn_qty_up_10)) {
        m_quantity += 10;
        if (m_quantity > max_qty) m_quantity = max_qty;
        return true;
    }

    if (mouse_in(btn_qty_down_10)) {
        m_quantity -= 10;
        if (m_quantity < 1) m_quantity = 1;
        return true;
    }

    if (mouse_in(btn_qty_up_1)) {
        m_quantity++;
        if (m_quantity > max_qty) m_quantity = max_qty;
        return true;
    }

    if (mouse_in(btn_qty_down_1)) {
        m_quantity--;
        if (m_quantity < 1) m_quantity = 1;
        return true;
    }

    if (mouse_in(btn_buy)) {
        if (free_slots() < m_quantity) {
            event_list_manager::get().add_event(hb::client::tr("ui.shop.bag_full"), 10);//"ou cannot buy anything because your bag is full."
        }
        else {
            CItem* shop_item = shop_manager::get().get_item_list()[m_mode - 1].get();
            int item_id = shop_item->m_id_num;
            {
            	auto pkt = hb::net::make_common_request<hb::net::PacketRequestPurchaseItem>(CommonType::ReqPurchaseItem);
            	pkt.item_id = static_cast<int16_t>(item_id);
            	pkt.quantity = m_quantity;
            	pkt.made_plus = static_cast<uint8_t>(shop_item->m_instance.made_plus());
            	pkt.npc_object_id = static_cast<uint16_t>(m_game->get_dialog_box_manager().m_give_item.object_id);
            	m_game->send_game_packet(pkt);
            }
        }
        m_mode = 0;
        m_quantity = 1;
        audio_manager::get().play_game_sound(sound_type::effect, 14, 5);
        return true;
    }

    if (mouse_in(btn_cancel)) {
        m_mode = 0;
        m_quantity = 1;
        audio_manager::get().play_game_sound(sound_type::effect, 14, 5);
        return true;
    }

    return false;
}

PressResult DialogBox_Shop::on_press()
{
    // Only claim scroll in item list mode (mode == 0)
    if (m_mode == 0)
    {
        if (mouse_in(area_scroll))
        {
            return PressResult::ScrollClaimed;
        }
    }

    return PressResult::Normal;
}

bool DialogBox_Shop::on_enable(int type, int64_t v1, int v2, std::string_view string)
{
	if (is_enabled()) return true;
	switch (type) {
	case 0:
		break;
	default:
		if (shop_manager::get().has_items()) {
			m_npc_id = type;
			m_mode = 0;
			m_scroll_offset = 0;
			m_items_loaded = true;
			m_quantity = 1;
		} else {
			shop_manager::get().set_pending_npc_config_id(type);
			shop_manager::get().request_shop_menu(type);
		}
		break;
	}
	return true;
}

bool DialogBox_Shop::on_disable()
{
	shop_manager::get().clear_items();
	auto& give = m_game->get_dialog_box_manager().m_give_item;
	give.action_type = 0;
	give.object_id = 0;
	give.target_x = 0;
	give.target_y = 0;
	return true;
}
