#pragma once

#include "platform_headers.h"

#ifndef _WIN32
	#include <termios.h>
#endif

#include <string>
#include <format>

namespace console_color
{
	constexpr int normal  = 0;
	constexpr int error   = 1; // bright red
	constexpr int warning = 2; // bright yellow
	constexpr int success = 3; // bright green
	constexpr int bright  = 4; // bright white
	constexpr int info    = 5; // bright cyan
	constexpr int muted   = 6; // dim gray
}

class ServerConsole
{
public:
	ServerConsole();
	~ServerConsole();
	bool init();
	void write_line(const char* text, int color = console_color::normal);
	void write_line_raw(std::string_view text);
	bool poll_input(char* out_cmd, int maxLen);
	void redraw_prompt();

private:
	void clear_input_line();
	/// <summary>Redraws the prompt line: a green "> " prompt, the input text in bright white, then the cursor at its column.</summary>
	/// <tags>prompt</tags>
	void draw_input_line();

	char m_input[256];
	int m_input_len;
	int m_cursor_pos;
	bool m_init;

	static constexpr int max_history = 64;
	std::string m_history[max_history];
	int m_history_count = 0;
	int m_history_write = 0;
	int m_history_browse = 0;
	std::string m_saved_input;
	bool m_browsing_history = false;

	void history_push(const char* cmd, int len);
	void history_up();
	void history_down();
	void set_input(const std::string& text);

	/// <summary>Takes the typed line: copies it to out_cmd, files it in the history and clears the input; false (input cleared) when it is empty.</summary>
	/// <tags>input, history</tags>
	bool submit_input(char* out_cmd, int maxLen);
	/// <summary>Backspace: removes the character before the cursor.</summary>
	/// <tags>input</tags>
	void erase_before_cursor();
	/// <summary>Delete: removes the character under the cursor.</summary>
	/// <tags>input</tags>
	void erase_at_cursor();
	/// <summary>Inserts a printable character at the cursor.</summary>
	/// <tags>input</tags>
	void insert_char(char ch);
#ifndef _WIN32
	/// <summary>Reads the rest of an ANSI escape sequence (arrows, home, end, delete) and applies it.</summary>
	/// <tags>input, escape</tags>
	void handle_escape_sequence();
#endif

#ifdef _WIN32
	HANDLE m_out;
	HANDLE m_in;
	DWORD m_orig_mode;
#else
	struct termios m_orig_termios;
#endif
};

ServerConsole& GetServerConsole();

// ============================================================================
// hb::console — Direct console output (bypasses log system, no timestamps).
// Use for command feedback and UI output.
// ============================================================================

namespace hb::console
{

inline void write(const char* text, int color = console_color::normal)
{
	GetServerConsole().write_line(text, color);
}

inline void write(const std::string& text, int color = console_color::normal)
{
	GetServerConsole().write_line(text.c_str(), color);
}

template <typename... Args>
void write(std::format_string<Args...> fmt, Args&&... args)
{
	auto text = std::format(fmt, std::forward<Args>(args)...);
	GetServerConsole().write_line(text.c_str(), console_color::normal);
}

template <typename... Args>
void error(std::format_string<Args...> fmt, Args&&... args)
{
	auto text = std::format(fmt, std::forward<Args>(args)...);
	GetServerConsole().write_line(text.c_str(), console_color::error);
}

template <typename... Args>
void warn(std::format_string<Args...> fmt, Args&&... args)
{
	auto text = std::format(fmt, std::forward<Args>(args)...);
	GetServerConsole().write_line(text.c_str(), console_color::warning);
}

template <typename... Args>
void success(std::format_string<Args...> fmt, Args&&... args)
{
	auto text = std::format(fmt, std::forward<Args>(args)...);
	GetServerConsole().write_line(text.c_str(), console_color::success);
}

template <typename... Args>
void info(std::format_string<Args...> fmt, Args&&... args)
{
	auto text = std::format(fmt, std::forward<Args>(args)...);
	GetServerConsole().write_line(text.c_str(), console_color::info);
}

} // namespace hb::console
