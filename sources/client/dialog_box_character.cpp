#include "dialog_box_character.h"
#include "config_manager.h"
#include "cursor_target.h"
#include "game.h"
#include "number_format.h"
#include "client_items.h"
#include "local_cache_manager.h"
#include "config_sync.h"
#include "player.h"
#include "game_fonts.h"
#include "packet_send_helpers.h"
#include "text_lib_ext.h"

#include "inventory_manager.h"
#include "item_name_formatter.h"
#include "item_sprite_metadata.h"
#include "lan_eng.h"
#include "shared_calculations.h"
#include "balance_constants.h"
#include <algorithm>
#include <format>
#include <string>
#include <iterator>
#include "input.h"
#include "audio_manager.h"

using namespace hb::shared::net;
using namespace hb::shared::item;

using hb::shared::item::EquipPos;
using namespace hb::client::sprite_id;

// Margin (in pixels) added around item sprites to make small items easier to click.
// Checks if any opaque pixel exists within this distance of the cursor.
constexpr int item_hit_margin = 8;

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

// draw order: first entry drawn first (bottom layer), last entry drawn last (top layer).
// Collision checks iterate in reverse so topmost-drawn item has highest click priority.
static constexpr EquipSlotLayout MaleEquipSlots[] = {
	{ EquipPos::Back,        41,  137 },
	{ EquipPos::Leggings,      171,  290 },
	{ EquipPos::Arms,       171,  290 },
	{ EquipPos::Boots,   171,  290 },
	{ EquipPos::Body,       171,  290 },
	{ EquipPos::FullBody,   171,  290 },
	{ EquipPos::LeftHand,    90,  170 },
	{ EquipPos::RightHand,   57,  186 },
	{ EquipPos::TwoHand,     57,  186 },
	{ EquipPos::Neck,        35,  120 },
	{ EquipPos::RightFinger, 32,  193 },
	{ EquipPos::LeftFinger,  92,  174 },
	{ EquipPos::Head,        72,  135 },
};

static constexpr EquipSlotLayout FemaleEquipSlots[] = {
	{ EquipPos::Back,        45,  143 },
	{ EquipPos::Leggings,      171,  290 },
	{ EquipPos::Arms,       171,  290 },
	{ EquipPos::Boots,   171,  290 },
	{ EquipPos::Body,       171,  290 },
	{ EquipPos::FullBody,   171,  290 },
	{ EquipPos::LeftHand,    84,  175 },
	{ EquipPos::RightHand,   60,  191 },
	{ EquipPos::TwoHand,     60,  191 },
	{ EquipPos::Neck,        35,  120 },
	{ EquipPos::RightFinger, 32,  193 },
	{ EquipPos::LeftFinger,  92,  174 },
	{ EquipPos::Head,        72,  139 },
};

DialogBox_Character::DialogBox_Character(CGame* game)
	: IDialogBox(DialogBoxId::CharacterInfo, game)
{
	set_default_rect(30, 30, frame_width, frame_height);
}

void DialogBox_Character::draw_value(int x, int y, const hb::client::kit_rect& box, const std::string& text,
	hb::client::dialog_text::role::type role)
{
	hb::shared::text::draw_text_aligned(GameFont::Default, x + box.x, y + box.y, box.w, box.h, text.c_str(),
		hb::client::dialog_text::style(role), hb::shared::text::Align::Center);
}

/// <summary>Finds the topmost equipped slot colliding with the mouse in the given slot table.</summary>
/// <tags>character dialog, equipment, hover, collision</tags>
/// <returns>The EquipPos of the topmost hit, or EquipPos::None when nothing collides.</returns>
static EquipPos FindHoverSlot(CGame* game, const EquipSlotLayout* slots, int slotCount,
	short sX, short sY, short mouse_x, short mouse_y, const char* equip_poi_status, int spriteOffset)
{
	bool is_female = (spriteOffset == 40);
	for (int i = slotCount - 1; i >= 0; i--)
	{
		int ep = static_cast<int>(slots[i].equipPos);
		int itemIdx = equip_poi_status[ep];
		if (itemIdx == -1) continue;

		CItem* cfg = hb::client::get_item_config(game, game->m_player->m_item_list[itemIdx]->m_id_num);
		if (cfg == nullptr) continue;

		auto draw = hb::client::get_item_draw(game, cfg->m_display_id, item_atlas::equip, is_female);
		if (check_item_collision(draw.sprite,
			sX + slots[i].offsetX, sY + slots[i].offsetY, draw.frame, mouse_x, mouse_y, item_hit_margin))
		{
			return slots[i].equipPos;
		}
	}
	return EquipPos::None;
}

void DialogBox_Character::draw_equipped_item(hb::shared::item::EquipPos equipPos, int drawX, int drawY,
	const char* equip_poi_status, bool highlight, int spriteOffset)
{
	int itemIdx = equip_poi_status[static_cast<int>(equipPos)];
	if (itemIdx == -1) return;

	CItem* item = player().m_item_list[itemIdx].get();
	CItem* cfg = hb::client::get_item_config(m_game, item->m_id_num);
	if (cfg == nullptr) return;

	char item_color = item->m_instance.item_color;
	bool disabled = inventory_manager::get().is_locked(itemIdx);

	// Unified color palette — index already encodes correct color for weapons and armor
	const auto* palette = m_game->m_color_palette.data();

	bool is_female = (spriteOffset == 40);
	auto equip_draw = hb::client::get_item_draw(m_game, cfg->m_display_id, item_atlas::equip, is_female);
	auto sprite = equip_draw.sprite;
	int16_t frame = equip_draw.frame;

	if (!disabled)
	{
		if (item_color == 0)
			sprite->draw(drawX, drawY, frame);
		else
			sprite->draw(drawX, drawY, frame, hb::shared::sprite::DrawParams::tint(palette[item_color].r, palette[item_color].g, palette[item_color].b));
	}
	else
	{
		if (item_color == 0)
			sprite->draw(drawX, drawY, frame, hb::shared::sprite::DrawParams::alpha_blend(0.25f));
		else
			sprite->draw(drawX, drawY, frame, hb::shared::sprite::DrawParams::tinted_alpha(palette[item_color].r, palette[item_color].g, palette[item_color].b, 0.7f));
	}

	if (highlight)
		sprite->draw(drawX, drawY, frame, hb::shared::sprite::DrawParams::additive(0.35f));
}

void DialogBox_Character::draw_hover_button(const hb::client::kit_dialog& kit, int sX, int sY, int btnX, int btnY,
	short mouse_x, short mouse_y, std::string_view label)
{
	bool hover = (mouse_x >= sX + btnX) && (mouse_x <= sX + btnX + ui_layout::btn_size_x) &&
	              (mouse_y >= sY + btnY) && (mouse_y <= sY + btnY + ui_layout::btn_size_y);
	kit.button(hb::client::button_layout::small, label, {btnX, btnY}, hover);
}

// This dialog's knots keep the warm additive look the user approved (2026-11-24: "Default is black.
// Some others will override such as the character dialog")
constexpr hb::client::flourish_style warm_knots{{196, 176, 126}, true, 0.5f};

namespace hb::client::character_dialog
{
	// Label and value box rows, dialog-relative; on_draw centres each value in its box
	struct row
	{
		std::string_view label;
		hb::client::kit_rect box;
	};
	namespace row_id
	{
		enum type : uint8_t { level, exp, next_exp, health, mana, stamina, max_load, ek_count, str, dex, intel, mag,
			vit, chr };
	}
}
// The inner width: the insets keep 14 px margins; the value boxes keep their original 3 px gap to the group
// inset's right edge and take the width the widening added (HH-0172)
constexpr int frame_w = DialogBox_Character::frame_width;
constexpr int inner_w = frame_w - 2 * 14;
constexpr int value_x = 176;
constexpr int value_w = frame_w - 14 - 3 - value_x;
constexpr hb::client::kit_rect name_panel{14, 49, inner_w, 34};       // name and status lines
constexpr hb::client::kit_rect equip_panel{14, 100, inner_w, 178};    // equipment and characteristics group
// The stat columns: the first keeps its place, the last keeps its gap to the right edge, the middle centres
constexpr int stat_w = 35;
constexpr int stat_x0 = 51;
constexpr int stat_x2 = frame_w - 14 - 3 - stat_w;
constexpr int stat_x1 = (stat_x0 + stat_x2) / 2;
constexpr hb::client::character_dialog::row rows[] = {
	{"Level", {value_x, 104, value_w, 17}}, {"EXP", {value_x, 122, value_w, 17}},
	{"Next EXP", {value_x, 140, value_w, 17}}, {"Health", {value_x, 170, value_w, 17}},
	{"Mana", {value_x, 187, value_w, 17}}, {"Stamina", {value_x, 205, value_w, 17}},
	{"Max.Load", {value_x, 238, value_w, 17}}, {"EK.Count", {value_x, 255, value_w, 17}},
	{"Str.", {stat_x0, 281, stat_w, 18}}, {"Dex.", {stat_x0, 300, stat_w, 18}},
	{"Int.", {stat_x1, 281, stat_w, 18}}, {"Mag.", {stat_x1, 300, stat_w, 18}},
	{"Vit.", {stat_x2, 281, stat_w, 18}}, {"Chr.", {stat_x2, 300, stat_w, 18}},
};

/// <summary>Draws the dialog's frame and fixed art from the panel kit at the original sprite's positions, in dialog coordinates.</summary>
/// <tags>character dialog, panel kit, frame</tags>
/// <remarks>Layout from the approved rebuild; values, the doll and the buttons are drawn by on_draw on top.</remarks>
static void draw_kit_frame(const hb::client::kit_dialog& d)
{
	constexpr hb::shared::render::Color title_fill{140, 8, 8};
	d.title("Character Info.", 20, title_fill);    // y 20: the sprite title's height (measured, HH-0065)
	d.heading("Name & Status", 40, "divider_knot", 6, &warm_knots);
	d.inset(name_panel);
	d.heading("Equipment & Characteristics", 91);
	d.inset(equip_panel, "");
	d.inset({18, 104, 102, 169}, "stone_doll");       // doll box
	d.slot_ring(37, 123);
	d.slot_ring(101, 183);
	d.slot_ring(34, 195);

	for (const hb::client::character_dialog::row& r : rows)
		d.field(r.label, r.box);

	d.rule(14, 322, inner_w);
}

void DialogBox_Character::build_equip_status_array(char (&equip_poi_status)[DEF_MAXITEMEQUIPPOS]) const
{
	std::ranges::fill(equip_poi_status, static_cast<char>(-1));
	for (int i = 0; i < hb::shared::limits::MaxItems; i++)
	{
		if (player().m_item_list[i] != nullptr && m_game->m_is_item_equipped[i])
		{
			CItem* cfg = hb::client::get_item_config(m_game, player().m_item_list[i]->m_id_num);
			if (cfg != nullptr)
				equip_poi_status[cfg->m_equip_pos] = i;
		}
	}
}

char DialogBox_Character::find_equip_item_at_point(short mouse_x, short mouse_y, short sX, short sY,
	const char* equip_poi_status) const
{
	const EquipSlotLayout* slots = nullptr;
	int slotCount = 0;
	int spriteOffset = 0;

	if (player().m_player_type >= 1 && player().m_player_type <= 3)
	{
		slots = MaleEquipSlots;
		slotCount = static_cast<int>(std::size(MaleEquipSlots));
	}
	else if (player().m_player_type >= 4 && player().m_player_type <= 6)
	{
		slots = FemaleEquipSlots;
		slotCount = static_cast<int>(std::size(FemaleEquipSlots));
		spriteOffset = 40;
	}

	// Iterate in reverse: topmost drawn item gets highest click priority
	for (int i = slotCount - 1; i >= 0; i--)
	{
		int ep = static_cast<int>(slots[i].equipPos);
		int itemIdx = equip_poi_status[ep];
		if (itemIdx == -1) continue;

		CItem* cfg = hb::client::get_item_config(m_game, player().m_item_list[itemIdx]->m_id_num);
		if (cfg == nullptr) continue;

		bool is_female = (spriteOffset == 40);
		auto draw = hb::client::get_item_draw(m_game, cfg->m_display_id, item_atlas::equip, is_female);
		if (check_item_collision(draw.sprite,
			sX + slots[i].offsetX, sY + slots[i].offsetY, draw.frame, mouse_x, mouse_y, item_hit_margin))
		{
			return static_cast<char>(itemIdx);
		}
	}

	return -1;
}

void DialogBox_Character::on_draw()
{
	short mouse_x = static_cast<short>(hb::shared::input::get_mouse_x());
	short mouse_y = static_cast<short>(hb::shared::input::get_mouse_y());
	if (!hb::client::ensure_config_loaded(m_game, ConfigCacheType::Items)) return;
	short sX = m_x;
	short sY = m_y;
	char collison = -1;
	const bool dialogTrans = config_manager::get().is_dialog_transparency_enabled();

	const hb::client::kit_dialog kit(m_game->get_panel_kit(), hb::client::kit_point{frame_width, frame_height},
		hb::client::kit_point{sX, sY}, hb::client::dialog_alpha(dialogTrans));
	draw_kit_frame(kit);

	clip_content(sX, sY, name_panel);
	std::string txt2;
	std::string infoBuf = player().m_player_name + " : ";

	if (player().m_pk_count > 0) {
		txt2 = std::format(DRAW_DIALOGBOX_CHARACTER1, player().m_pk_count);
		infoBuf += txt2;
	}
	txt2 = std::format(DRAW_DIALOGBOX_CHARACTER2, player().m_contribution);
	infoBuf += txt2;
	// 7 px wider each side than the original box, same centre: a criminal's line needs the room
	const int info_x1 = sX + 17;
	const int info_x2 = sX + frame_width - 11;
	const auto [info_left, info_right] = visible_span(info_x1, info_x2);
	const bool one_line = hb::shared::text::measure_drawn_width(GameFont::Default, infoBuf) <= info_right - info_left;
	if (one_line)
	{
		put_aligned_string(info_x1, info_x2, sY + 52, infoBuf, hb::client::dialog_text::role::warning);
	}
	else
	{
		// Too wide: the contribution goes to a row of its own, and the three rows (the status too) share the panel
		const std::string head = infoBuf.substr(0, infoBuf.size() - txt2.size());
		put_aligned_string(info_x1, info_x2, sY + 47, head, hb::client::dialog_text::role::warning);
		put_aligned_string(info_x1, info_x2, sY + 58, txt2, hb::client::dialog_text::role::warning);
	}

	std::string statusBuf;
	if (!player().m_citizen)
	{
		statusBuf = DRAW_DIALOGBOX_CHARACTER7;
	}
	else
	{
		statusBuf = player().m_hunter
			? (player().m_aresden ? DEF_MSG_ARECIVIL : DEF_MSG_ELVCIVIL)
			: (player().m_aresden ? DEF_MSG_ARESOLDIER : DEF_MSG_ELVSOLDIER);
	}
	put_aligned_string(sX, sX + frame_width + 5, sY + 69, statusBuf.c_str(), hb::client::dialog_text::role::label);

	clip_frame(sX, sY, {frame_width, frame_height});
	const auto put_value = [&](hb::client::character_dialog::row_id::type id, const std::string& text) {
		draw_value(sX, sY, rows[id].box, text, hb::client::dialog_text::role::label);
	};
	// A stat boosted by an angelic is shown with the bonus, in the modified-stat colour
	const auto put_stat = [&](hb::client::character_dialog::row_id::type id, int base, int angelic_bonus) {
		draw_value(sX, sY, rows[id].box, std::format("{}", base + angelic_bonus),
			angelic_bonus == 0 ? hb::client::dialog_text::role::label : hb::client::dialog_text::role::positive);
	};

	put_value(hb::client::character_dialog::row_id::level, std::format("{}", player().m_level));
	put_value(hb::client::character_dialog::row_id::exp, hb::client::format_comma_number(player().m_exp));
	put_value(hb::client::character_dialog::row_id::next_exp, hb::client::format_comma_number(hb::client::get_level_exp(m_game, player().m_level + 1)));

	int max_hp = hb::shared::calc::max_hp(m_game->m_formula_engine,
		hb::shared::calc::vit{(double)player().m_vit}, hb::shared::calc::level{(double)player().m_level},
		hb::shared::calc::str{(double)player().m_str}, hb::shared::calc::angelic_str{(double)player().m_angelic_str});
	int max_mp = hb::shared::calc::max_mp(m_game->m_formula_engine,
		hb::shared::calc::mag{(double)player().m_mag}, hb::shared::calc::angelic_mag{(double)player().m_angelic_mag},
		hb::shared::calc::level{(double)player().m_level}, hb::shared::calc::intel{(double)player().m_int},
		hb::shared::calc::angelic_int{(double)player().m_angelic_int});
	int max_sp = hb::shared::calc::max_sp(m_game->m_formula_engine,
		hb::shared::calc::str{(double)player().m_str}, hb::shared::calc::angelic_str{(double)player().m_angelic_str},
		hb::shared::calc::level{(double)player().m_level});
	int max_load = hb::shared::calc::max_load(m_game->m_formula_engine,
		hb::shared::calc::str{(double)player().m_str}, hb::shared::calc::angelic_str{(double)player().m_angelic_str},
		hb::shared::calc::level{(double)player().m_level});

	put_value(hb::client::character_dialog::row_id::health, std::format("{}/{}", player().m_hp, max_hp));
	put_value(hb::client::character_dialog::row_id::mana, std::format("{}/{}", player().m_mp, max_mp));
	put_value(hb::client::character_dialog::row_id::stamina, std::format("{}/{}", player().m_sp, max_sp));

	const int total_weight = inventory_manager::get().calc_total_weight();
	put_value(hb::client::character_dialog::row_id::max_load, std::format("{:.2f}/{}", CItem::weight_to_stones(total_weight), max_load));
	put_value(hb::client::character_dialog::row_id::ek_count, std::format("{}", player().m_enemy_kill_count));

	// Stats with angelic bonuses; Vit and Chr have none
	put_stat(hb::client::character_dialog::row_id::str, player().m_str, player().m_angelic_str);
	put_stat(hb::client::character_dialog::row_id::dex, player().m_dex, player().m_angelic_dex);
	put_stat(hb::client::character_dialog::row_id::intel, player().m_int, player().m_angelic_int);
	put_stat(hb::client::character_dialog::row_id::mag, player().m_mag, player().m_angelic_mag);
	put_stat(hb::client::character_dialog::row_id::vit, player().m_vit, 0);
	put_stat(hb::client::character_dialog::row_id::chr, player().m_charisma, 0);

	char equip_poi_status[DEF_MAXITEMEQUIPPOS];
	build_equip_status_array(equip_poi_status);

	clip_content(sX, sY, equip_panel);
	if (player().m_player_type >= 1 && player().m_player_type <= 3)
	{
		draw_male_character(sX, sY, mouse_x, mouse_y, equip_poi_status, collison);
	}
	else if (player().m_player_type >= 4 && player().m_player_type <= 6)
	{
		draw_female_character(sX, sY, mouse_x, mouse_y, equip_poi_status, collison);
	}

	clip_frame(sX, sY, {frame_width, frame_height});
	draw_hover_button(kit, sX, sY, btn_quest.x, btn_quest.y, mouse_x, mouse_y, "Quest");
	draw_hover_button(kit, sX, sY, btn_party.x, btn_party.y, mouse_x, mouse_y, "Party");
	draw_hover_button(kit, sX, sY, btn_levelup.x, btn_levelup.y, mouse_x, mouse_y, "Level Set.");
}

void DialogBox_Character::draw_male_character(short sX, short sY, short mouse_x, short mouse_y,
	const char* equip_poi_status, char& collison)
{
	m_game->m_sprite[ItemEquipPivotPoint + 0]->draw(sX + 171, sY + 290, player().m_player_type - 1);

	if (equip_poi_status[to_int(EquipPos::Head)] == -1)
	{
		const auto& hc = m_game->m_color_palette[player().m_playerAppearance.hair_color];
		m_game->m_sprite[ItemEquipPivotPoint + 18]->draw(sX + 171, sY + 290, player().m_playerAppearance.hair_style, hb::shared::sprite::DrawParams::tint(hc.r, hc.g, hc.b));
	}

	m_game->m_sprite[ItemEquipPivotPoint + 19]->draw(sX + 171, sY + 290, player().m_playerAppearance.underwear_type);

	EquipPos hoverSlot = FindHoverSlot(m_game, MaleEquipSlots, static_cast<int>(std::size(MaleEquipSlots)),
		sX, sY, mouse_x, mouse_y, equip_poi_status, 0);
	if (hoverSlot != EquipPos::None)
		collison = static_cast<char>(hoverSlot);

	for (const auto& slot : MaleEquipSlots)
	{
		draw_equipped_item(slot.equipPos, sX + slot.offsetX, sY + slot.offsetY,
			equip_poi_status, slot.equipPos == hoverSlot);
	}

}

void DialogBox_Character::draw_female_character(short sX, short sY, short mouse_x, short mouse_y,
	const char* equip_poi_status, char& collison)
{
	// Base body (female uses +40 offset from male sprites)
	m_game->m_sprite[ItemEquipPivotPoint + 40]->draw(sX + 171, sY + 290, player().m_player_type - 4);

	// Hair (if no helmet) - female hair is at +18+40 = +58
	if (equip_poi_status[to_int(EquipPos::Head)] == -1)
	{
		const auto& hc = m_game->m_color_palette[player().m_playerAppearance.hair_color];
		m_game->m_sprite[ItemEquipPivotPoint + 18 + 40]->draw(sX + 171, sY + 290, player().m_playerAppearance.hair_style, hb::shared::sprite::DrawParams::tint(hc.r, hc.g, hc.b));
	}

	// Underwear - female underwear is at +19+40 = +59
	m_game->m_sprite[ItemEquipPivotPoint + 19 + 40]->draw(sX + 171, sY + 290, player().m_playerAppearance.underwear_type);

	// Check for skirt in pants slot (sprite 12, frame 0 = skirt)
	bool skirt = false;
	if (equip_poi_status[to_int(EquipPos::Leggings)] != -1)
	{
		CItem* cfg = hb::client::get_item_config(m_game, player().m_item_list[equip_poi_status[to_int(EquipPos::Leggings)]]->m_id_num);
		if (cfg != nullptr && player().m_item_list[equip_poi_status[to_int(EquipPos::Leggings)]]->m_id_num == 479) // Skirt (W)
			skirt = true;
	}

	EquipPos hoverSlot = FindHoverSlot(m_game, FemaleEquipSlots, static_cast<int>(std::size(FemaleEquipSlots)),
		sX, sY, mouse_x, mouse_y, equip_poi_status, 40);
	if (hoverSlot != EquipPos::None)
		collison = static_cast<char>(hoverSlot);

	// If wearing skirt, pre-draw boots under the skirt
	if (skirt)
		draw_equipped_item(EquipPos::Boots, sX + 171, sY + 290, equip_poi_status, hoverSlot == EquipPos::Boots, 40);

	for (const auto& slot : FemaleEquipSlots)
	{
		if (skirt && slot.equipPos == EquipPos::Boots) continue; // already drawn
		draw_equipped_item(slot.equipPos, sX + slot.offsetX, sY + slot.offsetY,
			equip_poi_status, slot.equipPos == hoverSlot, 40);
	}

}

bool DialogBox_Character::on_click()
{
	if (mouse_in(btn_quest)) {
		enable_dialog_box(DialogBoxId::Quest, 1, 0, 0);
		disable_this_dialog();
		audio_manager::get().play_game_sound(sound_type::effect, 14, 5);
		return true;
	}
	if (mouse_in(btn_party)) {
		enable_dialog_box(DialogBoxId::Party, 0, 0, 0);
		disable_this_dialog();
		audio_manager::get().play_game_sound(sound_type::effect, 14, 5);
		return true;
	}
	if (mouse_in(btn_levelup)) {
		enable_dialog_box(DialogBoxId::LevelUpSetting, 0, 0, 0);
		disable_this_dialog();
		audio_manager::get().play_game_sound(sound_type::effect, 14, 5);
		return true;
	}

	return false;
}

bool DialogBox_Character::on_double_click()
{
	short mouse_x = static_cast<short>(hb::shared::input::get_mouse_x());
	short mouse_y = static_cast<short>(hb::shared::input::get_mouse_y());
	if (m_game->get_dialog_box_manager().is_enabled(DialogBoxId::ItemDropExternal))
		return false;

	short sX = m_x;
	short sY = m_y;

	char equip_poi_status[DEF_MAXITEMEQUIPPOS];
	build_equip_status_array(equip_poi_status);

	char item_id = find_equip_item_at_point(mouse_x, mouse_y, sX, sY, equip_poi_status);
	if (item_id == -1 || player().m_item_list[item_id] == nullptr)
		return false;

	CItem* item = player().m_item_list[item_id].get();
	CItem* cfg = hb::client::get_item_config(m_game, item->m_id_num);
	if (cfg == nullptr)
		return false;

	// Skip consumables, arrows, and stacked items
	if (cfg->get_item_type() == hb::shared::item::item_type::consumable ||
		cfg->get_item_sub_type() == hb::shared::item::item_sub_type::ammo ||
		item->m_instance.count > 1)
		return false;

	if (m_game->get_dialog_box_manager().is_enabled(DialogBoxId::SaleMenu) &&
		!m_game->get_dialog_box_manager().is_enabled(DialogBoxId::SellOrRepair) &&
		m_game->get_dialog_box_manager().m_give_item.action_type == 24)
	{
		{
			auto pkt = hb::net::make_common_request<hb::net::PacketRequestRepairQuote>(CommonType::ReqRepairItem);
			pkt.item_index = static_cast<uint8_t>(item_id);
			pkt.npc_object_id = static_cast<uint16_t>(m_game->get_dialog_box_manager().m_give_item.object_id);
			send_game_packet(pkt);
		}
	}
	else
	{
		// Release (unequip) the item — server will send Notify::ItemReleased with message + sound
		if (m_game->m_is_item_equipped[item_id])
		{
			if (cfg->get_equip_pos() >= EquipPos::LeftFinger &&
				cfg->get_item_type() == hb::shared::item::item_type::equipment)
			{
				if (item->m_id_num == hb::shared::item::ItemId::AngelicPendantSTR)
					player().m_angelic_str = 0;
				else if (item->m_id_num == hb::shared::item::ItemId::AngelicPendantDEX)
					player().m_angelic_dex = 0;
				else if (item->m_id_num == hb::shared::item::ItemId::AngelicPendantINT)
					player().m_angelic_int = 0;
				else if (item->m_id_num == hb::shared::item::ItemId::AngelicPendantMAG)
					player().m_angelic_mag = 0;
			}

			{
				auto pkt = hb::net::make_common_request<hb::net::PacketRequestItemIndex>(CommonType::ReleaseItem);
				pkt.item_index = static_cast<uint8_t>(item_id);
				send_game_packet(pkt);
			}
			m_game->m_is_item_equipped[item_id] = false;
			m_game->m_item_equipment_status[cfg->m_equip_pos] = -1;
			CursorTarget::clear_selection();
		}
	}

	return true;
}

PressResult DialogBox_Character::on_press()
{
	short mouse_x = static_cast<short>(hb::shared::input::get_mouse_x());
	short mouse_y = static_cast<short>(hb::shared::input::get_mouse_y());
	if (m_game->get_dialog_box_manager().is_enabled(DialogBoxId::ItemDropExternal))
		return PressResult::Normal;

	short sX = m_x;
	short sY = m_y;

	char equip_poi_status[DEF_MAXITEMEQUIPPOS];
	build_equip_status_array(equip_poi_status);

	char itemIdx = find_equip_item_at_point(mouse_x, mouse_y, sX, sY, equip_poi_status);
	if (itemIdx != -1)
	{
		CursorTarget::set_selection(SelectedObjectType::Item, static_cast<short>(itemIdx), 0, 0);
		return PressResult::ItemSelected;
	}

	return PressResult::Normal;
}

bool DialogBox_Character::on_item_drop()
{
	inventory_manager::get().equip_item(static_cast<char>(CursorTarget::get_selected_id()));
	return true;
}
