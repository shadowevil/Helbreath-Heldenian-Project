#include "logistics_schema.h"

#include "logistics_log.h"
#include "table_builder.h"
#include "world_model.h"
#include "world_schema.h"

#include "log.h"

#include <array>
#include <cstddef>
#include <exception>
#include <string>
#include <string_view>

namespace hb::server::db
{
	namespace logistics_schema
	{
		/// <summary>Builds a column IN ('a', 'b', ...) check expression.</summary>
		template<std::size_t N>
		std::string one_of(std::string_view column, const std::array<std::string_view, N>& keys)
		{
			std::string sql = std::string(column) + " IN (";
			for (std::size_t i = 0; i < N; ++i)
			{
				sql += (i == 0 ? "'" : ", '") + std::string(keys[i]) + "'";
			}
			return sql + ")";
		}

		/// <summary>Builds the logistics model: chat_messages (every delivered chat line, with names rather than ids so a line reads on its own after the character is gone) and audit_events (the audit channels of d-044, each line as the server logged it).</summary>
		schemata::Model build()
		{
			schemata::Model model;
			{
				table_builder t{std::string(chat_messages_table)};
				t.integer("id").key();
				// Unix seconds
				t.integer("sent_at");
				t.text("channel").check(one_of("channel", chat_keys()));
				// "Server" for a server broadcast
				t.text("from_character");
				// the whispered character; NULL for every other channel
				t.text("to_character").null();
				// NULL for a server broadcast
				t.text("map").null();
				// the bytes as received from the client, not converted; their encoding (client code page or UTF-8) is
				// unverified, so a reader must not assume UTF-8
				t.text("message");
				t.index("idx_chat_messages_sent_at", {"sent_at"});
				model.add_table(t.take());
			}
			{
				table_builder t{std::string(audit_events_table)};
				t.integer("id").key();
				// Unix seconds
				t.integer("logged_at");
				t.text("channel").check(one_of("channel", audit_keys()));
				t.text("level").check("level IN ('ERROR', 'WARN', 'LOG', 'DEBUG')");
				t.text("message");
				t.index("idx_audit_events_logged_at", {"logged_at"});
				t.index("idx_audit_events_channel_logged_at", {"channel", "logged_at"});
				model.add_table(t.take());
			}
			model.add_table(environment_stamp_table());
			return model;
		}
	} // namespace logistics_schema

	const schemata::Model& logistics_model()
	{
		static const schemata::Model model = logistics_schema::build();
		return model;
	}

	bool ensure_logistics(schemata::driver::Connection& connection)
	{
		try
		{
			return ensure_model(connection, schema_kind::logistics, logistics_model());
		}
		catch (const std::exception& failure)
		{
			hb::logger::error("database: logistics ensure refused: {}", failure.what());
			return false;
		}
	}

} // namespace hb::server::db
