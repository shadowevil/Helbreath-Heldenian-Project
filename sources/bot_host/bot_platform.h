// bot_platform.h: the bot host's few operating-system calls behind portable functions (d-194: OS calls live only in bot_platform.cpp).

#pragma once

#include <cstdint>

namespace hb::bot_host
{

/// <summary>This process's id.</summary>
/// <tags>platform, process</tags>
std::uint32_t current_process_id();

/// <summary>Whether a process with this id is running now. 0 is never a process. A process the host may not inspect counts as running
/// (the safe answer for a lock).</summary>
/// <tags>platform, process, locks</tags>
bool process_alive(std::uint32_t pid);

} // namespace hb::bot_host
