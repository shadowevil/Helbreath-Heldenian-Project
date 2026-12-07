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
#include <signal.h>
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
	HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, static_cast<DWORD>(pid));
	if (!process) return GetLastError() == ERROR_ACCESS_DENIED;   // no such process, unless it exists but is not ours to open
	DWORD code = 0;
	const bool running = GetExitCodeProcess(process, &code) && code == STILL_ACTIVE;
	CloseHandle(process);
	return running;
#else
	if (pid > static_cast<std::uint32_t>(INT32_MAX)) return false;   // no pid_t holds it
	return kill(static_cast<pid_t>(pid), 0) == 0 || errno == EPERM;
#endif
}

} // namespace hb::bot_host
