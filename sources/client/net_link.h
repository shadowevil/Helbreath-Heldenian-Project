// net_link.h: the client's network thread and its two server links (game, login) (HH-0150).
//
// Threading:
//   - net_service owns an asio::io_context run by one network thread. Sockets, framing, decryption and
//     every async handler live on that thread only (net_connection, in net_link.cpp).
//   - Each net_link is the main thread's handle on one link. open/close/send post work to the network
//     thread; the network thread answers with net_events (connected, packet, closed) on the link's
//     queue, in arrival order. The main thread pops and dispatches them; game state never leaves it.
//   - Every open and close bumps the link's generation. Events carry the generation of the connection
//     that made them, and pop() drops any that no longer match, so a closed or replaced connection's
//     late packets and errors are never dispatched.
//   - A connection is owned by the network thread and kept alive by its own pending handlers
//     (shared_ptr), so closing or replacing a link never frees a socket an operation still uses.
//   - The packet queue is bounded: when it is full the connection stops reading (TCP backpressure)
//     and resumes once the main thread has drained it; nothing is dropped.
//
//////////////////////////////////////////////////////////////////////

#pragma once

#include "asio_socket.h"
#include <array>
#include <atomic>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace hb::client
{

// One message or connection change from the network thread
struct net_event
{
	enum class kind : uint8_t
	{
		packet,
		connected,
		closed,
	};

	kind type = kind::packet;
	uint32_t generation = 0;
	uint32_t recv_time_ms = 0;               // packet: GameClock ms when its last byte was read
	int code = 0;                            // closed: socket::Event (SocketClosed, SocketError, MsgSizeTooLarge, QueueFull)
	int os_error = 0;                        // closed: the OS error value, 0 when there is none
	hb::shared::net::NetworkPacket packet;   // packet: the decrypted payload
};

class net_service;
class net_connection;
struct net_link_queue;

class net_link
{
public:
	net_link(net_service& service, std::size_t index);
	~net_link();

	net_link(const net_link&) = delete;
	net_link& operator=(const net_link&) = delete;

	// Replaces any current connection with a new one to addr:port; a connected event follows.
	// Does nothing once the service is shut down.
	void open(const std::string& addr, int port);

	// Drops the connection, if any, after flushing what was already sent; no event follows
	void close();

	// A connection exists (connecting or connected)
	bool is_open() const { return m_open; }

	// The connected event has been popped
	bool is_connected() const { return m_connected; }

	// Changes on every open and close
	uint32_t generation() const { return m_generation; }

	// Frames, encrypts (key != 0) and queues one message; returns the payload size or a socket::Event error.
	// Write errors arrive later as a closed event.
	int send(const char* data, std::size_t size, char key = 0);

	// Takes the next event of the current connection; false when there is none
	bool pop(net_event& out);

private:
	friend class net_service;

	void discard_queued();

	net_service& m_service;
	std::size_t m_index;
	std::shared_ptr<net_link_queue> m_queue;   // shared with the network thread
	bool m_open = false;
	bool m_connected = false;
	uint32_t m_generation = 0;
};

class net_service
{
public:
	net_service();
	~net_service();

	net_service(const net_service&) = delete;
	net_service& operator=(const net_service&) = delete;

	net_link& game() { return m_links[0]; }
	net_link& login() { return m_links[1]; }

	// Closes both links and joins the network thread; later link calls are safe and do nothing on the wire
	void shutdown();

private:
	friend class net_link;

	static constexpr std::size_t link_count = 2;

	void post_open(std::size_t index, uint32_t generation, std::string addr, int port);
	void post_close(std::size_t index);
	void post_send(std::size_t index, uint32_t generation, std::vector<char> frame);
	void post_resume(std::shared_ptr<net_connection> connection);

	// Main thread: the network thread ended on an exception (logged once, here)
	bool network_thread_died();

	asio::io_context m_io;
	asio::executor_work_guard<asio::io_context::executor_type> m_work;
	std::array<std::shared_ptr<net_connection>, link_count> m_connections;   // network thread only
	std::array<net_link, link_count> m_links;
	std::thread m_thread;
	std::mutex m_exit_mutex;
	std::condition_variable m_exit_cv;
	bool m_thread_exited = false;   // guarded by m_exit_mutex
	std::string m_thread_failure;   // guarded by m_exit_mutex
	std::atomic<bool> m_thread_died{ false };
	bool m_death_logged = false;    // main thread
	bool m_stopped = false;         // main thread
};

} // namespace hb::client
