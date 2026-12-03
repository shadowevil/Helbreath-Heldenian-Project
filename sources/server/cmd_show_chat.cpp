#include "cmd_show_chat.h"
#include "server_console.h"
#include "db/logistics_log.h"
#include <charconv>
#include <cstring>
#include <optional>
#include <string>
#include <system_error>
#include <vector>

void CmdShowChat::execute(CGame* game, const char* args)
{
	constexpr int default_count = 30;
	constexpr int max_count = 500;
	int count = default_count;
	if (args != nullptr && args[0] != '\0')
	{
		const char* end = args + std::strlen(args);
		while (end > args && (end[-1] == ' ' || end[-1] == '\t'))
		{
			--end;
		}
		const auto [ptr, ec] = std::from_chars(args, end, count);
		if (ec != std::errc{} || ptr != end || count < 1)
		{
			hb::console::error("Usage: showchat [count]");
			return;
		}
		if (count > max_count)
		{
			count = max_count;
		}
	}

	// nullopt: the read failed and was logged
	const std::optional<std::vector<std::string>> lines = hb::server::db::recent_chat_lines(count);
	if (!lines)
	{
		return;
	}
	if (lines->empty())
	{
		hb::console::info("No chat lines in logistics.db.");
		return;
	}
	for (const std::string& line : *lines)
	{
		hb::console::info("{}", line);
	}
}
