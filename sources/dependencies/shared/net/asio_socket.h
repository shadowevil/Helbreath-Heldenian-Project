// asio_socket.h: Unified socket class using standalone ASIO
//
// Replaces the legacy XSocket (Winsock2/WSAEventSelect) with ASIO.
// Shared between Client and Server.
//
// Supports both polling mode (server login sockets) and async mode (server game sockets).
// The client does not use it: its sockets live on its own network thread (client/net_link.h).
// When using async mode, a shared io_context with background threads
// drives async_read/async_write with per-socket strands.
//
//////////////////////////////////////////////////////////////////////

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
// HH-0207 measurement (Debug only, d-027): a game socket's outbound traffic, modelled on Helbreath-SDL's
// traffic_tally. Kept per whole second in a ring, so the server's traffic command reads the last
// window_seconds at once without sampling from the main loop.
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

class traffic_tally
{
public:
	static constexpr int window_seconds = 10;

	struct window
	{
		traffic_totals totals;
		int seconds = 0; // complete seconds summed: window_seconds, or fewer on a socket younger than that
	};

	// Thread-safe: messages are counted by the sender's thread in send_msg_async, writes in the write handler
	void count_message(std::uint32_t msg_id, std::size_t framed_bytes);
	void count_write(std::size_t frames, std::size_t bytes);
	// The last window_seconds complete seconds; the current second is still filling and is left out
	window last_window() const;

private:
	struct bucket
	{
		std::int64_t second = -1;
		traffic_totals totals;
	};

	// The bucket of the current second, emptied first when it last held an older second. Caller holds m_mutex.
	traffic_totals& current_totals();

	mutable std::mutex m_mutex;
	std::array<bucket, window_seconds + 1> m_buckets{};
	std::int64_t m_first_second = -1;
};
#endif

// Socket type, status, and event enums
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

// Native socket handle type (for get_socket compatibility)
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

// Payload cipher of the wire frame [key:1][size:2][payload:N]; a key of 0 sends the payload plain.
// Shared by every socket path so the client network thread and ASIOSocket frame identically.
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

// One whole wire frame for a payload: header, then the payload encrypted with key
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

// Unsent data block (RAII replacement for raw char* + size pairs)
struct UnsentBlock {
	std::vector<char> data;
	size_t offset = 0;  // bytes already sent from this block

	UnsentBlock() = default;
	UnsentBlock(const char* data, size_t size)
		: data(data, data + size), offset(0) {}

	const char* remaining() const { return data.data() + offset; }
	size_t remainingSize() const { return data.size() - offset; }
};

// Async callback types
using MessageCallback = std::function<void(int socketIndex, const char* data, size_t size, char key)>;
using ErrorCallback = std::function<void(int socketIndex, int errorCode)>;
using AcceptCallback = std::function<void(asio::ip::tcp::socket peer)>;

// The async chains (start_async_read, send_msg_async) and close_async need the socket owned by a
// std::shared_ptr: each pending handler holds it, so an aborted read or write never completes on a destroyed
// socket (HH-0178). shared_ptr rather than unique_ptr because asio handlers must co-own what they touch.
class ASIOSocket : public std::enable_shared_from_this<ASIOSocket>
{
public:
	// Constructor takes a reference to an external io_context (from IOServicePool)
	ASIOSocket(asio::io_context& ctx, int block_limit);
	virtual ~ASIOSocket();

	// Non-copyable
	ASIOSocket(const ASIOSocket&) = delete;
	ASIOSocket& operator=(const ASIOSocket&) = delete;

	// Buffer initialization
	bool init_buffer_size(size_t buffer_size);

	// Connection management
	bool connect(const char* addr, int port);
	bool block_connect(char* addr, int port);
	bool listen(char* addr, int port);
	bool accept(ASIOSocket* sock);

	// Accept a pre-connected socket (for async accept path)
	bool accept_from_socket(asio::ip::tcp::socket&& peer);

	// Polling (replaces WSAEventSelect + on_socket_event) - still works for client
	int Poll();

	// Sending (synchronous path for polling mode). Sends the open batch first, so no message overtakes a batched entry
	// or falls behind one.
	int send_msg(char* data, size_t size, char key = 0);

	// One open batch message (HH-0207 EntityUpdates), game thread only: a PacketHeader whose msg_type is the entry
	// count, then the entries. append_batch_entry opens a batch of batch_msg_id or extends the open one; a batch of
	// another id, or one this entry would push past max_bytes (header included), is sent first. The key is the one
	// the batch is encrypted with, taken when it opens. Returns the result of a send it made, or 0 when it made none.
	int append_batch_entry(uint32_t batch_msg_id, std::span<const uint8_t> entry, std::size_t max_bytes, char key);
	// Sends the open batch, if any, as one message. Returns the send result, or 0 when no batch was open.
	// Game thread only (as is send_msg, which calls it); an I/O-thread reply uses send_msg_async.
	int close_batch();
	bool has_open_batch() const { return !m_batch.empty(); }
	int send_msg_blocking_mode(char* buf, int nbytes);

	// Async sending (posts to strand, builds frame, chains async_write). Only on a shared_ptr-owned socket in async
	// mode: with async mode off (closing, or never started) the frame is dropped
	int send_msg_async(char* data, size_t size, char key = 0);

	// Receiving (synchronous path for polling mode)
	char* get_rcv_data_pointer(size_t* msg_size, char* key = 0);

	// Connection info
	int get_peer_address(char* addr_string);
	NativeSocketHandle get_socket();

	// Close
	void close_connection();

	// --- Async mode (server) ---
	void set_socket_index(int idx) { m_socket_index = idx; }
	void set_callbacks(MessageCallback onMessage, ErrorCallback onError);
	// Refused (stderr line, nothing started) when the socket is not owned by a std::shared_ptr.
	void start_async_read();
	void start_async_accept(AcceptCallback callback);
	// Ends the async chains; a read or write it aborts reports nothing (no error callback, no message).
	void cancel_async();
	// Ends the connection from any thread: async reporting stops at once, then the cancel and close run on the
	// socket's strand, after any handler that is re-arming a read. Needs shared_ptr ownership.
	void close_async();

#ifdef DEF_CLAUDE_TESTING
	// Outbound traffic of the async path (send_msg_async); the polling path is not counted
	const traffic_tally& tally() const { return m_tally; }
#endif

	// Public state
	int  m_WSAErr = 0;
	bool m_is_available = false;
	bool m_is_write_enabled = false;
	char m_type = 0;

private:
	// Internal read/send helpers (synchronous polling path)
	int on_read();
	// send_msg's body, after the batch is closed
	int send_payload(char* data, size_t size, char key);
	int send(const char* data, size_t size, bool save_flag);
	int send_for_internal_use(const char* data, size_t size);
	int send_unsent_data();
	bool register_unsent_data(const char* data, size_t size);

	// Async read chain
	void do_async_read_header();
	void do_async_read_body(size_t bodySize);

	// Async write chain
	void do_async_write();

	// ASIO internals - reference to external io_context
	asio::io_context& m_ioContext;
	asio::ip::tcp::socket m_socket;
	asio::ip::tcp::acceptor m_acceptor;
	asio::io_context::strand m_strand;

	// Async connect state
	bool m_connectPending = false;
	bool m_connectResultReady = false;
	asio::error_code m_connectError;

	// Pending accept socket (stored between Poll detecting accept and accept call)
	std::optional<asio::ip::tcp::socket> m_pendingAcceptSocket;

	// Receive/send buffers (RAII vectors replace raw char*)
	std::vector<char> m_rcvBuffer;
	std::vector<char> m_sndBuffer;
	size_t m_buffer_size = 0;

	// Read state machine (polling mode)
	char     m_status = hb::shared::net::socket::Status::ReadingHeader;
	size_t m_read_size = 3;
	size_t m_total_read_size = 0;

	// Stored connection info (for reconnect)
	char m_addr[30] = {};
	int  m_port_num = 0;

	// The open batch (append_batch_entry): empty when none is open. Game thread only: no lock guards it.
	std::vector<char> m_batch;
	uint32_t m_batch_msg_id = 0;
	uint16_t m_batch_count = 0;
	char m_batch_key = 0;

	// Unsent data queue (replaces raw pointer circular buffer) - polling mode
	std::deque<UnsentBlock> m_unsentQueue;
	int m_block_limit;

	// --- Async mode members ---
	int m_socket_index = -1;
	MessageCallback m_onMessage;
	ErrorCallback m_onError;
	AcceptCallback m_onAccept;

	// Async read buffer (separate from polling m_rcvBuffer)
	std::vector<char> m_asyncRcvBuffer;

	// Async write queue (strand-serialized)
	std::deque<std::vector<char>> m_asyncWriteQueue;
	bool m_async_write_in_progress = false;

	// Async write queue size limit
	static constexpr size_t MAX_ASYNC_WRITE_QUEUE = 5000;

	// One async_write's batch caps. The frame cap is asio's per-send buffer limit (buffer_sequence_adapter
	// max_buffers: 64, or the platform's iovec limit when lower): past it asio splits the write into several send
	// calls. Each frame is at most UINT16_MAX bytes, so the byte cap always admits the first frame.
	static constexpr std::size_t max_frames_per_write =
		std::min<std::size_t>(64, static_cast<std::size_t>(asio::detail::max_iov_len));
	static constexpr std::size_t max_bytes_per_write = 64 * 1024;

	// Flag to indicate async mode is active
	std::atomic<bool> m_async_mode{false};

#ifdef DEF_CLAUDE_TESTING
	traffic_tally m_tally;
#endif
};

} // namespace hb::shared::net
