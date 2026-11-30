#include "cmd_reload.h"
#include "server_console.h"
#include "game.h"
#include "skill_manager.h"
#include "magic_manager.h"
#include "item_manager.h"
#include "log.h"
#include "server_log_channels.h"
#include "string_compat.h"
#include "config_reload.h"
#include "formula_files.h"
#include "config_distribution.h"
#include "server_config.h"

/// <summary>Sets the flags of the reload target named by the argument; false (printed) when it is unknown.</summary>
static bool parse_reload_target(const char* args, bool& items, bool& magic, bool& skills, bool& npcs, bool& shops, bool& config, bool& formulas, bool& colors, bool& attribute_types)
{
	if (hb_stricmp(args, "items") == 0)
		items = true;
	else if (hb_stricmp(args, "magic") == 0)
		magic = true;
	else if (hb_stricmp(args, "skills") == 0)
		skills = true;
	else if (hb_stricmp(args, "npcs") == 0)
		npcs = true;
	else if (hb_stricmp(args, "shops") == 0)
		shops = true;
	else if (hb_stricmp(args, "config") == 0)
		config = true;
	else if (hb_stricmp(args, "formulas") == 0)
		formulas = true;
	else if (hb_stricmp(args, "colors") == 0)
		colors = true;
	else if (hb_stricmp(args, "attributes") == 0)
		attribute_types = true;
	else if (hb_stricmp(args, "all") == 0)
	{
		items = true;
		magic = true;
		skills = true;
		npcs = true;
		shops = true;
		config = true;
		formulas = true;
		colors = true;
		attribute_types = true;
	}
	else
	{
		hb::console::error("Unknown reload target: '{}'. Use items, magic, skills, npcs, shops, config, formulas, colors, attributes, or all.", args);
		return false;
	}
	return true;
}

/// <summary>Reloads the server config and the formulas when asked.</summary>
static void reload_config_and_formulas(CGame* game, bool config, bool formulas)
{
	if (config)
	{
		if (hb::server::config::reload_server_config(*game))
			hb::console::success("Server config reloaded");
		else
			hb::console::error("Server config refused; the running config is kept (see the log)");
	}

	if (formulas)
	{
		if (hb::server::reload_formulas(*game))
			hb::console::success("Formulas reloaded");
		else
			hb::console::error("Formula reload failed");
	}
}

/// <summary>Notifies the clients, reloads each asked content kind and pushes the reload to the clients.</summary>
static void reload_content(CGame* game, bool items, bool magic, bool skills, bool npcs, bool shops, bool formulas, bool colors, bool attribute_types)
{
	if (items || magic || skills || npcs || shops || formulas || colors || attribute_types)
		hb::server::config_reload::send_config_reload_notification(*game, items, magic, skills, npcs, formulas, colors, attribute_types);

	if (items)           game->m_item_manager->reload_item_configs();
	if (magic)           game->m_magic_manager->reload_magic_configs();
	if (skills)          game->m_skill_manager->reload_skill_configs();
	if (npcs)            hb::server::config_reload::reload_npc_configs(*game);
	if (shops)           hb::server::config_reload::reload_shop_configs(*game);
	if (colors)          hb::server::config_reload::reload_color_palette(*game);
	if (attribute_types) hb::server::config_distribution::reload_attribute_types(*game);

	if (items || magic || skills || npcs || formulas || colors || attribute_types)
		hb::server::config_reload::push_config_reload_to_clients(*game, items, magic, skills, npcs, formulas, colors, attribute_types);
}

void CmdReload::execute(CGame* game, const char* args)
{
	if (args == nullptr || args[0] == '\0')
	{
		hb::console::error("Usage: reload <items|magic|skills|npcs|shops|config|formulas|colors|attributes|all>");
		return;
	}

	bool items = false;
	bool magic = false;
	bool skills = false;
	bool npcs = false;
	bool shops = false;
	bool config = false;
	bool formulas = false;
	bool colors = false;
	bool attribute_types = false;

	if (!parse_reload_target(args, items, magic, skills, npcs, shops, config, formulas, colors, attribute_types))
		return;

	reload_config_and_formulas(game, config, formulas);

	reload_content(game, items, magic, skills, npcs, shops, formulas, colors, attribute_types);

	hb::console::success("Reload complete: {}", args);
	hb::logger::log<hb::log_channel::commands>("reload {}", args);
}
