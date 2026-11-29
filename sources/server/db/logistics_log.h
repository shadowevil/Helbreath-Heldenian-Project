#pragma once

#include <array>
#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace schemata::driver
{
	class Connection;
}

namespace hb::server::db
{
	/// <summary>The chat log table of the logistics database.</summary>
	/// <tags>chat log, audit log, retention</tags>
	/// <remarks>The logistics database (paths.databases.logistics, db/logistics.db by default; HH-0148, d-044) holds the chat log and the audit channels: history the server keeps for logistics.retention_days and then purges. Rows are queued from any thread and written by the main thread in one transaction about once a second.</remarks>
	inline constexpr std::string_view chat_messages_table = "chat_messages";
	/// <summary>The audit channel table of the logistics database.</summary>
	inline constexpr std::string_view audit_events_table = "audit_events";

	/// <summary>Where a chat line went; the row key is chat_key().</summary>
	enum class chat_kind
	{
		local,
		shout,
		faction,
		party,
		gm_broadcast,
		whisper,
		server_broadcast,
	};
	inline constexpr std::size_t chat_kind_count = 7;
	[[nodiscard]] std::string_view chat_key(chat_kind kind);

	/// <summary>The audit channels d-044 moved out of the text logs; the row key is audit_key().</summary>
	enum class audit_channel
	{
		player_trade,
		shop,
		bank,
		monster_drops,
		crafting,
		upgrades,
		commands,
		security,
	};
	inline constexpr std::size_t audit_channel_count = 8;
	[[nodiscard]] std::string_view audit_key(audit_channel channel);

	/// <summary>Every key, for the model's CHECKs.</summary>
	[[nodiscard]] std::array<std::string_view, chat_kind_count> chat_keys();
	[[nodiscard]] std::array<std::string_view, audit_channel_count> audit_keys();

	/// <summary>Queue one delivered chat line; `to` is the whispered character (empty for every other kind), `map` empty when the line has no map (a server broadcast).</summary>
	/// <tags>chat log</tags>
	/// <remarks>Dropped (and counted) when the queue is full, and dropped while the queue is not accepting (before the connection is set, after close_logistics). Any thread.</remarks>
	void record_chat(chat_kind kind, std::string_view from, std::string_view to, std::string_view map,
		std::string_view message);

	/// <summary>Queue one audit line at a hb::logger level (its name is stored).</summary>
	/// <tags>audit log</tags>
	/// <remarks>A full queue drops its newest chat line to make room. False when the line was not queued (no chat to drop, or the queue is not accepting): the caller writes it to server.log instead. Any thread.</remarks>
	[[nodiscard]] bool record_audit(audit_channel channel, int level, std::string_view message);

	/// <summary>Hands over database_set's logistics connection once its ensure has passed at boot, with its file for the log lines, and starts accepting rows.</summary>
	/// <tags>startup</tags>
	/// <remarks>Main thread only, as are the calls below.</remarks>
	void set_logistics_connection(schemata::driver::Connection* connection, std::string path);

	/// <summary>Rows older than this many days are purged (logistics.retention_days; applied live).</summary>
	/// <tags>retention, purge, config</tags>
	void set_logistics_retention_days(int days);

	/// <summary>Called on every pass of the main loop: writes the queue about once a second, and purges one bounded batch per table at the first call (boot) and hourly after it, sooner while a backlog remains.</summary>
	/// <tags>retention, purge, main loop</tags>
	void maintain_logistics();

	/// <summary>The last `count` chat lines, oldest first, one console-safe line each (writes the queue first); nullopt after logging when there is no connection or the read fails.</summary>
	/// <tags>chat log, show chat</tags>
	/// <remarks>Main thread only (the show_chat console command).</remarks>
	[[nodiscard]] std::optional<std::vector<std::string>> recent_chat_lines(int count);

	/// <summary>Stops accepting rows, writes what is queued and takes the connection back; called before database_set closes.</summary>
	/// <tags>shutdown, flush, audit log</tags>
	/// <remarks>A row that cannot be written: audit lines go to server.log ("[audit:" followed by the channel name and "]"), chat lines are counted and lost.</remarks>
	void close_logistics();

} // namespace hb::server::db
