#pragma once

#include "common_types.h"
#include "mineral.h"
#include "game.h"  // For hb::server::config constants

/// <summary>Owns the world's mineral deposits: spawning, mining actions and removal.</summary>
/// <tags>mineral, deposit</tags>
class MiningManager
{
public:
	MiningManager();
	~MiningManager();

	void set_game(CGame* game) { m_game = game; }

	void init_arrays();
	void cleanup_arrays();

	void mineral_generator();
	int create_mineral(char map_index, int tX, int tY, char level);
	void check_mining_action(int client_h, int dX, int dY);
	bool delete_mineral(int index);

private:
	CGame* m_game = nullptr;
	CMineral* m_mineral[hb::server::config::MaxMinerals]{};
};
