#include "dialog_box_hud_panel.h"
#include "bitmap1_text_styles.h"
#include "game.h"
#include "packet_send_helpers.h"

#include "global_def.h"
#include "shared_calculations.h"
#include "game_fonts.h"
#include "text_lib_ext.h"
#include "input.h"
#include "combat_system.h"
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <format>
#include <string>
#include "screen_on_game.h"
#include "audio_manager.h"
#include "ui_edges.h"

using namespace hb::shared::net;

namespace
{
	// A button tooltip's x, moved only as far as it takes to stay inside the window (System Menu's ran past the
	// right edge). measure_text is the 1x layout width (measurement stays logical, d-050); at a scaled UI the
	// text is drawn at the fitted size plus the faux bold, so reserve that much more, plus a px for the width's
	// truncation (HH-0174). The fit's overshoot is about half a size step (~2.4% at 21 px, ~3.6% at 14 px);
	// 4% is an empirical bound, measured 4-7 px inside the edge at 1x, 1.28x, 1.6x and 1.75x.
	constexpr int tooltip_fit_pad_percent = 4;

	int tooltip_x(int x, const char* text)
	{
		const int width = hb::shared::text::measure_text(GameFont::Default, text).width;
		const int fit_pad = (width * tooltip_fit_pad_percent + 99) / 100; // rounded up
		const int bold_pad = static_cast<int>(std::ceil(hb::shared::text::bundled_bold_dx));
		const int drawn_width = width + fit_pad + bold_pad + 1;
		return hb::client::ui_edges().clamp_x(x, drawn_width);
	}

	// The HP / MP / SP numbers: Wine Tahoma Bold (GameFont::Numbers), drawn once in white at 85% opacity, normal
	// blend, no drop shadow (user, 2026-11-26)
	constexpr float stat_number_alpha = 0.85f;

	// The number at x, centred vertically in its gauge's fill on the glyphs' ink (not the line box, so the face's
	// ascent and descent never skew it; HH-0171). Without the kit (an empty fill) it keeps the layout's y.
	void draw_stat_number(int x, int y, const hb::client::hud_rect& fill, const std::string& text,
		const hb::shared::render::Color& color = GameColors::UIWhite)
	{
		const hb::shared::text::TextStyle style(color, stat_number_alpha);
		if (fill.h > 0)
			hb::shared::text::draw_pixel_text_centred(GameFont::Numbers, x, fill.y, fill.h, text.c_str(), style);
		else
			hb::shared::text::draw_text(GameFont::Numbers, x, y, text.c_str(), style);
	}
}

// Static button data shared between draw and click handling
const DialogBox_HudPanel::ToggleButtonInfo DialogBox_HudPanel::TOGGLE_BUTTONS[] = {
	{ 410, 447, "Character",   DialogBoxId::CharacterInfo },
	{ 447, 484, "Inventory",   DialogBoxId::Inventory },
	{ 484, 521, "Magics",      DialogBoxId::Magic },
	{ 521, 558, "Skills",      DialogBoxId::Skill },
	{ 558, 595, "Chat Log",    DialogBoxId::ChatHistory },
	{ 595, 631, "System Menu", DialogBoxId::SystemMenu }
};

DialogBox_HudPanel::DialogBox_HudPanel(CGame* game)
	: IDialogBox(DialogBoxId::HudPanel, game)
{
	set_default_rect(0, LOGICAL_HEIGHT() - ICON_PANEL_HEIGHT(), ICON_PANEL_WIDTH(), ICON_PANEL_HEIGHT());
	m_can_close_on_right_click = false;
}

void DialogBox_HudPanel::update_layout()
{
	if (!m_game->m_Renderer)
		return;

	// The window in UI units: exactly 0,0 800x600 when it shows the UI rect alone (4:3, letterbox), wider in a
	// widescreen window or stretch (about -133..933 at 16:9), taller in a window narrower than 4:3
	const hb::shared::render::screen_extent extent = m_game->m_Renderer->get_screen_extent();
	const float right = extent.x + extent.width;
	m_bar_left = extent.x;
	m_bar_width = extent.width;
	m_bar_bottom = extent.y + extent.height;

	// Controls sit on whole units inside the window's edges; the dialog rect covers the whole bar. An edge within
	// snap of a whole unit is that unit, so float residue (a window narrower than 4:3) never shifts a group by 1
	constexpr float snap = 0.01f;
	m_left_dx = static_cast<int>(std::ceil(extent.x - snap));
	m_right_dx = static_cast<int>(std::floor(right + snap)) - LOGICAL_WIDTH();
	const int rect_left = static_cast<int>(std::floor(extent.x));
	m_x = static_cast<short>(rect_left);
	m_y = static_cast<short>(std::lround(m_bar_bottom) - ICON_PANEL_HEIGHT());
	m_size_x = static_cast<short>(static_cast<int>(std::ceil(right)) - rect_left);
	m_size_y = static_cast<short>(ICON_PANEL_HEIGHT());
}

bool DialogBox_HudPanel::is_in_button(int x1, int x2) const
{
	const int mouse_x = hb::shared::input::get_mouse_x();
	const int mouse_y = hb::shared::input::get_mouse_y();
	return (mouse_x > x1) && (mouse_x < x2) && (mouse_y > BTN_Y1()) && (mouse_y < BTN_Y2());
}

void DialogBox_HudPanel::toggle_dialog_with_sound(DialogBoxId::Type dialogId)
{
	if (m_game->get_dialog_box_manager().is_enabled(dialogId))
		m_game->get_dialog_box_manager().disable_dialog_box(dialogId);
	else
		enable_dialog_box(dialogId, 0, 0, 0);
	audio_manager::get().play_game_sound(sound_type::effect, 14, 5);
}

void DialogBox_HudPanel::draw_gauge_bars()
{
	int max_point, display_value;
	// The HUD kit draws each gauge as trough -> fill clipped to the value -> caps; EXP and the message frame go
	// first, under the rest
	const hb::client::hud_kit& kit = m_game->get_hud_kit();
	kit.exp(m_bar_left, m_y, m_bar_width, player().m_exp, m_game->get_level_exp(player().m_level + 1));
	kit.message_frame(m_left_dx, m_y);

	// HP bar
	max_point = hb::shared::calc::max_hp(m_game->m_formula_engine,
		hb::shared::calc::vit{(double)player().m_vit}, hb::shared::calc::level{(double)player().m_level},
		hb::shared::calc::str{(double)player().m_str}, hb::shared::calc::angelic_str{(double)player().m_angelic_str});
	if (max_point <= 0) max_point = 1;
	display_value = std::min(player().m_hp, max_point);
	kit.tube(hb::client::hud_tube::hp, m_left_dx, m_y, display_value, max_point);

	// HP number
	std::string statBuf;
	statBuf = std::format("{}", display_value);
	const hb::client::hud_rect hp_fill = kit.tube_fill_rect(hb::client::hud_tube::hp, m_left_dx, m_y);
	if (player().m_is_poisoned)
	{
		draw_stat_number(85 + left_x_offset() + left_group_dx, HP_NUM_Y(), hp_fill, statBuf, GameColors::PoisonText);
		hb::shared::text::draw_text(GameFont::SprFont3_2, 35 + left_x_offset() + left_group_dx, HP_BAR_Y() + 2, "Poisoned",
			hb::shared::text::TextStyle::from_color(GameColors::PoisonLabel).with_alpha(0.7f));
	}
	else
	{
		draw_stat_number(HP_NUM_X(), HP_NUM_Y(), hp_fill, statBuf);
	}

	// MP bar
	max_point = hb::shared::calc::max_mp(m_game->m_formula_engine,
		hb::shared::calc::mag{(double)player().m_mag}, hb::shared::calc::angelic_mag{(double)player().m_angelic_mag},
		hb::shared::calc::level{(double)player().m_level}, hb::shared::calc::intel{(double)player().m_int},
		hb::shared::calc::angelic_int{(double)player().m_angelic_int});
	if (max_point <= 0) max_point = 1;
	display_value = std::min(player().m_mp, max_point);
	kit.tube(hb::client::hud_tube::mp, m_left_dx, m_y, display_value, max_point);

	// MP number
	statBuf = std::format("{}", display_value);
	draw_stat_number(HP_NUM_X(), MP_NUM_Y(), kit.tube_fill_rect(hb::client::hud_tube::mp, m_left_dx, m_y), statBuf);

	// SP bar
	max_point = hb::shared::calc::max_sp(m_game->m_formula_engine,
		hb::shared::calc::str{(double)player().m_str}, hb::shared::calc::angelic_str{(double)player().m_angelic_str},
		hb::shared::calc::level{(double)player().m_level});
	if (max_point <= 0) max_point = 1;
	display_value = std::min(player().m_sp, max_point);
	kit.stamina(m_left_dx, m_y, display_value, max_point);

	// SP number
	statBuf = std::format("{}", display_value);
	draw_stat_number(SP_NUM_X(), SP_NUM_Y(), kit.stamina_fill_rect(m_left_dx, m_y), statBuf);

	// Hunger bar (the kit drew EXP first, under the rest)
	kit.hunger(m_left_dx, m_y, std::clamp(player().m_hunger_status, 0, MAX_HUNGER), MAX_HUNGER);
}

void DialogBox_HudPanel::draw_status_icons()
{
	const int mouse_x = hb::shared::input::get_mouse_x();
	const int mouse_y = hb::shared::input::get_mouse_y();

	// Level Up / Restart / Tester text moved to DialogBox_StatusOverlay

	const hb::client::hud_kit& kit = m_game->get_hud_kit();
	const bool combat_hover = is_in_button(BTN_COMBAT_X1(), BTN_COMBAT_X2());
	// The kit bar is plain: socket and orb in every mode (peace has its own hover orb), ring on hover
	const hb::client::hud_combat::type mode = !player().m_is_combat_mode ? hb::client::hud_combat::peace
		: (player().m_is_safe_attack_mode ? hb::client::hud_combat::safe_attack : hb::client::hud_combat::attack);
	kit.combat(m_right_dx, m_y, mode, combat_hover);

	// Combat mode button hover
	if (combat_hover)
	{
		const char* tooltip = player().m_is_combat_mode
			? (player().m_is_safe_attack_mode ? "Safe Attack" : "Attack")
			: "Peace";
		put_string(tooltip_x(mouse_x - 10, tooltip), mouse_y - 20, tooltip, GameColors::UITooltip);
	}

	// Crusade icon
	if (m_game->on_game()->m_is_crusade_mode && player().m_crusade_duty != 0)
	{
		kit.crusade(m_right_dx, m_y, player().m_aresden, is_in_button(BTN_CRUSADE_X1(), BTN_CRUSADE_X2()));
	}

	// Map message / coordinates (or remaining EXP when Ctrl pressed)
	std::string infoBuf;
	if (hb::shared::input::is_ctrl_down())
	{
		uint32_t next_exp = m_game->get_level_exp(player().m_level + 1);
		if (next_exp > player().m_exp)
			infoBuf = std::format("Rest Exp: {}", next_exp - player().m_exp);
		else
			infoBuf.clear();
	}
	else
	{
		infoBuf = std::format("{} ({},{})", m_game->m_map_message, player().m_player_x, player().m_player_y);
	}
	put_aligned_string(MAP_MSG_X1() + 1, MAP_MSG_X2() + 1, MAP_MSG_Y() + 1, infoBuf.c_str(), GameColors::UIBlack);
	put_aligned_string(MAP_MSG_X1(), MAP_MSG_X2(), MAP_MSG_Y(), infoBuf.c_str(), GameColors::UIPaleYellow);
}

void DialogBox_HudPanel::draw_icon_buttons()
{
	const int mouse_x = hb::shared::input::get_mouse_x();
	const int mouse_y = hb::shared::input::get_mouse_y();
	const int xOffset = menu_x_offset();

	// The hovered button (same rects as the clicks), -1 = none
	int hovered = -1;
	if (mouse_y > BTN_Y1() && mouse_y < BTN_Y2())
	{
		for (int i = 0; i < TOGGLE_BUTTON_COUNT; i++)
		{
			// Add X offset for wider resolutions
			if (mouse_x > TOGGLE_BUTTONS[i].x1 + xOffset && mouse_x < TOGGLE_BUTTONS[i].x2 + xOffset)
			{
				hovered = i;
				break;
			}
		}
	}

	// The kit bar is plain, so it draws all six (normal or hover)
	m_game->get_hud_kit().menu(m_right_dx, m_y, hovered);

	if (hovered >= 0)
	{
		const auto& btn = TOGGLE_BUTTONS[hovered];
		int tooltipOffset = (btn.dialogId == DialogBoxId::SystemMenu) ? -20 : -10;
		put_string(tooltip_x(mouse_x + tooltipOffset, btn.tooltip), mouse_y - 20, btn.tooltip, GameColors::UITooltip);
	}
}

void DialogBox_HudPanel::draw_super_attack_overlay()
{
	if (player().m_super_attack_left <= 0) return;

	int btnX = BTN_COMBAT_X1();
	int btnY = BTN_Y1();
	int btnW = 42;
	int btnH = 41;

	bool mastered = (player().m_skill_mastery[combat_system::get().get_weapon_skill_type()] == 100);

	// draw additive overlay sprite at combat icon position only when ALT is held
	if (hb::shared::input::is_alt_down() && mastered)
		m_game->get_hud_kit().super_orb(m_right_dx, m_y);

	// draw super attack count text at bottom-right of combat button area
	std::string txt = std::format("{}", player().m_super_attack_left);
	// 3.82 (d-048): PutString_SprFont2, the integrated shadow, in either colour
	const auto color = mastered ? hb::client::bitmap1_text::super_attack : hb::client::bitmap1_text::super_attack_unmastered;
	hb::shared::text::draw_text_aligned(GameFont::Bitmap1, btnX, btnY, btnW, btnH, txt.c_str(),
		hb::shared::text::TextStyle::with_integrated_shadow(color), hb::shared::text::Align::BottomRight);
}

void DialogBox_HudPanel::on_draw()
{
	// The action bar draws in the UI view like every dialog; only its background spans the window (HH-0126)
	update_layout();

	// draw main HUD background: the HUD kit's plain bar across the window, its native height up from the bottom
	const float bar_h = static_cast<float>(ICON_PANEL_HEIGHT());
	m_game->get_hud_kit().bar(m_bar_left, m_bar_bottom - bar_h, m_bar_width, bar_h);

	draw_gauge_bars();
	draw_status_icons();
	draw_icon_buttons();
	draw_super_attack_overlay();
}

bool DialogBox_HudPanel::on_click()
{
	// Crusade button
	if (is_in_button(BTN_CRUSADE_X1(), BTN_CRUSADE_X2()))
	{
		if (!m_game->on_game()->m_is_crusade_mode) return false;
		switch (player().m_crusade_duty)
		{
		case 1: enable_dialog_box(DialogBoxId::CrusadeSoldier, 0, 0, 0); break;
		case 2: enable_dialog_box(DialogBoxId::CrusadeConstructor, 0, 0, 0); break;
		case 3: enable_dialog_box(DialogBoxId::CrusadeCommander, 0, 0, 0); break;
		default: return false;
		}
		audio_manager::get().play_game_sound(sound_type::effect, 14, 5);
		return true;
	}

	// Combat mode toggle
	if (is_in_button(BTN_COMBAT_X1(), BTN_COMBAT_X2()))
	{
		m_game->send_game_packet(hb::net::make_common_command(CommonType::ToggleCombatMode, m_game->m_player->m_player_x, m_game->m_player->m_player_y));
		audio_manager::get().play_game_sound(sound_type::effect, 14, 5);
		return true;
	}

	// Dialog toggle buttons (Character, Inventory, Magic, Skill, Chat, System)
	const int xOffset = menu_x_offset();
	for (int i = 0; i < TOGGLE_BUTTON_COUNT; i++)
	{
		const auto& btn = TOGGLE_BUTTONS[i];
		// Add X offset for wider resolutions
		if (is_in_button(btn.x1 + xOffset, btn.x2 + xOffset))
		{
			toggle_dialog_with_sound(btn.dialogId);
			return true;
		}
	}

	return false;
}

bool DialogBox_HudPanel::on_item_drop()
{
	// Placeholder — no item drop behavior on HUD panel at this time
	return false;
}
