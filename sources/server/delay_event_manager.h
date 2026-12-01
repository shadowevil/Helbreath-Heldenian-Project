#pragma once

#include <cstdint>
#include <optional>

#include "action/scheduler.h"

class CGame;
class CDelayEvent;

class DelayEventManager
{
public:
	DelayEventManager();
	~DelayEventManager() = default;

	void set_game(CGame* game) { m_game = game; }

	/// <summary>Drops every pending delay event; the name predates the scheduler.</summary>
	void init_arrays() { m_scheduler.clear(); }
	void cleanup_arrays() { m_scheduler.clear(); }

	bool register_delay_event(int delay_type, int effect_type, uint32_t last_time, int target_h, char target_type, char map_index, int dX, int dY, int v1, int v2, int v3);
	/// <summary>Removes the target's delay events: effect_type 0 removes all of them, otherwise only those with that effect_type (any delay_type).</summary>
	/// <tags>timers, magic effect, skill</tags>
	bool remove_from_delay_event_list(int iH, char type, int effect_type);
	/// <summary>When the owner's earliest event of this type and effect is due; nullopt when it has none.</summary>
	/// <remarks>The effect alone does not tell: a skill's event has the skill's number there.</remarks>
	[[nodiscard]] std::optional<uint32_t> due_time(int owner_h, char owner_type, int delay_type, int effect_type) const { return m_scheduler.due_time({owner_h, owner_type}, effect_type, delay_type); }
	/// <summary>Runs the events that are due, in the order they were registered; called once a second from CGame::on_timer.</summary>
	/// <tags>timers, scheduler, magic effect, meteor strike</tags>
	void delay_event_processor();

private:
	void run_event(const CDelayEvent& ev);

	CGame* m_game = nullptr;
	hb::server::action::scheduler m_scheduler;
};
