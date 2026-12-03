// client_skills.h: Skill config cache and skill-use state of the client

#pragma once

#include <cstdint>

class CGame;

namespace hb::client
{
	/// <summary>Reads one skill-config packet into the player's skill config list, caches it locally, and returns whether the packet was well formed.</summary>
	/// <tags>skill, config, cache, protocol</tags>
	bool cache_process_skill_config(CGame* game, char* data, uint32_t msg_size);

	/// <summary>Ends the skill-using state: reports it, closes the crafting dialogs and stops a player-type character where it stands.</summary>
	/// <tags>skill, using status, crafting</tags>
	void clear_skill_using_status(CGame* game);
}
