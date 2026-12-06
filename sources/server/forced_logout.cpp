#include "forced_logout.h"

#include "combat_manager.h"
#include "delay_event.h"
#include "delay_event_manager.h"
#include "fishing_manager.h"
#include "game.h"
#include "item_manager.h"
#include "log.h"
#include "login_server.h"
#include "party_manager.h"
#include "player_session.h"
#include "server_log_channels.h"
#include "random_util.h"
#include "spectate.h"
#include "status_effect_manager.h"

#include <algorithm>
#include <cctype>
#include <utility>

namespace hb::server::forced_logout
{
	using hb::log_channel;
	using hb::server::config::MaxClients;
	namespace sock = hb::shared::net::socket;

	namespace forced_logout_detail
	{
		static constexpr int pretend_corpse = 19;

		static std::string lowercase_key(std::string_view name)
		{
			std::string key(name);
			std::ranges::transform(key, key.begin(), [](unsigned char letter) { return static_cast<char>(std::tolower(letter)); });
			return key;
		}

		static bool same_name(std::string_view a, std::string_view b)
		{
			return lowercase_key(a) == lowercase_key(b);
		}

		static bool is_past(std::uint32_t now, std::uint32_t end)
		{
			return static_cast<std::int32_t>(now - end) >= 0;
		}

		/// <summary>Loaded, on its tile and alive: a character that can be fought.</summary>
		static bool is_in_world(const CClient& client)
		{
			return client.m_is_init_complete && client.m_is_init_data_sent && !client.m_is_killed && !client.m_is_gm_mode;
		}

		static bool is_fighting(const CClient& client, std::uint32_t now)
		{
			return client.m_last_hurt_time != 0 && now - client.m_last_hurt_time < body_ms;
		}

		static bool has_effect(const CClient& client)
		{
			return client.m_magic_effect_status[hb::shared::magic::HoldObject] != 0 || client.m_is_poisoned;
		}

		/// <summary>The account's loaded session; 0 when it has none.</summary>
		static int session_of(const CGame& game, std::string_view account)
		{
			for (int i = 1; i < MaxClients; i++)
			{
				if (game.m_client_list[i] != nullptr && same_name(game.m_client_list[i]->m_account_name, account))
				{
					return i;
				}
			}
			return 0;
		}

		/// <summary>How long poison would have gone on, rolled with the cure chance of its ticks.</summary>
		static std::uint32_t roll_poison_ms(CGame& game, const CClient& client)
		{
			const std::uint32_t interval = static_cast<std::uint32_t>(std::max(game.m_poison_damage_interval, 1));
			const int chance = game.m_combat_manager->poison_cure_chance(client);
			const std::uint32_t since = GameClock::GetTimeMS() - client.m_poison_time;
			std::uint32_t left = since < interval ? interval - since : 0;
			while (left < poison_lock_cap_ms && hb::server::random_util::dice(1, 100) > static_cast<std::uint32_t>(chance))
			{
				left += interval;
			}
			return std::min(left, poison_lock_cap_ms);
		}

		/// <summary>What is left of hold, paralysis or weapon paralysis.</summary>
		static std::uint32_t hold_ms_left(const CGame& game, int client_h)
		{
			if (game.m_client_list[client_h]->m_magic_effect_status[hb::shared::magic::HoldObject] == 0)
			{
				return 0;
			}
			const auto due = game.m_delay_event_manager->due_time(client_h, hb::shared::owner_class::Player,
				hb::server::delay_event::Type::MagicRelease, hb::shared::magic::HoldObject);
			if (!due)
			{
				return hold_lock_default_ms;
			}
			const std::uint32_t now = GameClock::GetTimeMS();
			return is_past(now, *due) ? 0 : *due - now;
		}

		/// <summary>The character leaves the world; what its effects had left refuses its login.</summary>
		static void leave(CGame& game, int client_h, bool force_close_conn)
		{
			const CClient& client = *game.m_client_list[client_h];
			if (is_in_world(client))
			{
				const std::uint32_t poison_ms = client.m_is_poisoned ? roll_poison_ms(game, client) : 0;
				const std::uint32_t lock_ms = std::max(hold_ms_left(game, client_h), poison_ms);
				if (lock_ms != 0)
				{
					game.m_forced_logout.locks.set(client.m_char_name, std::chrono::milliseconds(lock_ms), std::chrono::steady_clock::now());
				}
			}
			game.delete_client(client_h, client.m_is_init_complete, client.m_is_init_complete, true, force_close_conn);
		}

		static void make_body(CGame& game, int client_h, bool is_immune, std::uint32_t end_time, bool force_close_conn)
		{
			CClient& client = *game.m_client_list[client_h];
			client.m_body = {.is_body = true, .is_immune = is_immune, .force_close_conn = force_close_conn, .end_time = end_time};

			if (client.m_is_exchange_mode)
			{
				game.m_item_manager->clear_exchange_status(client.m_exchange_h);
				game.m_item_manager->clear_exchange_status(client_h);
			}
			game.m_fishing_manager->release_fish_engagement(client_h);
			// Not clear_skill_using_status: Pretend Corpse is ended by the motion of getting up, which a body cannot make. It
			// keeps the skill, else it would lie on the tile's dead layer as nobody; clear_owner takes both layers away.
			for (int skill = 0; skill < hb::shared::limits::MaxSkillType; skill++)
			{
				if (skill != pretend_corpse)
				{
					client.m_skill_using_status[skill] = false;
					client.m_skill_using_time_id[skill] = 0;
				}
			}
			client.m_magic_pause_time = false;
			client.m_spell_count = -1;
			if (is_immune)
			{
				// Nothing may hunt what it cannot hurt, and its summons may not fight for it
				game.m_combat_manager->remove_from_target(client_h, hb::shared::owner_class::Player);
				hb::server::player_session::remove_summons(game, client_h);
				// Nobody may take it into a party any more, nor wait for its answer; its own party stays
				if (client.m_party_id == 0)
				{
					game.m_party_manager->join_party_handler(client_h, 0, "");
				}
				else
				{
					game.m_party_manager->release_join_request(client_h);
				}
			}

			// A lost connection ends its spectate, and the GMs watching it move on (HH-0679)
			hb::server::spectate::on_leave(game, client_h);

			// 0 is no connection's id: what the old one still has queued is dropped
			client.m_connection_id = 0;
			client.m_socket->discard_sends();
			client.m_socket->close_async();
		}

		static LoginClient* login_of(const CGame& game, const held_login& entry)
		{
			LoginClient* login = game._lclients[entry.login_h];
			return login != nullptr && login->connection_id == entry.connection_id ? login : nullptr;
		}

		static void admit_held(CGame& game, std::uint32_t now)
		{
			// Taken out first: a request handled again may wait again
			for (held_login& entry : std::exchange(game.m_forced_logout.held, {}))
			{
				LoginClient* login = login_of(game, entry);
				if (login == nullptr)
				{
					continue;
				}
				const bool is_expired = now - entry.since >= held_login_ms;
				const int session = session_of(game, entry.account);
				if (!is_expired && session != 0 && game.m_client_list[session]->m_body.is_body)
				{
					game.m_forced_logout.held.push_back(std::move(entry));
					continue;
				}
				login->is_held = false;
				if (is_expired)
				{
					hb::logger::log("Login client {}: its wait for the account's character to leave has expired", entry.login_h);
					g_login->refuse_locked_character(entry.login_h, 0);
				}
				else
				{
					g_login->request_enter_game(entry.login_h, entry.request.data(), entry.request.size());
				}
				// A failed send has deleted it already
				login = login_of(game, entry);
				if (login == nullptr)
				{
					continue;
				}
				if (!login->is_held)
				{
					hb::server::login::delete_login_client(game, entry.login_h);
				}
				else if (!game.m_forced_logout.held.empty())
				{
					game.m_forced_logout.held.back().since = entry.since;
				}
			}
		}
	} // namespace forced_logout_detail

	using namespace forced_logout_detail;

	void login_locks::set(std::string_view character, std::chrono::milliseconds length, time_point now)
	{
		m_ends[lowercase_key(character)] = now + length;
	}

	void login_locks::clear(std::string_view character)
	{
		m_ends.erase(lowercase_key(character));
	}

	void login_locks::prune(time_point now)
	{
		std::erase_if(m_ends, [now](const auto& entry) { return entry.second <= now; });
	}

	std::uint32_t login_locks::seconds_left(std::string_view character, time_point now) const
	{
		const auto entry = m_ends.find(lowercase_key(character));
		if (entry == m_ends.end() || entry->second <= now)
		{
			return 0;
		}
		return static_cast<std::uint32_t>(std::chrono::ceil<std::chrono::seconds>(entry->second - now).count());
	}

	bool is_body(const CClient& client)
	{
		return client.m_body.is_body;
	}

	bool is_untouchable(const CGame& game, const CClient& client)
	{
		return game.m_on_exit_process || (client.m_body.is_body && client.m_body.is_immune);
	}

	bool is_untouchable(const CGame& game, int owner_h, char owner_type)
	{
		return owner_type == hb::shared::owner_class::Player && owner_h > 0 && owner_h < MaxClients
			&& game.m_client_list[owner_h] != nullptr && is_untouchable(game, *game.m_client_list[owner_h]);
	}

	void begin(CGame& game, int client_h, cause why, bool force_close_conn)
	{
		if (game.m_client_list[client_h] == nullptr || game.m_client_list[client_h]->m_body.is_body)
		{
			return;
		}
		const CClient& client = *game.m_client_list[client_h];
		const std::uint32_t now = GameClock::GetTimeMS();
		if (game.m_on_exit_process)
		{
			// The server ends the session, whoever closes first: no body and no lock
			game.delete_client(client_h, client.m_is_init_complete, client.m_is_init_complete);
			return;
		}
		const bool stands = is_in_world(client) && (is_fighting(client, now) || why == cause::taken_over);
		if (!stands)
		{
			leave(game, client_h, force_close_conn);
			return;
		}
		const std::uint32_t from = is_fighting(client, now) ? client.m_last_hurt_time : now;
		const bool is_immune = why == cause::line_lost;
		hb::logger::log("Client {}: {} stands for {} ms after a forced logout ({})", client_h, hb::server::escape_log_text(client.m_char_name),
			from + body_ms - now, is_immune ? "line lost, immune" : "can be hit");
		make_body(game, client_h, is_immune, from + body_ms, force_close_conn);
	}

	cause cause_of(const CClient& client, int socket_event)
	{
		// A closed or killed client ends its connection while it still talks; a lost line has been silent for seconds before
		// the system gives it up. The event alone does not tell: Windows reports some lost lines as it does a local abort.
		const bool is_silent = GameClock::GetTimeMS() - client.m_time >= silent_line_ms;
		return socket_event == sock::Event::SocketError && is_silent ? cause::line_lost : cause::client_closed;
	}

	void tick(CGame& game)
	{
		constexpr std::uint32_t interval_ms = 100;
		const std::uint32_t now = GameClock::GetTimeMS();
		if (now - game.m_forced_logout.tick_time < interval_ms)
		{
			return;
		}
		game.m_forced_logout.tick_time = now;
		for (int i = 1; i < MaxClients; i++)
		{
			if (game.m_client_list[i] == nullptr || !game.m_client_list[i]->m_body.is_body)
			{
				continue;
			}
			const CClient& client = *game.m_client_list[i];
			if (client.m_is_killed || is_past(now, client.m_body.end_time))
			{
				hb::logger::log("Client {}: {} leaves the world after a forced logout{}", i, hb::server::escape_log_text(client.m_char_name),
					client.m_is_killed ? " (killed)" : "");
				leave(game, i, client.m_body.force_close_conn);
			}
		}
		game.m_forced_logout.locks.prune(std::chrono::steady_clock::now());
		admit_held(game, now);
	}

	bool must_stand(const CGame& game, std::string_view account)
	{
		const int session = session_of(game, account);
		if (session == 0)
		{
			return false;
		}
		const CClient& client = *game.m_client_list[session];
		return client.m_body.is_body
			|| (is_in_world(client) && (is_fighting(client, GameClock::GetTimeMS()) || has_effect(client)));
	}

	bool must_wait(CGame& game, std::string_view account, bool force_login)
	{
		if (!must_stand(game, account))
		{
			return false;
		}
		const int session = session_of(game, account);
		if (!game.m_client_list[session]->m_body.is_body)
		{
			// Without force the player is asked first, as for any session (d-079)
			if (!force_login)
			{
				return false;
			}
			begin(game, session, cause::taken_over);
		}
		// While the server stops a session leaves at once: nothing to wait for
		return must_stand(game, account);
	}

	void hold_login(CGame& game, int login_h, std::string_view account, const char* request, std::size_t size)
	{
		drop_held(game, account);
		LoginClient* login = game._lclients[login_h];
		login->is_held = true;
		game.m_forced_logout.held.push_back({.login_h = login_h, .since = GameClock::GetTimeMS(), .connection_id = login->connection_id,
			.account = std::string(account), .request = std::vector<char>(request, request + size)});
	}

	void drop_held(CGame& game, std::string_view account)
	{
		for (held_login& entry : std::exchange(game.m_forced_logout.held, {}))
		{
			if (!same_name(entry.account, account))
			{
				game.m_forced_logout.held.push_back(std::move(entry));
			}
			else if (login_of(game, entry) != nullptr)
			{
				// A failed send has deleted it already
				g_login->refuse_character_request(entry.login_h, hb::shared::net::login_fail_reason::server_error);
				if (login_of(game, entry) != nullptr)
				{
					hb::server::login::delete_login_client(game, entry.login_h);
				}
			}
		}
	}
} // namespace hb::server::forced_logout
