#include "game_timer.h"
#include "game.h"
#include "common_types.h"
#include "time_utils.h"
#include "connection_monitor.h"
#include "forced_logout.h"
#include "world_clock.h"
#include "delay_event_manager.h"
#include "war_manager.h"
#include "dynamic_object_manager.h"
#include "notice_manager.h"
#include "special_event.h"
#include "entity_manager.h"
#include "fishing_manager.h"
#include "mining_manager.h"
#include "item_manager.h"
#include "player_persistence.h"
#include "player_session.h"
#include "map.h"
#include "log.h"
#include "server_log_channels.h"
#include <cstdlib>
#include <ctime>

using namespace hb::shared::net;
using namespace hb::server::net;
using namespace hb::server::config;
using namespace hb::shared::action;
using namespace hb::shared::direction;
using namespace hb::shared::item;
using hb::log_channel;

namespace hb::server::game_timer
{

void timer_clock_tick(CGame& game, uint32_t time)
{
	hb::server::forced_logout::tick(game);
	if ((time - game.m_game_time_2) > 1000) {
		hb::server::connection_monitor::check_client_response_time(game);
		hb::server::world_clock::check_day_or_night_mode(game);
		game.m_game_time_2 += 1000;
		if (time - game.m_game_time_2 > 1000) game.m_game_time_2 = time;

		if (game.m_is_game_started == false) {
			game.on_start_game_signal();
			game.m_is_game_started = true;
		}
	}
}

bool timer_delay_events(CGame& game, uint32_t time)
{
	if ((time - game.m_game_time_6) > 1000) {
		game.m_delay_event_manager->delay_event_processor();
		game.m_game_time_6 += 1000;
		if (time - game.m_game_time_6 > 1000) game.m_game_time_6 = time;

		if (game.m_final_shutdown_count != 0) {
			game.m_final_shutdown_count--;
			hb::logger::log("Final shutdown countdown: {}", game.m_final_shutdown_count);
			if (game.m_final_shutdown_count <= 1) {
				G_bRunning = false;
				return false;

			}
		}
	}
	return true;
}

void timer_world_processors(CGame& game, uint32_t time)
{
	if ((time - game.m_game_time_3) > 1000) {
		game.m_war_manager->sync_middleland_map_info();
		game.m_dynamic_object_manager->check_dynamic_object_list();
		game.m_dynamic_object_manager->dynamic_object_effect_processor();
		hb::server::notice_manager::notice_handler(game);
		hb::server::special_event::special_event_handler(game);
		game.m_war_manager->energy_sphere_processor();
		game.m_game_time_3 += 1000;
		if (time - game.m_game_time_3 > 1000) game.m_game_time_3 = time;
	}
}

void timer_spawns(CGame& game, uint32_t time)
{
	if ((time - game.m_game_time_4) > 600) {
		if (game.m_entity_manager != NULL)
			game.m_entity_manager->process_spawns();

		game.m_game_time_4 += 600;
		if (time - game.m_game_time_4 > 600) game.m_game_time_4 = time;
	}
}

void timer_reseed(CGame& game, uint32_t time)
{
	if ((time - game.m_game_time_5) > 1000 * 60 * 3) {

		game.m_game_time_5 += 1000 * 60 * 3;
		if (time - game.m_game_time_5 > 1000 * 60 * 3) game.m_game_time_5 = time;

		srand((unsigned)std::time(0));
	}
}

void timer_fishing_and_war(CGame& game, uint32_t time)
{
	if ((time - game.m_fishing_manager->m_fish_time) > 5000) {
		game.m_fishing_manager->fish_processor();
		game.m_fishing_manager->fish_generator();
		game.m_war_manager->send_collected_mana();
		game.m_war_manager->crusade_war_starter();
		game.m_fishing_manager->m_fish_time += 5000;
		if (time - game.m_fishing_manager->m_fish_time > 5000) game.m_fishing_manager->m_fish_time = time;
	}
}

void timer_weather(CGame& game, uint32_t time)
{
	if ((time - game.m_weather_time) > 1000 * 20) {
		hb::server::world_clock::weather_processor(game);
		game.m_weather_time += 1000 * 20;
		if (time - game.m_weather_time > 1000 * 20) game.m_weather_time = time;
	}
}

void timer_equip_validation(CGame& game, uint32_t time)
{
	if ((time - game.m_equip_validation_time) > 10000)
	{
		for (int i = 1; i < MaxClients; i++)
		{
			if (game.m_client_list[i] == nullptr) continue;
			if (!game.m_client_list[i]->m_is_init_complete) continue;
			game.m_item_manager->validate_equipped_items(i);
		}
		game.m_equip_validation_time += 10000;
		if (time - game.m_equip_validation_time > 10000) game.m_equip_validation_time = time;
	}
}

void timer_scheduled_shutdown(CGame& game, uint32_t time)
{
	if (game.m_shutdown_start_time != 0 && !game.m_on_exit_process)
	{
		uint32_t elapsed_ms = time - game.m_shutdown_start_time;

		if (elapsed_ms >= game.m_shutdown_delay_ms)
		{
			hb::logger::log("Scheduled shutdown delay elapsed, beginning disconnect sequence...");
			hb::server::player_persistence::save_all_players(game);
			game.m_on_exit_process = true;
			game.m_exit_process_time = time;
			game.m_shutdown_start_time = 0;
		}
		else
		{
			uint32_t remaining_ms = game.m_shutdown_delay_ms - elapsed_ms;
			int remaining_sec = static_cast<int>(remaining_ms / 1000);

			if (game.m_shutdown_next_milestone < static_cast<int>(game.m_shutdown_milestones.size()))
			{
				int milestone = game.m_shutdown_milestones[game.m_shutdown_next_milestone];
				if (remaining_sec <= milestone)
				{
					hb::logger::log("Shutdown countdown: {} seconds remaining", milestone);
					for (int i = 1; i < MaxClients; i++)
					{
						if (game.m_client_list[i] != nullptr && game.m_client_list[i]->m_is_init_complete)
							game.send_notify_msg(0, i, Notify::ServerShutdown, 1, milestone, 0,
								game.m_shutdown_message[0] != '\0' ? game.m_shutdown_message : nullptr);
					}
					game.m_shutdown_next_milestone++;
				}
			}
		}
	}
}

void timer_exit_sequence(CGame& game, uint32_t time)
{
	if ((game.m_is_server_shutdown == false) && (game.m_on_exit_process) && ((time - game.m_exit_process_time) > 1000 * 2)) {
		if (hb::server::player_session::force_player_disconnect(game, 15) == 0) {
			hb::logger::log("Server shutdown complete, all players disconnected");
			game.m_is_server_shutdown = true;

			if ((game.m_shutdown_code == 3) || (game.m_shutdown_code == 4)) {
				hb::logger::error<log_channel::events>("Auto-rebooting server");
				if (!game.init())
				{
					hb::logger::error("Auto-reboot failed, stopping the server: the game data could not be reloaded");
					G_bRunning = false;
					return;
				}
				game.m_auto_rebooting_count++;
			}
			else {
				if (game.m_final_shutdown_count == 0)	game.m_final_shutdown_count = 20;
			}
		}
		game.m_exit_process_time = time;
	}
}

void timer_map_sector(CGame& game, uint32_t time)
{
	if ((time - game.m_map_sector_info_time) > 1000 * 10) {
		game.m_map_sector_info_time += 1000 * 10;
		if (time - game.m_map_sector_info_time > 1000 * 10) game.m_map_sector_info_time = time;
		hb::server::map::update_map_sector_info(game);

		game.m_mining_manager->mineral_generator();

		game.m_map_sector_info_update_count++;
		if (game.m_map_sector_info_update_count >= 5) {
			hb::server::map::aging_map_sector_info(game);
			game.m_map_sector_info_update_count = 0;
		}
	}
}

} // namespace hb::server::game_timer
