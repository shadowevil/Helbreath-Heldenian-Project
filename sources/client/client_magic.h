// client_magic.h: The spell configs the server sends: their cache and lookup

#pragma once

#include <cstdint>

class CGame;
class CMagic;

namespace hb::client
{
	/// <summary>Reads one magic-config packet into the spell config list, caches it locally, and returns whether the packet was well formed.</summary>
	/// <tags>magic, spell, config, cache, protocol</tags>
	bool cache_process_magic_config(CGame* game, char* data, uint32_t msg_size);

	/// <summary>Returns the spell config at index, or nullptr when the index is out of range or the slot is empty.</summary>
	/// <tags>magic, spell, config</tags>
	/// <param name="index">A wire value.</param>
	const CMagic* magic_config(const CGame* game, int index);
}
