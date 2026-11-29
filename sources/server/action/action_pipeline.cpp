#include "action_pipeline.h"
#include "action_handlers.h"
#include "broadcast.h"
#include "health.h"
#include "motion_reply.h"
#include "reactions.h"

#include <algorithm>
#include <chrono>
#include <string_view>
// The server folder is not on the Visual Studio include path: its headers are reached relative to this file.
#include "../game.h"
#include "../combat_manager.h"
#include "../entity_manager.h"
#include "../refusal_log.h"
#include "../server_log_channels.h"
#include "game/action/action_def.h"
#include "game/action/action_result.h"
#include "game/action/action_timing.h"
#include "log.h"

using hb::log_channel;

namespace hb::server::action
{

namespace
{
	namespace act = hb::shared::action;
	namespace Type = hb::shared::action::Type;
	namespace action_result = hb::shared::action::action_result;
	namespace motion_reject = hb::shared::action::motion_reject;

	// Skill 4 is magic; the client shortens Magic frames at full mastery (action_timing.h).
	constexpr int magic_skill = 4;
	constexpr int full_mastery = 100;

	/// <summary>The shortest time an honest client waits after this action before it can send the next one: the shared rule (action_timing.h, honest_minimum_ms) fed this player's status.</summary>
	/// <tags>action budget, speed hack</tags>
	/// <remarks>0 = not budgeted.</remarks>
	uint32_t honest_minimum_ms(const CClient& client, int action)
	{
		const auto& status = client.m_status;
		return act::honest_minimum_ms(action, status.attack_delay, client.m_skill_mastery[magic_skill] == full_mastery,
			status.frozen);
	}

	uint32_t budget_cost_ms(const CClient& client, int action)
	{
		return honest_minimum_ms(client, action) * cost_percent / 100;
	}

	/// <summary>The burst allowance for this action, from its burst column: swings get the tighter attack_burst_allowance_ms (action_state.h); an id with no row the normal one.</summary>
	/// <tags>action budget, attack, speed hack</tags>
	uint32_t burst_allowance_for(int action)
	{
		const act::action_def* row = act::find_def(action);
		return (row != nullptr && row->burst == act::burst_kind::attack) ? attack_burst_allowance_ms : burst_allowance_ms;
	}

	/// <summary>The one timing gate (HH-0202): the server-clock budget.</summary>
	/// <tags>action budget, speed hack, motion</tags>
	/// <remarks>The client's time_ms is not read; network jitter and clumped delivery are absorbed by the burst allowance (action_state.h).</remarks>
	action_result::type validate(CClient& client, int action, uint32_t now, uint32_t cost_ms)
	{
		action_state& state = client.m_action_state;
		state.interrupt(client.m_last_damage_taken_time);
		if (cost_ms != 0 && !state.within_budget(now, burst_allowance_for(action)))
		{
			return action_result::too_early;
		}
		return action_result::accepted;
	}

	/// <summary>How long until the budget admits this action again: the debt past its burst allowance (above 0 whenever the budget refused).</summary>
	/// <tags>action budget, motion reject</tags>
	/// <remarks>An honest debt stays under burst_allowance_ms + max_action_cost_ms (action_state.h), so the wait fits the wire's uint16.</remarks>
	uint16_t budget_wait_ms(uint32_t debt, int action)
	{
		const uint32_t allowance = burst_allowance_for(action);
		if (debt <= allowance)
		{
			return 0;
		}
		return static_cast<uint16_t>(std::min(debt - allowance, max_action_cost_ms));
	}

	/// <summary>Refuses one request the gates caught: MotionReject with the reason (the client snaps or glides back and reacts), then the gross-abuse check.</summary>
	/// <tags>motion, security log, speed hack</tags>
	/// <remarks>detail names the refusal in the log. Refusal lines are capped per player (refusal_log_limiter: 5 a minute), so one hacked client can neither flood the security log nor hide another's lines; the disconnect line is always written. timing: only timing refusals add up to a disconnect. An unclaimable DamageMove is worth at most one tile, and a stale one a client replays (after a teleport or death) must not count against it.</remarks>
	void refuse(CGame& game, int client_h, const motion_request& request, motion_reject::type reason,
		std::string_view detail, bool timing, uint32_t now)
	{
		const uint32_t debt = game.m_client_list[client_h]->m_action_state.debt_ms(now);
		const uint16_t wait_ms = reason == motion_reject::too_fast ? budget_wait_ms(debt, request.action) : 0;
		// The security line below is the log: no second, debug line.
		if (!motion_reply::reject(game, client_h, request.seq, reason, wait_ms, false))
		{
			return;
		}
		CClient* client = game.m_client_list[client_h];

		const hb::server::refusal_log_limiter::verdict logged =
			client->m_action_state.refusal_log().note(std::chrono::steady_clock::now());
		if (logged.suppressed > 0)
		{
			hb::logger::warn<log_channel::security>("{} further motion refusal(s) not logged for player={}",
				logged.suppressed, client->m_char_name);
		}
		if (logged.log)
		{
			hb::logger::warn<log_channel::security>("Motion refused ({}): IP={} player={} action={} debt={}ms wait={}ms",
				detail, client->m_ip_address, client->m_char_name, request.action, debt, wait_ms);
		}

		if (timing && client->m_action_state.record_violation(now))
		{
			hb::logger::warn<log_channel::security>("Speed hack: IP={} player={}, sustained motion timing refusals ({}), disconnected",
				client->m_ip_address, client->m_char_name, detail);
			game.delete_client(client_h, true, true);
		}
	}

	/// <summary>Broadcasts an accepted action (broadcast.h), running the row's side effects just before and after it, in 3.82's order.</summary>
	/// <tags>motion, broadcast</tags>
	void emit_accepted(CGame& game, int client_h, const action_handler& row, const motion_request& request)
	{
		CClient* client = game.m_client_list[client_h];
		if (client == nullptr)
		{
			return;
		}
		if (row.before != nullptr)
		{
			row.before(game, client_h, *client, request);
		}
		const motion_payload payload = row.payload != nullptr ? row.payload(*client, request) : motion_payload{};
		broadcast_motion(game, health::player(client_h), request.action, payload);
		if (row.after != nullptr)
		{
			row.after(game, client_h, request);
		}
	}

	/// <summary>Runs the killed handler when the move left the player at 0 hp, after every request whatever the handler answered, as 3.82 did.</summary>
	/// <tags>spike tiles, death, motion</tags>
	void after_resolve(CGame& game, int client_h, const action_handler& row)
	{
		const CClient* client = game.m_client_list[client_h];
		if (client != nullptr && row.kill_check && client->m_hp <= 0)
		{
			game.m_combat_manager->client_killed_handler(client_h, 0, 0, 1);
		}
	}
} // namespace

void handle_motion(CGame& game, int client_h, motion_request request)
{
	CClient* client = game.m_client_list[client_h];
	// Without stamina a Run is a walk, as the client makes it (it runs only while its sp is at least 1): priced,
	// moved and broadcast as one.
	if (request.action == Type::Run && client->m_sp <= 0)
	{
		request.action = Type::Move;
	}

	const action_handler* row = find_handler(request.action);
	if (row == nullptr)
	{
		motion_reply::reject(game, client_h, request.seq, motion_reject::invalid, 0, true);
		return;
	}

	const uint32_t now = GameClock::GetTimeMS();
	gate_refusal refusal{};
	if (row->gate != nullptr && !row->gate(*client, request, now, refusal))
	{
		refuse(game, client_h, request, refusal.reason, refusal.detail, false, now);
		return;
	}

	// Priced from the status before the handler runs.
	const uint32_t cost_ms = budget_cost_ms(*client, request.action);
	const action_result::type verdict = validate(*client, request.action, now, cost_ms);
	if (verdict != action_result::accepted)
	{
		refuse(game, client_h, request, motion_reject::too_fast, act::to_string(verdict), true, now);
		return;
	}

	// Handlers can disconnect the client: re-read the slot after every call into them.
	const short from_x = client->m_x;
	const short from_y = client->m_y;
	const char from_map = client->m_map_index;
	motion_reject::type blocked_reason = motion_reject::unspecified;
	const int result = row->resolve(game, client_h, request, blocked_reason);
	client = game.m_client_list[client_h];
	if (client != nullptr)
	{
		if (result == 1)
		{
			// The reply goes first (3.82: the handler sent it last, before the broadcast). A failed send disconnected
			// the client: nothing more runs.
			if (row->confirm && !motion_reply::confirm(game, client_h, request.seq))
			{
				return;
			}
			client->m_action_state.begin(request.action, now, cost_ms);
			// Listeners run before the broadcast; emit_accepted re-reads the slot.
			reaction_bus& bus = reactions();
			bus.on_action_started.emit({game, health::player(client_h), request.action, now});
			client = game.m_client_list[client_h];
			if (client != nullptr && (client->m_x != from_x || client->m_y != from_y || client->m_map_index != from_map))
			{
				bus.on_moved.emit({game, health::player(client_h), request.action, from_map, from_x, from_y, client->m_map_index,
					client->m_x, client->m_y});
			}
			emit_accepted(game, client_h, *row, request);
		}
		else if (result == 2)
		{
			// Not through refuse(): a desync is not abuse, and it must not spend the security log's quota.
			motion_reply::reject(game, client_h, request.seq, motion_reject::bad_origin, 0, true);
		}
		else if (result == move_blocked)
		{
			// Every move kind, DamageMove included, gets its reject; only the rows that charge pay for it.
			// reject_step returns false exactly when it disconnected the client.
			if (motion_reply::reject_step(game, client_h, request.seq, blocked_reason) && row->charge_failed)
			{
				client->m_action_state.begin(request.action, now, failed_move_cost_ms);
			}
		}
		else
		{
			// The handler could not run the request (a bad direction, a target off the map, an inconsistent equipped item):
			// one MotionReject, as for any refusal. Steps are charged first; the reject can disconnect.
			if (row->charge_failed)
			{
				client->m_action_state.begin(request.action, now, failed_move_cost_ms);
			}
			motion_reply::reject(game, client_h, request.seq, motion_reject::invalid, 0, true);
		}
	}
	after_resolve(game, client_h, *row);
}

namespace
{
	struct npc_step_result
	{
		char map_index;
		short from_x, from_y, to_x, to_y;
	};

	/// <summary>Moves npc_h one tile toward dir on its map: the tile owners, then its position and facing.</summary>
	/// <tags>npc, motion</tags>
	npc_step_result step_npc(CGame& game, int npc_h, hb::shared::direction::direction dir)
	{
		CNpc& npc = *game.m_npc_list[npc_h];
		npc_step_result step{npc.m_map_index, npc.m_x, npc.m_y, npc.m_x, npc.m_y};
		hb::shared::direction::ApplyOffset(dir, step.to_x, step.to_y);

		CMap& map = *game.m_map_list[step.map_index];
		map.clear_owner(0, static_cast<short>(npc_h), hb::shared::owner_class::Npc, step.from_x, step.from_y);
		map.set_owner(static_cast<short>(npc_h), hb::shared::owner_class::Npc, step.to_x, step.to_y);
		npc.m_x = step.to_x;
		npc.m_y = step.to_y;
		npc.m_dir = dir;
		return step;
	}
}

void npc_move(CGame& game, int npc_h, hb::shared::direction::direction dir)
{
	const npc_step_result step = step_npc(game, npc_h, dir);

	const entity_ref actor = health::npc(npc_h);
	reaction_bus& bus = reactions();
	bus.on_action_started.emit({game, actor, Type::Move, GameClock::GetTimeMS()});
	bus.on_moved.emit({game, actor, Type::Move, step.map_index, step.from_x, step.from_y, step.map_index, step.to_x, step.to_y});
	broadcast_motion(game, actor, Type::Move, {});
}

void npc_attack(CGame& game, int npc_h, const npc_attack_request& request)
{
	const entity_ref actor = health::npc(npc_h);
	reactions().on_action_started.emit({game, actor, Type::Attack, GameClock::GetTimeMS()});
	broadcast_motion(game, actor, Type::Attack, {request.shown_x, request.shown_y, request.attack_type});

	switch (request.resolve)
	{
	case npc_resolve::attack_effect:
		game.m_combat_manager->calculate_attack_effect(request.target_h, request.target_type, static_cast<short>(npc_h),
			hb::shared::owner_class::Npc, request.target_x, request.target_y, request.attack_type);
		break;
	case npc_resolve::magic:
		game.m_entity_manager->npc_magic_handler(npc_h, request.target_x, request.target_y, request.magic_type);
		break;
	case npc_resolve::none:
		break;
	}
}

void npc_knockback(CGame& game, int npc_h, hb::shared::direction::direction dir)
{
	const npc_step_result step = step_npc(game, npc_h, dir);

	const entity_ref actor = health::npc(npc_h);
	reactions().on_moved.emit({game, actor, Type::DamageMove, step.map_index, step.from_x, step.from_y, step.map_index,
		step.to_x, step.to_y});
	broadcast_motion(game, actor, Type::Move, {});
}

} // namespace hb::server::action
