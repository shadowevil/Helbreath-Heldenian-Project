#include "action_pipeline.h"
#include "broadcast.h"
#include "health.h"
#include "motion_reply.h"
#include "reactions.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <string_view>
// The server folder is not on the Visual Studio include path: its headers are reached relative to this file.
#include "../game.h"
#include "../combat_manager.h"
#include "../entity_manager.h"
#include "../item_manager.h"
#include "../magic_manager.h"
#include "../refusal_log.h"
#include "../server_log_channels.h"
#include "game/action/action_def.h"
#include "game/action/action_result.h"
#include "game/action/action_timing.h"
#include "magic_types.h"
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

	// Which 3.82 client-clock (time_ms) check guards an action.
	namespace clock_check
	{
		enum type : uint8_t
		{
			none,
			move,   // Move, Run: 200 ms between steps
			attack, // Attack, AttackMove: one swing time between swings, seven swing times per seven
		};
	}

	struct motion_route
	{
		int action;
		clock_check::type clock;
		bool kill_check;    // a move can leave hp at 0 (spike tiles): run the killed handler after it
		bool charge_failed; // a step the server could not make is charged failed_move_cost_ms
		bool confirm;       // the pipeline sends the confirm; a step's MoveConfirm comes from the move handler
	};

	// The eight client motion requests. Anything else (Damage, Dying, NullAction, unknown ids) is refused as invalid.
	// Which actions damage cuts short comes from the shared table (action_def::interruptible). A DamageMove is
	// bounded by the knockbacks the server sent instead (action_state::take_knockback).
	constexpr std::array<motion_route, 8> motion_routes = {{
		//  action           clock               kill   charge failed  confirm
		{ Type::stop,       clock_check::none,   false, false,         true  },
		{ Type::Run,        clock_check::move,   true,  true,          false },
		{ Type::Move,       clock_check::move,   true,  true,          false },
		{ Type::DamageMove, clock_check::none,   true,  false,         false },
		{ Type::AttackMove, clock_check::attack, true,  true,          false },
		{ Type::Attack,     clock_check::attack, false, false,         true  },
		{ Type::GetItem,    clock_check::none,   false, false,         true  },
		{ Type::Magic,      clock_check::none,   false, false,         true  },
	}};

	constexpr const motion_route* find_route(int action)
	{
		for (const motion_route& route : motion_routes)
		{
			if (route.action == action)
			{
				return &route;
			}
		}
		return nullptr;
	}

	// 3.82 client-clock floors. The move floor is lowered to the honest minimum where that is shorter (hasted run).
	constexpr uint32_t move_clock_floor_ms = 200;
	constexpr int swing_clock_tolerance_ms = 50;
	constexpr int swing_clock_floor_ms = 200;
	constexpr int batch_swings = 7;
	constexpr int batch_tolerance_ms = 100;
	constexpr int batch_floor_ms = 2800;

	// Skill 4 is magic; the client shortens Magic frames at full mastery (action_timing.h).
	constexpr int magic_skill = 4;
	constexpr int full_mastery = 100;

	// Expected swing duration for the player's weapon and status (action_timing.h, effective_swing_time_ms).
	int swing_ms(const CClient& client)
	{
		const auto& status = client.m_status;
		return act::effective_swing_time_ms(status.attack_delay, status.frozen, status.haste);
	}

	// Status-adjusted length of an action as the client times it (action_timing.h, action_duration_ms).
	uint32_t action_ms(const CClient& client, int action)
	{
		const auto& status = client.m_status;
		return act::action_duration_ms(action, status.attack_delay, client.m_skill_mastery[magic_skill] == full_mastery,
			status.frozen, status.haste);
	}

	// The shortest time an honest client waits after this action before it can send the next one, from the client
	// action controller (client/action/action_controller.cpp). 0 = not budgeted.
	uint32_t honest_minimum_ms(const CClient& client, int action)
	{
		switch (action)
		{
		case Type::Move:
		case Type::Run:
			// With Quick Actions the first step of a chain unlocks quick_chain_percent into its slide (the chain then
			// runs one full duration per step); without them at the slide's end.
			return action_ms(client, action) * act::quick_chain_percent / 100;
		case Type::Attack:
		case Type::AttackMove:
			// The client's swing floor; AttackMove's longer animation is not counted, as in 3.82.
			return static_cast<uint32_t>(std::max(swing_ms(client), 0));
		case Type::Magic:
		case Type::GetItem:
			return action_ms(client, action);
		default:
			// stop is a turn in place (100 ms client floor, unchecked in 3.82); DamageMove is bounded by the
			// knockbacks the server sent.
			return 0;
		}
	}

	uint32_t budget_cost_ms(const CClient& client, int action)
	{
		return honest_minimum_ms(client, action) * cost_percent / 100;
	}

	// 3.82 check_client_move_frequency, as a read-only test: true when the client's own clock says too soon.
	bool move_clock_too_fast(const CClient& client, int action, uint32_t client_time)
	{
		if (client.m_move_freq_time == 0 || client.m_is_move_blocked || client.m_is_attack_mode_change)
		{
			return false;
		}
		const uint32_t floor_ms = std::min(move_clock_floor_ms, budget_cost_ms(client, action));
		return client_time - client.m_move_freq_time < floor_ms;
	}

	// The bookkeeping half of 3.82 check_client_move_frequency: runs after every resolved Move/Run.
	void record_move_clock(CClient& client, uint32_t client_time)
	{
		if (client.m_move_freq_time == 0)
		{
			client.m_move_freq_time = client_time;
		}
		else if (client.m_is_move_blocked)
		{
			client.m_move_freq_time = 0;
			client.m_is_move_blocked = false;
		}
		else if (client.m_is_attack_mode_change)
		{
			client.m_move_freq_time = 0;
			client.m_is_attack_mode_change = false;
		}
		else
		{
			client.m_move_freq_time = client_time;
		}
	}

	// 3.82 check_client_attack_frequency, as a read-only test.
	bool swing_clock_too_fast(const CClient& client, uint32_t client_time)
	{
		if (client.m_attack_freq_time == 0)
		{
			return false;
		}
		const int threshold = std::max(swing_ms(client) - swing_clock_tolerance_ms, swing_clock_floor_ms);
		return client_time - client.m_attack_freq_time < static_cast<uint32_t>(threshold);
	}

	// 3.82 batch swing check (was in client_motion_attack_handler): every 7th swing, the 7 must span 7 swing times.
	// Counts each request that reaches it; on failure the batch is left open, so each further request is measured
	// against the same start until the client slows down.
	bool batch_clock_too_fast(CClient& client, uint32_t client_time)
	{
		client.m_attack_msg_recv_count++;
		if (client.m_attack_msg_recv_count < batch_swings)
		{
			return false;
		}
		if (client.m_attack_last_action_time != 0)
		{
			const int threshold = std::max(batch_swings * swing_ms(client) - batch_tolerance_ms, batch_floor_ms);
			if (client_time - client.m_attack_last_action_time < static_cast<uint32_t>(threshold))
			{
				return true;
			}
		}
		client.m_attack_last_action_time = client_time;
		client.m_attack_msg_recv_count = 0;
		return false;
	}

	// sent_action is the action the client sent: a Run walked for lack of stamina keeps the Run's client-clock floor,
	// since the client timed it as one.
	action_result::type validate(CClient& client, const motion_route& route, const motion_request& request, int sent_action,
		uint32_t now, uint32_t cost_ms)
	{
		action_state& state = client.m_action_state;
		state.interrupt(client.m_last_damage_taken_time);
		if (cost_ms != 0 && !state.within_budget(now))
		{
			return action_result::too_early;
		}

		switch (route.clock)
		{
		case clock_check::move:
			if (move_clock_too_fast(client, sent_action, request.client_time))
			{
				return action_result::client_clock_fast;
			}
			break;
		case clock_check::attack:
			if (swing_clock_too_fast(client, request.client_time))
			{
				return action_result::client_clock_fast;
			}
			if (batch_clock_too_fast(client, request.client_time))
			{
				return action_result::batch_too_fast;
			}
			break;
		case clock_check::none:
			break;
		}
		return action_result::accepted;
	}

	// How long until the budget admits a request again: the debt past the burst allowance. 0 when the budget is not
	// what refused (a client-clock check). An honest debt stays under burst_allowance_ms + max_action_cost_ms
	// (action_state.h), so the wait fits the wire's uint16.
	uint16_t budget_wait_ms(uint32_t debt)
	{
		if (debt <= burst_allowance_ms)
		{
			return 0;
		}
		return static_cast<uint16_t>(std::min(debt - burst_allowance_ms, max_action_cost_ms));
	}

	// Refuses one request the gates caught: MotionReject with the reason (the client snaps or glides back and
	// reacts), then the gross-abuse check. detail names the refusal in the log. Refusal lines are capped per player
	// (refusal_log_limiter: 5 a minute), so one hacked client can neither flood the security log nor hide another's
	// lines; the disconnect line is always written.
	// timing: only timing refusals add up to a disconnect. An unclaimable DamageMove is worth at most one tile, and a
	// stale one a client replays (after a teleport or death) must not count against it.
	void refuse(CGame& game, int client_h, const motion_request& request, motion_reject::type reason,
		std::string_view detail, bool timing, uint32_t now)
	{
		const uint32_t debt = game.m_client_list[client_h]->m_action_state.debt_ms(now);
		const uint16_t wait_ms = reason == motion_reject::too_fast ? budget_wait_ms(debt) : 0;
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
			hb::logger::warn<log_channel::security>("Motion refused ({}): IP={} player={} action={} debt={}ms",
				detail, client->m_ip_address, client->m_char_name, request.action, debt);
		}

		if (timing && client->m_action_state.record_violation(now))
		{
			hb::logger::warn<log_channel::security>("Speed hack: IP={} player={}, sustained motion timing refusals ({}), disconnected",
				client->m_ip_address, client->m_char_name, detail);
			game.delete_client(client_h, true, true);
		}
	}

	// The existing handler for each action. Returns 0 (could not run), 1 (accepted), 2 (rejected: position desync) or,
	// from client_motion_move_handler, move_blocked with blocked_reason set.
	int resolve(CGame& game, int client_h, motion_request& request, motion_reject::type& blocked_reason)
	{
		switch (request.action)
		{
		case Type::stop:
			return game.client_motion_stop_handler(client_h, request.x, request.y, request.dir);
		case Type::Run:
			return game.client_motion_move_handler(client_h, request.seq, request.x, request.y, request.dir, 1, blocked_reason);
		case Type::Move:
			return game.client_motion_move_handler(client_h, request.seq, request.x, request.y, request.dir, 2, blocked_reason);
		case Type::DamageMove:
		case Type::AttackMove:
			return game.client_motion_move_handler(client_h, request.seq, request.x, request.y, request.dir, 0, blocked_reason);
		case Type::Attack:
			game.m_combat_manager->check_attack_type(client_h, &request.type);
			return game.client_motion_attack_handler(client_h, request.x, request.y, request.dx, request.dy, request.type,
				request.dir, request.target_id, request.client_time);
		case Type::GetItem:
			return game.m_item_manager->client_motion_get_item_handler(client_h, request.x, request.y, request.dir);
		case Type::Magic:
			return game.m_magic_manager->client_motion_magic_handler(client_h, request.x, request.y, request.dir);
		default:
			return 0;
		}
	}

	// Broadcast of an accepted action (broadcast.h), with what ran just before and after it in 3.82.
	void emit_accepted(CGame& game, int client_h, const motion_request& request)
	{
		CClient* client = game.m_client_list[client_h];
		if (client == nullptr)
		{
			return;
		}
		switch (request.action)
		{
		case Type::Attack:
			if (request.type >= 20)
			{
				client->m_super_attack_left = std::max(client->m_super_attack_left - 1, 0);
				game.send_notify_msg(0, client_h, hb::shared::net::Notify::SuperAttackLeft, 0, 0, 0, 0);
			}
			break;
		case Type::Magic:
			client->m_magic_pause_time = true;
			break;
		default:
			break;
		}

		broadcast_motion(game, health::player(client_h), request.action, build_motion_payload(*client, request));

		switch (request.action)
		{
		case Type::AttackMove:
			// The swing lands from the tile the dash reached. Its answer is ignored: the dash's MoveConfirm is the
			// one reply, and a swing that cannot land draws no reject.
			client = game.m_client_list[client_h];
			if (client != nullptr)
			{
				game.client_motion_attack_handler(client_h, client->m_x, client->m_y, request.dx, request.dy, request.type,
					request.dir, request.target_id, request.client_time, true);
			}
			break;
		case Type::Magic:
			client = game.m_client_list[client_h];
			if (client != nullptr)
			{
				client->m_spell_count++;
				game.m_magic_manager->check_client_magic_frequency(client_h, request.client_time);
			}
			break;
		default:
			break;
		}
	}

	// What ran after every request in 3.82, whatever the handler answered.
	void after_resolve(CGame& game, int client_h, const motion_route& route, const motion_request& request)
	{
		CClient* client = game.m_client_list[client_h];
		if (client == nullptr)
		{
			return;
		}
		if (route.kill_check && client->m_hp <= 0)
		{
			game.m_combat_manager->client_killed_handler(client_h, 0, 0, 1);
			client = game.m_client_list[client_h];
			if (client == nullptr)
			{
				return;
			}
		}
		switch (route.clock)
		{
		case clock_check::move:
			record_move_clock(*client, request.client_time);
			break;
		case clock_check::attack:
			client->m_attack_freq_time = request.client_time;
			break;
		case clock_check::none:
			break;
		}
	}
} // namespace

void handle_motion(CGame& game, int client_h, motion_request request)
{
	CClient* client = game.m_client_list[client_h];
	const int sent_action = request.action;
	// Without stamina a Run is a walk, as the client makes it (it runs only while its sp is at least 1): priced,
	// moved and broadcast as one.
	if (request.action == Type::Run && client->m_sp <= 0)
	{
		request.action = Type::Move;
	}

	const motion_route* route = find_route(request.action);
	if (route == nullptr)
	{
		motion_reply::reject(game, client_h, request.seq, motion_reject::invalid, 0, true);
		return;
	}

	const uint32_t now = GameClock::GetTimeMS();
	// A DamageMove is the client playing a knockback the server sent; on its own it would be a free step.
	if (request.action == Type::DamageMove)
	{
		// Under illusion movement now the steps also count reversed: the effect may have started since the knockback.
		const bool illusion_now = client->m_magic_effect_status[hb::shared::magic::Confuse] == illusion_movement;
		switch (client->m_action_state.take_knockback(request.dir, illusion_now, now))
		{
		case action_state::knockback_claim::taken:
			break;
		case action_state::knockback_claim::none_pending:
			refuse(game, client_h, request, motion_reject::knockback_invalid, "no_knockback_pending", false, now);
			return;
		case action_state::knockback_claim::wrong_dir:
			refuse(game, client_h, request, motion_reject::knockback_invalid, "knockback_wrong_dir", false, now);
			return;
		}
	}

	// Priced from the status before the handler runs.
	const uint32_t cost_ms = budget_cost_ms(*client, request.action);
	const action_result::type verdict = validate(*client, *route, request, sent_action, now, cost_ms);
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
	const int result = resolve(game, client_h, request, blocked_reason);
	client = game.m_client_list[client_h];
	if (client != nullptr)
	{
		if (result == 1)
		{
			// The reply goes first (3.82: the handler sent it last, before the broadcast). A failed send disconnected
			// the client: nothing more runs.
			if (route->confirm && !motion_reply::confirm(game, client_h, request.seq))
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
			emit_accepted(game, client_h, request);
		}
		else if (result == 2)
		{
			// Not through refuse(): a desync is not abuse, and it must not spend the security log's quota.
			motion_reply::reject(game, client_h, request.seq, motion_reject::bad_origin, 0, true);
		}
		else if (result == move_blocked)
		{
			// Every move kind, DamageMove included, gets its reject; only the routes that charge pay for it.
			// reject_step returns false exactly when it disconnected the client.
			if (motion_reply::reject_step(game, client_h, request.seq, blocked_reason) && route->charge_failed)
			{
				client->m_action_state.begin(request.action, now, failed_move_cost_ms);
			}
		}
		else
		{
			// The handler could not run the request (a bad direction, a target off the map, an inconsistent equipped item):
			// one MotionReject, as for any refusal. Steps are charged first; the reject can disconnect.
			if (route->charge_failed)
			{
				client->m_action_state.begin(request.action, now, failed_move_cost_ms);
			}
			motion_reply::reject(game, client_h, request.seq, motion_reject::invalid, 0, true);
		}
	}
	after_resolve(game, client_h, *route, request);
}

namespace
{
	struct npc_step_result
	{
		char map_index;
		short from_x, from_y, to_x, to_y;
	};

	// Moves npc_h one tile toward dir on its map: the tile owners, then its position and facing.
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

	// Listeners run before the broadcast, as for players.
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
