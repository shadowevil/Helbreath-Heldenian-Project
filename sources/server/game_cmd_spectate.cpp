#include "game_cmd_spectate.h"
#include "game.h"
#include "spectate.h"

/// <summary>Hands the arguments to the spectate subsystem, which answers every outcome itself.</summary>
/// <tags>chat command, spectate</tags>
bool GameCmdSpectate::execute(CGame* game, int client_h, const char* args)
{
	if (game->m_client_list[client_h] == nullptr)
		return true;
	hb::server::spectate::command(*game, client_h, (args != nullptr) ? args : "");
	return true;
}
