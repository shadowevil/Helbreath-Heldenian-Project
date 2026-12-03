#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <map>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace hb::server::unsaved
{
	/// <summary>Why an account's last save failed.</summary>
	enum class block_kind : std::uint8_t
	{
		database = 1,
		own_data = 2,
	};

	/// <summary>One account whose rows are older than what its player had; it may not be loaded (HH-0505).</summary>
	struct block_record
	{
		std::string account; // lowercase
		std::string character;
		std::int32_t level = 0;
		std::int64_t last_saved = 0; // seconds since 1970 UTC
		block_kind kind = block_kind::database;

		bool operator==(const block_record&) const = default;
	};

	inline constexpr std::size_t block_record_size = 128;
	inline constexpr std::uint32_t block_slots = 8192;
	inline constexpr std::size_t block_header_size = 4096;
	inline constexpr std::size_t block_region_size = block_slots * block_record_size;
	inline constexpr std::size_t block_file_size = block_header_size + 2 * block_region_size;

	using record_bytes = std::array<std::uint8_t, block_record_size>;

	/// <summary>One copy of a slot as read: an account, empty, or unusable.</summary>
	struct record_copy
	{
		enum class state
		{
			blocked,
			empty,
			bad,
		};

		state what = state::bad;
		block_record block;
	};

	/// <summary>The bytes of a slot's record; nullptr is the empty record. Never all zero, so a hole in the file is bad and not empty.</summary>
	[[nodiscard]] record_bytes encode_record(std::uint32_t slot, const block_record* block);
	[[nodiscard]] record_copy decode_record(std::uint32_t slot, std::span<const std::uint8_t, block_record_size> bytes);
	/// <summary>Where a slot's copy is in the file; region 0 or 1.</summary>
	[[nodiscard]] constexpr std::size_t record_offset(int region, std::uint32_t slot)
	{
		return block_header_size + static_cast<std::size_t>(region) * block_region_size + std::size_t{slot} * block_record_size;
	}

	/// <summary>The file that carries the blocked accounts across a restart: each block twice, half a file apart (.claude/design/plans/hh-0505-failed-save/block-file.md).</summary>
	/// <tags>failed save, block file, restart</tags>
	/// <remarks>Game thread only. Knows nothing of the game: block() and unblock() queue, flush() and write_removals() write.</remarks>
	class block_file
	{
	public:
		/// <summary>Reads the file and writes nothing. A missing file has no blocks.</summary>
		void read(const std::filesystem::path& path);
		/// <summary>After read(): creates a missing file and rewrites the slots of known meaning whose copies differ. False (logged) when the disk refused; the blocks then wait.</summary>
		bool prepare();

		[[nodiscard]] bool is_missing() const { return m_missing; }
		/// <summary>The file holds something that may be a block and cannot be read: nobody may enter.</summary>
		[[nodiscard]] bool has_unknown() const { return m_damaged || m_unknown != 0; }
		[[nodiscard]] std::size_t unknown_slots() const { return m_unknown; }
		/// <summary>What is wrong with the file as a whole, empty when nothing is.</summary>
		[[nodiscard]] const std::string& damage() const { return m_damage; }
		/// <summary>The blocks read() found, one per account, the newest.</summary>
		[[nodiscard]] const std::vector<block_record>& loaded() const { return m_loaded; }

		void block(const block_record& block);
		void unblock(std::string_view account);

		/// <summary>A block is not on disk yet, other than one of this account.</summary>
		[[nodiscard]] bool is_waiting_for_other(std::string_view account) const;
		[[nodiscard]] bool is_waiting() const { return !m_waiting.empty() || !m_unplaced.empty(); }
		/// <summary>flush() has something to do: a block to write, or a slot to free for a block that has none.</summary>
		[[nodiscard]] bool needs_flush() const { return !m_waiting.empty() || (!m_unplaced.empty() && (!m_leaving.empty() || !m_cleared.empty())); }
		/// <summary>The last flush() failed on the disk, not for want of a slot.</summary>
		[[nodiscard]] bool write_failed() const { return m_write_failed; }
		/// <summary>The file could not be read, or was put back after it was missing: what it holds may be whole.</summary>
		[[nodiscard]] bool is_unreadable() const { return m_unreadable; }
		/// <summary>The file is damaged as a whole, so nothing is written to it before a rebuild.</summary>
		[[nodiscard]] bool is_damaged() const { return m_damaged; }
		[[nodiscard]] bool has_removals() const { return !m_leaving.empty(); }
		[[nodiscard]] bool is_on_disk(std::string_view account) const { return m_on_disk.contains(std::string(account)); }

		/// <summary>Writes the waiting blocks and removals: region 1, flush, region 2, flush. False (logged) when any block is still not on disk.</summary>
		bool flush();
		/// <summary>Writes the removals without a flush: a late one leaves an account blocked, which is safe.</summary>
		bool write_removals();
		/// <summary>Writes the removals and puts them on the disk, those of earlier write_removals() calls too.</summary>
		bool flush_removals();
		/// <summary>Writes the file again from memory when it was deleted under the server; false when it is gone and could not be written, or was put back meanwhile.</summary>
		bool restore_if_gone();
		/// <summary>Replaces the file by one that holds these blocks and nothing unknown; the old file is kept as accounts.bad.unsaved, or nothing is replaced.</summary>
		bool rebuild(const std::vector<block_record>& blocks);

		/// <summary>How many times flush() reached the disk, for the log and the tests.</summary>
		[[nodiscard]] std::uint64_t batches_written() const { return m_batches; }

	private:
		using slot_writes = std::vector<std::pair<std::uint32_t, record_bytes>>;

		enum class slot_state : std::uint8_t
		{
			free,
			used,
			leaving, // its removal is not written yet
			cleared, // removal written, not flushed
			untouchable, // unknown, or two accounts in one slot that found no second one
		};

		void reset();
		void read_slot(std::uint32_t slot, const record_copy& first, const record_copy& second);
		[[nodiscard]] block_record* find_loaded(const std::string& account);
		void add_loaded(const block_record& block);
		void keep_loaded(std::uint32_t slot, const block_record& block);
		void separate_shared_slots();
		[[nodiscard]] std::optional<std::uint32_t> take_free_slot();
		void release_cleared_slots();
		[[nodiscard]] slot_writes removal_writes() const;
		bool write_both_regions(const slot_writes& writes, bool flushed);
		void note_put_back();
		bool write_new_file(const std::vector<block_record>& blocks);
		void take_written(const std::vector<block_record>& blocks);

		std::filesystem::path m_path;
		bool m_missing = true;
		bool m_damaged = false;
		std::string m_damage;
		std::size_t m_unknown = 0;
		std::vector<slot_state> m_slots;
		std::uint32_t m_next_free = 0;
		std::map<std::string, std::uint32_t> m_slot_of;
		std::map<std::string, block_record> m_waiting;
		std::map<std::string, block_record> m_unplaced; // waiting too, but the file has no slot for them
		std::map<std::string, block_record> m_on_disk;
		bool m_unreadable = false;
		bool m_write_failed = false;
		std::set<std::uint32_t> m_leaving;
		std::set<std::uint32_t> m_cleared;
		std::vector<block_record> m_loaded;
		std::map<std::string, std::size_t> m_loaded_at; // the account's place in m_loaded
		slot_writes m_repairs; // slots of known meaning whose copies differ
		std::vector<std::pair<std::uint32_t, block_record>> m_shared; // a slot with two accounts, and the second of them
		std::uint64_t m_batches = 0;
	};

} // namespace hb::server::unsaved
