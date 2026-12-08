#pragma once

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>

class CGame;
class CItem;

namespace hb::server::unsaved { class unsaved_sessions; }

namespace hb::server::player_persistence
{

bool load_player_data_from_db(CGame& game, int client_h);

/// <summary>Sets a custom-made item's max durability: the stored special_effect_value1 when it is above 0, otherwise the config max raised by its purity (special_effect_value2 percent, minimum 1), which is then stored in special_effect_value1. Other items are left alone.</summary>
/// <tags>item load, crafting, durability, custom made</tags>
/// <remarks>Run when an item is loaded and when one is crafted, so both show the same maximum.</remarks>
void set_custom_made_durability(CItem& item);

void init_player_data(CGame& game, int client_h, char * data, uint32_t size);

/// <summary>How many players a save of everyone stored, and how many it could not.</summary>
struct save_counts
{
	int saved = 0;
	int failed = 0;
};

save_counts save_all_players(CGame& game);

/// <summary>Players saved in one transaction at a stop.</summary>
inline constexpr std::size_t stop_group_size = 50;

/// <summary>When the saves of a stop must end; empty while nothing limits them. It may appear in the middle of a stop.</summary>
using stop_deadline = std::function<std::optional<std::chrono::steady_clock::time_point>()>;

/// <summary>The stop: blocks the account of everyone in the game, then saves them and lifts the blocks, so a process that is ended at any point leaves no old rows that can be loaded (HH-0505, .claude/design/plans/hh-0505-failed-save/stop.md).</summary>
/// <tags>shutdown, failed save, block file, deadline</tags>
/// <remarks>Saves `group_size` players in one transaction, because a commit costs far more than its rows; a group that fails is saved one by one. Its time is also what a lock or the deadline can cost.</remarks>
void save_all_at_stop(CGame& game, const stop_deadline& deadline, std::size_t group_size = stop_group_size);

/// <summary>The game's store of unsaved sessions, with its retries going to LoginServer::save_player_data and its probe to the player database.</summary>
/// <tags>failed save, probe</tags>
[[nodiscard]] std::unique_ptr<hb::server::unsaved::unsaved_sessions> make_unsaved_sessions(CGame& game);

/// <summary>Lowers HP, MP and SP that stand above the player's maximum to it, with a warning and a notify each (HH-0753).
/// The server alone sets these values, so one above the maximum is a server fault, never cause to drop the player.</summary>
/// <tags>vitals, maximum</tags>
void limit_vitals_to_max(CGame& game, int client_h);

/// <summary>Whether the player's stats, level and experience are within what the server accepts; HP, MP and SP above the maximum are lowered, not refused.</summary>
bool check_character_data(CGame& game, int client_h);

} // namespace hb::server::player_persistence
