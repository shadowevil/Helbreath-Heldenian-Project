#include "cmd_reload.h"
#include "server_console.h"
#include "game.h"
#include "item_manager.h"
#include "log.h"
#include "server_log_channels.h"
#include "string_compat.h"
#include "config_reload.h"
#include "formula_files.h"
#include "config_distribution.h"
#include "server_config.h"

namespace hb::server::commands
{
	/// <summary>The content kinds a reload line asks for.</summary>
	struct reload_targets
	{
		bool items = false;
		bool magic = false;
		bool skills = false;
		bool npcs = false;
		bool shops = false;
		bool config = false;
		bool formulas = false;
		bool colors = false;
		bool attribute_types = false;
	};
}

using hb::server::commands::reload_targets;

/// <summary>Sets the flags of the reload target named by the argument; false (printed) when it is unknown.</summary>
static bool parse_reload_target(const char* args, reload_targets& targets)
{
	if (hb_stricmp(args, "items") == 0)
		targets.items = true;
	else if (hb_stricmp(args, "magic") == 0)
		targets.magic = true;
	else if (hb_stricmp(args, "skills") == 0)
		targets.skills = true;
	else if (hb_stricmp(args, "npcs") == 0)
		targets.npcs = true;
	else if (hb_stricmp(args, "shops") == 0)
		targets.shops = true;
	else if (hb_stricmp(args, "config") == 0)
		targets.config = true;
	else if (hb_stricmp(args, "formulas") == 0)
		targets.formulas = true;
	else if (hb_stricmp(args, "colors") == 0)
		targets.colors = true;
	else if (hb_stricmp(args, "attributes") == 0)
		targets.attribute_types = true;
	else if (hb_stricmp(args, "all") == 0)
	{
		targets.items = true;
		targets.magic = true;
		targets.skills = true;
		targets.npcs = true;
		targets.shops = true;
		targets.config = true;
		targets.formulas = true;
		targets.colors = true;
		targets.attribute_types = true;
	}
	else
	{
		hb::console::error("Unknown reload target: '{}'. Use items, magic, skills, npcs, shops, config, formulas, colors, attributes, or all.", args);
		return false;
	}
	return true;
}

/// <summary>Reloads the server config and the formulas when asked.</summary>
static void reload_config_and_formulas(CGame* game, const reload_targets& targets)
{
	if (targets.config)
	{
		if (hb::server::config::reload_server_config(*game))
			hb::console::success("Server config reloaded");
		else
			hb::console::error("Server config refused; the running config is kept (see the log)");
	}

	if (targets.formulas)
	{
		if (hb::server::reload_formulas(*game))
			hb::console::success("Formulas reloaded");
		else
			hb::console::error("Formula reload failed");
	}
}

/// <summary>Notifies the clients, reloads each asked content kind and pushes the reload to the clients.</summary>
static bool reload_content(CGame* game, const reload_targets& targets)
{
	const bool named_configs_requested = targets.magic || targets.skills;
	const bool localization = named_configs_requested
		&& hb::server::config_reload::reload_magic_and_skills(*game, targets.magic, targets.skills);
	const bool magic = targets.magic && localization;
	const bool skills = targets.skills && localization;
	const bool push = targets.items || magic || skills || targets.npcs || targets.shops
		|| targets.formulas || targets.colors || targets.attribute_types;
	if (push)
	{
		hb::server::config_reload::send_config_reload_notification(*game, targets.items, magic, skills, targets.npcs,
			targets.formulas, targets.colors, targets.attribute_types, localization);
	}

	if (targets.items)           game->m_item_manager->reload_item_configs();
	if (targets.npcs)            hb::server::config_reload::reload_npc_configs(*game);
	if (targets.shops)           hb::server::config_reload::reload_shop_configs(*game);
	if (targets.colors)          hb::server::config_reload::reload_color_palette(*game);
	if (targets.attribute_types) hb::server::config_distribution::reload_attribute_types(*game);

	if (push)
	{
		hb::server::config_reload::push_config_reload_to_clients(*game, targets.items, magic, skills, targets.npcs,
			targets.formulas, targets.colors, targets.attribute_types, localization);
	}
	return !named_configs_requested || localization;
}

void CmdReload::execute(CGame* game, const char* args)
{
	if (args == nullptr || args[0] == '\0')
	{
		hb::console::error("Usage: reload <items|magic|skills|npcs|shops|config|formulas|colors|attributes|all>");
		return;
	}

	reload_targets targets;

	if (!parse_reload_target(args, targets))
		return;

	reload_config_and_formulas(game, targets);

	if (!reload_content(game, targets))
	{
		hb::console::error("Magic and Skill reload refused; the active configs and server catalog are unchanged");
		return;
	}

	hb::console::success("Reload complete: {}", args);
	hb::logger::log<hb::log_channel::commands>("reload {}", args);
}
