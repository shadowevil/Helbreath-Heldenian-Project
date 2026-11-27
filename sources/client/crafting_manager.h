// crafting_manager.h: Handles client-side crafting/portion network messages.
// Extracted from network_messages_crafting.cpp (Phase B2).

#pragma once

#include <cstdint>

class CGame;

class crafting_manager
{
public:
	crafting_manager() = default;
	~crafting_manager() = default;

	void set_game(CGame* game) { m_game = game; }

	// Network message handlers
	void handle_crafting_success(char* data, uint32_t msg_size);
	void handle_crafting_fail(char* data, uint32_t msg_size);
	void handle_build_item_success(char* data, uint32_t msg_size);
	void handle_build_item_fail(char* data, uint32_t msg_size);
	void handle_portion_success(char* data, uint32_t msg_size);
	void handle_portion_fail(char* data, uint32_t msg_size);
	void handle_low_portion_skill(char* data, uint32_t msg_size);
	void handle_no_matching_portion(char* data, uint32_t msg_size);

private:
	CGame* m_game = nullptr;
};
