#include "cmd_save_all.h"
#include "server_console.h"
#include "game.h"
#include "log.h"
#include "server_log_channels.h"
#include "player_persistence.h"

void CmdSaveAll::execute(CGame* game, const char* args)
{
	const hb::server::player_persistence::save_counts counts = hb::server::player_persistence::save_all_players(*game);

	hb::console::success("Saved {} player(s), {} failed", counts.saved, counts.failed);
	hb::logger::log<hb::log_channel::commands>("saveall: saved {} player(s), {} failed", counts.saved, counts.failed);
}
