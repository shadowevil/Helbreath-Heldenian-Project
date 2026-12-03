#pragma once

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

class CClient;
class CGame;

namespace hb::server::forced_logout
{
	// The user's picks (d-119): each is the one line to change.

	/// <summary>How long after the last damage a body stands.</summary>
	inline constexpr std::uint32_t body_ms = 10000;
	/// <summary>The longest a login is refused for poison, which has no end of its own.</summary>
	inline constexpr std::uint32_t poison_lock_cap_ms = 60000;
	/// <summary>How long a hold without a release event refuses a login: the longest there is, paralysis.</summary>
	inline constexpr std::uint32_t hold_lock_default_ms = 50000;
	/// <summary>How long a login waits for a body at most.</summary>
	inline constexpr std::uint32_t held_login_ms = 60000;
	/// <summary>How long the line must have been silent for its failure to count as a lost line and not as a closed client.</summary>
	inline constexpr std::uint32_t silent_line_ms = 15000;

	/// <summary>Who ended the connection of a session that is forced out. Only a lost line makes the body immune (d-119).</summary>
	/// <tags>logout, disconnect, immunity</tags>
	enum class cause
	{
		line_lost,
		client_closed, // closed, killed or crashed: they cannot be told apart
		own_fault,     // a kick the player caused
		taken_over,    // another login to his account
	};

	/// <summary>A session's forced logout: while `is_body`, a character without a connection that cannot move and stands until end_time.</summary>
	struct body_state
	{
		bool is_body = false;
		bool is_immune = false;
		bool force_close_conn = false;
		std::uint32_t end_time = 0;
	};

	/// <summary>Refuses a character's login for what remained of its effects when it left. In memory only: a restart drops it.</summary>
	/// <tags>login, refusal, status effect</tags>
	class login_locks
	{
	public:
		using time_point = std::chrono::steady_clock::time_point;
		void set(std::string_view character, std::chrono::milliseconds length, time_point now);
		void clear(std::string_view character);
		void prune(time_point now);
		/// <summary>The seconds left, rounded up; 0 when the character may enter.</summary>
		[[nodiscard]] std::uint32_t seconds_left(std::string_view character, time_point now) const;

	private:
		std::unordered_map<std::string, time_point> m_ends; // by lowercase character name
	};

	/// <summary>An enter-game request held until the account's body has left the world.</summary>
	struct held_login
	{
		int login_h = 0;
		std::uint32_t since = 0;
		std::uint64_t connection_id = 0;
		std::string account;
		std::vector<char> request;
	};

	/// <summary>The game's state for this module; a CGame member.</summary>
	struct game_state
	{
		login_locks locks;
		std::vector<held_login> held;
		std::uint32_t tick_time = 0;
	};

	[[nodiscard]] bool is_body(const CClient& client);
	/// <summary>No other player, NPC or field may act on the player in any way, good or bad: an immune body, or anyone while the server disconnects everybody.</summary>
	/// <tags>immunity, damage, status effect, heal, buff</tags>
	[[nodiscard]] bool is_untouchable(const CGame& game, const CClient& client);
	/// <summary>is_untouchable for an owner handle; false for an NPC or an empty slot.</summary>
	[[nodiscard]] bool is_untouchable(const CGame& game, int owner_h, char owner_type);

	/// <summary>Ends a session whose connection is gone or is being closed: a body when it was damaged in the last body_ms, else it leaves now. Nothing ends or extends a body's time.</summary>
	/// <tags>logout, disconnect, body, login lock</tags>
	/// <remarks>Not for the server's own disconnects (stop, GM, faults), which delete_client ends at once. The slot may be empty afterwards.</remarks>
	void begin(CGame& game, int client_h, cause why, bool force_close_conn = false);

	/// <summary>The cause of a socket error event of a game connection.</summary>
	[[nodiscard]] cause cause_of(const CClient& client, int socket_event);

	/// <summary>Lets the bodies go whose time is over or who died, and admits the logins that waited for them.</summary>
	void tick(CGame& game);

	/// <summary>Whether the account's session is a body, or would have to become one: it fights or is held, paralysed or poisoned.</summary>
	[[nodiscard]] bool must_stand(const CGame& game, std::string_view account);

	/// <summary>Whether an enter-game request waits for a body to leave; a forced one makes the account's session that must stand a body.</summary>
	/// <remarks>Any character of the account waits, the body's own included: it then loads from the database.</remarks>
	[[nodiscard]] bool must_wait(CGame& game, std::string_view account, bool force_login);
	/// <summary>Keeps the request for tick; the newest of an account replaces the older one.</summary>
	void hold_login(CGame& game, int login_h, std::string_view account, const char* request, std::size_t size);
	/// <summary>Refuses the account's waiting login and closes it; for a changed password.</summary>
	void drop_held(CGame& game, std::string_view account);
} // namespace hb::server::forced_logout
