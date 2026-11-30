#include "login_session.h"
#include "agent_journal.h"
#include "client_log_channels.h"
#include "config_sync.h"
#include "game.h"
#include "game_mode_manager.h"
#include "game_screen.h"
#include "log.h"
#include "net_messages.h"
#include "packet/shared_packets.h"
#include "version.h"

#include <cstddef>
#include <cstdint>

using namespace hb::shared::net;

namespace NetworkMessageHandlers {
	void HandleServerConfigUpdate(CGame* game, char* data, uint32_t msg_size);
}

namespace hb::client
{
	void set_pending_login_packet_impl(CGame* game, const hb::net::packet_base& pkt, size_t size)
	{
		const char* p = reinterpret_cast<const char*>(&pkt);
		game->m_pending_login_packet.assign(p, p + size);
	}

	bool retry_login_with_server_window(CGame* game, uint32_t server_window)
	{
		if (game->m_clock_skew_retried || !game->m_login_resign) return false;
		const auto offset = hb::shared::version::learn_window_offset(server_window);
		if (!offset) return false;

		game->m_clock_skew_retried = true;
		game->m_build_window_offset = *offset;
		game->m_login_resign(game->m_pending_login_packet, game->m_build_window_offset);

		game->login_link().open(game->m_log_server_addr, game->m_login_port);
		game->change_game_mode(GameMode::Connecting);
		return true;
	}

	void log_response_handler(CGame* game, char* packet_data, uint32_t msg_size)
	{
		const auto* header = hb::net::PacketCast<hb::net::PacketHeader>(packet_data, msg_size);
		if (!header) return;
		uint16_t response = header->msg_type;

		if (response == LogResMsg::ClockSkew)
		{
			const auto* skew = hb::net::PacketCast<hb::net::PacketLogClockSkew>(packet_data, msg_size);
			if (skew != nullptr && retry_login_with_server_window(game, skew->server_window))
			{
				return;
			}
			game->login_link().close();
			game->change_game_mode(GameMode::VersionNotMatch);
			return;
		}
		game->m_clock_skew_retried = false;

		if (response == LogResMsg::VersionMismatch)
		{
			game->login_link().close();
			game->change_game_mode(GameMode::VersionNotMatch);
			return;
		}

		IGameScreen* screen = GameModeManager::get_active_screen();
		if (screen && screen->on_net_response(response, packet_data, msg_size)) {
			game->login_link().close();
			return;
		}

		hb::logger::warn("Unhandled log response {} — no active screen claimed it", response);
		game->login_link().close();
	}

	void log_recv_msg_handler(CGame* game, char* data, uint32_t msg_size)
	{
#ifdef DEF_CLAUDE_TESTING
		hb::client::journal_note_packet("packet_in", "login", data, msg_size); // id and size only: login replies carry account data
#endif
		// A message shorter than its header (an empty body included) is ignored (HH-0210).
		const auto* header = hb::net::PacketCast<hb::net::PacketHeader>(data, msg_size);
		if (!header) return;

		if (header->msg_id == MsgId::BalanceConfigContents)
		{
			hb::client::cache_process_balance_config(game, data, msg_size);
			return;
		}

		if (header && header->msg_id == MsgId::ColorPaletteConfigContents)
		{
			hb::client::cache_process_color_palette(game, data, msg_size);
			return;
		}

		if (header && header->msg_id == MsgId::AttributeTypeConfigContents)
		{
			hb::client::cache_process_attribute_types(game, data, msg_size);
			return;
		}

		if (header && header->msg_id == MsgId::ServerConfigUpdate)
		{
			NetworkMessageHandlers::HandleServerConfigUpdate(game, data, msg_size);
			return;
		}

		log_response_handler(game, data, msg_size);
	}
}
