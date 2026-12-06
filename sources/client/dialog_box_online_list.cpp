#include "dialog_box_online_list.h"
#include "chat_manager.h"
#include "config_manager.h"
#include "game.h"
#include "input.h"
#include "localization.h"
#include "panel_kit.h"
#include "player.h"
#include "render_helpers.h"
#include "game_timer.h"
#include "game_fonts.h"
#include "item_tooltip.h"
#include "text_input_manager.h"
#include "text_lib.h"
#include "packet/shared_packets.h"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <iterator>
#include <string_view>
#include <utility>

/// <summary>The online list dialog's layout, dialog-relative.</summary>
namespace hb::client::online_layout
{
	constexpr hb::client::kit_point size{600, 330};
	constexpr int column_x[] = {13, 207, 401};   // Aresden, Traveller, Elvine
	constexpr int panel_w = 170;
	constexpr int track_w = 15;
	constexpr int heading_y = 36;
	constexpr int panel_y = 54;
	constexpr int panel_h = 258;
	constexpr int row_top = 4;     // the first row's offset inside the panel
	constexpr int row_h = 15;
	constexpr int text_x = 6;      // a name's offset inside the panel
	constexpr int visible_rows = (panel_h - 2 * row_top) / row_h;
}

namespace online_layout = hb::client::online_layout;

DialogBox_OnlineList::DialogBox_OnlineList(CGame* game)
	: IDialogBox(DialogBoxId::OnlineList, game)
{
	set_default_rect(100, 100, online_layout::size.x, online_layout::size.y);
}

ui_rect DialogBox_OnlineList::panel_rect(int column)
{
	return {online_layout::column_x[column], online_layout::panel_y, online_layout::panel_w, online_layout::panel_h};
}

ui_rect DialogBox_OnlineList::track_rect(int column)
{
	return {online_layout::column_x[column] + online_layout::panel_w, online_layout::panel_y, online_layout::track_w,
		online_layout::panel_h};
}

ui_rect DialogBox_OnlineList::row_rect(int column, int row)
{
	return {online_layout::column_x[column], online_layout::panel_y + online_layout::row_top + row * online_layout::row_h,
		online_layout::panel_w, online_layout::row_h};
}

bool DialogBox_OnlineList::on_enable(int type, int64_t v1, int v2, std::string_view string)
{
	m_confirming = false;
	m_confirm_name.clear();
	m_was_typing = text_input_manager::get().is_active();
	return true;
}

bool DialogBox_OnlineList::receive_page(bool first_page, bool last_page, bool detail, std::uint32_t refresh_ms,
	std::vector<hb::client::online_player> players)
{
	if (first_page)
		m_pending.clear();
	std::move(players.begin(), players.end(), std::back_inserter(m_pending));
	if (!last_page)
		return false;

	m_players = std::move(m_pending);
	m_pending.clear();
	m_detail = detail;
	// A refresh of the open list keeps its scroll (clamped on the next draw) and any teleport question, which is by name
	if (!is_enabled())
		m_scroll.fill(0);
	if (!m_detail)
		m_confirming = false;
	m_has_list = true;
	build_columns();

	// The next refresh waits the server's whole cooldown from this arrival, so it never lands early (the server drops an
	// early one)
	m_refresh_ms = refresh_ms;
	m_last_list_ms = GameClock::get_time_ms();
	m_next_refresh_ms = m_last_list_ms + refresh_ms + refresh_margin_ms;
	return true;
}

bool DialogBox_OnlineList::show_cached()
{
	if (!m_has_list)
	{
		m_open_requested = true;
		return false;
	}
	if (!is_enabled())
		enable_dialog_box(DialogBoxId::OnlineList);
	const std::uint32_t now = GameClock::get_time_ms();
	// Unsigned difference: correct across the clock's wrap
	if (now - m_last_list_ms < m_refresh_ms)
		return true;
	// Stale: shown while this request brings the new list, which is also the open dialog's next refresh
	m_next_refresh_ms = now + m_refresh_ms;
	return false;
}

bool DialogBox_OnlineList::take_open_request()
{
	return std::exchange(m_open_requested, false);
}

void DialogBox_OnlineList::apply_delta(std::uint8_t op, hb::client::online_player player)
{
	if (!m_has_list)
		return;

	const auto found = std::ranges::find(m_players, player.name, &hb::client::online_player::name);
	if (op == hb::net::online_delta_op::left)
	{
		if (found == m_players.end())
			return;
		m_players.erase(found);
	}
	else if (found != m_players.end())
	{
		// Joined twice or changed: the side and flags are new, the detail stays until the next snapshot
		found->side = player.side;
		found->gm_tag = player.gm_tag;
		found->admin_invisible = player.admin_invisible;
	}
	else
	{
		player.detail_pending = m_detail;
		m_players.push_back(std::move(player));
	}
	build_columns();
}

bool DialogBox_OnlineList::on_disable()
{
	m_confirming = false;
	m_confirm_name.clear();
	return true;
}

void DialogBox_OnlineList::on_update()
{
	// Esc answers the teleport question No: only while this dialog is on top, and not while typing, where Esc ends the
	// chat line. The hotkey may end the input before this runs in the same frame, so typing counts the last frame's state
	// too: one Esc does one thing
	const bool typing_now = text_input_manager::get().is_active();
	const bool typing = typing_now || m_was_typing;
	m_was_typing = typing_now;
	if (m_confirming && !typing && m_game->get_dialog_box_manager().get_top_id() == DialogBoxId::OnlineList
		&& hb::shared::input::is_key_pressed(KeyCode::Escape))
	{
		m_confirming = false;
	}

	if (m_refresh_ms == 0)
		return;
	const std::uint32_t now = GameClock::get_time_ms();
	// Signed difference: correct across the clock's wrap
	if (static_cast<std::int32_t>(now - m_next_refresh_ms) < 0)
		return;
	// Quiet: the command goes straight to the server, with no chat line; a list that does not come is asked for again
	// after another interval
	hb::client::send_chat_message(m_game, "/online");
	m_next_refresh_ms = now + m_refresh_ms;
}

void DialogBox_OnlineList::build_columns()
{
	for (auto& column : m_columns)
		column.clear();

	for (int i = 0; i < static_cast<int>(m_players.size()); i++)
	{
		// Aresden left, Traveller in the middle, Elvine right
		const std::uint8_t side = m_players[i].side;
		const int column = (side == 1) ? 0 : (side == 2) ? 2 : 1;
		m_columns[column].push_back(i);
	}

	// By name, case ignored, compared in place
	const auto name_less = [&](int a, int b)
	{
		return std::ranges::lexicographical_compare(m_players[a].name, m_players[b].name, [](unsigned char l, unsigned char r)
		{
			return std::tolower(l) < std::tolower(r);
		});
	};
	for (auto& column : m_columns)
		std::ranges::sort(column, name_less);
}

int DialogBox_OnlineList::scroll_range(int column) const
{
	return (std::max)(0, static_cast<int>(m_columns[column].size()) - online_layout::visible_rows);
}

const hb::client::online_player* DialogBox_OnlineList::player_under_mouse(int column) const
{
	if (!mouse_in(panel_rect(column)))
		return nullptr;
	const auto& rows = m_columns[column];
	for (int row = 0; row < online_layout::visible_rows; row++)
	{
		const int index = m_scroll[column] + row;
		if (index >= static_cast<int>(rows.size()))
			break;
		if (mouse_in(row_rect(column, row)))
			return &m_players[rows[index]];
	}
	return nullptr;
}

void DialogBox_OnlineList::on_draw()
{
	const bool transparent = config_manager::get().is_dialog_transparency_enabled();
	const hb::client::kit_dialog kit(m_game->get_panel_kit(), online_layout::size, hb::client::kit_point{m_x, m_y},
		hb::client::dialog_alpha(transparent));
	kit.title(hb::client::tr("ui.online.title"), 19, {144, 16, 12}, "divider_wave", 14);

	m_hint_index = -1;
	handle_scroll_input(kit);
	for (int column = 0; column < column_count; column++)
		draw_column(kit, column);
	if (m_confirming)
		draw_confirm();
}

void DialogBox_OnlineList::handle_scroll_input(const hb::client::kit_dialog& kit)
{
	// The teleport question takes all input: no wheel and no drag on the list beneath it
	const bool on_top = m_game->get_dialog_box_manager().get_top_id() == DialogBoxId::OnlineList && !m_confirming;
	const bool left_down = hb::shared::input::is_mouse_button_down(hb::shared::input::MouseButton::Left);
	if (!left_down || !on_top)
	{
		m_is_scroll_selected = false;
		m_drag_column = -1;
	}
	if (!on_top)
		return;

	const short wheel_delta = hb::shared::input::get_mouse_wheel_delta();
	for (int column = 0; column < column_count; column++)
	{
		const bool over_column = mouse_in(panel_rect(column)) || mouse_in(track_rect(column));
		if (over_column && wheel_delta != 0)
		{
			// A notched wheel moves a row a notch; a fine one (trackpad) moves by its size
			const int steps = (std::abs(wheel_delta) >= 30) ? wheel_delta / 30 : (wheel_delta > 0 ? 1 : -1);
			m_scroll[column] -= steps;
		}
		// on_press took this column's thumb: the drag holds it until the button is let go, wherever the mouse goes
		if (m_drag_column == column)
		{
			const float pos = kit.scrollbar_pos_at(to_kit(track_rect(column)), hb::shared::input::get_mouse_y());
			m_scroll[column] = static_cast<int>(std::lround(pos * scroll_range(column)));
		}
		m_scroll[column] = std::clamp(m_scroll[column], 0, scroll_range(column));
	}
}

void DialogBox_OnlineList::draw_column(const hb::client::kit_dialog& kit, int column)
{
	static constexpr std::string_view heading_keys[] = {"ui.online.column.aresden", "ui.online.column.traveller",
		"ui.online.column.elvine"};
	const auto& rows = m_columns[column];
	const ui_rect panel = panel_rect(column);
	const ui_rect track = track_rect(column);

	{
		// The heading, inset and scrollbar are frame parts: drawn under the frame clip, not the last column's panel clip
		frame_layer layer(*this);
		const std::string count = std::to_string(rows.size());
		put_aligned_string(m_x + panel.x, m_x + track.x + track.w, m_y + online_layout::heading_y,
			hb::client::tr(heading_keys[column], {{"count", count}}), hb::client::dialog_text::role::heading);
		kit.inset(to_kit(panel));
		const int range = scroll_range(column);
		kit.scrollbar(to_kit(track), (range > 0) ? static_cast<float>(m_scroll[column]) / static_cast<float>(range) : 0.0f);
	}

	clip_content(m_x, m_y, to_kit(panel));
	const hb::client::online_player* hovered = m_confirming ? nullptr : player_under_mouse(column);
	for (int row = 0; row < online_layout::visible_rows; row++)
	{
		const int index = m_scroll[column] + row;
		if (index >= static_cast<int>(rows.size()))
			break;
		const hb::client::online_player& player = m_players[rows[index]];
		const ui_rect r = row_rect(column, row);
		int x = m_x + r.x + online_layout::text_x;
		const int y = m_y + r.y;
		if (player.gm_tag)
			x += RenderHelpers::draw_gm_name_tag(*m_game, x, y);

		if (player.admin_invisible)
		{
			// Only a GM viewer is sent an admin-invisible GM: dimmed, marked
			put_string(x, y, hb::client::tr("ui.online.invisible_name", {{"name", player.name}}),
				hb::client::dialog_text::role::disabled);
		}
		else
		{
			const bool lit = m_detail && (&player == hovered);
			put_string(x, y, player.name, lit ? hb::client::dialog_text::role::selected : hb::client::dialog_text::role::value);
		}
	}

	// The tooltip is drawn in the hint pass (draw_custom_hint), over every dialog
	if (m_detail && hovered != nullptr)
		m_hint_index = static_cast<int>(hovered - m_players.data());
}

/// <summary>The detail tooltip's layout and colours: the item tooltip's box, font, row height and colours (the title in
/// white, the facts in light grey, the values in white as the HUD's bar numbers, the action in the description grey).</summary>
namespace hb::client::online_hint
{
	constexpr int section_gap = 4;   // between the title, the facts, the vitals, the stats and the action
	constexpr int value_gap = 6;     // between a label and its value column
	constexpr int cell_gap = 14;     // between two stat cells of a row
	constexpr int row_h = item_tooltip::line_height;
}

namespace online_hint = hb::client::online_hint;

void DialogBox_OnlineList::draw_pending_hint(const hb::client::online_player& player) const
{
	using hb::shared::text::measure_drawn_width;
	const int tag_w = player.gm_tag ? RenderHelpers::gm_name_tag_advance(*m_game) : 0;
	const std::string pending = hb::client::tr("ui.online.hint.detail_pending");
	const std::string action = hb::client::tr("ui.online.hint.teleport");
	const int content_w = (std::max)({tag_w + measure_drawn_width(GameFont::Default, player.name),
		measure_drawn_width(GameFont::Default, pending), measure_drawn_width(GameFont::Default, action)});
	const int w = content_w + 2 * item_tooltip::padding_x;
	const int h = 3 * online_hint::row_h + 2 * online_hint::section_gap + 2 * item_tooltip::padding_y;
	const hb::client::kit_point at = hint_position(w, h);
	item_tooltip::draw_box(at.x, at.y, w, h, *m_game->m_Renderer);

	const auto text = [](int x, int y, std::string_view s, const hb::shared::render::Color& c)
	{
		hb::shared::text::draw_text(GameFont::Default, x, y, s, hb::shared::text::TextStyle::with_shadow(c));
	};
	const int x = at.x + item_tooltip::padding_x;
	int y = at.y + item_tooltip::padding_y;
	const int name_x = player.gm_tag ? x + RenderHelpers::draw_gm_name_tag(*m_game, x, y) : x;
	text(name_x, y, player.name, GameColors::UIWhite);
	y += online_hint::row_h + online_hint::section_gap;
	text(x, y, pending, GameColors::InfoGrayLight);
	y += online_hint::row_h + online_hint::section_gap;
	text(x, y, action, GameColors::UIDescription);
}

bool DialogBox_OnlineList::draw_custom_hint() const
{
	if (m_hint_index < 0 || m_hint_index >= static_cast<int>(m_players.size()))
		return false;
	const hb::client::online_player& player = m_players[m_hint_index];
	if (player.detail_pending)
	{
		// Joined since the last snapshot: its detail comes with the next one
		draw_pending_hint(player);
		return true;
	}

	using hb::client::tr;
	using hb::shared::text::measure_drawn_width;
	const auto width = [](std::string_view s) { return measure_drawn_width(GameFont::Default, s); };
	const auto number = [](int value) { return std::to_string(value); };
	static constexpr std::string_view side_keys[] = {"ui.online.side.traveller", "ui.online.side.aresden",
		"ui.online.side.elvine"};
	const std::string_view side_key = side_keys[player.side <= 2 ? player.side : 0];

	// The rows' texts
	const std::string facts[] = {
		tr("ui.online.hint.level_side", {{"level", number(player.level)}, {"side", tr(side_key)}}),
		tr("ui.online.hint.location", {{"map", player.map_name}, {"x", number(player.x)}, {"y", number(player.y)}})};
	const std::string vital_labels[] = {tr("ui.online.hint.hp"), tr("ui.online.hint.mp"), tr("ui.online.hint.sp")};
	const std::string vital_values[] = {
		tr("ui.online.hint.vital", {{"value", number(player.hp)}, {"max", number(player.max_hp)}}),
		tr("ui.online.hint.vital", {{"value", number(player.mp)}, {"max", number(player.max_mp)}}),
		tr("ui.online.hint.vital", {{"value", number(player.sp)}, {"max", number(player.max_sp)}})};
	const std::string stat_labels[] = {tr("ui.online.hint.str"), tr("ui.online.hint.vit"), tr("ui.online.hint.dex"),
		tr("ui.online.hint.int"), tr("ui.online.hint.mag"), tr("ui.online.hint.chr")};
	const std::string stat_values[] = {number(player.str), number(player.vit), number(player.dex), number(player.intel),
		number(player.mag), number(player.charisma)};
	const std::string action = tr("ui.online.hint.teleport");

	// Column widths: every label column as wide as its widest label, every value column as its widest value
	const auto widest = [&](const auto& texts)
	{
		int w = 0;
		for (const std::string& s : texts)
			w = (std::max)(w, width(s));
		return w;
	};
	const int vital_label_w = widest(vital_labels);
	const int vital_value_w = widest(vital_values);
	const int stat_label_w = widest(stat_labels);
	const int stat_value_w = widest(stat_values);
	const int cell_w = stat_label_w + online_hint::value_gap + stat_value_w;
	const int tag_w = player.gm_tag ? RenderHelpers::gm_name_tag_advance(*m_game) : 0;
	const int content_w = (std::max)({tag_w + width(player.name), widest(facts),
		vital_label_w + online_hint::value_gap + vital_value_w, 3 * cell_w + 2 * online_hint::cell_gap, width(action)});

	// Title, 2 facts, 3 vitals, 2 stat rows, the action: 9 rows in 5 sections
	const int w = content_w + 2 * item_tooltip::padding_x;
	const int h = 9 * online_hint::row_h + 4 * online_hint::section_gap + 2 * item_tooltip::padding_y;
	const hb::client::kit_point at = hint_position(w, h);
	item_tooltip::draw_box(at.x, at.y, w, h, *m_game->m_Renderer);

	const auto text = [](int x, int y, std::string_view s, const hb::shared::render::Color& c)
	{
		hb::shared::text::draw_text(GameFont::Default, x, y, s, hb::shared::text::TextStyle::with_shadow(c));
	};
	// A value right-aligned in its column, so the numbers line up
	const auto value = [&](int right, int y, std::string_view s) { text(right - width(s), y, s, GameColors::UIWhite); };
	const int x = at.x + item_tooltip::padding_x;
	int y = at.y + item_tooltip::padding_y;

	const int name_x = player.gm_tag ? x + RenderHelpers::draw_gm_name_tag(*m_game, x, y) : x;
	text(name_x, y, player.name, GameColors::UIWhite);
	y += online_hint::row_h + online_hint::section_gap;

	for (const std::string& fact : facts)
	{
		text(x, y, fact, GameColors::InfoGrayLight);
		y += online_hint::row_h;
	}
	y += online_hint::section_gap;

	const int vital_right = x + vital_label_w + online_hint::value_gap + vital_value_w;
	for (int i = 0; i < 3; i++)
	{
		text(x, y, vital_labels[i], GameColors::InfoGrayLight);
		value(vital_right, y, vital_values[i]);
		y += online_hint::row_h;
	}
	y += online_hint::section_gap;

	// STR VIT DEX, then INT MAG CHR
	for (int row = 0; row < 2; row++)
	{
		for (int cell = 0; cell < 3; cell++)
		{
			const int i = row * 3 + cell;
			const int cell_x = x + cell * (cell_w + online_hint::cell_gap);
			text(cell_x, y, stat_labels[i], GameColors::InfoGrayLight);
			value(cell_x + cell_w, y, stat_values[i]);
		}
		y += online_hint::row_h;
	}
	y += online_hint::section_gap;

	text(x, y, action, GameColors::UIDescription);
	return true;
}

void DialogBox_OnlineList::draw_confirm()
{
	// A modal box at the dialog's centre, opaque whatever the transparency setting (as the system menu's display
	// question): it is drawn over the columns, as a frame part, and its question is clipped to its inset
	const int box_x = m_x + confirm_box.x;
	const int box_y = m_y + confirm_box.y;
	{
		frame_layer layer(*this);
		const hb::client::kit_dialog box(m_game->get_panel_kit(), hb::client::kit_point{confirm_box.w, confirm_box.h},
			hb::client::kit_point{box_x, box_y}, 1.0f, hb::client::panel_style{"stone_cloth", "wood_light", "rivet"});
		box.inset(confirm_inset);
		box.button(hb::client::button_layout::small, hb::client::tr("ui.button.yes"),
			{btn_yes.x - confirm_box.x, btn_yes.y - confirm_box.y}, mouse_in(btn_yes));
		box.button(hb::client::button_layout::small, hb::client::tr("ui.button.no"),
			{btn_no.x - confirm_box.x, btn_no.y - confirm_box.y}, mouse_in(btn_no));
	}
	clip_content(box_x, box_y, confirm_inset);
	put_wrapped_string(box_x + confirm_inset.x, box_x + confirm_inset.x + confirm_inset.w,
		box_y + confirm_inset.y + 18, hb::client::tr("ui.online.confirm_teleport", {{"name", m_confirm_name}}),
		hb::client::dialog_text::role::heading);
}

bool DialogBox_OnlineList::on_click()
{
	if (m_confirming)
	{
		if (mouse_in(btn_yes))
		{
			// Not sent (a teleport request is pending): the question stays, with a notice, for another try
			if (hb::client::send_chat_message(m_game, "/goto " + m_confirm_name))
				m_confirming = false;
			else
				add_event_list(hb::client::tr("ui.online.teleport_not_sent"), 10);
		}
		else if (mouse_in(btn_no))
		{
			m_confirming = false;
		}
		// Modal: a click anywhere else on the dialog is taken and does nothing
		return true;
	}

	// Teleporting is offered only with the GM detail, which the server sends a GM in GM mode alone
	if (!m_detail)
		return false;
	for (int column = 0; column < column_count; column++)
	{
		const hb::client::online_player* player = player_under_mouse(column);
		if (player == nullptr || player->name == m_game->m_player->m_player_name)
			continue;
		m_confirm_name = player->name;
		m_confirming = true;
		return true;
	}
	return false;
}

PressResult DialogBox_OnlineList::on_press()
{
	// The question's box cannot be dragged (a press on it starts no drag); the dialog around it still can, and the box
	// moves with it
	if (m_confirming)
		return mouse_in(confirm_box) ? PressResult::ScrollClaimed : PressResult::Normal;
	for (int column = 0; column < column_count; column++)
	{
		if (mouse_in(track_rect(column)))
		{
			// The press takes this column's thumb (handle_scroll_input drags it); the manager sets m_is_scroll_selected
			m_drag_column = column;
			m_is_scroll_selected = true;
			return PressResult::ScrollClaimed;
		}
	}
	return PressResult::Normal;
}
