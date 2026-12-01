#pragma once

#include <cstddef>
#include <cstdint>

class CGame;

class SkillManager
{
public:
	SkillManager() = default;
	~SkillManager() = default;

	void set_game(CGame* game) { m_game = game; }

	/// <summary>Sends the skill config table to a client, split into packets of up to hb::shared::limits::ConfigPageSize bytes; returns false when the client is gone or a send fails.</summary>
	/// <tags>config, login</tags>
	bool send_client_skill_configs(int client_h);

	/// <summary>Reloads the skill config list from the world database and recomputes the config hashes.</summary>
	/// <tags>config, reload</tags>
	void reload_skill_configs();

	void use_skill_handler(int client_h, int v1);

	/// <summary>Ends every skill the client is using, moves a pretend-corpse player off a blocked tile, and cancels any fish engagement.</summary>
	/// <tags>pretend corpse, fishing</tags>
	void clear_skill_using_status(int client_h);

	void taming_handler(int client_h, int skill_num, char map_index, int dX, int dY);

	/// <summary>Adds practice points to a skill and raises its mastery by one when the next threshold is passed, unless the governing stat caps it.</summary>
	/// <tags>mastery, ssn, progress</tags>
	void calculate_ssn_skill_index(int client_h, short skill_index, int value);

	/// <summary>Takes mastery back from other skills while the client's total exceeds the skill point limit, preferring the chosen down-skill.</summary>
	/// <tags>mastery, skill points</tags>
	bool check_total_skill_mastery_points(int client_h, int skill);

	int calc_skill_ssn_point(int level);
	/// <summary>Teaches a skill from a manual; false when nothing was learned, so the manual is kept (d-131).</summary>
	bool train_skill_response(bool success, int client_h, int skill_num, int skill_level);

	/// <summary>Sets which skill gives up mastery first when the client goes over the skill point limit; only a skill with mastery above 0 is accepted.</summary>
	/// <tags>mastery, skill points</tags>
	void set_down_skill_index_handler(int client_h, int skill_index);

	/// <summary>Lowers each skill's mastery until it is at most twice its governing stat.</summary>
	/// <tags>mastery, stats</tags>
	void skill_check(int target_h);

	void set_skill_all(int client_h, char* data, size_t msg_size);

private:
	CGame* m_game = nullptr;
};
