#pragma once

#include <vector>

class CGame;

namespace hb::server::config_distribution
{

/// <summary>Sends spell config pages in cache hash order.</summary>
bool send_client_magic_configs(CGame& game, int client_h);

/// <summary>Sends skill config pages in cache hash order.</summary>
bool send_client_skill_configs(CGame& game, int client_h);

bool send_client_npc_configs(CGame& game, int client_h);

void build_magic_manual_index(CGame& game);

/// <summary>The item config packets in send order; the item cache hash is made from the same bytes.</summary>
/// <tags>config, item config, config cache</tags>
std::vector<std::vector<char>> build_item_config_packets(const CGame& game);

/// <summary>The recipe config packets (the manufacture recipes the server loaded) in send order; the recipe cache hash is made from the same bytes.</summary>
/// <tags>config, recipe, manufacture, config cache</tags>
std::vector<std::vector<char>> build_recipe_config_packets(const CGame& game);

/// <summary>The localization config packets (the localization table) in send order; the localization cache hash is made from the same bytes.</summary>
/// <tags>config, localization, server text, config cache</tags>
std::vector<std::vector<char>> build_localization_config_packets(const CGame& game);

/// <summary>Sends the recipe config set; false when the client is gone or the send failed (the client is then disconnected).</summary>
/// <tags>config, recipe, config cache</tags>
bool send_client_recipe_configs(CGame& game, int client_h);

/// <summary>Sends the localization config set; false when the client is gone or the send failed (the client is then disconnected).</summary>
/// <tags>config, localization, config cache</tags>
bool send_client_localization(CGame& game, int client_h);

void compute_config_hashes(CGame& game);

void compute_balance_hash(CGame& game);

bool send_client_balance_config(CGame& game, int client_h);

void compute_color_palette_hash(CGame& game);

bool send_client_color_palette(CGame& game, int client_h);

void build_multiplier_lookup(CGame& game);

void compute_attribute_types_hash(CGame& game);

bool send_client_attribute_types(CGame& game, int client_h);

void reload_attribute_types(CGame& game);

} // namespace hb::server::config_distribution
