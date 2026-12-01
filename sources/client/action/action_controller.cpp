#include "action_controller.h"
#include "reconcile.h"
#include "../agent_journal.h"
#include "../game.h"
#include "../game_mode_manager.h"
#include "../game_timer.h"
#include "../map_data.h"
#include "../player.h"
#include "log.h"
#include "packet/shared_packets.h"
#include "../packet_send_helpers.h"

#include <algorithm>

#include "game/action/action_def.h"
#include "game/action/action_timing.h"
#include "claude_testing.h"
#ifdef DEF_CLAUDE_TESTING
#include "../frame_trace.h"
#endif

using namespace hb::shared::action;
using namespace hb::shared::direction;

namespace hb::client::action
{

namespace act = hb::shared::action;
namespace Type = act::Type;

/// <summary>True once `now` has reached `at` on the wrapping 32-bit clock.</summary>
/// <tags>timer, wrapping clock</tags>
static constexpr bool reached(uint32_t now, uint32_t at)
{
	return static_cast<int32_t>(now - at) >= 0;
}

static constexpr uint32_t later(uint32_t a, uint32_t b)
{
	return reached(a, b) ? a : b;
}

static uint32_t duration_of(int action, const timing_status& status)
{
	return act::action_duration_ms(action, status.attack_delay, status.magic_mastered, status.frozen);
}

#ifdef DEF_CLAUDE_TESTING
/// <summary>The frame trace's names for what ended a lock (frame_trace.h), by the action's lock rule.</summary>
/// <tags>frame trace, action lock</tags>
static hb::client::unlock_path::type unlock_path_of(int action)
{
	switch (act::lock_rule_of(action))
	{
	case act::lock_kind::step_chain:
		return hb::client::unlock_path::movement;
	case act::lock_kind::turn_floor:
		return hb::client::unlock_path::rotation;
	case act::lock_kind::swing:
		return hb::client::unlock_path::attack_cooldown;
	case act::lock_kind::slide_then_frames:
	case act::lock_kind::frames:
		break;
	}
	return hb::client::unlock_path::animation_end;
}
#endif

void action_controller::reset()
{
	const uint16_t next_seq = m_next_seq;
	*this = action_controller{};
	m_next_seq = next_seq;
}

void action_controller::begin(int action, uint32_t now, const timing_status& server_status)
{
	if (m_state == controller_state::locked)
	{
		return;
	}
	timing_status status = server_status;
	status.attack_delay = std::max(status.attack_delay, m_gear_delay);
	m_action = action;
	m_sent_at = now;
	m_state = controller_state::acting;
	const act::action_def* row = act::find_def(action);
	m_hold_ms = row != nullptr ? row->post_action_hold_ms : 0;

	const uint32_t duration = duration_of(action, status);
	switch (act::lock_rule_of(action))
	{
	case act::lock_kind::turn_floor:
		m_ends_at = now + turn_floor_ms;
		break;
	case act::lock_kind::step_chain:
		if (status.quick_actions)
		{
			// A step sent while the last one still slides queues behind it, so the slides run back to back: each
			// unlocks quick_chain_percent into its own slide, and the cadence is one duration per step.
			const uint32_t slide_start = m_motion_end != 0 ? later(now, m_motion_end) : now;
			m_motion_end = slide_start + duration;
			m_ends_at = slide_start + duration * act::quick_chain_percent / 100;
		}
		else
		{
			m_motion_end = now + duration;
			m_ends_at = m_motion_end;
		}
		break;
	case act::lock_kind::swing:
		// The whole animation (13 frames for the dash); never before the swing time the server checks.
		m_swing_floor = now + static_cast<uint32_t>(act::effective_swing_time_ms(status.attack_delay, status.frozen));
		m_ends_at = now + duration;
		if (act::crosses_tile(action)) // the dash slides its tile
		{
			m_motion_end = now + act::slide_duration_ms(action, status.frozen);
		}
		break;
	case act::lock_kind::slide_then_frames:
		m_motion_end = now + act::slide_duration_ms(action, status.frozen);
		m_ends_at = now + duration;
		break;
	case act::lock_kind::frames: // GetItem, Magic, and an id with no row
		m_ends_at = now + duration;
		break;
	}
}

uint16_t action_controller::note_sent(in_flight_request request)
{
	if (m_in_flight == in_flight_capacity)
	{
		pop_oldest(); // true overflow: evict the oldest
	}
	request.seq = m_next_seq++;
	m_ring[(m_ring_head + m_in_flight) % in_flight_capacity] = request;
	m_in_flight++;
	return request.seq;
}

bool action_controller::can_turn_while_locked() const
{
	if (m_state != controller_state::acting)
	{
		return false;
	}
	const act::action_def* row = act::find_def(m_action);
	return row == nullptr || !row->blocking;
}

void action_controller::begin_turn_while_locked(uint32_t now)
{
	m_sent_at = now;
	m_ends_at = later(m_ends_at, now + turn_floor_ms);
}

void action_controller::begin_point_command(uint32_t now)
{
	if (m_state == controller_state::locked)
	{
		return;
	}
	if (m_state == controller_state::acting)
	{
		m_ends_at = later(m_ends_at, now + turn_floor_ms);
	}
	else
	{
		m_action = Type::stop;
		m_hold_ms = 0;
		m_ends_at = now + turn_floor_ms;
		m_state = controller_state::acting;
	}
	m_sent_at = now;
}

bool action_controller::is_in_flight(uint16_t seq) const
{
	return find(seq) >= 0;
}

std::optional<in_flight_request> action_controller::retire(uint16_t seq)
{
	const int position = find(seq);
	if (position < 0)
	{
		return std::nullopt;
	}
	if (static_cast<int16_t>(seq - m_gear_seq) >= 0)
	{
		m_gear_delay = 0;
		m_gear_weapon.reset();
	}
	const in_flight_request request = m_ring[(m_ring_head + position) % in_flight_capacity];
	for (int retired = 0; retired <= position; ++retired)
	{
		pop_oldest();
	}
	return request;
}

bool action_controller::on_confirm(uint16_t seq)
{
	if (!retire(seq))
	{
		return false;
	}
	reset_retries();
	return true;
}

void action_controller::note_gear_change(int attack_delay, std::optional<int16_t> weapon_id)
{
	m_gear_delay = std::max(m_gear_delay, attack_delay);
	m_gear_seq = m_next_seq;
	if (weapon_id)
	{
		m_gear_weapon = weapon_id;
	}
}

bool action_controller::use_retry()
{
	if (m_retries >= max_reject_retries)
	{
		return false;
	}
	m_retries++;
	return true;
}

int action_controller::find(uint16_t seq) const
{
	for (int position = 0; position < m_in_flight; ++position)
	{
		if (m_ring[(m_ring_head + position) % in_flight_capacity].seq == seq)
		{
			return position;
		}
	}
	return -1;
}

void action_controller::pop_oldest()
{
	if (m_in_flight > 0)
	{
		m_ring_head = static_cast<uint8_t>((m_ring_head + 1) % in_flight_capacity);
		m_in_flight--;
	}
}

void action_controller::on_reject(uint32_t now, uint32_t wait_ms)
{
	clear_in_flight();
	m_motion_end = 0;
	if (m_state == controller_state::locked)
	{
		return;
	}
	if (m_state == controller_state::acting)
	{
		m_action = Type::stop;
		m_ends_at = m_sent_at + turn_floor_ms;
		if (wait_ms > 0)
		{
			m_ends_at = later(m_ends_at, now + wait_ms);
		}
		return;
	}
	if (wait_ms == 0)
	{
		return;
	}
	// Free by time, but the server wants a wait: a lock of its own, with no hold after it (a swing's hold already
	// running is kept).
	m_action = Type::stop;
	m_hold_ms = 0;
	m_ends_at = now + wait_ms;
	m_state = controller_state::acting;
}

void action_controller::on_damaged(int reaction, uint32_t now, const timing_status& status, bool while_walking)
{
	if (m_state == controller_state::locked)
	{
		return;
	}
	uint32_t reaction_end = now + duration_of(reaction, status);
	if (while_walking)
	{
		// The step's animation keeps playing (no hit reaction is drawn): the lock ends with the step's slide, or
		// turn_floor_ms after the hit once the slide is over (3.82's rotation unlock).
		const bool sliding = m_motion_end != 0 && !reached(now, m_motion_end);
		reaction_end = sliding ? m_motion_end : now + turn_floor_ms;
	}
	const act::action_def* row = act::find_def(m_action);
	const bool acting = m_state == controller_state::acting;
	const bool keeps_own_end = acting && row != nullptr && !row->interruptible;
	m_ends_at = keeps_own_end ? later(m_ends_at, reaction_end) : reaction_end;
	if (!acting)
	{
		m_hold_ms = 0; // a hit reaction has no hold of its own; one from a swing or cast in progress is kept
	}
	m_action = reaction;
	m_sent_at = now;
	m_state = controller_state::acting;
}

void action_controller::on_killed()
{
	m_state = controller_state::locked;
}

void action_controller::clear_in_flight()
{
	m_ring_head = 0;
	m_in_flight = 0;
}

uint32_t action_controller::oldest_age_ms(uint32_t now) const
{
	if (m_in_flight == 0)
	{
		return 0;
	}
	const int32_t age = static_cast<int32_t>(now - m_ring[m_ring_head].sent_at); // wrap-safe; never negative below
	return age > 0 ? static_cast<uint32_t>(age) : 0;
}

void action_controller::update(uint32_t now)
{
	// Age out first, dead or alive: an aged-out request only leaves the ring (no position correction; a reject does
	// that), and the settle below lifts the awaiting state once the count is under the limit.
	while (m_in_flight > 0 && oldest_age_ms(now) > in_flight_max_age_ms)
	{
		pop_oldest();
	}
	if (m_state == controller_state::locked)
	{
		return;
	}
	if (m_state == controller_state::acting)
	{
		const uint32_t end = unlock_at();
		if (!reached(now, end))
		{
			return;
		}
		if (m_hold_ms > 0)
		{
			m_hold_until = end + m_hold_ms;
		}
		m_swing_floor = 0;
#ifdef DEF_CLAUDE_TESTING
		hb::client::frame_trace::get().note_unlock(unlock_path_of(m_action));
#endif
	}
	settle(now);
}

bool action_controller::is_command_available() const
{
	return m_state != controller_state::acting && m_state != controller_state::locked;
}

bool action_controller::can_move(uint32_t now) const
{
	return m_hold_until == 0 || reached(now, m_hold_until);
}

uint32_t action_controller::unlock_at() const
{
	return m_swing_floor == 0 ? m_ends_at : later(m_ends_at, m_swing_floor);
}

void action_controller::settle(uint32_t now)
{
	if (m_hold_until != 0 && reached(now, m_hold_until))
	{
		m_hold_until = 0;
	}
	if (m_in_flight >= max_in_flight)
	{
		m_state = controller_state::awaiting;
	}
	else if (m_hold_until != 0)
	{
		m_state = controller_state::hold;
	}
	else
	{
		m_state = controller_state::idle;
	}
}

void send_motion(CGame* game, uint16_t action, direction dir, const motion_payload& payload)
{
	hb::client::action::in_flight_request request{};
	request.action = action;
	request.from_x = game->m_player->m_player_x;
	request.from_y = game->m_player->m_player_y;
	request.to_x = request.from_x;
	request.to_y = request.from_y;
	request.sent_at = GameClock::get_time_ms();
	const action_def* row = find_def(action);
	if (row != nullptr && row->moves)
	{
		ApplyOffset(dir, request.to_x, request.to_y);
	}

	const uint16_t seq = game->m_player->m_Controller.action().note_sent(request);
	switch (row != nullptr ? row->request_shape : request_shape_kind::plain)
	{
	case request_shape_kind::attack:
		game->send_game_packet(hb::net::make_motion_attack(action, seq, request.from_x, request.from_y, dir,
			payload.target_x, payload.target_y, payload.attack_type, payload.target_id));
		break;
	case request_shape_kind::magic:
		game->send_game_packet(hb::net::make_motion_magic(seq, request.from_x, request.from_y, dir, payload.magic_type));
		break;
	case request_shape_kind::plain:
		game->send_game_packet(hb::net::make_motion(action, seq, request.from_x, request.from_y, dir));
		break;
	}
#ifdef DEF_CLAUDE_TESTING
	hb::client::journal_record(hb::client::journal_channel::state_player, "motion_sent", [&](hb::client::journal_fields& fields)
	{
		fields.add("seq", seq).add("action", static_cast<int>(action)).add("dir", static_cast<int>(dir))
			.add("from_x", request.from_x).add("from_y", request.from_y)
			.add("to_x", request.to_x).add("to_y", request.to_y)
			.add("in_flight", static_cast<int>(game->m_player->m_Controller.get_command_count()));
	});
#endif
}

void send_step(CGame* game, uint16_t action, direction dir)
{
	game->m_player->m_player_dir = dir;
	send_motion(game, action, dir);
	ApplyOffset(dir, game->m_player->m_player_x, game->m_player->m_player_y);
	game->m_map_data->set_owner(game->m_player->m_player_object_id, game->m_player->m_player_x, game->m_player->m_player_y, game->m_player->m_player_type, game->m_player->m_player_dir,
		game->m_player->m_playerAppearance, // v1.4
		game->m_player->m_playerStatus, game->m_player->m_player_name,
		static_cast<short>(action), 0, 0, 0);
	game->m_player->m_Controller.action().begin(action, GameClock::get_time_ms(), hb::client::action::action_timing(*game->m_player));
	game->m_player->m_Controller.set_prev_move(game->m_player->m_player_x, game->m_player->m_player_y);
}

void check_lag_watchdog(CGame* game, uint32_t time)
{
	if (game->m_player->m_Controller.get_command_count() >= hb::client::action::max_in_flight)
	{
		game->m_net_lag_count++;
		if (game->m_net_lag_count >= 7)
		{
			const auto& lag_action = game->m_player->m_Controller.action();
			hb::logger::warn("Lag watchdog: closing link, in_flight={} oldest_age_ms={} hp={} dead={}",
				static_cast<int>(lag_action.in_flight()), lag_action.oldest_age_ms(time), game->m_player->m_hp,
				lag_action.is_dead());
			hb::client::change_game_mode(game, GameMode::ConnectionLost);
			game->game_link().close();
			return;
		}
	}
	else game->m_net_lag_count = 0;
}

} // namespace hb::client::action
