#pragma once

class CGame;

namespace hb::server::config_reload
{

void global_update_configs(CGame& game, char config_type);

void local_update_configs(CGame& game, char config_type);

/// <summary>Reloads Magic, Skill and their shared localization cache only after successful validation.</summary>
bool reload_magic_and_skills(CGame& game, bool magic, bool skills);

void reload_npc_configs(CGame& game);

void reload_shop_configs(CGame& game);

void send_config_reload_notification(CGame& game, bool items, bool magic, bool skills, bool npcs, bool balance = false, bool colors = false, bool attribute_types = false, bool localization = false);

void push_config_reload_to_clients(CGame& game, bool items, bool magic, bool skills, bool npcs, bool balance = false, bool colors = false, bool attribute_types = false, bool localization = false);

void reload_color_palette(CGame& game);

} // namespace hb::server::config_reload
