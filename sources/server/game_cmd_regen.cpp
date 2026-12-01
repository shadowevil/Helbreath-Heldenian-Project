#include "game_cmd_regen.h"
#include "game.h"
#include "forced_logout.h"
#include "action/health.h"
#include <cstring>
#include <cstdio>
#include "player_stats.h"
#include "server_command.h"

using namespace hb::shared::net;
/// <summary>Restores HP, MP, SP and hunger to full for the named player, or for the GM when no name is given.</summary>
/// <tags>gm command, hp, mp, sp, hunger</tags>
/// <remarks>Refuses a dead target: 2.20 has no GM /regen and no revive path, so a dead player stays killed on the server
/// (m_is_killed) until a respawn, and restoring HP would leave it dead and rejecting every motion (HH-0244).</remarks>
bool GameCmdRegen::execute(CGame* game, int client_h, const char* args)
{
	if (game->m_client_list[client_h] == nullptr)
		return true;

	int target_h = client_h;

	if (args != nullptr && args[0] != '\0')
	{
		target_h = hb::server::admin::find_client_by_name(*game, args);
		if (target_h == 0 || hb::server::forced_logout::is_untouchable(*game, target_h, hb::shared::owner_class::Player))
		{
			game->send_notify_msg(0, client_h, Notify::NoticeMsg, 0, 0, 0, "Player not found.");
			return true;
		}
	}

	if (game->m_client_list[target_h] == nullptr)
		return true;

	if (game->m_client_list[target_h]->m_is_killed)
	{
		game->send_notify_msg(0, client_h, Notify::NoticeMsg, 0, 0, 0, "Target is dead; /regen does not revive.");
		return true;
	}

	hb::server::action::health::set(*game, hb::server::action::health::player(target_h), hb::server::player_stats::get_max_hp(*game, target_h),
		hb::server::action::hp_cause::restore);
	game->m_client_list[target_h]->m_mp = hb::server::player_stats::get_max_mp(*game, target_h);
	game->m_client_list[target_h]->m_sp = hb::server::player_stats::get_max_sp(*game, target_h);
	game->m_client_list[target_h]->m_hunger_status = 100;

	game->send_notify_msg(0, target_h, Notify::Hp, 0, 0, 0, 0);
	game->send_notify_msg(0, target_h, Notify::Mp, 0, 0, 0, 0);
	game->send_notify_msg(0, target_h, Notify::Sp, 0, 0, 0, 0);
	game->send_notify_msg(0, target_h, Notify::Hunger, game->m_client_list[target_h]->m_hunger_status, 0, 0, 0);

	if (target_h != client_h)
	{
		game->send_notify_msg(0, target_h, Notify::NoticeMsg, 0, 0, 0, "Your health has been fully restored by a GM.");

		char buf[80];
		std::snprintf(buf, sizeof(buf), "Restored %s's HP/MP/SP/Hunger to full.", game->m_client_list[target_h]->m_char_name);
		game->send_notify_msg(0, client_h, Notify::NoticeMsg, 0, 0, 0, buf);
	}
	else
	{
		game->send_notify_msg(0, client_h, Notify::NoticeMsg, 0, 0, 0, "HP/MP/SP/Hunger restored to full.");
	}

	return true;
}
