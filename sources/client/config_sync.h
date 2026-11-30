// config_sync.h: Keeps the client's configs in step with the server: local cache replay, server requests, readiness

#pragma once

#include "local_cache_manager.h"

#include <cstdint>

class CGame;

namespace hb::client
{
	/// <summary>Reads the balance-config packet into the formula engine, caches it locally, and returns whether it could be read.</summary>
	/// <tags>balance config, formula engine, cache, protocol</tags>
	bool cache_process_balance_config(CGame* game, char* data, uint32_t msg_size);

	/// <summary>Reads one colour-palette packet into the palette, caches it locally, and returns whether the packet was well formed.</summary>
	/// <tags>color palette, config, cache, protocol</tags>
	bool cache_process_color_palette(CGame* game, char* data, uint32_t msg_size);

	/// <summary>Reads one attribute-type packet (prefix or secondary multipliers), caches it locally, and returns whether the packet was well formed.</summary>
	/// <tags>attribute types, prefix, secondary, config, cache, protocol</tags>
	bool cache_process_attribute_types(CGame* game, char* data, uint32_t msg_size);

	/// <summary>Returns whether a config type (items, magic, skills, npcs or maps) has entries; if not, steps its recovery: replay the local cache, then ask the server, then give up to the connection-lost screen after a timeout.</summary>
	/// <tags>config, cache replay, retry, server request, timeout</tags>
	/// <remarks>Each call advances one retry level and returns false until the entries are present.</remarks>
	bool ensure_config_loaded(CGame* game, ConfigCacheType config);

	/// <summary>Replays the local cache of a config type (0 items, 1 magic, 2 skills, 3 npcs, 4 maps); returns whether it succeeded.</summary>
	/// <tags>config, cache replay</tags>
	bool try_replay_cache_for_config(CGame* game, int type);

	/// <summary>Asks the server for the configs marked true.</summary>
	/// <tags>config, server request, protocol</tags>
	void request_configs_from_server(CGame* game, bool items, bool magic, bool skills, bool npcs = false, bool maps = false, bool balance = false, bool color_palette = false, bool attribute_types = false);

	/// <summary>Marks the configs ready once items, magic, skills, npcs and maps each have an entry, and clears the waiting overlay if the init data is in too.</summary>
	/// <tags>config, login, loading, waiting overlay</tags>
	void check_configs_ready_and_enter_game(CGame* game);
}
