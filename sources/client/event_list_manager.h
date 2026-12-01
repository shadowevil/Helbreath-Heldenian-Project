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
};

class event_list_manager
{
public:
	static event_list_manager& get();
	void set_game(CGame* game);

	void add_event(std::string_view txt, char color = 0, bool dup_allow = true);
	void add_event_top(std::string_view txt, char color);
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
