// net_link.cpp: the client's network thread and its server links (HH-0150). Design notes: net_link.h.

#include "net_link.h"
#include "agent_journal.h"
#include "common_types.h"
#include "game.h"
#include "game_mode_manager.h"
#include "game_timer.h"
#include "login_session.h"
#include "network_message_manager.h"
#include "window.h"
#include "net_constants.h"
#include "log.h"
#include "spectate_view.h"
#include <atomic>
#include <chrono>
#include <exception>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <optional>
#include <utility>

namespace hb::client
{

namespace sock = hb::shared::net::socket;
using asio::ip::tcp;

constexpr std::size_t max_queued_packets = 2000;      // the reader stops here until the main thread drains
constexpr std::size_t resume_queued_packets = 1000;   // and starts again here
constexpr std::size_t max_queued_writes = 5000;       // frames waiting for the socket; more is QueueFull
constexpr auto connect_retry_delay = std::chrono::milliseconds(50);
constexpr auto close_linger = std::chrono::milliseconds(1000);    // time a closing link gets to flush its sends
constexpr auto shutdown_wait = std::chrono::milliseconds(1500);   // longer than close_linger
constexpr std::size_t frame_header_size = 3;   // [key:1][size:2]
constexpr int max_close_drain_reads = 64;      // unread bytes a close reads off before closing

static int read_error_code(const asio::error_code& ec)
{
	if (ec == asio::error::eof || ec == asio::error::connection_reset || ec == asio::error::connection_aborted)
	{
		return sock::Event::SocketClosed;
	}
	return sock::Event::SocketError;
}

/// <summary>A link's event queue, shared by the main thread (pop) and the network thread (push).</summary>
struct net_link_queue
{
	std::mutex mutex;
	std::deque<net_event> events;
	std::size_t packet_count = 0;              // packets in events; other events are not bounded
	std::shared_ptr<net_connection> paused;    // stopped reading because the queue was full
	std::atomic<uint64_t> last_read{ 0 };      // the reading connection's generation (high half) and GameClock ms (low half); not under the mutex

	void push_event(net_event&& event)
	{
		std::lock_guard lock(mutex);
		events.push_back(std::move(event));
	}

	/// <summary>Queues a packet. Returns false when the queue is now full, so the reader must stop until it is resumed.</summary>
	bool push_packet(net_event&& event, const std::shared_ptr<net_connection>& reader)
	{
		std::lock_guard lock(mutex);
		events.push_back(std::move(event));
		if (++packet_count < max_queued_packets) return true;
		paused = reader;
		return false;
	}
};

/// <summary>One socket and its read/write chain; network thread only. Kept alive by its pending handlers.</summary>
/// <tags>network, threading, tcp backpressure</tags>
class net_connection : public std::enable_shared_from_this<net_connection>
{
public:
	net_connection(asio::io_context& io, std::shared_ptr<net_link_queue> queue, uint32_t generation)
		: m_socket(io)
		, m_timer(io)
		, m_queue(std::move(queue))
		, m_generation(generation)
		, m_body(hb::shared::limits::MsgBufferSize)
	{
	}

	uint32_t generation() const { return m_generation; }

	void start(const std::string& addr, int port)
	{
		asio::error_code ec;
		const auto address = asio::ip::make_address(addr, ec);
		if (ec)
		{
			fail(sock::Event::SocketError, ec);
			return;
		}
		m_endpoint = tcp::endpoint(address, static_cast<unsigned short>(port));
		start_connect();
	}

	void send(std::vector<char> frame)
	{
		if (m_closing) return;
		if (m_writes.size() >= max_queued_writes)
		{
			fail(sock::Event::QueueFull, {});
			return;
		}
		m_writes.push_back(std::move(frame));
		if (m_connected && m_in_flight.empty()) write_next();
	}

	/// <summary>Closes at the main thread's request: flushes the sends already queued (up to close_linger), then closes. No event follows.</summary>
	void close()
	{
		if (m_closing) return;
		m_closing = true;
		m_timer.cancel();
		if (!m_connected || m_in_flight.empty())
		{
			finish_close();
			return;
		}
		m_timer.expires_after(close_linger);
		m_timer.async_wait([self = shared_from_this()](const asio::error_code& ec)
		{
			if (!ec) self->finish_close();
		});
	}

	void resume_read()
	{
		if (m_closing || !m_read_paused) return;
		m_read_paused = false;
		read_header();
	}

private:
	void start_connect()
	{
		asio::error_code ec;
		m_socket.close(ec);
		m_socket.open(tcp::v4(), ec);
		if (ec)
		{
			fail(sock::Event::SocketError, ec);
			return;
		}
		const auto buffer_size = static_cast<int>(hb::shared::limits::MsgBufferSize * 2);
		m_socket.set_option(asio::socket_base::receive_buffer_size(buffer_size), ec);
		m_socket.set_option(asio::socket_base::send_buffer_size(buffer_size), ec);
		m_socket.set_option(tcp::no_delay(true), ec);

		m_socket.async_connect(m_endpoint, [self = shared_from_this()](const asio::error_code& ec)
		{
			self->on_connect(ec);
		});
	}

	void on_connect(const asio::error_code& ec)
	{
		if (m_closing) return;
		if (ec)
		{
			// Retries like the old polling socket did, a little apart so a refused connect does not spin;
			// the Connecting overlay's timeout ends it
			m_timer.expires_after(connect_retry_delay);
			m_timer.async_wait([self = shared_from_this()](const asio::error_code& wait_ec)
			{
				if (!wait_ec && !self->m_closing) self->start_connect();
			});
			return;
		}

		m_connected = true;
		net_event event;
		event.type = net_event::kind::connected;
		event.generation = m_generation;
		m_queue->push_event(std::move(event));

		read_header();
		write_next();   // sends made before the connect completed
	}

	void read_header()
	{
		asio::async_read(m_socket, asio::buffer(m_header),
			[self = shared_from_this()](const asio::error_code& ec, std::size_t)
			{
				self->on_header(ec);
			});
	}

	void on_header(const asio::error_code& ec)
	{
		if (m_closing) return;
		if (ec)
		{
			fail(read_error_code(ec), ec);
			return;
		}

		note_read();
		uint16_t total_size = 0;
		std::memcpy(&total_size, m_header.data() + 1, sizeof(total_size));
		if (total_size < frame_header_size || total_size - frame_header_size > hb::shared::limits::MsgBufferSize)
		{
			fail(sock::Event::MsgSizeTooLarge, {});
			return;
		}
		const std::size_t body_size = total_size - frame_header_size;
		if (body_size == 0)
		{
			read_header();   // an empty message carries nothing to dispatch
			return;
		}

		read_body(body_size, 0);
	}

	/// <summary>Reads the rest of a body in the parts it arrives in, so that a slow message counts as progress while it comes.</summary>
	/// <tags>network, partial read, progress</tags>
	void read_body(std::size_t body_size, std::size_t received)
	{
		m_socket.async_read_some(asio::buffer(m_body.data() + received, body_size - received),
			[self = shared_from_this(), body_size, received](const asio::error_code& ec, std::size_t size)
			{
				self->on_body(ec, body_size, received + size);
			});
	}

	void on_body(const asio::error_code& ec, std::size_t body_size, std::size_t received)
	{
		if (m_closing) return;
		if (ec)
		{
			fail(read_error_code(ec), ec);
			return;
		}

		note_read();
		if (received < body_size)
		{
			read_body(body_size, received);
			return;
		}

		hb::shared::net::decrypt_payload(m_body.data(), body_size, m_header[0]);

		net_event event;
		event.type = net_event::kind::packet;
		event.generation = m_generation;
		event.recv_time_ms = GameClock::get_time_ms();
		event.packet = hb::shared::net::NetworkPacket(m_body.data(), body_size);
		if (m_queue->push_packet(std::move(event), shared_from_this()))
		{
			read_header();
		}
		else
		{
			m_read_paused = true;   // the main thread posts resume_read once it has drained the queue
		}
	}

	/// <summary>Stamps that bytes have just arrived, for the main thread's waits.</summary>
	/// <tags>network, progress, timeout</tags>
	void note_read()
	{
		m_queue->last_read.store((static_cast<uint64_t>(m_generation) << 32) | GameClock::get_time_ms(), std::memory_order_relaxed);
	}

	/// <summary>Writes every queued frame in one gathered write, or finishes the close when nothing is left.</summary>
	void write_next()
	{
		if (m_writes.empty())
		{
			if (m_closing) finish_close();
			return;
		}

		m_in_flight.swap(m_writes);
		m_buffers.clear();
		for (const auto& frame : m_in_flight)
		{
			m_buffers.emplace_back(frame.data(), frame.size());
		}
		asio::async_write(m_socket, m_buffers,
			[self = shared_from_this()](const asio::error_code& ec, std::size_t)
			{
				self->on_write(ec);
			});
	}

	void on_write(const asio::error_code& ec)
	{
		m_in_flight.clear();
		if (m_done) return;
		if (ec)
		{
			if (m_closing)
			{
				finish_close();
			}
			else
			{
				fail(sock::Event::SocketError, ec);
			}
			return;
		}
		write_next();
	}

	/// <summary>Handles an error the main thread did not ask for: queues one closed event, then closes.</summary>
	void fail(int code, const asio::error_code& ec)
	{
		if (m_closing) return;
		m_closing = true;

		net_event event;
		event.type = net_event::kind::closed;
		event.generation = m_generation;
		event.code = code;
		event.os_error = ec.value();
		m_queue->push_event(std::move(event));

		finish_close();
	}

	/// <summary>Closes the socket: sends the FIN after what is already sent and reads off what the peer left, so the close is not a reset.</summary>
	/// <remarks>The old polling socket's close did the same.</remarks>
	void finish_close()
	{
		if (m_done) return;
		m_done = true;
		m_closing = true;
		m_timer.cancel();
		m_writes.clear();

		if (!m_socket.is_open()) return;

		asio::error_code shutdown_ec;
		m_socket.shutdown(tcp::socket::shutdown_send, shutdown_ec);
		asio::error_code read_ec;
		m_socket.non_blocking(true, read_ec);
		std::array<char, 1024> scrap{};
		for (int i = 0; i < max_close_drain_reads && !shutdown_ec && !read_ec; i++)
		{
			m_socket.read_some(asio::buffer(scrap), read_ec);
		}
		asio::error_code close_ec;
		m_socket.close(close_ec);
	}

	tcp::socket m_socket;
	asio::steady_timer m_timer;   // connect retry, then the close linger
	tcp::endpoint m_endpoint;
	std::shared_ptr<net_link_queue> m_queue;
	uint32_t m_generation;

	std::array<char, frame_header_size> m_header{};
	std::vector<char> m_body;
	std::vector<std::vector<char>> m_writes;      // queued, not yet handed to the socket
	std::vector<std::vector<char>> m_in_flight;   // the write in progress
	std::vector<asio::const_buffer> m_buffers;

	bool m_connected = false;
	bool m_read_paused = false;
	bool m_closing = false;   // no more events, reads or new sends
	bool m_done = false;      // the socket is closed
};

net_link::net_link(net_service& service, std::size_t index)
	: m_service(service)
	, m_index(index)
	, m_queue(std::make_shared<net_link_queue>())
{
}

net_link::~net_link() = default;

void net_link::open(const std::string& addr, int port)
{
	if (m_service.m_stopped) return;   // no network thread to connect it
	discard_queued();
	m_open = true;
	m_connected = false;
	++m_generation;
	m_service.post_open(m_index, m_generation, addr, port);
}

void net_link::close()
{
	if (!m_open) return;
	m_open = false;
	m_connected = false;
	++m_generation;
	discard_queued();
	m_service.post_close(m_index);
}

int net_link::send(const char* data, std::size_t size, char key)
{
	if (!m_open) return sock::Event::SocketMismatch;
	if (size > hb::shared::limits::MsgBufferSize) return sock::Event::MsgSizeTooLarge;

	m_service.post_send(m_index, m_generation, hb::shared::net::encode_frame(data, size, key));
	return static_cast<int>(size);
}

bool net_link::pop(net_event& out)
{
	// A dead network thread will never answer, so the link is reported lost
	if (m_open && m_service.network_thread_died())
	{
		out = net_event{};
		out.type = net_event::kind::closed;
		out.generation = m_generation;
		out.code = sock::Event::SocketError;
		m_connected = false;
		return true;
	}

	bool found = false;
	std::shared_ptr<net_connection> resume;
	{
		std::lock_guard lock(m_queue->mutex);
		auto& events = m_queue->events;
		while (!events.empty())
		{
			net_event event = std::move(events.front());
			events.pop_front();
			if (event.type == net_event::kind::packet) --m_queue->packet_count;
			if (event.generation != m_generation) continue;   // from a connection closed or replaced since
			out = std::move(event);
			found = true;
			break;
		}
		if (m_queue->paused && m_queue->packet_count <= resume_queued_packets)
		{
			resume = std::move(m_queue->paused);
		}
	}
	if (resume) m_service.post_resume(std::move(resume));

	if (found && out.type == net_event::kind::connected) m_connected = true;
	return found;
}

bool net_link::has_queued_events() const
{
	std::lock_guard lock(m_queue->mutex);
	return !m_queue->events.empty();
}

std::optional<uint32_t> net_link::last_read_ms() const
{
	const uint64_t stamp = m_queue->last_read.load(std::memory_order_relaxed);
	if (!m_open || static_cast<uint32_t>(stamp >> 32) != m_generation) return std::nullopt;
	return static_cast<uint32_t>(stamp);
}

/// <summary>Frees the old connection's queued events, which will never be dispatched.</summary>
/// <remarks>Its reader, if paused, stays paused until the close posted with this reaches it.</remarks>
void net_link::discard_queued()
{
	std::lock_guard lock(m_queue->mutex);
	m_queue->events.clear();
	m_queue->packet_count = 0;
	m_queue->paused.reset();
}

net_service::net_service()
	: m_work(asio::make_work_guard(m_io))
	, m_links{ net_link{ *this, 0 }, net_link{ *this, 1 } }
{
	GameClock::initialize();   // before the network thread reads it
	m_thread = std::thread([this]()
	{
		std::string failure;
		try
		{
			m_io.run();
		}
		catch (const std::exception& e)
		{
			failure = e.what();
		}
		catch (...)
		{
			failure = "unknown exception";
		}

		std::lock_guard lock(m_exit_mutex);
		if (!failure.empty())
		{
			m_thread_failure = std::move(failure);   // logged by the main thread: the logger's observer is not ours to call
			m_thread_died.store(true, std::memory_order_release);
		}
		m_thread_exited = true;
		m_exit_cv.notify_all();
	});
}

bool net_service::network_thread_died()
{
	if (!m_thread_died.load(std::memory_order_acquire)) return false;
	if (!m_death_logged)
	{
		m_death_logged = true;
		std::lock_guard lock(m_exit_mutex);
		hb::logger::error("Network thread stopped on an exception: {}", m_thread_failure);
	}
	return true;
}

net_service::~net_service()
{
	shutdown();
}

void net_service::shutdown()
{
	if (m_stopped) return;
	for (auto& link : m_links)
	{
		link.close();
	}
	m_stopped = true;

	// Let the closes flush, then stop whatever is left (a peer that never reads)
	m_work.reset();
	{
		std::unique_lock lock(m_exit_mutex);
		m_exit_cv.wait_for(lock, shutdown_wait, [this]() { return m_thread_exited; });
	}
	m_io.stop();
	if (m_thread.joinable()) m_thread.join();

	// The thread is gone: release the connections here, before the io_context they use
	for (auto& connection : m_connections)
	{
		connection.reset();
	}
	for (auto& link : m_links)
	{
		link.discard_queued();
	}
}

void net_service::post_open(std::size_t index, uint32_t generation, std::string addr, int port)
{
	if (m_stopped) return;
	asio::post(m_io, [this, index, generation, addr = std::move(addr), port]()
	{
		auto& slot = m_connections[index];
		if (slot) slot->close();
		slot = std::make_shared<net_connection>(m_io, m_links[index].m_queue, generation);
		slot->start(addr, port);
	});
}

void net_service::post_close(std::size_t index)
{
	if (m_stopped) return;
	asio::post(m_io, [this, index]()
	{
		auto& slot = m_connections[index];
		if (!slot) return;
		slot->close();
		slot.reset();
	});
}

void net_service::post_send(std::size_t index, uint32_t generation, std::vector<char> frame)
{
	if (m_stopped) return;
	asio::post(m_io, [this, index, generation, frame = std::move(frame)]() mutable
	{
		auto& slot = m_connections[index];
		if (slot && slot->generation() == generation) slot->send(std::move(frame));
	});
}

void net_service::post_resume(std::shared_ptr<net_connection> connection)
{
	if (m_stopped) return;
	asio::post(m_io, [connection = std::move(connection)]()
	{
		connection->resume_read();
	});
}

/// <summary>Dispatches what the network thread has read for one link, in arrival order, within a budget per update.</summary>
/// <tags>network, packet, connection, network thread</tags>
/// <remarks>HH-0150. Connected runs connection_establish_handler, a packet its message handler, and closed (an error
/// or the server hanging up) loses the connection. Stops once a handler closes or replaces the link, since the events
/// still queued then belong to no live connection.</remarks>
static void dispatch_link_events(CGame* game, ServerType server)
{
	constexpr int max_packets_per_update = 120;
	constexpr uint32_t max_time_ms = 3;

	const bool is_game = (server == ServerType::Game);
	hb::client::net_link& link = is_game ? game->game_link() : game->login_link();
	const uint32_t generation = link.generation();
	const uint32_t start_time = GameClock::get_time_ms();
	int processed = 0;

	hb::client::net_event event;
	while (link.generation() == generation && processed < max_packets_per_update
		&& GameClock::get_time_ms() - start_time <= max_time_ms && link.pop(event))
	{
		switch (event.type)
		{
		case hb::client::net_event::kind::connected:
			// A new game session starts outside any spectate: its login requests must pass the send gate
			if (is_game) spectate::reset();
			NetworkMessageHandlers::connection_establish_handler(game, static_cast<char>(server));
			break;

		case hb::client::net_event::kind::closed:
			if (event.code == sock::Event::SocketClosed)
			{
				hb::logger::log("{} server closed the connection", is_game ? "Game" : "Login");
			}
			else
			{
				hb::logger::error("{} socket error: event {}, os error {}", is_game ? "Game" : "Login", event.code, event.os_error);
			}
			if (is_game) spectate::reset();
			hb::client::change_game_mode(game, GameMode::ConnectionLost);
			link.close();
			return;

		case hb::client::net_event::kind::packet:
		{
			game->m_last_net_recv_time = event.recv_time_ms;   // when it arrived, not now: ping and time sync read it
			char* data = reinterpret_cast<char*>(event.packet.data.data());
			const auto size = static_cast<uint32_t>(event.packet.size());
			if (is_game)
			{
				game->m_time = GameClock::get_time_ms();
				NetworkMessageHandlers::game_recv_msg_handler(game, size, data);
			}
			else
			{
				hb::client::log_recv_msg_handler(game, data, size);
			}
			processed++;
			break;
		}
		}
	}
}

void on_game_socket_event(CGame* game)
{
	dispatch_link_events(game, ServerType::Game);
}

void on_log_socket_event(CGame* game)
{
	dispatch_link_events(game, ServerType::Log);
}

bool check_send_result(CGame* game, int result)
{
	switch (result) {
	case sock::Event::SocketClosed:
	case sock::Event::SocketError:
	case sock::Event::QueueFull:
		spectate::reset();
		hb::client::change_game_mode(game, GameMode::ConnectionLost);
		game->game_link().close();
		return false;

	case sock::Event::CriticalError:
		spectate::reset();
		game->game_link().close();
		hb::shared::render::Window::close();
		return false;
	}
	return true;
}

bool send_game_packet_impl(CGame* game, const hb::net::packet_base& pkt, size_t size, bool encrypt)
{
	if (!game->game_link().is_open()) return false;
	// A spectating GM sends only the pings and /spectate (the server drops anything else)
	if (!spectate::admits_packet(reinterpret_cast<const char*>(&pkt), size)) return false;
	uint8_t key = encrypt ? (static_cast<uint8_t>(rand() % 255) + 1) : 0;
	int result = game->game_link().send(reinterpret_cast<const char*>(&pkt), size, static_cast<char>(key));
#ifdef DEF_CLAUDE_TESTING
	hb::client::journal_note_packet("packet_out", "game", &pkt, size);
#endif
	return check_send_result(game, result);
}

bool send_game_packet_raw(CGame* game, const char* data, uint32_t size, bool encrypt)
{
	if (!game->game_link().is_open()) return false;
	if (!spectate::admits_packet(data, size)) return false;
	uint8_t key = encrypt ? (static_cast<uint8_t>(rand() % 255) + 1) : 0;
	int result = game->game_link().send(data, size, static_cast<char>(key));
#ifdef DEF_CLAUDE_TESTING
	hb::client::journal_note_packet("packet_out", "game", data, size);
#endif
	return check_send_result(game, result);
}

void connect_to_game_server(CGame* game)
{
	game->game_link().open(game->m_log_server_addr, game->m_game_server_port);
}

} // namespace hb::client
