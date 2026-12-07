// bot_platform.h: the bot host's few operating-system calls behind portable functions (d-194: OS calls live only in bot_platform.cpp).

#pragma once

#include <cstdint>

namespace hb::bot_host
{

/// <summary>This process's id.</summary>
/// <tags>platform, process</tags>
std::uint32_t current_process_id();

/// <summary>Whether a process with this id is running now. 0 is never a process. A process the host may not inspect counts as running
/// (the safe answer for a lock). Both platforms answer alike for an ended process: Windows by its handle's signal, Linux by kill(pid, 0)
/// and then the state in /proc/&lt;pid&gt;/stat, because kill() succeeds on a zombie (ended, not yet reaped) that Windows calls gone.
/// Linux without /proc, or a stat it cannot read, counts a zombie as running. A pid means something only on the machine that wrote it:
/// the locks that use this (bots/shared, bots/reports) need their folders local to one machine.</summary>
/// <tags>platform, process, locks</tags>
bool process_alive(std::uint32_t pid);

} // namespace hb::bot_host
