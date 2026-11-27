#pragma once

#include <array>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

// Server configuration (HH-0145): a tracked, commented template `server.json` and an untracked `server.local.json`
// whose keys lie over it. The key table in server_config.cpp gives every key's type, default, range, unit and reload
// class; a fault in either file refuses the whole load.
namespace hb::server::config
{
	// Capacities of the schedule arrays (game.h MaxSchedule / MaxApocalypse; checked there).
	inline constexpr int max_crusade_starts = 10;
	inline constexpr int max_apocalypse_windows = 7;
	// CGame::m_level_exp_table's size. The game reads it at level + 1, so the highest level the key table allows is
	// two below it.
	inline constexpr int level_exp_table_size = 1000;
	inline constexpr int max_level_cap = level_exp_table_size - 2;

	// One crusade start (day of the week 0 = Sunday).
	struct crusade_start
	{
		int day = 0;
		int hour = 0;
		int minute = 0;
	};

	// One apocalypse window: it opens and closes on the same day.
	struct apocalypse_window
	{
		int day = 0;
		int start_hour = 0;
		int start_minute = 0;
		int end_hour = 0;
		int end_minute = 0;
	};

	// The values the game reads. Defaults live in the key table, not here.
	struct server_config
	{
		struct
		{
			float primary = 0.0f;
			float gold = 0.0f;
			float secondary = 0.0f;
			int rep_modifier = 0;
		} drop_rates;

		struct
		{
			int client_timeout_ms = 0;
			int stamina_regen_ms = 0;
			int poison_damage_ms = 0;
			int health_regen_ms = 0;
			int mana_regen_ms = 0;
			int hunger_consume_ms = 0;
			int summon_duration_ms = 0;
			int autosave_ms = 0;
			int lag_protection_ms = 0;
		} timing;

		struct
		{
			std::string enemy_kill_mode;
			int enemy_kill_adjust = 0;
			int slate_success_rate = 0;
			int min_hit_ratio = 0;
			int max_hit_ratio = 0;
		} combat;

		struct
		{
			int base_stat_value = 0;
			int max_creation_stat_value = 0;
			int creation_stat_points = 0;
			int levelup_stat_gain = 0;
			int max_level = 0;
			int max_stat_value = 0;
			int starting_luck = 0;
		} character;

		struct
		{
			int nighttime_duration = 0;
			int grand_magic_mana_cost = 0;
			int max_construction_points = 0;
			int max_summon_points = 0;
			int max_war_contribution = 0;
			int max_bank_items = 0;
		} gameplay;

		struct
		{
			// Force-recall minutes per day of the week (-1 = none).
			struct
			{
				short monday = 0;
				short tuesday = 0;
				short wednesday = 0;
				short thursday = 0;
				short friday = 0;
				short saturday = 0;
				short sunday = 0;
			} raid_schedule;
			std::vector<crusade_start> crusade;
			std::vector<apocalypse_window> apocalypse;
		} events;

		struct
		{
			int retention_days = 0;
		} logistics;

		struct
		{
			int interval_ms = 0;
			std::string rotating_file;
			std::string login_announcement_file;
		} notices;

		struct
		{
			std::string name;
			std::string login_listen_ip;
			int login_listen_port = 0;
			std::string game_listen_ip;
			int game_listen_port = 0;
		} realm;

		struct
		{
			// gamedata, player, world, logistics (hb::server::db::schema_kind order)
			std::array<std::string, 4> databases;
		} paths;
	};

	// A loaded configuration: the values and the merged document they came from (JSON text, for the reload diff).
	struct loaded_server_config
	{
		server_config values;
		std::string document;
	};

	// What the server exits with when it refuses its config files at boot (sysexits' EX_CONFIG).
	inline constexpr int config_refused_exit_code = 78;

	// The boot load, from the working directory: writes the commented template when server.json is missing, imports
	// a legacy server_config.json once into server.local.json, then loads both. nullopt after logging every fault:
	// the server must not start.
	[[nodiscard]] std::optional<loaded_server_config> load_server_config_at_boot();

	// `reload config`: loads both files again. nullopt (logged) keeps the running config. Live keys take their new
	// values; a changed restart key keeps its running value and is logged as needing a restart.
	[[nodiscard]] std::optional<loaded_server_config> reload_server_config_files(const loaded_server_config& current);

	// Create gameconfigs/ and its default files (an empty bannedlist.cfg) when missing.
	// Existing files are never touched. Returns false (and logs) when one cannot be created.
	bool ensure_game_config_defaults();

	// Write the commented template (what a missing server.json is created from) to `file` and return true; on
	// failure fill `error`. Touches no database or socket and does not log: the `--write-config-template` flag
	// uses it so a check can diff the result against staged/server/server.json (HH-0156).
	[[nodiscard]] bool write_config_template(const std::filesystem::path& file, std::string& error);
}
