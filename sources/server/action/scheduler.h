// scheduler.h: the server's deferred-work scheduler (HH-0135 G2, P4 of the action-system overhaul).
//
// Holds pending tasks, each with a due time (server ms, GameClock), an owner and a kind, and runs the due ones when
// run_due is called. Due tasks run in the order they were scheduled (a monotonic sequence id), not by due time: the
// replaced delay_event array ran every due event in one pass, and a pass is the unit of timing.
//
// A running task may schedule or cancel tasks, itself included. A task cancelled before its turn in the pass never
// runs; a task scheduled during a pass waits for the next pass.

#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <optional>

#include "reactions.h"

namespace hb::server::action
{

class scheduler
{
public:
	using task_id = uint64_t;
	using task_fn = std::function<void()>;

	explicit scheduler(std::size_t capacity) : m_capacity(capacity) {}

	/// <summary>Schedules a task for an owner and kind at the due time and returns its id; returns 0 and schedules nothing when the scheduler already holds capacity tasks.</summary>
	/// <tags>delay event</tags>
	/// <remarks>The tag tells tasks of one kind apart for due_time; cancelling ignores it.</remarks>
	task_id schedule(uint32_t due, entity_ref owner, int kind, int tag, task_fn fn);

	/// <summary>Cancels every pending task of the owner, or only those of one kind, and returns how many were cancelled.</summary>
	std::size_t cancel_owned(entity_ref owner);
	std::size_t cancel_owned(entity_ref owner, int kind);

	/// <summary>When the owner's earliest pending task of the kind and tag is due; nullopt when it has none.</summary>
	[[nodiscard]] std::optional<uint32_t> due_time(entity_ref owner, int kind, int tag) const;

	/// <summary>Runs, in sequence order, every task scheduled before this call whose due time is before now (strict, uint32 compare).</summary>
	/// <tags>delay event</tags>
	/// <remarks>Tasks may be cancelled or scheduled while one runs, so the walk re-finds its place by id after each task instead of holding an iterator; ids at or above the next id on entry were scheduled during this pass and wait for the next.</remarks>
	void run_due(uint32_t now);

	void clear() { m_tasks.clear(); }
	std::size_t size() const { return m_tasks.size(); }

private:
	struct task
	{
		uint32_t due;
		entity_ref owner;
		int kind;
		int tag;
		task_fn fn;
	};

	template <typename pred>
	std::size_t cancel_if(pred matches);

	std::map<task_id, task> m_tasks; // ordered by id = scheduling order
	task_id m_next_id = 1;
	std::size_t m_capacity;
};

} // namespace hb::server::action
