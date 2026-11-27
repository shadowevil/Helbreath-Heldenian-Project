#include "cmd_traffic.h"

#ifdef DEF_CLAUDE_TESTING
#include "server_console.h"
#include "game.h"
#include "client.h"
#include "asio_socket.h"
#include "entity_stream.h"
#include "string_compat.h"
#include <algorithm>
#include <cstdint>
#include <format>
#include <utility>

using namespace hb::shared::net;

namespace hb::server
{

traffic_report build_traffic_report(const CGame& game, std::string_view args, std::optional<int> requester_h)
{
	const std::string name(args.substr(0, args.find_first_of(" \t")));
	if (name.empty())
		return {false, {"Usage: traffic <charname>"}};

	const CClient* requester = requester_h ? game.m_client_list[*requester_h] : nullptr;
	const ASIOSocket* socket = nullptr;
	for (int i = 1; i < config::MaxClients; i++)
	{
		const CClient* client = game.m_client_list[i];
		if (client != nullptr && client->m_socket != nullptr && hb_stricmp(client->m_char_name, name.c_str()) == 0)
		{
			if (requester == nullptr || !entity_stream::hidden_from(*client, i, *requester, *requester_h))
				socket = client->m_socket.get();
			break;
		}
	}
	if (socket == nullptr)
		return {false, {std::format("Player '{}' not found.", name)}};

	const traffic_tally::window window = socket->tally().last_window();
	if (window.seconds <= 0)
		return {true, {std::format("traffic {}: no complete second recorded yet.", name)}};

	const traffic_totals& totals = window.totals;
	const double seconds = window.seconds;
	std::vector<std::pair<std::uint32_t, traffic_line>> by_bytes(totals.by_msg_id.begin(), totals.by_msg_id.end());
	std::sort(by_bytes.begin(), by_bytes.end(), [](const auto& a, const auto& b) { return a.second.bytes > b.second.bytes; });

	traffic_report report{true, {}};
	report.lines.push_back(std::format("traffic {}: per second over the last {} s", name, window.seconds));
	report.lines.push_back(std::format("  {:<10} {:>9} {:>10}", "msg_id", "msgs/s", "bytes/s"));
	traffic_line sum;
	for (const auto& [msg_id, line] : by_bytes)
	{
		report.lines.push_back(std::format("  0x{:08X} {:>9.2f} {:>10.1f}", msg_id, line.messages / seconds, line.bytes / seconds));
		sum.messages += line.messages;
		sum.bytes += line.bytes;
	}
	report.lines.push_back(std::format("  {:<10} {:>9.2f} {:>10.1f}", "total", sum.messages / seconds, sum.bytes / seconds));
	const double frames_per_write = (totals.writes > 0) ? static_cast<double>(totals.frames) / static_cast<double>(totals.writes) : 0.0;
	report.lines.push_back(std::format("  frames/s {:.2f}  writes/s {:.2f}  written bytes/s {:.1f}  frames/write {:.2f}",
		totals.frames / seconds, totals.writes / seconds, totals.write_bytes / seconds, frames_per_write));
	return report;
}

} // namespace hb::server

void CmdTraffic::execute(CGame* game, const char* args)
{
	const auto report = hb::server::build_traffic_report(*game, (args != nullptr) ? args : "");
	for (const auto& line : report.lines)
	{
		if (report.ok)
			hb::console::info("{}", line);
		else
			hb::console::error("{}", line);
	}
}

bool GameCmdTraffic::execute(CGame* game, int client_h, const char* args)
{
	if (game->m_client_list[client_h] == nullptr)
		return true;

	const auto report = hb::server::build_traffic_report(*game, (args != nullptr) ? args : "", client_h);
	for (const auto& line : report.lines)
		game->send_notify_msg(0, client_h, Notify::NoticeMsg, 0, 0, 0, line.c_str());
	return true;
}
#endif
