#pragma once

#include <chrono>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>

class CGame;

namespace hb::server::unsaved { class unsaved_sessions; }

namespace hb::server::player_persistence
{

bool load_player_data_from_db(CGame& game, int client_h);

void init_player_data(CGame& game, int client_h, char * data, uint32_t size);

/// <summary>How many players a save of everyone stored, and how many it could not.</summary>
struct save_counts
{
	int saved = 0;
	int failed = 0;
};

save_counts save_all_players(CGame& game);

/// <summary>When the saves of a stop must end; empty while nothing limits them. It may appear in the middle of a stop.</summary>
using stop_deadline = std::function<std::optional<std::chrono::steady_clock::time_point>()>;

/// <summary>The stop: blocks the account of everyone in the game, then saves them and lifts the blocks, so a process that is ended at any point leaves no old rows that can be loaded (HH-0505, .claude/design/plans/hh-0505-failed-save/stop.md).</summary>
/// <tags>shutdown, failed save, block file, deadline</tags>
void save_all_at_stop(CGame& game, const stop_deadline& deadline);

/// <summary>The game's store of unsaved sessions, with its retries going to LoginServer::save_player_data and its probe to the player database.</summary>
/// <tags>failed save, probe</tags>
[[nodiscard]] std::unique_ptr<hb::server::unsaved::unsaved_sessions> make_unsaved_sessions(CGame& game);

bool check_character_data(CGame& game, int client_h);

} // namespace hb::server::player_persistence
