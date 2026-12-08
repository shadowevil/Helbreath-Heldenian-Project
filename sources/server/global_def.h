#pragma once
#include <cstdint>
#include "common_types.h"
#include "net_constants.h"

namespace hb::server::config
{
	constexpr int GameTickMultiplier = 15; // (1 = 300ms ticks)
	/// 3.82 ran NpcProcess on its fixed 300 ms timer, so an NPC acts at its action time rounded up to this.
	constexpr uint32_t npc_process_interval_ms = 300;
	/// <summary>The main loop's tick period in milliseconds.</summary>
	constexpr uint32_t tick_interval_ms = 300 / GameTickMultiplier;
	/// <summary>Slices the NPC pass is spread over, one per tick: slice k visits the slots i with i % npc_pass_slices == k, so every slot is still visited once per npc_process_interval_ms (HH-0741).</summary>
	constexpr int npc_pass_slices = static_cast<int>(npc_process_interval_ms / tick_interval_ms);
	/// <summary>Milliseconds between two slices of the NPC pass.</summary>
	constexpr uint32_t npc_slice_interval_ms = npc_process_interval_ms / npc_pass_slices;
	static_assert(npc_process_interval_ms % tick_interval_ms == 0, "the NPC pass must split into whole ticks");
}