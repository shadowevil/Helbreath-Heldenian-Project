#include "server_config.h"

#include "config/key_table.h"
#include "json.hpp"
#include "log.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <filesystem>
#include <format>
#include <fstream>
#include <iterator>
#include <utility>
#include "game.h"
#include "client.h"
#include "item_manager.h"
#include "login_server.h"
#include "action/action_state.h"
#include "action/health.h"
#include "db/player_store.h"
#include "unsaved_sessions.h"
#include "net_messages.h"
#include "notify_sender.h"
#include "packet/shared_packets.h"
#include "common_types.h"
#include "player_stats.h"
#include "db/logistics_log.h"
#include <cstdio>

namespace hb::server::config
{
	using nlohmann::json;
	using settings::key_spec;
	using settings::key_table;
	using settings::record_field;
	using settings::reload_class;
	using settings::value_kind;

	const std::filesystem::path base_file = "server.json";
	const std::filesystem::path local_file = "server.local.json";
	const std::filesystem::path legacy_file = "server_config.json"; // before HH-0145; read once by the import
	// Written after the import: while it exists the legacy file is never imported again, even when
	// server.local.json is deleted. Delete the marker to import once more.
	const std::filesystem::path import_marker_file = "server.local.json.imported";

	constexpr reload_class live = reload_class::live;
	constexpr reload_class restart = reload_class::restart;

	constexpr std::array<std::string_view, 4> database_keys = {"gamedata", "player", "world", "logistics"};

	/// <summary>Most a creation stat can hold: the client and login_server read it as a signed byte.</summary>
	constexpr int creation_stat_cap = 127;

	/// <summary>Largest level-up pool: the pool travels as a uint16_t (init_data.cpp, notify_sender.cpp).</summary>
	constexpr long long level_up_pool_cap = 65535;

	static_assert(CharPointLimit == 1000, "character.max_stat_value's range and description name CharPointLimit's 1000");

	key_spec integer_key(std::string path, int fallback, double low, double high, std::string unit, reload_class reload,
		std::string description)
	{
		key_spec spec;
		spec.path = std::move(path);
		spec.kind = value_kind::integer;
		spec.fallback = fallback;
		spec.low = low;
		spec.high = high;
		spec.unit = std::move(unit);
		spec.reload = reload;
		spec.description = std::move(description);
		return spec;
	}

	key_spec boolean_key(std::string path, bool fallback, reload_class reload, std::string description)
	{
		key_spec spec;
		spec.path = std::move(path);
		spec.kind = value_kind::boolean;
		spec.fallback = fallback;
		spec.reload = reload;
		spec.description = std::move(description);
		return spec;
	}

	key_spec number_key(std::string path, double fallback, double low, double high, std::string description)
	{
		key_spec spec = integer_key(std::move(path), 0, low, high, {}, live, std::move(description));
		spec.kind = value_kind::number;
		spec.fallback = fallback;
		return spec;
	}

	key_spec text_key(std::string path, std::string fallback, reload_class reload, std::string description,
		std::vector<std::string> choices = {}, std::size_t max_length = 0)
	{
		key_spec spec;
		spec.path = std::move(path);
		spec.kind = value_kind::text;
		spec.fallback = std::move(fallback);
		spec.reload = reload;
		spec.description = std::move(description);
		spec.choices = std::move(choices);
		spec.max_length = max_length;
		return spec;
	}

	key_spec list_key(std::string path, json fallback, std::vector<record_field> fields, std::size_t max_entries,
		std::string description)
	{
		key_spec spec;
		spec.path = std::move(path);
		spec.kind = value_kind::record_list;
		spec.fallback = std::move(fallback);
		spec.fields = std::move(fields);
		spec.max_entries = max_entries;
		spec.reload = live;
		spec.description = std::move(description);
		return spec;
	}

	std::vector<key_spec> server_keys()
	{
		constexpr double ms_day = 86400000.0;
		constexpr double ms_hour = 3600000.0;
		const record_field day{"day", 0, 6};
		const auto hour = [](std::string name) { return record_field{std::move(name), 0, 23}; };
		const auto minute = [](std::string name) { return record_field{std::move(name), 0, 59}; };
		const auto month = [](std::string name) { return record_field{std::move(name), 1, 12}; };

		std::vector<key_spec> keys = {
			number_key("drop_rates.primary", 1.0, 0, 100, "Primary item drop rate multiplier (1.0 = normal)."),
			number_key("drop_rates.gold", 1.0, 0, 100, "Gold drop rate multiplier (1.0 = normal)."),
			number_key("drop_rates.secondary", 1.0, 0, 100, "Secondary item drop rate multiplier (1.0 = normal)."),
			integer_key("drop_rates.rep_modifier", 5, 0, 127, {}, live, "Reputation drop modifier."),

			integer_key("timing.client_timeout_ms", 30000, 1000, ms_hour, "ms", live, "A silent client is dropped after this long."),
			integer_key("timing.stamina_regen_ms", 10000, 100, ms_hour, "ms", live, "Stamina regeneration interval."),
			integer_key("timing.poison_damage_ms", 8000, 100, ms_hour, "ms", live, "Poison damage interval."),
			integer_key("timing.health_regen_ms", 15000, 100, ms_hour, "ms", live, "Health regeneration interval."),
			integer_key("timing.mana_regen_ms", 15000, 100, ms_hour, "ms", live, "Mana regeneration interval."),
			integer_key("timing.hunger_consume_ms", 60000, 1000, ms_hour, "ms", live, "Hunger interval."),
			integer_key("timing.summon_duration_ms", 300000, 1000, ms_day, "ms", live, "How long a summoned creature lasts."),
			integer_key("timing.autosave_ms", 600000, 10000, ms_day, "ms", live, "Character autosave interval."),
			integer_key("timing.ground_item_lifetime_ms", 300000, 10000, ms_day, "ms", live,
				"An item on the ground is deleted after lying this long; picking it up and dropping it again restarts its time (d-206)."),
			integer_key("timing.online_cooldown_ms", 30000, 1000, ms_hour, "ms", live, "Least time between two /online lists, and the open list's auto-refresh."),
			integer_key("timing.online_delta_quiet_ms", 2000, 0, ms_hour, "ms", live, "No join/leave updates this long before an open /online list's refresh is due; less than online_cooldown_ms."),
			// the most is the motions' burst allowance, which bounds an honest debt (action_state.h)
			integer_key("timing.spell_release_allowance_ms", 200, 0, hb::server::action::burst_allowance_ms, "ms", live,
				"How far a spell release may come before its precast's charge (95% of the cast frames) has run out, for network jitter; the motions keep their own allowance (d-100)."),

			text_key("combat.enemy_kill_mode", "deathmatch", live, "Enemy kill counting rule.", {"deathmatch", "classic"}),
			integer_key("combat.enemy_kill_adjust", 1, 0, 1000, {}, live, "Enemy kill count adjustment."),
			integer_key("combat.slate_success_rate", 25, 0, 100, "percent", live, "Slate success chance."),
			integer_key("combat.min_hit_ratio", 15, 0, 100, "percent", live, "Lowest hit chance; at most max_hit_ratio."),
			integer_key("combat.max_hit_ratio", 99, 0, 100, "percent", live, "Highest hit chance."),

			integer_key("character.base_stat_value", 10, 1, creation_stat_cap, {}, live, "Every stat's starting value; at most max_stat_value, and with max_creation_stat_value at most 127."),
			integer_key("character.max_creation_stat_value", 4, 0, creation_stat_cap, {}, live, "Most points one stat takes at creation; base_stat_value plus this is at most 127."),
			integer_key("character.creation_stat_points", 10, 0, 1000, {}, live, "Points to spend at character creation; at most six times max_creation_stat_value."),
			integer_key("character.levelup_stat_gain", 3, 1, 100, {}, live, "Stat points gained per level (a majestic reduction divides by it)."),
			integer_key("character.max_level", 180, 1, max_level_cap, {}, live, "Highest level (the experience table's limit)."),
			integer_key("character.max_stat_value", 200, 1, CharPointLimit, {}, live, "Highest value of one stat; a stored stat above 1000 disconnects the player."),
			integer_key("character.starting_luck", 10, 0, 1000, {}, live, "Luck of a new character (applies to characters created after a reload)."),

			integer_key("gameplay.nighttime_duration", 30, 0, 60, "minutes past the hour", live, "Night falls at this minute of each hour."),
			integer_key("gameplay.grand_magic_mana_cost", 15, 0, 100000, {}, live, "Mana a grand magic costs."),
			integer_key("gameplay.max_construction_points", 30000, 0, 100000000, {}, live, "Construction point cap."),
			integer_key("gameplay.max_summon_points", 30000, 0, 100000000, {}, live, "Summon point cap."),
			integer_key("gameplay.max_war_contribution", 200000, 0, 2000000000, {}, live, "War contribution cap."),
			integer_key("gameplay.max_bank_items", hb::shared::limits::DefaultBankItems, 1, hb::shared::limits::MaxBankItems, {}, live,
				std::format("Bank slots per character (capacity {}).", hb::shared::limits::MaxBankItems)),

			integer_key("events.raid_schedule.monday", 3, -1, 1440, "minutes", live, "Force-recall time on Monday (-1 = none)."),
			integer_key("events.raid_schedule.tuesday", 3, -1, 1440, "minutes", live, "Force-recall time on Tuesday (-1 = none)."),
			integer_key("events.raid_schedule.wednesday", 3, -1, 1440, "minutes", live, "Force-recall time on Wednesday (-1 = none)."),
			integer_key("events.raid_schedule.thursday", 3, -1, 1440, "minutes", live, "Force-recall time on Thursday (-1 = none)."),
			integer_key("events.raid_schedule.friday", 30, -1, 1440, "minutes", live, "Force-recall time on Friday (-1 = none)."),
			integer_key("events.raid_schedule.saturday", 45, -1, 1440, "minutes", live, "Force-recall time on Saturday (-1 = none)."),
			integer_key("events.raid_schedule.sunday", 60, -1, 1440, "minutes", live, "Force-recall time on Sunday (-1 = none)."),
			list_key("events.crusade", json::array({{{"day", 1}, {"hour", 1}, {"minute", 1}}}),
				{day, hour("hour"), minute("minute")}, max_crusade_starts,
				"Crusade starts, server local time; day 0 = Sunday."),
			list_key("events.apocalypse",
				json::array({{{"day", 6}, {"start_hour", 1}, {"start_minute", 1}, {"end_hour", 23}, {"end_minute", 1}}}),
				{day, hour("start_hour"), minute("start_minute"), hour("end_hour"), minute("end_minute")},
				max_apocalypse_windows, "Apocalypse windows, server local time; day 0 = Sunday, closing the same day."),

			// the default is d-088's December stock
			list_key("shops.seasonal_stock",
				json::array({{{"item_id", 770}, {"first_month", 12}, {"last_month", 12}},
					{{"item_id", 771}, {"first_month", 12}, {"last_month", 12}},
					{{"item_id", 1107}, {"first_month", 12}, {"last_month", 12}}}),
				{{"item_id", 1, max_seasonal_item_id}, month("first_month"), month("last_month")}, max_seasonal_stock,
				"Items the shops sell only in these months, server local date; 1 = January, a window may wrap past December. An item not listed is sold all year."),

			boolean_key("level_up_gold.enabled", true, live, "Whether reaching a new level gives gold."),
			// the default is 2.20's grant: 100 gold up to level 5, 300 gold up to level 20
			list_key("level_up_gold.bands", json::array({{{"max_level", 5}, {"gold", 100}}, {{"max_level", 20}, {"gold", 300}}}),
				{{"max_level", 1, max_level_cap}, {"gold", 0, max_level_up_gold}}, max_level_up_gold_bands,
				"Gold per level reached: the first band whose max_level is at least the new level pays; bands go in ascending max_level order, and a level above the last band pays nothing."),

			integer_key("logistics.retention_days", 7, 1, 3650, "days", live,
				"Chat and audit rows in logistics.db older than this are purged (at boot, then hourly)."),

			integer_key("notices.interval_ms", 80000, 1000, ms_day, "ms", live, "Time between rotating notices."),
			text_key("notices.rotating_file", "notices/notice.txt", restart,
				"Rotating notices: one 'notify_msg = text' line each; two or more are needed to rotate."),
			text_key("notices.login_announcement_file", "notices/noticement.txt", live,
				"Text sent to each player at login; no file, no announcement."),

			// the lengths are CGame's buffers (m_realm_name[32], m_*_listen_ip[16]) less the terminator
			text_key("realm.name", "Apocalypse", restart, "Realm name.", {}, 31),
			text_key("realm.login_listen_ip", "0.0.0.0", restart, "Address the login server listens on.", {}, 15),
			integer_key("realm.login_listen_port", 2500, 1, 65535, {}, restart, "Port the login server listens on."),
			text_key("realm.game_listen_ip", "0.0.0.0", restart, "Address the game server listens on.", {}, 15),
			integer_key("realm.game_listen_port", 9907, 1, 65535, {}, restart, "Port the game server listens on."),

			boolean_key("bots.enabled", false, restart,
				"Opens the bot host's port on 127.0.0.1 (and writes bots/bot_secret.key when missing)."),
			integer_key("bots.port", 9909, 1, 65535, {}, restart,
				"Port the bot host connects to, on 127.0.0.1 only; differs from the login and game ports."),
			boolean_key("bots.allow_probes", false, restart,
				"Lets the bot host's exploit finders probe this server (HH-0757): told to the bot host in the bot handshake, which runs no probe without it. Turn it on only on a server whose world may be broken."),

			integer_key("perf.report_seconds", 60, 0, 86400, "s", live,
				"Seconds between the performance log lines (tick, pass and split times, late ticks); 0 turns them off."),
			integer_key("perf.window_ticks", 3000, 100, 100000, "ticks", restart,
				"Ticks (20 ms each) the 95th percentile of the performance lines is taken over."),

			integer_key("tick.max_catch_up_ticks", 2, 0, 50, "ticks", live,
				"Ticks the main loop may fall behind and still make up, back to back; after a longer stall the missed ticks are dropped."),
		};
		for (std::string_view kind : database_keys)
		{
			keys.push_back(text_key(std::format("paths.databases.{}", kind), std::format("db/{}.db", kind), restart,
				std::format("The {} database file (Schemata, HH-0143).", kind)));
		}
		return keys;
	}

	const key_table& table()
	{
		static const key_table instance(server_keys(), {
			{"events", "Scheduled events (the crusade and apocalypse rows of gamedata.db event_schedule moved here)."},
			{"shops", "Shop stock sold only in some months (d-088)."},
			{"level_up_gold", "Gold given on reaching a new level (d-162): the 2.20 amounts by default."},
			{"logistics", "The chat and audit logs in logistics.db (HH-0148)."},
			{"notices", "Notice texts stay files; paths are relative to the server folder."},
			{"realm", "The realm's name and sockets: read once at boot."},
			{"bots", "The bot host's admission port (d-153): off unless the server's host turns it on."},
			{"perf", "Performance log lines (HH-0716): tick time, whole-pass time, late ticks and the split of a tick."},
			{"tick", "The main loop's 20 ms tick schedule (HH-0721)."},
			{"paths", "Files the server opens at boot."},
		}, {
			// the pre-HH-0145 server_config.json layout and the gamedata.db table the schedule came from
			{"raid_schedule", "'events.raid_schedule'"},
			{"event_schedule", "'events.crusade' and 'events.apocalypse'"},
		});
		return instance;
	}

	const std::vector<std::string>& template_header()
	{
		static const std::vector<std::string> header = {
			"Helbreath server configuration: the tracked template (staged/server/server.json), replaced on deploy.",
			"Do not edit it on a server. Put changes in server.local.json beside it: its keys lie over these.",
			"Comments like these are allowed. A wrong type or an out-of-range value refuses the whole file.",
			"[live] keys change with the console command 'reload config'; [needs a restart] keys at the next start.",
		};
		return header;
	}

	/// <summary>Returns the config file names joined for a log line, e.g. server.json + server.local.json.</summary>
	std::string joined_names(const std::vector<std::string>& files)
	{
		std::string names;
		for (const std::string& name : files)
			names += names.empty() ? name : " + " + name;
		return names;
	}

	/// <summary>Returns a path as one comparable file: absolute against the working directory, normalized, forward slashes.</summary>
	/// <remarks>Where the platform's paths use a backslash (Windows), the file systems the server runs on (NTFS, FAT) ignore case, so the text is lower-cased there; Linux file systems are case-sensitive and keep it. The test is the standard library's own separator, not a platform macro or API.</remarks>
	std::string comparable_path(std::string_view file)
	{
		std::error_code code;
		std::filesystem::path full = std::filesystem::absolute(std::filesystem::path(file), code);
		if (code)
			full = std::filesystem::path(file);
		std::string text = full.lexically_normal().generic_string();
		if constexpr (std::filesystem::path::preferred_separator == '\\')
		{
			std::transform(text.begin(), text.end(), text.begin(),
				[](unsigned char c) { return static_cast<char>(std::tolower(c)); });
		}
		return text;
	}

	/// <summary>Checks the rules between keys that the per-key ranges cannot say; source names the files the merged document came from.</summary>
	void check_relations(const json& document, std::string_view source, std::vector<std::string>& faults)
	{
		const auto at = [&document](std::string_view path) { return key_table::value_at(document, path)->get<int>(); };
		if (at("combat.min_hit_ratio") > at("combat.max_hit_ratio"))
			faults.push_back(std::format("{}: 'combat.min_hit_ratio' is above 'combat.max_hit_ratio'", source));
		if (at("character.base_stat_value") > at("character.max_stat_value"))
			faults.push_back(std::format("{}: 'character.base_stat_value' is above 'character.max_stat_value'", source));
		if (at("character.base_stat_value") + at("character.max_creation_stat_value") > creation_stat_cap)
			faults.push_back(std::format("{}: 'character.base_stat_value' plus 'character.max_creation_stat_value' is above {}, the most a creation stat can hold", source, creation_stat_cap));
		const long long pool = static_cast<long long>(at("character.max_level") - 1) * at("character.levelup_stat_gain") + at("character.creation_stat_points");
		if (pool > level_up_pool_cap)
			faults.push_back(std::format("{}: ('character.max_level' - 1) x 'character.levelup_stat_gain' + 'character.creation_stat_points' is {}, above {}, the most the stat pool can send", source, pool, level_up_pool_cap));
		if (at("character.creation_stat_points") > 6 * at("character.max_creation_stat_value"))
			faults.push_back(std::format("{}: 'character.creation_stat_points' is above six times 'character.max_creation_stat_value', so no creation could spend them", source));
		if (key_table::value_at(document, "bots.enabled")->get<bool>()
			&& (at("bots.port") == at("realm.login_listen_port") || at("bots.port") == at("realm.game_listen_port")))
			faults.push_back(std::format("{}: 'bots.port' is the login or game port", source));

		int previous_max_level = 0;
		for (const json& band : *key_table::value_at(document, "level_up_gold.bands"))
		{
			const int max_level = band["max_level"].get<int>();
			if (max_level <= previous_max_level)
			{
				faults.push_back(std::format("{}: 'level_up_gold.bands' must be in ascending 'max_level' order with no repeats ({} follows {})", source, max_level, previous_max_level));
				break;
			}
			previous_max_level = max_level;
		}

		// The four database files are distinct, and none is a legacy store: the generated gamedata.db / mapinfo.db,
		// or the per-account files player.db replaced (HH-0146), kept untouched until the user retires them.
		constexpr std::array<std::string_view, 2> legacy_stores = {"gamedata.db", "mapinfo.db"};
		const std::string account_store = comparable_path("accounts") + "/";
		for (std::size_t i = 0; i < database_keys.size(); ++i)
		{
			const std::string key = std::format("paths.databases.{}", database_keys[i]);
			const std::string file = key_table::value_at(document, key)->get<std::string>();
			if (file.empty())
			{
				faults.push_back(std::format("{}: '{}' is empty", source, key));
				continue;
			}
			const std::string full = comparable_path(file);
			for (std::size_t j = i + 1; j < database_keys.size(); ++j)
			{
				const std::string other = std::format("paths.databases.{}", database_keys[j]);
				if (full == comparable_path(key_table::value_at(document, other)->get<std::string>()))
					faults.push_back(std::format("{}: '{}' and '{}' name the same file", source, key, other));
			}
			for (std::string_view legacy : legacy_stores)
			{
				if (full == comparable_path(legacy))
					faults.push_back(std::format("{}: '{}' names the legacy store {}", source, key, legacy));
			}
			if (full.starts_with(account_store))
				faults.push_back(std::format("{}: '{}' is inside the account store accounts/", source, key));
		}
	}

	server_config to_values(const json& document)
	{
		const auto at = [&document](std::string_view path) -> const json& { return *key_table::value_at(document, path); };
		const auto number = [&at](std::string_view path) { return at(path).get<int>(); };
		const auto text = [&at](std::string_view path) { return at(path).get<std::string>(); };

		server_config cfg;
		cfg.drop_rates.primary = at("drop_rates.primary").get<float>();
		cfg.drop_rates.gold = at("drop_rates.gold").get<float>();
		cfg.drop_rates.secondary = at("drop_rates.secondary").get<float>();
		cfg.drop_rates.rep_modifier = number("drop_rates.rep_modifier");

		cfg.timing.client_timeout_ms = number("timing.client_timeout_ms");
		cfg.timing.stamina_regen_ms = number("timing.stamina_regen_ms");
		cfg.timing.poison_damage_ms = number("timing.poison_damage_ms");
		cfg.timing.health_regen_ms = number("timing.health_regen_ms");
		cfg.timing.mana_regen_ms = number("timing.mana_regen_ms");
		cfg.timing.hunger_consume_ms = number("timing.hunger_consume_ms");
		cfg.timing.summon_duration_ms = number("timing.summon_duration_ms");
		cfg.timing.autosave_ms = number("timing.autosave_ms");
		cfg.timing.ground_item_lifetime_ms = number("timing.ground_item_lifetime_ms");
		cfg.timing.online_cooldown_ms = number("timing.online_cooldown_ms");
		cfg.timing.online_delta_quiet_ms = number("timing.online_delta_quiet_ms");
		cfg.timing.spell_release_allowance_ms = number("timing.spell_release_allowance_ms");
		cfg.combat.enemy_kill_mode = text("combat.enemy_kill_mode");
		cfg.combat.enemy_kill_adjust = number("combat.enemy_kill_adjust");
		cfg.combat.slate_success_rate = number("combat.slate_success_rate");
		cfg.combat.min_hit_ratio = number("combat.min_hit_ratio");
		cfg.combat.max_hit_ratio = number("combat.max_hit_ratio");

		cfg.character.base_stat_value = number("character.base_stat_value");
		cfg.character.max_creation_stat_value = number("character.max_creation_stat_value");
		cfg.character.creation_stat_points = number("character.creation_stat_points");
		cfg.character.levelup_stat_gain = number("character.levelup_stat_gain");
		cfg.character.max_level = number("character.max_level");
		cfg.character.max_stat_value = number("character.max_stat_value");
		cfg.character.starting_luck = number("character.starting_luck");

		cfg.gameplay.nighttime_duration = number("gameplay.nighttime_duration");
		cfg.gameplay.grand_magic_mana_cost = number("gameplay.grand_magic_mana_cost");
		cfg.gameplay.max_construction_points = number("gameplay.max_construction_points");
		cfg.gameplay.max_summon_points = number("gameplay.max_summon_points");
		cfg.gameplay.max_war_contribution = number("gameplay.max_war_contribution");
		cfg.gameplay.max_bank_items = number("gameplay.max_bank_items");

		auto& raid = cfg.events.raid_schedule;
		raid.monday = static_cast<short>(number("events.raid_schedule.monday"));
		raid.tuesday = static_cast<short>(number("events.raid_schedule.tuesday"));
		raid.wednesday = static_cast<short>(number("events.raid_schedule.wednesday"));
		raid.thursday = static_cast<short>(number("events.raid_schedule.thursday"));
		raid.friday = static_cast<short>(number("events.raid_schedule.friday"));
		raid.saturday = static_cast<short>(number("events.raid_schedule.saturday"));
		raid.sunday = static_cast<short>(number("events.raid_schedule.sunday"));
		for (const json& entry : at("events.crusade"))
		{
			cfg.events.crusade.push_back({entry["day"].get<int>(), entry["hour"].get<int>(), entry["minute"].get<int>()});
		}
		for (const json& entry : at("events.apocalypse"))
		{
			cfg.events.apocalypse.push_back({entry["day"].get<int>(), entry["start_hour"].get<int>(),
				entry["start_minute"].get<int>(), entry["end_hour"].get<int>(), entry["end_minute"].get<int>()});
		}
		for (const json& entry : at("shops.seasonal_stock"))
		{
			cfg.shops.seasonal_stock.push_back({entry["item_id"].get<int>(), entry["first_month"].get<int>(),
				entry["last_month"].get<int>()});
		}

		cfg.level_up_gold.enabled = at("level_up_gold.enabled").get<bool>();
		for (const json& entry : at("level_up_gold.bands"))
			cfg.level_up_gold.bands.push_back({entry["max_level"].get<int>(), entry["gold"].get<int>()});

		cfg.logistics.retention_days = number("logistics.retention_days");

		cfg.notices.interval_ms = number("notices.interval_ms");
		cfg.notices.rotating_file = text("notices.rotating_file");
		cfg.notices.login_announcement_file = text("notices.login_announcement_file");

		cfg.realm.name = text("realm.name");
		cfg.realm.login_listen_ip = text("realm.login_listen_ip");
		cfg.realm.login_listen_port = number("realm.login_listen_port");
		cfg.realm.game_listen_ip = text("realm.game_listen_ip");
		cfg.realm.game_listen_port = number("realm.game_listen_port");

		cfg.bots.enabled = at("bots.enabled").get<bool>();
		cfg.bots.port = number("bots.port");
		cfg.bots.allow_probes = at("bots.allow_probes").get<bool>();

		cfg.perf.report_seconds = number("perf.report_seconds");
		cfg.perf.window_ticks = number("perf.window_ticks");

		cfg.tick.max_catch_up_ticks = number("tick.max_catch_up_ticks");

		for (std::size_t i = 0; i < database_keys.size(); ++i)
			cfg.paths.databases[i] = text(std::format("paths.databases.{}", database_keys[i]));
		return cfg;
	}

	/// <summary>Loads base and local files and checks the relations; logs the unknown keys.</summary>
	settings::candidate load_files()
	{
		const std::array files = {base_file, local_file};
		settings::candidate loaded = settings::load_candidate(table(), files);
		for (const std::string& note : loaded.unknown)
			hb::logger::warn("config: {}", note);
		for (const std::string& note : loaded.notes)
			hb::logger::log("config: {}", note);
		if (loaded.faults.empty())
			check_relations(loaded.document, joined_names(loaded.files), loaded.faults);
		return loaded;
	}

	bool write_template()
	{
		std::string error;
		if (!settings::write_text_atomic(base_file, table().commented_template(template_header()), error))
		{
			hb::logger::error("config: cannot write the template {}: {}", base_file.generic_string(), error);
			return false;
		}
		hb::logger::warn("config: {} was missing - wrote the commented defaults", base_file.generic_string());
		return true;
	}

	/// <summary>Returns the legacy file's path for a table key.</summary>
	/// <remarks>Every key kept its path except the raid schedule, now under events.</remarks>
	std::string legacy_path_of(std::string_view path)
	{
		constexpr std::string_view moved = "events.raid_schedule.";
		if (path.starts_with(moved))
			return std::format("raid_schedule.{}", path.substr(moved.size()));
		return std::string(path);
	}

	void collect_leaves(const json& object, const std::string& prefix, std::vector<std::string>& out)
	{
		for (auto it = object.begin(); it != object.end(); ++it)
		{
			const std::string path = prefix + it.key();
			if (it.value().is_object())
				collect_leaves(it.value(), path + ".", out);
			else if (!it.value().is_null())
				out.push_back(path);
		}
	}

	/// <summary>Imports the legacy server_config.json once: the values that differ from the template, plus the legacy notice files when present, are written to server.local.json.</summary>
	/// <tags>legacy import</tags>
	/// <remarks>One-time import (HH-0145). The legacy file is never changed.</remarks>
	bool import_legacy(const json& base_document)
	{
		std::ifstream stream(legacy_file, std::ios::binary);
		json legacy;
		try
		{
			legacy = json::parse(stream, nullptr, true, true);
		}
		catch (const std::exception& error)
		{
			hb::logger::error("config REFUSED: {} cannot be imported (not valid JSON - {}). Fix or move it, then start "
				"again.", legacy_file.generic_string(), error.what());
			return false;
		}
		if (!legacy.is_object())
		{
			hb::logger::error("config REFUSED: {} cannot be imported (it does not hold one object)",
				legacy_file.generic_string());
			return false;
		}

		json local = json::object();
		std::vector<std::string> carried;
		std::vector<std::string> legacy_leaves;
		collect_leaves(legacy, {}, legacy_leaves);
		std::vector<std::string> mapped;
		for (const key_spec& spec : table().keys())
		{
			const std::string old_path = legacy_path_of(spec.path);
			const json* old_value = key_table::value_at(legacy, old_path);
			if (old_value == nullptr || old_value->is_null())
				continue;
			mapped.push_back(old_path);
			if (*old_value != *key_table::value_at(base_document, spec.path))
			{
				key_table::set_value(local, spec.path, *old_value);
				carried.push_back(std::format("{} = {}", spec.path, key_table::shown_value(spec, *old_value)));
			}
		}
		// the notice files were read from gameconfigs/ before; keep a server's own texts where they are
		const std::array<std::pair<std::string_view, std::string_view>, 2> legacy_notices = {{
			{"notices.rotating_file", "gameconfigs/notice.txt"},
			{"notices.login_announcement_file", "gameconfigs/noticement.txt"},
		}};
		for (const auto& [path, old_file] : legacy_notices)
		{
			std::error_code code;
			if (std::filesystem::exists(old_file, code))
			{
				key_table::set_value(local, path, std::string(old_file));
				carried.push_back(std::format("{} = \"{}\"", path, old_file));
			}
		}

		const std::string header = std::format(
			"// Local overrides of server.json: only the keys this server changes. Untracked; deploy never touches it.\n"
			"// Imported once from {} (HH-0145); that file is no longer read and was left as it was.\n",
			legacy_file.generic_string());
		std::string error;
		if (!settings::write_text_atomic(local_file, header + local.dump(1, '\t') + "\n", error))
		{
			hb::logger::error("config REFUSED: cannot write {}: {}", local_file.generic_string(), error);
			return false;
		}
		const std::string marker = std::format("{} was imported into {} (HH-0145). While this file exists it is "
			"not imported again; delete this file to import it once more.\n", legacy_file.generic_string(),
			local_file.generic_string());
		if (!settings::write_text_atomic(import_marker_file, marker, error))
		{
			hb::logger::error("config REFUSED: cannot write {}: {}", import_marker_file.generic_string(), error);
			return false;
		}
		hb::logger::warn("config: imported {} into {} ({} value(s) differ from the template)",
			legacy_file.generic_string(), local_file.generic_string(), carried.size());
		for (const std::string& line : carried)
			hb::logger::log("config: imported {}", line);
		for (const std::string& leaf : legacy_leaves)
		{
			if (std::find(mapped.begin(), mapped.end(), leaf) == mapped.end())
				hb::logger::warn("config: not imported '{}' from {} - nothing reads it any more", leaf,
					legacy_file.generic_string());
		}
		return true;
	}

	void log_refusal(const settings::candidate& loaded, std::string_view consequence)
	{
		for (const std::string& fault : loaded.faults)
			hb::logger::error("config REFUSED: {}", fault);
		hb::logger::error("config REFUSED: {} fault(s) - {}", loaded.faults.size(), consequence);
	}

	std::optional<loaded_server_config> load_server_config_at_boot()
	{
		const auto exists = [](const std::filesystem::path& file) -> std::optional<bool>
		{
			std::error_code code;
			const bool found = std::filesystem::exists(file, code);
			if (code)
			{
				hb::logger::error("config REFUSED: {}: cannot be checked - {}", file.generic_string(), code.message());
				return std::nullopt;
			}
			return found;
		};
		const std::optional<bool> has_base = exists(base_file);
		const std::optional<bool> has_local = exists(local_file);
		const std::optional<bool> has_legacy = exists(legacy_file);
		const std::optional<bool> has_marker = exists(import_marker_file);
		if (!has_base || !has_local || !has_legacy || !has_marker)
			return std::nullopt;
		if (!*has_base && !write_template())
			return std::nullopt;

		std::error_code regular_code;
		if (*has_local && *has_marker && std::filesystem::is_regular_file(local_file, regular_code))
		{
			// an emptied override after an import has lost the imported values
			std::ifstream stream(local_file, std::ios::binary);
			const std::string text((std::istreambuf_iterator<char>(stream)), std::istreambuf_iterator<char>());
			if (stream && settings::is_blank_text(text))
			{
				hb::logger::warn("config: {} is empty but {} says it was imported; the imported values are gone. Delete "
					"both files to import {} again.", local_file.generic_string(), import_marker_file.generic_string(),
					legacy_file.generic_string());
			}
		}
		if (!*has_local && *has_legacy && *has_marker)
		{
			hb::logger::warn("config: {} was imported before ({} exists); not importing it again",
				legacy_file.generic_string(), import_marker_file.generic_string());
		}
		if (!*has_local && *has_legacy && !*has_marker)
		{
			const std::array base_only = {base_file};
			const settings::candidate from_base = settings::load_candidate(table(), base_only);
			if (!from_base.faults.empty())
			{
				log_refusal(from_base, "the server will not start. Fix the file and start it again.");
				return std::nullopt;
			}
			if (!import_legacy(from_base.document))
				return std::nullopt;
		}

		const settings::candidate loaded = load_files();
		if (!loaded.faults.empty())
		{
			log_refusal(loaded, "the server will not start on a config it cannot read. Fix the file(s) and start it again.");
			return std::nullopt;
		}

		hb::logger::log("config loaded: {}", joined_names(loaded.files));
		if (loaded.files.size() > 1)
		{
			const std::array base_only = {base_file};
			const settings::candidate from_base = settings::load_candidate(table(), base_only);
			for (const std::string& line : settings::override_lines(table(), from_base.document, loaded.document,
				local_file.generic_string()))
				hb::logger::log("{}", line);
		}
		return loaded_server_config{to_values(loaded.document), loaded.document.dump()};
	}

	std::optional<loaded_server_config> reload_server_config_files(const loaded_server_config& current)
	{
		settings::candidate loaded = load_files();
		if (!loaded.faults.empty())
		{
			log_refusal(loaded, "the running config is kept.");
			return std::nullopt;
		}

		const json running = json::parse(current.document);
		for (const settings::key_change& change : table().diff(running, loaded.document))
		{
			const std::string before = key_table::shown_value(*change.spec, change.before);
			const std::string after = key_table::shown_value(*change.spec, change.after);
			if (change.spec->reload == reload_class::restart)
			{
				hb::logger::warn("config: {} changed ({} -> {}) but needs a restart; running with {}", change.spec->path,
					before, after, before);
				key_table::set_value(loaded.document, change.spec->path, change.before);
			}
			else
			{
				hb::logger::log("config: {} = {} (was {})", change.spec->path, after, before);
			}
		}
		return loaded_server_config{to_values(loaded.document), loaded.document.dump()};
	}

	bool write_config_template(const std::filesystem::path& file, std::string& error)
	{
		return settings::write_text_atomic(file, table().commented_template(template_header()), error);
	}
}

namespace hb::server::config
{

using namespace hb::shared::net;
using namespace hb::server::net;
namespace health = hb::server::action::health;
namespace hp_cause = hb::server::action::hp_cause;

/// <summary>The level-up points the level and stats leave, as a config change sets them; sends nothing.</summary>
static void recalculate_levelup_pool(const CGame& game, CClient& client)
{
	const int stats = client.m_str + client.m_dex + client.m_vit + client.m_int + client.m_mag + client.m_charisma;
	client.m_levelup_pool = (std::max)((client.m_level - 1) * game.m_levelup_stat_gain - (stats - game.m_base_stat_total), 0);
}

/// <summary>Sets all six stats to the base value and the pool to match the level; sends nothing.</summary>
static void reset_stats_to_base(const CGame& game, CClient& client)
{
	const int base = game.m_base_stat_value;
	client.m_str = base;
	client.m_int = base;
	client.m_vit = base;
	client.m_dex = base;
	client.m_mag = base;
	client.m_charisma = base;
	client.m_levelup_pool = (std::max)((client.m_level - 1) * game.m_levelup_stat_gain - (base * 6 - game.m_base_stat_total), 0);
}

/// <summary>Clamps a level above the cap and resets its stats; sends nothing, and true when it changed anything.</summary>
static bool clamp_level(const CGame& game, CClient& client, int new_max)
{
	if (client.m_level <= new_max) return false;
	client.m_level = new_max;
	reset_stats_to_base(game, client);
	return true;
}

/// <summary>Clamps each stat above the cap and returns the points to the pool; sends nothing, and true when it changed anything.</summary>
static bool clamp_stats(CClient& client, int new_max)
{
	bool clamped = false;
	for (int* stat : {&client.m_str, &client.m_int, &client.m_vit, &client.m_dex, &client.m_mag, &client.m_charisma})
	{
		if (*stat > new_max)
		{
			client.m_levelup_pool += (*stat - new_max);
			*stat = new_max;
			clamped = true;
		}
	}
	return clamped;
}

void enforce_max_level(CGame& game, int new_max)
{
	int base = game.m_base_stat_value;
	int gain = game.m_levelup_stat_gain;
	int base_total = game.m_base_stat_total;
	int online_count = 0;

	for (int i = 1; i < hb::server::config::MaxClients; i++)
	{
		if (game.m_client_list[i] == nullptr) continue;
		if (!game.m_client_list[i]->m_is_init_complete) continue;
		if (!clamp_level(game, *game.m_client_list[i], new_max)) continue;

		reprocess_online_player(game, i);
		g_login->local_save_player_data(i);
		online_count++;
	}

	game.m_unsaved_sessions->for_each_parked([&](CClient& client) {
		if (clamp_level(game, client, new_max)) recalculate_levelup_pool(game, client);
	});

	if (online_count > 0)
		hb::logger::log("enforce_max_level: clamped {} online character(s) to level {}", online_count, new_max);

	int offline_count = 0;
	if (hb::server::db::player_db* db = hb::server::db::open_player_database())
	{
		const char* sql =
			"UPDATE characters SET "
			"level = ?1, str = ?2, intl = ?2, vit = ?2, dex = ?2, mag = ?2, chr = ?2, "
			"lu_pool = (?1 - 1) * ?3 - (?2 * 6 - ?4) "
			"WHERE level > ?1";

		auto stmt = db->prepare(sql);
		if (stmt)
		{
			const bool bound = stmt->bind_int(1, new_max) == hb::server::db::player_ok
				&& stmt->bind_int(2, base) == hb::server::db::player_ok
				&& stmt->bind_int(3, gain) == hb::server::db::player_ok
				&& stmt->bind_int(4, base_total) == hb::server::db::player_ok;
			if (bound && stmt->step() == hb::server::db::player_done)
				offline_count = db->changes();
			stmt.reset();
		}
	}

	if (offline_count > 0)
		hb::logger::log("enforce_max_level: clamped {} offline character(s) to level {}", offline_count, new_max);
}

void enforce_max_stat_value(CGame& game, int new_max)
{
	int online_count = 0;

	for (int i = 1; i < hb::server::config::MaxClients; i++)
	{
		if (game.m_client_list[i] == nullptr) continue;
		if (!game.m_client_list[i]->m_is_init_complete) continue;

		if (clamp_stats(*game.m_client_list[i], new_max))
		{
			reprocess_online_player(game, i);
			g_login->local_save_player_data(i);
			online_count++;
		}
	}

	game.m_unsaved_sessions->for_each_parked([&](CClient& client) {
		if (clamp_stats(client, new_max)) recalculate_levelup_pool(game, client);
	});

	if (online_count > 0)
		hb::logger::log("enforce_max_stat_value: clamped {} online character(s) to max stat {}", online_count, new_max);

	int offline_count = 0;
	if (hb::server::db::player_db* db = hb::server::db::open_player_database())
	{
		const char* sql =
			"UPDATE characters SET "
			"lu_pool = lu_pool "
			"+ CASE WHEN str > ?1 THEN str - ?1 ELSE 0 END "
			"+ CASE WHEN intl > ?1 THEN intl - ?1 ELSE 0 END "
			"+ CASE WHEN vit > ?1 THEN vit - ?1 ELSE 0 END "
			"+ CASE WHEN dex > ?1 THEN dex - ?1 ELSE 0 END "
			"+ CASE WHEN mag > ?1 THEN mag - ?1 ELSE 0 END "
			"+ CASE WHEN chr > ?1 THEN chr - ?1 ELSE 0 END, "
			"str = MIN(str, ?1), intl = MIN(intl, ?1), vit = MIN(vit, ?1), "
			"dex = MIN(dex, ?1), mag = MIN(mag, ?1), chr = MIN(chr, ?1) "
			"WHERE str > ?1 OR intl > ?1 OR vit > ?1 OR dex > ?1 OR mag > ?1 OR chr > ?1";

		auto stmt = db->prepare(sql);
		if (stmt)
		{
			if (stmt->bind_int(1, new_max) == hb::server::db::player_ok && stmt->step() == hb::server::db::player_done)
				offline_count = db->changes();
			stmt.reset();
		}
	}

	if (offline_count > 0)
		hb::logger::log("enforce_max_stat_value: clamped {} offline character(s) to max stat {}", offline_count, new_max);
}

void enforce_base_stat_value(CGame& game)
{
	int base = game.m_base_stat_value;
	int gain = game.m_levelup_stat_gain;
	int base_total = game.m_base_stat_total;
	int online_count = 0;

	for (int i = 1; i < hb::server::config::MaxClients; i++)
	{
		if (game.m_client_list[i] == nullptr) continue;
		if (!game.m_client_list[i]->m_is_init_complete) continue;

		reset_stats_to_base(game, *game.m_client_list[i]);

		reprocess_online_player(game, i);
		g_login->local_save_player_data(i);
		online_count++;
	}

	game.m_unsaved_sessions->for_each_parked([&](CClient& client) {
		reset_stats_to_base(game, client);
		recalculate_levelup_pool(game, client);
	});

	if (online_count > 0)
		hb::logger::log("enforce_base_stat_value: reset {} online character(s) to base stat {}", online_count, base);

	int offline_count = 0;
	if (hb::server::db::player_db* db = hb::server::db::open_player_database())
	{
		const char* sql =
			"UPDATE characters SET "
			"str = ?1, intl = ?1, vit = ?1, dex = ?1, mag = ?1, chr = ?1, "
			"lu_pool = MAX(0, (level - 1) * ?2 - (?1 * 6 - ?3))";

		auto stmt = db->prepare(sql);
		if (stmt)
		{
			const bool bound = stmt->bind_int(1, base) == hb::server::db::player_ok
				&& stmt->bind_int(2, gain) == hb::server::db::player_ok
				&& stmt->bind_int(3, base_total) == hb::server::db::player_ok;
			if (bound && stmt->step() == hb::server::db::player_done)
				offline_count = db->changes();
			stmt.reset();
		}
	}

	if (offline_count > 0)
		hb::logger::log("enforce_base_stat_value: reset {} offline character(s) to base stat {}", offline_count, base);
}

void reprocess_online_player(CGame& game, int client_h)
{
	auto* p = game.m_client_list[client_h];
	if (p == nullptr) return;

	game.m_item_manager->apply_stat_change(client_h);

	recalculate_levelup_pool(game, *p);

	int max_hp = hb::server::player_stats::get_max_hp(game, client_h);
	int max_mp = hb::server::player_stats::get_max_mp(game, client_h);
	int max_sp = hb::server::player_stats::get_max_sp(game, client_h);
	health::limit_to(game, health::player(client_h), max_hp);
	if (p->m_mp > max_mp) p->m_mp = max_mp;
	if (p->m_sp > max_sp) p->m_sp = max_sp;

	game.send_notify_msg(0, client_h, Notify::ForceMasteryRefresh, 0, 0, 0, 0);

	game.send_notify_msg(0, client_h, Notify::ForceStatRefresh, 0, 0, 0, 0);
	game.send_notify_msg(0, client_h, Notify::LevelUpPoints, 0, 0, 0, 0);

	hb::server::notify_sender::send_notice(game, client_h, "notice.server.config_updated");
}

void send_server_config_update(CGame& game)
{
	hb::net::PacketServerConfigUpdate pkt{};
	pkt.header.msg_id = MsgId::ServerConfigUpdate;
	pkt.header.msg_type = MsgType::Confirm;
	pkt.max_stats = static_cast<int16_t>(game.m_max_stat_value);
	pkt.max_level = static_cast<int32_t>(game.m_max_level);
	pkt.max_bank_items = static_cast<int16_t>(game.m_max_bank_items);
	pkt.base_stat_value = static_cast<int16_t>(game.m_base_stat_value);
	pkt.max_creation_stat_value = static_cast<int16_t>(game.m_max_creation_stat_value);
	pkt.creation_stat_points = static_cast<int16_t>(game.m_creation_stat_points);

	int count = 0;
	for (int i = 1; i < MaxClients; i++)
	{
		if (game.m_client_list[i] == nullptr) continue;
		if (!game.m_client_list[i]->m_is_init_complete) continue;
		game.m_client_list[i]->m_socket->send_msg(reinterpret_cast<char*>(&pkt), sizeof(pkt));
		count++;
	}

	hb::logger::log("Server config update pushed to {} client(s)", count);
}

void apply_server_config(CGame& game, const hb::server::config::server_config& cfg)
{
	game.m_primary_drop_rate = cfg.drop_rates.primary;
	game.m_gold_drop_rate = cfg.drop_rates.gold;
	game.m_secondary_drop_rate = cfg.drop_rates.secondary;
	game.m_rep_drop_modifier = static_cast<char>(cfg.drop_rates.rep_modifier);

	hb::server::db::set_logistics_retention_days(cfg.logistics.retention_days);

	game.m_client_timeout = cfg.timing.client_timeout_ms;
	game.m_stamina_regen_interval = cfg.timing.stamina_regen_ms;
	game.m_poison_damage_interval = cfg.timing.poison_damage_ms;
	game.m_health_regen_interval = cfg.timing.health_regen_ms;
	game.m_mana_regen_interval = cfg.timing.mana_regen_ms;
	game.m_hunger_consume_interval = cfg.timing.hunger_consume_ms;
	game.m_summon_creature_duration = cfg.timing.summon_duration_ms;
	game.m_autosave_interval = cfg.timing.autosave_ms;

	game.m_enemy_kill_mode = (cfg.combat.enemy_kill_mode == "deathmatch");
	game.m_enemy_kill_adjust = cfg.combat.enemy_kill_adjust;
	game.m_slate_success_rate = static_cast<short>(cfg.combat.slate_success_rate);
	game.m_minimum_hit_ratio = cfg.combat.min_hit_ratio;
	game.m_maximum_hit_ratio = cfg.combat.max_hit_ratio;

	game.m_base_stat_value = cfg.character.base_stat_value;
	game.m_max_creation_stat_value = cfg.character.max_creation_stat_value;
	game.m_creation_stat_points = cfg.character.creation_stat_points;
	game.m_base_stat_total = game.m_base_stat_value * 6 + game.m_creation_stat_points;
	game.m_levelup_stat_gain = cfg.character.levelup_stat_gain;
	game.m_max_level = cfg.character.max_level;
	game.m_max_stat_value = cfg.character.max_stat_value;

	game.m_nighttime_duration = cfg.gameplay.nighttime_duration;
	game.m_grand_magic_mana_consumption = cfg.gameplay.grand_magic_mana_cost;
	game.m_max_construction_points = cfg.gameplay.max_construction_points;
	game.m_max_summon_points = cfg.gameplay.max_summon_points;
	game.m_max_war_contribution = cfg.gameplay.max_war_contribution;
	game.m_max_bank_items = cfg.gameplay.max_bank_items;

	// Raid schedule (force-recall minutes per day)
	const auto& raid = cfg.events.raid_schedule;
	game.m_raid_time_monday = raid.monday;
	game.m_raid_time_tuesday = raid.tuesday;
	game.m_raid_time_wednesday = raid.wednesday;
	game.m_raid_time_thursday = raid.thursday;
	game.m_raid_time_friday = raid.friday;
	game.m_raid_time_saturday = raid.saturday;
	game.m_raid_time_sunday = raid.sunday;

	// Event schedule (was gamedata.db event_schedule); the key table caps the list lengths at the array sizes
	static_assert(hb::server::config::max_crusade_starts == MaxSchedule);
	static_assert(hb::server::config::max_seasonal_item_id == MaxItemTypes - 1);
	for (int i = 0; i < MaxSchedule; i++)
	{
		const bool set = i < static_cast<int>(cfg.events.crusade.size());
		game.m_crusade_war_schedule[i].day = set ? cfg.events.crusade[i].day : -1;
		game.m_crusade_war_schedule[i].hour = set ? cfg.events.crusade[i].hour : -1;
		game.m_crusade_war_schedule[i].minute = set ? cfg.events.crusade[i].minute : -1;
	}

	std::snprintf(game.m_realm_name, sizeof(game.m_realm_name), "%s", cfg.realm.name.c_str());
	std::snprintf(game.m_login_listen_ip, sizeof(game.m_login_listen_ip), "%s", cfg.realm.login_listen_ip.c_str());
	game.m_login_listen_port = cfg.realm.login_listen_port;
	std::snprintf(game.m_game_listen_ip, sizeof(game.m_game_listen_ip), "%s", cfg.realm.game_listen_ip.c_str());
	game.m_game_listen_port = cfg.realm.game_listen_port;
}

void adopt_server_config(CGame& game, hb::server::config::loaded_server_config loaded)
{
	game.m_loaded_server_config = std::move(loaded);
	game.m_server_config_fresh = true;
}

bool reload_server_config(CGame& game)
{
	// A refused file keeps the running config; restart-class keys keep their running values (both logged)
	auto reloaded = reload_server_config_files(game.m_loaded_server_config);
	if (!reloaded)
	{
		hb::logger::error("Config reload refused; the running config is unchanged");
		return false;
	}
	game.m_loaded_server_config = std::move(*reloaded);

	// Capture old limits before applying to detect changes
	int old_max_level = game.m_max_level;
	int old_max_stat = game.m_max_stat_value;
	int old_base_stat = game.m_base_stat_value;

	apply_server_config(game, game.m_loaded_server_config.values);

	// Enforce new limits on existing characters
	// Base stat change requires full reset (level first if needed, then base, then stat cap)
	if (game.m_base_stat_value != old_base_stat)
		hb::server::config::enforce_base_stat_value(game);
	else if (game.m_max_level < old_max_level)
		hb::server::config::enforce_max_level(game, game.m_max_level);
	if (game.m_max_stat_value < old_max_stat)
		hb::server::config::enforce_max_stat_value(game, game.m_max_stat_value);

	hb::server::config::send_server_config_update(game);

	hb::logger::log("Server config reloaded");
	return true;
}

} // namespace hb::server::config
