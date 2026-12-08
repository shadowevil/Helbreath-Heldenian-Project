// bot_net.h: the bot host's network thread and its links, modelled on the client's (client/net_link.h, HH-0150).
//
// Threading:
//   - net_service owns an asio::io_context run by one network thread. Sockets, framing, decryption, the bot
//     handshake and every async handler live on that thread only (net_connection, in bot_net.cpp).
//   - Each net_link is the main thread's handle on one connection. open/close/send post work to the network
//     thread; the network thread answers with net_events (connected, packet, closed) on the link's queue, in
//     arrival order. The main thread pops them; bot state never leaves it.
//   - Every open and close bumps the link's generation; pop() drops events of an older generation.
//   - A bot connection runs its handshake before anything else: connected is queued only once the server has
//     admitted it, and sends made before that wait. A failed handshake closes the connection (fail closed).
//   - The packet queue is bounded: when it is full the connection stops reading (TCP backpressure) and resumes
//     once the main thread has drained it; nothing is dropped.

#pragma once

#include "asio_socket.h"
#include "bot_handshake.h"
#include <atomic>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

namespace hb::bot_host
{

/// <summary>Close codes of the bot connection's own, beside the socket::Event ones.</summary>
/// <tags>network, handshake, close code</tags>
namespace close_code
{
	enum : int
	{
		handshake_failed  = -200,
		handshake_timeout = -201,
		connect_failed    = -202,
	};
}

/// <summary>One message or connection change from the network thread, queued for the main thread.</summary>
/// <tags>network, event queue</tags>
struct net_event
{
	enum class kind : std::uint8_t
	{
		packet,
		connected,   // connected and admitted by the handshake
		closed,
	};

	kind type = kind::packet;
	std::uint32_t generation = 0;
	int code = 0;                            // closed: socket::Event or close_code
	int os_error = 0;                        // closed: the OS error value, 0 when there is none
	std::string reason;                      // closed: a handshake failure's reason, empty otherwise
	bool probes_allowed = false;             // connected: the server's challenge allowed exploit probes (HH-0757)
	hb::shared::net::NetworkPacket packet;   // packet: the decrypted payload
};

class net_service;
class net_connection;
struct net_link_queue;

/// <summary>The main thread's handle on one connection; work is posted to the network thread and answered with net_events.</summary>
/// <tags>network, threading, packet queue</tags>
/// <remarks>Must not outlive its net_service.</remarks>
class net_link
{
public:
	net_link(net_service& service, std::uint64_t id);
	~net_link();

	net_link(const net_link&) = delete;
	net_link& operator=(const net_link&) = delete;

	/// <summary>Replaces any current connection with a new one to addr:port that runs the handshake first; a connected event follows once it is admitted.</summary>
	/// <tags>network, connect, handshake</tags>
	void open(const std::string& addr, int port, std::unique_ptr<bot_handshake_client> handshake);

	/// <summary>Drops the connection, if any, after flushing what was already sent (a FIN, not a reset). No event follows.</summary>
	void close();

	bool is_open() const { return m_open; }
	bool is_connected() const { return m_connected; }
	/// <summary>Whether the server admitted this connection with bots.allow_probes on (HH-0757); false once it closes or is replaced.</summary>
	bool probes_allowed() const { return m_connected && m_probes_allowed; }
	std::uint32_t generation() const { return m_generation; }

	/// <summary>Frames, encrypts (key != 0) and queues one message; held until the handshake admits the connection.</summary>
	/// <returns>The payload size, or a socket::Event error. Write errors arrive later as a closed event.</returns>
	int send(const char* data, std::size_t size, char key);

	/// <summary>Takes the next event of the current connection; false when there is none.</summary>
	bool pop(net_event& out);

private:
	friend class net_service;

	void discard_queued();

	net_service& m_service;
	std::uint64_t m_id;
	std::shared_ptr<net_link_queue> m_queue;   // shared with the network thread
	bool m_open = false;
	bool m_connected = false;
	bool m_probes_allowed = false;   // the current connection's, set by its connected event
	std::uint32_t m_generation = 0;
};

/// <summary>Owns the asio io_context and the one network thread every bot connection runs on.</summary>
/// <tags>network, threading</tags>
class net_service
{
public:
	net_service();
	~net_service();

	net_service(const net_service&) = delete;
	net_service& operator=(const net_service&) = delete;

	/// <summary>A new link with no connection yet.</summary>
	std::unique_ptr<net_link> create_link();

	/// <summary>Closes every connection (flushing up to a moment) and joins the network thread. Later link calls do nothing.</summary>
	void shutdown();

	/// <summary>True when the network thread ended on an exception; logs it once.</summary>
	bool network_thread_died();

private:
	friend class net_link;

	void post_open(std::uint64_t id, std::shared_ptr<net_link_queue> queue, std::uint32_t generation, std::string addr, int port,
		std::unique_ptr<bot_handshake_client> handshake);
	void post_close(std::uint64_t id);
	void post_send(std::uint64_t id, std::uint32_t generation, std::vector<char> frame);
	void post_resume(std::shared_ptr<net_connection> connection);

	asio::io_context m_io;
	asio::executor_work_guard<asio::io_context::executor_type> m_work;
	std::unordered_map<std::uint64_t, std::shared_ptr<net_connection>> m_connections;   // network thread only
	std::uint64_t m_next_link_id = 1;   // main thread
	std::thread m_thread;
	std::mutex m_exit_mutex;
	std::condition_variable m_exit_cv;
	bool m_thread_exited = false;   // guarded by m_exit_mutex
	std::string m_thread_failure;   // guarded by m_exit_mutex
	std::atomic<bool> m_thread_died{ false };
	bool m_death_logged = false;    // main thread
	bool m_stopped = false;         // main thread
};

} // namespace hb::bot_host
