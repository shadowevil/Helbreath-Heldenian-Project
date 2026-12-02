#include "game_cmd_spawn.h"
#include "game.h"
#include "notify_sender.h"
#include "npc.h"
#include <cstdint>
#include <cstdio>
#include "entity_manager.h"

using namespace hb::shared::net;
using namespace hb::server::config;
/// <summary>Spawns 1 to 50 NPCs of the given type at the GM's position.</summary>
/// <tags>gm command, npc</tags>
/// <remarks>The NPCs are not summoned, so they give EXP and drops, and they bypass the map's mob limit.</remarks>
bool GameCmdSpawn::execute(CGame* game, int client_h, const char* args)
{
	if (game->m_client_list[client_h] == nullptr)
		return true;

	int npc_id = 0, amount = 1;
	if (args == nullptr || args[0] == '\0' || sscanf(args, "%d %d", &npc_id, &amount) < 1)
	{
		hb::server::notify_sender::send_notice(*game, client_h, "notice.gm.spawn.usage");
		return true;
	}

	if (npc_id < 0 || npc_id >= MaxNpcTypes || game->m_npc_config_list[npc_id] == nullptr)
	{
		hb::server::notify_sender::send_notice(*game, client_h, "notice.gm.spawn.invalid_npc_id");
		return true;
	}

	if (amount < 1) amount = 1;
	if (amount > 50) amount = 50;

	char* map_name = game->m_map_list[game->m_client_list[client_h]->m_map_index]->m_name;
	int spawned = 0;

	for (int i = 0; i < amount; i++)
	{
		char unique_name[21];
		std::snprintf(unique_name, sizeof(unique_name), "GM-spawn%d", i);

		int tX = game->m_client_list[client_h]->m_x;
		int tY = game->m_client_list[client_h]->m_y;

		if (game->m_entity_manager->create_new_npc(npc_id, unique_name, map_name, 0, 0, hb::server::npc::MoveType::Random,
			&tX, &tY, nullptr, nullptr, 0, -1, false, false, false, false, true))
		{
			spawned++;
		}
	}

	hb::server::notify_sender::send_counted_notice(*game, client_h, "notice.gm.spawn.spawned", static_cast<std::int64_t>(spawned),
		{{"npc", hb::server::notify_sender::localized_name_key{game->m_npc_config_list[npc_id]->m_name_key}},
			{"npc_id", static_cast<std::int64_t>(npc_id)}});

	return true;
}
