// bot_brain_check.h: --brain-check (HH-0655 plan section 7): the brain's pure parts checked against the real game data, no server.

#pragma once

#include "bot_config.h"
#include "log.h"
#include <filesystem>
#include <string>
#include <string_view>

namespace hb::bot_host
{

class game_data;

/// <summary>Counts the checks and logs each: PASS at info, FAIL at error.</summary>
class check_list
{
public:
	void expect(bool passed, std::string_view what, const std::string& detail = {})
	{
		++m_checks;
		if (passed)
		{
			hb::logger::log("brain-check PASS {}{}{}", what, detail.empty() ? "" : ": ", detail);
			return;
		}
		++m_failures;
		hb::logger::error("brain-check FAIL {}{}{}", what, detail.empty() ? "" : ": ", detail);
	}

	int checks() const { return m_checks; }
	int failures() const { return m_failures; }

private:
	int m_checks = 0;
	int m_failures = 0;
};

/// <summary>HH-0670's checks (bot_social_check.cpp): templates, intents, rate limits, party answers, trade values and verdicts, the
/// offer-revision swap guard, the exchange and party parsers, and intelligence 1.0 drawing nothing.</summary>
void check_social(check_list& checks, const game_data& data, const bot_config& config);
/// <summary>HH-0670's bots.json keys: defaults kept, tuned keys read, bad values refused.</summary>
void check_social_config(check_list& checks, const std::filesystem::path& config_dir);

/// <summary>HH-0672's checks (bot_pvp_check.cpp): the 2.20 rules table, the switches, odds and lines, answers, grudges and their brain
/// file round trip, a player's swing on the wire, the slip at intelligence 1, and world.db's map rows.</summary>
void check_pvp(check_list& checks, const game_data& data, const bot_config& config, const std::filesystem::path& config_dir);
/// <summary>HH-0672's bots.json keys: defaults written, tuned keys read, bad values refused.</summary>
void check_pvp_config(check_list& checks, const std::filesystem::path& config_dir);

/// <summary>HH-0698's checks (bot_thoughts_check.cpp): the ring, the query filter and cursor, bounded replies, the routes, question
/// throttling and choice lines, then the endpoint on a port the system picks (a few loopback requests, a save under config_dir, removed).</summary>
void check_thoughts(check_list& checks, const std::filesystem::path& config_dir);
/// <summary>HH-0698's bots.json keys: defaults written, tuned keys read, bad values refused.</summary>
void check_thought_config(check_list& checks, const std::filesystem::path& config_dir);

/// <summary>HH-0699 P1's checks (bot_shared_check.cpp): the pools' fading, pruning and caps, then the store in a scratch folder under
/// config_dir (removed): the file round trip, a bad file and another version moved aside, the lock's read-only fallback, a lock taken
/// from a holder, and a stale lock taken over.</summary>
void check_shared(check_list& checks, const std::filesystem::path& config_dir);
/// <summary>HH-0699's bots.json shared keys: all written with defaults, tuned keys read, bad values refused.</summary>
void check_shared_config(check_list& checks, const std::filesystem::path& config_dir);

/// <summary>HH-0735's checks (bot_reports_check.cpp): the report key and file names, repeat merging, bounds, throttled writes, a reload,
/// the detectors' gates and norms, in scratch folders under config_dir/brain-check-reports.</summary>
void check_reports(check_list& checks, const std::filesystem::path& config_dir);
/// <summary>HH-0735's bots.json reports keys: written, read and range-checked (d-167).</summary>
void check_report_config(check_list& checks, const std::filesystem::path& config_dir);
/// <summary>HH-0717's staggered batch logins (bot_reports_check.cpp): the schedule of record_batch_login (3 every 5 minutes at 0, s, 2s,
/// 5:00, ...; off keeps logins_per_minute) and the three population keys written, read and range-checked (d-167).</summary>
void check_login_batches(check_list& checks, const std::filesystem::path& config_dir);

/// <summary>HH-0758's population back-off keys (bot_reports_check.cpp): written with today's values, read when tuned, a value outside its
/// range fails the load (d-167).</summary>
void check_backoff_config(check_list& checks, const std::filesystem::path& config_dir);

/// <summary>HH-0757 phase 0's checks (bot_exploit_check.cpp): the handshake's probe flag (bound into the MAC, unknown flags and the old size
/// fail closed), the probe gate, the finders' deterministic pick and its fall-through, and the runner with the no-op probe (gate, interval,
/// silence, kicks, the board's rate, disabled probes, one deduped exploit:test report in a scratch folder under config_dir, stop after proof).</summary>
void check_exploit(check_list& checks, const std::filesystem::path& config_dir);
/// <summary>HH-0757's bots.json exploit keys: written with defaults, read when tuned, range-checked, counts checked against the population
/// when the layer is on (d-167).</summary>
void check_exploit_config(check_list& checks, const std::filesystem::path& config_dir);
/// <summary>HH-0778's checks (end of bot_brain_check.cpp): the P1d speed and movement probes' budget arithmetic and kick bound, each
/// probe's requests as sent and its verdict from hand-built server replies (transient proofs over several runs), and their bots.json keys.</summary>
void check_probes_speed(check_list& checks, const std::filesystem::path& config_dir);
/// <summary>HH-0779's checks (end of bot_brain_check.cpp): the partner pairing (forming, meeting, holding, every release), the safe-zone
/// edges and planner, the server guard mirror, the swing's encoding and the probes' oracle (precondition not met, refused, a transient hit,
/// the safety checks before a swing), a plan on the real aresden and elvine when the game data loaded, and the HH-0779 bots.json keys.</summary>
void check_probes_zone(check_list& checks, const game_data* data, const bot_config& config, const std::filesystem::path& config_dir);

/// <summary>Loads the game data and checks it, the personalities, the build spends and the character parser on hand-built messages;
/// one line per check. 0 when every check passed, 1 otherwise.</summary>
/// <tags>brain, self test, brain check</tags>
/// <remarks>B1's stub of the plan's synthetic-state harness: the planner scenarios join it as the planner grows (B2 onward). Needs
/// world.db and the formulas folder, never the secret or the server.</remarks>
int run_brain_check(const bot_config& config, const std::filesystem::path& config_dir);

} // namespace hb::bot_host
