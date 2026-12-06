#pragma once

#include <cstdint>
#include <string>
#include <string_view>

class CGame;

namespace hb::shared::render { class IRenderer; }

struct EventEntry
{
	uint32_t time = 0;
	char color = 0;
	std::string txt;
	bool gm = false;   // the GM tag is drawn before the line (a GM speaker's chat)
};

class event_list_manager
{
public:
	static event_list_manager& get();
	void set_game(CGame* game);

	/// <summary>Adds a line to the list its colour belongs to (10: the lower list); gm draws the GM tag before it.</summary>
	/// <tags>event list, chat, gm tag</tags>
	void add_event(std::string_view txt, char color = 0, bool dup_allow = true, bool gm = false);
	void add_event_top(std::string_view txt, char color, bool gm = false);
	void show_events(uint32_t time);
	/// <summary>Removes every line of both lists.</summary>
	/// <tags>event list, session</tags>
	void clear();

private:
	event_list_manager() = default;
	~event_list_manager() = default;

	CGame* m_game = nullptr;
	EventEntry m_events[6]{};
	EventEntry m_events2[6]{};
};
