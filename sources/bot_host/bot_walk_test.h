// bot_walk_test.h: the --walk-test script (HH-0653): through a door of the bot's map, a walk on the other side, then logout.

#pragma once

#include "bot_navigator.h"
#include "bot_session.h"
#include <cstdint>
#include <optional>
#include <string>

namespace hb::bot_host
{

/// <summary>Drives one session through the walk test, one update() per tick.</summary>
/// <tags>bot host, test, walking, door</tags>
/// <remarks>Works from wherever the character stands, so it can be repeated: it picks a door of the current map (the one asked for,
/// else the nearest by path whose destination has no level floor, no random monsters and a tile map), goes through it, walks to a tile walk_steps steps
/// away on the new map (breadth first), then asks the session to log out. Any failed task ends the test and logs out too.</remarks>
class walk_test
{
public:
	walk_test(bot_session& session, const navigation_world& world, std::optional<std::string> door_to, int walk_steps);

	void update();

	/// <summary>True when both the door and the walk were done.</summary>
	bool passed() const { return m_door_done && m_walk_done; }

private:
	enum class phase : std::uint8_t
	{
		waiting_for_game,
		door,
		walk,
		logging_out,
	};

	void start_door();
	void start_walk();
	void end(const std::string& why);
	/// <summary>The destination of the nearest door from the bot's tile that the test can use; nullopt when there is none.</summary>
	std::optional<std::string> pick_door();

	bot_session& m_session;
	navigation_world m_world;
	std::optional<std::string> m_door_to;
	int m_walk_steps;
	phase m_phase = phase::waiting_for_game;
	bool m_door_done = false;
	bool m_walk_done = false;
};

} // namespace hb::bot_host
