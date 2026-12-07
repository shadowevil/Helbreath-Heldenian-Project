// bot_thought_server.h: the thought stream's endpoint (HH-0698): plain HTTP GET on 127.0.0.1 only, on its own thread, answered by
// thought_stream::handle.

#pragma once

#include <filesystem>
#include <memory>
#include <string>
#include <string_view>

namespace hb::bot_host
{

class thought_stream;
class thought_connection;

/// <summary>Writes a save's text to dir/thoughts-YYYYMMDD-HHMMSS.log (UTC; -2, -3 ... when taken) and returns the file's path; empty
/// when it could not be written. The name comes from the clock only, never from a request.</summary>
std::string save_thoughts_file(const std::filesystem::path& dir, std::string_view text);

/// <summary>Whether a request's head may be answered: a browser's request (Origin, Referer or any Sec-Fetch-* header) is refused, and so
/// is a Host other than 127.0.0.1 or localhost (a port allowed), so no web page can read the stream or make it save, DNS rebinding
/// included. A request with no Host (a raw tool) passes. why names the refusal.</summary>
bool thought_request_allowed(std::string_view head, std::string& why);

/// <summary>The endpoint: one thread with its own asio io_context, so a slow poller never holds up a bot's traffic.</summary>
/// <tags>thoughts, endpoint, http, loopback</tags>
/// <remarks>Bound to 127.0.0.1, and a peer that is not loopback is closed unanswered. Bounded: a request of more than 4 KB, one not
/// whole within thoughts.request_timeout_ms, or a connection past thoughts.max_connections is closed; a reply is cut at
/// thoughts.max_reply_kb (thought_stream::query). GET only; one request per connection.</remarks>
class thought_server
{
public:
	thought_server(thought_stream& stream, std::filesystem::path save_dir);
	~thought_server();

	thought_server(const thought_server&) = delete;
	thought_server& operator=(const thought_server&) = delete;

	/// <summary>Binds 127.0.0.1 on the stream's port and starts the thread; false (logged as a warning) when the port cannot be had.</summary>
	bool start();
	/// <summary>Closes the listener and every connection and joins the thread; idempotent.</summary>
	void stop();
	/// <summary>The port it listens on (the system's pick for port 0, as the offline check binds); 0 when not listening.</summary>
	int port() const;

private:
	friend class thought_connection;
	struct impl;
	std::unique_ptr<impl> m_impl;
};

} // namespace hb::bot_host
