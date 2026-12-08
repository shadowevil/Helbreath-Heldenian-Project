#include "bot_admission.h"

#include "game.h"
#include "login_server.h"
#include "concurrent_msg_queue.h"
#include "io_service_pool.h"
#include "net/bot_handshake.h"
#include "refusal_log.h"
#include "log.h"
#include "server_log_channels.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <format>
#include <fstream>
#include <iterator>
#include <memory>
#include <optional>
#include <random>
#include <span>
#include <string>
#include <system_error>
#include <vector>

namespace hb::server::bot_admission
{
	namespace bot = hb::shared::net::bot;
	using secret_key = std::array<std::uint8_t, bot::secret_bytes>;

	/// <summary>The secret's file, relative to the server folder; deploy never touches bots/ (deploy.py PROTECTED_DIRS).</summary>
	const std::filesystem::path secret_file = "bots/bot_secret.key";

	/// <summary>Most handshakes waiting at once; a peer past it is closed.</summary>
	constexpr std::size_t max_pending = 16;

	/// <summary>How long a peer has to send its hello after the accept.</summary>
	constexpr std::chrono::seconds handshake_timeout{5};

	/// <summary>The wire frame's header: key byte, then the uint16 frame size (asio_socket.h encode_frame).</summary>
	constexpr std::size_t frame_header_bytes = 3;

	/// <summary>The only first frame a peer may send: the hello, whole.</summary>
	constexpr std::size_t hello_frame_bytes = frame_header_bytes + sizeof(bot::PacketBotHello);

	/// <summary>One accepted peer between the accept and its hello.</summary>
	struct pending_peer
	{
		asio::ip::tcp::socket socket;
		std::string address;
		std::array<std::uint8_t, bot::challenge_bytes> challenge{};
		std::vector<char> challenge_frame; // what is sent, from sent on
		std::size_t sent = 0;
		std::array<char, hello_frame_bytes> hello_frame{};
		std::size_t received = 0;
		std::uint8_t role = 0; // set once the hello is good
		std::chrono::steady_clock::time_point deadline;
	};

	/// <summary>The open bot port: its listener, the peers it accepted and the secret.</summary>
	struct gate_state
	{
		std::unique_ptr<hb::shared::net::ASIOSocket> listener;
		hb::shared::net::ConcurrentQueue<asio::ip::tcp::socket> accepted; // pushed by the I/O thread
		std::vector<pending_peer> pending;
		secret_key secret{};
		std::uint16_t port = 0;
		std::uint8_t challenge_flags = 0; // bot::challenge_flag bits every challenge carries (HH-0757)
		std::random_device random;
		hb::server::refusal_log_limiter refusal_log;
	};

	/// <summary>Set while the bot port is open.</summary>
	static std::unique_ptr<gate_state> s_gate;

	/// <summary>What one poll did with a waiting peer.</summary>
	enum class step : std::uint8_t
	{
		waiting,
		refused,
		admitted,
	};

	/// <summary>Logs one refusal on the security channel, capped; the reason never holds the secret, the challenge or the MAC.</summary>
	static void log_refusal(gate_state& gate, std::string_view address, std::string_view reason)
	{
		const hb::server::refusal_log_limiter::verdict logged = gate.refusal_log.note(std::chrono::steady_clock::now());
		if (logged.suppressed > 0)
			hb::logger::warn<hb::log_channel::security>("{} further bot handshake refusal(s) not logged", logged.suppressed);
		if (logged.log)
			hb::logger::warn<hb::log_channel::security>("Bot handshake refused from {}: {}", address, reason);
	}

	/// <summary>Closes a socket, ignoring errors: it is being refused.</summary>
	static void close_socket(asio::ip::tcp::socket& socket)
	{
		asio::error_code ignored;
		socket.shutdown(asio::ip::tcp::socket::shutdown_both, ignored);
		socket.close(ignored);
	}

	/// <summary>Parses 64 hex digits, optionally followed by white space; nullopt for anything else.</summary>
	static std::optional<secret_key> parse_secret(std::string_view text)
	{
		const auto nibble = [](char c) -> int
		{
			if (c >= '0' && c <= '9') return c - '0';
			if (c >= 'a' && c <= 'f') return c - 'a' + 10;
			if (c >= 'A' && c <= 'F') return c - 'A' + 10;
			return -1;
		};
		const std::size_t end = text.find_last_not_of(" \t\r\n");
		text = (end == std::string_view::npos) ? std::string_view() : text.substr(0, end + 1);
		if (text.size() != bot::secret_bytes * 2)
			return std::nullopt;
		secret_key key{};
		for (std::size_t i = 0; i < key.size(); ++i)
		{
			const int high = nibble(text[i * 2]);
			const int low = nibble(text[i * 2 + 1]);
			if (high < 0 || low < 0)
				return std::nullopt;
			key[i] = static_cast<std::uint8_t>((high << 4) | low);
		}
		return key;
	}

	/// <summary>The key as 64 lower-case hex digits and a newline.</summary>
	static std::string secret_text(const secret_key& key)
	{
		constexpr std::string_view digits = "0123456789abcdef";
		std::string text;
		text.reserve(key.size() * 2 + 1);
		for (const std::uint8_t byte : key)
		{
			text += digits[byte >> 4];
			text += digits[byte & 0x0F];
		}
		text += '\n';
		return text;
	}

	/// <summary>Whether file modes are POSIX ones the standard library reads and sets; on Windows it maps only the read-only flag (the test is the library's own separator, as server_config.cpp comparable_path).</summary>
	constexpr bool posix_modes = std::filesystem::path::preferred_separator == '/';

	/// <summary>Writes a new secret; false (error filled) on failure.</summary>
	/// <remarks>The file is written inside a fresh staging folder that is made owner-only while still empty, then renamed into place: a path lookup inside the folder needs its search permission, so no other user can open the file at any point, whatever mode it is created with. The file is made owner-only before the rename. On Windows the folder's inherited ACL applies.</remarks>
	static bool write_secret(const secret_key& key, std::string& error)
	{
		namespace fs = std::filesystem;
		std::error_code code;
		std::error_code ignored;
		const fs::path folder = secret_file.parent_path();
		if (!fs::is_directory(folder, code))
		{
			if (!fs::create_directories(folder, code) && code)
			{
				error = "cannot create " + folder.generic_string() + ": " + code.message();
				return false;
			}
			fs::permissions(folder, fs::perms::owner_all, fs::perm_options::replace, ignored);
		}

		const fs::path staging = folder / ".secret_staging";
		fs::remove_all(staging, ignored); // a crashed earlier write's
		if (!fs::create_directory(staging, code))
		{
			error = "cannot create " + staging.generic_string() + (code ? ": " + code.message() : std::string(": it exists"));
			return false;
		}
		fs::permissions(staging, fs::perms::owner_all, fs::perm_options::replace, code);
		if (code && posix_modes)
		{
			error = "cannot make " + staging.generic_string() + " owner-only: " + code.message();
			fs::remove_all(staging, ignored);
			return false;
		}

		const fs::path scratch = staging / secret_file.filename();
		{
			const std::string text = secret_text(key);
			std::ofstream stream(scratch, std::ios::binary | std::ios::trunc);
			stream.write(text.data(), static_cast<std::streamsize>(text.size()));
			stream.close();
			if (!stream)
			{
				error = "cannot write " + scratch.generic_string();
				fs::remove_all(staging, ignored);
				return false;
			}
		}
		fs::permissions(scratch, fs::perms::owner_read | fs::perms::owner_write, fs::perm_options::replace, code);
		if (code && posix_modes)
		{
			error = "cannot make " + scratch.generic_string() + " owner-only: " + code.message();
			fs::remove_all(staging, ignored);
			return false;
		}
		fs::rename(scratch, secret_file, code);
		fs::remove_all(staging, ignored);
		if (code)
		{
			error = "cannot move it to " + secret_file.generic_string() + ": " + code.message();
			return false;
		}
		return true;
	}

	/// <summary>Reads the secret, or writes a new random one when the file is missing; nullopt (logged, nothing about its content) otherwise.</summary>
	/// <remarks>Only a file the file system reports as not found is replaced; any other failure to check or read it keeps the port closed.</remarks>
	static std::optional<secret_key> load_or_create_secret(std::random_device& random)
	{
		namespace fs = std::filesystem;
		std::error_code code;
		const fs::file_status status = fs::status(secret_file, code);
		if (status.type() == fs::file_type::not_found)
		{
			secret_key key{};
			for (std::uint8_t& byte : key)
				byte = static_cast<std::uint8_t>(random());
			std::string error;
			if (!write_secret(key, error))
			{
				hb::logger::error("Bot port: cannot write {}: {}", secret_file.generic_string(), error);
				return std::nullopt;
			}
			hb::logger::log("Bot port: wrote a new secret to {}", secret_file.generic_string());
			return key;
		}
		if (code)
		{
			hb::logger::error("Bot port: cannot check {}: {}", secret_file.generic_string(), code.message());
			return std::nullopt;
		}
		if (status.type() != fs::file_type::regular)
		{
			hb::logger::error("Bot port: {} is not a regular file", secret_file.generic_string());
			return std::nullopt;
		}
		if (posix_modes && (status.permissions() & (fs::perms::group_all | fs::perms::others_all)) != fs::perms::none)
			hb::logger::warn<hb::log_channel::security>("Bot port: {} is readable or writable by others; make it owner-only (chmod 600)",
				secret_file.generic_string());

		std::ifstream stream(secret_file, std::ios::binary);
		if (!stream.is_open())
		{
			hb::logger::error("Bot port: cannot open {} for reading", secret_file.generic_string());
			return std::nullopt;
		}
		std::array<char, 256> buffer{};
		stream.read(buffer.data(), static_cast<std::streamsize>(buffer.size()));
		if (stream.bad())
		{
			hb::logger::error("Bot port: cannot read {}", secret_file.generic_string());
			return std::nullopt;
		}
		const std::optional<secret_key> key = parse_secret(std::string_view(buffer.data(), static_cast<std::size_t>(stream.gcount())));
		if (!key)
			hb::logger::error("Bot port: {} is not {} hex digits; fix or delete it (a new one is then written)",
				secret_file.generic_string(), bot::secret_bytes * 2);
		return key;
	}

	/// <summary>Checks a newly accepted peer is local and sends it a fresh challenge; a refused peer is closed.</summary>
	static void begin_handshake(gate_state& gate, asio::ip::tcp::socket socket)
	{
		asio::error_code code;
		const asio::ip::tcp::endpoint peer = socket.remote_endpoint(code);
		if (code)
		{
			log_refusal(gate, "?", "no peer address");
			close_socket(socket);
			return;
		}
		const std::string address = peer.address().to_string();
		// The listener is bound to 127.0.0.1; this holds even when it is not
		if (!peer.address().is_loopback())
		{
			log_refusal(gate, address, "not a loopback peer");
			close_socket(socket);
			return;
		}
		if (gate.pending.size() >= max_pending)
		{
			log_refusal(gate, address, "too many handshakes waiting");
			close_socket(socket);
			return;
		}

		socket.non_blocking(true, code);
		if (code)
		{
			log_refusal(gate, address, "cannot make the socket non-blocking");
			close_socket(socket);
			return;
		}
		socket.set_option(asio::ip::tcp::no_delay(true), code);

		pending_peer entry{.socket = std::move(socket), .address = address};
		for (std::uint8_t& byte : entry.challenge)
			byte = static_cast<std::uint8_t>(gate.random());
		bot::PacketBotChallenge challenge{};
		challenge.header.msg_id = bot::challenge_msg_id;
		std::copy_n(entry.challenge.begin(), entry.challenge.size(), challenge.challenge);
		challenge.flags = gate.challenge_flags;
		entry.challenge_frame = hb::shared::net::encode_frame(reinterpret_cast<const char*>(&challenge), sizeof(challenge), 0);
		entry.deadline = std::chrono::steady_clock::now() + handshake_timeout;
		gate.pending.push_back(std::move(entry));
	}

	/// <summary>Checks a whole hello frame against the peer's challenge; the refusal reason, empty when it is good.</summary>
	static std::string check_hello(const gate_state& gate, pending_peer& peer)
	{
		char* payload = peer.hello_frame.data() + frame_header_bytes;
		hb::shared::net::decrypt_payload(payload, sizeof(bot::PacketBotHello), peer.hello_frame[0]);
		bot::PacketBotHello hello{};
		std::memcpy(&hello, payload, sizeof(hello));

		// copied out: GCC will not bind a packed member to std::format's reference parameters
		const std::uint32_t msg_id = hello.header.msg_id;
		const std::uint16_t version = hello.bot_protocol_version;
		const std::uint8_t role = hello.role;
		if (msg_id != bot::hello_msg_id)
			return std::format("first message 0x{:X} is not a hello", msg_id);
		if (version != bot::bot_protocol_version)
			return std::format("bot protocol {} differs from ours ({})", version, bot::bot_protocol_version);
		if (!bot::is_role(role))
			return std::format("unknown role {}", role);

		hb::shared::util::sha256_digest mac{};
		std::copy_n(hello.mac, mac.size(), mac.begin());
		if (!hb::shared::util::digests_equal(mac, bot::bot_hello_mac(gate.secret, peer.challenge, role, gate.challenge_flags)))
			return "wrong secret";
		peer.role = role;
		return {};
	}

	/// <summary>Sends what is left of the challenge, then reads what the hello frame still lacks, without blocking.</summary>
	/// <remarks>Reads the 3-byte frame header first and then exactly the rest of the hello, never more, so a request the peer sends right after it stays in the socket for the connection it becomes.</remarks>
	static step advance(gate_state& gate, pending_peer& peer, std::chrono::steady_clock::time_point now)
	{
		const auto refuse = [&](std::string_view reason)
		{
			log_refusal(gate, peer.address, reason);
			close_socket(peer.socket);
			return step::refused;
		};
		if (now >= peer.deadline)
			return refuse("no hello in time");

		asio::error_code code;
		while (peer.sent < peer.challenge_frame.size())
		{
			peer.sent += peer.socket.write_some(asio::buffer(peer.challenge_frame.data() + peer.sent,
				peer.challenge_frame.size() - peer.sent), code);
			if (code == asio::error::would_block)
				return step::waiting;
			if (code)
				return refuse("connection lost before the challenge was sent");
		}

		while (peer.received < hello_frame_bytes)
		{
			const std::size_t wanted = (peer.received < frame_header_bytes) ? frame_header_bytes : hello_frame_bytes;
			peer.received += peer.socket.read_some(asio::buffer(peer.hello_frame.data() + peer.received,
				wanted - peer.received), code);
			if (code == asio::error::would_block)
				return step::waiting;
			if (code)
				return refuse("closed before its hello");
			if (peer.received == frame_header_bytes)
			{
				std::uint16_t frame_size = 0;
				std::memcpy(&frame_size, peer.hello_frame.data() + 1, sizeof(frame_size));
				if (frame_size != hello_frame_bytes)
					return refuse(std::format("first frame is {} bytes, a hello is {}", frame_size, hello_frame_bytes));
			}
		}

		if (const std::string reason = check_hello(gate, peer); !reason.empty())
			return refuse(reason);
		return step::admitted;
	}

	/// <summary>Hands an admitted peer to the login or game accept path of its role, with the bot flag.</summary>
	static void promote(CGame& game, gate_state& gate, pending_peer& peer)
	{
		const bool taken = (peer.role == bot::role::login)
			? hb::server::login::accept_login_from_async(game, std::move(peer.socket), true)
			: hb::server::login::accept_from_async(game, std::move(peer.socket), true);
		if (!taken)
		{
			log_refusal(gate, peer.address, "admitted, but the server took no connection (full or not started)");
			close_socket(peer.socket);
		}
	}

	void start(bool enabled, int port, bool allow_probes)
	{
		if (!enabled)
			return;

		auto gate = std::make_unique<gate_state>();
		gate->challenge_flags = allow_probes ? bot::challenge_flag::allow_probes : 0;
		const std::optional<secret_key> secret = load_or_create_secret(gate->random);
		if (!secret)
		{
			hb::logger::error("Bot port: not opened");
			return;
		}
		gate->secret = *secret;

		gate->listener = std::make_unique<hb::shared::net::ASIOSocket>(G_pIOPool->get_context(), hb::server::config::ServerSocketBlockLimit);
		std::string address(listen_ip);
		if (!gate->listener->listen(address.data(), port))
		{
			hb::logger::error("Bot port: cannot listen on {}:{}; not opened", listen_ip, port);
			return;
		}
		gate_state* const queue_owner = gate.get();
		gate->listener->start_async_accept([queue_owner](asio::ip::tcp::socket peer) {
			queue_owner->accepted.push(std::move(peer));
		});
		gate->port = static_cast<std::uint16_t>(port);
		s_gate = std::move(gate);
		hb::logger::log("Bot port open on {}:{}", listen_ip, port);
		if (allow_probes)
			hb::logger::warn<hb::log_channel::security>("Bot port: bots.allow_probes is on; the bot host's exploit finders may probe this server");
	}

	void poll(CGame& game)
	{
		if (!s_gate)
			return;
		gate_state& gate = *s_gate;

		asio::ip::tcp::socket peer(G_pIOPool->get_context());
		while (gate.accepted.pop(peer))
			begin_handshake(gate, std::move(peer));

		const auto now = std::chrono::steady_clock::now();
		for (auto it = gate.pending.begin(); it != gate.pending.end();)
		{
			const step result = advance(gate, *it, now);
			if (result == step::waiting)
			{
				++it;
				continue;
			}
			if (result == step::admitted)
				promote(game, gate, *it);
			it = gate.pending.erase(it);
		}
	}

	void stop()
	{
		if (!s_gate)
			return;
		s_gate->pending.clear();
		asio::ip::tcp::socket sink(G_pIOPool->get_context());
		while (s_gate->accepted.pop(sink))
			close_socket(sink);
		s_gate.reset();
	}

	std::uint16_t listen_port()
	{
		return s_gate ? s_gate->port : 0;
	}

	bool probes_allowed()
	{
		return s_gate && (s_gate->challenge_flags & bot::challenge_flag::allow_probes) != 0;
	}
}
