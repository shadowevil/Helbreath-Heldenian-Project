#pragma once

#include "player_database.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <string_view>
#include <vector>

namespace hb::server::db
{
	/// <summary>The tables of a character's numbered rows, in the order they are written.</summary>
	namespace character_table
	{
		enum type : std::size_t
		{
			items,
			bank_items,
			item_positions,
			item_equips,
			magic_mastery,
			skill_mastery,
			skill_progress,
			count,
		};
	} // namespace character_table

	/// <summary>One table's rows of one character, one after the other: the slot, then the columns in the table's order.</summary>
	using row_cells = std::vector<std::int64_t>;

	/// <summary>All numbered rows of one character, by table.</summary>
	using character_rows = std::array<row_cells, character_table::count>;

	/// <summary>The cells of one row of the table, the slot included.</summary>
	[[nodiscard]] std::size_t row_width(character_table::type table);

	/// <summary>What the database holds of one session's numbered rows, so that a save writes only what changed (HH-0554, .claude/design/plans/hh-0554-changed-rows.md).</summary>
	/// <tags>character save, changed rows, upsert</tags>
	/// <remarks>
	/// One per session. It is known only after note_ended(): a write() gives it up before its first statement, so a
	/// path that forgets to report leaves it unknown, and the next write() reads the rows back in its own transaction.
	/// </remarks>
	class saved_rows
	{
	public:
		/// <summary>Writes the rows that differ from the stored ones and deletes those that are gone, inside the caller's transaction, which the caller rolls back when this returns false.</summary>
		[[nodiscard]] bool write(player_db& db, std::string_view character, character_rows rows);
		/// <summary>The caller's transaction has ended. The written rows are remembered if it was committed, and freed if not.</summary>
		void note_ended(const player_db& db);
		/// <summary>The session ends: its last save compares with the stored rows, whatever is remembered.</summary>
		void verify_next();

	private:
		void drop_pending();

		character_rows m_stored;
		rows_version m_version;
		bool m_is_known = false;
		bool m_verify = false;
		character_rows m_pending;
		rows_version m_pending_version;
		std::uint64_t m_pending_transaction = 0; // 0: none
	};
} // namespace hb::server::db
