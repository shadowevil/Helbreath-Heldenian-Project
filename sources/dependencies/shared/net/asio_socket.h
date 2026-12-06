// The server's socket class on standalone ASIO: polling mode (login sockets) and async mode (game sockets), where a
// shared io_context with background threads drives async_read/async_write with per-socket strands. The client does
// not use it: its sockets live on its own network thread (client/net_link.h).

#pragma once

// ASIO standalone configuration (must be before asio.hpp)
#define ASIO_STANDALONE
#define ASIO_NO_DEPRECATED
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0601  // Windows 7+
#endif

#include "ASIO/asio.hpp"

#include "net_constants.h"
// Included here, not in the .cpp: the Debug-only tally member changes the class layout, so every TU must agree
#include "claude_testing.h"
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <deque>
#include <span>
#include <vector>
#include <string>
#include <optional>
#include <memory>
#include <functional>
#include <mutex>
#include <atomic>
#ifdef DEF_CLAUDE_TESTING
#include <array>
#include <map>
#endif

namespace hb::shared::net {

#ifdef DEF_CLAUDE_TESTING
/// <summary>One message id's line of a game socket's outbound traffic tally.</summary>
/// <tags>traffic, measurement, debug</tags>
/// <remarks>HH-0207 measurement (Debug only, d-027), modelled on Helbreath-SDL's traffic_tally.</remarks>
struct traffic_line
{
	std::uint64_t messages = 0;
	std::uint64_t bytes = 0; // framed: the payload plus the 3-byte frame header
};

struct traffic_totals
{
	std::map<std::uint32_t, traffic_line> by_msg_id; // the payload's leading uint32; a payload under 4 bytes is 0
	std::uint64_t frames = 0;      // frames the completed writes carried
	std::uint64_t writes = 0;      // completed async_write calls
	std::uint64_t write_bytes = 0; // bytes the completed writes carried
};

/// <summary>A game socket's outbound traffic, kept per whole second in a ring.</summary>
/// <tags>traffic, measurement, debug</tags>
/// <remarks>The ring lets the server's traffic command read the last window_seconds at once without sampling from the main loop.</remarks>
class traffic_tally
{
public:
	static constexpr int window_seconds = 10;

	struct window
	{
		traffic_totals totals;
		int seconds = 0; // complete seconds summed: window_seconds, or fewer on a socket younger than that
	};

	/// <summary>Counts one message; thread-safe, called by the sender's thread in send_msg_async.</summary>
	/// <tags>traffic, measurement</tags>
	void count_message(std::uint32_t msg_id, std::size_t framed_bytes);
	/// <summary>Counts one completed write; thread-safe, called by the write handler.</summary>
	/// <tags>traffic, measurement</tags>
	void count_write(std::size_t frames, std::size_t bytes);
	/// <summary>The last window_seconds complete seconds; the current second is still filling and is left out.</summary>
	/// <tags>traffic, measurement</tags>
	window last_window() const;

private:
	struct bucket
	{
		std::int64_t second = -1;
		traffic_totals totals;
	};

	/// <summary>The bucket of the current second, emptied first when it last held an older second. The caller holds m_mutex.</summary>
	traffic_totals& current_totals();

	mutable std::mutex m_mutex;
	std::array<bucket, window_seconds + 1> m_buckets{};
	std::int64_t m_first_second = -1;
};
#endif

namespace socket
{

namespace Type
{
	enum : int
	{
		Listen   = 1,
		Normal   = 2,
		shutdown = 3,
	};
}

namespace Status
{
	enum : char
	{
		ReadingHeader = 11,
		ReadingBody   = 12,
	};
}

namespace Event
{
	enum : int
	{
		SocketMismatch         = -121,
		ConnectionEstablish    = -122,
		RetryingConnection     = -123,
		OnRead                 = -124,
		ReadComplete           = -125,
		Unknown                = -126,
		SocketClosed           = -127,
		Block                  = -128,
		SocketError            = -129,
		CriticalError          = -130,
		NotInitialized         = -131,
		MsgSizeTooLarge        = -132,
		ConfirmCodeNotMatch    = -133,
		QueueFull              = -134,
		UnsentDataSendBlock    = -135,
		UnsentDataSendComplete = -136,
	};
}

} // namespace socket

using NativeSocketHandle = asio::ip::tcp::socket::native_handle_type;

struct NetworkPacket {
	std::vector<uint8_t> data;
	size_t reportedSize;

	NetworkPacket() : reportedSize(0) {}
	NetworkPacket(const char* src, size_t size)
		: reportedSize(size)
	{
		data.reserve(size + 1024);
		data.assign(reinterpret_cast<const uint8_t*>(src),
			reinterpret_cast<const uint8_t*>(src) + size);
		data.insert(data.end(), 1024, 0);
	}

	size_t size() const { return reportedSize; }
	bool empty() const { return reportedSize == 0; }
	const char* ptr() const { return reinterpret_cast<const char*>(data.data()); }
};

/// <summary>The payload cipher of the wire frame [key:1][size:2][payload:N]; a key of 0 sends the payload plain.</summary>
/// <tags>network, frame, cipher</tags>
/// <remarks>Shared by every socket path so the client network thread and ASIOSocket frame identically.</remarks>
inline void encrypt_payload(char* payload, size_t size, char key)
{
	if (key == 0) return;
	for (size_t i = 0; i < size; i++)
	{
		payload[i] += static_cast<char>(i ^ key);
		payload[i] = static_cast<char>(payload[i] ^ (key ^ static_cast<char>(size - i)));
	}
}

inline void decrypt_payload(char* payload, size_t size, char key)
{
	if (key == 0) return;
	for (size_t i = 0; i < size; i++)
	{
		payload[i] = static_cast<char>(payload[i] ^ (key ^ static_cast<char>(size - i)));
		payload[i] -= static_cast<char>(i ^ key);
	}
}

/// <summary>One whole wire frame for a payload: the header, then the payload encrypted with key.</summary>
/// <tags>network, frame, cipher</tags>
inline std::vector<char> encode_frame(const char* payload, size_t size, char key)
{
	std::vector<char> frame(size + 3);
	frame[0] = key;
	const auto total_size = static_cast<uint16_t>(size + 3);
	std::memcpy(frame.data() + 1, &total_size, sizeof(total_size));
	std::memcpy(frame.data() + 3, payload, size);
	encrypt_payload(frame.data() + 3, size, key);
	return frame;
}

/// <summary>A block of data the polling path could not send yet.</summary>
/// <tags>network, unsent data, polling</tags>
struct UnsentBlock {
	std::vector<char> data;
	size_t offset = 0;  // bytes already sent from this block

	UnsentBlock() = default;
	UnsentBlock(const char* data, size_t size)
		: data(data, data + size), offset(0) {}

	const char* remaining() const { return data.data() + offset; }
	size_t remainingSize() const { return data.size() - offset; }
};

using MessageCallback = std::function<void(int socketIndex, const char* data, size_t size, char key)>;
using ErrorCallback = std::function<void(int socketIndex, int errorCode)>;
using AcceptCallback = std::function<void(asio::ip::tcp::socket peer)>;
/// <summary>Takes one plaintext payload a socket sends on the game thread (a /spectate mirror, HH-0679).</summary>
using SendTap = std::function<void(const char* data, size_t size, char key)>;
/// <summary>Picks the payloads a muted socket still sends (a spectating GM's own whispers and config pages, HH-0679).</summary>
using SendFilter = std::function<bool(const char* data, size_t size)>;

/// <summary>A server socket in polling mode (login sockets) or async mode (game sockets), on an io_context from IOServicePool.</summary>
/// <tags>network, socket, asio</tags>
/// <remarks>The async chains (start_async_read, send_msg_async) and close_async need the socket owned by a std::shared_ptr: each pending handler holds it, so an aborted read or write never completes on a destroyed socket (HH-0178). shared_ptr rather than unique_ptr because asio handlers must co-own what they touch.</remarks>
class ASIOSocket : public std::enable_shared_from_this<ASIOSocket>
{
public:
	ASIOSocket(asio::io_context& ctx, int block_limit);
	virtual ~ASIOSocket();

	ASIOSocket(const ASIOSocket&) = delete;
	ASIOSocket& operator=(const ASIOSocket&) = delete;

	bool init_buffer_size(size_t buffer_size);

	bool connect(const char* addr, int port);
	bool block_connect(char* addr, int port);
	bool listen(char* addr, int port);
	bool accept(ASIOSocket* sock);

	/// <summary>Takes over a pre-connected socket (the async accept path).</summary>
	/// <tags>network, accept, async</tags>
	bool accept_from_socket(asio::ip::tcp::socket&& peer);

	/// <summary>Polls the socket for its next event (polling mode).</summary>
	/// <tags>network, polling</tags>
	int Poll();

	/// <summary>Sends a message on the synchronous path (polling mode), sending the open batch first.</summary>
	/// <tags>network, send, batch</tags>
	/// <remarks>Closing the batch first means no message overtakes a batched entry or falls behind one.</remarks>
	int send_msg(char* data, size_t size, char key = 0);

	/// <summary>Opens a batch message of batch_msg_id or extends the open one with entry; game thread only.</summary>
	/// <tags>network, batch, entity updates</tags>
	/// <remarks>A batch (HH-0207 EntityUpdates) is a PacketHeader whose msg_type is the entry count, then the entries. A batch of another id, or one this entry would push past max_bytes (header included), is sent first. The key is the one the batch is encrypted with, taken when it opens.</remarks>
	/// <returns>The result of a send it made, or 0 when it made none.</returns>
	int append_batch_entry(uint32_t batch_msg_id, std::span<const uint8_t> entry, std::size_t max_bytes, char key);
	/// <summary>Sends the open batch, if any, as one message; game thread only (an I/O-thread reply uses send_msg_async).</summary>
	/// <tags>network, batch</tags>
	/// <returns>The send result, or 0 when no batch was open.</returns>
	int close_batch();
	bool has_open_batch() const { return !m_batch.empty(); }
	int send_msg_blocking_mode(char* buf, int nbytes);

	/// <summary>Sends a message on the async path: posts to the strand, builds the frame and chains async_write.</summary>
	/// <tags>network, send, async</tags>
	/// <remarks>Only on a shared_ptr-owned socket in async mode: with async mode off (closing, or never started) the frame is dropped.</remarks>
	int send_msg_async(const char* data, size_t size, char key = 0);

	/// <summary>Sets the tap that sees every payload this socket sends on the game thread (send_msg and closed batches),
	/// after the divert (a diverted payload is not tapped) and before the discard and the mute; an empty tap removes it.
	/// Game thread only.</summary>
	/// <tags>network, send, spectate, mirror</tags>
	/// <remarks>The I/O-thread replies (send_msg_async called directly: the ping and server-time answers) are not tapped.</remarks>
	void set_send_tap(SendTap tap) { m_send_tap = std::move(tap); }
	bool has_send_tap() const { return static_cast<bool>(m_send_tap); }

	/// <summary>While muted, every game-thread send is dropped and reports success (the tap still sees it), except a
	/// payload the passes filter accepts. Any change discards the open batch, whose entries belong to the stream before
	/// it. Game thread only.</summary>
	/// <tags>network, send, spectate, mute</tags>
	void set_own_sends_muted(bool muted, SendFilter passes = {});

	/// <summary>While a divert is set, every game-thread send goes to it instead of the wire, the tap and the mute; an empty
	/// divert removes it. Game thread only.</summary>
	/// <tags>network, send, spectate, snapshot</tags>
	/// <remarks>The /spectate snapshot runs the senders of a player with its socket diverted to the watching GM.</remarks>
	void set_divert(SendTap divert) { m_divert = std::move(divert); }

	/// <summary>Sends one payload past the mute, the tap and the divert, leaving the open batch alone; game thread only.</summary>
	/// <tags>network, send, spectate</tags>
	/// <remarks>For what a spectating GM must still receive: the mirrored stream and the spectate messages.</remarks>
	int send_past_mute(const char* data, size_t size, char key = 0);

	/// <summary>The received message on the synchronous path (polling mode).</summary>
	/// <tags>network, receive, polling</tags>
	char* get_rcv_data_pointer(size_t* msg_size, char* key = 0);

	int get_peer_address(char* addr_string);
	NativeSocketHandle get_socket();

	void close_connection();

	void set_socket_index(int idx) { m_socket_index = idx; }
	void set_callbacks(MessageCallback onMessage, ErrorCallback onError);
	/// <summary>Starts the async read chain; refused (a stderr line, nothing started) when the socket is not owned by a std::shared_ptr.</summary>
	/// <tags>network, receive, async</tags>
	void start_async_read();
	void start_async_accept(AcceptCallback callback);
	/// <summary>Ends the async chains; a read or write it aborts reports nothing (no error callback, no message).</summary>
	/// <tags>network, async, cancel</tags>
	void cancel_async();
	/// <summary>Ends the connection from any thread: async reporting stops at once, then the cancel and close run on the socket's strand.</summary>
	/// <tags>network, async, close</tags>
	/// <remarks>The close runs after any handler that is re-arming a read. Needs shared_ptr ownership.</remarks>
	void close_async();
	/// <summary>From now on a send does nothing and reports success; for a session that outlives its connection.</summary>
	/// <tags>network, send, close</tags>
	/// <remarks>Game thread only, as send_msg. Call it before close_async, whose sends would otherwise fail on the synchronous path.</remarks>
	void discard_sends();

#ifdef DEF_CLAUDE_TESTING
	/// <summary>The outbound traffic of the async path (send_msg_async); the polling path is not counted.</summary>
	/// <tags>traffic, measurement, debug</tags>
	const traffic_tally& tally() const { return m_tally; }
#endif

	int  m_WSAErr = 0;
	bool m_is_available = false;
	bool m_is_write_enabled = false;
	char m_type = 0;

private:
	int on_read();
	/// <summary>send_msg's body, after the batch is closed.</summary>
	int send_payload(char* data, size_t size, char key);
	/// <summary>send_payload's frame and send, past the tap, the mute and the divert.</summary>
	int send_frame(const char* data, size_t size, char key);
	int send(const char* data, size_t size, bool save_flag);
	int send_for_internal_use(const char* data, size_t size);
	int send_unsent_data();
	bool register_unsent_data(const char* data, size_t size);

	void do_async_read_header();
	void do_async_read_body(size_t bodySize);

	void do_async_write();

	/// <summary>SocketClosed when the peer ended the connection, SocketError for every other failure.</summary>
	/// <remarks>connection_aborted is an error: Windows gives up a silent line with it. The peer's end is eof or a reset.</remarks>
	static int event_of(const asio::error_code& ec);

	asio::io_context& m_ioContext;
	asio::ip::tcp::socket m_socket;
	asio::ip::tcp::acceptor m_acceptor;
	asio::io_context::strand m_strand;

	bool m_connectPending = false;
	bool m_connectResultReady = false;
	asio::error_code m_connectError;

	// Held between Poll detecting an accept and the accept call.
	std::optional<asio::ip::tcp::socket> m_pendingAcceptSocket;

	std::vector<char> m_rcvBuffer;
	std::vector<char> m_sndBuffer;
	size_t m_buffer_size = 0;

	// The polling-mode read state machine.
	char     m_status = hb::shared::net::socket::Status::ReadingHeader;
	size_t m_read_size = 3;
	size_t m_total_read_size = 0;

	// Kept for a reconnect.
	char m_addr[30] = {};
	int  m_port_num = 0;

	// The open batch (append_batch_entry): empty when none is open. Game thread only: no lock guards it.
	std::vector<char> m_batch;
	bool m_discards_sends = false; // game thread only
	bool m_own_sends_muted = false; // game thread only (set_own_sends_muted)
	SendFilter m_mute_passes;       // game thread only: what the mute lets through
	SendTap m_send_tap;             // game thread only
	SendTap m_divert;               // game thread only
	uint32_t m_batch_msg_id = 0;
	uint16_t m_batch_count = 0;
	char m_batch_key = 0;

	// The polling mode's unsent data.
	std::deque<UnsentBlock> m_unsentQueue;
	int m_block_limit;

	int m_socket_index = -1;
	MessageCallback m_onMessage;
	ErrorCallback m_onError;
	AcceptCallback m_onAccept;

	// The async read buffer, separate from the polling m_rcvBuffer.
	std::vector<char> m_asyncRcvBuffer;

	// Serialized by the strand.
	std::deque<std::vector<char>> m_asyncWriteQueue;
	bool m_async_write_in_progress = false;

	static constexpr size_t MAX_ASYNC_WRITE_QUEUE = 5000;

	// One async_write's batch caps. The frame cap is asio's per-send buffer limit (buffer_sequence_adapter
	// max_buffers: 64, or the platform's iovec limit when lower): past it asio splits the write into several send
	// calls. Each frame is at most UINT16_MAX bytes, so the byte cap always admits the first frame.
	static constexpr std::size_t max_frames_per_write =
		std::min<std::size_t>(64, static_cast<std::size_t>(asio::detail::max_iov_len));
	static constexpr std::size_t max_bytes_per_write = 64 * 1024;

	std::atomic<bool> m_async_mode{false};

#ifdef DEF_CLAUDE_TESTING
	traffic_tally m_tally;
#endif
};

} // namespace hb::shared::net
