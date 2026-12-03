#pragma once
#include <cstdint>
#include "common_types.h"
#include "net_constants.h"

namespace hb::server::config
{
	constexpr int GameTickMultiplier = 15; // (1 = 300ms ticks)
	/// 3.82 ran NpcProcess on its fixed 300 ms timer, so an NPC acts at its action time rounded up to this.
	constexpr uint32_t npc_process_interval_ms = 300;
}