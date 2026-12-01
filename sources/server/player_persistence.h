#pragma once

#include <cstdint>
#include <memory>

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

/// <summary>The stop: saves everyone, or blocks the account of whoever cannot be saved, and writes the blocks before the databases close (HH-0505).</summary>
/// <tags>shutdown, failed save, block file</tags>
void save_all_at_stop(CGame& game);

/// <summary>The game's store of unsaved sessions, with its retries going to LoginServer::save_player_data and its probe to the player database.</summary>
/// <tags>failed save, probe</tags>
[[nodiscard]] std::unique_ptr<hb::server::unsaved::unsaved_sessions> make_unsaved_sessions(CGame& game);

bool check_character_data(CGame& game, int client_h);

} // namespace hb::server::player_persistence
