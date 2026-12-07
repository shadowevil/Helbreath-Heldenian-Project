// bot_tasks_town.h: errands in town (HH-0655 B3 on): joining the home town at its city hall.

#pragma once

#include "bot_tasks.h"
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace hb::bot_host
{

/// <summary>Joins the home town (HH-0665): walks to its city hall, a few steps in, stands a moment as a player reads the clerk's offer,
/// then asks for citizenship and waits for the answer.</summary>
/// <tags>bot task, citizenship, town</tags>
/// <remarks>
/// - The request goes out only when citizenship_refusal (bot_planner.h) finds nothing against it at that moment: in the home town's city
///   hall, level 5 or more, still a traveller. The server writes the current map's town into the character for good, so a request
///   anywhere else (default above all) would be a mistake no later request could undo.
/// - The answer: the character's location turns to the town (the brain records it and saves its file), or a refusal (code 0) or no
///   answer within answer_timeout_ms, which the brain notes (bot_brain::note_citizenship_refused) and backs off from. Either way the
///   task finishes; only a walk that cannot be made fails it.
/// - A monster that hits it on the way is answered first (hit_answer: fights back or walks away), then the trip starts again from
///   where it stands; not once the request is out.
/// - A death sends it back to the walk from the respawn point; a stop request ends it at once unless the request is out (the answer
///   is short).
/// </remarks>
class civil_right_task : public bot_task
{
public:
	explicit civil_right_task(task_context& context);

	std::string_view name() const override { return "civil_right"; }
	std::string_view phase_name() const override;
	task_result update(task_context& context, bot_time now) override;
	bool busy_fighting() const override { return m_hits.active(); }
	/// <summary>Whether its citizenship request is out (dropping the task now would lose the refusal's back-off).</summary>
	bool awaiting_answer() const { return m_phase == phase::waiting; }

private:
	enum class phase : std::uint8_t
	{
		starting,
		travel,    // to the city hall
		walk_in,   // a few steps in from the door
		reading,   // standing at the clerk
		waiting,   // the request is out
		after,     // a moment before leaving
	};

	static constexpr bot_time answer_timeout_ms = 15000;
	static constexpr int walk_in_reach = 5;

	void begin(task_context& context);
	void update_travel(task_context& context, bot_time now);
	void update_walk_in(task_context& context, bot_time now);
	void update_reading(task_context& context, bot_time now);
	task_result update_waiting(task_context& context, bot_time now);
	/// <summary>Stands a while: low..high seconds stretched by the pause trait, plus a random fraction.</summary>
	void stand(task_context& context, bot_time now, int low_s, int high_s, phase next);

	phase m_phase = phase::starting;
	route_walker m_route;
	std::string m_hall;
	int m_seen_deaths = 0;
	bot_time m_until_ms = 0;
	int m_refused_before = 0;
	std::optional<bot_time> m_sent_ms;
	hit_answer m_hits;
};

/// <summary>A trip by William's paid teleport (HH-0669): walks to its town's city hall, a few steps in, stands as a player opens the
/// clerk's menu, asks for the teleport list, stands a moment over it, buys the trip and waits to land.</summary>
/// <tags>bot task, william, teleport, town</tags>
/// <remarks>
/// - The trip is planned by bot_spots william_route; the purchase goes out only when the list the server sent holds its row (the
///   server's own checks: level, side, gold), never blind.
/// - Done when init data puts it on the destination map. Failed (the brain backs off William, bot_brain::note_william) on a refusal
///   (ResponseChargedTeleport Reject with its reason), a list without the row, no answer in travel.william_answer_ms, or a walk that
///   cannot be made.
/// - A monster that hits it on the way is answered first (hit_answer); a death or a stop before the purchase ends it (the trip is
///   chosen again from wherever it is); once bought it waits for the answer.
/// </remarks>
class william_task : public bot_task
{
public:
	william_task(task_context& context, int teleport_id, std::string hall, std::string dest_map, int cost);

	std::string_view name() const override { return "william"; }
	std::string_view phase_name() const override;
	task_result update(task_context& context, bot_time now) override;
	bool busy_fighting() const override { return m_hits.active(); }

private:
	enum class phase : std::uint8_t
	{
		starting,
		travel,     // to the city hall
		walk_in,    // a few steps in
		menu,       // standing at the clerk, then the list asked for
		listed,     // the list came: a moment over it
		bought,     // the purchase is out
	};

	static constexpr int walk_in_reach = 5;

	task_result fail(task_context& context, std::string why);
	void begin(task_context& context);
	void update_travel(task_context& context, bot_time now);
	void update_walk_in(task_context& context, bot_time now);
	task_result update_menu(task_context& context, bot_time now);
	task_result update_listed(task_context& context, bot_time now);
	task_result update_bought(task_context& context, bot_time now);
	/// <summary>Stands a while: low..high ms stretched by the pause trait.</summary>
	void stand(task_context& context, bot_time now, int low_ms, int high_ms, phase next);

	int m_teleport_id = 0;
	std::string m_hall;
	std::string m_dest;
	int m_cost = 0;
	phase m_phase = phase::starting;
	route_walker m_route;
	int m_seen_deaths = 0;
	bot_time m_until_ms = 0;
	std::optional<bot_time> m_asked_ms;   // the list request, then the purchase
	int m_lists_before = 0;
	int m_refused_before = 0;
	hit_answer m_hits;
};

} // namespace hb::bot_host
