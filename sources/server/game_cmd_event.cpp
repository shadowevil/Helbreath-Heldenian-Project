#include "game_cmd_event.h"
#include "game.h"
#include "war_manager.h"
#include "log.h"
#include "server_log_channels.h"
#include <algorithm>
#include <cctype>
#include <format>
#include <span>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

using namespace hb::shared::net;

namespace hb::server::event_command
{

static void notice(CGame& game, int client_h, const std::string& text)
{
	game.send_notify_msg(0, client_h, Notify::NoticeMsg, 0, 0, 0, text.c_str());
}

/// <summary>Starts a crusade now, and says why when it does not start.</summary>
/// <tags>crusade</tags>
static void start_crusade(CGame& game, int client_h)
{
	if (game.m_is_crusade_mode)
	{
		notice(game, client_h, "A crusade is already in progress.");
		return;
	}

	const std::string gm_name = game.m_client_list[client_h]->m_char_name; // a failed send disconnects the GM
	game.m_war_manager->global_start_crusade_mode();

	// global_start_crusade_mode refuses during another war event and when a crusade already ran today
	if (!game.m_is_crusade_mode)
	{
		const std::string_view reason = (game.m_is_heldenian_mode || game.m_is_apocalypse_mode)
			? "a war event is already in progress" : "one already ran today";
		notice(game, client_h, std::format("Crusade not started: {}.", reason));
		hb::logger::log<hb::log_channel::commands>("GM Order({}): event crusade start refused, {}", gm_name, reason);
		return;
	}

	notice(game, client_h, "Crusade started.");
}

static void end_crusade(CGame& game, int client_h)
{
	if (!game.m_is_crusade_mode)
	{
		notice(game, client_h, "No crusade is in progress.");
		return;
	}

	// winner side 0 = no winner, as 2.20 passes
	game.m_war_manager->manual_end_crusade_mode(0);
	notice(game, client_h, "Crusade ended.");
}

/// <summary>"start" or "end"; neither takes a parameter. False when the words are not that.</summary>
/// <tags>crusade</tags>
static bool crusade(CGame& game, int client_h, std::span<const std::string> words)
{
	if (words.size() != 1) return false;
	if (words[0] == "start")
	{
		start_crusade(game, client_h);
		return true;
	}
	if (words[0] == "end")
	{
		end_crusade(game, client_h);
		return true;
	}
	return false;
}

static void start_heldenian(CGame& game, int client_h, int asked_type)
{
	const std::string gm_name = game.m_client_list[client_h]->m_char_name; // a failed send disconnects the GM
	const int war_type = game.m_war_manager->begin_heldenian(asked_type);
	if (war_type == 0)
	{
		notice(game, client_h, "Heldenian not started: a war event is already in progress.");
		return;
	}

	notice(game, client_h, std::format("Heldenian type {} started.", war_type));
	hb::logger::log<hb::log_channel::events>("GM Order({}): begin Heldenian, type {}", gm_name, war_type);
}

static void end_heldenian(CGame& game, int client_h, int winner_side)
{
	if (!game.m_is_heldenian_mode)
	{
		notice(game, client_h, "No Heldenian is in progress.");
		return;
	}

	game.m_war_manager->manual_end_heldenian_mode(client_h, winner_side);
	notice(game, client_h, "Heldenian ended.");
}

/// <summary>"start" with the war type (1 when none), or "end" with the winning side (a draw when none). False when the words are not that.</summary>
/// <tags>heldenian</tags>
/// <remarks>3.82's two GM commands: type 1 is the btfield towers, type 2 the hrampart gates and godh; side 1 is Aresden, 2 Elvine.</remarks>
static bool heldenian(CGame& game, int client_h, std::span<const std::string> words)
{
	if (words.empty() || (words.size() > 2)) return false;

	int number = 0;
	if (words.size() == 2)
	{
		if (words[1] == "1") number = 1;
		else if (words[1] == "2") number = 2;
		else return false;
	}

	if (words[0] == "start")
	{
		start_heldenian(game, client_h, std::max(number, 1));
		return true;
	}
	if (words[0] == "end")
	{
		end_heldenian(game, client_h, number);
		return true;
	}
	return false;
}

struct event_entry
{
	std::string_view name;
	std::string_view parameters;
	bool (*run)(CGame& game, int client_h, std::span<const std::string> words);
};

static constexpr event_entry events[] =
{
	{ "crusade", "start|end", crusade },
	{ "heldenian", "start|end [1|2]", heldenian },
};

static void print_usage(CGame& game, int client_h)
{
	for (const event_entry& entry : events)
	{
		notice(game, client_h, std::format("Usage: /event {} {}", entry.name, entry.parameters));
	}
}

} // namespace hb::server::event_command

bool GameCmdEvent::execute(CGame* game, int client_h, const char* args)
{
	if (game->m_client_list[client_h] == nullptr)
		return true;

	std::string text = (args != nullptr) ? args : "";
	std::ranges::transform(text, text.begin(), [](unsigned char letter) { return static_cast<char>(std::tolower(letter)); });

	std::vector<std::string> words;
	std::istringstream stream(text);
	for (std::string word; stream >> word;)
	{
		words.push_back(word);
	}

	if (!words.empty())
	{
		const auto entry = std::ranges::find(hb::server::event_command::events, words[0], &hb::server::event_command::event_entry::name);
		if ((entry != std::ranges::end(hb::server::event_command::events))
			&& entry->run(*game, client_h, std::span<const std::string>(words).subspan(1)))
		{
			return true;
		}
	}

	hb::server::event_command::print_usage(*game, client_h);
	return true;
}
