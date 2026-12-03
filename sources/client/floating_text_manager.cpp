#include "floating_text_manager.h"
#include "map_data.h"
#include "renderer.h"
#include "game_fonts.h"
#include "text_lib_ext.h"
#include "config_manager.h"
#include "action_id.h"
#include "game/action/action_result.h"
#include "audio_manager.h"
#include "game_geometry.h"
#include "localization.h"
#include "world_overlay_queue.h"
#include "util/utf8.h"
#include <algorithm>
#include <array>
#include <string>
#include <string_view>


using namespace hb::shared::action;

/// <summary>Checks whether a caption can use the legacy ASCII pixel face.</summary>
static bool is_ascii_caption(std::string_view text)
{
	return std::ranges::all_of(text, [](unsigned char byte) { return byte < 128; });
}

// ---------------------------------------------------------------
// Slot management
// ---------------------------------------------------------------

int floating_text_manager::find_free_slot() const
{
	for (int i = 1; i < max_messages; i++)
		if (!m_messages[i])
			return i;
	return 0;
}

int floating_text_manager::bind_to_tile(int index, int object_id, CMapData* map_data, short sX, short sY)
{
	m_messages[index]->m_object_id = object_id;
	if (!map_data->set_chat_msg_owner(static_cast<uint16_t>(object_id), sX, sY, index))
	{
		m_messages[index].reset();
		return 0;
	}
	return index;
}

// ---------------------------------------------------------------
// Add methods
// ---------------------------------------------------------------

int floating_text_manager::add_chat_text(std::string_view msg, uint32_t time, int object_id,
                                      CMapData* map_data, short sX, short sY)
{
	int i = find_free_slot();
	if (i == 0) return 0;
	m_messages[i] = std::make_unique<floating_text>(chat_text_type::player_chat, msg, time);
	return bind_to_tile(i, object_id, map_data, sX, sY);
}

int floating_text_manager::add_damage_text(damage_text_type eType, std::string_view msg, uint32_t time,
                                        int object_id, CMapData* map_data)
{
	int i = find_free_slot();
	if (i == 0) return 0;
	m_messages[i] = std::make_unique<floating_text>(eType, msg, time);
	return bind_to_tile(i, object_id, map_data, -10, -10);
}

int floating_text_manager::add_notify_text(notify_text_type eType, std::string_view msg, uint32_t time,
                                        int object_id, CMapData* map_data)
{
	int i = find_free_slot();
	if (i == 0) return 0;
	m_messages[i] = std::make_unique<floating_text>(eType, msg, time);
	return bind_to_tile(i, object_id, map_data, -10, -10);
}

int floating_text_manager::add_damage_from_value(int damage, uint8_t flags, bool last_hit, uint32_t time,
                                             int object_id, CMapData* map_data)
{
	std::string txt;

	if (flags == damage_flag::immune)
	{
		txt = hb::client::tr("combat.floating.immune");
		audio_manager::get().play_game_sound(sound_type::character, 17, 0, 0);
		return add_damage_text(damage_text_type::Medium, txt, time, object_id, map_data);
	}
	if (flags == damage_flag::magic_failed)
	{
		txt = hb::client::tr("combat.floating.failed");
		audio_manager::get().play_game_sound(sound_type::character, 17, 0, 0);
		return add_damage_text(damage_text_type::Medium, txt, time, object_id, map_data);
	}
	if (damage > 128)
	{
		txt = hb::client::tr("combat.floating.critical");
		return add_damage_text(damage_text_type::Large, txt, time, object_id, map_data);
	}
	if (damage > 0)
	{
		if (last_hit && damage >= 12)
			txt = hb::client::tr("combat.floating.damage_emphasis", {{"damage", std::to_string(damage)}});
		else
			txt = hb::client::tr("combat.floating.damage", {{"damage", std::to_string(damage)}});

		damage_text_type eType;
		if (damage < 12)       eType = damage_text_type::Small;
		else if (damage < 40)  eType = damage_text_type::Medium;
		else                    eType = damage_text_type::Large;
		return add_damage_text(eType, txt, time, object_id, map_data);
	}
	return 0;
}

// ---------------------------------------------------------------
// Removal / cleanup
// ---------------------------------------------------------------

void floating_text_manager::remove_by_object_id(int object_id)
{
	for (int i = 1; i < max_messages; i++)
		if (m_messages[i] && m_messages[i]->m_object_id == object_id)
			m_messages[i].reset();
}

void floating_text_manager::release_expired(uint32_t time)
{
	for (int i = 1; i < max_messages; i++)
	{
		if (!m_messages[i]) continue;
		const auto& params = m_messages[i]->get_params();
		uint32_t total = params.m_lifetime_ms + params.m_show_delay_ms;
		if ((time - m_messages[i]->m_time) > total)
			m_messages[i].reset();
	}
}

void floating_text_manager::clear(int index)
{
	if (index >= 0 && index < max_messages)
		m_messages[index].reset();
}

void floating_text_manager::clear_all()
{
	for (int i = 0; i < max_messages; i++)
		m_messages[i].reset();
}

// ---------------------------------------------------------------
// Access / position updates
// ---------------------------------------------------------------

floating_text* floating_text_manager::get(int index)
{
	if (index >= 0 && index < max_messages)
		return m_messages[index].get();
	return nullptr;
}

void floating_text_manager::update_position(int index, short sX, short sY, hb::shared::render::world_offset shift)
{
	if (index >= 0 && index < max_messages && m_messages[index])
	{
		floating_text& msg = *m_messages[index];
		msg.m_x = sX;
		msg.m_y = sY;
		msg.m_anchor_shift_x = shift.x;
		msg.m_anchor_shift_y = shift.y;
	}
}

bool floating_text_manager::is_valid(int index, int object_id) const
{
	if (index < 0 || index >= max_messages) return false;
	return m_messages[index] && m_messages[index]->m_object_id == object_id;
}

bool floating_text_manager::is_occupied(int index) const
{
	if (index < 0 || index >= max_messages) return false;
	return m_messages[index] != nullptr;
}

// ---------------------------------------------------------------
// Drawing
// ---------------------------------------------------------------

void floating_text_manager::queue_visible(short min_x, short min_y, short max_x, short max_y,
                                        hb::client::world_overlay_queue& queue) const
{
	for (int i = 0; i < max_messages; i++)
	{
		if (!m_messages[i]) continue;
		if (m_messages[i]->m_x < min_x || m_messages[i]->m_x > max_x ||
		    m_messages[i]->m_y < min_y || m_messages[i]->m_y > max_y)
			continue;
		queue.add_floating_text(i, {m_messages[i]->m_x, m_messages[i]->m_y},
			m_messages[i]->m_anchor_shift_x, m_messages[i]->m_anchor_shift_y);
	}
}

void floating_text_manager::draw_single(int index, short sX, short sY,
                                      uint32_t cur_time, hb::shared::render::IRenderer* renderer)
{
	if (index < 0 || index >= max_messages || !m_messages[index]) return;
	draw_message(*m_messages[index], sX, sY, cur_time, renderer);
}

/// <summary>Draws one message at the anchor: nothing until its show delay passes, then it rises by linear interpolation and is drawn in the sprite-font, spell-cast shout or wrapped-text path.</summary>
/// <tags>chat bubble, damage numbers, spell shout, 3.82 match</tags>
void floating_text_manager::draw_message(const floating_text& msg, short sX, short sY,
                                       uint32_t cur_time, hb::shared::render::IRenderer* renderer)
{
	const auto& params = msg.get_params();

	uint32_t elapsed = cur_time - msg.m_time;
	if (elapsed < params.m_show_delay_ms) return;
	uint32_t visible = elapsed - params.m_show_delay_ms;

	int rise;
	if (params.m_rise_duration_ms <= 0 || static_cast<int>(visible) >= params.m_rise_duration_ms)
		rise = params.m_rise_pixels;
	else
		rise = static_cast<int>((visible * params.m_rise_pixels) / params.m_rise_duration_ms);
	// 3.82's default iLoc: 10 until 352 ms, then 9
	constexpr int settle_hold_ms = 32;
	if (params.m_settle_back && static_cast<int>(visible) > params.m_rise_duration_ms + settle_hold_ms)
		rise = params.m_rise_pixels - 1;

	bool is_trans = (config_manager::get().get_detail_level() != 0);

	if (params.m_use_sprite_font)
	{
		constexpr int code_points_per_line = 20;
		constexpr int line_step = 16;
		std::array<std::string_view, 3> lines;
		std::string_view remaining = msg.m_text;
		std::size_t line_count = 0;
		while (!remaining.empty() && line_count < lines.size())
		{
			std::size_t bytes = 0;
			for (int i = 0; i < code_points_per_line && bytes < remaining.size(); ++i)
				bytes += hb::shared::utf8::first_size(remaining.substr(bytes));
			lines[line_count++] = remaining.substr(0, bytes);
			remaining.remove_prefix(bytes);
		}

		const bool use_pixel_face = is_ascii_caption(msg.m_text);
		const int font_id = use_pixel_face ? GameFont::SprFont3_0 + params.m_font_offset : GameFont::Default;
		const int base_y = sY - params.m_start_offset_y - rise;
		auto style = is_trans
			? hb::shared::text::TextStyle::from_color(GameColors::Yellow2x).with_alpha(0.7f).with_additive()
			: hb::shared::text::TextStyle::with_two_point_shadow(GameColors::Yellow2x).with_additive();
		if (!use_pixel_face)
			style = style.with_font_size(17 - 2 * params.m_font_offset).with_weight(hb::shared::text::font_weight::bold);

		const int pixel_x = sX - 4 * static_cast<int>(lines.front().size());
		for (std::size_t i = 0; i < line_count; ++i)
		{
			const int x = use_pixel_face ? pixel_x : sX - hb::shared::text::measure_text(font_id, lines[i], style).width / 2;
			const int y = base_y - line_step * static_cast<int>(line_count - i - 1);
			hb::shared::text::draw_text(font_id, x, y, lines[i], style);
		}
	}
	else if (msg.m_category == floating_text::Category::Notify &&
	         msg.m_notify_type == notify_text_type::magic_cast_name)
	{
		// The English 3.82 shout uses the large red sprite font over its two-point shadow (HH-0163).
		const bool use_pixel_face = is_ascii_caption(msg.m_text);
		const int font_id = use_pixel_face ? GameFont::SprFont3_0 : GameFont::Default;
		auto style = hb::shared::text::TextStyle::with_two_point_shadow(params.m_color).with_additive();
		if (!use_pixel_face)
			style = style.with_font_size(17).with_weight(hb::shared::text::font_weight::bold);
		const int x = sX - hb::shared::text::measure_text(font_id, msg.m_text, style).width / 2;
		const int y = sY - params.m_start_offset_y - rise;
		hb::shared::text::draw_text(font_id, x, y, msg.m_text, style);
	}
	else
	{
		const std::string_view text = msg.m_text;
		hb::shared::render::Color rgb = params.m_color;

		// 3.82 (DrawChatMsgBox default case): the 160 px wide box's top is 65 px above the anchor, 18 px higher for
		// each 160 px of the whole string's width (Size.cx / 160, up to 3); the box's bottom is the anchor
		constexpr int wrap_width = 160;
		constexpr int line_step = 18;
		const int extra_lines = (std::min)(hb::shared::text::measure_text(GameFont::Default, text).width / wrap_width, 3);
		// GDI drew the cell from the box top, the ink of capitals and ascenders 3 px below it (Comic Sans MS 16, measured);
		// the wrapped draw puts the ink top on the box top, so the box moves down by that much
		constexpr int gdi_ink_top = 3;
		const int box_height = params.m_start_offset_y + line_step * extra_lines;
		const int box_y = sY - box_height - rise + gdi_ink_top;

		auto black = hb::shared::text::TextStyle::from_color(hb::shared::render::Color::Black());
		hb::shared::text::draw_text_wrapped(GameFont::Default, sX - 80 + 1, box_y, 160, box_height, text, black, hb::shared::text::Align::TopCenter);
		hb::shared::text::draw_text_wrapped(GameFont::Default, sX - 80, box_y + 1, 160, box_height, text, black, hb::shared::text::Align::TopCenter);
		hb::shared::text::draw_text_wrapped(GameFont::Default, sX - 80, box_y, 160, box_height, text, hb::shared::text::TextStyle::from_color(rgb), hb::shared::text::Align::TopCenter);
	}
}
