// bot_net.cpp: the bot host's network thread and links. Design notes: bot_net.h.

#include "bot_net.h"
#include "bot_log_channels.h"
#include "log.h"
#include "net_constants.h"
#include <array>
#include <chrono>
#include <cstring>
#include <deque>
#include <exception>
#include <random>
#include <span>
#include <utility>

namespace hb::bot_host
{

namespace sock = hb::shared::net::socket;
using asio::ip::tcp;

constexpr std::size_t max_queued_packets = 2000;      // the reader stops here until the main thread drains
constexpr std::size_t resume_queued_packets = 1000;   // and starts again here
constexpr std::size_t max_queued_writes = 5000;       // frames waiting for the socket; more is QueueFull
constexpr auto connect_give_up = std::chrono::seconds(5);   // a refused connect is retried until this long after the first try
constexpr auto connect_retry_delay = std::chrono::milliseconds(50);
constexpr auto handshake_timeout = std::chrono::seconds(10);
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

/// <summary>One socket, its handshake and its read/write chain; network thread only. Kept alive by its pending handlers.</summary>
/// <tags>network, threading, handshake, tcp backpressure</tags>
class net_connection : public std::enable_shared_from_this<net_connection>
{
public:
	net_connection(asio::io_context& io, std::shared_ptr<net_link_queue> queue, std::uint32_t generation,
		std::shared_ptr<bot_handshake_client> handshake)
		: m_socket(io)
		, m_timer(io)
		, m_queue(std::move(queue))
		, m_generation(generation)
		, m_handshake(std::move(handshake))
		, m_body(hb::shared::limits::MsgBufferSize)
		, m_random(std::random_device{}())
	{
	}

	std::uint32_t generation() const { return m_generation; }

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
		m_connect_deadline = std::chrono::steady_clock::now() + connect_give_up;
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
		if (m_admitted && m_in_flight.empty()) write_next();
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
		m_socket.open(m_endpoint.protocol(), ec);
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
			if (std::chrono::steady_clock::now() >= m_connect_deadline)
			{
				fail(close_code::connect_failed, ec);
				return;
			}
			m_timer.expires_after(connect_retry_delay);
			m_timer.async_wait([self = shared_from_this()](const asio::error_code& wait_ec)
			{
				if (!wait_ec && !self->m_closing) self->start_connect();
			});
			return;
		}

		m_connected = true;
		if (m_handshake)
		{
			// The server speaks first; nothing of ours goes out until it has admitted us
			m_timer.expires_after(handshake_timeout);
			m_timer.async_wait([self = shared_from_this()](const asio::error_code& wait_ec)
			{
				if (!wait_ec && !self->m_admitted) self->fail(close_code::handshake_timeout, {});
			});
		}
		else
		{
			admit();
		}
		read_header();
	}

	/// <summary>The connection may carry normal traffic: queues connected (with the server's probe flag) and sends what waited.</summary>
	void admit(bool probes_allowed = false)
	{
		m_admitted = true;
		m_timer.cancel();
		net_event event;
		event.type = net_event::kind::connected;
		event.generation = m_generation;
		event.probes_allowed = probes_allowed;
		m_queue->push_event(std::move(event));
		if (m_in_flight.empty()) write_next();
	}

	/// <summary>Hands one handshake frame to the handshake and acts on its answer.</summary>
	void on_handshake_frame(std::span<const char> payload)
	{
		const handshake_step step = m_handshake->on_server_frame(payload);
		if (step.result == handshake_step::outcome::failed)
		{
			fail(close_code::handshake_failed, {}, step.error);
			return;
		}
		if (!step.reply.empty())
		{
			const char key = static_cast<char>(std::uniform_int_distribution<int>(1, 255)(m_random));
			m_handshake_writes.push_back(hb::shared::net::encode_frame(step.reply.data(), step.reply.size(), key));
			if (m_in_flight.empty()) write_next();
		}
		if (step.result == handshake_step::outcome::done) admit(step.probes_allowed);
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

		std::uint16_t total_size = 0;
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

		asio::async_read(m_socket, asio::buffer(m_body.data(), body_size),
			[self = shared_from_this(), body_size](const asio::error_code& body_ec, std::size_t)
			{
				self->on_body(body_ec, body_size);
			});
	}

	void on_body(const asio::error_code& ec, std::size_t body_size)
	{
		if (m_closing) return;
		if (ec)
		{
			fail(read_error_code(ec), ec);
			return;
		}

		hb::shared::net::decrypt_payload(m_body.data(), body_size, m_header[0]);

		if (!m_admitted)
		{
			on_handshake_frame(std::span<const char>(m_body.data(), body_size));
			if (!m_closing) read_header();
			return;
		}

		net_event event;
		event.type = net_event::kind::packet;
		event.generation = m_generation;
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

	/// <summary>Writes every queued frame in one gathered write (handshake frames first, normal ones only once admitted), or finishes a close when nothing is left.</summary>
	void write_next()
	{
		if (!m_connected) return;
		auto& source = !m_handshake_writes.empty() ? m_handshake_writes : m_writes;
		if (source.empty() || (&source == &m_writes && !m_admitted))
		{
			if (m_closing) finish_close();
			return;
		}

		m_in_flight.swap(source);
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

	/// <summary>Handles an end the main thread did not ask for: queues one closed event, then closes.</summary>
	void fail(int code, const asio::error_code& ec, std::string reason = {})
	{
		if (m_closing) return;
		m_closing = true;

		net_event event;
		event.type = net_event::kind::closed;
		event.generation = m_generation;
		event.code = code;
		event.os_error = ec.value();
		event.reason = std::move(reason);
		m_queue->push_event(std::move(event));

		finish_close();
	}

	/// <summary>Closes the socket: sends the FIN after what is already sent and reads off what the peer left, so the close is not a reset.</summary>
	void finish_close()
	{
		if (m_done) return;
		m_done = true;
		m_closing = true;
		m_timer.cancel();
		m_writes.clear();
		m_handshake_writes.clear();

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
	asio::steady_timer m_timer;   // connect retry, the handshake timeout, then the close linger
	tcp::endpoint m_endpoint;
	std::shared_ptr<net_link_queue> m_queue;
	std::uint32_t m_generation;
	std::shared_ptr<bot_handshake_client> m_handshake;   // null: admitted on connect

	std::array<char, frame_header_size> m_header{};
	std::vector<char> m_body;
	std::vector<std::vector<char>> m_handshake_writes;   // handshake replies; go out before anything else
	std::vector<std::vector<char>> m_writes;             // queued, held until admitted
	std::vector<std::vector<char>> m_in_flight;          // the write in progress
	std::vector<asio::const_buffer> m_buffers;
	std::minstd_rand m_random;

	std::chrono::steady_clock::time_point m_connect_deadline;
	bool m_connected = false;
	bool m_admitted = false;
	bool m_read_paused = false;
	bool m_closing = false;   // no more events, reads or new sends
	bool m_done = false;      // the socket is closed
};

net_link::net_link(net_service& service, std::uint64_t id)
	: m_service(service)
	, m_id(id)
	, m_queue(std::make_shared<net_link_queue>())
{
}

net_link::~net_link()
{
	close();
}

void net_link::open(const std::string& addr, int port, std::unique_ptr<bot_handshake_client> handshake)
{
	if (m_service.m_stopped) return;
	discard_queued();
	m_open = true;
	m_connected = false;
	m_probes_allowed = false;
	++m_generation;
	m_service.post_open(m_id, m_queue, m_generation, addr, port, std::move(handshake));
}

void net_link::close()
{
	if (!m_open) return;
	m_open = false;
	m_connected = false;
	++m_generation;
	discard_queued();
	m_service.post_close(m_id);
}

int net_link::send(const char* data, std::size_t size, char key)
{
	if (!m_open) return sock::Event::SocketMismatch;
	if (size > hb::shared::limits::MsgBufferSize) return sock::Event::MsgSizeTooLarge;

	m_service.post_send(m_id, m_generation, hb::shared::net::encode_frame(data, size, key));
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
		m_open = false;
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

	if (found && out.type == net_event::kind::connected)
	{
		m_connected = true;
		m_probes_allowed = out.probes_allowed;
	}
	if (found && out.type == net_event::kind::closed)
	{
		// The network thread has closed the socket already; this only frees its slot
		m_open = false;
		m_connected = false;
		m_service.post_close(m_id);
	}
	return found;
}

void net_link::discard_queued()
{
	std::lock_guard lock(m_queue->mutex);
	m_queue->events.clear();
	m_queue->packet_count = 0;
	m_queue->paused.reset();
}

net_service::net_service()
	: m_work(asio::make_work_guard(m_io))
{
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
			m_thread_failure = std::move(failure);   // logged by the main thread
			m_thread_died.store(true, std::memory_order_release);
		}
		m_thread_exited = true;
		m_exit_cv.notify_all();
	});
}

net_service::~net_service()
{
	shutdown();
}

std::unique_ptr<net_link> net_service::create_link()
{
	return std::make_unique<net_link>(*this, m_next_link_id++);
}

bool net_service::network_thread_died()
{
	if (!m_thread_died.load(std::memory_order_acquire)) return false;
	if (!m_death_logged)
	{
		m_death_logged = true;
		std::lock_guard lock(m_exit_mutex);
		hb::logger::error<hb::log_channel::network>("Network thread stopped on an exception: {}", m_thread_failure);
	}
	return true;
}

void net_service::shutdown()
{
	if (m_stopped) return;
	m_stopped = true;
	asio::post(m_io, [this]()
	{
		for (auto& [id, connection] : m_connections)
		{
			connection->close();
		}
		m_connections.clear();
	});

	// Let the closes flush, then stop whatever is left (a peer that never reads)
	m_work.reset();
	{
		std::unique_lock lock(m_exit_mutex);
		m_exit_cv.wait_for(lock, shutdown_wait, [this]() { return m_thread_exited; });
	}
	m_io.stop();
	if (m_thread.joinable()) m_thread.join();
	m_connections.clear();   // the thread is gone: release them here, before the io_context they use
}

void net_service::post_open(std::uint64_t id, std::shared_ptr<net_link_queue> queue, std::uint32_t generation,
	std::string addr, int port, std::unique_ptr<bot_handshake_client> handshake)
{
	if (m_stopped) return;
	std::shared_ptr<bot_handshake_client> shared_handshake(std::move(handshake));
	asio::post(m_io, [this, id, queue = std::move(queue), generation, addr = std::move(addr), port,
		shared_handshake = std::move(shared_handshake)]() mutable
	{
		auto& slot = m_connections[id];
		if (slot) slot->close();
		slot = std::make_shared<net_connection>(m_io, std::move(queue), generation, std::move(shared_handshake));
		slot->start(addr, port);
	});
}

void net_service::post_close(std::uint64_t id)
{
	if (m_stopped) return;
	asio::post(m_io, [this, id]()
	{
		const auto found = m_connections.find(id);
		if (found == m_connections.end()) return;
		found->second->close();
		m_connections.erase(found);
	});
}

void net_service::post_send(std::uint64_t id, std::uint32_t generation, std::vector<char> frame)
{
	if (m_stopped) return;
	asio::post(m_io, [this, id, generation, frame = std::move(frame)]() mutable
	{
		const auto found = m_connections.find(id);
		if (found != m_connections.end() && found->second->generation() == generation) found->second->send(std::move(frame));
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

} // namespace hb::bot_host
