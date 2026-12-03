#pragma once

#include "common_types.h"
#include "fish.h"
#include "game.h"  // For hb::server::config constants

class FishingManager
{
public:
	FishingManager();
	~FishingManager();

	void set_game(CGame* game) { m_game = game; }

	void init_arrays();
	void cleanup_arrays();

	void fish_generator();
	void fish_processor();
	void req_get_fish_this_time_handler(int client_h);
	int check_fish(int client_h, char map_index, short dX, short dY);
	int create_fish(char map_index, short sX, short sY, short type, CItem* item, int difficulty, uint32_t last_time);
	bool delete_fish(int handle, int del_mode);

	/// <summary>Releases the client's fish engagement; called when a client disconnects or stops using skills.</summary>
	/// <tags>disconnect</tags>
	void release_fish_engagement(int client_h);

	void send_fish_chance(int client_h, uint16_t chance);
	void send_fish_canceled(int client_h, uint16_t reason);
	void send_fish_success(int client_h);
	void send_fish_fail(int client_h);
	void send_event_fish_mode(int client_h, const CItem& fish_item);

	uint32_t m_fish_time = 0;

private:
	CGame* m_game = nullptr;
	CFish* m_fish[hb::server::config::MaxFishs]{};
};
