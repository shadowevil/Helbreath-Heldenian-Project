// bot_platform.cpp: the bot host's operating-system calls (d-194). Notes: bot_platform.h.

#include "bot_platform.h"

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <cerrno>
#include <format>
#include <fstream>
#include <iterator>
#include <signal.h>
#include <string>
#include <unistd.h>
#endif

namespace hb::bot_host
{

std::uint32_t current_process_id()
{
#ifdef _WIN32
	return static_cast<std::uint32_t>(GetCurrentProcessId());
#else
	return static_cast<std::uint32_t>(getpid());
#endif
}

bool process_alive(std::uint32_t pid)
{
	if (pid == 0) return false;
#ifdef _WIN32
	HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION | SYNCHRONIZE, FALSE, static_cast<DWORD>(pid));
	if (!process) return GetLastError() == ERROR_ACCESS_DENIED;   // no such process, unless it exists but is not ours to open
	// A process handle is signalled once the process has ended (no exit-code guess: an exit code may be 259 too); a failed wait is no
	// proof of an end, so only the signal counts as gone
	const bool running = WaitForSingleObject(process, 0) != WAIT_OBJECT_0;
	CloseHandle(process);
	return running;
#else
	if (pid > static_cast<std::uint32_t>(INT32_MAX)) return false;   // no pid_t holds it
	if (kill(static_cast<pid_t>(pid), 0) != 0 && errno != EPERM) return false;
	// kill() succeeds on a zombie (ended, not yet reaped), which Windows reports as gone: its state in /proc/<pid>/stat, the letter after
	// the ") " that closes the command name, is Z. An unreadable stat leaves the answer at running
	std::ifstream stat_file(std::format("/proc/{}/stat", pid));
	const std::string line{std::istreambuf_iterator<char>(stat_file), std::istreambuf_iterator<char>()};
	const std::size_t name_end = line.rfind(") ");
	return name_end == std::string::npos || name_end + 2 >= line.size() || line[name_end + 2] != 'Z';
#endif
}

} // namespace hb::bot_host
