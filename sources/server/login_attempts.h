#pragma once

#include "refusal_log.h"

#include <chrono>
#include <cstddef>
#include <string>
#include <string_view>
#include <unordered_map>

namespace hb::server::login_attempts
{

/// <summary>How much one address may spend at once, and how long one unit takes to come back.</summary>
struct limit
{
	int burst;
	std::chrono::seconds refill;
};

// d-098
inline constexpr limit failed_login_limit{10, std::chrono::seconds{30}};
inline constexpr limit account_creation_limit{5, std::chrono::minutes{10}};
inline constexpr std::size_t max_addresses = 4096;

/// <summary>An allowance per address: a burst, then one unit per refill time.</summary>
/// <tags>login, security, rate limit</tags>
/// <remarks>
/// Asking never spends: the caller spends only what should count, so a database failure costs nothing. A full map refuses
/// nobody: it forgets the address nearest to a full allowance, with a capped security line. Not thread safe: the game thread handles every login message.
/// </remarks>
class address_allowance
{
public:
	using time_point = std::chrono::steady_clock::time_point;

	/// <param name="name">What it limits, for the log line of a full map.</param>
	address_allowance(std::string_view name, limit values, std::size_t capacity = max_addresses);

	/// <summary>True when the address has a unit left. An empty address (the peer is already gone) never has one.</summary>
	[[nodiscard]] bool permits(std::string_view address, time_point now) const;

	/// <summary>Takes one unit; never more than the burst is owed.</summary>
	void spend(std::string_view address, time_point now);

	[[nodiscard]] std::size_t size() const { return m_full_at.size(); }

private:
	void make_room(time_point now);

	std::string m_name;
	limit m_limit;
	std::size_t m_capacity;

	// When each address is back at its full burst. Every unit spent moves it one refill later.
	std::unordered_map<std::string, time_point> m_full_at;

	hb::server::refusal_log_limiter m_full_log;
};

} // namespace hb::server::login_attempts
