// scheduler.cpp: the server's deferred-work scheduler (see scheduler.h).

#include "scheduler.h"

#include <utility>

namespace hb::server::action
{

scheduler::task_id scheduler::schedule(uint32_t due, entity_ref owner, int kind, int tag, task_fn fn)
{
	if (m_tasks.size() >= m_capacity)
	{
		return 0;
	}
	const task_id id = m_next_id++;
	m_tasks.emplace(id, task{due, owner, kind, tag, std::move(fn)});
	return id;
}

template <typename pred>
std::size_t scheduler::cancel_if(pred matches)
{
	std::size_t cancelled = 0;
	for (auto it = m_tasks.begin(); it != m_tasks.end();)
	{
		if (matches(it->second))
		{
			it = m_tasks.erase(it);
			cancelled++;
		}
		else
		{
			++it;
		}
	}
	return cancelled;
}

static bool same_entity(entity_ref a, entity_ref b)
{
	return a.handle == b.handle && a.owner_type == b.owner_type;
}

std::size_t scheduler::cancel_owned(entity_ref owner)
{
	return cancel_if([&](const task& t) { return same_entity(t.owner, owner); });
}

std::size_t scheduler::cancel_owned(entity_ref owner, int kind)
{
	return cancel_if([&](const task& t) { return same_entity(t.owner, owner) && t.kind == kind; });
}

std::optional<uint32_t> scheduler::due_time(entity_ref owner, int kind, int tag) const
{
	std::optional<uint32_t> earliest;
	for (const auto& [id, pending] : m_tasks)
	{
		if (same_entity(pending.owner, owner) && pending.kind == kind && pending.tag == tag
			&& (!earliest || static_cast<int32_t>(pending.due - *earliest) < 0))
		{
			earliest = pending.due;
		}
	}
	return earliest;
}

void scheduler::run_due(uint32_t now)
{
	const task_id end = m_next_id;
	task_id cursor = 0;
	for (auto it = m_tasks.lower_bound(cursor); it != m_tasks.end() && it->first < end; it = m_tasks.lower_bound(cursor))
	{
		cursor = it->first + 1;
		if (it->second.due < now)
		{
			// Out of the map before it runs: cancelling itself is a no-op, and its slot is free for what it schedules.
			auto node = m_tasks.extract(it);
			node.mapped().fn();
		}
	}
}

} // namespace hb::server::action
