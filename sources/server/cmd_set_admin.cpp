#include "cmd_set_admin.h"
#include "server_console.h"
#include "game.h"
#include "operator_store.h"
#include "admin_level.h"
#include <cstring>
#include <cstdlib>
#include "log.h"
#include "server_log_channels.h"
#include "string_compat.h"
#include "entity_stream.h"
using namespace hb::server::config;

// Sets an online player's admin level. Whether an invisible admin is seen depends on the viewer's level, so the
// viewers are re-run (HH-0241): the leave goes out BEFORE the level changes, while hidden_from still matches the old
// level, then the player is reintroduced to whoever may see it at the new one (the /invis path, HH-0240).
static void apply_online_admin_level(CGame* game, int client_h, int admin_level)
{
	CClient* client = game->m_client_list[client_h];
	if (client->m_is_admin_invisible)
	{
		game->send_event_to_near_client_type_a(client_h, hb::shared::owner_class::Player, hb::shared::net::MsgType::Reject, 0, 0, 0);
		client->m_admin_level = admin_level;
		hb::server::entity_stream::reintroduce_player(*game, client_h);
	}
	else
	{
		client->m_admin_level = admin_level;
	}
}

void CmdSetAdmin::execute(CGame* game, const char* args)
{
	if (args == nullptr || args[0] == '\0')
	{
		hb::console::error("Usage: setadmin <charname> [resetip]");
		return;
	}

	// Parse character name (first word)
	char char_name[hb::shared::limits::CharNameLen] = {};
	const char* p = args;
	int ci = 0;
	while (*p != '\0' && *p != ' ' && *p != '\t' && ci < 10)
	{
		char_name[ci++] = *p++;
	}

	// Skip whitespace to check for subcommand
	while (*p == ' ' || *p == '\t')
		p++;

	// Check for "resetip" subcommand
	if (hb_stricmp(p, "resetip") == 0)
	{
		int idx = game->find_admin_by_char_name(char_name);
		if (idx == -1)
		{
			hb::console::error("Admin entry not found for character: {}", char_name);
			return;
		}

		strcpy(game->m_admin_list[idx].approved_ip, "0.0.0.0");

		save_admin_config(hb::server::db::open_player_database(), game);

		hb::console::success("Admin IP reset for character: {}", char_name);
		hb::logger::log<hb::log_channel::commands>("setadmin: IP reset for {}", char_name);
		return;
	}

	// Parse optional admin level (default: GameMaster = 1)
	int admin_level = hb::shared::admin::GameMaster;
	if (*p != '\0')
	{
		admin_level = std::atoi(p);
		if (admin_level < 1)
		{
			hb::console::error("Admin level must be >= 1. Level 0 is Player (non-admin).");
			return;
		}
	}

	// Adding a new admin - find the account name
	char account_name[11] = {};
	bool found = false;

	// First check online clients
	for (int i = 1; i < MaxClients; i++)
	{
		if (game->m_client_list[i] != nullptr &&
			hb_stricmp(game->m_client_list[i]->m_char_name, char_name) == 0)
		{
			strncpy(account_name, game->m_client_list[i]->m_account_name, 10);
			account_name[10] = '\0';
			found = true;
			break;
		}
	}

	// If not found online, search account DB files
	if (!found)
	{
		if (resolve_character_to_account(char_name, account_name, sizeof(account_name)))
		{
			found = true;
		}
	}

	if (!found)
	{
		hb::console::error("Player not found: {}", char_name);
		return;
	}

	// Check if already an admin - if so, update their level
	int existingAdminIdx = game->find_admin_by_account(account_name);
	if (existingAdminIdx != -1)
	{
		game->m_admin_list[existingAdminIdx].m_admin_level = admin_level;

		// Update online player's level
		for (int i = 1; i < MaxClients; i++)
		{
			if (game->m_client_list[i] != nullptr &&
				hb_stricmp(game->m_client_list[i]->m_account_name, account_name) == 0)
			{
				apply_online_admin_level(game, i, admin_level);
				break;
			}
		}

		save_admin_config(hb::server::db::open_player_database(), game);

		hb::console::success("Admin level updated: {} (account: {}) -> level {}", char_name, account_name, admin_level);
		hb::logger::log<hb::log_channel::commands>("setadmin: {} (account: {}) updated to level {}", char_name, account_name, admin_level);
		return;
	}

	// Check capacity
	if (game->m_admin_count >= MaxAdmins)
	{
		hb::console::error("Admin list is full.");
		return;
	}

	// Add new admin entry
	int idx = game->m_admin_count;
	std::memset(&game->m_admin_list[idx], 0, sizeof(AdminEntry));
	strncpy(game->m_admin_list[idx].m_account_name, account_name, 10);
	strncpy(game->m_admin_list[idx].m_char_name, char_name, 10);
	strcpy(game->m_admin_list[idx].approved_ip, "0.0.0.0");
	game->m_admin_list[idx].m_admin_level = admin_level;
	game->m_admin_count++;

	// If the player is currently online, set their admin index and level
	for (int i = 1; i < MaxClients; i++)
	{
		if (game->m_client_list[i] != nullptr &&
			hb_stricmp(game->m_client_list[i]->m_account_name, account_name) == 0 &&
			hb_stricmp(game->m_client_list[i]->m_char_name, char_name) == 0)
		{
			game->m_client_list[i]->m_admin_index = idx;
			apply_online_admin_level(game, i, admin_level);
			break;
		}
	}

	// Save to DB
	save_admin_config(hb::server::db::open_player_database(), game);

	hb::console::success("Admin added: {} (account: {}, level: {})", char_name, account_name, admin_level);
	hb::logger::log<hb::log_channel::commands>("setadmin: added {} (account: {}, level: {})", char_name, account_name, admin_level);
}
