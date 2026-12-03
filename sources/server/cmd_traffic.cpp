#include "cmd_traffic.h"

#ifdef DEF_CLAUDE_TESTING
#include "server_console.h"
#include "game.h"
#include "client.h"
#include "asio_socket.h"
#include "entity_stream.h"
#include "notify_sender.h"
#include "string_compat.h"
#include <algorithm>
#include <cstdint>
#include <format>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace hb::server::traffic_command
{

enum class report_state
{
	usage,
	player_not_found,
	no_samples,
	ready
};

struct message_rates
{
	double messages = 0.0;
	double bytes = 0.0;
};

struct traffic_report
{
	report_state state = report_state::usage;
	std::string name;
	int seconds = 0;
	std::vector<std::pair<std::uint32_t, message_rates>> by_message;
	message_rates total;
	double frames_per_second = 0.0;
	double writes_per_second = 0.0;
	double written_bytes_per_second = 0.0;
	double frames_per_write = 0.0;
};

/// <summary>Measures and sorts the outbound traffic of the character named by the first word of args.</summary>
/// <tags>measurement, socket tally, outbound</tags>
/// <remarks>The console passes no requester. In game, a character hidden from the requester is reported as not found.</remarks>
static traffic_report build_traffic_report(const CGame& game, std::string_view args, std::optional<int> requester_h = std::nullopt)
{
	traffic_report report;
	report.name = args.substr(0, args.find_first_of(" \t"));
	if (report.name.empty())
		return report;

	const CClient* requester = requester_h ? game.m_client_list[*requester_h] : nullptr;
	const hb::shared::net::ASIOSocket* socket = nullptr;
	for (int i = 1; i < config::MaxClients; i++)
	{
		const CClient* client = game.m_client_list[i];
		if (client != nullptr && client->m_socket != nullptr && hb_stricmp(client->m_char_name, report.name.c_str()) == 0)
		{
			if (requester == nullptr || !entity_stream::hidden_from(*client, i, *requester, *requester_h))
				socket = client->m_socket.get();
			break;
		}
	}
	if (socket == nullptr)
	{
		report.state = report_state::player_not_found;
		return report;
	}

	const auto window = socket->tally().last_window();
	if (window.seconds <= 0)
	{
		report.state = report_state::no_samples;
		return report;
	}

	const auto& totals = window.totals;
	const double seconds = window.seconds;
	std::vector<std::pair<std::uint32_t, hb::shared::net::traffic_line>> by_bytes(totals.by_msg_id.begin(), totals.by_msg_id.end());
	std::sort(by_bytes.begin(), by_bytes.end(), [](const auto& a, const auto& b) { return a.second.bytes > b.second.bytes; });

	report.state = report_state::ready;
	report.seconds = window.seconds;
	report.by_message.reserve(by_bytes.size());
	hb::shared::net::traffic_line sum;
	for (const auto& [msg_id, line] : by_bytes)
	{
		report.by_message.emplace_back(msg_id, message_rates{line.messages / seconds, line.bytes / seconds});
		sum.messages += line.messages;
		sum.bytes += line.bytes;
	}
	report.total = {sum.messages / seconds, sum.bytes / seconds};
	report.frames_per_second = totals.frames / seconds;
	report.writes_per_second = totals.writes / seconds;
	report.written_bytes_per_second = totals.write_bytes / seconds;
	report.frames_per_write = (totals.writes > 0) ? static_cast<double>(totals.frames) / static_cast<double>(totals.writes) : 0.0;
	return report;
}

/// <summary>Prints a traffic report to the server console.</summary>
static void print_traffic_report(const traffic_report& report)
{
	switch (report.state)
	{
	case report_state::usage:
		hb::console::error("Usage: traffic <charname>");
		return;
	case report_state::player_not_found:
		hb::console::error("Player '{}' not found.", report.name);
		return;
	case report_state::no_samples:
		hb::console::info("traffic {}: no complete second recorded yet.", report.name);
		return;
	case report_state::ready:
		break;
	}

	hb::console::info("traffic {}: per second over the last {} s", report.name, report.seconds);
	hb::console::info("  {:<10} {:>9} {:>10}", "msg_id", "msgs/s", "bytes/s");
	for (const auto& [msg_id, rates] : report.by_message)
	{
		hb::console::info("  0x{:08X} {:>9.2f} {:>10.1f}", msg_id, rates.messages, rates.bytes);
	}
	hb::console::info("  {:<10} {:>9.2f} {:>10.1f}", "total", report.total.messages, report.total.bytes);
	hb::console::info("  frames/s {:.2f}  writes/s {:.2f}  written bytes/s {:.1f}  frames/write {:.2f}",
		report.frames_per_second, report.writes_per_second, report.written_bytes_per_second, report.frames_per_write);
}

/// <summary>Sends the traffic report to a GM as cached notice templates with named values.</summary>
static void send_traffic_report(CGame& game, int client_h, const traffic_report& report)
{
	const std::string_view name = report.name;
	switch (report.state)
	{
	case report_state::usage:
		notify_sender::send_notice(game, client_h, "notice.gm.traffic.usage");
		return;
	case report_state::player_not_found:
		notify_sender::send_notice(game, client_h, "notice.gm.traffic.player_not_found", {{"name", name}});
		return;
	case report_state::no_samples:
		notify_sender::send_notice(game, client_h, "notice.gm.traffic.no_samples", {{"name", name}});
		return;
	case report_state::ready:
		break;
	}

	notify_sender::send_notice(game, client_h, "notice.gm.traffic.summary",
		{{"name", name}, {"seconds", static_cast<std::int64_t>(report.seconds)}});
	notify_sender::send_notice(game, client_h, "notice.gm.traffic.columns");
	for (const auto& [msg_id, rates] : report.by_message)
	{
		const auto id = std::format("0x{:08X}", msg_id);
		const auto messages = std::format("{:>9.2f}", rates.messages);
		const auto bytes = std::format("{:>10.1f}", rates.bytes);
		notify_sender::send_notice(game, client_h, "notice.gm.traffic.message_rate",
			{{"msg_id", std::string_view(id)}, {"messages", std::string_view(messages)}, {"bytes", std::string_view(bytes)}});
	}
	const auto messages = std::format("{:>9.2f}", report.total.messages);
	const auto bytes = std::format("{:>10.1f}", report.total.bytes);
	notify_sender::send_notice(game, client_h, "notice.gm.traffic.total",
		{{"messages", std::string_view(messages)}, {"bytes", std::string_view(bytes)}});
	const auto frames_per_second = std::format("{:.2f}", report.frames_per_second);
	const auto writes_per_second = std::format("{:.2f}", report.writes_per_second);
	const auto written_bytes_per_second = std::format("{:.1f}", report.written_bytes_per_second);
	const auto frames_per_write = std::format("{:.2f}", report.frames_per_write);
	notify_sender::send_notice(game, client_h, "notice.gm.traffic.write_rates",
		{{"frames", std::string_view(frames_per_second)}, {"writes", std::string_view(writes_per_second)},
		 {"bytes", std::string_view(written_bytes_per_second)}, {"frames_per_write", std::string_view(frames_per_write)}});
}

} // namespace hb::server::traffic_command

void CmdTraffic::execute(CGame* game, const char* args)
{
	const auto report = hb::server::traffic_command::build_traffic_report(*game, (args != nullptr) ? args : "");
	hb::server::traffic_command::print_traffic_report(report);
}

bool GameCmdTraffic::execute(CGame* game, int client_h, const char* args)
{
	if (game->m_client_list[client_h] == nullptr)
		return true;

	const auto report = hb::server::traffic_command::build_traffic_report(*game, (args != nullptr) ? args : "", client_h);
	hb::server::traffic_command::send_traffic_report(*game, client_h, report);
	return true;
}
#endif
