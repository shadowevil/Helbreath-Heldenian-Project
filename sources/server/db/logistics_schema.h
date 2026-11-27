#pragma once

namespace schemata
{
	class Model;
}

namespace schemata::driver
{
	class Connection;
}

namespace hb::server::db
{
	// logistics.db's structure (HH-0148): chat_messages, audit_events and the channel stamp. No seed, nothing
	// precious: rows are history purged after logistics.retention_days, so a missing file is created empty at boot.
	[[nodiscard]] const schemata::Model& logistics_model();

	// Brings logistics.db in line with logistics_model() (additive only), stamps a new file with this build's channel
	// and refuses one stamped by another. False after logging.
	[[nodiscard]] bool ensure_logistics(schemata::driver::Connection& connection);

} // namespace hb::server::db
