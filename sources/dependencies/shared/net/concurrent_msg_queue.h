// concurrent_msg_queue.h: Thread-safe message queue for server
//
// Replaces the non-thread-safe CMsg* ring buffer (m_pMsgQuene[100000])
// with a mutex-protected deque. Supports push from I/O threads and
// pop from the game thread.

#pragma once

#include <mutex>
#include <deque>
#include <vector>
#include <cstdint>
#include <cstring>

namespace hb::shared::net {

struct QueuedMsg {
	char cFrom;
	std::vector<char> data;
	size_t size;
	int index;
	char key;
	// The client connection that sent it (0 for other sources), so a message that is drained after its slot was
	// reused is dropped (HH-0180)
	std::uint64_t connection_id;

	QueuedMsg() : cFrom(0), size(0), index(0), key(0), connection_id(0) {}
	QueuedMsg(char from, const char* src, size_t len, int idx, char k, std::uint64_t conn_id)
		: cFrom(from), size(len), index(idx), key(k), connection_id(conn_id)
	{
		if (src && len > 0) {
			data.assign(src, src + len);
		}
	}
};

class ConcurrentMsgQueue {
public:
	bool push(char cFrom, const char* data, size_t size, int index, char key, std::uint64_t connection_id = 0)
	{
		std::lock_guard<std::mutex> lock(m_mutex);
		if (m_queue.size() >= MAX_QUEUE_SIZE) return false;
		m_queue.emplace_back(cFrom, data, size, index, key, connection_id);
		return true;
	}

	bool pop(char* pFrom, char* data, size_t* size, int* index, char* key, std::uint64_t* connection_id)
	{
		std::lock_guard<std::mutex> lock(m_mutex);
		if (m_queue.empty()) return false;

		auto& msg = m_queue.front();
		*pFrom = msg.cFrom;
		if (!msg.data.empty()) {
			std::memcpy(data, msg.data.data(), msg.size);
		}
		*size = msg.size;
		*index = msg.index;
		*key = msg.key;
		*connection_id = msg.connection_id;

		m_queue.pop_front();
		return true;
	}

	size_t size() const
	{
		std::lock_guard<std::mutex> lock(m_mutex);
		return m_queue.size();
	}

private:
	mutable std::mutex m_mutex;
	std::deque<QueuedMsg> m_queue;
	static constexpr size_t MAX_QUEUE_SIZE = 100000;
};

/// <summary>Thread-safe queue for accepted sockets.</summary>
/// <tags>network threads, accepted sockets</tags>
template<typename T>
class ConcurrentQueue {
public:
	void push(T item)
	{
		std::lock_guard<std::mutex> lock(m_mutex);
		m_queue.push_back(std::move(item));
	}

	bool pop(T& out)
	{
		std::lock_guard<std::mutex> lock(m_mutex);
		if (m_queue.empty()) return false;
		out = std::move(m_queue.front());
		m_queue.pop_front();
		return true;
	}

	bool empty() const
	{
		std::lock_guard<std::mutex> lock(m_mutex);
		return m_queue.empty();
	}

	size_t size() const
	{
		std::lock_guard<std::mutex> lock(m_mutex);
		return m_queue.size();
	}

private:
	mutable std::mutex m_mutex;
	std::deque<T> m_queue;
};

/// <summary>Error event from I/O threads.</summary>
/// <tags>network threads, socket error</tags>
struct SocketErrorEvent {
	int socket_index;
	int error_code;
	// The client connection that reported it (never 0 for a client slot), so an event that arrives after its slot
	// was reused is ignored
	std::uint64_t connection_id = 0;
};

} // namespace hb::shared::net
