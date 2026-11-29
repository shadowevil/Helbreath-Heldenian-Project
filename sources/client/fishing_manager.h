
#pragma once

#include <cstdint>

class CGame;

class fishing_manager
{
public:
	fishing_manager() = default;
	~fishing_manager() = default;

	void set_game(CGame* game) { m_game = game; }

	void handle_fish_chance(char* data, uint32_t msg_size);
	void handle_event_fish_mode(char* data, uint32_t msg_size);
	void handle_fish_canceled(char* data, uint32_t msg_size);
	void handle_fish_success(char* data, uint32_t msg_size);
	void handle_fish_fail(char* data, uint32_t msg_size);

private:
	CGame* m_game = nullptr;
};
