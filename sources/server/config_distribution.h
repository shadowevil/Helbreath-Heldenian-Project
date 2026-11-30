#pragma once

class CGame;

namespace hb::server::config_distribution
{

bool send_client_npc_configs(CGame& game, int client_h);

bool send_client_map_configs(CGame& game, int client_h);

void build_magic_manual_index(CGame& game);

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
