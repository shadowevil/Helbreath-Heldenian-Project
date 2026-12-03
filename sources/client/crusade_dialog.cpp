#include "crusade_dialog.h"
#include "game.h"
#include "sprite_id.h"
#include "game_fonts.h"
#include "text_lib_ext.h"
#include "input.h"
#include "screen_on_game.h"
#include "audio_manager.h"
#include <format>
#include <string>

using namespace hb::client::sprite_id;

void crusade_dialog::draw_mana_stone(short sX, short sY, const hb::client::crusade_map::map_view& view, int i)
{
	const hb::client::kit_point at = hb::client::crusade_map::to_map(view, m_game->on_game()->m_crusade_structure_info[i].x, m_game->on_game()->m_crusade_structure_info[i].y);
	draw_new_dialog_box(InterfaceNdCrusade, sX + at.x + 15, sY + at.y + 60, 40);
}

void crusade_dialog::draw_map_readout(short sX, short sY, const hb::client::crusade_map::map_view& view)
{
	const short mouse_x = static_cast<short>(hb::shared::input::get_mouse_x());
	const short mouse_y = static_cast<short>(hb::shared::input::get_mouse_y());
	double v1, v2, v3;
	int tX, tY;
	v1 = static_cast<double>(mouse_x - (sX + 15));
	v2 = static_cast<double>(view.map_x);
	v3 = (v2 * v1) / view.size_x;
	tX = static_cast<int>(v3);
	v1 = static_cast<double>(mouse_y - (sY + 60));
	v2 = static_cast<double>(view.map_y);
	v3 = (v2 * v1) / view.size_y;
	tY = static_cast<int>(v3);
	if (tX < 30) tX = 30;
	if (tY < 30) tY = 30;
	if (tX > view.map_x - 30) tX = view.map_x - 30;
	if (tY > view.map_y - 30) tY = view.map_y - 30;
	auto coordBuf = std::format("{},{}", tX, tY);
	const frame_layer layer(*this);   // the readout follows the mouse past the map's edge
	hb::shared::text::draw_text(GameFont::SprFont3_2, mouse_x + 10, mouse_y - 10, coordBuf.c_str(), hb::shared::text::TextStyle::with_two_point_shadow(GameColors::Yellow4x));
}

void crusade_dialog::draw_button(const ui_rect& area, int x, int y, int hover_frame, int frame)
{
	if (mouse_in(area))
		m_game->m_sprite[InterfaceNdCrusade]->draw(x, y, hover_frame);
	else m_game->m_sprite[InterfaceNdCrusade]->draw(x, y, frame);
}

void crusade_dialog::open_help(int text_id)
{
	disable_dialog_box(DialogBoxId::Text);
	enable_dialog_box(DialogBoxId::Text, text_id, 0, 0);
	audio_manager::get().play_game_sound(sound_type::effect, 14, 5);
}
