// screen_main_menu.cpp: Main Menu Screen implementation

#include "screen_main_menu.h"
#include "front_end_backdrop.h"
#include "game.h"
#include "game_mode_manager.h"
#include "input.h"
#include "global_def.h"
#include "renderer.h"
#include "audio_manager.h"
#include "sprite_builder.h"
#include "text_renderer.h"
#include "localization.h"
#include "log.h"
#include <array>
#include <cmath>
#include <cstddef>
#include <string>
#include <string_view>

// Art pixels of the 1920x1080 backdrop (composed from screens.json "main_menu", HH-0612). The button plate
// (user_interface/buttons/menu/plate.png, translucent white, about 20%, HH-0082) is drawn additive; the labels are
// Copperplate small caps, black, gold when hovered or focused (the old sheet's label rows)
constexpr float art_width = 1920.0f;
constexpr float art_height = 1080.0f;
constexpr float plate_w = 296.0f;
constexpr float plate_h = 39.0f;

// Plates and labels draw at 1.3x their sheet size (user, 2026-11-25)
constexpr float item_scale = 1.3f;
constexpr float item_plate_w = plate_w * item_scale;
constexpr float item_plate_h = plate_h * item_scale;

// The labels as the old sheet drew them (measured, unscaled sheet px): widths 111, 246 and 72 fit Copperplate CC Bold
// small caps at 29 px with 1.2 px spacing; the capitals' baseline 9 px below the label row's middle
constexpr std::string_view label_face_path = "general/fonts/copperplate_cc_bold.otf";
constexpr float label_big_px = 29.0f;
constexpr float label_small_ratio = 0.82f;
constexpr float label_spacing = 1.2f;
constexpr float label_baseline = 9.0f;
// The classic drop shadow, a black copy 1 original px right and down (2 art px), as the login labels (d-034)
constexpr float label_shadow = 2.0f;
constexpr hb::shared::render::Color label_black{0, 0, 0};
constexpr hb::shared::render::Color label_gold{255, 181, 0};

// The original 800x600 menu maps onto the art's centre 4:3 region (x 240-1680, 1.8 art px per UI unit)
constexpr float classic_art_x = 240.0f;
constexpr float classic_art_scale = 1.8f;

namespace hb::client::main_menu_layout
{
	struct menu_item
	{
		int id;                  // its cc::button
		GameMode mode;           // where a click goes
		std::string_view label_key;   // its localized label (client.jsonl)
		cc::rect classic;        // the original 800x600 button, whose centre places the item (user, 2026-11-25)
	};
}

// Log In, New Account, Exit; in focus order
constexpr std::array<hb::client::main_menu_layout::menu_item, 3> items{{
	{Screen_MainMenu::BTN_LOGIN, GameMode::Login, "ui.main_menu.log_in", {465, 238, 164, 22}},
	{Screen_MainMenu::BTN_NEW_ACCOUNT, GameMode::CreateNewAccount, "ui.main_menu.new_account", {465, 276, 164, 22}},
	{Screen_MainMenu::BTN_QUIT, GameMode::Quit, "ui.main_menu.exit", {465, 315, 164, 22}},
}};

// An item's centre in art pixels: its original button's centre through the classic mapping
static float item_centre_x(int index)
{
	const cc::rect& r = items[static_cast<size_t>(index)].classic;
	return classic_art_x + (static_cast<float>(r.x) + static_cast<float>(r.w) / 2.0f) * classic_art_scale;
}

static float item_centre_y(int index)
{
	const cc::rect& r = items[static_cast<size_t>(index)].classic;
	return (static_cast<float>(r.y) + static_cast<float>(r.h) / 2.0f) * classic_art_scale;
}

Screen_MainMenu::Screen_MainMenu(CGame* game)
	: IGameScreen(game)
{
}

void Screen_MainMenu::on_initialize()
{
	m_game->m_arrow_pressed = 0;

	m_screen.load(*m_game->m_Renderer, "main_menu");
	m_plate = hb::client::load_picture(*m_game->m_Renderer, "user_interface/buttons/menu/plate.png");

	m_controls.set_screen_size(LOGICAL_WIDTH(), LOGICAL_HEIGHT());
	m_controls.set_hover_focus(false);

	for (int index = 0; index < static_cast<int>(items.size()); index++)
	{
		const hb::client::main_menu_layout::menu_item& item = items[static_cast<size_t>(index)];
		auto* button = m_controls.add<cc::button>(item.id, cc::rect{0, 0, 1, 1});
		button->set_on_click([this, mode = item.mode](int) { hb::client::change_game_mode(m_game, mode); });
		button->set_click_sound([] { audio_manager::get().play_game_sound(sound_type::effect, 14, 5); });
		button->set_render_handler([this, index](const cc::control& c) { draw_item(index, c.is_highlighted()); });
	}

	m_controls.set_focus_order({BTN_LOGIN, BTN_NEW_ACCOUNT, BTN_QUIT});
	m_controls.set_focus(BTN_LOGIN);
	update_layout();
}

void Screen_MainMenu::on_uninitialize()
{
	m_screen.release();
	m_plate.reset();
	for (hb::client::small_caps_label& label : m_labels)
		label.release();
	m_baked_scale = 0.0f;
}

void Screen_MainMenu::bake_labels()
{
	// At the window's resolution: art px * (UI units per art px) * (window px per UI unit)
	hb::shared::text::ITextRenderer* text = hb::shared::text::GetTextRenderer();
	const float ui_scale = m_game->m_Renderer->ui_scale();
	const float window_per_art = m_fit.scale * ui_scale;
	m_baked_scale = window_per_art;
	const int face = text ? text->load_face(std::string(label_face_path).c_str()) : -1;
	if (face <= 0)
	{
		hb::logger::error("Main menu labels not rendered ({})", label_face_path);
		return;
	}
	hb::client::small_caps_label::style style;
	style.face = face;
	style.big_px = label_big_px * item_scale * window_per_art;
	style.small_ratio = label_small_ratio;
	style.spacing_px = label_spacing * item_scale * window_per_art;
	for (std::size_t i = 0; i < items.size(); i++)
		m_labels[i].bake(hb::client::tr(items[i].label_key), style, ui_scale);
}

void Screen_MainMenu::update_layout()
{
	m_fit = hb::shared::render::height_fit(m_game->m_Renderer->get_screen_extent(), art_width, art_height);
	if (m_label_debounce.update(m_baked_scale, m_fit.scale * m_game->m_Renderer->ui_scale()))
		bake_labels();

	// Each button's hit area is its plate, centred on its label
	for (int index = 0; index < static_cast<int>(items.size()); index++)
	{
		const float left = m_fit.x(item_centre_x(index) - item_plate_w / 2.0f);
		const float top = m_fit.y(item_centre_y(index) - item_plate_h / 2.0f);
		const float right = m_fit.x(item_centre_x(index) + item_plate_w / 2.0f);
		const float bottom = m_fit.y(item_centre_y(index) + item_plate_h / 2.0f);
		const int x = static_cast<int>(std::lround(left));
		const int y = static_cast<int>(std::lround(top));
		if (cc::control* button = m_controls.find(items[static_cast<size_t>(index)].id))
			button->set_local_bounds(cc::rect{x, y, static_cast<int>(std::lround(right)) - x, static_cast<int>(std::lround(bottom)) - y});
	}
}

void Screen_MainMenu::draw_item(int index, bool highlighted) const
{
	hb::shared::render::IRenderer* renderer = m_game->m_Renderer;
	const float scale = m_fit.scale;
	const float centre_x = item_centre_x(index);
	const float centre_y = item_centre_y(index);

	// Like the original menu (user, 2026-11-25): every button always on its plate (added to the backdrop),
	// the label black, turning gold when hovered or focused
	if (m_plate)
	{
		renderer->draw_texture_region(m_plate.get(), 0.0f, 0.0f, plate_w, plate_h,
			m_fit.x(centre_x - item_plate_w / 2.0f), m_fit.y(centre_y - item_plate_h / 2.0f),
			item_plate_w * scale, item_plate_h * scale, 1.0f,
			hb::shared::render::draw_tint{hb::shared::render::Color::White(), hb::shared::render::BlendMode::Additive});
	}
	m_labels[static_cast<size_t>(index)].draw(*renderer, m_fit.x(centre_x), m_fit.y(centre_y + label_baseline * item_scale),
		hb::client::small_caps_label::anchor::centre, highlighted ? label_gold : label_black, 1.0f, label_shadow * scale, false);
}

void Screen_MainMenu::on_update()
{
	update_layout();
	update_controls(m_controls);
}

void Screen_MainMenu::on_render()
{
	// m_fit is from this frame's on_update (or on_initialize on the frame the screen is switched in)
	hb::client::draw_front_end_backdrop(*m_game->m_Renderer, m_screen.picture(), m_fit);
	m_controls.render();
	draw_version();
	draw_copyright();
}
