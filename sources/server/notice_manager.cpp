#include "notice_manager.h"
#include "game.h"
#include "client.h"
#include "notify_sender.h"
#include "log.h"
#include "packet/shared_packets.h"
#include "time_utils.h"
#include <cstddef>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>
#include <string>
#include <string_view>
#include "random_util.h"

using namespace hb::shared::net;
using namespace hb::server::net;
using namespace hb::server::config;
using namespace hb::shared::action;
using namespace hb::shared::direction;
using namespace hb::shared::item;
namespace sock = hb::shared::net::socket;

extern char G_cData50000[50000];

namespace hb::server::notice_manager
{

/// <summary>
/// Loads the rotating notice messages from a text file into m_notice_msg_list.
/// Each "notify_msg" token is followed by one message token; tokens are split on '=', tab, CR, LF and ';'.
/// </summary>
/// <param name="fn">Path of the notice message list file.</param>
/// <returns>False when the file cannot be opened, true otherwise.</returns>
bool read_notify_msg_list_file(CGame& game, const std::string& fn)
{
	game.m_total_notice_msg = 0;

	std::ifstream file(fn, std::ios::binary);
	if (!file)
	{
		hb::logger::warn("Notify message list file not found");
		return false;
	}
	hb::logger::log("Reading notify message list file");

	const std::string content((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
	constexpr std::string_view seps = "=\t\r\n;";

	bool expect_message = false;
	size_t pos = 0;
	while (pos < content.size())
	{
		pos = content.find_first_not_of(seps, pos);
		if (pos == std::string::npos) break;
		size_t end = content.find_first_of(seps, pos);
		if (end == std::string::npos) end = content.size();
		const std::string_view token(content.data() + pos, end - pos);
		pos = end;

		if (expect_message)
		{
			for (auto& notice : game.m_notice_msg_list)
			{
				if (notice.empty())
				{
					notice = token;
					game.m_total_notice_msg++;
					break;
				}
			}
			expect_message = false;
		}
		else if (token.starts_with("notify_msg"))
		{
			expect_message = true;
		}
	}

	return true;
}

/// <summary>
/// Broadcasts a randomly chosen rotating notice message to all clients once the notice interval has elapsed,
/// never repeating the previously sent one.
/// </summary>
void notice_handler(CGame& game)
{
	uint32_t time = GameClock::GetTimeMS();
	int msg_index;

	if (game.m_total_notice_msg <= 1) return;

	const uint32_t notice_interval = static_cast<uint32_t>(game.m_loaded_server_config.values.notices.interval_ms);
	if ((time - game.m_notice_time) > notice_interval) {
		game.m_notice_time += notice_interval;
		if (time - game.m_notice_time > notice_interval) game.m_notice_time = time;
		do {
			msg_index = hb::server::random_util::dice(1, game.m_total_notice_msg) - 1;
		} while (msg_index == game.m_prev_send_notice_msg);

		game.m_prev_send_notice_msg = msg_index;

		// Preserve the old notice's 255-byte limit and its treatment of NUL as end of text.
		constexpr std::size_t max_rotating_notice_bytes = 255;
		std::string_view notice = game.m_notice_msg_list[msg_index];
		notice = notice.substr(0, max_rotating_notice_bytes);
		notice = notice.substr(0, notice.find('\0'));

		for (int client_h = 1; client_h < MaxClients; ++client_h)
		{
			hb::server::notify_sender::send_notice(game, client_h, "notice.server.rotating", { { "text", notice } });
		}
	}
}

void request_noticement_handler(CGame& game, int client_h)
{
	if (game.m_client_list[client_h] == 0) return;

	const std::string& announcement_file = game.m_loaded_server_config.values.notices.login_announcement_file;
	FILE* noti_file = fopen(announcement_file.c_str(), "rb");
	if (!noti_file) return;
	fseek(noti_file, 0, SEEK_END);
	uint32_t file_size = static_cast<uint32_t>(ftell(noti_file));
	fseek(noti_file, 0, SEEK_SET);

	// the text, its header and the 2 trailing bytes must fit the send buffer
	constexpr uint32_t max_announcement = sizeof(G_cData50000) - sizeof(hb::net::PacketHeader) - 2;
	if (file_size > max_announcement)
	{
		// warned once per oversize file size, not at every login
		if (file_size != game.m_oversize_announcement_warned)
		{
			hb::logger::warn("Login announcement '{}' is {} bytes, over the {} allowed; not sent",
				announcement_file, file_size, max_announcement);
			game.m_oversize_announcement_warned = file_size;
		}
		fclose(noti_file);
		return;
	}

	std::memset(G_cData50000, 0, sizeof(G_cData50000));

	if (fread(G_cData50000 + sizeof(hb::net::PacketHeader), 1, file_size, noti_file) != file_size)
		hb::logger::warn("Short read on noticement file");
	fclose(noti_file);

	{
		auto* header = reinterpret_cast<hb::net::PacketResponseNoticementHeader*>(G_cData50000);
		header->header.msg_id = MsgId::ResponseNoticement;
		header->header.msg_type = MsgType::Confirm;
	}

	int ret = game.m_client_list[client_h]->m_socket->send_msg(G_cData50000, file_size + 2 + sizeof(hb::net::PacketHeader));

	switch (ret) {
	case sock::Event::QueueFull:
	case sock::Event::SocketError:
	case sock::Event::CriticalError:
	case sock::Event::SocketClosed:
		return;
	}
}

} // namespace hb::server::notice_manager
