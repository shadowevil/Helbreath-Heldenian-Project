#pragma once

#include <cstddef>
#include <cstdint>

class CGame;

namespace hb::server::player_progression
{

uint32_t get_level_exp(CGame& game, int level);

/// <summary>Levels the character up while its exp covers the next level: +1 level and the level-up stat points; at the maximum level it awards a majestic item-upgrade point instead.</summary>
/// <tags>level up, exp, majestic, traveler, civilian</tags>
/// <remarks>An unjoined traveler stops at level 19, and a civilian past level 100 is switched to combatant.</remarks>
bool check_level_up(CGame& game, int client_h);

/// <summary>Takes stat points back into the level-up pool for majestic points; HP, MP and SP are only lowered to the new maximums.</summary>
/// <tags>majestic, stats</tags>
/// <remarks>Refused (StateChangeFailed) while dead, and when the amounts, the cost or the limits do not fit.</remarks>
void state_change_handler(CGame& game, int client_h, char * data, size_t msg_size);

void level_up_settings_handler(CGame& game, int client_h, char * data, size_t msg_size);

bool check_limited_user(CGame& game, int client_h);

void request_civil_right_handler(CGame& game, int client_h, char * data);

void calc_exp_stock(CGame& game, int client_h);

void restore_player_rating(CGame& game, int client_h);

int get_exp_level(CGame& game, uint32_t exp);

void get_exp(CGame& game, int client_h, uint32_t exp, bool is_attacker_own = false);

} // namespace hb::server::player_progression
