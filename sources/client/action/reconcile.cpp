#include "reconcile.h"

#include "action_controller.h"
#include "../config_manager.h"
#include "../player.h"
#include "game/action/action_result.h"

#include <algorithm>
#include <cmath>

namespace hb::client::action
{

namespace
{
	namespace motion_reject = hb::shared::action::motion_reject;

	constexpr float tile_px = 32.0f;
}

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

} // namespace hb::client::action
