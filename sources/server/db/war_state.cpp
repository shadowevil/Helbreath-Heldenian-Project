#include "war_state.h"

#include "log.h"

#include <schemata/driver/driver.h>

#include <chrono>
#include <exception>
#include <format>
#include <utility>

namespace hb::server::db
{
	namespace
	{
		// Set and cleared by the main thread around database_set's lifetime.
		struct gamedata_handover
		{
			schemata::driver::Connection* connection = nullptr;
			std::string file;
		};

		gamedata_handover& handover()
		{
			static gamedata_handover state;
			return state;
		}
	}

	std::string_view war_key(war_kind kind)
	{
		switch (kind)
		{
		case war_kind::crusade: return "crusade";
		case war_kind::apocalypse: return "apocalypse";
		case war_kind::heldenian: return "heldenian";
		}
		return "unknown";
	}

	std::string winner_text(const war_record& record)
	{
		return record.winner_side ? std::to_string(*record.winner_side) : std::string("none");
	}

	bool write_war_state(schemata::driver::Connection& connection, war_kind kind, const war_record& record, write_mode mode)
	{
		const std::string_view conflict = mode == write_mode::replace
			? "DO UPDATE SET guid = excluded.guid, winner_side = excluded.winner_side, updated_at = excluded.updated_at"
			: "DO NOTHING";
		const auto statement = connection.prepare(std::format(
			"INSERT INTO {} (war, guid, winner_side, updated_at) VALUES (?, ?, ?, ?) ON CONFLICT (war) {}",
			war_state_table, conflict));
		const std::int64_t now = std::chrono::duration_cast<std::chrono::seconds>(
			std::chrono::system_clock::now().time_since_epoch()).count();
		statement->bind(0, war_key(kind));
		statement->bind(1, static_cast<std::int64_t>(record.guid));
		if (record.winner_side)
		{
			statement->bind(2, static_cast<std::int64_t>(*record.winner_side));
		}
		else
		{
			statement->bind_null(2);
		}
		statement->bind(3, now);
		static_cast<void>(statement->step());
		return connection.affected_rows() > 0;
	}

	void set_gamedata_connection(schemata::driver::Connection* connection, std::string path)
	{
		handover().connection = connection;
		handover().file = std::move(path);
	}

	std::optional<war_record> load_war_state(war_kind kind)
	{
		schemata::driver::Connection* connection = handover().connection;
		if (connection == nullptr)
		{
			hb::logger::error("database: {} war state requested while no gamedata connection is set", war_key(kind));
			return std::nullopt;
		}
		try
		{
			const auto statement = connection->prepare(std::format(
				"SELECT guid, winner_side FROM {} WHERE war = ?", war_state_table));
			statement->bind(0, war_key(kind));
			if (!statement->step())
			{
				return std::nullopt;
			}
			war_record record;
			record.guid = static_cast<std::uint32_t>(statement->get_int64(0));
			if (!statement->is_null(1))
			{
				record.winner_side = static_cast<int>(statement->get_int64(1));
			}
			return record;
		}
		catch (const std::exception& failure)
		{
			hb::logger::error("database: cannot read {} war state from {}: {}", war_key(kind), handover().file,
				failure.what());
			return std::nullopt;
		}
	}

	bool save_war_state(war_kind kind, const war_record& record)
	{
		schemata::driver::Connection* connection = handover().connection;
		if (connection == nullptr)
		{
			hb::logger::error("database: {} war state (GUID {}) not saved: no gamedata connection is set", war_key(kind),
				record.guid);
			return false;
		}
		try
		{
			static_cast<void>(write_war_state(*connection, kind, record, write_mode::replace));
			hb::logger::log("database: {} war state saved to {} (GUID {}, winner {})", war_key(kind), handover().file,
				record.guid, winner_text(record));
			return true;
		}
		catch (const std::exception& failure)
		{
			hb::logger::error("database: cannot save {} war state (GUID {}) to {}: {}", war_key(kind), record.guid,
				handover().file, failure.what());
			return false;
		}
	}

} // namespace hb::server::db
