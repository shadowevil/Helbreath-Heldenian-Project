#include "player_persistence.h"
#include "build_flags.h"
#include "game.h"
#include "client.h"
#include "item_manager.h"
#include "quest_manager.h"
#include "special_event.h"
#include "player_modes.h"
#include "player_stats.h"
#include "player_progression.h"
#include "db/player_store.h"
#include "db/player_health.h"
#include "unsaved_sessions.h"
#include "map.h"
#include "net_messages.h"
#include "refusal_log.h"
#include "packet/shared_packets.h"
#include "action/health.h"
#include "time_utils.h"
#include "log.h"
#include "server_log_channels.h"
#include "string_compat.h"
#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <format>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>
#include "login_server.h"
#include "entity/character_look.h"
#include "online_list.h"

using namespace hb::shared::net;
using namespace hb::server::net;
using namespace hb::server::config;
using namespace hb::shared::action;
using namespace hb::shared::direction;
using namespace hb::shared::item;
using hb::log_channel;
namespace sock = hb::shared::net::socket;
namespace health = hb::server::action::health;
namespace hp_cause = hb::server::action::hp_cause;

namespace hb::server::player_persistence
{

/// <summary>Re-applies the Merien stone durability bonus to a loaded non-custom shield or armor, on top of the durability the item already has (config max plus any prefix bonus, as it was when the upgrade ran): one +15% step per upgrade level (stone_level, capped at the upgrade's maximum), each truncated to a short exactly as ItemManager::request_item_upgrade_handler compounds it in-session, and the result clamped to a short. The final max is stored in special_effect_value1, as the upgrade does. Items the upgrade refuses, other kinds, and level 0 are left alone (HH-0310).</summary>
/// <tags>item load, durability, merien upgrade</tags>
static void restore_merien_upgrade_durability(CItem& item)
{
	if (item.m_instance.custom_made) return;
	const int level = (std::min)(item.m_instance.stone_level(), ItemManager::merien_max_level);
	if (level <= 0) return;
	if (ItemManager::merien_durability_route(item) == 0) return;

	for (int step = 0; step < level; step++)
	{
		const double current = static_cast<double>(item.m_durability);
		const double next = current + 0.15f * current;
		item.m_durability = (next >= 32767.0) ? 32767 : static_cast<short>(next);
	}
	item.m_instance.special_effect_value1 = static_cast<short>(item.m_durability);
}

void set_custom_made_durability(CItem& item)
{
	if (!item.m_instance.custom_made) return;

	if (item.m_instance.special_effect_value1 > 0)
	{
		item.m_durability = item.m_instance.special_effect_value1;
		return;
	}
	item.m_durability += item.m_durability * item.m_instance.special_effect_value2 / 100;
	if (item.m_durability < 1) item.m_durability = 1;
	item.m_instance.special_effect_value1 = static_cast<short>(item.m_durability);
}

/// <summary>Makes the item a stored row describes; null when the item list has no such id, or the item cannot be made with the row's +N.</summary>
/// <tags>item load, character load</tags>
template <typename Row>
static std::unique_ptr<CItem> make_loaded_item(CGame& game, const Row& row)
{
	auto item = std::make_unique<CItem>();
	if (!game.m_item_manager->init_item_attr(item.get(), row.item_id)) return nullptr;

	// no item holds zero units; repair rows saved with count 0 (HH-0284, HH-0298)
	item->m_instance.count = (row.count == 0) ? 1 : row.count;
	item->m_instance.touch_effect_type = row.touch_effect_type;
	item->m_instance.touch_effect_value1 = row.touch_effect_value1;
	item->m_instance.touch_effect_value2 = row.touch_effect_value2;
	item->m_instance.touch_effect_value3 = row.touch_effect_value3;
	item->m_instance.item_color = row.item_color;
	item->m_instance.special_effect_value1 = row.spec_effect_value1;
	item->m_instance.special_effect_value2 = row.spec_effect_value2;
	item->m_instance.special_effect_value3 = row.spec_effect_value3;
	item->m_instance.cur_durability = static_cast<short>(row.cur_durability);
	item->load_attributes_from(row);
	const CItem& config = *game.m_item_config_list[row.item_id];
	if (!config.can_be_made(item->m_instance.made_plus())) return nullptr;
	item->take_numbers(config);

	set_custom_made_durability(*item);
	game.m_item_manager->adjust_rare_item_value(item.get());
	restore_merien_upgrade_durability(*item);
	if (item->m_instance.cur_durability > item->m_durability) item->m_instance.cur_durability = item->m_durability;
	return item;
}

/// <summary>Puts a kept item into the first free slot of a list, or onto a stack of the same item.</summary>
/// <tags>item load, kept items, stack</tags>
/// <returns>The slot it took, or no slot when there is no room (item is left alone) or a stack took it.</returns>
static std::optional<std::size_t> place_kept_item(std::span<CItem*> slots, std::unique_ptr<CItem>& item)
{
	std::optional<std::size_t> free_slot;
	for (std::size_t i = 0; i < slots.size(); i++)
	{
		if (slots[i] == nullptr)
		{
			if (!free_slot) free_slot = i;
		}
		else if (item->is_stackable() && slots[i]->m_id_num == item->m_id_num)
		{
			slots[i]->m_instance.count += item->m_instance.count;
			item.reset();
			return std::nullopt;
		}
	}
	if (free_slot) slots[*free_slot] = item.release();
	return free_slot;
}

/// <summary>Logs a kept row whose item cannot be made with the row's +N; any other reason a row is kept is not named here.</summary>
/// <tags>item load, kept items, made with</tags>
template <typename Row>
static void log_unmakeable_row(const CGame& game, const CClient& client, std::string_view place, const Row& row)
{
	if (row.item_id < 0 || row.item_id >= hb::server::config::MaxItemTypes || game.m_item_config_list[row.item_id] == nullptr) return;
	const CItem& config = *game.m_item_config_list[row.item_id];
	item_instance_data stored;
	stored.enchant_bonus = static_cast<uint8_t>(row.enchant_bonus);
	if (config.can_be_made(stored.made_plus())) return;
	hb::logger::warn("Character load: '{}' {} item {} is stored as made with +{}, the most it can have is +{}; the row is kept",
		hb::server::escape_log_text(client.m_char_name), place, row.item_id, stored.made_plus(), static_cast<int>(config.m_plus_max));
}

/// <summary>Returns the kept items that can be loaded and have room, unequipped; numbers the rest for the next save (HH-0538).</summary>
/// <tags>item load, kept items, character load</tags>
static void return_kept_items(CGame& game, int client_h)
{
	CClient& client = *game.m_client_list[client_h];

	std::vector<item_row> kept;
	for (item_row& row : client.m_kept_items)
	{
		std::unique_ptr<CItem> item = make_loaded_item(game, row);
		const bool known = item != nullptr;
		const std::optional<std::size_t> slot = known ? place_kept_item(client.m_item_list, item) : std::nullopt;
		if (!known || item != nullptr) // no such item, or no room
		{
			row.slot = kept_item_first_slot + static_cast<int>(kept.size());
			log_unmakeable_row(game, client, "bag", row);
			kept.push_back(row);
			continue;
		}
		if (!slot) continue;
		client.m_item_pos_list[*slot].x = static_cast<short>(std::clamp<int>(row.pos_x,
			hb::shared::limits::InventoryPosMinX, hb::shared::limits::InventoryPosMaxX));
		client.m_item_pos_list[*slot].y = static_cast<short>(std::clamp<int>(row.pos_y,
			hb::shared::limits::InventoryPosMinY, hb::shared::limits::InventoryPosMaxY));
	}
	client.m_kept_items = std::move(kept);

	std::vector<bank_item_row> kept_bank;
	for (bank_item_row& row : client.m_kept_bank_items)
	{
		std::unique_ptr<CItem> item = make_loaded_item(game, row);
		if (item != nullptr)
		{
			place_kept_item(client.m_item_in_bank_list, item);
			if (item == nullptr) continue;
		}
		row.slot = kept_item_first_slot + static_cast<int>(kept_bank.size());
		log_unmakeable_row(game, client, "bank", row);
		kept_bank.push_back(row);
	}
	client.m_kept_bank_items = std::move(kept_bank);

	if (!client.m_kept_items.empty() || !client.m_kept_bank_items.empty())
	{
		hb::logger::warn("Character load: '{}' keeps {} bag and {} bank item(s) that cannot be loaded",
			hb::server::escape_log_text(client.m_char_name), client.m_kept_items.size(), client.m_kept_bank_items.size());
	}
}

/// <summary>Puts a stored look outside what a client can draw back in range. The hair colour stays: a colour with no tint draws untinted, and the hair colour potion leaves the creation range.</summary>
/// <tags>character load, appearance, validation</tags>
static void bound_look(character_state& state)
{
	namespace look = hb::shared::character_look;
	if (look::is_gender(state.sex) && look::is_skin(state.skin) && look::is_hair_style(state.hair_style) && look::is_underwear(state.underwear)) return;

	hb::logger::warn<hb::log_channel::security>("Character '{}' is stored with an invalid look: gender={} skin={} hair={} underwear={}",
		hb::server::escape_log_text(state.character_name), state.sex, state.skin, state.hair_style, state.underwear);
	look::bound_stored(state.sex, state.skin, state.hair_style, state.underwear);
}

bool load_player_data_from_db(CGame& game, int client_h)
{
	if (game.m_client_list[client_h] == 0) return false;

	// The last line of HH-0505: whatever let the session get here, rows older than its data are not loaded
	if (game.m_unsaved_sessions->refuses_blocked("Character load", game.m_client_list[client_h]->m_account_name)) {
		return false;
	}

	hb::server::db::player_db* db = hb::server::db::open_player_database();
	if (db == nullptr) {
		return false;
	}

	character_state state = {};
	if (!load_character_state(db, game.m_client_list[client_h]->m_char_name, state)) {
		return false;
	}
	// A part that fails to read fails the whole load, so the client is deleted unsaved and a half-loaded character
	// never overwrites its rows (HH-0186)
	const auto part_failed = [&](const char* part) {
		hb::logger::error("Character load failed reading {} for '{}': {}", part,
			hb::server::escape_log_text(game.m_client_list[client_h]->m_char_name), db->last_error());
		return false;
	};
	// player.db holds every account's characters: only the logged-in account's character loads
	if (hb_stricmp(state.account_name, game.m_client_list[client_h]->m_account_name) != 0) {
		hb::logger::warn<hb::log_channel::security>("Character load refused: '{}' belongs to another account than '{}'",
			hb::server::escape_log_text(game.m_client_list[client_h]->m_char_name),
			hb::server::escape_log_text(game.m_client_list[client_h]->m_account_name));
		return false;
	}

	std::memset(game.m_client_list[client_h]->m_profile, 0, sizeof(game.m_client_list[client_h]->m_profile));
	std::snprintf(game.m_client_list[client_h]->m_profile, sizeof(game.m_client_list[client_h]->m_profile), "%s", state.profile);

	std::memset(game.m_client_list[client_h]->m_location, 0, sizeof(game.m_client_list[client_h]->m_location));
	std::snprintf(game.m_client_list[client_h]->m_location, sizeof(game.m_client_list[client_h]->m_location), "%s", state.location);

	std::memset(game.m_client_list[client_h]->m_map_name, 0, sizeof(game.m_client_list[client_h]->m_map_name));
	std::snprintf(game.m_client_list[client_h]->m_map_name, sizeof(game.m_client_list[client_h]->m_map_name), "%s", state.map_name);
	game.m_client_list[client_h]->m_map_index = -1;
	for(int i = 0; i < MaxMaps; i++) {
		if ((game.m_map_list[i] != 0) && (memcmp(game.m_map_list[i]->m_name, game.m_client_list[client_h]->m_map_name, 10) == 0)) {
			game.m_client_list[client_h]->m_map_index = (char)i;
			break;
		}
	}
	if (game.m_client_list[client_h]->m_map_index == -1) {
		hb::logger::log("Player '{}' tried to enter unknown map: {}", game.m_client_list[client_h]->m_char_name, game.m_client_list[client_h]->m_map_name);
		return false;
	}

	game.m_client_list[client_h]->m_x = (short)state.map_x;
	game.m_client_list[client_h]->m_y = (short)state.map_y;
	// Rows saved at 0 HP before the save clamp (HH-0160) load alive with 30 HP, matching the 3.82 save
	constexpr int dead_save_hp = 30;
	health::set(game, health::player(client_h), state.hp > 0 ? state.hp : dead_save_hp, hp_cause::load);
	game.m_client_list[client_h]->m_mp = state.mp;
	game.m_client_list[client_h]->m_sp = state.sp;
	game.m_client_list[client_h]->m_level = state.level;
	game.m_client_list[client_h]->m_rating = state.rating;
	game.m_client_list[client_h]->m_str = state.str;
	game.m_client_list[client_h]->m_int = state.intl;
	game.m_client_list[client_h]->m_vit = state.vit;
	game.m_client_list[client_h]->m_dex = state.dex;
	game.m_client_list[client_h]->m_mag = state.mag;
	game.m_client_list[client_h]->m_charisma = state.chr;
	game.m_client_list[client_h]->m_luck = state.luck;
	game.m_client_list[client_h]->m_exp = state.exp;
	game.m_client_list[client_h]->m_levelup_pool = state.lu_pool;
	game.m_client_list[client_h]->m_enemy_kill_count = state.enemy_kill_count;
	game.m_client_list[client_h]->m_player_kill_count = state.pk_count;
	game.m_client_list[client_h]->m_reward_gold = state.reward_gold;
	game.m_client_list[client_h]->m_down_skill_index = CClient::is_skill(state.down_skill_index) ? state.down_skill_index : -1;
	game.m_client_list[client_h]->m_char_id_num1 = (short)state.id_num1;
	game.m_client_list[client_h]->m_char_id_num2 = (short)state.id_num2;
	game.m_client_list[client_h]->m_char_id_num3 = (short)state.id_num3;
	bound_look(state);
	game.m_client_list[client_h]->m_sex = (char)state.sex;
	game.m_client_list[client_h]->m_skin = (char)state.skin;
	game.m_client_list[client_h]->m_hair_style = (char)state.hair_style;
	game.m_client_list[client_h]->m_hair_color = (char)state.hair_color;
	game.m_client_list[client_h]->m_underwear = (char)state.underwear;
	game.m_client_list[client_h]->m_hunger_status = state.hunger_status;
	game.m_client_list[client_h]->m_time_left_rating = state.timeleft_rating;
	game.m_client_list[client_h]->m_time_left_force_recall = state.timeleft_force_recall;
	game.m_client_list[client_h]->m_time_left_firm_stamina = state.timeleft_firm_stamina;
	game.m_client_list[client_h]->m_penalty_block_year = state.penalty_block_year;
	game.m_client_list[client_h]->m_penalty_block_month = state.penalty_block_month;
	game.m_client_list[client_h]->m_penalty_block_day = state.penalty_block_day;
	game.m_client_list[client_h]->m_quest = state.quest_number;
	game.m_client_list[client_h]->m_quest_id = state.quest_id;
	game.m_client_list[client_h]->m_cur_quest_count = state.current_quest_count;
	game.m_client_list[client_h]->m_quest_reward_type = state.quest_reward_type;
	game.m_client_list[client_h]->m_quest_reward_amount = state.quest_reward_amount;
	game.m_client_list[client_h]->m_contribution = state.contribution;
	game.m_client_list[client_h]->m_war_contribution = state.war_contribution;
	game.m_client_list[client_h]->m_is_quest_completed = (state.quest_completed != 0);
	game.m_client_list[client_h]->m_special_event_id = state.special_event_id;
	game.m_client_list[client_h]->m_super_attack_left = state.super_attack_left;
	game.m_client_list[client_h]->m_special_ability_time = state.special_ability_time;
	std::memset(game.m_client_list[client_h]->m_locked_map_name, 0, sizeof(game.m_client_list[client_h]->m_locked_map_name));
	std::snprintf(game.m_client_list[client_h]->m_locked_map_name, sizeof(game.m_client_list[client_h]->m_locked_map_name), "%s", state.locked_map_name);
	game.m_client_list[client_h]->m_locked_map_time = state.locked_map_time;
	game.m_client_list[client_h]->m_crusade_duty = state.crusade_job;
	game.m_client_list[client_h]->m_crusade_guid = state.crusade_guid;
	game.m_client_list[client_h]->m_construction_point = state.construct_point;
	game.m_client_list[client_h]->m_dead_penalty_time = state.dead_penalty_time;
	// A stored party id is never a membership: parties live in memory
	game.m_client_list[client_h]->m_party_id = 0;
	game.m_client_list[client_h]->m_gizon_item_upgrade_left = state.gizon_item_upgrade_left;
	game.m_client_list[client_h]->m_appearance = state.appearance;

	for(int i = 0; i < hb::shared::limits::MaxItems; i++) {
		if (game.m_client_list[client_h]->m_item_list[i] != 0) {
			delete game.m_client_list[client_h]->m_item_list[i];
			game.m_client_list[client_h]->m_item_list[i] = 0;
		}
		game.m_client_list[client_h]->m_item_pos_list[i].x = 40;
		game.m_client_list[client_h]->m_item_pos_list[i].y = 30;
		game.m_client_list[client_h]->m_is_item_equipped[i] = false;
	}

	for(int i = 0; i < hb::shared::limits::MaxBankItems; i++) {
		if (game.m_client_list[client_h]->m_item_in_bank_list[i] != 0) {
			delete game.m_client_list[client_h]->m_item_in_bank_list[i];
			game.m_client_list[client_h]->m_item_in_bank_list[i] = 0;
		}
	}

	std::vector<indexed_value> positionsX;
	std::vector<indexed_value> positionsY;
	if (!load_character_item_positions(db, game.m_client_list[client_h]->m_char_name, positionsX, positionsY)) {
		return part_failed("item positions");
	}
	for (size_t i = 0; i < positionsX.size(); i++) {
		int slot = positionsX[i].index;
		if (slot >= 0 && slot < hb::shared::limits::MaxItems) {
			game.m_client_list[client_h]->m_item_pos_list[slot].x = static_cast<short>(std::clamp<int>(positionsX[i].value,
				hb::shared::limits::InventoryPosMinX, hb::shared::limits::InventoryPosMaxX));
			game.m_client_list[client_h]->m_item_pos_list[slot].y = static_cast<short>(std::clamp<int>(positionsY[i].value,
				hb::shared::limits::InventoryPosMinY, hb::shared::limits::InventoryPosMaxY));
		}
	}

	std::vector<item_row> items;
	if (!load_character_items(db, game.m_client_list[client_h]->m_char_name, items)) {
		return part_failed("items");
	}
	game.m_client_list[client_h]->m_kept_items.clear();
	for (const auto& row : items) {
		std::unique_ptr<CItem> item;
		if (row.slot >= 0 && row.slot < hb::shared::limits::MaxItems) item = make_loaded_item(game, row);
		if (item == nullptr) {
			game.m_client_list[client_h]->m_kept_items.push_back(row);
			continue;
		}
		game.m_client_list[client_h]->m_item_list[row.slot] = item.release();
	}

	std::vector<bank_item_row> bankItems;
	if (!load_character_bank_items(db, game.m_client_list[client_h]->m_char_name, bankItems)) {
		return part_failed("bank items");
	}
	game.m_client_list[client_h]->m_kept_bank_items.clear();
	for (const auto& row : bankItems) {
		std::unique_ptr<CItem> item;
		if (row.slot >= 0 && row.slot < hb::shared::limits::MaxBankItems) item = make_loaded_item(game, row);
		if (item == nullptr) {
			game.m_client_list[client_h]->m_kept_bank_items.push_back(row);
			continue;
		}
		game.m_client_list[client_h]->m_item_in_bank_list[row.slot] = item.release();
	}

	std::vector<indexed_value> equips;
	if (!load_character_item_equips(db, game.m_client_list[client_h]->m_char_name, equips)) {
		return part_failed("item equips");
	}
	for (const auto& equip : equips) {
		if (equip.index >= 0 && equip.index < hb::shared::limits::MaxItems) {
			game.m_client_list[client_h]->m_is_item_equipped[equip.index] = (equip.value != 0);
		}
	}

	int packedIndex = 0;
	for(int i = 0; i < hb::shared::limits::MaxItems; i++) {
		if (game.m_client_list[client_h]->m_item_list[i] == 0) {
			continue;
		}
		if (i != packedIndex) {
			game.m_client_list[client_h]->m_item_list[packedIndex] = game.m_client_list[client_h]->m_item_list[i];
			game.m_client_list[client_h]->m_item_list[i] = 0;
			game.m_client_list[client_h]->m_item_pos_list[packedIndex] = game.m_client_list[client_h]->m_item_pos_list[i];
			game.m_client_list[client_h]->m_is_item_equipped[packedIndex] = game.m_client_list[client_h]->m_is_item_equipped[i];
		}
		packedIndex++;
	}
	for(int i = packedIndex; i < hb::shared::limits::MaxItems; i++) {
		game.m_client_list[client_h]->m_item_pos_list[i].x = 40;
		game.m_client_list[client_h]->m_item_pos_list[i].y = 30;
		game.m_client_list[client_h]->m_is_item_equipped[i] = false;
	}

	packedIndex = 0;
	for(int i = 0; i < hb::shared::limits::MaxBankItems; i++) {
		if (game.m_client_list[client_h]->m_item_in_bank_list[i] == 0) {
			continue;
		}
		if (i != packedIndex) {
			game.m_client_list[client_h]->m_item_in_bank_list[packedIndex] = game.m_client_list[client_h]->m_item_in_bank_list[i];
			game.m_client_list[client_h]->m_item_in_bank_list[i] = 0;
		}
		packedIndex++;
	}
	for(int i = packedIndex; i < hb::shared::limits::MaxBankItems; i++) {
		game.m_client_list[client_h]->m_item_in_bank_list[i] = 0;
	}

	return_kept_items(game, client_h);

	for(int i = 0; i < DEF_MAXITEMEQUIPPOS; i++) {
		game.m_client_list[client_h]->m_item_equipment_status[i] = -1;
	}

	for(int i = 0; i < hb::shared::limits::MaxItems; i++) {
		if ((game.m_client_list[client_h]->m_item_list[i] != 0) && game.m_client_list[client_h]->m_is_item_equipped[i]) {
			if (game.m_client_list[client_h]->m_item_list[i]->get_item_type() == hb::shared::item::item_type::equipment) {
				if (game.m_item_manager->equip_item_handler(client_h, i) == false) {
					game.m_client_list[client_h]->m_is_item_equipped[i] = false;
				}
			}
			else {
				game.m_client_list[client_h]->m_is_item_equipped[i] = false;
			}
		}
	}

	for(int i = 0; i < hb::shared::limits::MaxMagicType; i++) {
		game.m_client_list[client_h]->m_magic_mastery[i] = 0;
	}
	std::vector<indexed_value> magicMastery;
	if (!load_character_magic_mastery(db, game.m_client_list[client_h]->m_char_name, magicMastery)) {
		return part_failed("magic mastery");
	}
	for (const auto& entry : magicMastery) {
		if (entry.index >= 0 && entry.index < hb::shared::limits::MaxMagicType) {
			game.m_client_list[client_h]->m_magic_mastery[entry.index] = (char)entry.value;
		}
	}

	for(int i = 0; i < hb::shared::limits::MaxSkillType; i++) {
		game.m_client_list[client_h]->m_skill_mastery[i] = 0;
		game.m_client_list[client_h]->m_skill_progress[i] = 0;
	}
	std::vector<indexed_value> skillMastery;
	if (!load_character_skill_mastery(db, game.m_client_list[client_h]->m_char_name, skillMastery)) {
		return part_failed("skill mastery");
	}
	for (const auto& entry : skillMastery) {
		if (entry.index >= 0 && entry.index < hb::shared::limits::MaxSkillType) {
			constexpr int full_mastery = 100;
			game.m_client_list[client_h]->m_skill_mastery[entry.index] = static_cast<unsigned char>(std::clamp(entry.value, 0, full_mastery));
		}
	}

	std::vector<indexed_value> skillSsn;
	if (!load_character_skill_ssn(db, game.m_client_list[client_h]->m_char_name, skillSsn)) {
		return part_failed("skill ssn");
	}
	for (const auto& entry : skillSsn) {
		if (entry.index >= 0 && entry.index < hb::shared::limits::MaxSkillType) {
			game.m_client_list[client_h]->m_skill_progress[entry.index] = entry.value;
		}
	}

	short tmp_type = 0;
	if (game.m_client_list[client_h]->m_sex == 1) {
		tmp_type = 1;
	}
	else if (game.m_client_list[client_h]->m_sex == 2) {
		tmp_type = 4;
	}
	switch (game.m_client_list[client_h]->m_skin) {
	case 1:
		break;
	case 2:
		tmp_type += 1;
		break;
	case 3:
		tmp_type += 2;
		break;
	}
	game.m_client_list[client_h]->m_type = tmp_type;
	game.m_client_list[client_h]->m_appearance.hair_style = game.m_client_list[client_h]->m_hair_style;
	game.m_client_list[client_h]->m_appearance.hair_color = game.m_client_list[client_h]->m_hair_color;
	game.m_client_list[client_h]->m_appearance.underwear_type = game.m_client_list[client_h]->m_underwear;
	game.m_client_list[client_h]->m_appearance.skin_color = game.m_client_list[client_h]->m_skin;

	if (game.m_client_list[client_h]->m_char_id_num1 == 0) {
		int temp1 = 1;
		int temp2 = 1;
		for(int i = 0; i < 10; i++) {
			temp1 += game.m_client_list[client_h]->m_char_name[i];
			temp2 += abs(game.m_client_list[client_h]->m_char_name[i] ^ game.m_client_list[client_h]->m_char_name[i]);
		}
		game.m_client_list[client_h]->m_char_id_num1 = (short)GameClock::GetTimeMS();
		game.m_client_list[client_h]->m_char_id_num2 = (short)temp1;
		game.m_client_list[client_h]->m_char_id_num3 = (short)temp2;
	}

	game.m_client_list[client_h]->m_speed_hack_check_exp = game.m_client_list[client_h]->m_exp;
	if (memcmp(game.m_client_list[client_h]->m_location, "NONE", 4) == 0) {
		game.m_client_list[client_h]->m_is_neutral = true;
	}

	game.m_client_list[client_h]->m_blocked_accounts.clear();
	game.m_client_list[client_h]->m_blocked_accounts_list.clear();
	game.m_client_list[client_h]->m_block_list_dirty = false;
	std::vector<std::pair<std::string, std::string>> blocks;
	if (load_block_list(db, game.m_client_list[client_h]->m_account_name, blocks)) {
		for (const auto& entry : blocks) {
			game.m_client_list[client_h]->m_blocked_accounts.insert(entry.first);
			game.m_client_list[client_h]->m_blocked_accounts_list.push_back(entry);
		}
	}

	game.m_unsaved_sessions->note_loaded(game.m_client_list[client_h]->m_account_name);
	return true;
}

void init_player_data(CGame& game, int client_h, char* data, uint32_t size)
{
	char quest_remain;
	int     ret, total_points;
	bool    ret_ok;

	if (game.m_client_list[client_h] == 0) return;
	if (game.m_client_list[client_h]->m_is_init_complete) return;





	game.m_client_list[client_h]->m_hit_ratio = 0;
	game.m_client_list[client_h]->m_defense_ratio = 0;
	game.m_client_list[client_h]->m_side = 0;

	ret_ok = load_player_data_from_db(game, client_h);
	if (ret_ok == false) {
		game.delete_client(client_h, false, true);
		return;
	}

	hb::server::player_stats::restore_player_characteristics(game, client_h);

	{
		int* stats[] = {
			&game.m_client_list[client_h]->m_str, &game.m_client_list[client_h]->m_int,
			&game.m_client_list[client_h]->m_vit, &game.m_client_list[client_h]->m_dex,
			&game.m_client_list[client_h]->m_mag, &game.m_client_list[client_h]->m_charisma
		};
		for (auto* stat : stats)
		{
			if (*stat > game.m_max_stat_value)
			{
				game.m_client_list[client_h]->m_levelup_pool += (*stat - game.m_max_stat_value);
				*stat = game.m_max_stat_value;
			}
		}
	}

	hb::server::player_progression::restore_player_rating(game, client_h);

	if ((game.m_client_list[client_h]->m_x == -1) && (game.m_client_list[client_h]->m_y == -1)) {
		hb::server::map::get_map_initial_point(game, game.m_client_list[client_h]->m_map_index, &game.m_client_list[client_h]->m_x, &game.m_client_list[client_h]->m_y, game.m_client_list[client_h]->m_location);
	}

	hb::server::player_modes::set_playing_status(game, client_h);
	game.m_client_list[client_h]->m_status.pk = (game.m_client_list[client_h]->m_player_kill_count != 0) ? 1 : 0;
	game.m_client_list[client_h]->m_status.citizen = (game.m_client_list[client_h]->m_side != 0) ? 1 : 0;
	game.m_client_list[client_h]->m_status.aresden = (game.m_client_list[client_h]->m_side == 1) ? 1 : 0;
	game.m_client_list[client_h]->m_status.hunter = game.m_client_list[client_h]->m_is_player_civil ? 1 : 0;

	if (game.m_client_list[client_h]->m_level > 100)
		if (game.m_client_list[client_h]->m_is_player_civil)
			hb::server::player_modes::force_change_play_mode(game, client_h, false);

	game.m_client_list[client_h]->m_next_level_exp = game.m_level_exp_table[game.m_client_list[client_h]->m_level + 1];

	game.m_item_manager->calc_total_item_effect(client_h, -1, true); //false
	hb::server::player_stats::calc_total_weight(game, client_h);

	total_points = 0;
	for(int i = 0; i < hb::shared::limits::MaxSkillType; i++)
		total_points += game.m_client_list[client_h]->m_skill_mastery[i];
#ifndef TESTER_ONLY
	// Skill point validation — disabled in tester builds for tester menu "Max all skills"
	if ((total_points - 21 > MaxSkillPoints) ) {
		try
		{
			hb::logger::warn<log_channel::security>("Packet editing: IP={} player={}, exceeds allowed skill points ({})", game.m_client_list[client_h]->m_ip_address, game.m_client_list[client_h]->m_char_name, total_points);
			game.delete_client(client_h, true, true);
		}
		catch (...)
		{
		}
		return;
	}
#endif

	hb::server::special_event::check_special_event(game, client_h);
	game.m_item_manager->validate_equipped_items(client_h);

	game.send_notify_msg(0, client_h, Notify::Hunger, game.m_client_list[client_h]->m_hunger_status, 0, 0, 0);

	if (game.m_client_list[client_h]->m_quest > 0) {
		if(game.m_client_list[client_h]->m_quest >= hb::server::config::MaxQuestType || !game.m_quest_manager->m_quest_config_list[game.m_client_list[client_h]->m_quest])
		{
			game.m_client_list[client_h]->m_quest = 0;
			game.m_client_list[client_h]->m_cur_quest_count = 0;
			game.m_client_list[client_h]->m_quest_reward_amount = 0;
			game.m_client_list[client_h]->m_quest_reward_type = 0;
			game.m_client_list[client_h]->m_is_quest_completed = false;
		}
		else {
			quest_remain = (game.m_quest_manager->m_quest_config_list[game.m_client_list[client_h]->m_quest]->m_max_count - game.m_client_list[client_h]->m_cur_quest_count);
			game.send_notify_msg(0, client_h, Notify::QuestCounter, quest_remain, 0, 0, 0);
			game.m_quest_manager->check_is_quest_completed(client_h);
		}
	}

	if (game.m_client_list[client_h] == 0) {
		hb::logger::log("Client {}: init player data failed (socket error), disconnected", client_h);
		return;
	}

	hb::net::PacketResponseInitPlayer pkt{};
	pkt.header.msg_id = MsgId::ResponseInitPlayer;
	pkt.header.msg_type = MsgType::Confirm;

	ret = game.m_client_list[client_h]->m_socket->send_msg(reinterpret_cast<char*>(&pkt), sizeof(pkt));
	switch (ret) {
	case sock::Event::QueueFull:
	case sock::Event::SocketError:
	case sock::Event::CriticalError:
	case sock::Event::SocketClosed:
		hb::logger::log("Client {}: init player data socket error, disconnected", client_h);

		game.delete_client(client_h, false, true);
		return;
	}

	game.m_client_list[client_h]->m_is_init_complete = true;
	hb::server::online_list::player_joined(game, client_h);
}

save_counts save_all_players(CGame& game)
{
	save_counts counts;
	for (int i = 1; i < MaxClients; i++)
	{
		if (game.m_client_list[i] != nullptr && game.m_client_list[i]->m_is_init_complete)
		{
			(g_login->local_save_player_data(i) ? counts.saved : counts.failed)++;
		}
	}
	return counts;
}

/// <summary>The sessions a stop saves, in groups of at most `size` (0 counts as 1).</summary>
static std::vector<std::vector<CClient*>> stop_units(CGame& game, std::size_t size)
{
	std::vector<std::vector<CClient*>> units;
	for (int i = 1; i < MaxClients; i++)
	{
		if (game.m_client_list[i] != nullptr && game.m_client_list[i]->m_is_init_complete)
		{
			if (units.empty() || units.back().size() >= size)
			{
				units.emplace_back();
			}
			units.back().push_back(game.m_client_list[i]);
		}
	}
	return units;
}

/// <summary>Saves the units until `is_over`; whoever is not saved stays blocked. A database that is down skips every save.</summary>
static save_counts save_units_at_stop(hb::server::unsaved::unsaved_sessions& unsaved, const std::vector<std::vector<CClient*>>& units, const std::function<bool()>& is_over)
{
	using hb::server::db::save_result;

	save_counts counts;
	for (const std::vector<CClient*>& unit : units)
	{
		bool ended = is_over();
		if (!ended && unit.size() > 1 && g_login->save_player_group(unit))
		{
			counts.saved += static_cast<int>(unit.size());
			unsaved.write_stop_removals(std::chrono::steady_clock::now());
			continue;
		}
		for (CClient* client : unit)
		{
			unsaved.write_stop_removals(std::chrono::steady_clock::now());
			ended = ended || (unit.size() > 1 && is_over());
			const save_result result = ended ? save_result::skipped : g_login->save_player_data(*client);
			if (result == save_result::saved)
			{
				counts.saved++;
				continue;
			}
			unsaved.note_stop_failure(*client, result);
			counts.failed++;
		}
		unsaved.write_stop_removals(std::chrono::steady_clock::now());
	}
	return counts;
}

void save_all_at_stop(CGame& game, const stop_deadline& deadline, std::size_t group_size)
{
	// Under a deadline one lock must not use up the time that is left
	constexpr std::chrono::milliseconds short_lock_wait{250};
	bool has_short_wait = false;
	const std::function<bool()> is_over = [&] {
		const std::optional<std::chrono::steady_clock::time_point> end = deadline();
		hb::server::db::player_db* db = end && !has_short_wait ? hb::server::db::open_player_database() : nullptr;
		if (db != nullptr)
		{
			has_short_wait = db->set_lock_wait(short_lock_wait);
		}
		return end && std::chrono::steady_clock::now() >= *end;
	};

	hb::server::unsaved::unsaved_sessions& unsaved = *game.m_unsaved_sessions;
	const std::vector<std::vector<CClient*>> units = stop_units(game, group_size);
	for (const std::vector<CClient*>& unit : units)
	{
		for (CClient* client : unit)
		{
			client->m_saved_rows.verify_next();
			unsaved.block_at_stop(*client);
		}
	}
	unsaved.write_file(std::chrono::steady_clock::now());
	const std::vector<hb::server::unsaved::blocked_info> blocks = unsaved.list();
	const auto not_on_disk = std::count_if(blocks.begin(), blocks.end(), [](const hb::server::unsaved::blocked_info& info) { return !info.on_disk; });
	if (not_on_disk > 0)
	{
		hb::logger::error("unsaved: {} of {} block(s) are NOT on disk before the saves of the stop; if it is killed now, those accounts can load old rows", not_on_disk, blocks.size());
	}

	// A database that is down gets one fresh probe; after that nothing more is tried
	if (!is_over())
	{
		(void)unsaved.probe_now(std::chrono::steady_clock::now());
	}
	const save_counts counts = save_units_at_stop(unsaved, units, is_over);
	unsaved.retry_all(std::chrono::steady_clock::now(), is_over);
	unsaved.finish_file(std::chrono::steady_clock::now());

	hb::logger::log("Saved {} player(s), {} could not be saved", counts.saved, counts.failed);
	for (const hb::server::unsaved::blocked_info& info : unsaved.list())
	{
		const std::string others = hb::server::unsaved::other_names(info);
		hb::logger::error("unsaved: {} (character '{}' level {}) is blocked, the block is {}{}",
			hb::server::unsaved::block_id(info.block), hb::server::escape_log_text(info.block.character), info.block.level, info.on_disk ? "on disk" : "NOT on disk",
			others.empty() ? "" : std::format("; {} could not be saved either, and accepting the account accepts those old rows too", others));
	}
}

std::unique_ptr<hb::server::unsaved::unsaved_sessions> make_unsaved_sessions(CGame& game)
{
	const auto save = [](CClient& client) { return g_login->save_player_data(client); };
	const auto probe = [&game](std::string_view account) {
		hb::server::db::player_db* db = hb::server::db::open_player_database();
		if (db == nullptr)
		{
			return hb::server::db::probe_result::failed;
		}
		std::string_view other;
		for (int i = 1; i < MaxClients && other.empty(); i++)
		{
			const CClient* client = game.m_client_list[i];
			if (client != nullptr && client->m_is_init_complete && client->m_account_name != account)
			{
				other = client->m_account_name;
			}
		}
		const hb::server::db::probe_result result = hb::server::db::probe_player_database(*db, account, other);
		(void)db->take_write_outcome(); // the probe's own writes are not a save's
		return result;
	};
	return std::make_unique<hb::server::unsaved::unsaved_sessions>(save, probe);
}

bool check_character_data(CGame& game, int client_h)
{
	

	if ((game.m_client_list[client_h]->m_str > CharPointLimit) || (game.m_client_list[client_h]->m_vit > CharPointLimit) || (game.m_client_list[client_h]->m_dex > CharPointLimit) ||
		(game.m_client_list[client_h]->m_mag > CharPointLimit) || (game.m_client_list[client_h]->m_int > CharPointLimit) || (game.m_client_list[client_h]->m_charisma > CharPointLimit)) {
		try
		{
			hb::logger::warn<log_channel::security>("Packet Editing: ({}) Player: ({}) stat points are greater then server accepts.", game.m_client_list[client_h]->m_ip_address, game.m_client_list[client_h]->m_char_name);
			return false;
		}
		catch (...)
		{

		}
	}

	if ((game.m_client_list[client_h]->m_level > game.m_max_level) ) {
		try
		{
			hb::logger::warn<log_channel::security>("Packet Editing: ({}) Player: ({}) level above max server level.", game.m_client_list[client_h]->m_ip_address, game.m_client_list[client_h]->m_char_name);
			return false;
		}
		catch (...)
		{

		}
	}

	if (game.m_client_list[client_h]->m_exp < 0) {
		try
		{
			hb::logger::warn<log_channel::security>("Packet Editing: ({}) Player: ({}) experience is below 0 - (Exp:{}).", game.m_client_list[client_h]->m_ip_address, game.m_client_list[client_h]->m_char_name, game.m_client_list[client_h]->m_exp);
			return false;
		}
		catch (...)
		{

		}
	}

	if ((game.m_client_list[client_h]->m_hp > hb::server::player_stats::get_max_hp(game, client_h)) ) {
		try
		{
			if (game.m_client_list[client_h]->m_item_list[(game.m_client_list[client_h]->m_item_equipment_status[to_int(EquipPos::RightHand)])] != 0) {
				if ((game.m_client_list[client_h]->m_item_list[(game.m_client_list[client_h]->m_item_equipment_status[to_int(EquipPos::RightHand)])]->m_id_num == 492) || (game.m_client_list[client_h]->m_item_list[(game.m_client_list[client_h]->m_item_equipment_status[to_int(EquipPos::RightHand)])]->m_id_num == 491)) {
					if (game.m_client_list[client_h]->m_hp > (4 * (hb::server::player_stats::get_max_hp(game, client_h) / 5))) {

					}
				}
			}
			else if (game.m_client_list[client_h]->m_item_list[(game.m_client_list[client_h]->m_item_equipment_status[to_int(EquipPos::TwoHand)])] != 0) {
				if ((game.m_client_list[client_h]->m_item_list[(game.m_client_list[client_h]->m_item_equipment_status[to_int(EquipPos::TwoHand)])]->m_id_num == 490)) {
					if (game.m_client_list[client_h]->m_hp > (4 * (hb::server::player_stats::get_max_hp(game, client_h) / 5))) {

					}
				}
			}
			else {
				hb::logger::warn<log_channel::security>("Packet Editing: ({}) Player: ({}) HP: current/maximum ({}/{}).", game.m_client_list[client_h]->m_ip_address, game.m_client_list[client_h]->m_char_name, game.m_client_list[client_h]->m_hp, hb::server::player_stats::get_max_hp(game, client_h));
				return false;
			}
		}
		catch (...)
		{

		}
	}

	if ((game.m_client_list[client_h]->m_mp > hb::server::player_stats::get_max_mp(game, client_h)) ) {
		try
		{
			hb::logger::warn<log_channel::security>("Packet Editing: ({}) Player: ({}) MP: current/maximum ({}/{}).", game.m_client_list[client_h]->m_ip_address, game.m_client_list[client_h]->m_char_name, game.m_client_list[client_h]->m_mp, hb::server::player_stats::get_max_mp(game, client_h));
			return false;
		}
		catch (...)
		{

		}
	}

	if ((game.m_client_list[client_h]->m_sp > hb::server::player_stats::get_max_sp(game, client_h)) ) {
		try
		{
			hb::logger::warn<log_channel::security>("Packet Editing: ({}) Player: ({}) SP: current/maximum ({}/{}).", game.m_client_list[client_h]->m_ip_address, game.m_client_list[client_h]->m_char_name, game.m_client_list[client_h]->m_sp, hb::server::player_stats::get_max_sp(game, client_h));
			return false;
		}
		catch (...)
		{

		}
	}

	try
	{
		for(int i = 0; i < MaxBanned; i++) {
			if (strlen(game.m_banned_list[i].banned_ip_address) == 0) break; //No more GM's on list
			if ((strlen(game.m_banned_list[i].banned_ip_address)) == (strlen(game.m_client_list[client_h]->m_ip_address))) {
				if (memcmp(game.m_banned_list[i].banned_ip_address, game.m_client_list[client_h]->m_ip_address, strlen(game.m_client_list[client_h]->m_ip_address)) == 0) {
					hb::logger::log("Client Rejected: Banned: ({})", game.m_client_list[client_h]->m_ip_address);
					return false;
				}
				else {

				}
			}
		}
	}
	catch (...)
	{

	}

	return true;
}

} // namespace hb::server::player_persistence
