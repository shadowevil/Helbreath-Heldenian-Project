#include "dialog_box_status_overlay.h"
#include "build_flags.h"
#include "bitmap1_text_styles.h"
#include "game.h"
#include "global_def.h"
#include "game_fonts.h"
#include "text_lib_ext.h"
#include "input.h"
#include "localization.h"
#include "audio_manager.h"
#include "ui_edges.h"
#include <algorithm>
#include <cmath>
#include <format>
#include <numbers>
#include <string>

DialogBox_StatusOverlay::DialogBox_StatusOverlay(CGame* game)
	: IDialogBox(DialogBoxId::StatusOverlay, game)
{
	m_can_close_on_right_click = false;
	set_default_rect(0, 0, 0, 0);
}

std::string_view DialogBox_StatusOverlay::label(entry kind)
{
	switch (kind)
	{
	case entry::level_up: return hb::client::tr("ui.status_overlay.level_up");
	case entry::restart: return hb::client::tr("ui.button.restart");
	case entry::tester: return hb::client::tr("ui.status_overlay.tester");
	}
	return "";
}

bool DialogBox_StatusOverlay::is_active(entry kind) const
{
	const bool level_up = (m_game->m_player->m_hp > 0) && (m_game->m_player->m_lu_point > 0)
		&& !m_game->get_dialog_box_manager().is_enabled(DialogBoxId::LevelUpSetting);
	switch (kind)
	{
	case entry::level_up:
		return level_up;
	case entry::restart:
		return !level_up && (m_game->m_player->m_hp <= 0) && (m_game->m_restart_count == -1);
	case entry::tester:
#ifdef TESTER_ONLY
		return !m_game->get_dialog_box_manager().is_enabled(DialogBoxId::TesterMenu);
#else
		return false;
#endif
	}
	return false;
}

void DialogBox_StatusOverlay::on_update()
{
	// Keep the rows in arrival order: drop the ones that ended, append the ones that just started
	std::erase_if(m_rows, [this](const row& r) { return !is_active(r.kind); });
	for (entry kind : { entry::level_up, entry::restart, entry::tester })
	{
		const bool listed = std::ranges::any_of(m_rows, [kind](const row& r) { return r.kind == kind; });
		if (!listed && is_active(kind))
		{
			m_rows.push_back({ kind, {} });
		}
	}

	if (m_rows.empty())
	{
		m_size_x = 0;
		m_size_y = 0;
		return;
	}

	// Stack top to bottom (oldest first), each row right-aligned in the dialog
	int content_w = 0;
	for (row& r : m_rows)
	{
		const auto m = hb::shared::text::measure_text(GameFont::Bitmap1, label(r.kind));
		r.rect.w = m.width;
		r.rect.h = m.height;
		content_w = std::max(content_w, m.width);
	}
	const int dlg_w = content_w + padding * 2;
	int y = padding;
	for (row& r : m_rows)
	{
		r.rect.x = dlg_w - padding - r.rect.w;
		r.rect.y = y;
		y += r.rect.h + gap;
	}

	m_size_x = static_cast<short>(dlg_w);
	m_size_y = static_cast<short>(y - gap + padding);

	const int hud_top = LOGICAL_HEIGHT() - ICON_PANEL_HEIGHT();
	m_x = static_cast<short>(hb::client::ui_edges().right - m_size_x - margin_right);
	m_y = static_cast<short>(hud_top - above_hud - m_size_y);
}

void DialogBox_StatusOverlay::on_draw()
{
	if (m_rows.empty()) return;

	// A pulse: brightness rises and falls smoothly (raised cosine) instead of snapping back to dark
	const double phase = static_cast<double>(GameClock::get_time_ms() % pulse_period_ms) / pulse_period_ms;
	// The pulse is ours; its peak is 3.82's "Level Up" (PutString_SprFont tint 250,250,0, which saturates red and
	// green, d-048), the tint rising to the channels' full 31 / 63 and back, drawn as 3.82 drew the face
	const double rise = 0.5 * (1.0 - std::cos(2.0 * std::numbers::pi * phase));
	const auto style = hb::client::bitmap1_text::style(hb::client::bitmap1_text::from_tint(
		static_cast<int>(std::lround(31.0 * rise)), static_cast<int>(std::lround(63.0 * rise)), 0));

	for (const row& r : m_rows)
	{
		hb::shared::text::draw_text_aligned(GameFont::Bitmap1, m_x + r.rect.x, m_y + r.rect.y, r.rect.w, r.rect.h,
			label(r.kind), style, hb::shared::text::Align::Right);
	}
}

void DialogBox_StatusOverlay::handle_click(entry kind)
{
	switch (kind)
	{
	case entry::level_up:
		enable_dialog_box(DialogBoxId::LevelUpSetting, 0, 0, 0);
		break;
	case entry::restart:
	{
		m_game->m_restart_count = 5;
		m_game->m_restart_count_time = GameClock::get_time_ms();
		const std::string txt = hb::client::tr("ui.restart.countdown", {{"seconds", std::format("{}", m_game->m_restart_count)}});
		add_event_list(txt.c_str(), 10);
		break;
	}
	case entry::tester:
#ifdef TESTER_ONLY
		enable_dialog_box(DialogBoxId::TesterMenu, 0, 0, 0);
#endif
		break;
	}
	audio_manager::get().play_game_sound(sound_type::effect, 14, 5);
}

bool DialogBox_StatusOverlay::on_click()
{
	for (const row& r : m_rows)
	{
		if (mouse_in(r.rect))
		{
			handle_click(r.kind);
			return true;
		}
	}
	return true;
}
