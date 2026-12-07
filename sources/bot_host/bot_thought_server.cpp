// bot_thought_server.cpp: the thought stream's loopback HTTP endpoint. Notes: bot_thought_server.h.

#include "bot_thought_server.h"
#include "asio_socket.h"
#include "bot_clock.h"
#include "bot_thoughts.h"
#include "log.h"
#include <algorithm>
#include <array>
#include <atomic>
#include <cctype>
#include <chrono>
#include <exception>
#include <format>
#include <fstream>
#include <system_error>
#include <thread>
#include <utility>

namespace hb::bot_host
{

using asio::ip::tcp;

constexpr std::size_t max_request_bytes = 4096;   // a GET line and its headers; more is refused
constexpr int accept_retry_ms = 200;               // the wait after a failed accept

/// <summary>A status code's reason phrase.</summary>
static std::string_view status_text(int status)
{
	switch (status)
	{
	case 200: return "OK";
	case 400: return "Bad Request";
	case 403: return "Forbidden";
	case 404: return "Not Found";
	case 405: return "Method Not Allowed";
	case 413: return "Request Too Large";
	case 429: return "Too Many Requests";
	case 503: return "Service Unavailable";
	default:  return "Internal Server Error";
	}
}

/// <summary>A whole HTTP/1.1 response that closes the connection.</summary>
static std::string http_response(const thought_reply& reply)
{
	return std::format("HTTP/1.1 {} {}\r\nContent-Type: text/plain; charset=utf-8\r\nContent-Length: {}\r\nCache-Control: no-store\r\n"
		"Connection: close\r\n\r\n{}", reply.status, status_text(reply.status), reply.body.size(), reply.body);
}

/// <summary>text in ASCII lower case.</summary>
static std::string lower_ascii(std::string_view text)
{
	std::string out(text);
	for (char& c : out) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
	return out;
}

/// <summary>Whether a Host value names this machine's loopback: 127.0.0.1 or localhost, with or without a port.</summary>
static bool loopback_host(std::string_view value)
{
	const std::size_t colon = value.find(':');
	const std::string_view port = colon == std::string_view::npos ? std::string_view() : value.substr(colon + 1);
	if (colon != std::string_view::npos && (port.empty() || port.size() > 5
		|| !std::all_of(port.begin(), port.end(), [](char c) { return c >= '0' && c <= '9'; })))
	{
		return false;
	}
	const std::string name = lower_ascii(value.substr(0, colon));
	return name == "127.0.0.1" || name == "localhost";
}

bool thought_request_allowed(std::string_view head, std::string& why)
{
	std::size_t start = head.find("\r\n");
	while (start != std::string_view::npos && start + 2 < head.size())
	{
		start += 2;
		const std::size_t end = head.find("\r\n", start);
		const std::string_view line = head.substr(start, end == std::string_view::npos ? std::string_view::npos : end - start);
		start = end;
		const std::size_t colon = line.find(':');
		if (colon == std::string_view::npos) continue;
		const std::string name = lower_ascii(line.substr(0, colon));
		std::string_view value = line.substr(colon + 1);
		while (!value.empty() && (value.front() == ' ' || value.front() == '\t')) value.remove_prefix(1);
		while (!value.empty() && (value.back() == ' ' || value.back() == '\t')) value.remove_suffix(1);
		if (name == "origin" || name == "referer" || name.starts_with("sec-fetch-"))
		{
			why = std::format("a browser's request ({}) is refused; use .claude/tools/thoughts.py", name);
			return false;
		}
		if (name == "host" && !loopback_host(value))
		{
			why = std::format("Host '{}' is not 127.0.0.1 or localhost", value);
			return false;
		}
	}
	return true;
}

std::string save_thoughts_file(const std::filesystem::path& dir, std::string_view text)
{
	std::error_code ec;
	std::filesystem::create_directories(dir, ec);
	const auto now = std::chrono::system_clock::now();
	const auto day = std::chrono::floor<std::chrono::days>(now);
	const std::chrono::year_month_day date{day};
	const std::chrono::hh_mm_ss time{std::chrono::floor<std::chrono::seconds>(now - day)};
	const std::string stem = std::format("thoughts-{:04}{:02}{:02}-{:02}{:02}{:02}", static_cast<int>(date.year()), static_cast<unsigned>(date.month()),
		static_cast<unsigned>(date.day()), time.hours().count(), time.minutes().count(), time.seconds().count());
	for (int n = 1; n <= 100; ++n)
	{
		const std::filesystem::path file = dir / (n == 1 ? stem + ".log" : std::format("{}-{}.log", stem, n));
		if (std::filesystem::exists(file, ec) || ec) continue;
		std::ofstream out(file, std::ios::binary | std::ios::trunc);
		out << text;
		out.close();
		if (!out) return {};
		const std::filesystem::path absolute = std::filesystem::absolute(file, ec);
		return (ec ? file : absolute).generic_string();
	}
	return {};
}

struct thought_server::impl
{
	impl(thought_stream& stream_in, std::filesystem::path save_dir_in) : stream(stream_in), save_dir(std::move(save_dir_in)) {}

	void accept_next();

	thought_stream& stream;
	std::filesystem::path save_dir;
	std::atomic<int> active{0};   // declared before io: a connection the io_context destroys still counts itself out
	asio::io_context io;
	tcp::acceptor acceptor{io};
	asio::steady_timer retry{io};   // an accept that failed waits accept_retry_ms rather than spin
	std::thread thread;
	bool running = false;
	int bound_port = 0;   // read at start, before the thread runs
};

/// <summary>One connection: reads one request within the deadline, answers it, half-closes and waits for the peer's close (so the
/// TIME_WAIT is the poller's, not the listening port's).</summary>
class thought_connection : public std::enable_shared_from_this<thought_connection>
{
public:
	thought_connection(tcp::socket socket, thought_server::impl& owner)
		: m_socket(std::move(socket))
		, m_owner(owner)
		, m_timer(m_socket.get_executor())
		, m_request(max_request_bytes)
	{
		++m_owner.active;
	}

	~thought_connection() { --m_owner.active; }

	void start()
	{
		m_timer.expires_after(std::chrono::milliseconds(m_owner.stream.settings().request_timeout_ms));
		m_timer.async_wait([self = shared_from_this()](const asio::error_code& ec)
		{
			if (!ec) self->close();
		});
		asio::async_read_until(m_socket, m_request, "\r\n\r\n", [self = shared_from_this()](const asio::error_code& ec, std::size_t)
		{
			self->on_request(ec);
		});
	}

private:
	void on_request(const asio::error_code& ec)
	{
		if (ec)
		{
			if (ec == asio::error::not_found) answer({413, "the request is over 4 KB\n"});
			else close();
			return;
		}
		const std::string head(asio::buffers_begin(m_request.data()), asio::buffers_end(m_request.data()));
		const std::string_view line = std::string_view(head).substr(0, head.find("\r\n"));
		const std::size_t first_space = line.find(' ');
		const std::size_t second_space = first_space == std::string_view::npos ? std::string_view::npos : line.find(' ', first_space + 1);
		if (second_space == std::string_view::npos)
		{
			answer({400, "not an HTTP request line\n"});
			return;
		}
		if (line.substr(0, first_space) != "GET")
		{
			answer({405, "GET only\n"});
			return;
		}
		if (std::string why; !thought_request_allowed(head, why))
		{
			answer({403, why + "\n"});
			return;
		}
		const std::string_view target = line.substr(first_space + 1, second_space - first_space - 1);
		const std::filesystem::path& dir = m_owner.save_dir;
		thought_reply reply;
		try
		{
			reply = m_owner.stream.handle(target, now_ms(), [&dir](std::string_view text) { return save_thoughts_file(dir, text); });
		}
		catch (const std::exception& e)
		{
			reply = {500, std::format("the request failed: {}\n", e.what())};
		}
		answer(reply);
	}

	void answer(const thought_reply& reply)
	{
		m_response = http_response(reply);
		asio::async_write(m_socket, asio::buffer(m_response), [self = shared_from_this()](const asio::error_code& ec, std::size_t)
		{
			if (ec)
			{
				self->close();
				return;
			}
			asio::error_code shutdown_ec;
			self->m_socket.shutdown(tcp::socket::shutdown_send, shutdown_ec);
			self->drain();
		});
	}

	/// <summary>Reads off what the peer still sends until it closes (or the deadline does).</summary>
	void drain()
	{
		m_socket.async_read_some(asio::buffer(m_scrap), [self = shared_from_this()](const asio::error_code& ec, std::size_t)
		{
			if (ec) self->close();
			else self->drain();
		});
	}

	void close()
	{
		asio::error_code ec;
		m_timer.cancel();
		m_socket.close(ec);
	}

	tcp::socket m_socket;
	thought_server::impl& m_owner;
	asio::steady_timer m_timer;
	asio::streambuf m_request;
	std::string m_response;
	std::array<char, 512> m_scrap{};
};

void thought_server::impl::accept_next()
{
	acceptor.async_accept([this](const asio::error_code& ec, tcp::socket socket)
	{
		if (ec == asio::error::operation_aborted || !acceptor.is_open()) return;
		if (ec)
		{
			// Out of descriptors and the like: try again shortly, not at once
			retry.expires_after(std::chrono::milliseconds(accept_retry_ms));
			retry.async_wait([this](const asio::error_code& wait_ec)
			{
				if (!wait_ec) accept_next();
			});
			return;
		}
		asio::error_code peer_ec;
		const tcp::endpoint peer = socket.remote_endpoint(peer_ec);
		if (peer_ec || !peer.address().is_loopback())
		{
			socket.close(peer_ec);   // loopback only, whatever reached the port
		}
		else if (active.load() >= stream.settings().max_connections)
		{
			// Busy: one best-effort line, never a wait
			static constexpr std::string_view busy = "HTTP/1.1 503 Service Unavailable\r\nContent-Length: 5\r\nConnection: close\r\n\r\nbusy\n";
			socket.non_blocking(true, peer_ec);
			socket.write_some(asio::buffer(busy.data(), busy.size()), peer_ec);
			socket.close(peer_ec);
		}
		else
		{
			std::make_shared<thought_connection>(std::move(socket), *this)->start();
		}
		accept_next();
	});
}

thought_server::thought_server(thought_stream& stream, std::filesystem::path save_dir)
	: m_impl(std::make_unique<impl>(stream, std::move(save_dir)))
{
}

thought_server::~thought_server()
{
	stop();
}

bool thought_server::start()
{
	impl& self = *m_impl;
	if (self.running) return true;
	const int port = self.stream.settings().port;
	const tcp::endpoint endpoint(asio::ip::address_v4::loopback(), static_cast<unsigned short>(port));
	asio::error_code ec;
	self.acceptor.open(endpoint.protocol(), ec);
	if (!ec) self.acceptor.bind(endpoint, ec);
	if (!ec) self.acceptor.listen(asio::socket_base::max_listen_connections, ec);
	if (ec)
	{
		asio::error_code close_ec;
		self.acceptor.close(close_ec);
		hb::logger::warn("Thought stream: cannot listen on 127.0.0.1:{} ({}); the bots run on, the thoughts are kept but not served (thoughts.port "
			"in bots.json)", port, ec.message());
		return false;
	}
	self.bound_port = self.acceptor.local_endpoint(ec).port();
	self.accept_next();
	self.running = true;
	self.thread = std::thread([&self]
	{
		// A handler that throws costs its own request only: run again until stop() ends it
		for (;;)
		{
			try
			{
				self.io.run();
				return;
			}
			catch (const std::exception& e)
			{
				hb::logger::error("Thought stream: a request failed on an exception, serving on: {}", e.what());
			}
		}
	});
	hb::logger::log("Thought stream: serving 127.0.0.1:{} (/thoughts, /questions, /bots, /save), {} thoughts kept per bot", self.bound_port,
		self.stream.settings().buffer_size);
	return true;
}

int thought_server::port() const
{
	return m_impl->running ? m_impl->bound_port : 0;
}

void thought_server::stop()
{
	impl& self = *m_impl;
	if (!self.running) return;
	self.running = false;
	self.io.stop();
	if (self.thread.joinable()) self.thread.join();
	asio::error_code ec;
	self.acceptor.close(ec);   // the thread is gone: nothing else touches it
}

} // namespace hb::bot_host
