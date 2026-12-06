// bot_brain_check.h: --brain-check (HH-0655 plan section 7): the brain's pure parts checked against the real game data, no server.

#pragma once

#include "bot_config.h"

namespace hb::bot_host
{

/// <summary>Loads the game data and checks it, the personalities, the build spends and the character parser on hand-built messages;
/// one line per check. 0 when every check passed, 1 otherwise.</summary>
/// <tags>brain, self test, brain check</tags>
/// <remarks>B1's stub of the plan's synthetic-state harness: the planner scenarios join it as the planner grows (B2 onward). Needs
/// world.db and the formulas folder, never the secret or the server.</remarks>
int run_brain_check(const bot_config& config, const std::filesystem::path& config_dir);

} // namespace hb::bot_host
