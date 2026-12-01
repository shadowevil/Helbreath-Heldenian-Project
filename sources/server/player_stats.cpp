#include "player_stats.h"
#include "game.h"
#include "client.h"
#include "item_manager.h"
#include "item/item_enums.h"
#include "shared_calculations.h"
#include "balance_constants.h"
#include "log.h"
#include "random_util.h"

using namespace hb::shared::net;
using namespace hb::server::net;
using namespace hb::server::config;
using namespace hb::shared::action;
using namespace hb::shared::direction;
using namespace hb::shared::item;

namespace hb::server::player_stats
{

int calc_max_load(CGame& game, int client_h, bool with_angelic_str)
{
	if (game.m_client_list[client_h] == 0) return 0;

	const int angelic_str = with_angelic_str ? game.m_client_list[client_h]->m_angelic_str : 0;
	return hb::shared::calc::max_load(game.m_formula_engine,
		hb::shared::calc::str{(double)game.m_client_list[client_h]->m_str},
		hb::shared::calc::angelic_str{static_cast<double>(angelic_str)},
		hb::shared::calc::level{(double)game.m_client_list[client_h]->m_level})
		* hb::shared::balance::weight_units_per_stone;
}

int calc_total_weight(CGame& game, int client_h)
{
	int weight;
	short item_index;

	if (game.m_client_list[client_h] == 0) return 0;

	game.m_client_list[client_h]->m_alter_item_drop_index = -1;
	for (item_index = 0; item_index < hb::shared::limits::MaxItems; item_index++)
		if (game.m_client_list[client_h]->m_item_list[item_index] != 0) {
			switch (game.m_client_list[client_h]->m_item_list[item_index]->get_item_effect_type()) {
			case ItemEffectType::AlterItemDrop:
				if (game.m_client_list[client_h]->m_item_list[item_index]->m_instance.cur_durability > 0) {
					game.m_client_list[client_h]->m_alter_item_drop_index = item_index;
				}
				break;
			}
		}

	weight = 0;
	for(int i = 0; i < hb::shared::limits::MaxItems; i++)
		if (game.m_client_list[client_h]->m_item_list[i] != 0) {

			weight += game.m_item_manager->get_item_weight(game.m_client_list[client_h]->m_item_list[i], static_cast<int>(game.m_client_list[client_h]->m_item_list[i]->m_instance.count));
		}

	game.m_client_list[client_h]->m_cur_weight_load = weight;

	return weight;
}

void restore_player_characteristics(CGame& game, int client_h)
{
	int str, dex, iInt, vit, mag, charisma;
	int original_point, cur_point, verify_point, to_be_restored_point;
	int max, iA, iB;
	bool flag;
	return;
	if (game.m_client_list[client_h] == 0) return;

	str = game.m_client_list[client_h]->m_str;
	dex = game.m_client_list[client_h]->m_dex;
	iInt = game.m_client_list[client_h]->m_int;
	vit = game.m_client_list[client_h]->m_vit;
	mag = game.m_client_list[client_h]->m_mag;
	charisma = game.m_client_list[client_h]->m_charisma;

	cur_point = game.m_client_list[client_h]->m_str + game.m_client_list[client_h]->m_int +
		game.m_client_list[client_h]->m_vit + game.m_client_list[client_h]->m_dex +
		game.m_client_list[client_h]->m_mag + game.m_client_list[client_h]->m_charisma;

	original_point = (game.m_client_list[client_h]->m_level - 1) * game.m_levelup_stat_gain + game.m_base_stat_total;

	to_be_restored_point = original_point - cur_point;

	if (to_be_restored_point == 0) return;

	if (to_be_restored_point > 0) {
		while (1) {
			flag = false;

			if ((to_be_restored_point > 0) && (game.m_client_list[client_h]->m_str < game.m_base_stat_value)) {
				game.m_client_list[client_h]->m_str++;
				to_be_restored_point--;
				flag = true;
			}
			if ((to_be_restored_point > 0) && (game.m_client_list[client_h]->m_mag < game.m_base_stat_value)) {
				game.m_client_list[client_h]->m_mag++;
				to_be_restored_point--;
				flag = true;
			}
			if ((to_be_restored_point > 0) && (game.m_client_list[client_h]->m_int < game.m_base_stat_value)) {
				game.m_client_list[client_h]->m_int++;
				to_be_restored_point--;
				flag = true;
			}
			if ((to_be_restored_point > 0) && (game.m_client_list[client_h]->m_dex < game.m_base_stat_value)) {
				game.m_client_list[client_h]->m_dex++;
				to_be_restored_point--;
				flag = true;
			}
			if ((to_be_restored_point > 0) && (game.m_client_list[client_h]->m_vit < game.m_base_stat_value)) {
				game.m_client_list[client_h]->m_vit++;
				to_be_restored_point--;
				flag = true;
			}
			if ((to_be_restored_point > 0) && (game.m_client_list[client_h]->m_charisma < game.m_base_stat_value)) {
				game.m_client_list[client_h]->m_charisma++;
				to_be_restored_point--;
				flag = true;
			}

			if (flag == false)          break;
			if (to_be_restored_point <= 0) break;
		}

		max = game.m_client_list[client_h]->m_skill_mastery[5];

		if (game.m_client_list[client_h]->m_str < (max / 2)) {

			while (1) {
				if ((to_be_restored_point > 0) && (game.m_client_list[client_h]->m_str < (max / 2))) {
					game.m_client_list[client_h]->m_str++;
					to_be_restored_point--;
				}

				if (game.m_client_list[client_h]->m_str == (max / 2)) break;
				if (to_be_restored_point <= 0) break;
			}
		}

		iA = game.m_client_list[client_h]->m_skill_mastery[7];
		iB = game.m_client_list[client_h]->m_skill_mastery[8];
		if (iA > iB)
			max = iA;
		else max = iB;
		iA = game.m_client_list[client_h]->m_skill_mastery[9];
		if (iA > max) max = iA;
		iA = game.m_client_list[client_h]->m_skill_mastery[6];
		if (iA > max) max = iA;

		if (game.m_client_list[client_h]->m_dex < (max / 2)) {

			while (1) {
				if ((to_be_restored_point > 0) && (game.m_client_list[client_h]->m_dex < (max / 2))) {
					game.m_client_list[client_h]->m_dex++;
					to_be_restored_point--;
				}

				if (game.m_client_list[client_h]->m_dex == (max / 2)) break;
				if (to_be_restored_point <= 0) break;
			}
		}

		max = game.m_client_list[client_h]->m_skill_mastery[19];

		if (game.m_client_list[client_h]->m_int < (max / 2)) {

			while (1) {
				if ((to_be_restored_point > 0) && (game.m_client_list[client_h]->m_int < (max / 2))) {
					game.m_client_list[client_h]->m_int++;
					to_be_restored_point--;
				}

				if (game.m_client_list[client_h]->m_int == (max / 2)) break;
				if (to_be_restored_point <= 0) break;
			}
		}

		iA = game.m_client_list[client_h]->m_skill_mastery[3];
		iB = game.m_client_list[client_h]->m_skill_mastery[4];
		if (iA > iB)
			max = iA;
		else max = iB;

		if (game.m_client_list[client_h]->m_mag < (max / 2)) {

			while (1) {
				if ((to_be_restored_point > 0) && (game.m_client_list[client_h]->m_mag < (max / 2))) {
					game.m_client_list[client_h]->m_mag++;
					to_be_restored_point--;
				}

				if (game.m_client_list[client_h]->m_mag == (max / 2)) break;
				if (to_be_restored_point <= 0) break;
			}
		}

		while (to_be_restored_point != 0) {
			switch (hb::server::random_util::dice(1, 6)) {
			case 1:
				if (game.m_client_list[client_h]->m_str < CharPointLimit) {
					game.m_client_list[client_h]->m_str++;
					to_be_restored_point--;
				}
				break;
			case 2:
				if (game.m_client_list[client_h]->m_vit < CharPointLimit) {
					game.m_client_list[client_h]->m_vit++;
					to_be_restored_point--;
				}
				break;
			case 3:
				if (game.m_client_list[client_h]->m_dex < CharPointLimit) {
					game.m_client_list[client_h]->m_dex++;
					to_be_restored_point--;
				}
				break;
			case 4:
				if (game.m_client_list[client_h]->m_mag < CharPointLimit) {
					game.m_client_list[client_h]->m_mag++;
					to_be_restored_point--;
				}
				break;
			case 5:
				if (game.m_client_list[client_h]->m_int < CharPointLimit) {
					game.m_client_list[client_h]->m_int++;
					to_be_restored_point--;
				}
				break;
			case 6:
				if (game.m_client_list[client_h]->m_charisma < CharPointLimit) {
					game.m_client_list[client_h]->m_charisma++;
					to_be_restored_point--;
				}
				break;
			}
		}

		verify_point = game.m_client_list[client_h]->m_str + game.m_client_list[client_h]->m_int +
			game.m_client_list[client_h]->m_vit + game.m_client_list[client_h]->m_dex +
			game.m_client_list[client_h]->m_mag + game.m_client_list[client_h]->m_charisma;

		if (verify_point != original_point) {
			hb::logger::log("Stat restoration (minor) failed: player={} ({}/{})", game.m_client_list[client_h]->m_char_name, verify_point, original_point);

			game.m_client_list[client_h]->m_str = str;
			game.m_client_list[client_h]->m_dex = dex;
			game.m_client_list[client_h]->m_int = iInt;
			game.m_client_list[client_h]->m_vit = vit;
			game.m_client_list[client_h]->m_mag = mag;
			game.m_client_list[client_h]->m_charisma = charisma;
		}
		else {
			hb::logger::log("Stat restoration (minor) succeeded: player={} ({}/{})", game.m_client_list[client_h]->m_char_name, verify_point, original_point);
		}
	}
	else {

		while (1) {
			flag = false;
			if (game.m_client_list[client_h]->m_str > CharPointLimit) {
				flag = true;
				game.m_client_list[client_h]->m_str--;
				to_be_restored_point++;
			}

			if (game.m_client_list[client_h]->m_dex > CharPointLimit) {
				flag = true;
				game.m_client_list[client_h]->m_dex--;
				to_be_restored_point++;
			}

			if (game.m_client_list[client_h]->m_vit > CharPointLimit) {
				flag = true;
				game.m_client_list[client_h]->m_vit--;
				to_be_restored_point++;
			}

			if (game.m_client_list[client_h]->m_int > CharPointLimit) {
				flag = true;
				game.m_client_list[client_h]->m_int--;
				to_be_restored_point++;
			}

			if (game.m_client_list[client_h]->m_mag > CharPointLimit) {
				flag = true;
				game.m_client_list[client_h]->m_mag--;
				to_be_restored_point++;
			}

			if (game.m_client_list[client_h]->m_charisma > CharPointLimit) {
				flag = true;
				game.m_client_list[client_h]->m_charisma--;
				to_be_restored_point++;
			}

			if (flag == false)	break;
			if (to_be_restored_point >= 0) break;
		}

		if (to_be_restored_point < 0) {
			while (to_be_restored_point != 0) {
				switch (hb::server::random_util::dice(1, 6)) {
				case 1:
					if (game.m_client_list[client_h]->m_str > game.m_base_stat_value) {
						game.m_client_list[client_h]->m_str--;
						to_be_restored_point++;
					}
					break;
				case 2:
					if (game.m_client_list[client_h]->m_vit > game.m_base_stat_value) {
						game.m_client_list[client_h]->m_vit--;
						to_be_restored_point++;
					}
					break;
				case 3:
					if (game.m_client_list[client_h]->m_dex > game.m_base_stat_value) {
						game.m_client_list[client_h]->m_dex--;
						to_be_restored_point++;
					}
					break;
				case 4:
					if (game.m_client_list[client_h]->m_mag > game.m_base_stat_value) {
						game.m_client_list[client_h]->m_mag--;
						to_be_restored_point++;
					}
					break;
				case 5:
					if (game.m_client_list[client_h]->m_int > game.m_base_stat_value) {
						game.m_client_list[client_h]->m_int--;
						to_be_restored_point++;
					}
					break;
				case 6:
					if (game.m_client_list[client_h]->m_charisma > game.m_base_stat_value) {
						game.m_client_list[client_h]->m_charisma--;
						to_be_restored_point++;
					}
					break;
				}
			}
		}
		else {
			while (to_be_restored_point != 0) {
				switch (hb::server::random_util::dice(1, 6)) {
				case 1:
					if (game.m_client_list[client_h]->m_str < CharPointLimit) {
						game.m_client_list[client_h]->m_str++;
						to_be_restored_point--;
					}
					break;
				case 2:
					if (game.m_client_list[client_h]->m_vit < CharPointLimit) {
						game.m_client_list[client_h]->m_vit++;
						to_be_restored_point--;
					}
					break;
				case 3:
					if (game.m_client_list[client_h]->m_dex < CharPointLimit) {
						game.m_client_list[client_h]->m_dex++;
						to_be_restored_point--;
					}
					break;
				case 4:
					if (game.m_client_list[client_h]->m_mag < CharPointLimit) {
						game.m_client_list[client_h]->m_mag++;
						to_be_restored_point--;
					}
					break;
				case 5:
					if (game.m_client_list[client_h]->m_int < CharPointLimit) {
						game.m_client_list[client_h]->m_int++;
						to_be_restored_point--;
					}
					break;
				case 6:
					if (game.m_client_list[client_h]->m_charisma < CharPointLimit) {
						game.m_client_list[client_h]->m_charisma++;
						to_be_restored_point--;
					}
					break;
				}
			}
		}

		verify_point = game.m_client_list[client_h]->m_str + game.m_client_list[client_h]->m_int +
			game.m_client_list[client_h]->m_vit + game.m_client_list[client_h]->m_dex +
			game.m_client_list[client_h]->m_mag + game.m_client_list[client_h]->m_charisma;

		if (verify_point != original_point) {
			hb::logger::log("Stat restoration (overflow) failed: player={} ({}/{})", game.m_client_list[client_h]->m_char_name, verify_point, original_point);

		}
		else {
			hb::logger::log("Stat restoration (overflow) succeeded: player={} ({}/{})", game.m_client_list[client_h]->m_char_name, verify_point, original_point);
		}
	}
}

int get_max_hp(CGame& game, int client_h)
{
	if (game.m_client_list[client_h] == 0) return 0;

	int ret = hb::shared::calc::max_hp(game.m_formula_engine,
		hb::shared::calc::vit{(double)game.m_client_list[client_h]->m_vit},
		hb::shared::calc::level{(double)game.m_client_list[client_h]->m_level},
		hb::shared::calc::str{(double)game.m_client_list[client_h]->m_str},
		hb::shared::calc::angelic_str{(double)game.m_client_list[client_h]->m_angelic_str});

	if (game.m_client_list[client_h]->m_side_effect_max_hp_down != 0)
		ret = ret - (ret / game.m_client_list[client_h]->m_side_effect_max_hp_down);

	return ret;
}

int get_max_mp(CGame& game, int client_h)
{
	if (game.m_client_list[client_h] == 0) return 0;

	return hb::shared::calc::max_mp(game.m_formula_engine,
		hb::shared::calc::mag{(double)game.m_client_list[client_h]->m_mag},
		hb::shared::calc::angelic_mag{(double)game.m_client_list[client_h]->m_angelic_mag},
		hb::shared::calc::level{(double)game.m_client_list[client_h]->m_level},
		hb::shared::calc::intel{(double)game.m_client_list[client_h]->m_int},
		hb::shared::calc::angelic_int{(double)game.m_client_list[client_h]->m_angelic_int});
}

int get_max_sp(CGame& game, int client_h)
{
	if (game.m_client_list[client_h] == 0) return 0;

	return hb::shared::calc::max_sp(game.m_formula_engine,
		hb::shared::calc::str{(double)game.m_client_list[client_h]->m_str},
		hb::shared::calc::angelic_str{(double)game.m_client_list[client_h]->m_angelic_str},
		hb::shared::calc::level{(double)game.m_client_list[client_h]->m_level});
}

bool add_client_short_cut(CGame& game, int client_h)
{
	

	for(int i = 0; i < MaxClients; i++)
		if (game.m_client_shortcut[i] == client_h) return false;

	for(int i = 0; i < MaxClients; i++)
		if (game.m_client_shortcut[i] == 0) {
			game.m_client_shortcut[i] = client_h;
			return true;
		}

	return false;
}

void remove_client_short_cut(CGame& game, int client_h)
{
	

	for(int i = 0; i < MaxClients + 1; i++)
		if (game.m_client_shortcut[i] == client_h) {
			game.m_client_shortcut[i] = 0;
			break;
		}

	for(int i = 0; i < MaxClients; i++)
		if ((game.m_client_shortcut[i] == 0) && (game.m_client_shortcut[i + 1] != 0)) {
			game.m_client_shortcut[i] = game.m_client_shortcut[i + 1];
			game.m_client_shortcut[i + 1] = 0;
		}
}

} // namespace hb::server::player_stats
