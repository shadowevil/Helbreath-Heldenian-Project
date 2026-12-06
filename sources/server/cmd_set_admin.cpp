#include "cmd_set_admin.h"
#include "server_console.h"
#include "game.h"
#include "forced_logout.h"
#include "operator_store.h"
#include "admin_level.h"
#include <cstring>
#include <cstdlib>
#include "log.h"
#include "server_log_channels.h"
#include "string_compat.h"
#include "entity_stream.h"
#include "server_command.h"
#include "online_list.h"
#include "spectate.h"
using namespace hb::server::config;

/// <summary>Sets an online player's admin level and re-runs the visibility sets of both sides.</summary>
/// <tags>invisible, visibility</tags>
/// <remarks>An invisible admin is seen according to the viewer's level, so the player is reconciled as a subject when invisible (who sees it now) and always as a viewer (whom it sees now) (HH-0241).</remarks>
static void apply_online_admin_level(CGame* game, int client_h, int admin_level)
{
	CClient* client = game->m_client_list[client_h];
	client->m_admin_level = admin_level;
	// A GM demoted below GameMaster stops spectating at once (HH-0679)
	hb::server::spectate::on_privilege_changed(*game, client_h);
	if (client->m_is_admin_invisible)
		hb::server::entity_stream::reconcile_subject(*game, {client_h, hb::shared::owner_class::Player});
	hb::server::entity_stream::reconcile_viewer(*game, client_h);
	// With GM mode on, the level decides its GM tag: the other viewers' lists gain or drop it
	if (client->m_is_gm_mode)
		hb::server::online_list::player_changed(*game, client_h, client->m_is_admin_invisible);
	// Its own open /online list follows the new level at once, past the push throttle (a demoted GM loses the GM rows and
	// the detail)
	hb::server::online_list::viewer_changed(*game, client_h, true);
}

/// <summary>Reads the character name and the rest of a setadmin line; false (usage printed) when there is none.</summary>
static bool parse_set_admin_args(const char* args, char (&char_name)[hb::shared::limits::CharNameLen], const char*& p)
{
	if (args == nullptr || args[0] == '\0')
	{
		hb::console::error("Usage: setadmin <charname> [resetip]");
		return false;
	}
	int ci = 0;
	while (*p != '\0' && *p != ' ' && *p != '\t' && ci < 10)
	{
		char_name[ci++] = *p++;
	}

	while (*p == ' ' || *p == '\t')
		p++;
	return true;
}

/// <summary>Resets the approved IP of a character's admin entry.</summary>
static void reset_admin_ip(CGame* game, const char* char_name)
{
	int idx = hb::server::admin::find_admin_by_char_name(*game, char_name);
	if (idx == -1)
	{
		hb::console::error("Admin entry not found for character: {}", char_name);
		return;
	}

	strcpy(game->m_admin_list[idx].approved_ip, "0.0.0.0");

	save_admin_config(hb::server::db::open_player_database(), game);

	hb::console::success("Admin IP reset for character: {}", char_name);
	hb::logger::log<hb::log_channel::commands>("setadmin: IP reset for {}", char_name);
}

/// <summary>Reads the admin level from the rest of a setadmin line; false (printed) when it is below 1.</summary>
static bool parse_admin_level(const char* p, int& admin_level)
{
	if (*p != '\0')
	{
		admin_level = std::atoi(p);
		if (admin_level < 1)
		{
			hb::console::error("Admin level must be >= 1. Level 0 is Player (non-admin).");
			return false;
		}
	}
	return true;
}

/// <summary>Finds the account of an online or stored character; false (printed) when there is none.</summary>
static bool resolve_admin_account(CGame* game, const char* char_name, char (&account_name)[11])
{
	bool found = false;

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
		return false;
	}
	return true;
}

/// <summary>Sets the level of an existing admin entry, applies it to the online player and saves.</summary>
static void update_existing_admin(CGame* game, int existingAdminIdx, int admin_level, const char* char_name, const char* account_name)
{
	game->m_admin_list[existingAdminIdx].m_admin_level = admin_level;

	for (int i = 1; i < MaxClients; i++)
	{
		if (game->m_client_list[i] != nullptr &&
			hb_stricmp(game->m_client_list[i]->m_account_name, account_name) == 0 &&
			!hb::server::forced_logout::is_untouchable(*game, *game->m_client_list[i])) // a body keeps its level; the saved list has the new one
		{
			apply_online_admin_level(game, i, admin_level);
			break;
		}
	}

	save_admin_config(hb::server::db::open_player_database(), game);

	hb::console::success("Admin level updated: {} (account: {}) -> level {}", char_name, account_name, admin_level);
	hb::logger::log<hb::log_channel::commands>("setadmin: {} (account: {}) updated to level {}", char_name, account_name, admin_level);
}

/// <summary>Adds an admin entry (refused when the list is full), applies it to the online player and saves.</summary>
static void add_new_admin(CGame* game, int admin_level, const char* char_name, const char* account_name)
{
	if (game->m_admin_count >= MaxAdmins)
	{
		hb::console::error("Admin list is full.");
		return;
	}

	int idx = game->m_admin_count;
	std::memset(&game->m_admin_list[idx], 0, sizeof(AdminEntry));
	strncpy(game->m_admin_list[idx].m_account_name, account_name, 10);
	strncpy(game->m_admin_list[idx].m_char_name, char_name, 10);
	strcpy(game->m_admin_list[idx].approved_ip, "0.0.0.0");
	game->m_admin_list[idx].m_admin_level = admin_level;
	game->m_admin_count++;

	for (int i = 1; i < MaxClients; i++)
	{
		if (game->m_client_list[i] != nullptr &&
			hb_stricmp(game->m_client_list[i]->m_account_name, account_name) == 0 &&
			hb_stricmp(game->m_client_list[i]->m_char_name, char_name) == 0 &&
			!hb::server::forced_logout::is_untouchable(*game, *game->m_client_list[i]))
		{
			game->m_client_list[i]->m_admin_index = idx;
			apply_online_admin_level(game, i, admin_level);
			break;
		}
	}

	save_admin_config(hb::server::db::open_player_database(), game);

	hb::console::success("Admin added: {} (account: {}, level: {})", char_name, account_name, admin_level);
	hb::logger::log<hb::log_channel::commands>("setadmin: added {} (account: {}, level: {})", char_name, account_name, admin_level);
}

void CmdSetAdmin::execute(CGame* game, const char* args)
{
	char char_name[hb::shared::limits::CharNameLen] = {};
	const char* p = args;
	if (!parse_set_admin_args(args, char_name, p))
		return;

	if (hb_stricmp(p, "resetip") == 0)
	{
		reset_admin_ip(game, char_name);
		return;
	}

	int admin_level = hb::shared::admin::GameMaster;
	if (!parse_admin_level(p, admin_level))
		return;

	char account_name[11] = {};
	if (!resolve_admin_account(game, char_name, account_name))
		return;

	int existingAdminIdx = hb::server::admin::find_admin_by_account(*game, account_name);
	if (existingAdminIdx != -1)
	{
		update_existing_admin(game, existingAdminIdx, admin_level, char_name, account_name);
		return;
	}

	add_new_admin(game, admin_level, char_name, account_name);
}
