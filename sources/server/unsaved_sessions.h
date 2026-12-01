#pragma once

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include "db/player_database.h"
#include "db/player_health.h"
#include "refusal_log.h"
#include "unsaved_file.h"
#include "unsaved_retry.h"

class CClient;

namespace hb::server::unsaved
{
	/// <summary>Why nobody may enter at the moment.</summary>
	enum class entry_closed
	{
		open,
		database_down,
		storage_failures,
		unknown_blocks,
	};

	/// <summary>What the command line asks of the block file, once, at this start.</summary>
	struct start_options
	{
		bool discard_bad = false;
		std::vector<std::string> accept; // "<account>:<time>" as the log prints it (block_id)
	};

	/// <summary>One blocked account as the console lists it.</summary>
	struct blocked_info
	{
		block_record block;
		std::vector<block_record> others; // further unsaved characters of the account
		bool in_memory = false;
		std::string parked_character; // whose data that is
		bool on_disk = false;
	};

	/// <summary>The time of a block as the log prints it and --accept-unsaved takes it, in UTC.</summary>
	[[nodiscard]] std::string block_time(std::int64_t seconds);
	[[nodiscard]] std::string_view block_kind_name(block_kind kind);
	/// <summary>A stored account name as one word an operator can type: escaped as in the log, spaces too.</summary>
	/// <tags>console, account name</tags>
	[[nodiscard]] std::string typed_name(std::string_view account);
	/// <summary>The further unsaved characters of the account, quoted; empty with none.</summary>
	[[nodiscard]] std::string other_names(const blocked_info& info);
	/// <summary>The block's `account:time`, exactly as --accept-unsaved takes it.</summary>
	[[nodiscard]] std::string block_id(const block_record& block);

	/// <summary>The accounts whose last save failed: they may not load their older rows, and their data waits here for a retry (HH-0505, .claude/design/plans/hh-0505-failed-save.md).</summary>
	/// <tags>failed save, parked session, blocked account, player db down</tags>
	/// <remarks>
	/// A CGame member, so it is gone before the I/O pool. Game thread only. Accounts are keyed in lowercase. The data is
	/// not kept across a stop; the blocks are, in the block file.
	/// </remarks>
	class unsaved_sessions
	{
	public:
		using time_point = std::chrono::steady_clock::time_point;
		using save_function = std::function<hb::server::db::save_result(CClient&)>;

		static constexpr std::chrono::seconds file_retry_delay{5};
		static constexpr std::chrono::seconds removal_delay{5};
		static constexpr std::chrono::milliseconds stop_removal_interval{100};
		static constexpr std::chrono::minutes reminder_interval{10};
		static constexpr std::chrono::minutes crowd_interval{1};
		static constexpr std::size_t crowd_size = 200;

		/// <summary>`save` is the one function that saves a session (LoginServer::save_player_data); the retries call it. `probe` writes to the player database.</summary>
		unsaved_sessions(save_function save, hb::server::db::player_health::probe_function probe);
		~unsaved_sessions();
		unsaved_sessions(const unsaved_sessions&) = delete;
		unsaved_sessions& operator=(const unsaved_sessions&) = delete;

		/// <summary>Reads the block file, or creates it; before the listeners open. `account_count` only decides how a missing file is logged.</summary>
		/// <returns>False when an option matches nothing: the start is refused and nothing was changed.</returns>
		[[nodiscard]] bool open(const std::filesystem::path& path, const start_options& options, std::size_t account_count);

		/// <summary>Before a save: a waiting block of another account goes to disk first, so no row that could hold what it traded away is committed before it.</summary>
		void before_save(std::string_view account, time_point now);
		/// <summary>After one part of a save (character or block list).</summary>
		void note_write(std::string_view account, hb::server::db::save_result result, hb::server::db::player_db& db, time_point now);
		/// <summary>Everything of the session was saved: its block is lifted.</summary>
		void note_saved(const CClient& client);
		/// <summary>The character was loaded, so its rows are what the player has.</summary>
		void note_loaded(std::string_view account);
		/// <summary>The session is gone and nothing of it is left unsaved.</summary>
		void note_gone(std::string_view account);
		/// <summary>Takes over the outcome of writes made outside the saves (accounts, characters, admin tables), probing after a failed one.</summary>
		void absorb_writes(hb::server::db::player_db& db, std::string_view account, time_point now);

		/// <summary>Keeps a session whose last save failed and blocks its account. Its socket and slot are released already.</summary>
		void park(std::unique_ptr<CClient> session, hb::server::db::save_result result, time_point now);
		/// <summary>At a stop, before anything is saved: blocks the account of a session that is still in the game. An account blocked for another character keeps that block, which a save of this one does not lift.</summary>
		void block_at_stop(const CClient& client);
		/// <summary>At a stop: the save failed, so the block stays; only what is shown of it changes.</summary>
		void note_stop_failure(const CClient& client, hb::server::db::save_result result);
		/// <summary>At a stop, between the saves: the removals of those saved so far, every stop_removal_interval, unflushed. They survive the end of the process.</summary>
		void write_stop_removals(time_point now);
		/// <summary>At the end of a stop: what waits for the block file, and every removal, on the disk.</summary>
		void finish_file(time_point now);

		/// <summary>At the end of each pass of the main loop: the probe, one retry, the block file, the reminders.</summary>
		void tick(hb::server::db::player_db* db, time_point now);
		/// <summary>At a stop: tries the parked sessions once each, until the database fails or `is_over`, asked before each.</summary>
		void retry_all(time_point now, const std::function<bool()>& is_over);
		/// <summary>Writes what waits for the block file now, whatever is due.</summary>
		void write_file(time_point now);

		[[nodiscard]] bool is_blocked(std::string_view account) const;
		/// <summary>Whether a blocked account's unsaved character has this name.</summary>
		[[nodiscard]] bool blocks_character(std::string_view character) const;
		[[nodiscard]] bool is_down() const { return m_health.is_down(); }
		[[nodiscard]] bool probe_now(time_point now) { return m_health.probe_now(now); }
		[[nodiscard]] entry_closed entry_state() const;
		/// <summary>entry_state with a capped security line when it is closed; `request` names the refused request.</summary>
		[[nodiscard]] bool refuses_entry(std::string_view request, std::string_view account);
		/// <summary>refuses_entry, and from the first failed probe on: a write of the login side would only wait for the lock again.</summary>
		[[nodiscard]] bool refuses_login_write(std::string_view request, std::string_view account);
		/// <summary>is_blocked with a capped security line when it is.</summary>
		[[nodiscard]] bool refuses_blocked(std::string_view request, std::string_view account);

		/// <summary>The parked sessions, for a config clamp.</summary>
		void for_each_parked(const std::function<void(CClient&)>& visit);
		/// <summary>The blocked accounts in order of name.</summary>
		[[nodiscard]] std::vector<blocked_info> list() const;

		/// <summary>Drops the parked data of the account and unblocks it with its stored rows; false when it is not blocked.</summary>
		bool accept(std::string_view account);
		/// <summary>accept for a name as the operator types it (typed_name, in any letter case).</summary>
		bool accept_typed(std::string_view name);
		/// <summary>accept for every block without data in memory; nullopt while the database is down, where it is refused.</summary>
		std::optional<std::size_t> accept_all();
		/// <summary>Clears the unknown slots of the file and keeps the blocks; a file that could not be read is read again first. False when nothing is unknown, it still cannot be read, or the disk refused.</summary>
		bool discard_bad();
		[[nodiscard]] bool has_unknown() const { return m_file.has_unknown(); }

	private:
		struct blocked_account
		{
			block_record block; // the one in the file
			std::vector<block_record> others; // of other characters: only a file put back while the server runs brings two together
			std::unique_ptr<CClient> session; // null when only the file knew it
			time_point parked_at{};
			bool at_stop = false; // blocked by the stop alone: lifted without a log line
		};

		[[nodiscard]] block_record record_of(const CClient& client, hb::server::db::save_result result) const;
		void log_refusal(std::string_view request, std::string_view why, std::string_view account);
		/// <summary>Takes a file that could not be read at the start, now that it can be; its blocks join those in memory.</summary>
		[[nodiscard]] bool read_again();
		/// <summary>Blocks the account for this character too. Returns its entry.</summary>
		blocked_account& add_block(const block_record& block);
		/// <summary>This character's rows are whole again: its block goes, and the account is unblocked when it was the only one.</summary>
		void lift(const std::string& key, std::string_view character);
		void unblock(const std::string& key);
		void retry(const std::string& key, time_point now);
		void tick_file(time_point now);
		void tick_log(time_point now);
		[[nodiscard]] std::vector<block_record> records() const;

		save_function m_save;
		hb::server::db::player_health m_health;
		hb::server::db::storage_failure_count m_storage_failures;
		retry_queue m_retries;
		block_file m_file;
		std::map<std::string, blocked_account> m_blocked;
		std::unordered_map<std::string, std::int64_t> m_last_saved;
		std::filesystem::path m_path;
		bool m_open = false; // a refused start writes nothing
		time_point m_next_file_check{};
		time_point m_next_file_try{};
		time_point m_removals_since{};
		bool m_removals_wait = false;
		time_point m_next_stop_removal{};
		time_point m_next_reminder{};
		time_point m_next_crowd_line{};
		bool m_reminding = false;
		hb::server::refusal_log_limiter m_refusal_log;
		hb::server::refusal_log_limiter m_retry_log;
	};

} // namespace hb::server::unsaved
