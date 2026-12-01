#include "force_recall.h"
#include "game.h"
#include "forced_logout.h"
#include "common_types.h"
#include "net_messages.h"
#include "magic_types.h"
#include "time_utils.h"
#include "client.h"
#include "map.h"
#include "delay_event_manager.h"
#include "status_effect_manager.h"
#include <cstring>
#include "teleport_handler.h"

using namespace hb::shared::net;
using namespace hb::server::net;
using namespace hb::server::config;
using namespace hb::shared::action;
using namespace hb::shared::direction;
using namespace hb::shared::item;
namespace sdelay = hb::server::delay_event;

namespace hb::server::force_recall
{

void set_force_recall_time(CGame& game, int client_h)
{
	int iTL_ = 0;
	hb::time::local_time SysTime{};

	if (game.m_client_list[client_h] == 0) return;

	if (game.m_client_list[client_h]->m_time_left_force_recall == 0) {

		if (game.m_force_recall_time > 0) {
			game.m_client_list[client_h]->m_time_left_force_recall = 20 * game.m_force_recall_time;
		}
		else {
			SysTime = hb::time::local_time::now();
			switch (SysTime.day_of_week) {
			case 1:	game.m_client_list[client_h]->m_time_left_force_recall = 20 * game.m_raid_time_monday; break;  // 3 2002-09-10 #1
			case 2:	game.m_client_list[client_h]->m_time_left_force_recall = 20 * game.m_raid_time_tuesday; break;
			case 3:	game.m_client_list[client_h]->m_time_left_force_recall = 20 * game.m_raid_time_wednesday; break;
			case 4:	game.m_client_list[client_h]->m_time_left_force_recall = 20 * game.m_raid_time_thursday; break;
			case 5:	game.m_client_list[client_h]->m_time_left_force_recall = 20 * game.m_raid_time_friday; break;
			case 6:	game.m_client_list[client_h]->m_time_left_force_recall = 20 * game.m_raid_time_saturday; break;
			case 0:	game.m_client_list[client_h]->m_time_left_force_recall = 20 * game.m_raid_time_sunday; break;
			}
		}
	}
	else { // if (m_client_list[client_h]->m_time_left_force_recall == 0) 
		if (game.m_force_recall_time > 0) {
			iTL_ = 20 * game.m_force_recall_time;
		}
		else {

			SysTime = hb::time::local_time::now();
			switch (SysTime.day_of_week) {
			case 1:	iTL_ = 20 * game.m_raid_time_monday; break;  // 3 2002-09-10 #1
			case 2:	iTL_ = 20 * game.m_raid_time_tuesday; break;
			case 3:	iTL_ = 20 * game.m_raid_time_wednesday; break;
			case 4:	iTL_ = 20 * game.m_raid_time_thursday; break;
			case 5:	iTL_ = 20 * game.m_raid_time_friday; break;
			case 6:	iTL_ = 20 * game.m_raid_time_saturday; break;
			case 0:	iTL_ = 20 * game.m_raid_time_sunday; break;
			}
		}

		if (game.m_client_list[client_h]->m_time_left_force_recall > iTL_)
			game.m_client_list[client_h]->m_time_left_force_recall = 1;

	}

	game.m_client_list[client_h]->m_is_war_location = true;
	return;
}

void check_force_recall_time(CGame& game, int client_h)
{
	hb::time::local_time SysTime{};
	int iTL_;

	if (game.m_client_list[client_h] == 0) return;

	if (game.m_client_list[client_h]->m_time_left_force_recall == 0) {
		if (game.m_force_recall_time > 0) {
			game.m_client_list[client_h]->m_time_left_force_recall = game.m_force_recall_time * 20;
		}
		else {
			SysTime = hb::time::local_time::now();
			switch (SysTime.day_of_week) {
			case 1:	game.m_client_list[client_h]->m_time_left_force_recall = 20 * game.m_raid_time_monday; break;  // 3 2002-09-10 #1
			case 2:	game.m_client_list[client_h]->m_time_left_force_recall = 20 * game.m_raid_time_tuesday; break;
			case 3:	game.m_client_list[client_h]->m_time_left_force_recall = 20 * game.m_raid_time_wednesday; break;
			case 4:	game.m_client_list[client_h]->m_time_left_force_recall = 20 * game.m_raid_time_thursday; break;
			case 5:	game.m_client_list[client_h]->m_time_left_force_recall = 20 * game.m_raid_time_friday; break;
			case 6:	game.m_client_list[client_h]->m_time_left_force_recall = 20 * game.m_raid_time_saturday; break;
			case 0:	game.m_client_list[client_h]->m_time_left_force_recall = 20 * game.m_raid_time_sunday; break;
			}
		}
	}
	else {
		if (game.m_force_recall_time > 0) {
			iTL_ = game.m_force_recall_time * 20;
		}
		else {
			SysTime = hb::time::local_time::now();
			switch (SysTime.day_of_week) {
			case 1:	iTL_ = 20 * game.m_raid_time_monday; break;  // 3 2002-09-10 #1
			case 2:	iTL_ = 20 * game.m_raid_time_tuesday; break;
			case 3:	iTL_ = 20 * game.m_raid_time_wednesday; break;
			case 4:	iTL_ = 20 * game.m_raid_time_thursday; break;
			case 5:	iTL_ = 20 * game.m_raid_time_friday; break;
			case 6:	iTL_ = 20 * game.m_raid_time_saturday; break;
			case 0:	iTL_ = 20 * game.m_raid_time_sunday; break;
			}
		}
		if (game.m_client_list[client_h]->m_time_left_force_recall > iTL_)
			game.m_client_list[client_h]->m_time_left_force_recall = iTL_;
	}

	game.m_client_list[client_h]->m_is_war_location = true;
	return;

}

void force_recall_process(CGame& game) {
	
	int map_side = 0;

	uint32_t time;

	time = GameClock::GetTimeMS();

	for(int i = 1; i < MaxClients; i++) {
		if (game.m_client_list[i] != 0) {
			if (game.m_client_list[i]->m_is_init_complete) {
				map_side = hb::server::map::get_map_location_side(game.m_map_list[game.m_client_list[i]->m_map_index]->m_name);
				if ((memcmp(game.m_client_list[i]->m_location, "are", 3) == 0) && (map_side == 2) && (game.m_is_crusade_mode)) {
					hb::server::teleport_handler::force_recall_teleport(game, i, "2   ", "aresden", -1, -1);
				}
				if (game.m_client_list[i] == nullptr) continue;
				if ((memcmp(game.m_client_list[i]->m_location, "elv", 3) == 0) && (map_side == 1) && (game.m_is_crusade_mode)) {
					hb::server::teleport_handler::force_recall_teleport(game, i, "2   ", "elvine", -1, -1);
				}

				if (game.m_client_list[i] == nullptr) continue;
				if ((memcmp(game.m_map_list[game.m_client_list[i]->m_map_index]->m_name, "wrhus", 5) == 0)
					|| (strcmp(game.m_map_list[game.m_client_list[i]->m_map_index]->m_name, "gshop_1") == 0)
					|| (strcmp(game.m_map_list[game.m_client_list[i]->m_map_index]->m_name, "bsmith_1") == 0)
					|| (strcmp(game.m_map_list[game.m_client_list[i]->m_map_index]->m_name, "cath_1") == 0)
					|| (strcmp(game.m_map_list[game.m_client_list[i]->m_map_index]->m_name, "cmdhall_1") == 0)
					|| (strcmp(game.m_map_list[game.m_client_list[i]->m_map_index]->m_name, "cityhall_1") == 0)
					|| (strcmp(game.m_map_list[game.m_client_list[i]->m_map_index]->m_name, "gshop_2") == 0)
					|| (strcmp(game.m_map_list[game.m_client_list[i]->m_map_index]->m_name, "bsmith_2") == 0)
					|| (strcmp(game.m_map_list[game.m_client_list[i]->m_map_index]->m_name, "cath_2") == 0)
					|| (strcmp(game.m_map_list[game.m_client_list[i]->m_map_index]->m_name, "cmdhall_2") == 0)
					|| (strcmp(game.m_map_list[game.m_client_list[i]->m_map_index]->m_name, "cityhall_2") == 0)
					|| (memcmp(game.m_map_list[game.m_client_list[i]->m_map_index]->m_name, "wzdtwr", 6) == 0)
					|| (memcmp(game.m_map_list[game.m_client_list[i]->m_map_index]->m_name, "gldhall", 7) == 0))
				{
					if (game.m_client_list[i]->m_status.illusion_movement && !hb::server::forced_logout::is_untouchable(game, *game.m_client_list[i])) {
						game.m_status_effect_manager->set_illusion_movement_flag(i, hb::shared::owner_class::Player, false);
						game.m_delay_event_manager->remove_from_delay_event_list(i, hb::shared::owner_class::Player, hb::shared::magic::Confuse);
						game.m_delay_event_manager->register_delay_event(sdelay::Type::MagicRelease, hb::shared::magic::Confuse, time + 2, i, hb::shared::owner_class::Player, 0, 0, 0, 4, 0, 0);
					}
				}
			}
			if (game.m_client_list[i]->m_level < game.m_max_level) {
				if (game.m_client_list[i]->m_gizon_item_upgrade_left > 0) {
					game.m_client_list[i]->m_gizon_item_upgrade_left = 0;
					if (game.m_client_list[i]->m_is_init_complete) {
						game.send_notify_msg(0, i, Notify::GizonItemUpgradeLeft, 0, 0, 0, 0);
					}
				}
			}
		}
	}
}

} // namespace hb::server::force_recall
