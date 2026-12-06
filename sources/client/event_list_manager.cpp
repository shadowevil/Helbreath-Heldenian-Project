#include "event_list_manager.h"
#include "game.h"
#include "game_fonts.h"
#include "text_lib_ext.h"
#include "game_timer.h"
#include "lan_eng.h"
#include "localization.h"
#include "screen_on_game.h"
#include "ui_edges.h"
#include "render_helpers.h"
#include <algorithm>
#include <optional>
#include <span>

event_list_manager& event_list_manager::get()
{
	static event_list_manager instance;
	return instance;
}

void event_list_manager::set_game(CGame* game)
{
	m_game = game;
}

/// <summary>Drops a list's oldest line and puts the new one last (the newest, drawn lowest).</summary>
/// <tags>event list</tags>
static void push_event(std::span<EventEntry> list, std::string_view txt, char color, bool gm)
{
	std::move(list.begin() + 1, list.end(), list.begin());
	list.back() = EventEntry{ GameClock::get_time_ms(), color, std::string(txt), gm };
}

void event_list_manager::add_event(std::string_view txt, char color, bool dup_allow, bool gm)
{
	if ((dup_allow == false) && (m_events[5].txt == txt)) return;
	push_event((color == 10) ? std::span<EventEntry>(m_events2) : std::span<EventEntry>(m_events), txt, color, gm);
}

void event_list_manager::add_event_top(std::string_view txt, char color, bool gm)
{
	push_event(m_events, txt, color, gm);
}

void event_list_manager::clear()
{
	for (auto& event : m_events) event = {};
	for (auto& event : m_events2) event = {};
}

/// <summary>Returns the text colour of an event line's colour code; none for a code that draws nothing.</summary>
/// <tags>event list, chat colour</tags>
static std::optional<hb::shared::render::Color> event_color(char color)
{
	switch (color)
	{
	case 0: return GameColors::UINearWhite;
	case 1: return GameColors::ChatEventGreen;
	case 2: return GameColors::UIWorldChat;
	case 3: return GameColors::UIFactionChat;
	case 4: return GameColors::UIPartyChat;
	case hb::shared::owner::Slime: return GameColors::UIGameMasterChat;
	case hb::shared::owner::Howard: return GameColors::UINormalChat;
	default: return std::nullopt;
	}
}

/// <summary>Draws one event line at (x, y) in its colour, the GM tag first when the line has one.</summary>
/// <tags>event list, gm tag</tags>
static void draw_event(CGame& game, const EventEntry& event, int x, int y)
{
	const auto color = event_color(event.color);
	if (!color) return;
	const int text_x = event.gm ? x + RenderHelpers::draw_gm_name_tag(game, x, y) : x;
	hb::shared::text::draw_text(GameFont::Default, text_x, y, event.txt, hb::shared::text::TextStyle::with_shadow(*color));
}

void event_list_manager::show_events(uint32_t time)
{
	int i;
	int baseY = EVENTLIST2_BASE_Y();
	// Both lists hug the window's left edge (the UI rect's x 10 at 4:3)
	const int text_x = hb::client::ui_edges().left + 10;
	m_game->m_Renderer->begin_text_batch();
	// uint32_t subtraction wraps safely — expired events (time far in the past) produce
	// large differences that exceed 5000, so the comparison remains correct across wrap
	for (i = 0; i < 6; i++)
		if ((time - m_events[i].time) < 5000)
			draw_event(*m_game, m_events[i], text_x, 10 + i * 15);

	for (i = 0; i < 6; i++)
		if ((time - m_events2[i].time) < 5000)
			draw_event(*m_game, m_events2[i], text_x, baseY + i * 15);
	if (m_game->on_game()->m_skill_using_status == true)
	{
		const std::string& skill_status_text = hb::client::tr("ui.event_list.skill_active");
		int text_w = hb::shared::text::GetTextRenderer()->measure_text(skill_status_text).width;
		int text_x = (LOGICAL_WIDTH() - text_w) / 2;
		int text_y = LOGICAL_HEIGHT() / 2 + 45;
		hb::shared::text::draw_text(GameFont::Default, text_x, text_y, skill_status_text, hb::shared::text::TextStyle::with_shadow(GameColors::UINearWhite));
	}
	m_game->m_Renderer->end_text_batch();
}
