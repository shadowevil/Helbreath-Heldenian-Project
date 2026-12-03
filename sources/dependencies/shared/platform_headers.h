// platform_headers.h: Centralized OS-specific header management
//
// Include this instead of <windows.h> directly. This header:
// 1. Configures Windows headers to minimize macro pollution
// 2. Includes the necessary OS headers
// 3. Undefines all Win32 macros that collide with game code
// 4. Defines platform-neutral native type aliases (NativeWindowHandle, NativeInstance)
// 5. Provides cross-platform wrappers in hb::platform namespace
//
// On non-Windows platforms, provides stub/fallback implementations.

#pragma once

#ifdef _WIN32

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif

#ifndef NOMINMAX
#define NOMINMAX
#endif

// Include winsock2 before windows.h to prevent winsock1 inclusion.
// ASIO requires winsock2 and will error if winsock1 was loaded first.
#include <winsock2.h>
#include <windows.h>
#include <mmsystem.h>

// Undefine Win32 macros that collide with game code identifiers.
// windows.h rewrites these to ...A/...W suffixed versions, breaking
// any class methods or functions with the same name.
#undef GetMessage
#undef SendMessage
#undef PostMessage
#undef DrawText
#undef CreateFont
#undef PlaySound
#undef CreateFile
#undef DeleteFile
#undef GetObject
#undef LoadImage
#undef GetClassName
#undef CreateWindow
#undef GetCommandLine
#undef draw_text

#endif // _WIN32

#include <algorithm>
#include <cstddef>
#include <cstdio>
#include <cwchar>
#include <limits>
#include <string>
#include <string_view>
#include <vector>

// Platform-neutral native type aliases.
// On Windows these resolve to the real Win32 types (zero casts needed).

namespace hb::shared::types {

#ifdef _WIN32
using NativeWindowHandle = HWND;
using NativeInstance = HINSTANCE;
#elif defined(__linux__)
using NativeWindowHandle = unsigned long;  // X11 Window
using NativeInstance = void*;
#elif defined(__APPLE__)
using NativeWindowHandle = void*;  // NSWindow*
using NativeInstance = void*;
#else
using NativeWindowHandle = void*;
using NativeInstance = void*;
#endif

} // namespace hb::shared::types

// hb::platform — Cross-platform wrappers for OS-level operations.
//
// Engine implementations (SFMLWindow, etc.) call these instead of
// Win32 APIs directly. On Linux, stubs return safe defaults.

namespace hb::platform
{

using handle = hb::shared::types::NativeWindowHandle;

// --- Screen queries ---

inline int get_screen_width()
{
#ifdef _WIN32
	return GetSystemMetrics(SM_CXSCREEN);
#else
	return 0;
#endif
}

inline int get_screen_height()
{
#ifdef _WIN32
	return GetSystemMetrics(SM_CYSCREEN);
#else
	return 0;
#endif
}

struct monitor_rect
{
	int x, y, width, height;
};

inline monitor_rect get_current_monitor_work_area(handle hwnd)
{
#ifdef _WIN32
	HMONITOR monitor = MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST);
	MONITORINFO info = {};
	info.cbSize = sizeof(info);
	if (GetMonitorInfo(monitor, &info))
	{
		return {
			info.rcWork.left,
			info.rcWork.top,
			info.rcWork.right - info.rcWork.left,
			info.rcWork.bottom - info.rcWork.top
		};
	}
#else
	(void)hwnd;
#endif
	return { 0, 0, 0, 0 };
}

inline monitor_rect get_current_monitor_size(handle hwnd)
{
#ifdef _WIN32
	HMONITOR monitor = MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST);
	MONITORINFO info = {};
	info.cbSize = sizeof(info);
	if (GetMonitorInfo(monitor, &info))
	{
		return {
			info.rcMonitor.left,
			info.rcMonitor.top,
			info.rcMonitor.right - info.rcMonitor.left,
			info.rcMonitor.bottom - info.rcMonitor.top
		};
	}
#else
	(void)hwnd;
#endif
	return { 0, 0, 0, 0 };
}

inline int get_monitor_refresh_rate()
{
#ifdef _WIN32
	DEVMODE dev_mode = {};
	dev_mode.dmSize = sizeof(dev_mode);
	if (EnumDisplaySettings(nullptr, ENUM_CURRENT_SETTINGS, &dev_mode))
	{
		if (dev_mode.dmDisplayFrequency > 0)
			return static_cast<int>(dev_mode.dmDisplayFrequency);
	}
#endif
	return 60;
}

/// <summary>The current refresh rate of the monitor hwnd is on (the primary without a window), in Hz: the exact rational rate
/// of the active display path (59.94 for a nominal 60) where Windows reports it, else the monitor mode's whole rate.</summary>
/// <tags>refresh rate, monitor hz, display timing, vsync</tags>
/// <remarks>0 where the platform cannot tell.</remarks>
inline double get_window_refresh_rate(handle hwnd)
{
#ifdef _WIN32
	const HMONITOR monitor = hwnd ? MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST)
		: MonitorFromPoint(POINT{0, 0}, MONITOR_DEFAULTTOPRIMARY);
	MONITORINFOEXW info = {};
	info.cbSize = sizeof(info);
	if (!monitor || !GetMonitorInfoW(monitor, &info))
		return 0.0;

	UINT32 path_count = 0;
	UINT32 mode_count = 0;
	if (GetDisplayConfigBufferSizes(QDC_ONLY_ACTIVE_PATHS, &path_count, &mode_count) == ERROR_SUCCESS)
	{
		std::vector<DISPLAYCONFIG_PATH_INFO> paths(path_count);
		std::vector<DISPLAYCONFIG_MODE_INFO> modes(mode_count);
		if (QueryDisplayConfig(QDC_ONLY_ACTIVE_PATHS, &path_count, paths.data(), &mode_count, modes.data(), nullptr) == ERROR_SUCCESS)
		{
			for (UINT32 i = 0; i < path_count; ++i)
			{
				DISPLAYCONFIG_SOURCE_DEVICE_NAME source = {};
				source.header.type = DISPLAYCONFIG_DEVICE_INFO_GET_SOURCE_NAME;
				source.header.size = sizeof(source);
				source.header.adapterId = paths[i].sourceInfo.adapterId;
				source.header.id = paths[i].sourceInfo.id;
				if (DisplayConfigGetDeviceInfo(&source.header) != ERROR_SUCCESS
					|| std::wcscmp(source.viewGdiDeviceName, info.szDevice) != 0)
					continue;
				const DISPLAYCONFIG_RATIONAL rate = paths[i].targetInfo.refreshRate;
				if (rate.Numerator > 0 && rate.Denominator > 0)
					return static_cast<double>(rate.Numerator) / static_cast<double>(rate.Denominator);
			}
		}
	}

	DEVMODEW dev_mode = {};
	dev_mode.dmSize = sizeof(dev_mode);
	if (EnumDisplaySettingsW(info.szDevice, ENUM_CURRENT_SETTINGS, &dev_mode) && dev_mode.dmDisplayFrequency > 1)
		return static_cast<double>(dev_mode.dmDisplayFrequency);
	return 0.0;
#else
	(void)hwnd;
	return 0.0;
#endif
}

// The refresh rates the primary display's driver offers; width/height > 0 limits them to that size.
// Empty where the platform cannot enumerate them.
inline std::vector<int> get_display_refresh_rates(int width = 0, int height = 0)
{
	std::vector<int> rates;
#ifdef _WIN32
	DEVMODE dev_mode = {};
	dev_mode.dmSize = sizeof(dev_mode);
	for (DWORD i = 0; EnumDisplaySettings(nullptr, i, &dev_mode); ++i)
	{
		const bool size_matches = width <= 0 || (static_cast<int>(dev_mode.dmPelsWidth) == width
			&& static_cast<int>(dev_mode.dmPelsHeight) == height);
		const int rate = static_cast<int>(dev_mode.dmDisplayFrequency);
		if (size_matches && rate > 1 && std::find(rates.begin(), rates.end(), rate) == rates.end())
			rates.push_back(rate);
	}
#else
	(void)width; (void)height;
#endif
	return rates;
}

/// <summary>Switch the primary display, already in exclusive fullscreen at width x height, to that size at rate Hz.</summary>
/// <tags>exclusive fullscreen, monitor mode, display switch</tags>
/// <remarks>SFML's fullscreen switch sets only size and depth, so Windows picks the rate; this sets it (as SDL's
/// DM_DISPLAYFREQUENCY). Returns false where unsupported or when the driver refuses.</remarks>
inline bool set_display_refresh_rate(int width, int height, int rate)
{
#ifdef _WIN32
	DEVMODE dev_mode = {};
	dev_mode.dmSize = sizeof(dev_mode);
	if (!EnumDisplaySettings(nullptr, ENUM_CURRENT_SETTINGS, &dev_mode))
		return false;
	dev_mode.dmPelsWidth = static_cast<DWORD>(width);
	dev_mode.dmPelsHeight = static_cast<DWORD>(height);
	dev_mode.dmDisplayFrequency = static_cast<DWORD>(rate);
	dev_mode.dmFields = DM_PELSWIDTH | DM_PELSHEIGHT | DM_BITSPERPEL | DM_DISPLAYFREQUENCY;
	if (ChangeDisplaySettingsEx(nullptr, &dev_mode, nullptr, CDS_TEST, nullptr) != DISP_CHANGE_SUCCESSFUL)
		return false;
	// CDS_FULLSCREEN: temporary, so SFML's ChangeDisplaySettings(nullptr, 0) on leaving restores the registry mode
	return ChangeDisplaySettingsEx(nullptr, &dev_mode, nullptr, CDS_FULLSCREEN, nullptr) == DISP_CHANGE_SUCCESSFUL;
#else
	(void)width; (void)height; (void)rate;
	return false;
#endif
}

// --- Timer resolution ---

inline void set_timer_resolution(unsigned int ms)
{
#ifdef _WIN32
	timeBeginPeriod(ms);
#else
	(void)ms;
#endif
}

inline void restore_timer_resolution(unsigned int ms)
{
#ifdef _WIN32
	timeEndPeriod(ms);
#else
	(void)ms;
#endif
}

// --- Window management ---

inline void add_minimize_button(handle hwnd)
{
#ifdef _WIN32
	LONG style = GetWindowLong(hwnd, GWL_STYLE);
	style |= WS_MINIMIZEBOX;
	SetWindowLong(hwnd, GWL_STYLE, style);
	SetWindowPos(hwnd, nullptr, 0, 0, 0, 0,
		SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_FRAMECHANGED);
#else
	(void)hwnd;
#endif
}

inline void position_window(handle hwnd, int x, int y, int client_w, int client_h)
{
#ifdef _WIN32
	RECT rect = { 0, 0, client_w, client_h };
	DWORD style = static_cast<DWORD>(GetWindowLong(hwnd, GWL_STYLE));
	DWORD ex_style = static_cast<DWORD>(GetWindowLong(hwnd, GWL_EXSTYLE));
	AdjustWindowRectEx(&rect, style, FALSE, ex_style);
	SetWindowPos(hwnd, HWND_TOP, x, y,
		rect.right - rect.left, rect.bottom - rect.top, SWP_SHOWWINDOW);
#else
	(void)hwnd; (void)x; (void)y; (void)client_w; (void)client_h;
#endif
}

inline void resize_window(handle hwnd, int client_w, int client_h)
{
#ifdef _WIN32
	RECT rect = { 0, 0, client_w, client_h };
	DWORD style = static_cast<DWORD>(GetWindowLong(hwnd, GWL_STYLE));
	DWORD ex_style = static_cast<DWORD>(GetWindowLong(hwnd, GWL_EXSTYLE));
	AdjustWindowRectEx(&rect, style, FALSE, ex_style);
	SetWindowPos(hwnd, HWND_TOP, 0, 0,
		rect.right - rect.left, rect.bottom - rect.top, SWP_NOMOVE | SWP_SHOWWINDOW);
#else
	(void)hwnd; (void)client_w; (void)client_h;
#endif
}

inline void focus_window(handle hwnd)
{
#ifdef _WIN32
	SetForegroundWindow(hwnd);
	SetFocus(hwnd);
#else
	(void)hwnd;
#endif
}

inline bool get_client_size(handle hwnd, int& width, int& height)
{
#ifdef _WIN32
	RECT client_rect;
	if (GetClientRect(hwnd, &client_rect))
	{
		width = client_rect.right - client_rect.left;
		height = client_rect.bottom - client_rect.top;
		return true;
	}
#else
	(void)hwnd;
#endif
	width = 0;
	height = 0;
	return false;
}

/// <summary>Displays a UTF-8 error message with an optional owner window.</summary>
inline void show_error_dialog(handle hwnd, std::string_view title, std::string_view message)
{
#ifdef _WIN32
	const auto to_wide = [](std::string_view text) -> std::wstring
	{
		if (text.empty() || text.size() > static_cast<std::size_t>((std::numeric_limits<int>::max)()))
		{
			return {};
		}

		const int byte_count = static_cast<int>(text.size());
		const int wide_count = MultiByteToWideChar(CP_UTF8, 0, text.data(), byte_count, nullptr, 0);
		if (wide_count == 0)
		{
			return {};
		}

		std::wstring wide(static_cast<std::size_t>(wide_count), L'\0');
		MultiByteToWideChar(CP_UTF8, 0, text.data(), byte_count, wide.data(), wide_count);
		return wide;
	};

	const std::wstring wide_title = to_wide(title);
	const std::wstring wide_message = to_wide(message);
	MessageBoxW(hwnd, wide_message.c_str(), wide_title.c_str(), MB_ICONEXCLAMATION | MB_OK);
#else
	(void)hwnd;
	std::fwrite(title.data(), 1, title.size(), stderr);
	std::fputs(": ", stderr);
	std::fwrite(message.data(), 1, message.size(), stderr);
	std::fputc('\n', stderr);
#endif
}

} // namespace hb::platform
