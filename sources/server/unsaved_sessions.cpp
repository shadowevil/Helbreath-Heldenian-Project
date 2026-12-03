#include "unsaved_sessions.h"

#include "client.h"
#include "log.h"
#include "server_log_channels.h"

#include <algorithm>
#include <cctype>
#include <format>
#include <utility>

namespace hb::server::unsaved
{
	using hb::log_channel;
	using hb::server::db::save_result;

	namespace unsaved_sessions_detail
	{
		/// <summary>The key of every list here: the account in lowercase.</summary>
		static std::string account_key(std::string_view account)
		{
			std::string key(account);
			for (char& letter : key)
			{
				letter = static_cast<char>(std::tolower(static_cast<unsigned char>(letter)));
			}
			return key;
		}

		static std::int64_t wall_clock_seconds()
		{
			return std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count();
		}

		static retry_queue::kind queue_of(save_result result)
		{
			return result == save_result::own_data ? retry_queue::kind::own_data : retry_queue::kind::database;
		}

		static bool is_same_character(const block_record& block, std::string_view character)
		{
			return account_key(block.character) == account_key(character);
		}

		static bool holds_character(const std::vector<block_record>& blocks, std::string_view character)
		{
			return std::any_of(blocks.begin(), blocks.end(), [&](const block_record& block) { return is_same_character(block, character); });
		}

		static std::string describe(const block_record& block)
		{
			return std::format("{} (character '{}' level {}, {})", block_id(block), escape_log_text(block.character), block.level,
				block_kind_name(block.kind));
		}
	} // namespace unsaved_sessions_detail

	using namespace unsaved_sessions_detail;

	std::string block_time(std::int64_t seconds)
	{
		// A time the calendar cannot hold comes only from a forged record
		constexpr std::int64_t last_second = 253402300799; // 9999-12-31T23:59:59
		const std::chrono::sys_seconds time{std::chrono::seconds(std::clamp(seconds, std::int64_t{0}, last_second))};
		const auto day = std::chrono::floor<std::chrono::days>(time);
		const std::chrono::year_month_day date(day);
		const std::chrono::hh_mm_ss clock(time - day);
		return std::format("{:04}-{:02}-{:02}T{:02}:{:02}:{:02}Z", static_cast<int>(date.year()), static_cast<unsigned>(date.month()),
			static_cast<unsigned>(date.day()), clock.hours().count(), clock.minutes().count(), clock.seconds().count());
	}

	std::string_view block_kind_name(block_kind kind)
	{
		return kind == block_kind::own_data ? "own data" : "database";
	}

	std::string typed_name(std::string_view account)
	{
		std::string name;
		for (const char letter : escape_log_text(account))
		{
			name += letter == ' ' ? std::string("\\x20") : std::string(1, letter);
		}
		return name;
	}

	std::string other_names(const blocked_info& info)
	{
		std::string names;
		for (const block_record& other : info.others)
		{
			names += std::format("{}'{}'", names.empty() ? "" : ", ", escape_log_text(other.character));
		}
		return names;
	}

	std::string block_id(const block_record& block)
	{
		return typed_name(block.account) + ":" + block_time(block.last_saved);
	}

	unsaved_sessions::unsaved_sessions(save_function save, hb::server::db::player_health::probe_function probe)
		: m_save(std::move(save)), m_health(std::move(probe))
	{
	}

	unsaved_sessions::~unsaved_sessions() = default;

	bool unsaved_sessions::open(const std::filesystem::path& path, const start_options& options, std::size_t account_count)
	{
		m_path = path;
		m_file.read(path);
		for (const block_record& block : m_file.loaded())
		{
			m_blocked[block.account].block = block;
			hb::logger::error("unsaved: blocked from the last run: {}", describe(block));
		}

		bool matched = true;
		if (options.discard_bad && !m_file.has_unknown())
		{
			hb::logger::error("unsaved: --discard-bad-blocks finds nothing unknown in {}; the start is refused, take the option out", path.generic_string());
			matched = false;
		}
		else if (options.discard_bad && m_file.is_unreadable())
		{
			hb::logger::error("unsaved: {} cannot be read, so --discard-bad-blocks would lose what it holds; the start is refused, clear the cause and start again", path.generic_string());
			matched = false;
		}
		if (!options.accept.empty() && !options.discard_bad && m_file.is_damaged())
		{
			hb::logger::error("unsaved: {} is damaged ({}), so --accept-unsaved could not be kept; the start is refused, it needs --discard-bad-blocks too", path.generic_string(), m_file.damage());
			matched = false;
		}
		std::vector<std::string> accepted;
		for (const std::string& option : options.accept)
		{
			const auto block = std::find_if(m_blocked.begin(), m_blocked.end(), [&](const auto& entry) { return account_key(block_id(entry.second.block)) == account_key(option); });
			if (block == m_blocked.end())
			{
				hb::logger::error("unsaved: --accept-unsaved {} matches no block; the start is refused, take the option out", escape_log_text(option));
				matched = false;
				continue;
			}
			accepted.push_back(block->first);
		}
		if (!matched)
		{
			return false;
		}

		if (m_file.is_missing())
		{
			if (account_count > 0)
			{
				hb::logger::error("unsaved: {} is missing although there are {} accounts; blocks may have been lost with it", path.generic_string(), account_count);
			}
			else
			{
				hb::logger::log("unsaved: {} does not exist yet, it is created", path.generic_string());
			}
		}
		m_open = true;
		if (!options.discard_bad)
		{
			m_file.prepare(); // a refusal is logged, and tried again with the next write
		}
		else
		{
			// The rebuild writes everything, so nothing is repaired before it: if it fails, the refused start has changed nothing
			hb::logger::warn<log_channel::security>("unsaved: --discard-bad-blocks");
			if (!discard_bad())
			{
				m_open = false;
				return false;
			}
		}
		for (const std::string& account : accepted)
		{
			accept(account);
		}
		if (m_file.has_removals())
		{
			m_file.write_removals();
		}
		if (m_file.has_unknown())
		{
			hb::logger::error("unsaved: {} cannot be read whole ({}): an account in it may be blocked, so nobody is admitted. Clear the cause (a backup or virus scanner that holds the file, the disk) and restart first; only if it stays, use `unsaved discard-bad confirm` on the console or start once with --discard-bad-blocks",
				path.generic_string(), m_file.damage().empty() ? std::format("{} unknown slot(s)", m_file.unknown_slots()) : m_file.damage());
		}
		return true;
	}

	void unsaved_sessions::before_save(std::string_view account, time_point now)
	{
		if (m_file.is_waiting_for_other(account_key(account)) && now >= m_next_file_try)
		{
			write_file(now);
		}
	}

	void unsaved_sessions::note_write(std::string_view account, save_result result, hb::server::db::player_db& db, time_point now)
	{
		const hb::server::db::player_failure failure = db.failure();
		const std::string key = account_key(account);
		absorb_writes(db, account, now);
		if (result == save_result::saved)
		{
			m_storage_failures.note_commit(key);
		}
		else if (result == save_result::database && hb::server::db::is_storage_failure(failure))
		{
			m_storage_failures.note_failure(key, now);
		}
	}

	void unsaved_sessions::note_saved(const CClient& client)
	{
		const std::string key = account_key(client.m_account_name);
		m_last_saved[key] = wall_clock_seconds();
		lift(key, client.m_char_name);
	}

	void unsaved_sessions::note_loaded(std::string_view account)
	{
		m_last_saved[account_key(account)] = wall_clock_seconds();
	}

	void unsaved_sessions::note_gone(std::string_view account)
	{
		m_last_saved.erase(account_key(account));
	}

	void unsaved_sessions::absorb_writes(hb::server::db::player_db& db, std::string_view account, time_point now)
	{
		const hb::server::db::write_outcome outcome = db.take_write_outcome();
		if (outcome.committed)
		{
			m_health.note_commit(now);
		}
		if (outcome.failed)
		{
			const std::string reason = db.last_error(); // copied: the probe overwrites it
			m_health.note_failure(account, reason, db.failure().code, now);
		}
	}

	block_record unsaved_sessions::record_of(const CClient& client, save_result result) const
	{
		block_record block;
		block.account = account_key(client.m_account_name);
		block.character = client.m_char_name;
		block.level = client.m_level;
		const auto saved = m_last_saved.find(block.account);
		block.last_saved = saved != m_last_saved.end() ? saved->second : wall_clock_seconds();
		block.kind = result == save_result::own_data ? block_kind::own_data : block_kind::database;
		return block;
	}

	void unsaved_sessions::park(std::unique_ptr<CClient> session, save_result result, time_point now)
	{
		const block_record block = record_of(*session, result);
		hb::logger::error("unsaved: parked, its last save failed: {}", describe(block));
		blocked_account& entry = add_block(block);
		if (entry.session)
		{
			// An account has one session and a blocked one cannot enter, so this is a fault; the newer data wins
			hb::logger::error("unsaved: the parked data of account '{}' is replaced", escape_log_text(block.account));
		}
		entry.session = std::move(session);
		entry.parked_at = now;
		m_retries.add(block.account, queue_of(result), now);
		if (!m_reminding)
		{
			m_reminding = true;
			m_next_reminder = now + reminder_interval;
			m_next_crowd_line = now;
		}
	}

	void unsaved_sessions::block_at_stop(const CClient& client)
	{
		const bool is_new = !is_blocked(client.m_account_name);
		add_block(record_of(client, save_result::skipped)).at_stop = is_new;
	}

	void unsaved_sessions::note_stop_failure(const CClient& client, save_result result)
	{
		const auto entry = m_blocked.find(account_key(client.m_account_name));
		if (entry == m_blocked.end())
		{
			return;
		}
		const block_kind kind = record_of(client, result).kind;
		if (is_same_character(entry->second.block, client.m_char_name))
		{
			entry->second.block.kind = kind;
		}
		for (block_record& other : entry->second.others)
		{
			if (is_same_character(other, client.m_char_name))
			{
				other.kind = kind;
			}
		}
	}

	void unsaved_sessions::write_stop_removals(time_point now)
	{
		if (!m_open || now < m_next_stop_removal)
		{
			return;
		}
		m_next_stop_removal = now + (m_file.write_removals() ? std::chrono::milliseconds(stop_removal_interval) : std::chrono::milliseconds(file_retry_delay));
	}

	void unsaved_sessions::finish_file(time_point now)
	{
		write_file(now);
		if (m_open)
		{
			m_file.flush_removals();
		}
	}

	unsaved_sessions::blocked_account& unsaved_sessions::add_block(const block_record& block)
	{
		blocked_account& entry = m_blocked[block.account];
		if (entry.block.account.empty() || is_same_character(entry.block, block.character))
		{
			entry.block = block;
			m_file.block(block);
			return entry;
		}
		// The block of a file put back while the account was online stands for rows this character's save does not touch
		hb::logger::error("unsaved: character '{}' is not saved, and the account stays blocked for another character too: {}", escape_log_text(block.character), describe(entry.block));
		std::erase_if(entry.others, [&](const block_record& other) { return is_same_character(other, block.character); });
		entry.others.push_back(block);
		return entry;
	}

	void unsaved_sessions::lift(const std::string& key, std::string_view character)
	{
		const auto found = m_blocked.find(key);
		if (found == m_blocked.end())
		{
			return;
		}
		blocked_account& entry = found->second;
		const std::size_t removed = std::erase_if(entry.others, [&](const block_record& other) { return is_same_character(other, character); });
		if (!is_same_character(entry.block, character))
		{
			if (removed > 0)
			{
				hb::logger::error("unsaved: character '{}' is saved, and the account stays blocked for another one: {}", escape_log_text(character), describe(entry.block));
			}
			return;
		}
		if (entry.others.empty())
		{
			if (!entry.at_stop)
			{
				hb::logger::log("unsaved: saved and unblocked: {}", describe(entry.block));
			}
			unblock(key);
			return;
		}
		hb::logger::log("unsaved: saved: {}", describe(entry.block));
		entry.block = entry.others.back();
		entry.others.pop_back();
		m_file.block(entry.block);
		hb::logger::error("unsaved: the account stays blocked for another character: {}", describe(entry.block));
	}

	void unsaved_sessions::unblock(const std::string& key)
	{
		m_retries.remove(key);
		m_file.unblock(key);
		m_blocked.erase(key);
	}

	void unsaved_sessions::retry(const std::string& key, time_point now)
	{
		const auto entry = m_blocked.find(key);
		if (entry == m_blocked.end() || !entry->second.session)
		{
			m_retries.remove(key);
			return;
		}
		// Out of the map: a save that works unblocks the account, which erases the entry
		std::unique_ptr<CClient> session = std::move(entry->second.session);
		const time_point parked_at = entry->second.parked_at;
		const block_record block = is_same_character(entry->second.block, session->m_char_name) ? entry->second.block : record_of(*session, save_result::skipped);
		const bool from_database = m_retries.holds(key, retry_queue::kind::database);
		const save_result result = m_save(*session);

		if (result == save_result::saved)
		{
			lift(key, session->m_char_name);
			m_retries.remove(key);
			m_last_saved.erase(key);
			if (from_database)
			{
				m_retries.note_database_success(now);
			}
			hb::logger::log("unsaved: {} is saved after {} s", describe(block), std::chrono::duration_cast<std::chrono::seconds>(now - parked_at).count());
			return;
		}

		m_blocked[key].session = std::move(session);
		if (from_database)
		{
			m_retries.note_database_failure(now);
		}
		if (result == save_result::skipped)
		{
			return;
		}
		m_retries.add(key, queue_of(result), now);
		const hb::server::refusal_log_limiter::verdict logged = m_retry_log.note(now);
		if (logged.suppressed > 0)
		{
			hb::logger::warn("unsaved: {} further failed retries not logged", logged.suppressed);
		}
		if (logged.log)
		{
			hb::logger::warn("unsaved: the retry failed: {}", describe(block));
		}
	}

	void unsaved_sessions::tick(hb::server::db::player_db* db, time_point now)
	{
		if (db != nullptr)
		{
			absorb_writes(*db, {}, now);
			m_health.tick(now);
		}
		m_storage_failures.tick(now);
		if (!m_health.is_down())
		{
			if (const std::optional<std::string> account = m_retries.next(now))
			{
				retry(*account, now);
			}
		}
		tick_file(now);
		tick_log(now);
	}

	void unsaved_sessions::retry_all(time_point now, const std::function<bool()>& is_over)
	{
		std::vector<std::string> parked;
		for (const auto& [key, entry] : m_blocked)
		{
			if (entry.session)
			{
				parked.push_back(key);
			}
		}
		for (const std::string& key : parked)
		{
			if (m_health.is_down() || is_over())
			{
				return;
			}
			retry(key, now);
		}
	}

	void unsaved_sessions::write_file(time_point now)
	{
		if (!m_open)
		{
			return;
		}
		m_file.restore_if_gone();
		if (m_file.needs_flush() && !m_file.flush() && m_file.write_failed())
		{
			m_next_file_try = now + file_retry_delay;
			return;
		}
		m_file.write_removals();
	}

	void unsaved_sessions::tick_file(time_point now)
	{
		if (!m_open)
		{
			return;
		}
		if (now >= m_next_file_check)
		{
			m_next_file_check = now + file_retry_delay;
			m_file.restore_if_gone();
		}
		if (m_file.needs_flush() && now >= m_next_file_try && !m_file.flush() && m_file.write_failed())
		{
			m_next_file_try = now + file_retry_delay;
		}
		if (!m_file.has_removals())
		{
			m_removals_wait = false;
			return;
		}
		if (!m_removals_wait)
		{
			m_removals_wait = true;
			m_removals_since = now;
		}
		else if (now - m_removals_since >= removal_delay)
		{
			m_file.write_removals();
			m_removals_since = now;
		}
	}

	void unsaved_sessions::tick_log(time_point now)
	{
		if (!m_reminding)
		{
			return;
		}
		const auto parked = static_cast<std::size_t>(std::count_if(m_blocked.begin(), m_blocked.end(), [](const auto& entry) { return entry.second.session != nullptr; }));
		if (parked == 0)
		{
			m_reminding = false;
			return;
		}
		if (now >= m_next_reminder)
		{
			m_next_reminder = now + reminder_interval;
			hb::logger::error("unsaved: {} session(s) are still parked, their accounts cannot enter", parked);
		}
		if (parked > crowd_size && now >= m_next_crowd_line)
		{
			m_next_crowd_line = now + crowd_interval;
			hb::logger::error("unsaved: {} sessions are parked", parked);
		}
	}

	bool unsaved_sessions::is_blocked(std::string_view account) const
	{
		return m_blocked.contains(account_key(account));
	}

	bool unsaved_sessions::blocks_character(std::string_view character) const
	{
		const std::string key = account_key(character);
		return std::any_of(m_blocked.begin(), m_blocked.end(), [&](const auto& entry) {
			return is_same_character(entry.second.block, key) || holds_character(entry.second.others, key);
		});
	}

	entry_closed unsaved_sessions::entry_state() const
	{
		if (m_file.has_unknown())
		{
			return entry_closed::unknown_blocks;
		}
		if (m_health.refuses_entry())
		{
			return entry_closed::database_down;
		}
		return m_storage_failures.is_closed() ? entry_closed::storage_failures : entry_closed::open;
	}

	bool unsaved_sessions::refuses_entry(std::string_view request, std::string_view account)
	{
		std::string_view why;
		switch (entry_state())
		{
		case entry_closed::open: return false;
		case entry_closed::database_down: why = "the player database is down"; break;
		case entry_closed::storage_failures: why = "saves fail on storage"; break;
		case entry_closed::unknown_blocks: why = "the block file has unknown slots"; break;
		}
		log_refusal(request, why, account);
		return true;
	}

	bool unsaved_sessions::refuses_login_write(std::string_view request, std::string_view account)
	{
		if (entry_state() == entry_closed::open && m_health.is_down())
		{
			log_refusal(request, "the player database is down", account);
			return true;
		}
		return refuses_entry(request, account);
	}

	void unsaved_sessions::log_refusal(std::string_view request, std::string_view why, std::string_view account)
	{
		const hb::server::refusal_log_limiter::verdict logged = m_refusal_log.note(std::chrono::steady_clock::now());
		if (logged.suppressed > 0)
		{
			hb::logger::warn<log_channel::security>("unsaved: {} further refusal(s) not logged", logged.suppressed);
		}
		if (logged.log)
		{
			hb::logger::warn<log_channel::security>("{} refused, {}: account '{}'", request, why, escape_log_text(account));
		}
	}

	bool unsaved_sessions::refuses_blocked(std::string_view request, std::string_view account)
	{
		if (!is_blocked(account))
		{
			return false;
		}
		log_refusal(request, "its last save failed and its rows are old", account);
		return true;
	}

	void unsaved_sessions::for_each_parked(const std::function<void(CClient&)>& visit)
	{
		for (const auto& [key, entry] : m_blocked)
		{
			if (entry.session)
			{
				visit(*entry.session);
			}
		}
	}

	std::vector<blocked_info> unsaved_sessions::list() const
	{
		std::vector<blocked_info> blocks;
		for (const auto& [key, entry] : m_blocked)
		{
			blocks.push_back({entry.block, entry.others, entry.session != nullptr,
				entry.session ? std::string(entry.session->m_char_name) : std::string(), m_file.is_on_disk(key)});
		}
		return blocks;
	}

	std::vector<block_record> unsaved_sessions::records() const
	{
		std::vector<block_record> blocks;
		for (const auto& [key, entry] : m_blocked)
		{
			blocks.push_back(entry.block);
		}
		return blocks;
	}

	bool unsaved_sessions::accept(std::string_view account)
	{
		const std::string key = account_key(account);
		const auto entry = m_blocked.find(key);
		if (entry == m_blocked.end())
		{
			return false;
		}
		hb::logger::warn<log_channel::security>("unsaved: accepted with its stored rows, {}: {}",
			entry->second.session ? "its unsaved data is dropped" : "no data of it was in memory", describe(entry->second.block));
		for (const block_record& other : entry->second.others)
		{
			hb::logger::warn<log_channel::security>("unsaved: that also accepts the old rows of another character of the account: {}", describe(other));
		}
		const bool parked = entry->second.session != nullptr;
		unblock(key);
		if (parked)
		{
			m_last_saved.erase(key); // an online session keeps its own
		}
		m_storage_failures.forget(key);
		if (m_file.is_damaged())
		{
			hb::logger::warn("unsaved: the damaged block file cannot be written, so '{}' is blocked again at the next start unless discard-bad comes first", typed_name(key));
		}
		return true;
	}

	bool unsaved_sessions::accept_typed(std::string_view name)
	{
		const auto entry = std::find_if(m_blocked.begin(), m_blocked.end(),
			[&](const auto& blocked) { return account_key(typed_name(blocked.first)) == account_key(name); });
		// copied: accept erases the entry the key is in
		return entry != m_blocked.end() && accept(std::string(entry->first));
	}

	std::optional<std::size_t> unsaved_sessions::accept_all()
	{
		if (m_health.is_down())
		{
			return std::nullopt;
		}
		std::vector<std::string> accepted;
		for (const auto& [key, entry] : m_blocked)
		{
			if (!entry.session)
			{
				accepted.push_back(key);
			}
		}
		for (const std::string& key : accepted)
		{
			accept(key);
		}
		return accepted.size();
	}

	bool unsaved_sessions::read_again()
	{
		block_file again;
		again.read(m_path);
		if (again.is_unreadable() || again.is_missing())
		{
			hb::logger::error("unsaved: {} still cannot be read, and what it holds may be whole, so it is not discarded; clear the cause first", m_path.generic_string());
			return false;
		}
		const std::vector<block_record> loaded = again.loaded();
		for (const block_record& block : loaded)
		{
			const auto [entry, is_new] = m_blocked.try_emplace(block.account);
			blocked_account& blocked = entry->second;
			if (!is_new && (is_same_character(blocked.block, block.character) || holds_character(blocked.others, block.character)))
			{
				continue; // what is in memory is newer
			}
			if (!is_new)
			{
				blocked.others.push_back(blocked.block);
			}
			blocked.block = block;
			hb::logger::error("unsaved: blocked from the last run: {}{}", describe(block), is_new ? "" : "; another character of the account stays blocked too");
		}
		m_file = std::move(again);
		m_file.prepare();
		for (const auto& [key, entry] : m_blocked)
		{
			const bool is_in_file = std::any_of(loaded.begin(), loaded.end(),
				[&](const block_record& block) { return block.account == key && is_same_character(block, entry.block.character); });
			if (!is_in_file)
			{
				m_file.block(entry.block);
			}
		}
		return true;
	}

	bool unsaved_sessions::discard_bad()
	{
		if (!m_file.has_unknown())
		{
			return false;
		}
		m_file.restore_if_gone(); // also notices a file that was put back
		if (m_file.is_missing())
		{
			hb::logger::error("unsaved: {} is gone and held something unknown, so there is nothing to discard. Put it back and try again; with no copy only a restart opens entry, and it loses the blocks that are only in memory", m_path.generic_string());
			return false;
		}
		if (m_file.is_unreadable() && !read_again())
		{
			return false;
		}
		if (!m_file.has_unknown())
		{
			hb::logger::warn<log_channel::security>("unsaved: the block file can be read again and holds nothing unknown; nothing is discarded");
			return true;
		}
		if (!m_file.rebuild(records()))
		{
			return false;
		}
		hb::logger::warn<log_channel::security>("unsaved: the unknown slots of the block file are discarded, {} block(s) kept", m_blocked.size());
		return true;
	}

} // namespace hb::server::unsaved
