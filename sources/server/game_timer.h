#pragma once

#include <cstdint>

class CGame;

namespace hb::server::game_timer
{

/// <summary>Once a second: client response check, day or night, and the game-started signal.</summary>
void timer_clock_tick(CGame& game, uint32_t time);

/// <summary>Once a second: delayed events and the final shutdown countdown; false when the countdown stopped the server.</summary>
bool timer_delay_events(CGame& game, uint32_t time);

/// <summary>Once a second: war maps, dynamic objects, notices, special events and energy spheres.</summary>
void timer_world_processors(CGame& game, uint32_t time);

/// <summary>Every 600 ms: entity spawns.</summary>
void timer_spawns(CGame& game, uint32_t time);

/// <summary>Every 3 minutes: reseeds the random generator.</summary>
void timer_reseed(CGame& game, uint32_t time);

/// <summary>Every 5 seconds: fish, collected mana and the crusade starter.</summary>
void timer_fishing_and_war(CGame& game, uint32_t time);

/// <summary>Every 20 seconds: weather.</summary>
void timer_weather(CGame& game, uint32_t time);

/// <summary>Every 10 seconds: validates every player's equipment.</summary>
void timer_equip_validation(CGame& game, uint32_t time);

/// <summary>Runs the scheduled shutdown delay and its countdown milestones.</summary>
void timer_scheduled_shutdown(CGame& game, uint32_t time);

/// <summary>Disconnects the players during a shutdown and reboots or finishes.</summary>
void timer_exit_sequence(CGame& game, uint32_t time);

/// <summary>Every 10 seconds: map sector info, minerals and its aging.</summary>
void timer_map_sector(CGame& game, uint32_t time);

} // namespace hb::server::game_timer
