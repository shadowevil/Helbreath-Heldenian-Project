// net_link.cpp: the client's network thread and its server links (HH-0150). Design notes: net_link.h.

#include "net_link.h"
#include "common_types.h"
#include "net_constants.h"
#include "log.h"
#include <chrono>
#include <exception>
#include <cstring>
#include <deque>
#include <utility>

namespace hb::client
{

namespace sock = hb::shared::net::socket;
using asio::ip::tcp;

namespace
{
	constexpr std::size_t max_queued_packets = 2000;      // the reader stops here until the main thread drains
	constexpr std::size_t resume_queued_packets = 1000;   // and starts again here
	constexpr std::size_t max_queued_writes = 5000;       // frames waiting for the socket; more is QueueFull
	constexpr auto connect_retry_delay = std::chrono::milliseconds(50);
	constexpr auto close_linger = std::chrono::milliseconds(1000);    // time a closing link gets to flush its sends
	constexpr auto shutdown_wait = std::chrono::milliseconds(1500);   // longer than close_linger
	constexpr std::size_t frame_header_size = 3;   // [key:1][size:2]
	constexpr int max_close_drain_reads = 64;      // unread bytes a close reads off before closing

	int read_error_code(const asio::error_code& ec)
	{
		if (ec == asio::error::eof || ec == asio::error::connection_reset || ec == asio::error::connection_aborted)
		{
			return sock::Event::SocketClosed;
		}
		return sock::Event::SocketError;
	}
}

// A link's event queue, shared by the main thread (pop) and the network thread (push)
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

	// false when the queue is now full: the reader must stop until it is resumed
	bool push_packet(net_event&& event, const std::shared_ptr<net_connection>& reader)
	{
		std::lock_guard lock(mutex);
		events.push_back(std::move(event));
		if (++packet_count < max_queued_packets) return true;
		paused = reader;
		return false;
	}
};

//////////////////////////////////////////////////////////////////////
// net_connection: one socket, network thread only
//////////////////////////////////////////////////////////////////////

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

	// Asked for by the main thread: flush the sends already queued, then close. No event follows.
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
			// The old polling socket retried a failed connect for as long as the link stayed open; so does
			// this, a little apart so a refused connect does not spin. The Connecting overlay's timeout ends it.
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

	// Writes every queued frame in one gathered write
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

	// An error the main thread did not ask for: report it once, then close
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

	void finish_close()
	{
		if (m_done) return;
		m_done = true;
		m_closing = true;
		m_timer.cancel();
		m_writes.clear();

		if (!m_socket.is_open()) return;

		// Send the FIN after what is already sent, and read off what the peer left so the close is not a reset
		// (the old polling socket's close did the same)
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

//////////////////////////////////////////////////////////////////////
// net_link: main thread
//////////////////////////////////////////////////////////////////////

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
	// A dead network thread will never answer: the link is lost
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

// The old connection's events will never be dispatched; free them now. Its reader, if paused, stays
// paused until the close posted with this reaches it.
void net_link::discard_queued()
{
	std::lock_guard lock(m_queue->mutex);
	m_queue->events.clear();
	m_queue->packet_count = 0;
	m_queue->paused.reset();
}

//////////////////////////////////////////////////////////////////////
// net_service: the network thread
//////////////////////////////////////////////////////////////////////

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

} // namespace hb::client
