#include "world_clock.h"

#include "game.h"
#include "client.h"
#include "map.h"
#include "packet/shared_packets.h"
#include "time_utils.h"
#include "random_util.h"

using namespace hb::shared::net;
using namespace hb::server::net;
using namespace hb::server::config;

namespace hb::server::world_clock
{

void check_day_or_night_mode(CGame& game)
{
	hb::time::local_time SysTime{};
	char prev_mode;

	// DEBUG: Force night mode for testing light effects
	// Set to 0 to use normal day/night cycle, 1 for forced day, 2 for forced night
	constexpr int DEBUG_FORCE_TIME = 0;

	prev_mode = game.m_day_or_night;

	SysTime = hb::time::local_time::now();
	if (SysTime.minute >= game.m_nighttime_duration)
		game.m_day_or_night = 2;
	else game.m_day_or_night = 1;

	if (prev_mode != game.m_day_or_night) {
		for(int i = 1; i < MaxClients; i++)
			if ((game.m_client_list[i] != 0) && (game.m_client_list[i]->m_is_init_complete)) {
				if ((game.m_client_list[i]->m_map_index >= 0) &&
					(game.m_map_list[game.m_client_list[i]->m_map_index] != 0) &&
					(game.m_map_list[game.m_client_list[i]->m_map_index]->m_is_fixed_day_mode == false))
					game.send_notify_msg(0, i, Notify::TimeChange, game.m_day_or_night, 0, 0, 0);
			}
	}
}

void weather_processor(CGame& game)
{
	char prev_mode;
	int j;
	uint32_t time;

	time = GameClock::GetTimeMS();

	for(int i = 0; i < MaxMaps; i++) {
		if ((game.m_map_list[i] != 0) && (game.m_map_list[i]->m_is_fixed_day_mode == false)) {
			prev_mode = game.m_map_list[i]->m_weather_status;
			if (game.m_map_list[i]->m_weather_status != 0) {
				if ((time - game.m_map_list[i]->m_weather_start_time) > game.m_map_list[i]->m_weather_duration)
					game.m_map_list[i]->m_weather_status = 0;
			}
			else {
				if (hb::server::random_util::dice(1, 300) == 13) {
					game.m_map_list[i]->m_weather_status = static_cast<char>(hb::server::random_util::dice(1, 3)); //This looks better or else we only get snow :(
					game.m_map_list[i]->m_weather_start_time = time;
					game.m_map_list[i]->m_weather_duration = 60000 * 3 + 60000 * hb::server::random_util::dice(1, 7);
				}
			}

			if (game.m_map_list[i]->m_is_snow_enabled) {
				game.m_map_list[i]->m_weather_status = static_cast<char>(hb::server::random_util::dice(1, 3) + 3);
				game.m_map_list[i]->m_weather_start_time = time;
				game.m_map_list[i]->m_weather_duration = 60000 * 3 + 60000 * hb::server::random_util::dice(1, 7);
			}

			if (prev_mode != game.m_map_list[i]->m_weather_status) {
				for (j = 1; j < MaxClients; j++)
					if ((game.m_client_list[j] != 0) && (game.m_client_list[j]->m_is_init_complete) && (game.m_client_list[j]->m_map_index == i))
						game.send_notify_msg(0, j, Notify::WhetherChange, game.m_map_list[i]->m_weather_status, 0, 0, 0);
			}
		}
	} //for Loop
}

} // namespace hb::server::world_clock
