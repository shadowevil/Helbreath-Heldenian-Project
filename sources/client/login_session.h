// login_session.h: The client's login session: the pending login request and the login server's replies

#pragma once

#include <cstddef>
#include <cstdint>

class CGame;

namespace hb::net { struct packet_base; }

namespace hb::client
{
	/// <summary>Keeps a copy of the request to send once the login link is up.</summary>
	/// <tags>login, network, pending request</tags>
	void set_pending_login_packet_impl(CGame* game, const hb::net::packet_base& pkt, size_t size);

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
