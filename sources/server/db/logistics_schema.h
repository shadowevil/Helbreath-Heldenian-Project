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
	/// <summary>The structure of logistics.db: chat_messages, audit_events and the channel stamp.</summary>
	/// <tags>chat log, audit log</tags>
	/// <remarks>HH-0148. No seed and nothing precious: rows are history purged after logistics.retention_days, so a missing file is created empty at boot.</remarks>
	[[nodiscard]] const schemata::Model& logistics_model();

	/// <summary>Brings logistics.db in line with logistics_model() (additive only), stamps a new file with this build's channel and refuses one stamped by another.</summary>
	/// <returns>False after logging.</returns>
	[[nodiscard]] bool ensure_logistics(schemata::driver::Connection& connection);

} // namespace hb::server::db
