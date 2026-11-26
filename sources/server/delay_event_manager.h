// delay_event_manager.h: Manages timed delay events (magic expiration, meteors, etc.).
// Extracted from game.cpp (Phase B5). Since HH-0135 G2 it is the front door onto the action scheduler: the events are
// scheduler tasks owned by their target, and this class keeps the old register/remove API and the effect handlers.

#pragma once

#include <cstdint>

#include "action/scheduler.h"

class CGame;
class CDelayEvent;

class DelayEventManager
{
public:
	DelayEventManager();
	~DelayEventManager() = default;

	void set_game(CGame* game) { m_game = game; }

	// Both drop every pending event (the names predate the scheduler).
	void init_arrays() { m_scheduler.clear(); }
	void cleanup_arrays() { m_scheduler.clear(); }

	// Core delay event management
	bool register_delay_event(int delay_type, int effect_type, uint32_t last_time, int target_h, char target_type, char map_index, int dX, int dY, int v1, int v2, int v3);
	// effect_type 0 removes every event of the target; otherwise only those with that effect_type (any delay_type).
	bool remove_from_delay_event_list(int iH, char type, int effect_type);
	// Runs the events that are due, in the order they were registered (once a second, from CGame::on_timer).
	void delay_event_processor();

private:
	void run_event(const CDelayEvent& ev);

	CGame* m_game = nullptr;
	hb::server::action::scheduler m_scheduler;
};
