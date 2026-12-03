#include "event_broadcast.h"
#include "game.h"
#include "db/logistics_log.h"
#include "notify_sender.h"
#include <cstddef>
#include <string_view>

namespace hb::server::event_broadcast
{

/// <summary>Sends operator text through the cached broadcast template and records the original text.</summary>
void broadcast_server_message(CGame& game, const char* message)
{
	if (message == nullptr || message[0] == '\0')
		return;

	// The former 256-byte chat packet reserved 18 bytes for the header and one for the terminator.
	constexpr std::size_t max_broadcast_bytes = 237;
	const std::string_view text(message);
	const std::string_view body = text.substr(0, max_broadcast_bytes);

	for (int client_h = 1; client_h < hb::server::config::MaxClients; ++client_h)
		notify_sender::send_server_broadcast(game, client_h, body);

	hb::server::db::record_chat(hb::server::db::chat_kind::server_broadcast, "Server", {}, {}, text);
}

} // namespace hb::server::event_broadcast
