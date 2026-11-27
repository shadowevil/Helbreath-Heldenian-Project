#include "cmd_traffic.h"

#ifdef DEF_CLAUDE_TESTING
#include "server_console.h"
#include "game.h"
#include "client.h"
#include "asio_socket.h"
#include "string_compat.h"
#include <algorithm>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

void CmdTraffic::execute(CGame* game, const char* args)
{
	std::string name = (args != nullptr) ? args : "";
	name = name.substr(0, name.find_first_of(" \t"));
	if (name.empty())
	{
		hb::console::error("Usage: traffic <charname>");
		return;
	}

	const hb::shared::net::ASIOSocket* socket = nullptr;
	for (int i = 1; i < hb::server::config::MaxClients; i++)
	{
		const CClient* client = game->m_client_list[i];
		if (client != nullptr && client->m_socket != nullptr && hb_stricmp(client->m_char_name, name.c_str()) == 0)
		{
			socket = client->m_socket.get();
			break;
		}
	}
	if (socket == nullptr)
	{
		hb::console::error("Player '{}' not found.", name);
		return;
	}

	const hb::shared::net::traffic_tally::window window = socket->tally().last_window();
	if (window.seconds <= 0)
	{
		hb::console::info("traffic {}: no complete second recorded yet.", name);
		return;
	}

	const hb::shared::net::traffic_totals& totals = window.totals;
	const double seconds = window.seconds;
	std::vector<std::pair<std::uint32_t, hb::shared::net::traffic_line>> lines(totals.by_msg_id.begin(), totals.by_msg_id.end());
	std::sort(lines.begin(), lines.end(), [](const auto& a, const auto& b) { return a.second.bytes > b.second.bytes; });

	hb::console::info("traffic {}: per second over the last {} s", name, window.seconds);
	hb::console::info("  {:<10} {:>9} {:>10}", "msg_id", "msgs/s", "bytes/s");
	hb::shared::net::traffic_line sum;
	for (const auto& [msg_id, line] : lines)
	{
		hb::console::info("  0x{:08X} {:>9.2f} {:>10.1f}", msg_id, line.messages / seconds, line.bytes / seconds);
		sum.messages += line.messages;
		sum.bytes += line.bytes;
	}
	hb::console::info("  {:<10} {:>9.2f} {:>10.1f}", "total", sum.messages / seconds, sum.bytes / seconds);
	const double frames_per_write = (totals.writes > 0) ? static_cast<double>(totals.frames) / static_cast<double>(totals.writes) : 0.0;
	hb::console::info("  frames/s {:.2f}  writes/s {:.2f}  written bytes/s {:.1f}  frames/write {:.2f}",
		totals.frames / seconds, totals.writes / seconds, totals.write_bytes / seconds, frames_per_write);
}
#endif
