#include "game_cmd_online.h"
#include "game.h"
#include "online_list.h"
#include "time_utils.h"

/// <summary>Sends the caller the online list snapshot; what it holds (GM detail, admin-invisible GMs) follows the caller's
/// own rank and GM mode (online_list::send_snapshot), which also subscribes it to the live updates.</summary>
/// <tags>chat command, online list, cooldown</tags>
/// <remarks>A snapshot is sent at most once per timing.online_cooldown_ms, for everyone. The client reuses its cached list
/// within that time and never asks sooner, so the cooldown is only a safety net: a call sooner is dropped silently and
/// does not restart the wait.</remarks>
bool GameCmdOnline::execute(CGame* game, int client_h, const char* args)
{
	CClient* client = game->m_client_list[client_h];
	if (client == nullptr)
		return true;

	const uint32_t cooldown_ms = static_cast<uint32_t>(game->m_loaded_server_config.values.timing.online_cooldown_ms);
	const uint32_t now = GameClock::GetTimeMS();
	// Unsigned subtraction stays correct across the clock's wrap
	if (client->m_last_online_list_time && (now - *client->m_last_online_list_time) < cooldown_ms)
		return true;

	// Only a complete snapshot starts the cooldown: after a failed send the next request is not refused
	if (hb::server::online_list::send_snapshot(*game, client_h))
		client->m_last_online_list_time = now;
	return true;
}
