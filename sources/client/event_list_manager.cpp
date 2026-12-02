#include "event_list_manager.h"
#include "game.h"
#include "game_fonts.h"
#include "text_lib_ext.h"
#include "game_timer.h"
#include "lan_eng.h"
#include "localization.h"
#include "screen_on_game.h"
#include "ui_edges.h"

event_list_manager& event_list_manager::get()
{
	static event_list_manager instance;
	return instance;
}

void event_list_manager::set_game(CGame* game)
{
	m_game = game;
}

void event_list_manager::add_event(std::string_view txt, char color, bool dup_allow)
{
	int i;
	if ((dup_allow == false) && (m_events[5].txt == txt)) return;
	if (color == 10)
	{
		for (i = 1; i < 6; i++)
		{
			m_events2[i - 1].txt = m_events2[i].txt;
			m_events2[i - 1].color = m_events2[i].color;
			m_events2[i - 1].time = m_events2[i].time;
		}
		m_events2[5].txt = txt;
		m_events2[5].color = color;
		m_events2[5].time = GameClock::get_time_ms();
	}
	else
	{
		for (i = 1; i < 6; i++)
		{
			m_events[i - 1].txt = m_events[i].txt;
			m_events[i - 1].color = m_events[i].color;
			m_events[i - 1].time = m_events[i].time;
		}
		m_events[5].txt = txt;
		m_events[5].color = color;
		m_events[5].time = GameClock::get_time_ms();
	}
}

void event_list_manager::add_event_top(std::string_view txt, char color)
{
	for (int i = 1; i < 6; i++)
	{
		m_events[i - 1].txt = m_events[i].txt;
		m_events[i - 1].color = m_events[i].color;
		m_events[i - 1].time = m_events[i].time;
	}
	m_events[5].txt = txt;
	m_events[5].color = color;
	m_events[5].time = GameClock::get_time_ms();
}

void event_list_manager::clear()
{
	for (auto& event : m_events) event = {};
	for (auto& event : m_events2) event = {};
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
		{
			switch (m_events[i].color) {
			case 0:
				hb::shared::text::draw_text(GameFont::Default, text_x, 10 + i * 15, m_events[i].txt, hb::shared::text::TextStyle::with_shadow(GameColors::UINearWhite));
				break;
			case 1:
				hb::shared::text::draw_text(GameFont::Default, text_x, 10 + i * 15, m_events[i].txt, hb::shared::text::TextStyle::with_shadow(GameColors::ChatEventGreen));
				break;
			case 2:
				hb::shared::text::draw_text(GameFont::Default, text_x, 10 + i * 15, m_events[i].txt, hb::shared::text::TextStyle::with_shadow(GameColors::UIWorldChat));
				break;
			case 3:
				hb::shared::text::draw_text(GameFont::Default, text_x, 10 + i * 15, m_events[i].txt, hb::shared::text::TextStyle::with_shadow(GameColors::UIFactionChat));
				break;
			case 4:
				hb::shared::text::draw_text(GameFont::Default, text_x, 10 + i * 15, m_events[i].txt, hb::shared::text::TextStyle::with_shadow(GameColors::UIPartyChat));
				break;
			case hb::shared::owner::Slime:
				hb::shared::text::draw_text(GameFont::Default, text_x, 10 + i * 15, m_events[i].txt, hb::shared::text::TextStyle::with_shadow(GameColors::UIGameMasterChat));
				break;
			case hb::shared::owner::Howard:
				hb::shared::text::draw_text(GameFont::Default, text_x, 10 + i * 15, m_events[i].txt, hb::shared::text::TextStyle::with_shadow(GameColors::UINormalChat));
				break;
			}
		}

	for (i = 0; i < 6; i++)
		if ((time - m_events2[i].time) < 5000)
		{
			switch (m_events2[i].color) {
			case 0:
				hb::shared::text::draw_text(GameFont::Default, text_x, baseY + i * 15, m_events2[i].txt, hb::shared::text::TextStyle::with_shadow(GameColors::UINearWhite));
				break;
			case 1:
				hb::shared::text::draw_text(GameFont::Default, text_x, baseY + i * 15, m_events2[i].txt, hb::shared::text::TextStyle::with_shadow(GameColors::ChatEventGreen));
				break;
			case 2:
				hb::shared::text::draw_text(GameFont::Default, text_x, baseY + i * 15, m_events2[i].txt, hb::shared::text::TextStyle::with_shadow(GameColors::UIWorldChat));
				break;
			case 3:
				hb::shared::text::draw_text(GameFont::Default, text_x, baseY + i * 15, m_events2[i].txt, hb::shared::text::TextStyle::with_shadow(GameColors::UIFactionChat));
				break;
			case 4:
				hb::shared::text::draw_text(GameFont::Default, text_x, baseY + i * 15, m_events2[i].txt, hb::shared::text::TextStyle::with_shadow(GameColors::UIPartyChat));
				break;
			case hb::shared::owner::Slime:
				hb::shared::text::draw_text(GameFont::Default, text_x, baseY + i * 15, m_events2[i].txt, hb::shared::text::TextStyle::with_shadow(GameColors::UIGameMasterChat));
				break;
			case hb::shared::owner::Howard:
				hb::shared::text::draw_text(GameFont::Default, text_x, baseY + i * 15, m_events2[i].txt, hb::shared::text::TextStyle::with_shadow(GameColors::UINormalChat));
				break;
			}
		}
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
