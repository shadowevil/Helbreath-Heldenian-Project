// login_session.h: The client's login session: the pending login request and the login server's replies

#pragma once

#include "game.h"
#include "login_version.h"

#include <cstddef>
#include <cstdint>
#include <vector>

namespace hb::client
{
	/// <summary>Keeps a copy of the request to send once the login link is up.</summary>
	/// <tags>login, network, pending request</tags>
	void set_pending_login_packet_impl(CGame* game, const hb::net::packet_base& pkt, size_t size);

	/// <summary>Queues a request for the login server, sent once the connection is up.</summary>
	/// <tags>login, network, clock skew, build token</tags>
	/// <param name="connect_port">The port the request connects to; 0 means the normal login port.</param>
	/// <remarks>This starts a new request, so it re-arms the one clock-skew retry. A request that carries a build token is remembered so it can be re-signed.</remarks>
	template<typename PacketT>
	void set_pending_login_packet(CGame* game, const PacketT& pkt, int connect_port = 0)
	{
		set_pending_login_packet_impl(game, pkt, sizeof(PacketT));
		game->m_clock_skew_retried = false;
		game->m_login_port = (connect_port != 0) ? connect_port : game->m_log_server_port;
		if constexpr (requires { pkt.build_proof; })
		{
			game->m_login_resign = [pkt](std::vector<char>& out, std::int32_t window_offset)
			{
				PacketT signed_copy = pkt;
				hb::client::fill_login_version(signed_copy, window_offset);
				const char* bytes = reinterpret_cast<const char*>(&signed_copy);
				out.assign(bytes, bytes + sizeof(PacketT));
			};
		}
		else
		{
			game->m_login_resign = nullptr;
		}
	}

	/// <summary>Re-signs the pending login request with the server's clock window and reconnects; returns false when it cannot or already did once.</summary>
	/// <tags>login, clock skew, retry, version, build token</tags>
	/// <returns>False when it cannot or must not retry: no signed request, already retried once, or offset out of bounds.</returns>
	/// <remarks>One retry per request: a second skew reply means the clocks cannot be reconciled. The server closed the login socket after its reply, so the link is opened again, the way the send sites do.</remarks>
	bool retry_login_with_server_window(CGame* game, uint32_t server_window);

	/// <summary>Handles a login-server reply: a clock-skew reply retries the request once, a refused version ends at the version screen, and anything else goes to the active screen.</summary>
	/// <tags>login, clock skew, version mismatch, response</tags>
	/// <remarks>A clock-skew reply means the server's clock window differs from ours: the client takes the offset and retries the same request once. An undersized reply, an out-of-bounds offset or a second skew reply is a version mismatch. A refused version is the same on every path (login, character select, force-login, in-game reconnect), whatever screen or overlay is active, so it is handled here and not per screen. The login socket is closed after each reply.</remarks>
	void log_response_handler(CGame* game, char* packet_data, uint32_t msg_size);

	/// <summary>Handles a message from the login server: the balance, colour palette, attribute type and server config messages are applied here, anything else goes to log_response_handler.</summary>
	/// <tags>login, config, balance, palette, attribute types</tags>
	/// <remarks>The four config messages are sent before the login response and must not close the socket.</remarks>
	void log_recv_msg_handler(CGame* game, char* data, uint32_t msg_size);
}
