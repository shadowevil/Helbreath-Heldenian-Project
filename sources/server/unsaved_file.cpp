#include "unsaved_file.h"

#include "log.h"
#include "refusal_log.h"

#include <algorithm>
#include <array>
#include <cstdio>
#include <format>
#include <fstream>
#include <iterator>
#include <memory>
#include <system_error>

// The standard library cannot put a file on the disk: each platform's C runtime has its own call (HH-0505).
#ifdef _WIN32
#include <io.h>
#else
#include <fcntl.h>
#include <unistd.h>
#endif

namespace hb::server::unsaved
{
	namespace unsaved_file_detail
	{
		constexpr std::uint64_t header_magic = 0x31304B4C42534248ull;  // "HBSBLK01"
		constexpr std::uint32_t blocked_magic = 0x4B434C42u;           // "BLCK"
		constexpr std::uint32_t empty_magic = 0x59545045u;             // "EPTY"
		constexpr std::size_t name_field = 16;
		constexpr std::size_t checksum_at = block_record_size - sizeof(std::uint64_t);

		// A record: magic, slot, level, kind, account, character, time, zeros, checksum.
		constexpr std::size_t slot_at = 4;
		constexpr std::size_t level_at = 8;
		constexpr std::size_t kind_at = 12;
		constexpr std::size_t account_at = 16;
		constexpr std::size_t character_at = account_at + name_field;
		constexpr std::size_t time_at = character_at + name_field;

		static_assert(block_header_size % 4096 == 0 && block_region_size % 4096 == 0 && 512 % block_record_size == 0);

		template <typename number>
		static void put(std::span<std::uint8_t> bytes, std::size_t at, number value)
		{
			auto bits = static_cast<std::uint64_t>(value);
			for (std::size_t i = 0; i < sizeof(number); ++i)
			{
				bytes[at + i] = static_cast<std::uint8_t>(bits >> (8 * i));
			}
		}

		template <typename number>
		static number get(std::span<const std::uint8_t> bytes, std::size_t at)
		{
			std::uint64_t bits = 0;
			for (std::size_t i = 0; i < sizeof(number); ++i)
			{
				bits |= std::uint64_t{bytes[at + i]} << (8 * i);
			}
			return static_cast<number>(bits);
		}

		/// <summary>FNV-1a, 64 bits.</summary>
		static std::uint64_t checksum(std::span<const std::uint8_t> bytes)
		{
			std::uint64_t sum = 0xcbf29ce484222325ull;
			for (const std::uint8_t byte : bytes)
			{
				sum = (sum ^ byte) * 0x100000001b3ull;
			}
			return sum;
		}

		/// <summary>A stored name fits its field with a zero left. Not the rule for new names: an older name must stay blocked too.</summary>
		static bool is_storable_name(std::string_view name)
		{
			return !name.empty() && name.size() < name_field && name.find('\0') == std::string_view::npos;
		}

		static void put_name(std::span<std::uint8_t> bytes, std::size_t at, std::string_view name)
		{
			for (std::size_t i = 0; i < name.size(); ++i)
			{
				bytes[at + i] = static_cast<std::uint8_t>(name[i]);
			}
		}

		/// <summary>The name in the field, empty when it is not one put_name wrote.</summary>
		static std::string get_name(std::span<const std::uint8_t> bytes, std::size_t at)
		{
			const auto field = bytes.subspan(at, name_field);
			const auto end = std::find(field.begin(), field.end(), std::uint8_t{0});
			if (!std::all_of(end, field.end(), [](std::uint8_t byte) { return byte == 0; }))
			{
				return {};
			}
			std::string name(field.begin(), end);
			return is_storable_name(name) ? name : std::string();
		}

		static std::vector<std::uint8_t> encode_header()
		{
			std::vector<std::uint8_t> header(block_header_size, 0);
			put(header, 0, header_magic);
			put(header, 8, block_slots);
			put(header, 12, static_cast<std::uint32_t>(block_record_size));
			put(header, 16, checksum(std::span(header).first(16)));
			return header;
		}

		/// <summary>A whole file: these blocks in the first slots of both regions, the rest empty.</summary>
		static std::vector<std::uint8_t> encode_file(const std::vector<block_record>& blocks)
		{
			std::vector<std::uint8_t> bytes = encode_header();
			bytes.reserve(block_file_size);
			for (int region = 0; region < 2; ++region)
			{
				for (std::uint32_t slot = 0; slot < block_slots; ++slot)
				{
					const record_bytes record = encode_record(slot, slot < blocks.size() ? &blocks[slot] : nullptr);
					bytes.insert(bytes.end(), record.begin(), record.end());
				}
			}
			return bytes;
		}

		struct file_closer
		{
			void operator()(std::FILE* file) const { std::fclose(file); }
		};
		using file_handle = std::unique_ptr<std::FILE, file_closer>;

		enum class open_mode
		{
			existing,
			replace,
			exclusive, // fails when the name is taken
		};

		static file_handle open_to_write(const std::filesystem::path& path, open_mode mode)
		{
#ifdef _WIN32
			const std::array modes{L"r+b", L"wb", L"wbx"};
			return file_handle(_wfopen(path.c_str(), modes[static_cast<std::size_t>(mode)]));
#else
			const std::array modes{"r+b", "wb", "wbx"};
			return file_handle(std::fopen(path.c_str(), modes[static_cast<std::size_t>(mode)]));
#endif
		}

		/// <summary>Returns once everything written to the file is on the disk.</summary>
		static bool flush_to_disk(std::FILE* file)
		{
			if (std::fflush(file) != 0)
			{
				return false;
			}
#ifdef _WIN32
			return _commit(_fileno(file)) == 0;
#else
			return ::fsync(::fileno(file)) == 0;
#endif
		}

		/// <summary>Puts a rename in this folder on the disk. NTFS journals it; elsewhere the folder itself is flushed.</summary>
		static void flush_folder([[maybe_unused]] const std::filesystem::path& folder)
		{
#ifndef _WIN32
			const int handle = ::open(folder.empty() ? "." : folder.c_str(), O_RDONLY);
			if (handle >= 0)
			{
				::fsync(handle);
				::close(handle);
			}
#endif
		}

		/// <summary>A file this call created: removed again at the end of the scope unless it is kept. Declared before the handle, so it is closed by then.</summary>
		class created_file
		{
		public:
			created_file() = default;
			created_file(const created_file&) = delete;
			created_file& operator=(const created_file&) = delete;
			~created_file()
			{
				if (!m_path.empty())
				{
					std::error_code ignored;
					std::filesystem::remove(m_path, ignored);
				}
			}

			void set(const std::filesystem::path& path) { m_path = path; }
			void keep() { m_path.clear(); }
			[[nodiscard]] const std::filesystem::path& path() const { return m_path; }

		private:
			std::filesystem::path m_path;
		};

		/// <summary>Creates `stem``end`, or else the first free one of `stem`.2`end`, `stem`.3`end` and so on; null when the disk refuses.</summary>
		static file_handle create_unused(const std::filesystem::path& folder, const std::string& stem, const std::string& end, created_file& created)
		{
			for (int number = 1;; ++number)
			{
				const std::filesystem::path path = folder / (number == 1 ? stem + end : std::format("{}.{}{}", stem, number, end));
				file_handle file = open_to_write(path, open_mode::exclusive);
				if (file != nullptr)
				{
					created.set(path);
					return file;
				}
				std::error_code failed;
				if (!std::filesystem::exists(path, failed) || failed)
				{
					return nullptr;
				}
			}
		}

		/// <summary>Copies the whole of `path` into the file; false when any of it could not be read or written.</summary>
		static bool copy_into(std::FILE* file, const std::filesystem::path& path)
		{
			std::error_code failed;
			const std::uintmax_t size = std::filesystem::file_size(path, failed);
			std::ifstream source(path, std::ios::binary);
			if (failed || !source)
			{
				return false;
			}
			std::vector<char> part(std::size_t{64} * 1024);
			std::uintmax_t copied = 0;
			while (source)
			{
				source.read(part.data(), static_cast<std::streamsize>(part.size()));
				const auto got = static_cast<std::size_t>(source.gcount());
				if (std::fwrite(part.data(), 1, got, file) != got)
				{
					return false;
				}
				copied += got;
			}
			return copied == size; // a read that fails midway ends the stream like the end of the file
		}

		static bool write_at(std::FILE* file, std::size_t offset, std::span<const std::uint8_t> bytes)
		{
			return std::fseek(file, static_cast<long>(offset), SEEK_SET) == 0
				&& std::fwrite(bytes.data(), 1, bytes.size(), file) == bytes.size();
		}
	} // namespace unsaved_file_detail

	using namespace unsaved_file_detail;

	record_bytes encode_record(std::uint32_t slot, const block_record* block)
	{
		record_bytes bytes{};
		put(bytes, 0, block != nullptr ? blocked_magic : empty_magic);
		put(bytes, slot_at, slot);
		if (block != nullptr)
		{
			put(bytes, level_at, block->level);
			put(bytes, kind_at, static_cast<std::uint32_t>(block->kind));
			put_name(bytes, account_at, block->account);
			put_name(bytes, character_at, block->character);
			put(bytes, time_at, block->last_saved);
		}
		put(bytes, checksum_at, checksum(std::span(bytes).first(checksum_at)));
		return bytes;
	}

	record_copy decode_record(std::uint32_t slot, std::span<const std::uint8_t, block_record_size> bytes)
	{
		if (get<std::uint64_t>(bytes, checksum_at) != checksum(bytes.first(checksum_at)) || get<std::uint32_t>(bytes, slot_at) != slot)
		{
			return {};
		}
		const std::uint32_t magic = get<std::uint32_t>(bytes, 0);
		if (magic == empty_magic)
		{
			const record_bytes empty = encode_record(slot, nullptr);
			return std::equal(bytes.begin(), bytes.end(), empty.begin()) ? record_copy{record_copy::state::empty, {}} : record_copy{};
		}
		const std::uint32_t kind = get<std::uint32_t>(bytes, kind_at);
		record_copy copy{record_copy::state::blocked, {get_name(bytes, account_at), get_name(bytes, character_at),
			get<std::int32_t>(bytes, level_at), get<std::int64_t>(bytes, time_at), static_cast<block_kind>(kind)}};
		const bool valid = magic == blocked_magic && !copy.block.account.empty() && !copy.block.character.empty()
			&& (kind == static_cast<std::uint32_t>(block_kind::database) || kind == static_cast<std::uint32_t>(block_kind::own_data));
		return valid ? copy : record_copy{};
	}

	void block_file::reset()
	{
		m_missing = true;
		m_damaged = false;
		m_damage.clear();
		m_unreadable = false;
		m_unknown = 0;
		m_slots.assign(block_slots, slot_state::free);
		m_next_free = 0;
		m_slot_of.clear();
		m_waiting.clear();
		m_on_disk.clear();
		m_unplaced.clear();
		m_leaving.clear();
		m_cleared.clear();
		m_loaded.clear();
		m_loaded_at.clear();
		m_repairs.clear();
		m_shared.clear();
	}

	void block_file::read(const std::filesystem::path& path)
	{
		reset();
		m_path = path;

		const auto damaged = [this](std::string_view what) {
			m_damaged = true;
			m_damage = what;
		};
		std::error_code failed;
		const std::filesystem::file_status status = std::filesystem::status(path, failed);
		if (status.type() == std::filesystem::file_type::not_found)
		{
			return;
		}
		m_missing = false;
		std::ifstream file(path, std::ios::binary);
		std::vector<std::uint8_t> bytes(block_file_size + 1, 0);
		std::size_t size = 0;
		if (status.type() == std::filesystem::file_type::regular && file)
		{
			file.read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
			size = static_cast<std::size_t>(file.gcount());
		}
		// A stream reports a read that fails midway as the end of the file, so the size tells the two apart
		const std::uintmax_t there = (std::min)(std::filesystem::file_size(path, failed), std::uintmax_t{bytes.size()});
		if (status.type() != std::filesystem::file_type::regular || !file.is_open() || file.bad() || failed || size < there)
		{
			damaged("it cannot be read");
			m_unreadable = true;
			return;
		}
		const std::vector<std::uint8_t> header = encode_header();
		if (size != block_file_size)
		{
			damaged("it has the wrong size");
		}
		else if (!std::equal(header.begin(), header.end(), bytes.begin()))
		{
			damaged("its header is bad");
		}

		// What a short file lacks reads as zeros, which are bad records.
		const std::span<const std::uint8_t> all(bytes);
		for (std::uint32_t slot = 0; slot < block_slots; ++slot)
		{
			read_slot(slot, decode_record(slot, all.subspan(record_offset(0, slot)).first<block_record_size>()),
				decode_record(slot, all.subspan(record_offset(1, slot)).first<block_record_size>()));
		}
		separate_shared_slots();
	}

	void block_file::read_slot(std::uint32_t slot, const record_copy& first, const record_copy& second)
	{
		using state = record_copy::state;
		const bool first_blocked = first.what == state::blocked;
		const bool second_blocked = second.what == state::blocked;
		if (first_blocked || second_blocked)
		{
			const bool both = first_blocked && second_blocked;
			const bool same_account = both && first.block.account == second.block.account;
			const bool second_is_newer = same_account && second.block.last_saved > first.block.last_saved;
			const block_record& kept = (!first_blocked || second_is_newer) ? second.block : first.block;
			keep_loaded(slot, kept);
			if (both && !same_account)
			{
				m_shared.emplace_back(slot, second.block);
			}
			else if (!both || !(first.block == second.block))
			{
				m_repairs.emplace_back(slot, encode_record(slot, &kept));
			}
			return;
		}
		if (first.what == state::empty && second.what == state::empty)
		{
			return;
		}
		m_slots[slot] = slot_state::untouchable;
		++m_unknown;
	}

	block_record* block_file::find_loaded(const std::string& account)
	{
		const auto at = m_loaded_at.find(account);
		return at != m_loaded_at.end() ? &m_loaded[at->second] : nullptr;
	}

	void block_file::add_loaded(const block_record& block)
	{
		m_loaded_at[block.account] = m_loaded.size();
		m_loaded.push_back(block);
	}

	/// <summary>Keeps one block per account, the newest; the slot of an older one is a removal that is still to be written.</summary>
	void block_file::keep_loaded(std::uint32_t slot, const block_record& block)
	{
		m_slots[slot] = slot_state::used;
		m_leaving.erase(slot);
		block_record* const held = find_loaded(block.account);
		if (held == nullptr)
		{
			add_loaded(block);
			m_slot_of[block.account] = slot;
			m_on_disk[block.account] = block;
			return;
		}
		std::uint32_t& held_slot = m_slot_of[block.account];
		std::uint32_t loser = slot;
		if (block.last_saved >= held->last_saved)
		{
			*held = block;
			m_on_disk[block.account] = block;
			loser = held_slot;
			held_slot = slot;
		}
		if (loser != held_slot && !m_damaged)
		{
			m_slots[loser] = slot_state::leaving;
			m_leaving.insert(loser);
		}
	}

	/// <summary>A slot that names two accounts keeps the first; the second gets a slot of its own, written before the shared one is corrected.</summary>
	void block_file::separate_shared_slots()
	{
		const auto keep_whole = [this](std::uint32_t slot) {
			m_slots[slot] = slot_state::untouchable;
			m_leaving.erase(slot);
		};
		for (const auto& [slot, second] : m_shared)
		{
			block_record* const held = find_loaded(second.account);
			if (held != nullptr)
			{
				const auto held_slot = m_slot_of.find(second.account);
				if (held_slot == m_slot_of.end())
				{
					keep_whole(slot);
					continue;
				}
				if (second.last_saved > held->last_saved)
				{
					*held = second;
					m_on_disk[second.account] = second;
					m_repairs.emplace_back(held_slot->second, encode_record(held_slot->second, &second));
				}
			}
			else
			{
				add_loaded(second);
				m_on_disk[second.account] = second;
				const std::optional<std::uint32_t> own_slot = m_damaged ? std::nullopt : take_free_slot();
				if (!own_slot)
				{
					keep_whole(slot);
					continue;
				}
				m_slot_of[second.account] = *own_slot;
				m_repairs.emplace_back(*own_slot, encode_record(*own_slot, &second));
			}
			// the first account's copy is in region 1 already, so writing region 1 first loses neither
			for (const block_record& loaded : m_loaded)
			{
				const auto own = m_slot_of.find(loaded.account);
				if (own != m_slot_of.end() && own->second == slot)
				{
					m_repairs.emplace_back(slot, encode_record(slot, &loaded));
				}
			}
		}
	}

	bool block_file::prepare()
	{
		if (m_missing)
		{
			return restore_if_gone();
		}
		if (m_damaged)
		{
			return true;
		}
		if (!m_repairs.empty() && !write_both_regions(m_repairs, true))
		{
			return false; // written before anything else of this file is
		}
		m_repairs.clear();
		return true;
	}

	void block_file::block(const block_record& block)
	{
		m_unplaced.erase(block.account);
		m_waiting[block.account] = block;
	}

	void block_file::unblock(std::string_view account)
	{
		const std::string key(account);
		m_waiting.erase(key);
		m_unplaced.erase(key);
		m_on_disk.erase(key);
		const auto slot = m_slot_of.find(key);
		if (slot == m_slot_of.end())
		{
			return;
		}
		if (m_slots[slot->second] == slot_state::used && !m_damaged)
		{
			m_slots[slot->second] = slot_state::leaving;
			m_leaving.insert(slot->second);
		}
		m_slot_of.erase(slot);
	}

	bool block_file::is_waiting_for_other(std::string_view account) const
	{
		return m_waiting.size() > (m_waiting.contains(std::string(account)) ? 1u : 0u);
	}

	std::optional<std::uint32_t> block_file::take_free_slot()
	{
		for (std::uint32_t tried = 0; tried < block_slots; ++tried)
		{
			const std::uint32_t slot = (m_next_free + tried) % block_slots;
			if (m_slots[slot] == slot_state::free)
			{
				m_next_free = (slot + 1) % block_slots;
				m_slots[slot] = slot_state::used;
				return slot;
			}
		}
		return std::nullopt;
	}

	/// <summary>The removals written before a flush are on the disk now, so their slots may be used again.</summary>
	void block_file::release_cleared_slots()
	{
		for (const std::uint32_t slot : m_cleared)
		{
			m_slots[slot] = slot_state::free;
		}
		m_cleared.clear();
	}

	bool block_file::flush()
	{
		m_write_failed = false;
		if (!needs_flush())
		{
			return m_unplaced.empty();
		}
		if (m_damaged)
		{
			m_unplaced.merge(m_waiting); // reported at the start, and the stop names the accounts
			m_waiting.clear();
			return false;
		}
		if (!restore_if_gone() || !prepare())
		{
			m_write_failed = true;
			return false;
		}

		slot_writes writes;
		std::vector<std::string> without_place;
		std::vector<std::string> written;
		for (const auto& [account, block] : m_waiting)
		{
			auto slot = m_slot_of.find(account);
			if (slot == m_slot_of.end())
			{
				const std::optional<std::uint32_t> taken = take_free_slot();
				if (!taken)
				{
					hb::logger::error("unsaved: the block file is full, the block of account '{}' is only in memory", escape_log_text(account));
					without_place.push_back(account);
					continue;
				}
				slot = m_slot_of.emplace(account, *taken).first;
			}
			if (m_slots[slot->second] != slot_state::used)
			{
				without_place.push_back(account);
				continue;
			}
			writes.emplace_back(slot->second, encode_record(slot->second, &block));
			written.push_back(account);
		}
		for (const std::string& account : without_place)
		{
			m_unplaced.insert(m_waiting.extract(account));
		}
		const std::set<std::uint32_t> leaving = m_leaving;
		for (const std::uint32_t slot : leaving)
		{
			writes.emplace_back(slot, encode_record(slot, nullptr));
		}
		if (!write_both_regions(writes, true))
		{
			m_write_failed = true;
			return false;
		}
		for (const std::uint32_t slot : leaving)
		{
			m_leaving.erase(slot);
			m_slots[slot] = slot_state::cleared;
			m_cleared.insert(slot);
		}
		for (const std::string& account : written)
		{
			m_on_disk[account] = m_waiting[account];
			m_waiting.erase(account);
		}
		if (!m_cleared.empty())
		{
			release_cleared_slots();
			m_waiting.merge(m_unplaced); // there is room for them now
			if (!m_waiting.empty())
			{
				return flush();
			}
		}
		return m_unplaced.empty();
	}

	bool block_file::write_removals()
	{
		if (m_leaving.empty() || m_damaged)
		{
			return true;
		}
		if (!prepare())
		{
			return false;
		}
		if (!write_both_regions(removal_writes(), false))
		{
			return false;
		}
		for (const std::uint32_t slot : m_leaving)
		{
			m_slots[slot] = slot_state::cleared;
			m_cleared.insert(slot);
		}
		m_leaving.clear();
		return true;
	}

	block_file::slot_writes block_file::removal_writes() const
	{
		slot_writes writes;
		for (const std::uint32_t slot : m_leaving)
		{
			writes.emplace_back(slot, encode_record(slot, nullptr));
		}
		return writes;
	}

	bool block_file::flush_removals()
	{
		if ((m_leaving.empty() && m_cleared.empty()) || m_damaged)
		{
			return true;
		}
		if (!prepare() || !write_both_regions(removal_writes(), true))
		{
			return false;
		}
		for (const std::uint32_t slot : m_leaving)
		{
			m_slots[slot] = slot_state::free;
		}
		m_leaving.clear();
		release_cleared_slots();
		return true;
	}

	bool block_file::rebuild(const std::vector<block_record>& blocks)
	{
		// The new file first: what cannot be written then leaves no copy behind. Either name is removed again unless both and the rename work.
		created_file building;
		created_file copy;
		bool ok = false;
		{
			const file_handle file = create_unused(m_path.parent_path(), m_path.filename().string(), ".new", building);
			ok = file != nullptr && write_at(file.get(), 0, encode_file(blocks)) && flush_to_disk(file.get());
		}
		if (ok)
		{
			const file_handle file = create_unused(m_path.parent_path(), "accounts.bad", ".unsaved", copy);
			ok = file != nullptr && copy_into(file.get(), m_path) && flush_to_disk(file.get());
		}
		if (!ok)
		{
			hb::logger::error("unsaved: the new block file or the copy of the old one cannot be written, so {} is not replaced", m_path.generic_string());
			return false;
		}
		flush_folder(m_path.parent_path());
		std::error_code failed;
		std::filesystem::rename(building.path(), m_path, failed);
		if (failed)
		{
			hb::logger::error("unsaved: the block file {} cannot be replaced", m_path.generic_string());
			return false;
		}
		hb::logger::log("unsaved: the file as it was is kept as {}", copy.path().generic_string());
		building.keep();
		copy.keep();
		take_written(blocks);
		return true;
	}

	/// <summary>Writes the whole file again from memory when it is gone. Not when something in it was unknown: that cannot be written again.</summary>
	bool block_file::restore_if_gone()
	{
		std::error_code failed;
		const std::filesystem::file_type type = std::filesystem::status(m_path, failed).type();
		if (type != std::filesystem::file_type::not_found)
		{
			if (m_missing && type != std::filesystem::file_type::none)
			{
				note_put_back();
			}
			return !m_missing && !m_unreadable;
		}
		if (!m_missing)
		{
			hb::logger::error("unsaved: {} is gone{}", m_path.generic_string(),
				has_unknown() ? " and part of it was unknown, so it is not written again and nobody is admitted. Put it back and use `unsaved discard-bad confirm`; with no copy only a restart opens entry, and it loses the blocks that are only in memory" : std::format(", it is written again with {} block(s)", m_on_disk.size()));
			m_missing = true;
		}
		if (has_unknown())
		{
			return false;
		}
		std::vector<block_record> blocks;
		for (const auto& [account, block] : m_on_disk)
		{
			blocks.push_back(block);
		}
		m_repairs.clear();
		if (write_new_file(blocks))
		{
			return true;
		}
		if (std::filesystem::exists(m_path, failed) && !failed)
		{
			note_put_back();
		}
		return false;
	}

	/// <summary>The file was missing and now is there: somebody put it back, and nothing here knows what it holds. Not written until it is read again.</summary>
	void block_file::note_put_back()
	{
		hb::logger::error("unsaved: {} was missing and was put back while the server runs: it is not written, and nobody is admitted, until `unsaved discard-bad confirm` on the console reads it. A restart before that loses the {} block(s) that are only in memory", m_path.generic_string(), m_waiting.size() + m_unplaced.size() + m_on_disk.size());
		m_missing = false;
		m_damaged = true;
		m_unreadable = true;
		m_damage = "it was put back while the server runs";
		m_unplaced.merge(m_on_disk);
		m_on_disk.clear();
		m_slot_of.clear();
		m_leaving.clear();
		m_cleared.clear();
	}

	bool block_file::write_both_regions(const slot_writes& writes, bool flushed)
	{
		const file_handle file = open_to_write(m_path, open_mode::existing);
		bool ok = file != nullptr;
		for (int region = 0; ok && region < 2; ++region)
		{
			for (const auto& [slot, bytes] : writes)
			{
				ok = ok && write_at(file.get(), record_offset(region, slot), bytes);
			}
			ok = ok && (flushed ? flush_to_disk(file.get()) : std::fflush(file.get()) == 0);
		}
		if (!ok)
		{
			hb::logger::error("unsaved: the block file {} cannot be written ({} record(s)); it is tried again every 5 s", m_path.generic_string(), writes.size());
			return false;
		}
		if (flushed)
		{
			++m_batches;
		}
		return true;
	}

	/// <summary>Builds the whole file beside the real name, flushes it and renames it, so a half-built file never carries the name.</summary>
	bool block_file::write_new_file(const std::vector<block_record>& blocks)
	{
		std::filesystem::path building = m_path;
		building += ".new"; // one that is there already is an unfinished creation
		std::error_code failed;
		created_file created;
		bool ok = false;
		{
			file_handle file = open_to_write(building, open_mode::exclusive);
			if (file != nullptr)
			{
				created.set(building);
			}
			else
			{
				file = open_to_write(building, open_mode::replace);
			}
			ok = file != nullptr && write_at(file.get(), 0, encode_file(blocks)) && flush_to_disk(file.get());
		}
		if (ok && std::filesystem::status(m_path, failed).type() != std::filesystem::file_type::not_found)
		{
			ok = false; // put back meanwhile
		}
		if (ok)
		{
			std::filesystem::rename(building, m_path, failed);
		}
		if (!ok || failed)
		{
			hb::logger::error("unsaved: the block file {} cannot be created", m_path.generic_string());
			return false;
		}
		created.keep();
		take_written(blocks);
		return true;
	}

	/// <summary>The file now is the one just renamed into place, with these blocks in its first slots.</summary>
	void block_file::take_written(const std::vector<block_record>& blocks)
	{
		const std::size_t held = (std::min)(blocks.size(), std::size_t{block_slots});
		flush_folder(m_path.parent_path());

		std::map<std::string, block_record> waiting = std::move(m_waiting);
		waiting.merge(m_unplaced);
		reset();
		m_waiting = std::move(waiting);
		m_missing = false;
		for (std::size_t i = 0; i < blocks.size(); ++i)
		{
			if (i >= held)
			{
				m_waiting[blocks[i].account] = blocks[i];
				continue;
			}
			m_slots[i] = slot_state::used;
			m_slot_of[blocks[i].account] = static_cast<std::uint32_t>(i);
			m_on_disk[blocks[i].account] = blocks[i];
			const auto waits = m_waiting.find(blocks[i].account);
			if (waits != m_waiting.end() && waits->second == blocks[i])
			{
				m_waiting.erase(waits);
			}
		}
	}

} // namespace hb::server::unsaved
