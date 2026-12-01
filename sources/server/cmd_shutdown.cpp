#include "cmd_shutdown.h"
#include "server_console.h"
#include "game.h"
#include "log.h"
#include "server_log_channels.h"
#include "net_messages.h"
#include "time_utils.h"
#include <cstdlib>
#include <cstring>
#include <cstdio>
#include <algorithm>
#include "player_persistence.h"

using namespace hb::shared::net;
using namespace hb::server::config;

/// <summary>Fills milestones with the countdown warning times in seconds, largest first: the total, repeated halves above 60, then 60, 30, 15 and 5 where they are below the total.</summary>
/// <tags>countdown, warning</tags>
static void compute_milestones(int total_seconds, std::vector<int>& milestones)
{
	milestones.clear();
	if (total_seconds <= 0) return;

	milestones.push_back(total_seconds);

	int t = total_seconds / 2;
	while (t > 60)
	{
		milestones.push_back(t);
		t /= 2;
	}

	const int fixed[] = {60, 30, 15, 5};
	for (int m : fixed)
	{
		if (m < total_seconds)
			milestones.push_back(m);
	}

	std::sort(milestones.begin(), milestones.end(), std::greater<int>());
	milestones.erase(std::unique(milestones.begin(), milestones.end()), milestones.end());
}

void CmdShutdown::execute(CGame* game, const char* args)
{
	int delay_seconds = 0;
	const char* message = nullptr;

	if (args != nullptr && args[0] != '\0')
	{
		char* end = nullptr;
		long val = std::strtol(args, &end, 10);
		if (end != args && val >= 0)
		{
			delay_seconds = static_cast<int>(val);

			while (*end == ' ' || *end == '\t')
				end++;

			if (*end != '\0')
				message = end;
		}
		else
		{
			hb::console::error("Usage: shutdown [seconds] [message]");
			return;
		}
	}

	hb::console::info("Initiating graceful shutdown...");
	hb::logger::log<hb::log_channel::commands>("shutdown: initiated (delay={}s)", delay_seconds);

	const hb::server::player_persistence::save_counts counts = hb::server::player_persistence::save_all_players(*game);
	hb::console::success("Saved {} player(s), {} failed", counts.saved, counts.failed);

	if (message != nullptr)
	{
		std::strncpy(game->m_shutdown_message, message, sizeof(game->m_shutdown_message) - 1);
		game->m_shutdown_message[sizeof(game->m_shutdown_message) - 1] = '\0';
	}
	else
	{
		game->m_shutdown_message[0] = '\0';
	}

	if (delay_seconds > 0)
	{
		compute_milestones(delay_seconds, game->m_shutdown_milestones);
		game->m_shutdown_next_milestone = 0;

		for (int i = 1; i < MaxClients; i++)
		{
			if (game->m_client_list[i] != nullptr && game->m_client_list[i]->m_is_init_complete)
				game->send_notify_msg(0, i, Notify::ServerShutdown, 1, delay_seconds, 0,
					message != nullptr ? message : nullptr);
		}
		// Skip the first milestone since we just sent it
		if (!game->m_shutdown_milestones.empty()
			&& game->m_shutdown_milestones[0] == delay_seconds)
		{
			game->m_shutdown_next_milestone = 1;
		}

		game->m_shutdown_start_time = GameClock::GetTimeMS();
		game->m_shutdown_delay_ms = static_cast<uint32_t>(delay_seconds) * 1000;
		hb::console::info("Shutdown scheduled in {} seconds.", delay_seconds);
	}
	else
	{
		for (int i = 1; i < MaxClients; i++)
		{
			if (game->m_client_list[i] != nullptr && game->m_client_list[i]->m_is_init_complete)
				game->send_notify_msg(0, i, Notify::ServerShutdown, 1, 0, 0,
					message != nullptr ? message : nullptr);
		}

		game->m_on_exit_process = true;
		game->m_exit_process_time = GameClock::GetTimeMS();
		hb::console::info("Disconnecting players and shutting down...");
	}
}
