#include "game_cmd_save_all.h"
#include "game.h"
#include "notify_sender.h"
#include "log.h"
#include "server_log_channels.h"
#include <cstdint>
#include "player_persistence.h"

bool GameCmdSaveAll::execute(CGame* game, int client_h, const char* args)
{
	if (game->m_client_list[client_h] == nullptr)
		return true;

	const hb::server::player_persistence::save_counts counts = hb::server::player_persistence::save_all_players(*game);

	hb::server::notify_sender::send_counted_notice(*game, client_h, "notice.gm.save_all.saved", static_cast<std::int64_t>(counts.saved),
		{{"failed", static_cast<std::int64_t>(counts.failed)}});

	hb::logger::log<hb::log_channel::commands>("saveall (in-game): {} saved {} player(s), {} failed",
		game->m_client_list[client_h]->m_char_name, counts.saved, counts.failed);

	return true;
}
