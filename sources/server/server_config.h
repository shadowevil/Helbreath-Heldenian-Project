#pragma once

#include <array>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

class CGame;

// Server configuration (HH-0145): a tracked, commented template `server.json` and an untracked `server.local.json`
// whose keys lie over it. The key table in server_config.cpp gives every key's type, default, range, unit and reload
// class; a fault in either file refuses the whole load.
namespace hb::server::config
{
	// Capacities of the event lists; max_crusade_starts is game.h MaxSchedule (checked there).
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

	/// <summary>Most entries the shops.seasonal_stock list takes.</summary>
	/// <tags>shop, season, config</tags>
	inline constexpr int max_seasonal_stock = 64;

	/// <summary>Highest item id a shops.seasonal_stock entry takes: game.h MaxItemTypes less one (checked there).</summary>
	/// <tags>shop, season, config</tags>
	inline constexpr int max_seasonal_item_id = 4999;

	/// <summary>An item the shops sell only from first_month to last_month (1 = January); a window may wrap past December.</summary>
	/// <tags>shop, season, holiday</tags>
	struct seasonal_window
	{
		int item_id = 0;
		int first_month = 1;
		int last_month = 12;
	};

	/// <summary>Whether shops sell item_id in month (1 to 12): an item with no seasonal entry is sold all year (d-088, HH-0325).</summary>
	/// <tags>shop, season, holiday</tags>
	/// <remarks>An item with several entries is sold inside any of them.</remarks>
	[[nodiscard]] inline bool is_sold_in_month(const std::vector<seasonal_window>& seasons, int item_id, int month)
	{
		bool seasonal = false;
		for (const seasonal_window& season : seasons)
		{
			if (season.item_id != item_id)
				continue;
			seasonal = true;
			const bool in_window = (season.first_month <= season.last_month)
				? (month >= season.first_month && month <= season.last_month)
				: (month >= season.first_month || month <= season.last_month);
			if (in_window)
				return true;
		}
		return !seasonal;
	}

	/// <summary>Most bands the level_up_gold.bands list takes.</summary>
	/// <tags>level up, gold, config</tags>
	inline constexpr int max_level_up_gold_bands = 64;

	/// <summary>Most gold one level-up band pays: the item count travels as an int16_t on the wire (item.h count_to_v2).</summary>
	/// <tags>level up, gold, config</tags>
	inline constexpr int max_level_up_gold = 32767;

	/// <summary>One level-up gold band: levels up to max_level (and above the previous band) are paid gold each.</summary>
	/// <tags>level up, gold, config</tags>
	struct level_up_gold_band
	{
		int max_level = 0;
		int gold = 0;
	};

	/// <summary>Gold given on reaching level: the first band whose max_level is at least level pays; 0 above every band or when disabled (d-162, HH-0659).</summary>
	/// <tags>level up, gold, config</tags>
	/// <remarks>The bands are validated ascending by max_level on load.</remarks>
	[[nodiscard]] inline int level_up_gold_for(bool enabled, const std::vector<level_up_gold_band>& bands, int level)
	{
		if (!enabled)
			return 0;
		for (const level_up_gold_band& band : bands)
		{
			if (level <= band.max_level)
				return band.gold;
		}
		return 0;
	}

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
			int ground_item_lifetime_ms = 0;   // d-206: a ground item is deleted after lying this long
			int online_cooldown_ms = 0;   // /online, everyone; also the open list's auto-refresh (HH-0676)
			int online_delta_quiet_ms = 0;   // no join/leave deltas this long before a refresh is due
			int spell_release_allowance_ms = 0;   // HH-0469 (d-100): the release's burst allowance (action_state::take_precast)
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
			std::vector<seasonal_window> seasonal_stock;
		} shops;

		struct
		{
			bool enabled = false;
			std::vector<level_up_gold_band> bands;
		} level_up_gold;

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

		/// <summary>The bot host's loopback admission port (HH-0651, d-153): off unless the server's host turns it on.</summary>
		struct
		{
			bool enabled = false;
			int port = 0;
			bool allow_probes = false; // HH-0757: exploit probes may run here; sent in the bot handshake
		} bots;

		/// <summary>The performance log lines (HH-0716, server_perf.h).</summary>
		struct
		{
			int report_seconds = 60;
			int window_ticks = 3000;
		} perf;

		/// <summary>The main loop's tick schedule (HH-0721, tick_pacer.h).</summary>
		struct
		{
			int max_catch_up_ticks = 2;
		} tick;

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

	/// <summary>Loads the config at boot from the working directory: writes the commented template when server.json is missing, imports a legacy server_config.json once into server.local.json, then loads both.</summary>
	/// <tags>boot</tags>
	/// <remarks>Returns nullopt after logging every fault; the server must not start.</remarks>
	[[nodiscard]] std::optional<loaded_server_config> load_server_config_at_boot();

	/// <summary>Reloads the config by reading both files again; nullopt (logged) keeps the running config.</summary>
	/// <tags>reload</tags>
	/// <remarks>Live keys take their new values; a changed restart key keeps its running value and is logged as needing a restart.</remarks>
	[[nodiscard]] std::optional<loaded_server_config> reload_server_config_files(const loaded_server_config& current);

	/// <summary>Writes the commented template (what a missing server.json is created from) to file and returns true; on failure fills error.</summary>
	/// <tags>template</tags>
	/// <remarks>Touches no database or socket and does not log: the --write-config-template flag uses it so a check can diff the result against staged/server/server.json (HH-0156).</remarks>
	[[nodiscard]] bool write_config_template(const std::filesystem::path& file, std::string& error);
}

namespace hb::server::config
{

void enforce_max_level(CGame& game, int new_max);

void enforce_max_stat_value(CGame& game, int new_max);

void enforce_base_stat_value(CGame& game);

void reprocess_online_player(CGame& game, int client_h);

void send_server_config_update(CGame& game);

void apply_server_config(CGame& game, const hb::server::config::server_config& cfg);

/// <summary>Takes the config loaded at boot (wmain); init() applies it.</summary>
void adopt_server_config(CGame& game, hb::server::config::loaded_server_config loaded);

bool reload_server_config(CGame& game);

} // namespace hb::server::config
