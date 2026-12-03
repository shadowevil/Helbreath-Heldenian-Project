#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <chrono>

// server_clock.h - the server's wall clock as the client estimates it (HH-0137, d-041).
//
// The client sends RequestServerTime now and then; the reply carries the server's UTC wall clock in Unix
// milliseconds. Each reply is a sample: the server stamped it somewhere inside the round trip, so the server
// time at the moment the reply arrived is estimated as the stamp plus half the round trip. Between samples the
// clock counts on its own with std::chrono::steady_clock (never system_clock, which can jump).

namespace hb::client
{

class server_clock
{
public:
	/// <summary>Feeds in a reply sample: the request's send time (echoed in the reply's token) and the receive stamp, both GameClock times.</summary>
	/// <tags>server time, ping, clock sync</tags>
	/// <remarks>Replies with a poor round trip are dropped. GameClock is the same source the ping uses.</remarks>
	void on_sample(uint64_t server_unix_ms, uint32_t sent_ms, uint32_t recv_ms);

	/// <summary>Returns true once a sample has been accepted.</summary>
	[[nodiscard]] bool has_sync() const;

	/// <summary>Returns the estimated server wall clock in UTC milliseconds since the Unix epoch; 0 until has_sync().</summary>
	[[nodiscard]] uint64_t now_server_unix_ms() const;

	/// <summary>Returns true when a time request is due: every second for the first few replies after entering the game, then every 30 s.</summary>
	[[nodiscard]] bool request_due(uint32_t now_ms) const;
	void note_request(uint32_t now_ms);

	/// <summary>Forgets everything; called when entering the game connection.</summary>
	void reset();

private:
	struct sample
	{
		int64_t server_ms = 0;                           // estimated server time at recv_steady
		std::chrono::steady_clock::time_point recv_steady;
		uint32_t rtt_ms = 0;
	};

	static constexpr size_t history_size = 8;
	static constexpr uint32_t max_rtt_floor_ms = 500;        // a round trip above max(2x best, this) is dropped
	static constexpr int64_t jump_threshold_ms = 50;         // a correction above this jumps, below it blends
	static constexpr int blend_percent = 10;
	static constexpr uint32_t fast_replies = 5;              // replies at the fast cadence
	static constexpr uint32_t fast_interval_ms = 1000;
	static constexpr uint32_t slow_interval_ms = 30000;

	[[nodiscard]] int64_t estimate_at(std::chrono::steady_clock::time_point when) const;

	std::array<sample, history_size> m_history{};
	size_t m_history_count = 0;
	size_t m_history_next = 0;

	bool m_synced = false;
	int64_t m_base_server_ms = 0;
	std::chrono::steady_clock::time_point m_base_steady;

	bool m_requested_once = false;
	uint32_t m_last_request_ms = 0;
	uint32_t m_replies = 0;
};

}
