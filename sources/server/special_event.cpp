#include "special_event.h"
#include "game.h"
#include "client.h"
#include "item_manager.h"
#include "log.h"
#include "server_log_channels.h"
#include "action_id.h"
#include "time_utils.h"
#include <cstring>
#include "random_util.h"
#include "entity_stream.h"

using namespace hb::shared::net;
using namespace hb::server::net;
using namespace hb::server::config;
using namespace hb::shared::action;
using namespace hb::shared::direction;
using namespace hb::shared::item;
using hb::log_channel;

namespace hb::server::special_event
{

void special_event_handler(CGame& game)
{
	uint32_t time;

	time = GameClock::GetTimeMS();

	if ((time - game.m_special_event_time) < SpecialEventTime) return; // SpecialEventTime
	game.m_special_event_time += SpecialEventTime;
	if (time - game.m_special_event_time > SpecialEventTime) game.m_special_event_time = time;
	game.m_is_special_event_time = true;

	switch (hb::server::random_util::dice(1, 180)) {
	case 98: game.m_special_event_type = 2; break; // 30 1 1/30
	default: game.m_special_event_type = 1; break;
	}
}

char get_special_ability(CGame& game, int kind_sa)
{
	char sa;

	switch (kind_sa) {
	case 1:
		// Slime, Orc, Orge, WereWolf, YB-, Rabbit, Mountain-Giant, Stalker, Hellclaw, 
		// Wyvern, Fire-Wyvern, Barlog, Tentocle, Centaurus, Giant-Lizard, Minotaurus,
		// Abaddon, Claw-Turtle, Giant-Cray-Fish, Giant-Plant, MasterMage-Orc, Nizie,
		// Tigerworm
		switch (hb::server::random_util::dice(1, 2)) {
		case 1: sa = 3; break; // Anti-Physical Damage
		case 2: sa = 4; break; // Anti-Magic Damage
		}
		break;

	case 2:
		// Giant-Ant, Cat, Giant-Frog, 
		switch (hb::server::random_util::dice(1, 3)) {
		case 1: sa = 3; break; // Anti-Physical Damage
		case 2: sa = 4; break; // Anti-Magic Damage
		case 3: sa = 5; break; // Poisonous
		}
		break;

	case 3:
		// Zombie, Scorpion, Amphis, Troll, Dark-Elf
		switch (hb::server::random_util::dice(1, 4)) {
		case 1: sa = 3; break; // Anti-Physical Damage
		case 2: sa = 4; break; // Anti-Magic Damage
		case 3: sa = 5; break; // Poisonous
		case 4: sa = 6; break; // Critical Poisonous
		}
		break;

	case 4:
		switch (hb::server::random_util::dice(1, 3)) {
		case 1: sa = 3; break; // Anti-Physical Damage
		case 2: sa = 4; break; // Anti-Magic Damage
		case 3: sa = 7; break; // Explosive
		}
		break;

	case 5:
		// Stone-Golem, Clay-Golem, Beholder, Cannibal-Plant, Rudolph, DireBoar
		switch (hb::server::random_util::dice(1, 4)) {
		case 1: sa = 3; break; // Anti-Physical Damage
		case 2: sa = 4; break; // Anti-Magic Damage
		case 3: sa = 7; break; // Explosive
		case 4: sa = 8; break; // Critical-Explosive
		}
		break;

	case 6:
		switch (hb::server::random_util::dice(1, 3)) {
		case 1: sa = 3; break; // Anti-Physical Damage
		case 2: sa = 4; break; // Anti-Magic Damage
		case 3: sa = 5; break; // Poisonous
		}
		break;

	case 7:
		// Orc-Mage, Unicorn
		switch (hb::server::random_util::dice(1, 3)) {
		case 1: sa = 1; break; // Clairvoyant
		case 2: sa = 2; break; // Distruction of Magic Protection
		case 3: sa = 4; break; // Anti-Magic Damage
		}
		break;

	case 8:
		// Frost, Ice-Golem, Ettin, Gagoyle, Demon, Liche, Hellbound, Cyclops, 
		// Skeleton
		switch (hb::server::random_util::dice(1, 5)) {
		case 1: sa = 1; break; // Clairvoyant
		case 2: sa = 2; break; // Distruction of Magic Protection
		case 3: sa = 4; break; // Anti-Magic Damage
		case 4: sa = 3; break; // Anti-Physical Damage
		case 5: sa = 8; break; // Critical-Explosive
		}
		break;

	case 9:
		sa = static_cast<char>(hb::server::random_util::dice(1, 8)); // All abilities available
		break;
	}

	return sa;
}

void check_special_event(CGame& game, int client_h)
{
	CItem* item;
	char  item_name[hb::shared::limits::ItemNameLen];
	int   erase_req;

	if (game.m_client_list[client_h] == 0) return;

	if (game.m_client_list[client_h]->m_special_event_id == 200081) {

		if (game.m_client_list[client_h]->m_level < 11) {
			game.m_client_list[client_h]->m_special_event_id = 0;
			return;
		}

		std::memset(item_name, 0, sizeof(item_name));
		strcpy(item_name, "MemorialRing");

		item = new CItem;
		if (game.m_item_manager->init_item_attr(item, item_name) == false) {
			delete item;
		}
		else {
			if (game.m_item_manager->add_client_item_list(client_h, item, &erase_req)) {
				if (game.m_client_list[client_h]->m_cur_weight_load < 0) game.m_client_list[client_h]->m_cur_weight_load = 0;

				hb::logger::log<log_channel::events>("get MemorialRing : Char({})", game.m_client_list[client_h]->m_char_name);

				item->set_touch_effect_type(TouchEffectType::UniqueOwner);
				item->m_instance.touch_effect_value1 = game.m_client_list[client_h]->m_char_id_num1;
				item->m_instance.touch_effect_value2 = game.m_client_list[client_h]->m_char_id_num2;
				item->m_instance.touch_effect_value3 = game.m_client_list[client_h]->m_char_id_num3;
				item->m_instance.item_color = 14;
				if (erase_req == 1) delete item;

				game.m_client_list[client_h]->m_special_event_id = 0;
			}
		}
	}
}

void activate_special_ability_handler(CGame& game, int client_h)
{
	uint32_t time = GameClock::GetTimeMS();

	if (game.m_client_list[client_h] == 0) return;
	if (game.m_client_list[client_h]->m_special_ability_time != 0) return;
	if (game.m_client_list[client_h]->m_special_ability_type == 0) return;
	if (game.m_client_list[client_h]->m_is_special_ability_enabled) return;

	game.m_client_list[client_h]->m_is_special_ability_enabled = true;
	game.m_client_list[client_h]->m_special_ability_start_time = time;

	game.m_client_list[client_h]->m_special_ability_time = SpecialAbilityTimeSec;

	switch (game.m_client_list[client_h]->m_special_ability_type) {
	case 1:
	case 2:
	case 3:
	case 4:
	case 5:
		game.m_client_list[client_h]->m_appearance.effect_type = 1;
		break;
	case 50:
	case 51:
	case 52:
	case 53:
	case 54:
		game.m_client_list[client_h]->m_appearance.effect_type = 2;
		break;
	}

	game.send_notify_msg(0, client_h, Notify::SpecialAbilityStatus, 1, game.m_client_list[client_h]->m_special_ability_type, game.m_client_list[client_h]->m_special_ability_last_sec, 0);
	hb::server::entity_stream::send_event_to_near_client_type_a(game, client_h, hb::shared::owner_class::Player, Type::NullAction, 0, 0, 0);
}

} // namespace hb::server::special_event
