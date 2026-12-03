#include "reconcile.h"

#include "action_controller.h"
#include "../config_manager.h"
#include "../agent_journal.h"
#include "../audio_manager.h"
#include "../client_skills.h"
#include "../event_list_manager.h"
#include "../game.h"
#include "../game_timer.h"
#include "../localization.h"
#include "../map_data.h"
#include "../network_message_manager.h"
#include "../player.h"
#include "../screen_on_game.h"
#include "net_messages.h"
#include "packet/shared_packets.h"
#include "game/action/action_result.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <optional>
#include <string_view>

using namespace hb::shared::net;
using namespace hb::shared::action;
using namespace hb::shared::direction;
using namespace hb::client::config;

namespace hb::client::action
{

namespace motion_reject = hb::shared::action::motion_reject;

constexpr float tile_px = 32.0f;

float correction_tiles(float offset_x, float offset_y)
{
	return std::max(std::fabs(offset_x), std::fabs(offset_y)) / tile_px;
}

correction::type correction_for(bool on_server_tile, float offset_x, float offset_y)
{
	if (on_server_tile)
	{
		return correction::none;
	}
	return correction_tiles(offset_x, offset_y) <= glide_max_tiles ? correction::glide : correction::snap;
}

reject_plan plan_reject(uint8_t reason, uint16_t wait_ms)
{
	switch (reason)
	{
	case motion_reject::blocked_entity:
		// Someone stands there: walk around them (3.82 stopped here).
		return { follow_up::repath, true, 0 };
	case motion_reject::blocked_terrain:
	case motion_reject::held:
		// The tile cannot be entered, or the server holds the player: a new click retries.
		return { follow_up::stop, true, 0 };
	case motion_reject::bad_origin:
		// The server has the player elsewhere: plan the walk again from there (3.82 stopped here).
		return { follow_up::repath, false, 0 };
	case motion_reject::too_fast:
		return { follow_up::wait, false, std::clamp<uint32_t>(wait_ms, turn_floor_ms, max_wait_ms) };
	default: // knockback_invalid, invalid, unspecified
		return { follow_up::stop, false, 0 };
	}
}

std::string_view to_string(correction::type mode)
{
	switch (mode)
	{
	case correction::none:  return "none";
	case correction::glide: return "glide";
	case correction::snap:  return "snap";
	}
	return "unknown";
}

std::string_view to_string(follow_up::type then)
{
	switch (then)
	{
	case follow_up::stop:   return "stop";
	case follow_up::repath: return "repath";
	case follow_up::wait:   return "wait";
	}
	return "unknown";
}

timing_status action_timing(const CPlayer& player)
{
	timing_status status;
	status.attack_delay = player.m_playerStatus.attack_delay;
	status.frozen = player.m_playerStatus.frozen;
	status.magic_mastered = player.m_skill_mastery[4] == 100; // skill 4 is magic
	status.quick_actions = config_manager::get().is_quick_actions_enabled();
	return status;
}

#ifdef DEF_CLAUDE_TESTING
/// <summary>Returns the journal's name for a motion reply code.</summary>
static std::string_view motion_reply_kind(uint16_t response)
{
	switch (response)
	{
	case Confirm::MotionConfirm: return "confirm";
	case Confirm::MotionReject: return "reject";
	case Confirm::MoveConfirm: return "move_confirm";
	default: return "other";
	}
}

/// <summary>Journals a reconcile: a matched reject put the local player from its predicted tile on the server's.</summary>
/// <tags>journal, reconcile, reject, prediction</tags>
/// <remarks>HH-0134. Records how the player was drawn there (mode; offset_x/y = the drawn position from the server tile's centre, in px; tiles = that distance) and what the walk does next (then; retries = re-path or wait follow-ups since the last confirm).</remarks>
static void journal_reconcile(short predicted_x, short predicted_y, short server_x, short server_y, uint8_t reason,
	hb::client::action::correction::type mode, float offset_x, float offset_y, hb::client::action::follow_up::type then,
	uint32_t wait_ms, uint8_t retries)
{
	hb::client::journal_record(hb::client::journal_channel::state_player, "reconcile", [&](hb::client::journal_fields& fields)
	{
		fields.add("mode", hb::client::action::to_string(mode))
			.add("reason", hb::shared::action::to_string(static_cast<motion_reject::type>(reason)))
			.add("from_x", predicted_x).add("from_y", predicted_y).add("to_x", server_x).add("to_y", server_y)
			.add("offset_x", offset_x).add("offset_y", offset_y)
			.add("tiles", hb::client::action::correction_tiles(offset_x, offset_y))
			.add("then", hb::client::action::to_string(then)).add("wait_ms", wait_ms).add("retries", retries);
	});
}
#endif

/// <summary>Plays the 3.82 MoveReject sound of a refused step, one for male and one for female characters.</summary>
static void play_bump_sound(short player_type)
{
	switch (player_type)
	{
	case 1:
	case 2:
	case 3:
		audio_manager::get().play_game_sound(sound_type::character, 12, 0);
		break;
	case 4:
	case 5:
	case 6:
		audio_manager::get().play_game_sound(sound_type::character, 13, 0);
		break;
	}
}

void motion_response_handler(CGame* game, char* packet_data, std::size_t msg_size)
{
	const auto* reply = hb::net::PacketCast<hb::net::PacketResponseMotionConfirm>(packet_data, msg_size);
	if (!reply) return;
	const uint16_t response = reply->header.msg_type;
	hb::client::action::action_controller& controller = game->m_player->m_Controller.action();
#ifdef DEF_CLAUDE_TESTING
	// Before the returns below, so a reply the client ignores is still on record (stale or ignored).
	hb::client::journal_record(hb::client::journal_channel::state_player, "motion_reply", [&](hb::client::journal_fields& fields)
	{
		const bool stale = !controller.is_in_flight(reply->seq);
		fields.add("kind", motion_reply_kind(response)).add("msg_type", response).add("seq", reply->seq)
			.add("in_flight_before", controller.in_flight()).add("stale", stale)
			.add("ignored", response == Confirm::MotionReject && (stale || game->m_player->m_hp <= 0));
		if (response == Confirm::MoveConfirm)
		{
			const auto* pkt = hb::net::PacketCast<hb::net::PacketResponseMotionMoveConfirm>(packet_data, msg_size);
			if (pkt != nullptr)
			{
				fields.add("view_x", pkt->x).add("view_y", pkt->y).add("dir", pkt->dir);
			}
		}
		else if (response == Confirm::MotionReject)
		{
			const auto* pkt = hb::net::PacketCast<hb::net::PacketResponseMotionReject>(packet_data, msg_size);
			if (pkt != nullptr)
			{
				fields.add("x", pkt->x).add("y", pkt->y).add("dir", pkt->dir)
					.add("reason", hb::shared::action::to_string(static_cast<motion_reject::type>(pkt->reason))).add("wait_ms", pkt->wait_ms);
			}
		}
	});
#endif

	switch (response) {
	case Confirm::MotionConfirm:
		controller.on_confirm(reply->seq);
		break;

	case Confirm::MotionReject:
	{
		const auto* pkt = hb::net::PacketCast<hb::net::PacketResponseMotionReject>(packet_data, msg_size);
		if (!pkt) return;
		// Stale: the answer to a request already given up (sent before an earlier reject or a teleport). The
		// earlier reject has placed the player; this one must not move it again. Retired before the HP check, so a
		// reject always drains its request (HH-0243).
		const std::optional<hb::client::action::in_flight_request> rejected = controller.retire(pkt->seq);
		if (!rejected) return;
		if (game->m_player->m_hp <= 0) return; // dead: the request is cleared, the player is not moved
		namespace action = hb::client::action;

		// The drawn position, from the server tile's centre: the predicted tile plus its slide at the map's frame time
		// (as set_owner carries a slide), read before set_owner moves the player and resets the vacated tile's slide.
		const uint32_t frame_time = game->m_map_data->m_frame_time;
		const short predicted_x = game->m_player->m_player_x;
		const short predicted_y = game->m_player->m_player_y;
		float offset_x = static_cast<float>((predicted_x - pkt->x) * 32);
		float offset_y = static_cast<float>((predicted_y - pkt->y) * 32);
		const int cell_x = predicted_x - game->m_map_data->m_pivot_x;
		const int cell_y = predicted_y - game->m_map_data->m_pivot_y;
		if (cell_x >= 0 && cell_x < MapDataSizeX && cell_y >= 0 && cell_y < MapDataSizeY)
		{
			EntityMotion slide = game->m_map_data->m_data[cell_x][cell_y].m_motion;
			slide.update(frame_time);
			offset_x += slide.m_current_offset_x;
			offset_y += slide.m_current_offset_y;
		}
		const action::correction::type mode = action::correction_for(predicted_x == pkt->x && predicted_y == pkt->y,
			offset_x, offset_y);
		action::reject_plan plan = action::plan_reject(pkt->reason, pkt->wait_ms);
		if (plan.then != action::follow_up::stop && !controller.use_retry())
		{
			plan.then = action::follow_up::stop;
		}
#ifdef DEF_CLAUDE_TESTING
		journal_reconcile(predicted_x, predicted_y, pkt->x, pkt->y, pkt->reason, mode, offset_x, offset_y, plan.then,
			plan.wait_ms, controller.retries());
#endif

		game->m_player->m_player_x = pkt->x;
		game->m_player->m_player_y = pkt->y;
		if (pkt->dir >= 1 && pkt->dir <= 8)
		{
			game->m_player->m_player_dir = static_cast<direction>(pkt->dir); // the server's facing
		}
		// Re-path and wait keep the command and destination: the walk goes on from the server tile once the lock ends.
		if (plan.then == action::follow_up::stop)
		{
			game->m_player->m_Controller.set_command(Type::stop);
			game->m_player->m_Controller.set_destination(game->m_player->m_player_x, game->m_player->m_player_y);
			controller.reset_retries();
		}
		// The server follows a blocked step with a NullAction broadcast carrying the player's appearance and status.
		const bool placed = game->m_map_data->set_owner(game->m_player->m_player_object_id, game->m_player->m_player_x, game->m_player->m_player_y, game->m_player->m_player_type, game->m_player->m_player_dir,
			game->m_player->m_playerAppearance,
			game->m_player->m_playerStatus, game->m_player->m_player_name,
			Type::stop, 0, 0, 0,
			0, plan.bump ? 7 : 0);
		// The camera follows the player's slide every frame (Screen_OnGame), so a glide moves it smoothly too. none: the
		// predicted tile is the server's and its own slide ends there.
		if (placed && mode != action::correction::none)
		{
			EntityMotion& motion = game->m_map_data->m_data[pkt->x - game->m_map_data->m_pivot_x][pkt->y - game->m_map_data->m_pivot_y].m_motion;
			if (mode == action::correction::glide)
			{
				motion.glide_from(offset_x, offset_y, frame_time, action::glide_ms);
			}
			else
			{
				motion.bump();
			}
		}
		controller.on_reject(GameClock::get_time_ms(), plan.wait_ms);
		game->on_game()->m_is_get_pointing_mode = false;
		if (plan.bump)
		{
			// The refused tile, which the path finder steers around on the next step.
			game->m_player->m_Controller.set_prev_move(rejected->to_x, rejected->to_y);
			game->m_player->m_Controller.set_prev_move_blocked(true);
			play_bump_sound(game->m_player->m_player_type);
		}
		break;
	}

	case Confirm::MoveConfirm:
	{
		const auto* pkt = hb::net::PacketCast<hb::net::PacketResponseMotionMoveConfirm>(packet_data, msg_size);
		if (!pkt) return;
		// The map data follows the struct: a reply whose block does not fit is ignored whole, before any of it applies.
		const char* map_data = packet_data + sizeof(hb::net::PacketResponseMotionMoveConfirm);
		if (!NetworkMessageHandlers::map_data_fits(map_data, msg_size - sizeof(hb::net::PacketResponseMotionMoveConfirm))) return;
		// Applied even when stale: the server did move the player and sent the view edge for that step, so the map
		// window must follow it. A MoveConfirm never moves the player's tile itself.
		const short map_x = pkt->x;
		const short map_y = pkt->y;
		const direction move_dir = static_cast<direction>(pkt->dir);
		game->m_player->m_sp = game->m_player->m_sp - pkt->stamina_cost;
		if (game->m_player->m_sp < 0) game->m_player->m_sp = 0;
		const int previous_hp = game->m_player->m_hp;
		game->m_player->m_hp = pkt->hp;

		if (game->m_player->m_hp != previous_hp)
		{
			if (game->m_player->m_hp < previous_hp)
			{
				const auto text = hb::client::localization::get().count("notice.movement.health_lost", previous_hp - game->m_player->m_hp);
				event_list_manager::get().add_event(text, 10);
				game->m_damaged_time = GameClock::get_time_ms();
				if ((game->on_game()->m_logout_count > 0) && (game->m_force_disconn == false))
				{
					game->on_game()->m_logout_count = -1;
					event_list_manager::get().add_event(hb::client::tr("notice.logout.hp_drop_canceled"), 10);
				}
			}
			else
			{
				const auto text = hb::client::localization::get().count("notice.movement.health_gained", game->m_player->m_hp - previous_hp);
				event_list_manager::get().add_event(text, 10);
			}
		}
		game->m_map_data->shift_map_data(move_dir);
		NetworkMessageHandlers::read_map_data(game, map_x, map_y, map_data, msg_size - sizeof(hb::net::PacketResponseMotionMoveConfirm));
		controller.on_confirm(pkt->seq);
	}
	break;
	}
}

} // namespace hb::client::action
