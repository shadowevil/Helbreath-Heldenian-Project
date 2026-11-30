#include "item_manager.h"
#include "game.h"
#include "packet_guard.h"
#include "notify_sender.h"
#include "owner_type.h"
#include "status_effect_manager.h"
#include "war_manager.h"
#include "skill_manager.h"
#include "magic_manager.h"
#include "item.h"
#include "combat_manager.h"
#include "entity_manager.h"
#include "dynamic_object_manager.h"
#include "delay_event_manager.h"
#include "loot_manager.h"
#include "crafting_manager.h"
#include "quest_manager.h"
#include "fishing_manager.h"
#include "mining_manager.h"
#include "packet/shared_packets.h"
#include "object_id_range.h"
#include "skill.h"
#include "db/world_loaders.h"
#include "db/world_content.h"
#include "shared_calculations.h"
#include "balance_constants.h"
#include "log.h"
#include "server_log_channels.h"
#include "string_compat.h"
#include "time_utils.h"
#include "action/health.h"
#include "refusal_log.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <format>
#include <vector>
#include <cstdlib>
#include "random_util.h"
#include "entity_stream.h"
#include "player_stats.h"
#include "player_progression.h"
#include "config_distribution.h"
#include "teleport_handler.h"
#include "net_constants.h"

using namespace hb::shared::net;
using namespace hb::shared::direction;

using hb::log_channel;
using namespace hb::shared::action;
using namespace hb::server::net;
using namespace hb::server::config;
using namespace hb::shared::item;
namespace sock = hb::shared::net::socket;
namespace dynamic_object = hb::shared::dynamic_object;
namespace smap = hb::server::map;
namespace sdelay = hb::server::delay_event;
namespace health = hb::server::action::health;
namespace hp_cause = hb::server::action::hp_cause;
using namespace hb::server::npc;
using namespace hb::server::skill;

extern char G_cData50000[50000];

static std::string format_item_info(CItem* item)
{
	if (item == nullptr) return "(null)";
	char buf[256];
	std::snprintf(buf, sizeof(buf), "%s(count=%llu pfx=%d:%d sec=%d:%d enc=%d cm=%d touch=%d:%d:%d:%d)",
		item->m_name,
		static_cast<unsigned long long>(item->m_instance.count),
		static_cast<int>(item->m_instance.prefix_type), item->m_instance.prefix_value,
		static_cast<int>(item->m_instance.secondary_type), item->m_instance.secondary_value,
		item->m_instance.enchant_bonus, item->m_instance.custom_made ? 1 : 0,
		item->m_instance.touch_effect_type,
		item->m_instance.touch_effect_value1,
		item->m_instance.touch_effect_value2,
		item->m_instance.touch_effect_value3);
	return buf;
}

static bool is_item_suspicious(CItem* item)
{
	if (item == nullptr) return false;
	if (item->m_id_num == 90) return false; // Gold
	if (item->has_special_attributes() && item->get_touch_effect_type() != TouchEffectType::ID)
		return true;
	if (item->get_touch_effect_type() == TouchEffectType::None && item->has_special_attributes())
		return true;
	return false;
}

static void NormalizeItemName(const char* src, char* dst, size_t dstSize)
{
	size_t j = 0;
	for (size_t i = 0; src[i] && j < dstSize - 1; ++i) {
		if (src[i] != ' ' && src[i] != '_') {
			dst[j++] = src[i];
		}
	}
	dst[j] = '\0';
}

hb::net::PacketItemInstance ItemManager::item_instance_of(const CItem& item)
{
	hb::net::PacketItemInstance out{};
	out.item_id = item.m_id_num;
	out.count = item.m_instance.count;
	out.cur_durability = item.m_instance.cur_durability;
	out.item_color = static_cast<uint8_t>(item.m_instance.item_color);
	out.special_effect_value1 = item.m_instance.special_effect_value1;
	out.special_effect_value2 = item.m_instance.special_effect_value2;
	item.copy_attributes_to(out);
	return out;
}

bool ItemManager::send_client_item_configs(int client_h)
{
	if (m_game->m_client_list[client_h] == 0) {
		return false;
	}

	// Calculate how many items per packet - keep packets small (~7KB) for reliable delivery
	constexpr size_t maxPacketSize = hb::shared::limits::ConfigPageSize;
	constexpr size_t headerSize = sizeof(hb::net::PacketItemConfigHeader);
	constexpr size_t entrySize = sizeof(hb::net::PacketItemConfigEntry);
	constexpr size_t maxEntriesPerPacket = (maxPacketSize - headerSize) / entrySize;

	int totalItems = 0;
	for(int i = 0; i < MaxItemTypes; i++) {
		if (m_game->m_item_config_list[i] != 0) {
			totalItems++;
		}
	}

	int itemsSent = 0;
	int packetIndex = 0;

	while (itemsSent < totalItems) {
		std::memset(G_cData50000, 0, sizeof(G_cData50000));

		auto* pktHeader = reinterpret_cast<hb::net::PacketItemConfigHeader*>(G_cData50000);
		pktHeader->header.msg_id = MsgId::ItemConfigContents;
		pktHeader->header.msg_type = MsgType::Confirm;
		pktHeader->totalItems = static_cast<uint16_t>(totalItems);
		pktHeader->packetIndex = static_cast<uint16_t>(packetIndex);

		auto* entries = reinterpret_cast<hb::net::PacketItemConfigEntry*>(G_cData50000 + headerSize);

		uint16_t entriesInPacket = 0;
		int configIndex = 0;
		int skipped = 0;

		for(int i = 0; i < MaxItemTypes && entriesInPacket < maxEntriesPerPacket; i++) {
			if (m_game->m_item_config_list[i] == 0) {
				continue;
			}

			if (skipped < itemsSent) {
				skipped++;
				continue;
			}

			const CItem* item = m_game->m_item_config_list[i];
			auto& entry = entries[entriesInPacket];

			entry.itemId = item->m_id_num;
			std::memset(entry.name, 0, sizeof(entry.name));
			std::snprintf(entry.name, sizeof(entry.name), "%s", item->m_name);
			entry.itemType = item->m_item_type;
			entry.itemSubType = item->m_item_sub_type;
			entry.equipPos = item->m_equip_pos;
			entry.weaponClass = item->m_weapon_class;
			entry.effectType = item->m_item_effect_type;
			entry.effectValue1 = item->m_item_effect_value1;
			entry.effectValue2 = item->m_item_effect_value2;
			entry.effectValue3 = item->m_item_effect_value3;
			entry.effectValue4 = item->m_item_effect_value4;
			entry.effectValue5 = item->m_item_effect_value5;
			entry.effectValue6 = item->m_item_effect_value6;
			entry.durability = item->m_durability;
			entry.specialEffect = item->m_special_effect;
			entry.sellPrice = item->m_sell_price;
			entry.weight = item->m_weight;
			entry.swingSpeed = item->m_swing_speed;
			entry.levelRequirement = item->m_level_requirement;
			entry.genderRequirement = item->m_gender_requirement;
			entry.specialEffectValue1 = item->m_special_effect_value1;
			entry.specialEffectValue2 = item->m_special_effect_value2;
			entry.relatedSkill = item->m_related_skill;
			entry.hideArmor = item->m_hide_armor;
			entry.isSkirt = item->m_is_skirt;
			entry.stackable = item->m_stackable;
			entry.isDyeable = item->m_is_dyeable;
			entry.armorClass = item->m_armor_class;
			entry.setId = item->m_set_id;
			entry.itemColor = item->m_instance.item_color;
			entry.displayId = item->m_display_id;

			entriesInPacket++;
		}

		pktHeader->itemCount = entriesInPacket;
		size_t packetSize = headerSize + (entriesInPacket * entrySize);

		int ret = m_game->m_client_list[client_h]->m_socket->send_msg(G_cData50000, static_cast<int>(packetSize));
		switch (ret) {
		case sock::Event::QueueFull:
		case sock::Event::SocketError:
		case sock::Event::CriticalError:
		case sock::Event::SocketClosed:
			hb::logger::log("Failed to send item configs: Client({}) Packet({})", client_h, packetIndex);
			m_game->delete_client(client_h, true, true);
			delete m_game->m_client_list[client_h];
			m_game->m_client_list[client_h] = 0;
			return false;
		}

		itemsSent += entriesInPacket;
		packetIndex++;
	}

	return true;
}

const DropTable* ItemManager::get_drop_table(int id) const
{
	if (id <= 0) {
		return nullptr;
	}
	auto it = m_game->m_drop_tables.find(id);
	if (it == m_game->m_drop_tables.end()) {
		return nullptr;
	}
	return &it->second;
}

void ItemManager::clear_item_config_list()
{
	for(int i = 0; i < MaxItemTypes; i++) {
		if (m_game->m_item_config_list[i] != 0) {
			delete m_game->m_item_config_list[i];
			m_game->m_item_config_list[i] = 0;
		}
	}
}

bool ItemManager::item_name_exists(const char* item_name) const
{
	char normalized_input[21];
	char normalized_config[21];

	NormalizeItemName(item_name, normalized_input, sizeof(normalized_input));
	for (int i = 0; i < MaxItemTypes; i++)
	{
		if (m_game->m_item_config_list[i] == nullptr) continue;
		NormalizeItemName(m_game->m_item_config_list[i]->m_name, normalized_config, sizeof(normalized_config));
		if (hb_stricmp(normalized_input, normalized_config) == 0) return true;
	}
	return false;
}

bool ItemManager::init_item_attr(CItem* item, const char* item_name)
{
	
	char tmp_name[hb::shared::limits::NpcNameLen];
	char normalized_input[21];
	char normalized_config[21];

	std::memset(tmp_name, 0, sizeof(tmp_name));
	strcpy(tmp_name, item_name);

	// Normalize the input name for comparison (client may send "MagicStaff" while DB has "Magic Staff")
	NormalizeItemName(tmp_name, normalized_input, sizeof(normalized_input));

	for(int i = 0; i < MaxItemTypes; i++)
		if (m_game->m_item_config_list[i] != 0) {
			NormalizeItemName(m_game->m_item_config_list[i]->m_name, normalized_config, sizeof(normalized_config));
			if (hb_stricmp(normalized_input, normalized_config) == 0) {
				std::memset(item->m_name, 0, sizeof(item->m_name));
				strcpy(item->m_name, m_game->m_item_config_list[i]->m_name);
				item->m_item_type = m_game->m_item_config_list[i]->m_item_type;
				item->m_equip_pos = m_game->m_item_config_list[i]->m_equip_pos;
				item->m_item_effect_type = m_game->m_item_config_list[i]->m_item_effect_type;
				item->m_item_effect_value1 = m_game->m_item_config_list[i]->m_item_effect_value1;
				item->m_item_effect_value2 = m_game->m_item_config_list[i]->m_item_effect_value2;
				item->m_item_effect_value3 = m_game->m_item_config_list[i]->m_item_effect_value3;
				item->m_item_effect_value4 = m_game->m_item_config_list[i]->m_item_effect_value4;
				item->m_item_effect_value5 = m_game->m_item_config_list[i]->m_item_effect_value5;
				item->m_item_effect_value6 = m_game->m_item_config_list[i]->m_item_effect_value6;
				item->m_durability = m_game->m_item_config_list[i]->m_durability;
				item->m_instance.cur_durability = item->m_durability;
				item->m_special_effect = m_game->m_item_config_list[i]->m_special_effect;

				item->m_sell_price = m_game->m_item_config_list[i]->m_sell_price;
				item->m_weight = m_game->m_item_config_list[i]->m_weight;
				item->m_weapon_class = m_game->m_item_config_list[i]->m_weapon_class;
				item->m_swing_speed = m_game->m_item_config_list[i]->m_swing_speed;
				item->m_level_requirement = m_game->m_item_config_list[i]->m_level_requirement;
				item->m_gender_requirement = m_game->m_item_config_list[i]->m_gender_requirement;

				item->m_special_effect_value1 = m_game->m_item_config_list[i]->m_special_effect_value1;
				item->m_special_effect_value2 = m_game->m_item_config_list[i]->m_special_effect_value2;

				item->m_related_skill = m_game->m_item_config_list[i]->m_related_skill;
				item->m_item_sub_type = m_game->m_item_config_list[i]->m_item_sub_type;
				item->m_id_num = m_game->m_item_config_list[i]->m_id_num;

				item->m_hide_armor = m_game->m_item_config_list[i]->m_hide_armor;
				item->m_is_skirt = m_game->m_item_config_list[i]->m_is_skirt;
				item->m_stackable = m_game->m_item_config_list[i]->m_stackable;
				item->m_is_dyeable = m_game->m_item_config_list[i]->m_is_dyeable;
				item->m_armor_class = m_game->m_item_config_list[i]->m_armor_class;
				item->m_set_id = m_game->m_item_config_list[i]->m_set_id;
				item->m_instance.item_color = m_game->m_item_config_list[i]->m_instance.item_color;
				item->m_display_id = m_game->m_item_config_list[i]->m_display_id;

				// a new item is one unit, stackable or not, as in 2.20; creators that never set a count would leave 0 (HH-0284, HH-0298)
				if (item->m_instance.count == 0)
				{
					item->m_instance.count = 1;
				}

				return true;
			}
		}

	return false;
}

bool ItemManager::init_item_attr(CItem* item, int item_id)
{
	if (item_id < 0 || item_id >= MaxItemTypes) return false;
	if (m_game->m_item_config_list[item_id] == nullptr) return false;

	CItem* config = m_game->m_item_config_list[item_id];

	std::memset(item->m_name, 0, sizeof(item->m_name));
	strcpy(item->m_name, config->m_name);
	item->m_item_type = config->m_item_type;
	item->m_equip_pos = config->m_equip_pos;
	item->m_item_effect_type = config->m_item_effect_type;
	item->m_item_effect_value1 = config->m_item_effect_value1;
	item->m_item_effect_value2 = config->m_item_effect_value2;
	item->m_item_effect_value3 = config->m_item_effect_value3;
	item->m_item_effect_value4 = config->m_item_effect_value4;
	item->m_item_effect_value5 = config->m_item_effect_value5;
	item->m_item_effect_value6 = config->m_item_effect_value6;
	item->m_durability = config->m_durability;
	item->m_instance.cur_durability = item->m_durability;
	item->m_special_effect = config->m_special_effect;
	item->m_sell_price = config->m_sell_price;
	item->m_weight = config->m_weight;
	item->m_weapon_class = config->m_weapon_class;
	item->m_swing_speed = config->m_swing_speed;
	item->m_level_requirement = config->m_level_requirement;
	item->m_gender_requirement = config->m_gender_requirement;
	item->m_special_effect_value1 = config->m_special_effect_value1;
	item->m_special_effect_value2 = config->m_special_effect_value2;
	item->m_related_skill = config->m_related_skill;
	item->m_item_sub_type = config->m_item_sub_type;
	item->m_id_num = config->m_id_num;
	item->m_hide_armor = config->m_hide_armor;
	item->m_is_skirt = config->m_is_skirt;
	item->m_stackable = config->m_stackable;
	item->m_is_dyeable = config->m_is_dyeable;
	item->m_armor_class = config->m_armor_class;
	item->m_set_id = config->m_set_id;
	item->m_instance.item_color = config->m_instance.item_color;
	item->m_display_id = config->m_display_id;

	// a new item is one unit, stackable or not, as in 2.20; creators that never set a count would leave 0 (HH-0284, HH-0298)
	if (item->m_instance.count == 0)
	{
		item->m_instance.count = 1;
	}

	return true;
}

void ItemManager::drop_item_handler(int client_h, short item_index, int amount, const char* item_name, bool by_player)
{
	CItem* item;

	if (m_game->m_client_list[client_h] == 0) return;
	if (m_game->m_client_list[client_h]->m_is_on_server_change) return;
	if (m_game->m_client_list[client_h]->m_is_init_complete == false) return;
	if ((item_index < 0) || (item_index >= hb::shared::limits::MaxItems)) return;
	if (m_game->m_client_list[client_h]->m_item_list[item_index] == 0) return;
	if ((amount != -1) && (amount < 0)) return;
	if (by_player && is_offered_in_exchange(client_h, item_index)) return; // offered slots are locked (HH-0272, H4)

	if ((m_game->m_client_list[client_h]->m_item_list[item_index]->is_stackable()) &&
		(amount == -1))
		amount = static_cast<int>(m_game->m_client_list[client_h]->m_item_list[item_index]->m_instance.count);

	if ((m_game->m_client_list[client_h]->m_item_list[item_index]->is_stackable()) &&
		(m_game->m_client_list[client_h]->m_item_list[item_index]->m_instance.count > static_cast<uint64_t>(amount))) {
		item = new CItem;
		if (init_item_attr(item, m_game->m_client_list[client_h]->m_item_list[item_index]->m_name) == false) {
			delete item;
			return;
		}
		else {
			if (amount <= 0) {
				delete item;
				return;
			}
			item->m_instance.count = amount;
		}

		if (static_cast<uint64_t>(amount) > m_game->m_client_list[client_h]->m_item_list[item_index]->m_instance.count) {
			delete item;
			return;
		}

		m_game->m_client_list[client_h]->m_item_list[item_index]->m_instance.count -= amount;

		set_item_count(client_h, item_index, m_game->m_client_list[client_h]->m_item_list[item_index]->m_instance.count);

		m_game->m_map_list[m_game->m_client_list[client_h]->m_map_index]->set_item(m_game->m_client_list[client_h]->m_x,
			m_game->m_client_list[client_h]->m_y, item);

		if (by_player)
			item_log(ItemLogAction::Drop, client_h, (int)-1, item);
		else
			item_log(ItemLogAction::Drop, client_h, (int)-1, item, true);

		hb::server::entity_stream::send_ground_item_event(*m_game, CommonEvent::ItemDrop, m_game->m_client_list[client_h]->m_map_index,
			m_game->m_client_list[client_h]->m_x, m_game->m_client_list[client_h]->m_y, item);

		m_game->send_notify_msg(0, client_h, Notify::DropItemFinCountChanged, item_index, amount, 0, 0);
	}
	else {

		release_item_handler(client_h, item_index, true);

		if (m_game->m_client_list[client_h]->m_is_item_equipped[item_index])
			m_game->send_notify_msg(0, client_h, Notify::ItemReleased, m_game->m_client_list[client_h]->m_item_list[item_index]->m_equip_pos, item_index, 0, 0);

		if ((m_game->m_client_list[client_h]->m_item_list[item_index]->get_item_effect_type() == ItemEffectType::AlterItemDrop) &&
			(m_game->m_client_list[client_h]->m_item_list[item_index]->m_instance.cur_durability == 0)) {
			delete m_game->m_client_list[client_h]->m_item_list[item_index];
			m_game->m_client_list[client_h]->m_item_list[item_index] = 0;
		}
		else {
			m_game->m_map_list[m_game->m_client_list[client_h]->m_map_index]->set_item(m_game->m_client_list[client_h]->m_x,
				m_game->m_client_list[client_h]->m_y,
				m_game->m_client_list[client_h]->m_item_list[item_index]);

			if (by_player)
				item_log(ItemLogAction::Drop, client_h, (int)-1, m_game->m_client_list[client_h]->m_item_list[item_index]);
			else
				item_log(ItemLogAction::Drop, client_h, (int)-1, m_game->m_client_list[client_h]->m_item_list[item_index], true);

			hb::server::entity_stream::send_ground_item_event(*m_game, CommonEvent::ItemDrop, m_game->m_client_list[client_h]->m_map_index,
				m_game->m_client_list[client_h]->m_x, m_game->m_client_list[client_h]->m_y,
				m_game->m_client_list[client_h]->m_item_list[item_index]);
		}

		m_game->m_client_list[client_h]->m_item_list[item_index] = 0;
		m_game->m_client_list[client_h]->m_is_item_equipped[item_index] = false;

		m_game->send_notify_msg(0, client_h, Notify::DropItemFinEraseItem, item_index, amount, 0, 0);

		m_game->m_client_list[client_h]->m_arrow_index = get_arrow_item_index(client_h);
	}

	hb::server::player_stats::calc_total_weight(*m_game, client_h);
}

int ItemManager::client_motion_get_item_handler(int client_h, short sX, short sY, direction dir)
{
	int   ret, erase_req;
	CItem* item;

	if (m_game->m_client_list[client_h] == 0) return 0;
	if ((dir <= 0) || (dir > 8))       return 0;
	if (m_game->m_client_list[client_h]->m_is_killed) return 0;
	if (m_game->m_client_list[client_h]->m_is_init_complete == false) return 0;

	if ((sX != m_game->m_client_list[client_h]->m_x) || (sY != m_game->m_client_list[client_h]->m_y)) return 2;

	int st_x, st_y;
	if (m_game->m_map_list[m_game->m_client_list[client_h]->m_map_index] != 0) {
		st_x = m_game->m_client_list[client_h]->m_x / 20;
		st_y = m_game->m_client_list[client_h]->m_y / 20;
		m_game->m_map_list[m_game->m_client_list[client_h]->m_map_index]->m_temp_sector_info[st_x][st_y].player_activity++;

		switch (m_game->m_client_list[client_h]->m_side) {
		case 0: m_game->m_map_list[m_game->m_client_list[client_h]->m_map_index]->m_temp_sector_info[st_x][st_y].neutral_activity++; break;
		case 1: m_game->m_map_list[m_game->m_client_list[client_h]->m_map_index]->m_temp_sector_info[st_x][st_y].aresden_activity++; break;
		case 2: m_game->m_map_list[m_game->m_client_list[client_h]->m_map_index]->m_temp_sector_info[st_x][st_y].elvine_activity++;  break;
		}
	}

	m_game->m_skill_manager->clear_skill_using_status(client_h);

	m_game->m_map_list[m_game->m_client_list[client_h]->m_map_index]->clear_owner(0, client_h, hb::shared::owner_class::Player, sX, sY);
	m_game->m_map_list[m_game->m_client_list[client_h]->m_map_index]->set_owner(client_h, hb::shared::owner_class::Player, sX, sY);

	CItem* remain = nullptr;
	item = m_game->m_map_list[m_game->m_client_list[client_h]->m_map_index]->get_item(sX, sY, &remain);
	if (item != 0) {
		if (add_client_item_list(client_h, item, &erase_req)) {

			item_log(ItemLogAction::get, client_h, 0, item);

			ret = send_item_notify_msg(client_h, Notify::ItemObtained, item, 0);
			if (erase_req == 1) delete item;
			switch (ret) {
			case sock::Event::QueueFull:
			case sock::Event::SocketError:
			case sock::Event::CriticalError:
			case sock::Event::SocketClosed:
				m_game->delete_client(client_h, true, true);
				return 0;
			}

			hb::server::entity_stream::send_ground_item_event(*m_game, CommonEvent::SetItem,
				m_game->m_client_list[client_h]->m_map_index, sX, sY, remain);
		}
		else
		{
			m_game->m_map_list[m_game->m_client_list[client_h]->m_map_index]->set_item(sX, sY, item);

			ret = send_item_notify_msg(client_h, Notify::CannotCarryMoreItem, 0, 0);
			switch (ret) {
			case sock::Event::QueueFull:
			case sock::Event::SocketError:
			case sock::Event::CriticalError:
			case sock::Event::SocketClosed:
				m_game->delete_client(client_h, true, true);
				return 0;
			}
		}
	}

	return 1; // the action pipeline sends the MotionConfirm
}

/// <summary>Adds an item to the client's bag. Returns false when it does not fit (the caller keeps the item). On true, *del_req is 0 when the bag slot now owns the item, or 1 when a stackable item was merged into an existing stack: the count was added there and the caller must delete the item once it has finished with it.</summary>
bool ItemManager::add_client_item_list(int client_h, CItem* item, int* del_req)
{

	if (m_game->m_client_list[client_h] == 0) return false;
	if (item == 0) return false;

	if (item->is_stackable()) {
		if ((m_game->m_client_list[client_h]->m_cur_weight_load + get_item_weight(item, static_cast<int>(item->m_instance.count))) > hb::server::player_stats::calc_max_load(*m_game, client_h))
			return false;
	}
	else {
		if ((m_game->m_client_list[client_h]->m_cur_weight_load + get_item_weight(item, 1)) > hb::server::player_stats::calc_max_load(*m_game, client_h))
			return false;
	}

	if (item->is_stackable()) {
		for(int i = 0; i < hb::shared::limits::MaxItems; i++)
			if ((m_game->m_client_list[client_h]->m_item_list[i] != 0) &&
				(m_game->m_client_list[client_h]->m_item_list[i]->m_id_num == item->m_id_num)) {
				m_game->m_client_list[client_h]->m_item_list[i]->m_instance.count += item->m_instance.count;
				*del_req = 1;

				hb::server::player_stats::calc_total_weight(*m_game, client_h);

				return true;
			}
	}

	for(int i = 0; i < hb::shared::limits::MaxItems; i++)
		if (m_game->m_client_list[client_h]->m_item_list[i] == 0) {

			m_game->m_client_list[client_h]->m_item_list[i] = item;
			m_game->m_client_list[client_h]->m_item_pos_list[i].x = 40;
			m_game->m_client_list[client_h]->m_item_pos_list[i].y = 30;

			*del_req = 0;

			if (item->get_item_sub_type() == hb::shared::item::item_sub_type::ammo)
				m_game->m_client_list[client_h]->m_arrow_index = get_arrow_item_index(client_h);

			hb::server::player_stats::calc_total_weight(*m_game, client_h);

			return true;
		}

	return false;
}

int ItemManager::add_client_bulk_item_list(int client_h, const char* item_name, int amount)
{
	if (m_game->m_client_list[client_h] == nullptr) return 0;
	if (item_name == nullptr || amount < 1) return 0;

	int created = 0;
	CItem* first_item = nullptr;

	for (int i = 0; i < amount; i++)
	{
		CItem* item = new CItem();
		if (!init_item_attr(item, item_name))
		{
			delete item;
			break;
		}

		if ((m_game->m_client_list[client_h]->m_cur_weight_load + get_item_weight(item, 1)) > hb::server::player_stats::calc_max_load(*m_game, client_h))
		{
			delete item;
			break;
		}

		bool added = false;
		for (int j = 0; j < hb::shared::limits::MaxItems; j++)
		{
			if (m_game->m_client_list[client_h]->m_item_list[j] == nullptr)
			{
				m_game->m_client_list[client_h]->m_item_list[j] = item;
				m_game->m_client_list[client_h]->m_item_pos_list[j].x = 40;
				m_game->m_client_list[client_h]->m_item_pos_list[j].y = 30;
				hb::server::player_stats::calc_total_weight(*m_game, client_h);
				if (first_item == nullptr) first_item = item;
				created++;
				added = true;
				break;
			}
		}

		if (!added)
		{
			delete item;
			break;
		}
	}

	if (created > 0 && first_item != nullptr)
	{
		// created separate copies of first_item, each with its own count
		hb::net::PacketNotifyItemsGained pkt{};
		pkt.header.msg_id = MsgId::Notify;
		pkt.header.msg_type = Notify::ItemObtainedBulk;
		pkt.item_count = static_cast<uint16_t>(created);
		pkt.item = ItemManager::item_instance_of(*first_item);
		m_game->m_client_list[client_h]->m_socket->send_msg(reinterpret_cast<char*>(&pkt), sizeof(pkt));
	}

	return created;
}

bool ItemManager::equip_item_handler(int client_h, short item_index, bool notify)
{
	char hero_armor_type;
	EquipPos equip_pos;

	if (m_game->m_client_list[client_h] == 0) return false;
	if ((item_index < 0) || (item_index >= hb::shared::limits::MaxItems)) return false;
	if (m_game->m_client_list[client_h]->m_item_list[item_index] == 0) return false;
	if (m_game->m_client_list[client_h]->m_item_list[item_index]->get_item_type() != hb::shared::item::item_type::equipment) return false;

	if (m_game->m_client_list[client_h]->m_item_list[item_index]->m_instance.cur_durability == 0) return false;

	if (!(m_game->m_client_list[client_h]->m_item_list[item_index]->m_instance.custom_made) &&
		(m_game->m_client_list[client_h]->m_item_list[item_index]->m_level_requirement > m_game->m_client_list[client_h]->m_level)) return false;

	if (m_game->m_client_list[client_h]->m_item_list[item_index]->m_gender_requirement != 0) {
		switch (m_game->m_client_list[client_h]->m_type) {
		case 1:
		case 2:
		case 3:
			if (m_game->m_client_list[client_h]->m_item_list[item_index]->m_gender_requirement != 1) return false;
			break;
		case 4:
		case 5:
		case 6:
			if (m_game->m_client_list[client_h]->m_item_list[item_index]->m_gender_requirement != 2) return false;
			break;
		}
	}

	if (get_item_weight(m_game->m_client_list[client_h]->m_item_list[item_index], 1) > (m_game->m_client_list[client_h]->m_str + m_game->m_client_list[client_h]->m_angelic_str) * hb::shared::balance::weight_units_per_stone) return false;

	equip_pos = m_game->m_client_list[client_h]->m_item_list[item_index]->get_equip_pos();

	if ((equip_pos == EquipPos::Body) || (equip_pos == EquipPos::Boots) ||
		(equip_pos == EquipPos::Arms) || (equip_pos == EquipPos::Head)) {
		switch (m_game->m_client_list[client_h]->m_item_list[item_index]->m_item_effect_value4) {
		case 10: // Str
			if ((m_game->m_client_list[client_h]->m_str + m_game->m_client_list[client_h]->m_angelic_str) < m_game->m_client_list[client_h]->m_item_list[item_index]->m_item_effect_value5) {
				m_game->send_notify_msg(0, client_h, Notify::ItemReleased, m_game->m_client_list[client_h]->m_item_list[item_index]->m_equip_pos, item_index, 0, 0);
				release_item_handler(client_h, m_game->m_client_list[client_h]->m_item_equipment_status[to_int(equip_pos)], true);
				return false;
			}
			break;
		case 11: // Dex
			if ((m_game->m_client_list[client_h]->m_dex + m_game->m_client_list[client_h]->m_angelic_dex) < m_game->m_client_list[client_h]->m_item_list[item_index]->m_item_effect_value5) {
				m_game->send_notify_msg(0, client_h, Notify::ItemReleased, m_game->m_client_list[client_h]->m_item_list[item_index]->m_equip_pos, item_index, 0, 0);
				release_item_handler(client_h, m_game->m_client_list[client_h]->m_item_equipment_status[to_int(equip_pos)], true);
				return false;
			}
			break;
		case 12: // Vit
			if (m_game->m_client_list[client_h]->m_vit < m_game->m_client_list[client_h]->m_item_list[item_index]->m_item_effect_value5) {
				m_game->send_notify_msg(0, client_h, Notify::ItemReleased, m_game->m_client_list[client_h]->m_item_list[item_index]->m_equip_pos, item_index, 0, 0);
				release_item_handler(client_h, m_game->m_client_list[client_h]->m_item_equipment_status[to_int(equip_pos)], true);
				return false;
			}
			break;
		case 13: // Int
			if ((m_game->m_client_list[client_h]->m_int + m_game->m_client_list[client_h]->m_angelic_int) < m_game->m_client_list[client_h]->m_item_list[item_index]->m_item_effect_value5) {
				m_game->send_notify_msg(0, client_h, Notify::ItemReleased, m_game->m_client_list[client_h]->m_item_list[item_index]->m_equip_pos, item_index, 0, 0);
				release_item_handler(client_h, m_game->m_client_list[client_h]->m_item_equipment_status[to_int(equip_pos)], true);
				return false;
			}
			break;
		case 14: // Mag
			if ((m_game->m_client_list[client_h]->m_mag + m_game->m_client_list[client_h]->m_angelic_mag) < m_game->m_client_list[client_h]->m_item_list[item_index]->m_item_effect_value5) {
				m_game->send_notify_msg(0, client_h, Notify::ItemReleased, m_game->m_client_list[client_h]->m_item_list[item_index]->m_equip_pos, item_index, 0, 0);
				release_item_handler(client_h, m_game->m_client_list[client_h]->m_item_equipment_status[to_int(equip_pos)], true);
				return false;
			}
			break;
		case 15: // Chr
			if (m_game->m_client_list[client_h]->m_charisma < m_game->m_client_list[client_h]->m_item_list[item_index]->m_item_effect_value5) {
				m_game->send_notify_msg(0, client_h, Notify::ItemReleased, m_game->m_client_list[client_h]->m_item_list[item_index]->m_equip_pos, item_index, 0, 0);
				release_item_handler(client_h, m_game->m_client_list[client_h]->m_item_equipment_status[to_int(equip_pos)], true);
				return false;
			}
			break;
		}
	}

	if (equip_pos == EquipPos::TwoHand) {
		// Stormbringer
		if (m_game->m_client_list[client_h]->m_item_list[item_index]->m_id_num == 845) {
			if ((m_game->m_client_list[client_h]->m_int + m_game->m_client_list[client_h]->m_angelic_int) < 65) {
				m_game->send_notify_msg(0, client_h, Notify::ItemReleased, m_game->m_client_list[client_h]->m_special_ability_equip_pos, item_index, 0, 0);
				release_item_handler(client_h, item_index, true);
				return false;
			}
		}
	}

	if (equip_pos == EquipPos::RightHand) {
		// Resurrection wand(MS.10) or Resurrection wand(MS.20)
		if ((m_game->m_client_list[client_h]->m_item_list[item_index]->m_id_num == 865) || (m_game->m_client_list[client_h]->m_item_list[item_index]->m_id_num == 866)) {
			if ((m_game->m_client_list[client_h]->m_int + m_game->m_client_list[client_h]->m_angelic_int) > 99 && (m_game->m_client_list[client_h]->m_mag + m_game->m_client_list[client_h]->m_angelic_mag) > 99 && m_game->m_client_list[client_h]->m_special_ability_time < 1) {
				m_game->m_client_list[client_h]->m_magic_mastery[94] = true;
				m_game->send_notify_msg(0, client_h, Notify::ForceMasteryRefresh, 0, 0, 0, 0);
			}
		}
	}

	if ((m_game->m_client_list[client_h]->m_item_list[item_index]->get_item_effect_type() == ItemEffectType::AttackSpecAbility) ||
		(m_game->m_client_list[client_h]->m_item_list[item_index]->get_item_effect_type() == ItemEffectType::DefenseSpecAbility)) {

		if ((m_game->m_client_list[client_h]->m_special_ability_type != 0)) {
			if (m_game->m_client_list[client_h]->m_item_list[item_index]->m_equip_pos != m_game->m_client_list[client_h]->m_special_ability_equip_pos) {
				m_game->send_notify_msg(0, client_h, Notify::ItemReleased, m_game->m_client_list[client_h]->m_special_ability_equip_pos, m_game->m_client_list[client_h]->m_item_equipment_status[m_game->m_client_list[client_h]->m_special_ability_equip_pos], 0, 0);
				release_item_handler(client_h, m_game->m_client_list[client_h]->m_item_equipment_status[m_game->m_client_list[client_h]->m_special_ability_equip_pos], true);
			}
		}
	}

	if (equip_pos == EquipPos::None) return false;

	if (equip_pos == EquipPos::TwoHand) {
		if (m_game->m_client_list[client_h]->m_item_equipment_status[to_int(equip_pos)] != -1)
			release_item_handler(client_h, m_game->m_client_list[client_h]->m_item_equipment_status[to_int(equip_pos)], false);
		else {
			if (m_game->m_client_list[client_h]->m_item_equipment_status[to_int(EquipPos::RightHand)] != -1)
				release_item_handler(client_h, m_game->m_client_list[client_h]->m_item_equipment_status[to_int(EquipPos::RightHand)], false);
			if (m_game->m_client_list[client_h]->m_item_equipment_status[to_int(EquipPos::LeftHand)] != -1)
				release_item_handler(client_h, m_game->m_client_list[client_h]->m_item_equipment_status[to_int(EquipPos::LeftHand)], false);
		}
	}
	else {
		if ((equip_pos == EquipPos::LeftHand) || (equip_pos == EquipPos::RightHand)) {
			if (m_game->m_client_list[client_h]->m_item_equipment_status[to_int(EquipPos::TwoHand)] != -1)
				release_item_handler(client_h, m_game->m_client_list[client_h]->m_item_equipment_status[to_int(EquipPos::TwoHand)], false);
		}

		if (m_game->m_client_list[client_h]->m_item_equipment_status[to_int(equip_pos)] != -1)
			release_item_handler(client_h, m_game->m_client_list[client_h]->m_item_equipment_status[to_int(equip_pos)], false);
	}

	if (equip_pos == EquipPos::FullBody) {
		if (m_game->m_client_list[client_h]->m_item_equipment_status[to_int(equip_pos)] != -1) {
			release_item_handler(client_h, m_game->m_client_list[client_h]->m_item_equipment_status[to_int(equip_pos)], false);
		}
		if (m_game->m_client_list[client_h]->m_item_equipment_status[to_int(EquipPos::Head)] != -1) {
			release_item_handler(client_h, m_game->m_client_list[client_h]->m_item_equipment_status[to_int(EquipPos::Head)], false);
		}
		if (m_game->m_client_list[client_h]->m_item_equipment_status[to_int(EquipPos::Body)] != -1) {
			release_item_handler(client_h, m_game->m_client_list[client_h]->m_item_equipment_status[to_int(EquipPos::Body)], false);
		}
		if (m_game->m_client_list[client_h]->m_item_equipment_status[to_int(EquipPos::Arms)] != -1) {
			release_item_handler(client_h, m_game->m_client_list[client_h]->m_item_equipment_status[to_int(EquipPos::Arms)], false);
		}
		if (m_game->m_client_list[client_h]->m_item_equipment_status[to_int(EquipPos::Boots)] != -1) {
			release_item_handler(client_h, m_game->m_client_list[client_h]->m_item_equipment_status[to_int(EquipPos::Boots)], false);
		}
		if (m_game->m_client_list[client_h]->m_item_equipment_status[to_int(EquipPos::Leggings)] != -1) {
			release_item_handler(client_h, m_game->m_client_list[client_h]->m_item_equipment_status[to_int(EquipPos::Leggings)], false);
		}
		if (m_game->m_client_list[client_h]->m_item_equipment_status[to_int(EquipPos::Back)] != -1) {
			release_item_handler(client_h, m_game->m_client_list[client_h]->m_item_equipment_status[to_int(EquipPos::Back)], false);
		}
	}
	else {
		if (equip_pos == EquipPos::Head || equip_pos == EquipPos::Body || equip_pos == EquipPos::Arms ||
			equip_pos == EquipPos::Boots || equip_pos == EquipPos::Leggings || equip_pos == EquipPos::Back) {
			if (m_game->m_client_list[client_h]->m_item_equipment_status[to_int(EquipPos::FullBody)] != -1) {
				release_item_handler(client_h, m_game->m_client_list[client_h]->m_item_equipment_status[to_int(EquipPos::FullBody)], false);
			}
		}
		if (m_game->m_client_list[client_h]->m_item_equipment_status[to_int(equip_pos)] != -1)
			release_item_handler(client_h, m_game->m_client_list[client_h]->m_item_equipment_status[to_int(equip_pos)], false);
	}

	m_game->m_client_list[client_h]->m_item_equipment_status[to_int(equip_pos)] = item_index;
	m_game->m_client_list[client_h]->m_is_item_equipped[item_index] = true;

	{
		auto& appr = m_game->m_client_list[client_h]->m_appearance;
		auto* item = m_game->m_client_list[client_h]->m_item_list[item_index];
		uint8_t color = static_cast<uint8_t>(item->m_instance.item_color);
		switch (equip_pos) {
		case EquipPos::Head:      appr.helm_color = color; break;
		case EquipPos::Body:
			appr.armor_color = color;
			appr.hide_armor = (item->m_hide_armor != 0);
			break;
		case EquipPos::Arms:      appr.arm_color = color; break;
		case EquipPos::Leggings:     appr.pants_color = color; break;
		case EquipPos::Boots:  appr.boots_color = color; break;
		case EquipPos::LeftHand:  appr.shield_color = color; break;
		case EquipPos::RightHand:
		case EquipPos::TwoHand:   appr.weapon_color = color; break;
		case EquipPos::Back:      appr.mantle_color = color; break;
		case EquipPos::FullBody:  appr.mantle_color = 0; break;
		default: break;
		}
	}

	if (equip_pos == EquipPos::RightHand || equip_pos == EquipPos::TwoHand) {
		m_game->m_client_list[client_h]->m_status.attack_delay = static_cast<uint8_t>(hb::shared::calc::attack_delay(
			m_game->m_client_list[client_h]->m_item_list[item_index]->m_swing_speed,
			m_game->m_client_list[client_h]->m_str,
			m_game->m_client_list[client_h]->m_angelic_str));
		m_game->m_client_list[client_h]->m_combo_attack_count = 0;
	}

	if (m_game->m_client_list[client_h]->m_item_list[item_index]->get_item_effect_type() == ItemEffectType::AttackSpecAbility) {
		m_game->m_client_list[client_h]->m_appearance.weapon_glare = 0;
		switch (m_game->m_client_list[client_h]->m_item_list[item_index]->m_special_effect) {
		case 0: break;
		case 1:
			m_game->m_client_list[client_h]->m_appearance.weapon_glare = 1;
			break;
		case 2:
			m_game->m_client_list[client_h]->m_appearance.weapon_glare = 3;
			break;
		case 3:
			m_game->m_client_list[client_h]->m_appearance.weapon_glare = 2;
			break;
		}
	}

	if (m_game->m_client_list[client_h]->m_item_list[item_index]->get_item_effect_type() == ItemEffectType::DefenseSpecAbility) {
		m_game->m_client_list[client_h]->m_appearance.shield_glare = 0;
		switch (m_game->m_client_list[client_h]->m_item_list[item_index]->m_special_effect) {
		case 0:
			break;
		case 50:
		case 51:
		case 52:
			m_game->m_client_list[client_h]->m_appearance.shield_glare = 1;
			break;
		default:
			break;
		}
	}
	hero_armor_type = check_hero_item_equipped(client_h);
	if (hero_armor_type != 0x0FFFFFFFF) m_game->m_client_list[client_h]->m_hero_armour_bonus = hero_armor_type;

	hb::server::entity_stream::send_event_to_near_client_type_a(*m_game, client_h, hb::shared::owner_class::Player, Type::NullAction, 0, 0, 0);
	calc_total_item_effect(client_h, item_index, notify);
	validate_equipped_items(client_h);
	return true;

}

void ItemManager::validate_equipped_items(int client_h)
{
	auto* p = m_game->m_client_list[client_h];
	if (p == nullptr) return;

	for (int slot = 0; slot < hb::shared::item::DEF_MAXITEMEQUIPPOS; slot++)
	{
		short item_index = p->m_item_equipment_status[slot];
		if (item_index < 0) continue;
		if (p->m_item_list[item_index] == nullptr) continue;

		auto* item = p->m_item_list[item_index];
		bool must_unequip = false;

		// Level check (skip custom-made items — bit 0 of attribute)
		if (!(item->m_instance.custom_made) &&
			(item->m_level_requirement > p->m_level))
			must_unequip = true;

		if (!must_unequip &&
			get_item_weight(item, 1) > (p->m_str + p->m_angelic_str) * hb::shared::balance::weight_units_per_stone)
			must_unequip = true;

		// Armor stat requirements (effect_value4 = stat type 10-15)
		if (!must_unequip && item->m_item_effect_value4 >= 10 &&
			item->m_item_effect_value4 <= 15)
		{
			int req = item->m_item_effect_value5;
			switch (item->m_item_effect_value4)
			{
			case 10: must_unequip = (p->m_str + p->m_angelic_str) < req; break;
			case 11: must_unequip = (p->m_dex + p->m_angelic_dex) < req; break;
			case 12: must_unequip = p->m_vit < req; break;
			case 13: must_unequip = (p->m_int + p->m_angelic_int) < req; break;
			case 14: must_unequip = (p->m_mag + p->m_angelic_mag) < req; break;
			case 15: must_unequip = p->m_charisma < req; break;
			}
		}

		if (must_unequip)
			release_item_handler(client_h, item_index, true);
	}
}

void ItemManager::request_purchase_item_handler(int client_h, int num, int item_id, uint16_t npc_object_id)
{
	CItem* item;
	uint64_t gold_count;
	uint32_t item_count;
	uint32_t temp_price;
	int   ret, erase_req, gold_weight;
	int   cost, discount_ratio, discount_cost;
	double tmp1, tmp2, tmp3;

	if (m_game->m_client_list[client_h] == 0) return;
	if (m_game->m_client_list[client_h]->m_is_init_complete == false) return;

	if (memcmp(m_game->m_client_list[client_h]->m_location, "NONE", 4) != 0) {
		if (memcmp(m_game->m_client_list[client_h]->m_location, "are", 3) == 0) {
			if ((memcmp(m_game->m_map_list[m_game->m_client_list[client_h]->m_map_index]->m_location_name, "aresden", 7) == 0) ||
				(memcmp(m_game->m_map_list[m_game->m_client_list[client_h]->m_map_index]->m_location_name, "arefarm", 7) == 0)) {

			}
			else return;
		}

		if (memcmp(m_game->m_client_list[client_h]->m_location, "elv", 3) == 0) {
			if ((memcmp(m_game->m_map_list[m_game->m_client_list[client_h]->m_map_index]->m_location_name, "elvine", 6) == 0) ||
				(memcmp(m_game->m_map_list[m_game->m_client_list[client_h]->m_map_index]->m_location_name, "elvfarm", 7) == 0)) {

			}
			else return;
		}
	}

	if (m_game->m_client_list[client_h]->m_is_processing_allowed == false) return;

	// The client's buy button refuses a quantity above the bag's free slots, so it never asks for more than the bag
	// holds (HH-0271, M3). The bound also caps the loop below, which once ran up to 2^31 passes.
	if ((num < 1) || (num > hb::shared::limits::MaxItems))
	{
		log_purchase_refusal(client_h, "quantity out of range", item_id, num);
		return;
	}

	// The client sends an id from the shop list the server gave it, and every listed id has a priced config.
	// An id with no config returns here once instead of spinning the loop (M3).
	if ((item_id <= 0) || (item_id >= MaxItemTypes) || (m_game->m_item_config_list[item_id] == nullptr) ||
		(m_game->m_item_config_list[item_id]->m_sell_price == 0))
	{
		log_purchase_refusal(client_h, "item not for sale", item_id, num);
		return;
	}
	const short resolved_item_id = static_cast<short>(item_id);
	item_count = 1;

	// Only the named keeper on this map sells, and only what it stocks (C3). The client opens the shop by clicking its
	// keeper on this map and lists only that shop's ids, so an honest purchase always passes.
	const int npc_h = hb::server::packet_guard::find_request_npc(*m_game, client_h, npc_object_id, false, "Purchase");
	if (npc_h < 0) return;
	if (!is_stocked_by(npc_h, resolved_item_id))
	{
		log_purchase_refusal(client_h, "item not stocked by that shop", item_id, num);
		return;
	}

	for(int i = 1; i <= num; i++) {

		item = new CItem;
		if (init_item_attr(item, resolved_item_id) == false) {
			delete item;
			return;
		}
		else {

			item->m_instance.count = item_count;

			cost = static_cast<int>(item->m_sell_price * item->m_instance.count);

			gold_count = get_item_count_by_id(client_h, hb::shared::item::ItemId::Gold);

			discount_ratio = ((m_game->m_client_list[client_h]->m_charisma - 10) / 4);


			tmp1 = (double)(discount_ratio);
			tmp2 = tmp1 / 100.0f;
			tmp1 = (double)cost;
			tmp3 = tmp1 * tmp2;
			discount_cost = (int)tmp3;

			if (discount_cost >= (cost / 2)) discount_cost = (cost / 2) - 1;
			if (discount_cost < 0) discount_cost = 0;

			if (gold_count < static_cast<uint64_t>(cost - discount_cost)) {
				delete item;

				{
					hb::net::PacketNotifyNotEnoughGold pkt{};
					pkt.header.msg_id = MsgId::Notify;
					pkt.header.msg_type = Notify::NotEnoughGold;
					pkt.item_index = -1;
					ret = m_game->m_client_list[client_h]->m_socket->send_msg(reinterpret_cast<char*>(&pkt), sizeof(pkt));
				}
				switch (ret) {
				case sock::Event::QueueFull:
				case sock::Event::SocketError:
				case sock::Event::CriticalError:
				case sock::Event::SocketClosed:
					m_game->delete_client(client_h, true, true);
					return;
				}
				return;
			}

			if (add_client_item_list(client_h, item, &erase_req)) {
				if (m_game->m_client_list[client_h]->m_cur_weight_load < 0) m_game->m_client_list[client_h]->m_cur_weight_load = 0;

				temp_price = (cost - discount_cost);
				ret = send_item_notify_msg(client_h, Notify::ItemPurchased, item, temp_price);
				if (erase_req == 1) delete item;

				gold_weight = set_item_count_by_id(client_h, hb::shared::item::ItemId::Gold, gold_count - temp_price);
				hb::server::player_stats::calc_total_weight(*m_game, client_h);

				m_game->m_city_status[m_game->m_client_list[client_h]->m_side].funds += temp_price;

				switch (ret) {
				case sock::Event::QueueFull:
				case sock::Event::SocketError:
				case sock::Event::CriticalError:
				case sock::Event::SocketClosed:
					m_game->delete_client(client_h, true, true);
					return;
				}
			}
			else
			{
				delete item;

				hb::server::player_stats::calc_total_weight(*m_game, client_h);

				ret = send_item_notify_msg(client_h, Notify::CannotCarryMoreItem, 0, 0);

				switch (ret) {
				case sock::Event::QueueFull:
				case sock::Event::SocketError:
				case sock::Event::CriticalError:
				case sock::Event::SocketClosed:
					m_game->delete_client(client_h, true, true);
					return;
				}
				// the rest would not fit either: one notice, not one per remaining pass (M3)
				return;
			}
		}
	}
}

/// <summary>Whether the shop of the NPC npc_h stocks item_id and sells it this month (shops.seasonal_stock, d-088).</summary>
/// <tags>shop, purchase, shop keeper, stock</tags>
/// <remarks>The shop dialog stays open anywhere on the map (only a map change closes it) and the keeper can be 18 tiles
/// from the far wall of a shop interior (measured, gshop and bsmith), so the caller checks the keeper's map, not a tile
/// range. In 2.20 being on a shop map was the whole check (m_bIsOnShop); the stock check is new (HH-0271, C3), and since
/// protocol 5 it is the stock of the keeper the client names (HH-0288).</remarks>
bool ItemManager::is_stocked_by(int npc_h, short item_id) const
{
	if (!m_game->m_is_shop_data_available) return false;
	const CNpc* npc = m_game->m_npc_list[npc_h];
	if (npc == nullptr) return false;

	const auto mapping = m_game->m_npc_shop_mappings.find(npc->m_npc_config_id);
	if (mapping == m_game->m_npc_shop_mappings.end()) return false;
	const auto shop = m_game->m_shop_data.find(mapping->second);
	if (shop == m_game->m_shop_data.end()) return false;

	const std::vector<int16_t>& stock = shop->second.item_ids;
	return std::find(stock.begin(), stock.end(), item_id) != stock.end() &&
		hb::server::config::is_sold_in_month(m_game->m_loaded_server_config.values.shops.seasonal_stock, item_id,
			hb::time::local_time::now().month);
}

/// <summary>Logs a refused purchase to the security channel, capped per client by its refusal limiter.</summary>
/// <tags>shop, purchase, security, rate limit</tags>
void ItemManager::log_purchase_refusal(int client_h, const char* reason, int item_id, int num)
{
	CClient& client = *m_game->m_client_list[client_h];
	const hb::server::refusal_log_limiter::verdict logged = client.m_action_state.refusal_log().note(std::chrono::steady_clock::now());
	if (logged.suppressed > 0)
	{
		hb::logger::warn<log_channel::security>("{} further refusal(s) not logged for player={}", logged.suppressed, client.m_char_name);
	}
	if (logged.log)
	{
		hb::logger::warn<log_channel::security>("Purchase refused ({}): IP={} player={} map={} item_id={} quantity={}",
			reason, client.m_ip_address, client.m_char_name, client.m_map_name, item_id, num);
	}
}

void ItemManager::give_item_handler(int client_h, short item_index, int amount, uint16_t object_id)
{
	int ret, erase_req;
	bool merged_into_stack = false;
	short owner_h = 0;
	char owner_type = 0, char_name[hb::shared::limits::NpcNameLen];
	CItem* item = nullptr;

	if (m_game->m_client_list[client_h] == 0) return;
	if (m_game->m_client_list[client_h]->m_is_init_complete == false) return;
	if ((item_index < 0) || (item_index >= hb::shared::limits::MaxItems)) return;
	if (m_game->m_client_list[client_h]->m_item_list[item_index] == 0) return;
	if (amount <= 0) return;
	// The refusals an honest client can meet are answered; those above are only met by a forged or stale request.
	// Not with CannotGiveItem: its text says the item was dropped to the ground.
	// Offered slots are locked (HH-0272, H4). The target is found by its id and its server tile before anything
	// moves; a target that is not there gets nothing.
	if (m_game->m_client_list[client_h]->m_is_on_server_change || is_offered_in_exchange(client_h, item_index)
		|| !hb::server::packet_guard::find_give_target(*m_game, client_h, object_id, "Give", owner_h, owner_type)) {
		m_game->send_notify_msg(0, client_h, Notify::NoticeMsg, 0, 0, 0, "You cannot give that now.");
		return;
	}
	// A deposit the bank will not take is refused before the item is unequipped, split or leaves the bag
	if ((owner_type == hb::shared::owner_class::Npc) && (m_game->m_npc_list[owner_h]->m_npc_config_id == 58) // Warehouse Keeper
		&& !can_bank_item(client_h)) {
		m_game->send_notify_msg(0, client_h, Notify::CannotItemToBank, 0, 0, 0, 0);
		return;
	}

	std::memset(char_name, 0, sizeof(char_name));

	if ((m_game->m_client_list[client_h]->m_item_list[item_index]->is_stackable()) &&
		(m_game->m_client_list[client_h]->m_item_list[item_index]->m_instance.count > static_cast<uint64_t>(amount))) {

		item = new CItem;
		if (init_item_attr(item, m_game->m_client_list[client_h]->m_item_list[item_index]->m_name) == false) {
			delete item;
			m_game->send_notify_msg(0, client_h, Notify::NoticeMsg, 0, 0, 0, "You cannot give that now.");
			return;
		}
		else {
			item->m_instance.count = amount;
		}

		m_game->m_client_list[client_h]->m_item_list[item_index]->m_instance.count -= amount;

		// The bank takes the split item before the first message is sent, so no save in between can lose or double it
		if ((owner_type == hb::shared::owner_class::Npc) && (m_game->m_npc_list[owner_h]->m_npc_config_id == 58)) { // Warehouse Keeper
			if (!set_item_to_bank_item(client_h, item)) {
				delete item;
				m_game->m_client_list[client_h]->m_item_list[item_index]->m_instance.count += amount;
				m_game->send_notify_msg(0, client_h, Notify::CannotItemToBank, 0, 0, 0, 0);
				return;
			}
			set_item_count(client_h, item_index, m_game->m_client_list[client_h]->m_item_list[item_index]->m_instance.count);
			hb::server::player_stats::calc_total_weight(*m_game, client_h);
			return;
		}

		set_item_count(client_h, item_index, m_game->m_client_list[client_h]->m_item_list[item_index]->m_instance.count);

		if (owner_type == hb::shared::owner_class::Player) {
			memcpy(char_name, m_game->m_client_list[owner_h]->m_char_name, hb::shared::limits::CharNameLen - 1);

			if (owner_h == client_h) {
				delete item;
				return;
			}

			if (add_client_item_list(owner_h, item, &erase_req)) {
				ret = send_item_notify_msg(owner_h, Notify::ItemObtained, item, 0);
				if (erase_req == 1) delete item;
				switch (ret) {
				case sock::Event::QueueFull:
				case sock::Event::SocketError:
				case sock::Event::CriticalError:
				case sock::Event::SocketClosed:
					m_game->delete_client(owner_h, true, true);
					break;
				}

				m_game->send_notify_msg(0, client_h, Notify::GiveItemFinCountChanged, item_index, amount, 0, char_name);
			}
			else {
				m_game->m_map_list[m_game->m_client_list[client_h]->m_map_index]->set_item(m_game->m_client_list[client_h]->m_x,
					m_game->m_client_list[client_h]->m_y,
					item);

				item_log(ItemLogAction::Drop, client_h, 0, item);

				hb::server::entity_stream::send_ground_item_event(*m_game, CommonEvent::ItemDrop, m_game->m_client_list[client_h]->m_map_index,
					m_game->m_client_list[client_h]->m_x, m_game->m_client_list[client_h]->m_y, item);

				{
					ret = send_item_notify_msg(owner_h, Notify::CannotCarryMoreItem, 0, 0);
				}

				switch (ret) {
				case sock::Event::QueueFull:
				case sock::Event::SocketError:
				case sock::Event::CriticalError:
				case sock::Event::SocketClosed:
					m_game->delete_client(owner_h, true, true);
					break;
				}

				m_game->send_notify_msg(0, client_h, Notify::CannotGiveItem, item_index, amount, 0, char_name);
			}

		}
		else {
			memcpy(char_name, m_game->m_npc_list[owner_h]->m_npc_name, hb::shared::limits::NpcNameLen - 1);

			m_game->m_client_list[client_h]->m_item_list[item_index]->m_instance.count += amount;
			set_item_count(client_h, item_index, m_game->m_client_list[client_h]->m_item_list[item_index]->m_instance.count);
			m_game->send_notify_msg(0, client_h, Notify::CannotGiveItem, item_index, amount, 0, char_name);
			delete item;
			hb::server::player_stats::calc_total_weight(*m_game, client_h);
			return;
		}
	}
	else {

		release_item_handler(client_h, item_index, true);

		if (m_game->m_client_list[client_h]->m_item_list[item_index]->get_item_sub_type() == hb::shared::item::item_sub_type::ammo)
			m_game->m_client_list[client_h]->m_arrow_index = -1;

		if (owner_type == hb::shared::owner_class::Player) {
			memcpy(char_name, m_game->m_client_list[owner_h]->m_char_name, hb::shared::limits::CharNameLen - 1);
			item = m_game->m_client_list[client_h]->m_item_list[item_index];

			{
				if (add_client_item_list(owner_h, item, &erase_req)) {

					item_log(ItemLogAction::Give, client_h, owner_h, item);
					merged_into_stack = (erase_req == 1);

					ret = send_item_notify_msg(owner_h, Notify::ItemObtained, item, 0);
					switch (ret) {
					case sock::Event::QueueFull:
					case sock::Event::SocketError:
					case sock::Event::CriticalError:
					case sock::Event::SocketClosed:
						m_game->delete_client(owner_h, true, true);
						break;
					}
				}
				else {
					m_game->m_map_list[m_game->m_client_list[client_h]->m_map_index]->set_item(m_game->m_client_list[client_h]->m_x,
						m_game->m_client_list[client_h]->m_y,
						m_game->m_client_list[client_h]->m_item_list[item_index]);
					item_log(ItemLogAction::Drop, client_h, 0, m_game->m_client_list[client_h]->m_item_list[item_index]);

					hb::server::entity_stream::send_ground_item_event(*m_game, CommonEvent::ItemDrop, m_game->m_client_list[client_h]->m_map_index,
						m_game->m_client_list[client_h]->m_x, m_game->m_client_list[client_h]->m_y,
						m_game->m_client_list[client_h]->m_item_list[item_index]);

					{
						ret = send_item_notify_msg(owner_h, Notify::CannotCarryMoreItem, 0, 0);
					}

					switch (ret) {
					case sock::Event::QueueFull:
					case sock::Event::SocketError:
					case sock::Event::CriticalError:
					case sock::Event::SocketClosed:
						m_game->delete_client(owner_h, true, true);
						break;
					}

					std::memset(char_name, 0, sizeof(char_name));
				}
			}
		}
		else {
			memcpy(char_name, m_game->m_npc_list[owner_h]->m_npc_name, hb::shared::limits::NpcNameLen - 1);

			if (m_game->m_npc_list[owner_h]->m_npc_config_id == 58) { // Warehouse Keeper
				if (!set_item_to_bank_item(client_h, item_index)) {
					if (m_game->m_client_list[client_h] == nullptr) return;
					m_game->send_notify_msg(0, client_h, Notify::CannotItemToBank, 0, 0, 0, 0);
					return;
				}
			}
			else if (m_game->m_npc_list[owner_h]->m_npc_config_id == 56) { // Shop Keeper
				m_game->m_map_list[m_game->m_client_list[client_h]->m_map_index]->set_item(m_game->m_client_list[client_h]->m_x,
					m_game->m_client_list[client_h]->m_y,
					m_game->m_client_list[client_h]->m_item_list[item_index]);

				item_log(ItemLogAction::Drop, client_h, 0, m_game->m_client_list[client_h]->m_item_list[item_index]);

				hb::server::entity_stream::send_ground_item_event(*m_game, CommonEvent::ItemDrop, m_game->m_client_list[client_h]->m_map_index,
					m_game->m_client_list[client_h]->m_x, m_game->m_client_list[client_h]->m_y,
					m_game->m_client_list[client_h]->m_item_list[item_index]);

				std::memset(char_name, 0, sizeof(char_name));
			}
			else {
				m_game->send_notify_msg(0, client_h, Notify::CannotGiveItem, item_index, amount, 0, char_name);
				hb::server::player_stats::calc_total_weight(*m_game, client_h);
				return;
			}
		}

		m_game->send_notify_msg(0, client_h, Notify::GiveItemFinEraseItem, item_index, amount, 0, char_name);

		if (m_game->m_client_list[client_h] == 0) return;

		m_game->m_client_list[client_h]->m_item_list[item_index] = 0;
		m_game->m_client_list[client_h]->m_is_item_equipped[item_index] = false;
		if (merged_into_stack) delete item;

		m_game->m_client_list[client_h]->m_arrow_index = get_arrow_item_index(client_h);
	}

	hb::server::player_stats::calc_total_weight(*m_game, client_h);
}

int ItemManager::set_item_count(int client_h, int item_index, uint64_t count)
{
	uint16_t weight;

	if (m_game->m_client_list[client_h] == 0) return -1;
	if (m_game->m_client_list[client_h]->m_item_list[item_index] == 0) return -1;

	weight = get_item_weight(m_game->m_client_list[client_h]->m_item_list[item_index], 1);//m_game->m_client_list[client_h]->m_item_list[item_index]->m_weight;

	if (count == 0) {
		item_deplete_handler(client_h, item_index, false);
	}
	else {
		m_game->m_client_list[client_h]->m_item_list[item_index]->m_instance.count = count;
		m_game->send_notify_msg(0, client_h, Notify::set_item_count, item_index, count, (char)true, 0);
	}

	return weight;
}

uint64_t ItemManager::get_item_count_by_id(int client_h, short item_id)
{
	if (m_game->m_client_list[client_h] == nullptr) return 0;

	for(int i = 0; i < hb::shared::limits::MaxItems; i++) {
		if (m_game->m_client_list[client_h]->m_item_list[i] != nullptr &&
		    m_game->m_client_list[client_h]->m_item_list[i]->m_id_num == item_id) {
			return m_game->m_client_list[client_h]->m_item_list[i]->m_instance.count;
		}
	}

	return 0;
}

int ItemManager::set_item_count_by_id(int client_h, short item_id, uint64_t count)
{
	if (m_game->m_client_list[client_h] == nullptr) return -1;

	for(int i = 0; i < hb::shared::limits::MaxItems; i++) {
		if (m_game->m_client_list[client_h]->m_item_list[i] != nullptr &&
		    m_game->m_client_list[client_h]->m_item_list[i]->m_id_num == item_id) {

			uint16_t weight = get_item_weight(m_game->m_client_list[client_h]->m_item_list[i], 1);

			if (count == 0) {
				item_deplete_handler(client_h, i, false);
			}
			else {
				m_game->m_client_list[client_h]->m_item_list[i]->m_instance.count = count;
				m_game->send_notify_msg(0, client_h, Notify::set_item_count, i, count, (char)true, 0);
			}

			return weight;
		}
	}

	return -1;
}

void ItemManager::release_item_handler(int client_h, short item_index, bool notice)
{
	char hero_armor_type;
	EquipPos equip_pos;

	if (m_game->m_client_list[client_h] == 0) return;
	if ((item_index < 0) || (item_index >= hb::shared::limits::MaxItems)) return;
	if (m_game->m_client_list[client_h]->m_item_list[item_index] == 0) return;
	if (m_game->m_client_list[client_h]->m_item_list[item_index]->get_item_type() != hb::shared::item::item_type::equipment) return;

	if (m_game->m_client_list[client_h]->m_is_item_equipped[item_index] == false) return;

	hero_armor_type = check_hero_item_equipped(client_h);
	if (hero_armor_type != 0x0FFFFFFFF) m_game->m_client_list[client_h]->m_hero_armour_bonus = 0;

	equip_pos = m_game->m_client_list[client_h]->m_item_list[item_index]->get_equip_pos();
	if (equip_pos == EquipPos::RightHand) {
		if (m_game->m_client_list[client_h]->m_item_list[item_index] != 0) {
			if ((m_game->m_client_list[client_h]->m_item_list[item_index]->m_id_num == 865) || (m_game->m_client_list[client_h]->m_item_list[item_index]->m_id_num == 866)) {
				m_game->m_client_list[client_h]->m_magic_mastery[94] = false;
				m_game->send_notify_msg(0, client_h, Notify::ForceMasteryRefresh, 0, 0, 0, 0);
			}
		}
	}

	switch (equip_pos) {
	case EquipPos::RightHand:
		m_game->m_client_list[client_h]->m_appearance.weapon_color = 0;
		m_game->m_client_list[client_h]->m_status.attack_delay = 0;
		break;
	case EquipPos::LeftHand:
		m_game->m_client_list[client_h]->m_appearance.shield_color = 0;
		break;
	case EquipPos::TwoHand:
		m_game->m_client_list[client_h]->m_appearance.weapon_color = 0;
		break;
	case EquipPos::Body:
		m_game->m_client_list[client_h]->m_appearance.hide_armor = false;
		m_game->m_client_list[client_h]->m_appearance.armor_color = 0;
		break;
	case EquipPos::Back:
		m_game->m_client_list[client_h]->m_appearance.mantle_color = 0;
		break;
	case EquipPos::Arms:
		m_game->m_client_list[client_h]->m_appearance.arm_color = 0;
		break;
	case EquipPos::Leggings:
		m_game->m_client_list[client_h]->m_appearance.pants_color = 0;
		break;
	case EquipPos::Boots:
		m_game->m_client_list[client_h]->m_appearance.boots_color = 0;
		break;
	case EquipPos::Head:
		m_game->m_client_list[client_h]->m_appearance.helm_color = 0;
		break;
	case EquipPos::FullBody:
		m_game->m_client_list[client_h]->m_appearance.mantle_color = 0;
		break;
	}

	if (m_game->m_client_list[client_h]->m_item_list[item_index]->get_item_effect_type() == ItemEffectType::AttackSpecAbility) {
		m_game->m_client_list[client_h]->m_appearance.weapon_glare = 0;
	}

	if (m_game->m_client_list[client_h]->m_item_list[item_index]->get_item_effect_type() == ItemEffectType::DefenseSpecAbility) {
		m_game->m_client_list[client_h]->m_appearance.shield_glare = 0;
	}

	if (notice)
		m_game->send_notify_msg(0, client_h, Notify::ItemReleased, to_int(equip_pos), item_index, 0, 0);

	m_game->m_client_list[client_h]->m_is_item_equipped[item_index] = false;
	m_game->m_client_list[client_h]->m_item_equipment_status[to_int(equip_pos)] = -1;

	if (notice)
		hb::server::entity_stream::send_event_to_near_client_type_a(*m_game, client_h, hb::shared::owner_class::Player, Type::NullAction, 0, 0, 0);

	calc_total_item_effect(client_h, item_index, true);
}

void ItemManager::request_retrieve_item_handler(int client_h, char* data, std::size_t msg_size)
{
	int j, ret, item_weight;

	if (m_game->m_client_list[client_h] == 0) return;
	if (m_game->m_client_list[client_h]->m_is_init_complete == false) return reject_retrieve(client_h);
	if (m_game->m_client_list[client_h]->m_is_on_server_change) return reject_retrieve(client_h);

	const auto* pkt = m_game->packet_or_refuse<hb::net::PacketRequestRetrieveItem>(client_h, data, msg_size);
	if (!pkt) return reject_retrieve(client_h);
	const int bank_item_index = pkt->item_slot;
	// the bank opens only at a warehouse, as in 2.20 (HH-0279, d-074)
	if (m_game->m_client_list[client_h]->m_is_inside_warehouse == false) return reject_retrieve(client_h);

	if (bank_item_index >= hb::shared::limits::MaxBankItems) return reject_retrieve(client_h);
	if (m_game->m_client_list[client_h]->m_item_in_bank_list[bank_item_index] == 0) {
		reject_retrieve(client_h);
	}
	else {
		item_weight = get_item_weight(m_game->m_client_list[client_h]->m_item_in_bank_list[bank_item_index], static_cast<int>(m_game->m_client_list[client_h]->m_item_in_bank_list[bank_item_index]->m_instance.count));

		if ((item_weight + m_game->m_client_list[client_h]->m_cur_weight_load) > hb::server::player_stats::calc_max_load(*m_game, client_h)) {
			ret = send_item_notify_msg(client_h, Notify::CannotCarryMoreItem, 0, 0);
			switch (ret) {
			case sock::Event::QueueFull:
			case sock::Event::SocketError:
			case sock::Event::CriticalError:
			case sock::Event::SocketClosed:
				m_game->delete_client(client_h, true, true);
				break;
			}
			return;
		}

		if (m_game->m_client_list[client_h]->m_item_in_bank_list[bank_item_index]->is_stackable()) {
			// A stack offered in an exchange keeps its count: the withdrawal joins another stack or takes its own slot
			for(int i = 0; i < hb::shared::limits::MaxItems; i++)
				if ((m_game->m_client_list[client_h]->m_item_list[i] != 0) && !is_offered_in_exchange(client_h, i) &&
					(m_game->m_client_list[client_h]->m_item_list[i]->get_item_type() == m_game->m_client_list[client_h]->m_item_in_bank_list[bank_item_index]->get_item_type()) &&
					(m_game->m_client_list[client_h]->m_item_list[i]->m_id_num == m_game->m_client_list[client_h]->m_item_in_bank_list[bank_item_index]->m_id_num)) {
					set_item_count(client_h, i, m_game->m_client_list[client_h]->m_item_list[i]->m_instance.count + m_game->m_client_list[client_h]->m_item_in_bank_list[bank_item_index]->m_instance.count);

					delete m_game->m_client_list[client_h]->m_item_in_bank_list[bank_item_index];
					m_game->m_client_list[client_h]->m_item_in_bank_list[bank_item_index] = 0;

					for (j = 0; j <= hb::shared::limits::MaxBankItems - 2; j++) {
						if ((m_game->m_client_list[client_h]->m_item_in_bank_list[j + 1] != 0) && (m_game->m_client_list[client_h]->m_item_in_bank_list[j] == 0)) {
							m_game->m_client_list[client_h]->m_item_in_bank_list[j] = m_game->m_client_list[client_h]->m_item_in_bank_list[j + 1];

							m_game->m_client_list[client_h]->m_item_in_bank_list[j + 1] = 0;
						}
					}

					hb::net::PacketResponseRetrieveItem pkt{};
					pkt.header.msg_id = MsgId::ResponseRetrieveItem;
					pkt.header.msg_type = MsgType::Confirm;
					pkt.bank_index = static_cast<uint16_t>(bank_item_index);
					pkt.item_index = static_cast<int8_t>(i);

					hb::server::player_stats::calc_total_weight(*m_game, client_h);
					m_game->m_client_list[client_h]->m_arrow_index = get_arrow_item_index(client_h);

					ret = m_game->m_client_list[client_h]->m_socket->send_msg(reinterpret_cast<char*>(&pkt), sizeof(pkt));

					switch (ret) {
					case sock::Event::QueueFull:
					case sock::Event::SocketError:
					case sock::Event::CriticalError:
					case sock::Event::SocketClosed:
						m_game->delete_client(client_h, true, true);
						return;
					}
					return;
				}

		}

		{
			for(int i = 0; i < hb::shared::limits::MaxItems; i++)
				if (m_game->m_client_list[client_h]->m_item_list[i] == 0) {
					m_game->m_client_list[client_h]->m_item_list[i] = m_game->m_client_list[client_h]->m_item_in_bank_list[bank_item_index];
					m_game->m_client_list[client_h]->m_item_pos_list[i].x = 40;
					m_game->m_client_list[client_h]->m_item_pos_list[i].y = 30;

					m_game->m_client_list[client_h]->m_is_item_equipped[i] = false;

					m_game->m_client_list[client_h]->m_item_in_bank_list[bank_item_index] = 0;

					for (j = 0; j <= hb::shared::limits::MaxBankItems - 2; j++) {
						if ((m_game->m_client_list[client_h]->m_item_in_bank_list[j + 1] != 0) && (m_game->m_client_list[client_h]->m_item_in_bank_list[j] == 0)) {
							m_game->m_client_list[client_h]->m_item_in_bank_list[j] = m_game->m_client_list[client_h]->m_item_in_bank_list[j + 1];

							m_game->m_client_list[client_h]->m_item_in_bank_list[j + 1] = 0;
						}
					}

					hb::net::PacketResponseRetrieveItem pktConfirm{};
					pktConfirm.header.msg_id = MsgId::ResponseRetrieveItem;
					pktConfirm.header.msg_type = MsgType::Confirm;
					pktConfirm.bank_index = static_cast<uint16_t>(bank_item_index);
					pktConfirm.item_index = static_cast<int8_t>(i);

					hb::server::player_stats::calc_total_weight(*m_game, client_h);
					m_game->m_client_list[client_h]->m_arrow_index = get_arrow_item_index(client_h);

					ret = m_game->m_client_list[client_h]->m_socket->send_msg(reinterpret_cast<char*>(&pktConfirm), sizeof(pktConfirm));
					switch (ret) {
					case sock::Event::QueueFull:
					case sock::Event::SocketError:
					case sock::Event::CriticalError:
					case sock::Event::SocketClosed:
						m_game->delete_client(client_h, true, true);
						return;
					}
					return;
				}
			reject_retrieve(client_h);
		}
	}
}

void ItemManager::reject_retrieve(int client_h)
{
	if (m_game->m_client_list[client_h] == nullptr) return;

	hb::net::PacketResponseRetrieveItem pkt{};
	pkt.header.msg_id = MsgId::ResponseRetrieveItem;
	pkt.header.msg_type = MsgType::Reject;
	switch (m_game->m_client_list[client_h]->m_socket->send_msg(reinterpret_cast<char*>(&pkt), sizeof(pkt))) {
	case sock::Event::QueueFull:
	case sock::Event::SocketError:
	case sock::Event::CriticalError:
	case sock::Event::SocketClosed:
		m_game->delete_client(client_h, true, true);
		break;
	}
}

bool ItemManager::can_bank_item(int client_h) const
{
	const CClient* client = m_game->m_client_list[client_h];
	// the bank opens only at a warehouse, as in 2.20 (HH-0279, d-074)
	if ((client == nullptr) || !client->m_is_inside_warehouse) return false;

	const auto& bank = client->m_item_in_bank_list;
	const auto held = std::count_if(std::begin(bank), std::end(bank), [](const CItem* item) { return item != nullptr; });
	return held < std::min(m_game->m_max_bank_items, hb::shared::limits::MaxBankItems);
}

bool ItemManager::set_item_to_bank_item(int client_h, short item_index)
{
	int ret;
	CItem* item;

	if (m_game->m_client_list[client_h] == 0) return false;
	if ((item_index < 0) || (item_index >= hb::shared::limits::MaxItems)) return false;
	if (m_game->m_client_list[client_h]->m_item_list[item_index] == 0) return false;
	if (!can_bank_item(client_h)) return false;

	for(int i = 0; i < hb::shared::limits::MaxBankItems; i++)
		if (m_game->m_client_list[client_h]->m_item_in_bank_list[i] == 0) {

			m_game->m_client_list[client_h]->m_item_in_bank_list[i] = m_game->m_client_list[client_h]->m_item_list[item_index];
			item = m_game->m_client_list[client_h]->m_item_in_bank_list[i];
			m_game->m_client_list[client_h]->m_item_list[item_index] = 0;

			hb::server::player_stats::calc_total_weight(*m_game, client_h);

			ret = send_item_banked(client_h, i, item, true);
			switch (ret) {
			case sock::Event::QueueFull:
			case sock::Event::SocketError:
			case sock::Event::CriticalError:
			case sock::Event::SocketClosed:
				return true;
			}

			return true;
		}

	return false;
}

void ItemManager::calculate_ssn_item_index(int client_h, short weapon_index, int value)
{
	short skill_index;
	int   old_ssn, ss_npoint, weap_idx;

	if (m_game->m_client_list[client_h] == 0) return;
	if (m_game->m_client_list[client_h]->m_is_init_complete == false) return;
	if (m_game->m_client_list[client_h]->m_item_list[weapon_index] == 0) return;
	if (m_game->m_client_list[client_h]->m_is_killed) return;

	skill_index = m_game->m_client_list[client_h]->m_item_list[weapon_index]->m_related_skill;
	if ((skill_index < 0) || (skill_index >= hb::shared::limits::MaxSkillType)) return;
	if (m_game->m_client_list[client_h]->m_skill_mastery[skill_index] == 0) return;

	old_ssn = m_game->m_client_list[client_h]->m_skill_progress[skill_index];
	m_game->m_client_list[client_h]->m_skill_progress[skill_index] += value;

	ss_npoint = m_game->m_skill_progress_threshold[m_game->m_client_list[client_h]->m_skill_mastery[skill_index] + 1];

	if ((m_game->m_client_list[client_h]->m_skill_mastery[skill_index] < 100) &&
		(m_game->m_client_list[client_h]->m_skill_progress[skill_index] > ss_npoint)) {

		m_game->m_client_list[client_h]->m_skill_mastery[skill_index]++;

		switch (skill_index) {
		case 0:  // Mining
		case 5:  // Hand-Attack
		case 13: // Manufacturing
			if (m_game->m_client_list[client_h]->m_skill_mastery[skill_index] > ((m_game->m_client_list[client_h]->m_str + m_game->m_client_list[client_h]->m_angelic_str) * 2)) {
				m_game->m_client_list[client_h]->m_skill_mastery[skill_index]--;
				m_game->m_client_list[client_h]->m_skill_progress[skill_index] = old_ssn;
			}
			else m_game->m_client_list[client_h]->m_skill_progress[skill_index] = 0;
			break;

		case 3: // Magic-Resistance
			if (m_game->m_client_list[client_h]->m_skill_mastery[skill_index] > (m_game->m_client_list[client_h]->m_level * 2)) {
				m_game->m_client_list[client_h]->m_skill_mastery[skill_index]--;
				m_game->m_client_list[client_h]->m_skill_progress[skill_index] = old_ssn;
			}
			else m_game->m_client_list[client_h]->m_skill_progress[skill_index] = 0;
			break;

		case 4:  // Magic
		case 18: // Crafting
		case 21: // Staff-Attack
			if (m_game->m_client_list[client_h]->m_skill_mastery[skill_index] > ((m_game->m_client_list[client_h]->m_mag + m_game->m_client_list[client_h]->m_angelic_mag) * 2)) {
				m_game->m_client_list[client_h]->m_skill_mastery[skill_index]--;
				m_game->m_client_list[client_h]->m_skill_progress[skill_index] = old_ssn;
			}
			else m_game->m_client_list[client_h]->m_skill_progress[skill_index] = 0;
			break;

		case 1:  // Fishing
		case 6:  // Archery
		case 7:  // Short-Sword
		case 8:  // Long-Sword
		case 9:  // Fencing 
		case 10: // Axe-Attack
		case 11: // Shield        	
		case 14: // Hammer 
			if (m_game->m_client_list[client_h]->m_skill_mastery[skill_index] > ((m_game->m_client_list[client_h]->m_dex + m_game->m_client_list[client_h]->m_angelic_dex) * 2)) {
				m_game->m_client_list[client_h]->m_skill_mastery[skill_index]--;
				m_game->m_client_list[client_h]->m_skill_progress[skill_index] = old_ssn;
			}
			else m_game->m_client_list[client_h]->m_skill_progress[skill_index] = 0;
			break;

		case 2:	 // Farming
		case 12: // Alchemy
		case 15:
		case 19: // Pretend-Corpse
		case 20: // Enchanting
			if (m_game->m_client_list[client_h]->m_skill_mastery[skill_index] > ((m_game->m_client_list[client_h]->m_int + m_game->m_client_list[client_h]->m_angelic_int) * 2)) {
				m_game->m_client_list[client_h]->m_skill_mastery[skill_index]--;
				m_game->m_client_list[client_h]->m_skill_progress[skill_index] = old_ssn;
			}
			else m_game->m_client_list[client_h]->m_skill_progress[skill_index] = 0;
			break;

		case 23: // Poison-Resistance
			if (m_game->m_client_list[client_h]->m_skill_mastery[skill_index] > (m_game->m_client_list[client_h]->m_vit * 2)) {
				m_game->m_client_list[client_h]->m_skill_mastery[skill_index]--;
				m_game->m_client_list[client_h]->m_skill_progress[skill_index] = old_ssn;
			}
			else m_game->m_client_list[client_h]->m_skill_progress[skill_index] = 0;
			break;

		default:
			m_game->m_client_list[client_h]->m_skill_progress[skill_index] = 0;
			break;
		}

		if (m_game->m_client_list[client_h]->m_skill_progress[skill_index] == 0) {
			if (m_game->m_client_list[client_h]->m_item_equipment_status[to_int(EquipPos::TwoHand)] != -1) {
				weap_idx = m_game->m_client_list[client_h]->m_item_equipment_status[to_int(EquipPos::TwoHand)];
				if (m_game->m_client_list[client_h]->m_item_list[weap_idx]->m_related_skill == skill_index) {
					m_game->m_client_list[client_h]->m_hit_ratio++;
				}
			}

			if (m_game->m_client_list[client_h]->m_item_equipment_status[to_int(EquipPos::RightHand)] != -1) {
				weap_idx = m_game->m_client_list[client_h]->m_item_equipment_status[to_int(EquipPos::RightHand)];
				if (m_game->m_client_list[client_h]->m_item_list[weap_idx]->m_related_skill == skill_index) {
					m_game->m_client_list[client_h]->m_hit_ratio++;
				}
			}
		}

		if (m_game->m_client_list[client_h]->m_skill_progress[skill_index] == 0) {
			m_game->m_skill_manager->check_total_skill_mastery_points(client_h, skill_index);
			m_game->send_notify_msg(0, client_h, Notify::Skill, skill_index, m_game->m_client_list[client_h]->m_skill_mastery[skill_index], 0, 0);
		}
	}
}

int ItemManager::get_arrow_item_index(int client_h)
{
	

	if (m_game->m_client_list[client_h] == 0) return -1;

	for(int i = 0; i < hb::shared::limits::MaxItems; i++)
		if (m_game->m_client_list[client_h]->m_item_list[i] != 0) {

			if ((m_game->m_client_list[client_h]->m_item_list[i]->get_item_sub_type() == hb::shared::item::item_sub_type::ammo) &&
				(m_game->m_client_list[client_h]->m_item_list[i]->m_instance.count > 0))
				return i;
		}

	return -1;
}

void ItemManager::item_deplete_handler(int client_h, short item_index, bool is_use_item_result)
{

	if (m_game->m_client_list[client_h] == 0) return;
	if (m_game->m_client_list[client_h]->m_is_init_complete == false) return;
	if ((item_index < 0) || (item_index >= hb::shared::limits::MaxItems)) return;
	if (m_game->m_client_list[client_h]->m_item_list[item_index] == 0) return;

	item_log(ItemLogAction::Deplete, client_h, 0, m_game->m_client_list[client_h]->m_item_list[item_index]);

	release_item_handler(client_h, item_index, true);

	m_game->send_notify_msg(0, client_h, Notify::ItemDepletedEraseItem, item_index, (int)is_use_item_result, 0, 0);

	delete m_game->m_client_list[client_h]->m_item_list[item_index];
	m_game->m_client_list[client_h]->m_item_list[item_index] = 0;

	m_game->m_client_list[client_h]->m_is_item_equipped[item_index] = false;

	m_game->m_client_list[client_h]->m_arrow_index = get_arrow_item_index(client_h);

	hb::server::player_stats::calc_total_weight(*m_game, client_h);
}

void ItemManager::use_item_handler(int client_h, short item_index, short dX, short dY, short dest_item_id)
{
	int max, v1, v2, v3, sev1, effect_result = 0;
	uint32_t time;
	short temp_short, tmp_type;
	char slate_type[20];

	time = GameClock::GetTimeMS();
	std::memset(slate_type, 0, sizeof(slate_type));


	if (m_game->m_client_list[client_h] == 0) return;
	if (m_game->m_client_list[client_h]->m_is_killed) return;
	if (m_game->m_client_list[client_h]->m_is_init_complete == false) return;

	if ((item_index < 0) || (item_index >= hb::shared::limits::MaxItems)) return;
	if (m_game->m_client_list[client_h]->m_item_list[item_index] == 0) return;
	if (is_offered_in_exchange(client_h, item_index)) return; // offered slots are locked (HH-0272, H4)

	namespace item_type = hb::shared::item::item_type;
	namespace item_sub_type = hb::shared::item::item_sub_type;
	auto it = m_game->m_client_list[client_h]->m_item_list[item_index]->get_item_type();
	auto ist = m_game->m_client_list[client_h]->m_item_list[item_index]->get_item_sub_type();

	if (it != item_type::consumable && it != item_type::tool && ist != item_sub_type::ammo) return;

	if (it == item_type::consumable && ist != item_sub_type::target) {
		// A potion or scroll is used at most once per 100 ms; one that comes sooner is dropped with no reply (d-076).
		// The client waits 100 ms after the reply that frees its item use before it sends the next, so the gap here
		// is always longer than that for an honest client.
		constexpr uint32_t item_use_interval_ms = 100;
		uint32_t& last_use_ms = m_game->m_client_list[client_h]->m_last_item_use_time;
		if ((last_use_ms != 0) && (time - last_use_ms < item_use_interval_ms)) return;
		last_use_ms = time;

		switch (m_game->m_client_list[client_h]->m_item_list[item_index]->get_item_effect_type()) {
		case ItemEffectType::Warm:

			if (m_game->m_client_list[client_h]->m_magic_effect_status[hb::shared::magic::Ice] == 1) {

				m_game->m_delay_event_manager->remove_from_delay_event_list(client_h, hb::shared::owner_class::Player, hb::shared::magic::Ice);

				m_game->m_delay_event_manager->register_delay_event(sdelay::Type::MagicRelease, hb::shared::magic::Ice, time + (1 * 1000),
					client_h, hb::shared::owner_class::Player, 0, 0, 0, 1, 0, 0);

			}

			m_game->m_client_list[client_h]->m_warm_effect_time = time;
			break;

		case ItemEffectType::Lottery:
			temp_short = hb::server::random_util::dice(1, m_game->m_client_list[client_h]->m_item_list[item_index]->m_instance.special_effect_value1);
			if (temp_short == hb::server::random_util::dice(1, m_game->m_client_list[client_h]->m_item_list[item_index]->m_instance.special_effect_value1)) {

			}
			else {

			}
			break;

		case ItemEffectType::Slates:
			if (m_game->m_client_list[client_h]->m_item_list[item_index] != 0) {
				if (m_game->m_client_list[client_h]->m_item_list[item_index]->m_id_num == 867) {
					// Slates dont work on Heldenian Map
					switch (m_game->m_client_list[client_h]->m_item_list[item_index]->m_instance.special_effect_value2) {
					case 2: // Bezerk slate
						m_game->m_client_list[client_h]->m_magic_effect_status[hb::shared::magic::Berserk] = true;
						m_game->m_status_effect_manager->set_berserk_flag(client_h, hb::shared::owner_class::Player, true);
						m_game->m_delay_event_manager->register_delay_event(sdelay::Type::MagicRelease, hb::shared::magic::Berserk, time + (1000 * 600),
							client_h, hb::shared::owner_class::Player, 0, 0, 0, 1, 0, 0);
						m_game->send_notify_msg(0, client_h, Notify::MagicEffectOn, hb::shared::magic::Berserk, 1, 0, 0);
						strcpy(slate_type, "Berserk");
						break;

					case 1: // Invincible slate
						if (strlen(slate_type) == 0) {
							strcpy(slate_type, "Invincible");
						}
					case 3: // Mana slate
						if (strlen(slate_type) == 0) {
							strcpy(slate_type, "Mana");
						}
					case 4: // Exp slate
						if (strlen(slate_type) == 0) {
							strcpy(slate_type, "Exp");
						}
						set_slate_flag(client_h, m_game->m_client_list[client_h]->m_item_list[item_index]->m_instance.special_effect_value2, true);
						m_game->m_delay_event_manager->register_delay_event(sdelay::Type::AncientTablet, m_game->m_client_list[client_h]->m_item_list[item_index]->m_instance.special_effect_value2,
							time + (1000 * 600), client_h, hb::shared::owner_class::Player, 0, 0, 0, 1, 0, 0);
						switch (m_game->m_client_list[client_h]->m_item_list[item_index]->m_instance.special_effect_value2) {
						case 1:
							effect_result = 4;
							break;
						case 3:
							effect_result = 5;
							break;
						case 4:
							effect_result = 6;
							break;
						}
					}
				}
			}
			break;
		case ItemEffectType::HP:
			max = hb::server::player_stats::get_max_hp(*m_game, client_h);
			if (m_game->m_client_list[client_h]->m_hp < max) {

				if (m_game->m_client_list[client_h]->m_item_list[item_index]->m_instance.special_effect_value1 == 0) {
					v1 = m_game->m_client_list[client_h]->m_item_list[item_index]->m_item_effect_value1;
					v2 = m_game->m_client_list[client_h]->m_item_list[item_index]->m_item_effect_value2;
					v3 = m_game->m_client_list[client_h]->m_item_list[item_index]->m_item_effect_value3;
				}
				else {
					v1 = m_game->m_client_list[client_h]->m_item_list[item_index]->m_instance.special_effect_value1;
					v2 = m_game->m_client_list[client_h]->m_item_list[item_index]->m_instance.special_effect_value2;
					v3 = m_game->m_client_list[client_h]->m_item_list[item_index]->m_instance.special_effect_value3;
				}

				health::apply_delta(*m_game, health::player(client_h), static_cast<int>(hb::server::random_util::dice(v1, v2) + v3), {}, hp_cause::potion,
					{.max = max, .floor = 1});

				effect_result = 1;
			}
			break;

		case ItemEffectType::MP:
			max = hb::server::player_stats::get_max_mp(*m_game, client_h);

			if (m_game->m_client_list[client_h]->m_mp < max) {

				if (m_game->m_client_list[client_h]->m_item_list[item_index]->m_instance.special_effect_value1 == 0) {
					v1 = m_game->m_client_list[client_h]->m_item_list[item_index]->m_item_effect_value1;
					v2 = m_game->m_client_list[client_h]->m_item_list[item_index]->m_item_effect_value2;
					v3 = m_game->m_client_list[client_h]->m_item_list[item_index]->m_item_effect_value3;
				}
				else
				{
					v1 = m_game->m_client_list[client_h]->m_item_list[item_index]->m_instance.special_effect_value1;
					v2 = m_game->m_client_list[client_h]->m_item_list[item_index]->m_instance.special_effect_value2;
					v3 = m_game->m_client_list[client_h]->m_item_list[item_index]->m_instance.special_effect_value3;
				}

				m_game->m_client_list[client_h]->m_mp += (hb::server::random_util::dice(v1, v2) + v3);
				if (m_game->m_client_list[client_h]->m_mp > max)
					m_game->m_client_list[client_h]->m_mp = max;

				effect_result = 2;
			}
			break;
		case ItemEffectType::CritKomm:
			break;
		case ItemEffectType::SP:
			max = hb::server::player_stats::get_max_sp(*m_game, client_h);

			if (m_game->m_client_list[client_h]->m_sp < max) {

				if (m_game->m_client_list[client_h]->m_item_list[item_index]->m_instance.special_effect_value1 == 0) {
					v1 = m_game->m_client_list[client_h]->m_item_list[item_index]->m_item_effect_value1;
					v2 = m_game->m_client_list[client_h]->m_item_list[item_index]->m_item_effect_value2;
					v3 = m_game->m_client_list[client_h]->m_item_list[item_index]->m_item_effect_value3;
				}
				else {
					v1 = m_game->m_client_list[client_h]->m_item_list[item_index]->m_instance.special_effect_value1;
					v2 = m_game->m_client_list[client_h]->m_item_list[item_index]->m_instance.special_effect_value2;
					v3 = m_game->m_client_list[client_h]->m_item_list[item_index]->m_instance.special_effect_value3;
				}

				m_game->m_client_list[client_h]->m_sp += (hb::server::random_util::dice(v1, v2) + v3);
				if (m_game->m_client_list[client_h]->m_sp > max)
					m_game->m_client_list[client_h]->m_sp = max;

				effect_result = 3;
			}

			if (m_game->m_client_list[client_h]->m_is_poisoned) {
				m_game->m_client_list[client_h]->m_is_poisoned = false;
				m_game->m_status_effect_manager->set_poison_flag(client_h, hb::shared::owner_class::Player, false);
				m_game->send_notify_msg(0, client_h, Notify::MagicEffectOff, hb::shared::magic::Poison, 0, 0, 0);
				m_game->send_notify_msg(0, client_h, Notify::NoticeMsg, 0, 0, 0, "Poison has been cured.");
			}
			break;

		case ItemEffectType::HPStock:
			v1 = m_game->m_client_list[client_h]->m_item_list[item_index]->m_item_effect_value1;
			v2 = m_game->m_client_list[client_h]->m_item_list[item_index]->m_item_effect_value2;
			v3 = m_game->m_client_list[client_h]->m_item_list[item_index]->m_item_effect_value3;

			m_game->m_client_list[client_h]->m_hp_stock += hb::server::random_util::dice(v1, v2) + v3;
			if (m_game->m_client_list[client_h]->m_hp_stock < 0)   m_game->m_client_list[client_h]->m_hp_stock = 0;
			if (m_game->m_client_list[client_h]->m_hp_stock > 500) m_game->m_client_list[client_h]->m_hp_stock = 500;

			m_game->m_client_list[client_h]->m_hunger_status += hb::server::random_util::dice(v1, v2) + v3;
			if (m_game->m_client_list[client_h]->m_hunger_status > 100) m_game->m_client_list[client_h]->m_hunger_status = 100;
			if (m_game->m_client_list[client_h]->m_hunger_status < 0)   m_game->m_client_list[client_h]->m_hunger_status = 0;
			m_game->send_notify_msg(0, client_h, Notify::Hunger, m_game->m_client_list[client_h]->m_hunger_status, 0, 0, 0);
			break;

		case ItemEffectType::StudySkill:
			v1 = m_game->m_client_list[client_h]->m_item_list[item_index]->m_item_effect_value1;
			v2 = m_game->m_client_list[client_h]->m_item_list[item_index]->m_item_effect_value2;
			sev1 = m_game->m_client_list[client_h]->m_item_list[item_index]->m_instance.special_effect_value1;
			if (sev1 == 0) {
				m_game->m_skill_manager->train_skill_response(true, client_h, v1, v2);
			}
			else {
				m_game->m_skill_manager->train_skill_response(true, client_h, v1, sev1);
			}
			break;

		case ItemEffectType::StudyMagic:
			v1 = m_game->m_client_list[client_h]->m_item_list[item_index]->m_item_effect_value1;
			if (m_game->m_magic_config_list[v1] != 0)
				m_game->m_magic_manager->request_study_magic_handler(client_h, m_game->m_magic_config_list[v1]->m_name, false);
			break;

		case ItemEffectType::Magic:
			if (m_game->m_client_list[client_h]->m_status.invisibility) {
				m_game->m_status_effect_manager->set_invisibility_flag(client_h, hb::shared::owner_class::Player, false);

				m_game->m_delay_event_manager->remove_from_delay_event_list(client_h, hb::shared::owner_class::Player, hb::shared::magic::Invisibility);
				m_game->m_client_list[client_h]->m_magic_effect_status[hb::shared::magic::Invisibility] = 0;
			}

			switch (m_game->m_client_list[client_h]->m_item_list[item_index]->m_item_effect_value1) {
			case 1:
			{
				// No recall within 10 s of taking damage, the client's scroll rule (HH-0275, H6). As on a no-recall
				// map, the scroll is used up without the teleport: the deplete below is the only reply that frees
				// the client's item use.
				constexpr uint32_t recall_damage_lock_ms = 10000;
				const uint32_t damaged_ms = m_game->m_client_list[client_h]->m_last_damage_taken_time;
				if ((damaged_ms != 0) && (time - damaged_ms < recall_damage_lock_ms))
				{
					m_game->send_notify_msg(0, client_h, Notify::NoRecall, 0, 0, 0, 0);
					break;
				}
				hb::server::teleport_handler::request_teleport_handler(*m_game, client_h, "1   ");
				break;
			}

			case 2:
				m_game->m_magic_manager->player_magic_handler(client_h, m_game->m_client_list[client_h]->m_x, m_game->m_client_list[client_h]->m_y, 32, true);
				break;

			case 3:
				if (m_game->m_map_list[m_game->m_client_list[client_h]->m_map_index]->m_is_fight_zone == false)
					m_game->m_magic_manager->player_magic_handler(client_h, m_game->m_client_list[client_h]->m_x, m_game->m_client_list[client_h]->m_y, 34, true);
				break;

			case 4:
				switch (m_game->m_client_list[client_h]->m_item_list[item_index]->m_item_effect_value2) {
				case 1:
					if (memcmp(m_game->m_client_list[client_h]->m_map_name, "bisle", 5) != 0) {
						item_deplete_handler(client_h, item_index, true);
						hb::server::teleport_handler::request_teleport_handler(*m_game, client_h, "2   ", "bisle", -1, -1);
					}
					break;
				case 2: //lotery
					item_deplete_handler(client_h, item_index, true);
					lotery_handler(client_h);
					break;

				case 11:
				case 12:
				case 13:
				case 14:
				case 15:
				case 16:
				case 17:
				case 18:
				case 19:
					hb::time::local_time SysTime{};

					SysTime = hb::time::local_time::now();
					if ((m_game->m_client_list[client_h]->m_item_list[item_index]->m_instance.touch_effect_value1 != SysTime.month) ||
						(m_game->m_client_list[client_h]->m_item_list[item_index]->m_instance.touch_effect_value2 != SysTime.day) ||
						(m_game->m_client_list[client_h]->m_item_list[item_index]->m_instance.touch_effect_value3 <= SysTime.hour)) {
					}
					else {
						char dest_map_name[hb::shared::limits::MapNameLen]{};
						int zoneNum = m_game->m_client_list[client_h]->m_item_list[item_index]->m_item_effect_value2 - 10;
						std::snprintf(dest_map_name, sizeof(dest_map_name), "fightzone%c", '0' + (zoneNum % 10));
						if (memcmp(m_game->m_client_list[client_h]->m_map_name, dest_map_name, 10) != 0) {
							item_deplete_handler(client_h, item_index, true);
							hb::server::teleport_handler::request_teleport_handler(*m_game, client_h, "2   ", dest_map_name, -1, -1);
						}
					}
					break;
				}
				break;

			case 5:
				m_game->m_magic_manager->player_magic_handler(client_h, m_game->m_client_list[client_h]->m_x, m_game->m_client_list[client_h]->m_y, 31, true,
					m_game->m_client_list[client_h]->m_item_list[item_index]->m_item_effect_value2);
				break;
			}
			break;

		case ItemEffectType::FirmStamina:
			m_game->m_client_list[client_h]->m_time_left_firm_stamina += m_game->m_client_list[client_h]->m_item_list[item_index]->m_item_effect_value1;
			if (m_game->m_client_list[client_h]->m_time_left_firm_stamina > 20 * 30) m_game->m_client_list[client_h]->m_time_left_firm_stamina = 20 * 30;
			break;

		case ItemEffectType::ChangeAttr:
			switch (m_game->m_client_list[client_h]->m_item_list[item_index]->m_item_effect_value1) {
			case 1:
				m_game->m_client_list[client_h]->m_hair_color++;
				if (m_game->m_client_list[client_h]->m_hair_color > 15) m_game->m_client_list[client_h]->m_hair_color = 0;

				m_game->m_client_list[client_h]->m_appearance.hair_style = m_game->m_client_list[client_h]->m_hair_style;
				m_game->m_client_list[client_h]->m_appearance.hair_color = m_game->m_client_list[client_h]->m_hair_color;
				m_game->m_client_list[client_h]->m_appearance.underwear_type = m_game->m_client_list[client_h]->m_underwear;
				break;

			case 2:
				m_game->m_client_list[client_h]->m_hair_style++;
				if (m_game->m_client_list[client_h]->m_hair_style > 7) m_game->m_client_list[client_h]->m_hair_style = 0;

				m_game->m_client_list[client_h]->m_appearance.hair_style = m_game->m_client_list[client_h]->m_hair_style;
				m_game->m_client_list[client_h]->m_appearance.hair_color = m_game->m_client_list[client_h]->m_hair_color;
				m_game->m_client_list[client_h]->m_appearance.underwear_type = m_game->m_client_list[client_h]->m_underwear;
				break;

			case 3:
				m_game->m_client_list[client_h]->m_skin++;
				if (m_game->m_client_list[client_h]->m_skin > 3)
					m_game->m_client_list[client_h]->m_skin = 1;

				if (m_game->m_client_list[client_h]->m_sex == 1)      temp_short = 1;
				else if (m_game->m_client_list[client_h]->m_sex == 2) temp_short = 4;

				switch (m_game->m_client_list[client_h]->m_skin) {
				case 2:	temp_short += 1; break;
				case 3:	temp_short += 2; break;
				}
				m_game->m_client_list[client_h]->m_type = temp_short;
				break;

			case 4:
			{
				auto* client = m_game->m_client_list[client_h];

				if (client->m_sex == 1)
					client->m_sex = 2;
				else
					client->m_sex = 1;

				tmp_type = (client->m_sex == 1) ? 1 : 4;
				switch (client->m_skin)
				{
				case 2: tmp_type += 1; break;
				case 3: tmp_type += 2; break;
				}
				client->m_type = tmp_type;
				client->m_appearance.hair_style = client->m_hair_style;
				client->m_appearance.hair_color = client->m_hair_color;
				client->m_appearance.underwear_type = client->m_underwear;

				// Swap all gendered hero items (403-426) to the correct sex variant. Covers inventory (including equipped) and warehouse.
				bool is_female = (client->m_sex == 2);
				constexpr int gendered_first = ItemId::AresdenHeroHelmM;
				constexpr int gendered_last = ItemId::ElvineHeroLeggingsW;
				constexpr int group_size = 4;

				auto swap_hero_item = [&](CItem* item) -> bool
				{
					if (item == nullptr) return false;
					if (item->m_id_num < gendered_first || item->m_id_num > gendered_last) return false;

					int group_base = gendered_first
						+ ((item->m_id_num - gendered_first) / group_size) * group_size;
					int current_offset = item->m_id_num - group_base;
					int side_offset = (current_offset >= 2) ? 2 : 0;
					int sex_offset = is_female ? 1 : 0;
					int new_id = group_base + side_offset + sex_offset;

					if (new_id == item->m_id_num) return false;

					CItem* config = m_game->m_item_config_list[new_id];
					if (config == nullptr) return false;

					std::memcpy(item->m_name, config->m_name, sizeof(item->m_name));
					item->m_id_num = config->m_id_num;
					item->m_gender_requirement = config->m_gender_requirement;
					item->m_weapon_class = config->m_weapon_class;
					item->m_hide_armor = config->m_hide_armor;
					item->m_is_skirt = config->m_is_skirt;
					return true;
				};

				for (int i = 0; i < hb::shared::limits::MaxItems; i++)
				{
					if (swap_hero_item(client->m_item_list[i]))
					{
						CItem* item = client->m_item_list[i];
						hb::server::notify_sender::send_gizon_item_change(*m_game, client_h, i, item);
					}
				}

				for (int i = 0; i < hb::shared::limits::MaxBankItems; i++)
				{
					if (swap_hero_item(client->m_item_in_bank_list[i]))
					{
						send_item_banked(client_h, i, client->m_item_in_bank_list[i], false);
					}
				}

				// Unequip all non-hero equipped items (except neck, rings, angels)
				// so the client refreshes their sprites with the new gender.
				// Hero items are already swapped above. Accessories have no gender sprites.
				for (int i = 0; i < hb::shared::limits::MaxItems; i++)
				{
					if (client->m_item_list[i] == nullptr) continue;
					if (client->m_is_item_equipped[i] == false) continue;

					int id = client->m_item_list[i]->m_id_num;
					if (id >= gendered_first && id <= gendered_last) continue;

					EquipPos pos = client->m_item_list[i]->get_equip_pos();
					if (pos == EquipPos::Neck || pos == EquipPos::RightFinger || pos == EquipPos::LeftFinger) continue;

					release_item_handler(client_h, static_cast<short>(i), false);
					m_game->send_notify_msg(0, client_h, Notify::ItemReleased, static_cast<int>(pos), i, 0, 0);
				}

				break;
			}
			}

			hb::server::entity_stream::send_event_to_near_client_type_a(*m_game, client_h, hb::shared::owner_class::Player, Type::NullAction, 0, 0, 0);
			break;
		}
		item_deplete_handler(client_h, item_index, true);

		switch (effect_result) {
		case 1:
			m_game->send_notify_msg(0, client_h, Notify::Hp, 0, 0, 0, 0);
			break;
		case 2:
			m_game->send_notify_msg(0, client_h, Notify::Mp, 0, 0, 0, 0);
			break;
		case 3:
			m_game->send_notify_msg(0, client_h, Notify::Sp, 0, 0, 0, 0);
			break;
		case 4: // Invincible
			m_game->send_notify_msg(0, client_h, Notify::SlateInvincible, 0, 0, 0, 0);
			break;
		case 5: // Mana
			m_game->send_notify_msg(0, client_h, Notify::SlateMana, 0, 0, 0, 0);
			break;
		case 6: // EXP
			m_game->send_notify_msg(0, client_h, Notify::SlateExp, 0, 0, 0, 0);
			break;
		default:
			break;
		}
	}
	else if (ist == item_sub_type::target) {
		if (deplete_dest_type_item_use_effect(client_h, dX, dY, item_index, dest_item_id))
			item_deplete_handler(client_h, item_index, true);
	}
	else if (ist == item_sub_type::ammo) {
		m_game->m_client_list[client_h]->m_arrow_index = get_arrow_item_index(client_h);
	}
	else if (it == item_type::tool && ist == item_sub_type::map) {
		// Permanent-use item (the original DEF_ITEMTYPE_USE_PERM): using it never wears it down
		switch (m_game->m_client_list[client_h]->m_item_list[item_index]->get_item_effect_type()) {
		case ItemEffectType::ShowLocation:
			v1 = m_game->m_client_list[client_h]->m_item_list[item_index]->m_item_effect_value1;
			switch (v1) {
			case 1:
				if (strcmp(m_game->m_client_list[client_h]->m_map_name, "aresden") == 0)
					m_game->send_notify_msg(0, client_h, Notify::ShowMap, v1, 1, 0, 0);
				else if (strcmp(m_game->m_client_list[client_h]->m_map_name, "elvine") == 0)
					m_game->send_notify_msg(0, client_h, Notify::ShowMap, v1, 2, 0, 0);
				else if (strcmp(m_game->m_client_list[client_h]->m_map_name, "middleland") == 0)
					m_game->send_notify_msg(0, client_h, Notify::ShowMap, v1, 3, 0, 0);
				else if (strcmp(m_game->m_client_list[client_h]->m_map_name, "default") == 0)
					m_game->send_notify_msg(0, client_h, Notify::ShowMap, v1, 4, 0, 0);
				else if (strcmp(m_game->m_client_list[client_h]->m_map_name, "huntzone2") == 0)
					m_game->send_notify_msg(0, client_h, Notify::ShowMap, v1, 5, 0, 0);
				else if (strcmp(m_game->m_client_list[client_h]->m_map_name, "huntzone1") == 0)
					m_game->send_notify_msg(0, client_h, Notify::ShowMap, v1, 6, 0, 0);
				else if (strcmp(m_game->m_client_list[client_h]->m_map_name, "huntzone4") == 0)
					m_game->send_notify_msg(0, client_h, Notify::ShowMap, v1, 7, 0, 0);
				else if (strcmp(m_game->m_client_list[client_h]->m_map_name, "huntzone3") == 0)
					m_game->send_notify_msg(0, client_h, Notify::ShowMap, v1, 8, 0, 0);
				else if (strcmp(m_game->m_client_list[client_h]->m_map_name, "arefarm") == 0)
					m_game->send_notify_msg(0, client_h, Notify::ShowMap, v1, 9, 0, 0);
				else if (strcmp(m_game->m_client_list[client_h]->m_map_name, "elvfarm") == 0)
					m_game->send_notify_msg(0, client_h, Notify::ShowMap, v1, 10, 0, 0);
				else m_game->send_notify_msg(0, client_h, Notify::ShowMap, v1, 0, 0, 0);
				break;
			}
			break;
		}
	}
	else if (it == item_type::tool && m_game->m_client_list[client_h]->m_item_list[item_index]->m_durability > 0) {
		// A skill tool needs a valid related skill; a tool without one (-1) has nothing to run here
		const int related_skill = m_game->m_client_list[client_h]->m_item_list[item_index]->m_related_skill;
		if (related_skill < 0 || related_skill >= hb::shared::limits::MaxSkillType ||
			m_game->m_skill_config_list[related_skill] == nullptr) {
			return;
		}

		if ((m_game->m_client_list[client_h]->m_item_list[item_index] == 0) ||
			(m_game->m_client_list[client_h]->m_item_list[item_index]->m_instance.cur_durability <= 0) ||
			(m_game->m_client_list[client_h]->m_skill_using_status[m_game->m_client_list[client_h]->m_item_list[item_index]->m_related_skill])) {
			return;
		}
		else {
			if (m_game->m_client_list[client_h]->m_item_list[item_index]->m_durability != 0) {
				m_game->m_client_list[client_h]->m_item_list[item_index]->m_instance.cur_durability--;
				m_game->send_notify_msg(0, client_h, Notify::CurDurability, item_index, m_game->m_client_list[client_h]->m_item_list[item_index]->m_instance.cur_durability, 0, 0);
				if (m_game->m_client_list[client_h]->m_item_list[item_index]->m_instance.cur_durability <= 0) {
					m_game->send_notify_msg(0, client_h, Notify::ItemDurabilityEnd, to_int(EquipPos::None), item_index, 0, 0);
				}
				else {
					int skill_using_time_id = (int)GameClock::GetTimeMS();

					m_game->m_delay_event_manager->register_delay_event(sdelay::Type::UseItemSkill, m_game->m_client_list[client_h]->m_item_list[item_index]->m_related_skill,
						time + m_game->m_skill_config_list[m_game->m_client_list[client_h]->m_item_list[item_index]->m_related_skill]->m_value_2 * 1000,
						client_h, hb::shared::owner_class::Player, m_game->m_client_list[client_h]->m_map_index, dX, dY,
						m_game->m_client_list[client_h]->m_skill_mastery[m_game->m_client_list[client_h]->m_item_list[item_index]->m_related_skill], skill_using_time_id, 0);

					m_game->m_client_list[client_h]->m_skill_using_status[m_game->m_client_list[client_h]->m_item_list[item_index]->m_related_skill] = true;
					m_game->m_client_list[client_h]->m_skill_using_time_id[m_game->m_client_list[client_h]->m_item_list[item_index]->m_related_skill] = skill_using_time_id; //v1.12
				}
			}
		}
	}
}

bool ItemManager::set_item_to_bank_item(int client_h, CItem* item)
{
	int ret;

	if (m_game->m_client_list[client_h] == 0) return false;
	if (item == 0) return false;
	if (!can_bank_item(client_h)) return false;

	for(int i = 0; i < hb::shared::limits::MaxBankItems; i++)
		if (m_game->m_client_list[client_h]->m_item_in_bank_list[i] == 0) {

			m_game->m_client_list[client_h]->m_item_in_bank_list[i] = item;

			ret = send_item_banked(client_h, i, item, true);
			switch (ret) {
			case sock::Event::QueueFull:
			case sock::Event::SocketError:
			case sock::Event::CriticalError:
			case sock::Event::SocketClosed:
				return true;
			}

			return true;
		}

	return false;
}

int ItemManager::calculate_use_skill_item_effect(int owner_h, char owner_type, char owner_skill, int skill_num, char map_index, int dX, int dY)
{
	CItem* item;
	char  item_name[hb::shared::limits::ItemNameLen];
	short lX, lY;
	int   result, fish;

	switch (owner_type) {
	case hb::shared::owner_class::Player:
		if (m_game->m_client_list[owner_h] == 0) return 0;
		if (m_game->m_client_list[owner_h]->m_map_index != map_index) return 0;
		lX = m_game->m_client_list[owner_h]->m_x;
		lY = m_game->m_client_list[owner_h]->m_y;
		break;

	case hb::shared::owner_class::Npc:
		if (m_game->m_npc_list[owner_h] == 0) return 0;
		if (m_game->m_npc_list[owner_h]->m_map_index != map_index) return 0;
		lX = m_game->m_npc_list[owner_h]->m_x;
		lY = m_game->m_npc_list[owner_h]->m_y;
		break;
	}

	if (owner_skill == 0) return 0;

	result = hb::server::random_util::dice(1, 105);
	if (owner_skill <= result)	return 0;

	if (m_game->m_map_list[map_index]->get_is_water(dX, dY) == false) return 0;

	// Same limit as FishingManager::check_fish (a copy of client_draw_extent in fishing_manager.cpp, keep them equal): a cast further than the client draws catches nothing,
	// not even the ordinary fish, and trains nothing (HH-0450)
	const bool fishing = (m_game->m_skill_config_list[skill_num]->m_type == EffectType::get)
		&& (m_game->m_skill_config_list[skill_num]->m_value_1 == 2);
	if ((owner_type == hb::shared::owner_class::Player) && fishing
		&& ((std::abs(lX - dX) > hb::shared::view::RangeX + 2) || (std::abs(lY - dY) > hb::shared::view::CenterY + 2))) return 0;

	if (owner_type == hb::shared::owner_class::Player)
		m_game->m_skill_manager->calculate_ssn_skill_index(owner_h, skill_num, 1);

	switch (m_game->m_skill_config_list[skill_num]->m_type) {
	case EffectType::Taming:
		m_game->m_skill_manager->taming_handler(owner_h, skill_num, map_index, dX, dY);
		break;

	case EffectType::get:
		std::memset(item_name, 0, sizeof(item_name));
		bool is_fish = false;
		switch (m_game->m_skill_config_list[skill_num]->m_value_1) {
		case 1:
			std::snprintf(item_name, sizeof(item_name), "Meat");
			break;

		case 2:
			if (owner_type == hb::shared::owner_class::Player) {
				fish = m_game->m_fishing_manager->check_fish(owner_h, map_index, dX, dY);
				if (fish == 0) {
					std::snprintf(item_name, sizeof(item_name), "Fish");
					is_fish = true;
				}
			}
			else {
				std::snprintf(item_name, sizeof(item_name), "Fish");
				is_fish = true;
			}
			break;
		}

		if (strlen(item_name) != 0) {

			if (is_fish) {
				m_game->m_fishing_manager->send_fish_success(owner_h);
				m_game->m_client_list[owner_h]->m_exp_stock += hb::server::random_util::dice(1, 2);
			}

			item = new CItem;
			if (item == 0) return 0;
			if (init_item_attr(item, item_name)) {
				m_game->m_map_list[map_index]->set_item(lX, lY, item);

				hb::server::entity_stream::send_ground_item_event(*m_game, CommonEvent::ItemDrop, map_index, lX, lY, item);
			}
		}
		break;
	}

	return 1;
}

void ItemManager::req_sell_item_handler(int client_h, char item_id, int num, uint16_t npc_object_id)
{
	short remain_life;
	int   price;
	double d1, d2, d3;
	bool   neutral;
	uint32_t  swe_type, swe_value, add_price1, add_price2, mul1, mul2;
	CItem* m_pGold;

	if (m_game->m_client_list[client_h] == 0) return;
	if (m_game->m_client_list[client_h]->m_is_init_complete == false) return;
	if ((item_id < 0) || (item_id >= 50)) return;
	if (m_game->m_client_list[client_h]->m_item_list[item_id] == 0) return;
	if (num <= 0) return;
	if (m_game->m_client_list[client_h]->m_item_list[item_id]->m_instance.count < static_cast<uint32_t>(num)) return;
	if (is_offered_in_exchange(client_h, item_id)) return; // offered slots are locked (HH-0272, H4)

	// The buyer is the NPC the client names, of the type the server reads from it (was the client's sell_to_whom).
	const int npc_h = hb::server::packet_guard::find_request_npc(*m_game, client_h, npc_object_id, false, "Sell quote");
	if (npc_h < 0) return;
	const short sell_to_whom = m_game->m_npc_list[npc_h]->m_type;

	if (m_game->m_client_list[client_h]->m_item_list[item_id]->m_id_num == hb::shared::item::ItemId::Gold)
	{
		m_game->send_notify_msg(0, client_h, Notify::CannotSellItem, item_id, 1, 0, m_game->m_client_list[client_h]->m_item_list[item_id]->m_name);
		return;
	}

	hb::server::player_stats::calc_total_weight(*m_game, client_h);

	m_pGold = new CItem;
	init_item_attr(m_pGold, hb::shared::item::ItemId::Gold);

	neutral = false;
	if (memcmp(m_game->m_client_list[client_h]->m_location, "NONE", 4) == 0) neutral = true;
	switch (sell_to_whom) {
	case 15:
	case 24:
		if (m_game->m_client_list[client_h]->m_item_list[item_id]->m_sell_price == 0) {
			m_game->send_notify_msg(0, client_h, Notify::CannotSellItem, item_id, 1, 0, m_game->m_client_list[client_h]->m_item_list[item_id]->m_name);
			break;
		}

		if (m_game->m_client_list[client_h]->m_item_list[item_id]->m_durability > 0) {
			// Equipment with durability: price scaled by remaining durability
			remain_life = m_game->m_client_list[client_h]->m_item_list[item_id]->m_instance.cur_durability;

			if (remain_life == 0) {
				m_game->send_notify_msg(0, client_h, Notify::CannotSellItem, item_id, 2, 0, m_game->m_client_list[client_h]->m_item_list[item_id]->m_name);
				break;
			}

			d1 = (double)remain_life;
			if (m_game->m_client_list[client_h]->m_item_list[item_id]->m_durability != 0)
				d2 = (double)m_game->m_client_list[client_h]->m_item_list[item_id]->m_durability;
			else d2 = 1.0f;
			d3 = (d1 / d2) * 0.5f;
			d2 = (double)m_game->m_client_list[client_h]->m_item_list[item_id]->m_sell_price;
			d3 = d3 * d2;

			price = (int)d3;
			price = price * num;

			add_price1 = 0;
			add_price2 = 0;
			if (m_game->m_client_list[client_h]->m_item_list[item_id]->m_instance.prefix_type != static_cast<uint8_t>(hb::shared::item::AttributePrefixType::None)) {
				swe_type = static_cast<int>(m_game->m_client_list[client_h]->m_item_list[item_id]->m_instance.prefix_type);
				swe_value = m_game->m_client_list[client_h]->m_item_list[item_id]->m_instance.prefix_value;

				switch (swe_type) {
				case 6: mul1 = 2; break;
				case 8: mul1 = 2; break;
				case 5: mul1 = 3; break;
				case 1: mul1 = 4; break;
				case 7: mul1 = 5; break;
				case 2: mul1 = 6; break;
				case 3: mul1 = 15; break;
				case 9: mul1 = 20; break;
				default: mul1 = 1; break;
				}

				d1 = (double)price * mul1;
				switch (swe_value) {
				case 1: d2 = 10.0f; break;
				case 2: d2 = 20.0f; break;
				case 3: d2 = 30.0f; break;
				case 4: d2 = 35.0f; break;
				case 5: d2 = 40.0f; break;
				case 6: d2 = 50.0f; break;
				case 7: d2 = 100.0f; break;
				case 8: d2 = 200.0f; break;
				case 9: d2 = 300.0f; break;
				case 10: d2 = 400.0f; break;
				case 11: d2 = 500.0f; break;
				case 12: d2 = 700.0f; break;
				case 13: d2 = 900.0f; break;
				default: d2 = 0.0f; break;
				}
				d3 = d1 * (d2 / 100.0f);

				add_price1 = (int)(d1 + d3);
			}

			if (m_game->m_client_list[client_h]->m_item_list[item_id]->m_instance.secondary_type != static_cast<uint8_t>(hb::shared::item::SecondaryEffectType::None)) {
				swe_type = static_cast<int>(m_game->m_client_list[client_h]->m_item_list[item_id]->m_instance.secondary_type);
				swe_value = m_game->m_client_list[client_h]->m_item_list[item_id]->m_instance.secondary_value;

				switch (swe_type) {
				case 1:
				case 12: mul2 = 2; break;

				case 2:
				case 3:
				case 4:
				case 5:
				case 6:
				case 7: mul2 = 4; break;

				case 8:
				case 9:
				case 10:
				case 11: mul2 = 6; break;
				}

				d1 = (double)price * mul2;
				switch (swe_value) {
				case 1: d2 = 10.0f; break;
				case 2: d2 = 20.0f; break;
				case 3: d2 = 30.0f; break;
				case 4: d2 = 35.0f; break;
				case 5: d2 = 40.0f; break;
				case 6: d2 = 50.0f; break;
				case 7: d2 = 100.0f; break;
				case 8: d2 = 200.0f; break;
				case 9: d2 = 300.0f; break;
				case 10: d2 = 400.0f; break;
				case 11: d2 = 500.0f; break;
				case 12: d2 = 700.0f; break;
				case 13: d2 = 900.0f; break;
				default: d2 = 0.0f; break;
				}
				d3 = d1 * (d2 / 100.0f);

				add_price2 = (int)(d1 + d3);
			}

			price = price + (add_price1 - (add_price1 / 3)) + (add_price2 - (add_price2 / 3));

			if (neutral) price = price / 2;
			if (price <= 0) price = 1;
			if (price > 1000000) price = 1000000;

			if (m_game->m_client_list[client_h]->m_cur_weight_load + get_item_weight(m_pGold, price) > hb::server::player_stats::calc_max_load(*m_game, client_h)) {
				m_game->send_notify_msg(0, client_h, Notify::CannotSellItem, item_id, 4, 0, m_game->m_client_list[client_h]->m_item_list[item_id]->m_name);
			}
			else m_game->send_notify_msg(0, client_h, Notify::SellItemPrice, item_id, remain_life, price, m_game->m_client_list[client_h]->m_item_list[item_id]->m_name, num);
		}
		else {
			// Non-durability items: flat half-price
			price = m_game->m_client_list[client_h]->m_item_list[item_id]->m_sell_price / 2;
			price = price * num;

			if (neutral) price = price / 2;
			if (price <= 0) price = 1;
			if (price > 1000000) price = 1000000;

			if (m_game->m_client_list[client_h]->m_cur_weight_load + get_item_weight(m_pGold, price) > hb::server::player_stats::calc_max_load(*m_game, client_h)) {
				m_game->send_notify_msg(0, client_h, Notify::CannotSellItem, item_id, 4, 0, m_game->m_client_list[client_h]->m_item_list[item_id]->m_name);
			}
			else m_game->send_notify_msg(0, client_h, Notify::SellItemPrice, item_id, 0, price, m_game->m_client_list[client_h]->m_item_list[item_id]->m_name, num);
		}
		break;

	default:
		break;
	}
	if (m_pGold != 0) delete m_pGold;
}

void ItemManager::req_sell_item_confirm_handler(int client_h, char item_id, int num)
{
	CItem* item_gold;
	short remain_life;
	int   price;
	double d1, d2, d3;
	uint32_t mul1, mul2, swe_type, swe_value, add_price1, add_price2;
	int    erase_req, ret;
	bool   neutral;

	if (m_game->m_client_list[client_h] == 0) return;
	if (m_game->m_client_list[client_h]->m_is_init_complete == false) return;
	if ((item_id < 0) || (item_id >= 50)) return;
	if (m_game->m_client_list[client_h]->m_item_list[item_id] == 0) return;
	if (num <= 0) return;
	if (m_game->m_client_list[client_h]->m_item_list[item_id]->m_instance.count < static_cast<uint32_t>(num)) return;
	if (is_offered_in_exchange(client_h, item_id)) return; // offered slots are locked (HH-0272, H4)

	if (m_game->m_client_list[client_h]->m_item_list[item_id]->m_id_num == hb::shared::item::ItemId::Gold) return;

	if (m_game->m_client_list[client_h]->m_is_processing_allowed == false) return;

	if (m_game->m_client_list[client_h]->m_item_list[item_id]->m_sell_price == 0) return;

	hb::server::player_stats::calc_total_weight(*m_game, client_h);

	neutral = false;
	if (memcmp(m_game->m_client_list[client_h]->m_location, "NONE", 4) == 0) neutral = true;

	price = 0;
	if (m_game->m_client_list[client_h]->m_item_list[item_id]->m_durability > 0) {
		// Equipment with durability: price scaled by remaining durability + attribute bonuses
		remain_life = m_game->m_client_list[client_h]->m_item_list[item_id]->m_instance.cur_durability;

		if (remain_life <= 0) {
			return;
		}
		else {
			d1 = (double)remain_life;
			if (m_game->m_client_list[client_h]->m_item_list[item_id]->m_durability != 0)
				d2 = (double)m_game->m_client_list[client_h]->m_item_list[item_id]->m_durability;
			else d2 = 1.0f;
			d3 = (d1 / d2) * 0.5f;
			d2 = (double)m_game->m_client_list[client_h]->m_item_list[item_id]->m_sell_price;
			d3 = d3 * d2;

			price = (short)d3;
			price = price * num;

			add_price1 = 0;
			add_price2 = 0;
			if (m_game->m_client_list[client_h]->m_item_list[item_id]->m_instance.prefix_type != static_cast<uint8_t>(hb::shared::item::AttributePrefixType::None)) {
				swe_type = static_cast<int>(m_game->m_client_list[client_h]->m_item_list[item_id]->m_instance.prefix_type);
				swe_value = m_game->m_client_list[client_h]->m_item_list[item_id]->m_instance.prefix_value;

				switch (swe_type) {
				case 6: mul1 = 2; break;
				case 8: mul1 = 2; break;
				case 5: mul1 = 3; break;
				case 1: mul1 = 4; break;
				case 7: mul1 = 5; break;
				case 2: mul1 = 6; break;
				case 3: mul1 = 15; break;
				case 9: mul1 = 20; break;
				default: mul1 = 1; break;
				}

				d1 = (double)price * mul1;
				switch (swe_value) {
				case 1: d2 = 10.0f; break;
				case 2: d2 = 20.0f; break;
				case 3: d2 = 30.0f; break;
				case 4: d2 = 35.0f; break;
				case 5: d2 = 40.0f; break;
				case 6: d2 = 50.0f; break;
				case 7: d2 = 100.0f; break;
				case 8: d2 = 200.0f; break;
				case 9: d2 = 300.0f; break;
				case 10: d2 = 400.0f; break;
				case 11: d2 = 500.0f; break;
				case 12: d2 = 700.0f; break;
				case 13: d2 = 900.0f; break;
				default: d2 = 0.0f; break;
				}
				d3 = d1 * (d2 / 100.0f);
				add_price1 = (int)(d1 + d3);
			}

			if (m_game->m_client_list[client_h]->m_item_list[item_id]->m_instance.secondary_type != static_cast<uint8_t>(hb::shared::item::SecondaryEffectType::None)) {
				swe_type = static_cast<int>(m_game->m_client_list[client_h]->m_item_list[item_id]->m_instance.secondary_type);
				swe_value = m_game->m_client_list[client_h]->m_item_list[item_id]->m_instance.secondary_value;

				switch (swe_type) {
				case 1:
				case 12: mul2 = 2; break;

				case 2:
				case 3:
				case 4:
				case 5:
				case 6:
				case 7: mul2 = 4; break;

				case 8:
				case 9:
				case 10:
				case 11: mul2 = 6; break;
				}

				d1 = (double)price * mul2;
				switch (swe_value) {
				case 1: d2 = 10.0f; break;
				case 2: d2 = 20.0f; break;
				case 3: d2 = 30.0f; break;
				case 4: d2 = 35.0f; break;
				case 5: d2 = 40.0f; break;
				case 6: d2 = 50.0f; break;
				case 7: d2 = 100.0f; break;
				case 8: d2 = 200.0f; break;
				case 9: d2 = 300.0f; break;
				case 10: d2 = 400.0f; break;
				case 11: d2 = 500.0f; break;
				case 12: d2 = 700.0f; break;
				case 13: d2 = 900.0f; break;
				default: d2 = 0.0f; break;
				}
				d3 = d1 * (d2 / 100.0f);
				add_price2 = (int)(d1 + d3);
			}

			price = price + (add_price1 - (add_price1 / 3)) + (add_price2 - (add_price2 / 3));

			if (neutral) price = price / 2;
			if (price <= 0) price = 1;
			if (price > 1000000) price = 1000000; // New 06/05/2004

			m_game->send_notify_msg(0, client_h, Notify::ItemSold, item_id, 0, 0, 0);

			item_log(ItemLogAction::Sell, client_h, (int)-1, m_game->m_client_list[client_h]->m_item_list[item_id]);

			if (m_game->m_client_list[client_h]->m_item_list[item_id]->is_stackable()) {
				set_item_count(client_h, item_id, m_game->m_client_list[client_h]->m_item_list[item_id]->m_instance.count - num);
			}
			else item_deplete_handler(client_h, item_id, false);
		}
	}
	else {
		// Non-durability items: flat half-price
		price = m_game->m_client_list[client_h]->m_item_list[item_id]->m_sell_price / 2;
		price = price * num;

		if (neutral) price = price / 2;
		if (price <= 0) price = 1;
		if (price > 1000000) price = 1000000;

		m_game->send_notify_msg(0, client_h, Notify::ItemSold, item_id, 0, 0, 0);

		item_log(ItemLogAction::Sell, client_h, (int)-1, m_game->m_client_list[client_h]->m_item_list[item_id]);

		if (m_game->m_client_list[client_h]->m_item_list[item_id]->is_stackable()) {
			set_item_count(client_h, item_id, m_game->m_client_list[client_h]->m_item_list[item_id]->m_instance.count - num);
		}
		else item_deplete_handler(client_h, item_id, false);
	}

	if (price <= 0) return;

	item_gold = new CItem;
	init_item_attr(item_gold, hb::shared::item::ItemId::Gold);
	item_gold->m_instance.count = price;

	if (add_client_item_list(client_h, item_gold, &erase_req)) {

		ret = send_item_notify_msg(client_h, Notify::ItemObtained, item_gold, 0);
		if (erase_req == 1) delete item_gold;

		hb::server::player_stats::calc_total_weight(*m_game, client_h);

		switch (ret) {
		case sock::Event::QueueFull:
		case sock::Event::SocketError:
		case sock::Event::CriticalError:
		case sock::Event::SocketClosed:
			m_game->delete_client(client_h, true, true);
			break;
		}
	}
	else {
		m_game->m_map_list[m_game->m_client_list[client_h]->m_map_index]->set_item(m_game->m_client_list[client_h]->m_x,
			m_game->m_client_list[client_h]->m_y, item_gold);

		hb::server::entity_stream::send_ground_item_event(*m_game, CommonEvent::ItemDrop, m_game->m_client_list[client_h]->m_map_index,
			m_game->m_client_list[client_h]->m_x, m_game->m_client_list[client_h]->m_y, item_gold);

		hb::server::player_stats::calc_total_weight(*m_game, client_h);

		ret = send_item_notify_msg(client_h, Notify::CannotCarryMoreItem, 0, 0);

		switch (ret) {
		case sock::Event::QueueFull:
		case sock::Event::SocketError:
		case sock::Event::CriticalError:
		case sock::Event::SocketClosed:
			m_game->delete_client(client_h, true, true);
			return;
		}
	}
}

void ItemManager::req_repair_item_handler(int client_h, char item_id, uint16_t npc_object_id)
{
	int32_t remain_life, price;
	double d1, d2, d3;

	if (m_game->m_client_list[client_h] == 0) return;
	if (m_game->m_client_list[client_h]->m_is_init_complete == false) return;
	if ((item_id < 0) || (item_id >= 50)) return;
	if (m_game->m_client_list[client_h]->m_item_list[item_id] == 0) return;

	// The repairer is the NPC the client names, of the type the server reads from it (was the client's repair_whom).
	const int npc_h = hb::server::packet_guard::find_request_npc(*m_game, client_h, npc_object_id, false, "Repair quote");
	if (npc_h < 0) return;
	const short repair_whom = m_game->m_npc_list[npc_h]->m_type;

	if (m_game->m_client_list[client_h]->m_item_list[item_id]->m_durability > 0) {

		if (repair_whom != 24) {
			m_game->send_notify_msg(0, client_h, Notify::CannotRepairItem, item_id, 2, 0, m_game->m_client_list[client_h]->m_item_list[item_id]->m_name);
			return;
		}

		remain_life = m_game->m_client_list[client_h]->m_item_list[item_id]->m_instance.cur_durability;
		if (remain_life == 0) {
			price = static_cast<short>(m_game->m_client_list[client_h]->m_item_list[item_id]->m_sell_price / 2);
		}
		else {
			d1 = (double)remain_life;
			if (m_game->m_client_list[client_h]->m_item_list[item_id]->m_durability != 0)
				d2 = (double)m_game->m_client_list[client_h]->m_item_list[item_id]->m_durability;
			else d2 = 1.0f;
			d3 = (d1 / d2) * 0.5f;
			d2 = (double)m_game->m_client_list[client_h]->m_item_list[item_id]->m_sell_price;
			d3 = d3 * d2;

			price = static_cast<short>((m_game->m_client_list[client_h]->m_item_list[item_id]->m_sell_price / 2) - d3);
		}

		m_game->send_notify_msg(0, client_h, Notify::RepairItemPrice, item_id, remain_life, price, m_game->m_client_list[client_h]->m_item_list[item_id]->m_name);
	}
	else {
		m_game->send_notify_msg(0, client_h, Notify::CannotRepairItem, item_id, 1, 0, m_game->m_client_list[client_h]->m_item_list[item_id]->m_name);
	}
}

void ItemManager::req_repair_item_cofirm_handler(int client_h, char item_id)
{
	int32_t  remain_life, price;
	double   d1, d2, d3;
	uint64_t gold_count;
	int      ret, gold_weight;

	if (m_game->m_client_list[client_h] == 0) return;
	if (m_game->m_client_list[client_h]->m_is_init_complete == false) return;

	if ((item_id < 0) || (item_id >= 50)) return;
	if (m_game->m_client_list[client_h]->m_item_list[item_id] == 0) return;

	if (m_game->m_client_list[client_h]->m_is_processing_allowed == false) return;

	if (m_game->m_client_list[client_h]->m_item_list[item_id]->m_durability > 0) {

		remain_life = m_game->m_client_list[client_h]->m_item_list[item_id]->m_instance.cur_durability;
		if (remain_life == 0) {
			price = static_cast<short>(m_game->m_client_list[client_h]->m_item_list[item_id]->m_sell_price / 2);
		}
		else {
			d1 = (double)abs(remain_life);
			if (m_game->m_client_list[client_h]->m_item_list[item_id]->m_durability != 0)
				d2 = (double)abs(m_game->m_client_list[client_h]->m_item_list[item_id]->m_durability);
			else d2 = 1.0f;
			d3 = (d1 / d2) * 0.5f;
			d2 = (double)m_game->m_client_list[client_h]->m_item_list[item_id]->m_sell_price;
			d3 = d3 * d2;

			price = static_cast<short>((m_game->m_client_list[client_h]->m_item_list[item_id]->m_sell_price / 2) - d3);
		}

		gold_count = get_item_count_by_id(client_h, hb::shared::item::ItemId::Gold);

		if (gold_count < static_cast<uint64_t>(price)) {
			{
				hb::net::PacketNotifyNotEnoughGold pkt{};
				pkt.header.msg_id = MsgId::Notify;
				pkt.header.msg_type = Notify::NotEnoughGold;
				pkt.item_index = static_cast<int8_t>(item_id);
				ret = m_game->m_client_list[client_h]->m_socket->send_msg(reinterpret_cast<char*>(&pkt), sizeof(pkt));
			}
			switch (ret) {
			case sock::Event::QueueFull:
			case sock::Event::SocketError:
			case sock::Event::CriticalError:
			case sock::Event::SocketClosed:
				m_game->delete_client(client_h, true, true);
				return;
			}
			return;
		}
		else {

			m_game->m_client_list[client_h]->m_item_list[item_id]->m_instance.cur_durability = m_game->m_client_list[client_h]->m_item_list[item_id]->m_durability;
			m_game->send_notify_msg(0, client_h, Notify::ItemRepaired, item_id, m_game->m_client_list[client_h]->m_item_list[item_id]->m_instance.cur_durability, 0, 0);

			gold_weight = set_item_count_by_id(client_h, hb::shared::item::ItemId::Gold, gold_count - price);

			hb::server::player_stats::calc_total_weight(*m_game, client_h);

			m_game->m_city_status[m_game->m_client_list[client_h]->m_side].funds += price;
		}
	}
	else {
	}
}

void ItemManager::calc_total_item_effect(int client_h, int equip_item_id, bool notify)
{
	short item_index;
	int arrow_index, prev_sa_type, temp;
	EquipPos equip_pos;
	double v1, v2, v3;
	uint32_t  swe_type, swe_value;

	if (m_game->m_client_list[client_h] == 0) return;

	if ((m_game->m_client_list[client_h]->m_item_equipment_status[to_int(EquipPos::RightHand)] != -1) &&
		(m_game->m_client_list[client_h]->m_item_equipment_status[to_int(EquipPos::TwoHand)] != -1)) {

		if (m_game->m_client_list[client_h]->m_item_list[m_game->m_client_list[client_h]->m_item_equipment_status[to_int(EquipPos::RightHand)]] != 0) {
			m_game->m_client_list[client_h]->m_is_item_equipped[m_game->m_client_list[client_h]->m_item_equipment_status[to_int(EquipPos::RightHand)]] = false;
			m_game->m_client_list[client_h]->m_item_equipment_status[to_int(EquipPos::RightHand)] = -1;
		}
	}

	m_game->m_client_list[client_h]->m_angelic_str = 0; // By Snoopy81
	m_game->m_client_list[client_h]->m_angelic_int = 0; // By Snoopy81
	m_game->m_client_list[client_h]->m_angelic_dex = 0; // By Snoopy81
	m_game->m_client_list[client_h]->m_angelic_mag = 0; // By Snoopy81	
	m_game->m_status_effect_manager->set_angel_flag(client_h, hb::shared::owner_class::Player, 0, 0);

	m_game->m_client_list[client_h]->m_attack_dice_throw_sm = 0;
	m_game->m_client_list[client_h]->m_attack_dice_range_sm = 0;
	m_game->m_client_list[client_h]->m_attack_bonus_sm = 0;

	m_game->m_client_list[client_h]->m_attack_dice_throw_l = 0;
	m_game->m_client_list[client_h]->m_attack_dice_range_l = 0;
	m_game->m_client_list[client_h]->m_attack_bonus_l = 0;

	m_game->m_client_list[client_h]->m_hit_ratio = 0;
	m_game->m_client_list[client_h]->m_defense_ratio = m_game->m_client_list[client_h]->m_dex * 2;
	m_game->m_client_list[client_h]->m_damage_absorption_shield = 0;

	for(int i = 0; i < DEF_MAXITEMEQUIPPOS; i++) {
		m_game->m_client_list[client_h]->m_damage_absorption_armor[i] = 0;
	}

	m_game->m_client_list[client_h]->m_mana_save_ratio = 0;
	m_game->m_client_list[client_h]->m_add_resist_magic = 0;

	m_game->m_client_list[client_h]->m_add_physical_damage = 0;
	m_game->m_client_list[client_h]->m_add_magical_damage = 0;

	m_game->m_client_list[client_h]->m_is_lucky_effect = false;
	m_game->m_client_list[client_h]->m_magic_damage_save_item_index = -1;
	m_game->m_client_list[client_h]->m_side_effect_max_hp_down = 0;

	m_game->m_client_list[client_h]->m_add_abs_air = 0;
	m_game->m_client_list[client_h]->m_add_abs_earth = 0;
	m_game->m_client_list[client_h]->m_add_abs_fire = 0;
	m_game->m_client_list[client_h]->m_add_abs_water = 0;

	m_game->m_client_list[client_h]->m_custom_item_value_attack = 0;
	m_game->m_client_list[client_h]->m_custom_item_value_defense = 0;

	m_game->m_client_list[client_h]->m_min_attack_power_sm = 0;
	m_game->m_client_list[client_h]->m_min_attack_power_l = 0;

	m_game->m_client_list[client_h]->m_max_attack_power_sm = 0;
	m_game->m_client_list[client_h]->m_max_attack_power_l = 0;

	m_game->m_client_list[client_h]->m_special_weapon_effect_type = 0;	// : 0-None 1- 2- 3- 4-
	m_game->m_client_list[client_h]->m_special_weapon_effect_value = 0;

	m_game->m_client_list[client_h]->m_add_hp = m_game->m_client_list[client_h]->m_add_sp = m_game->m_client_list[client_h]->m_add_mp = 0;
	m_game->m_client_list[client_h]->m_add_attack_ratio = m_game->m_client_list[client_h]->m_add_poison_resistance = m_game->m_client_list[client_h]->m_add_defense_ratio = 0;
	m_game->m_client_list[client_h]->m_add_magic_resistance = m_game->m_client_list[client_h]->m_add_abs_physical_defense = m_game->m_client_list[client_h]->m_add_abs_magical_defense = 0;
	m_game->m_client_list[client_h]->m_add_combo_damage = m_game->m_client_list[client_h]->m_add_exp = m_game->m_client_list[client_h]->m_add_gold = 0;

	prev_sa_type = m_game->m_client_list[client_h]->m_special_ability_type;

	m_game->m_client_list[client_h]->m_special_ability_type = 0;
	m_game->m_client_list[client_h]->m_special_ability_last_sec = 0;
	m_game->m_client_list[client_h]->m_special_ability_equip_pos = 0;

	m_game->m_client_list[client_h]->m_add_trans_mana = 0;
	m_game->m_client_list[client_h]->m_add_charge_critical = 0;

	m_game->m_client_list[client_h]->m_alter_item_drop_index = -1;
	for (item_index = 0; item_index < hb::shared::limits::MaxItems; item_index++)
	{
		if (m_game->m_client_list[client_h]->m_item_list[item_index] != 0) {
			switch (m_game->m_client_list[client_h]->m_item_list[item_index]->get_item_effect_type()) {
			case ItemEffectType::AlterItemDrop:
				if (m_game->m_client_list[client_h]->m_item_list[item_index]->m_instance.cur_durability > 0) {
					m_game->m_client_list[client_h]->m_alter_item_drop_index = item_index;
				}
				break;
			}
		}
	}

	for (item_index = 0; item_index < hb::shared::limits::MaxItems; item_index++)
	{
		if ((m_game->m_client_list[client_h]->m_item_list[item_index] != 0) &&
			(m_game->m_client_list[client_h]->m_is_item_equipped[item_index])) {

			equip_pos = m_game->m_client_list[client_h]->m_item_list[item_index]->get_equip_pos();

			switch (m_game->m_client_list[client_h]->m_item_list[item_index]->get_item_effect_type()) {

			case ItemEffectType::MagicDamageSave:
				m_game->m_client_list[client_h]->m_magic_damage_save_item_index = item_index;
				break;

			case ItemEffectType::AttackSpecAbility:
			case ItemEffectType::AttackDefense:
			case ItemEffectType::AttackManaSave:
			case ItemEffectType::AttackMaxHPDown:
			case ItemEffectType::Attack:
				m_game->m_client_list[client_h]->m_attack_dice_throw_sm = m_game->m_client_list[client_h]->m_item_list[item_index]->m_item_effect_value1;
				m_game->m_client_list[client_h]->m_attack_dice_range_sm = m_game->m_client_list[client_h]->m_item_list[item_index]->m_item_effect_value2;
				m_game->m_client_list[client_h]->m_attack_bonus_sm = m_game->m_client_list[client_h]->m_item_list[item_index]->m_item_effect_value3;
				m_game->m_client_list[client_h]->m_attack_dice_throw_l = m_game->m_client_list[client_h]->m_item_list[item_index]->m_item_effect_value4;
				m_game->m_client_list[client_h]->m_attack_dice_range_l = m_game->m_client_list[client_h]->m_item_list[item_index]->m_item_effect_value5;
				m_game->m_client_list[client_h]->m_attack_bonus_l = m_game->m_client_list[client_h]->m_item_list[item_index]->m_item_effect_value6;

				temp = m_game->m_client_list[client_h]->m_item_list[item_index]->m_instance.enchant_bonus;

				m_game->m_client_list[client_h]->m_add_physical_damage += temp;
				m_game->m_client_list[client_h]->m_add_magical_damage += temp;

				m_game->m_client_list[client_h]->m_hit_ratio += m_game->m_client_list[client_h]->m_skill_mastery[m_game->m_client_list[client_h]->m_item_list[item_index]->m_related_skill];

				m_game->m_client_list[client_h]->m_using_weapon_skill = m_game->m_client_list[client_h]->m_item_list[item_index]->m_related_skill;

				if (m_game->m_client_list[client_h]->m_item_list[item_index]->m_instance.custom_made) {
					m_game->m_client_list[client_h]->m_custom_item_value_attack += m_game->m_client_list[client_h]->m_item_list[item_index]->m_instance.special_effect_value2;
					if (m_game->m_client_list[client_h]->m_custom_item_value_attack > 100)
						m_game->m_client_list[client_h]->m_custom_item_value_attack = 100;

					if (m_game->m_client_list[client_h]->m_custom_item_value_attack < -100)
						m_game->m_client_list[client_h]->m_custom_item_value_attack = -100;

					if (m_game->m_client_list[client_h]->m_custom_item_value_attack > 0) {
						v2 = (double)m_game->m_client_list[client_h]->m_custom_item_value_attack;
						v1 = (v2 / 100.0f) * (5.0f);
						m_game->m_client_list[client_h]->m_min_attack_power_sm = m_game->m_client_list[client_h]->m_attack_dice_throw_sm +
							m_game->m_client_list[client_h]->m_attack_bonus_sm + (int)v1;

						m_game->m_client_list[client_h]->m_min_attack_power_l = m_game->m_client_list[client_h]->m_attack_dice_throw_l +
							m_game->m_client_list[client_h]->m_attack_bonus_l + (int)v1;

						if (m_game->m_client_list[client_h]->m_min_attack_power_sm < 1) m_game->m_client_list[client_h]->m_min_attack_power_sm = 1;
						if (m_game->m_client_list[client_h]->m_min_attack_power_l < 1)  m_game->m_client_list[client_h]->m_min_attack_power_l = 1;

						if (m_game->m_client_list[client_h]->m_min_attack_power_sm > (m_game->m_client_list[client_h]->m_attack_dice_throw_sm * m_game->m_client_list[client_h]->m_attack_dice_range_sm + m_game->m_client_list[client_h]->m_attack_bonus_sm))
							m_game->m_client_list[client_h]->m_min_attack_power_sm = (m_game->m_client_list[client_h]->m_attack_dice_throw_sm * m_game->m_client_list[client_h]->m_attack_dice_range_sm + m_game->m_client_list[client_h]->m_attack_bonus_sm);

						if (m_game->m_client_list[client_h]->m_min_attack_power_l > (m_game->m_client_list[client_h]->m_attack_dice_throw_l * m_game->m_client_list[client_h]->m_attack_dice_range_l + m_game->m_client_list[client_h]->m_attack_bonus_l))
							m_game->m_client_list[client_h]->m_min_attack_power_l = (m_game->m_client_list[client_h]->m_attack_dice_throw_l * m_game->m_client_list[client_h]->m_attack_dice_range_l + m_game->m_client_list[client_h]->m_attack_bonus_l);

					}
					else if (m_game->m_client_list[client_h]->m_custom_item_value_attack < 0) {
						v2 = (double)m_game->m_client_list[client_h]->m_custom_item_value_attack;
						v1 = (v2 / 100.0f) * (5.0f);
						m_game->m_client_list[client_h]->m_max_attack_power_sm = m_game->m_client_list[client_h]->m_attack_dice_throw_sm * m_game->m_client_list[client_h]->m_attack_dice_range_sm
							+ m_game->m_client_list[client_h]->m_attack_bonus_sm + (int)v1;

						m_game->m_client_list[client_h]->m_max_attack_power_l = m_game->m_client_list[client_h]->m_attack_dice_throw_l * m_game->m_client_list[client_h]->m_attack_dice_range_l
							+ m_game->m_client_list[client_h]->m_attack_bonus_l + (int)v1;

						if (m_game->m_client_list[client_h]->m_max_attack_power_sm < 1) m_game->m_client_list[client_h]->m_max_attack_power_sm = 1;
						if (m_game->m_client_list[client_h]->m_max_attack_power_l < 1)  m_game->m_client_list[client_h]->m_max_attack_power_l = 1;

						if (m_game->m_client_list[client_h]->m_max_attack_power_sm < (m_game->m_client_list[client_h]->m_attack_dice_throw_sm * m_game->m_client_list[client_h]->m_attack_dice_range_sm + m_game->m_client_list[client_h]->m_attack_bonus_sm))
							m_game->m_client_list[client_h]->m_max_attack_power_sm = (m_game->m_client_list[client_h]->m_attack_dice_throw_sm * m_game->m_client_list[client_h]->m_attack_dice_range_sm + m_game->m_client_list[client_h]->m_attack_bonus_sm);

						if (m_game->m_client_list[client_h]->m_max_attack_power_l < (m_game->m_client_list[client_h]->m_attack_dice_throw_l * m_game->m_client_list[client_h]->m_attack_dice_range_l + m_game->m_client_list[client_h]->m_attack_bonus_l))
							m_game->m_client_list[client_h]->m_max_attack_power_l = (m_game->m_client_list[client_h]->m_attack_dice_throw_l * m_game->m_client_list[client_h]->m_attack_dice_range_l + m_game->m_client_list[client_h]->m_attack_bonus_l);

					}
				}

				if (m_game->m_client_list[client_h]->m_item_list[item_index]->m_instance.prefix_type != static_cast<uint8_t>(hb::shared::item::AttributePrefixType::None)) {
					swe_type = static_cast<int>(m_game->m_client_list[client_h]->m_item_list[item_index]->m_instance.prefix_type);
					swe_value = m_game->m_client_list[client_h]->m_item_list[item_index]->m_instance.prefix_value;

					m_game->m_client_list[client_h]->m_special_weapon_effect_type = (int)swe_type;
					m_game->m_client_list[client_h]->m_special_weapon_effect_value = (int)swe_value;

					switch (swe_type) {
					case 7:
						m_game->m_client_list[client_h]->m_attack_bonus_sm += (int)swe_value * m_game->m_prefix_multiplier[7];
						m_game->m_client_list[client_h]->m_attack_bonus_l += (int)swe_value * m_game->m_prefix_multiplier[7];
						break;

					case 9:
						m_game->m_client_list[client_h]->m_attack_bonus_sm += (int)swe_value * m_game->m_prefix_multiplier[9];
						m_game->m_client_list[client_h]->m_attack_bonus_l += (int)swe_value * m_game->m_prefix_multiplier[9];
						break;
					}
				}

				if (m_game->m_client_list[client_h]->m_item_list[item_index]->m_instance.secondary_type != static_cast<uint8_t>(hb::shared::item::SecondaryEffectType::None)) {
					swe_type = static_cast<int>(m_game->m_client_list[client_h]->m_item_list[item_index]->m_instance.secondary_type);
					swe_value = m_game->m_client_list[client_h]->m_item_list[item_index]->m_instance.secondary_value;


					switch (swe_type) {
					case 0:  break;
					case 1:  m_game->m_client_list[client_h]->m_add_poison_resistance += (int)swe_value * m_game->m_secondary_multiplier[1]; break;
					case 2:  m_game->m_client_list[client_h]->m_add_attack_ratio += (int)swe_value * m_game->m_secondary_multiplier[2]; break;
					case 3:  m_game->m_client_list[client_h]->m_add_defense_ratio += (int)swe_value * m_game->m_secondary_multiplier[3]; break;
					case 4:  m_game->m_client_list[client_h]->m_add_hp += (int)swe_value * m_game->m_secondary_multiplier[4]; break;
					case 5:  m_game->m_client_list[client_h]->m_add_sp += (int)swe_value * m_game->m_secondary_multiplier[5]; break;
					case 6:  m_game->m_client_list[client_h]->m_add_mp += (int)swe_value * m_game->m_secondary_multiplier[6]; break;
					case 7:  m_game->m_client_list[client_h]->m_add_magic_resistance += (int)swe_value * m_game->m_secondary_multiplier[7]; break;
					case 8:  m_game->m_client_list[client_h]->m_damage_absorption_armor[m_game->m_client_list[client_h]->m_item_list[item_index]->m_equip_pos] += (int)swe_value * m_game->m_secondary_multiplier[8]; break;
					case 9:  m_game->m_client_list[client_h]->m_add_abs_magical_defense += (int)swe_value * m_game->m_secondary_multiplier[9]; break;
					case 10: m_game->m_client_list[client_h]->m_add_combo_damage += (int)swe_value * m_game->m_secondary_multiplier[10]; break;
					case 11: m_game->m_client_list[client_h]->m_add_exp += (int)swe_value * m_game->m_secondary_multiplier[11]; break;
					case 12: m_game->m_client_list[client_h]->m_add_gold += (int)swe_value * m_game->m_secondary_multiplier[12]; break;
					}

					switch (swe_type) {
					case 9: if (m_game->m_client_list[client_h]->m_add_abs_magical_defense > 80) m_game->m_client_list[client_h]->m_add_abs_magical_defense = 80; break;
					}
				}

				switch (m_game->m_client_list[client_h]->m_item_list[item_index]->get_item_effect_type()) {
				case ItemEffectType::AttackMaxHPDown:
					m_game->m_client_list[client_h]->m_side_effect_max_hp_down = m_game->m_client_list[client_h]->m_item_list[item_index]->m_special_effect;
					break;

				case ItemEffectType::AttackManaSave:
					m_game->m_client_list[client_h]->m_mana_save_ratio += m_game->m_client_list[client_h]->m_item_list[item_index]->m_item_effect_value4;
					if (m_game->m_client_list[client_h]->m_mana_save_ratio > 80) m_game->m_client_list[client_h]->m_mana_save_ratio = 80;
					break;

				case ItemEffectType::AttackDefense:
					m_game->m_client_list[client_h]->m_damage_absorption_armor[to_int(EquipPos::Body)] += m_game->m_client_list[client_h]->m_item_list[item_index]->m_special_effect;
					break;

				case ItemEffectType::AttackSpecAbility:
					m_game->m_client_list[client_h]->m_special_ability_type = m_game->m_client_list[client_h]->m_item_list[item_index]->m_special_effect;
					m_game->m_client_list[client_h]->m_special_ability_last_sec = m_game->m_client_list[client_h]->m_item_list[item_index]->m_special_effect_value1;
					m_game->m_client_list[client_h]->m_special_ability_equip_pos = to_int(equip_pos);

					if ((notify) && (equip_item_id == (int)item_index))
						m_game->send_notify_msg(0, client_h, Notify::SpecialAbilityStatus, 2, m_game->m_client_list[client_h]->m_special_ability_type, m_game->m_client_list[client_h]->m_special_ability_time, 0);
					break;
				}
				break;

			case ItemEffectType::add_effect:
				switch (m_game->m_client_list[client_h]->m_item_list[item_index]->m_item_effect_value1) {
				case 1:
					m_game->m_client_list[client_h]->m_add_resist_magic += m_game->m_client_list[client_h]->m_item_list[item_index]->m_item_effect_value2;
					break;

				case 2:
					m_game->m_client_list[client_h]->m_mana_save_ratio += m_game->m_client_list[client_h]->m_item_list[item_index]->m_item_effect_value2;
					if (m_game->m_client_list[client_h]->m_mana_save_ratio > 80) m_game->m_client_list[client_h]->m_mana_save_ratio = 80;
					break;

				case 3:
					m_game->m_client_list[client_h]->m_add_physical_damage += m_game->m_client_list[client_h]->m_item_list[item_index]->m_item_effect_value2;
					break;

				case 4:
					m_game->m_client_list[client_h]->m_defense_ratio += m_game->m_client_list[client_h]->m_item_list[item_index]->m_item_effect_value2;
					break;

				case 5:
					if (m_game->m_client_list[client_h]->m_item_list[item_index]->m_item_effect_value2 != 0)
						m_game->m_client_list[client_h]->m_is_lucky_effect = true;
					else m_game->m_client_list[client_h]->m_is_lucky_effect = false;
					break;

				case 6:
					m_game->m_client_list[client_h]->m_add_magical_damage += m_game->m_client_list[client_h]->m_item_list[item_index]->m_item_effect_value2;
					break;

				case 7:
					m_game->m_client_list[client_h]->m_add_abs_air += m_game->m_client_list[client_h]->m_item_list[item_index]->m_item_effect_value2;
					break;

				case 8:
					m_game->m_client_list[client_h]->m_add_abs_earth += m_game->m_client_list[client_h]->m_item_list[item_index]->m_item_effect_value2;
					break;

				case 9:
					m_game->m_client_list[client_h]->m_add_abs_fire += m_game->m_client_list[client_h]->m_item_list[item_index]->m_item_effect_value2;
					break;

				case 10:
					m_game->m_client_list[client_h]->m_add_abs_water += m_game->m_client_list[client_h]->m_item_list[item_index]->m_item_effect_value2;
					break;

				case 11:
					m_game->m_client_list[client_h]->m_add_poison_resistance += m_game->m_client_list[client_h]->m_item_list[item_index]->m_item_effect_value2;
					break;

				case 12:
					m_game->m_client_list[client_h]->m_hit_ratio += m_game->m_client_list[client_h]->m_item_list[item_index]->m_item_effect_value2;
					break;

				case 13: // Magic Ruby		Characters Hp recovery rate(% applied) added by the purity formula.
					m_game->m_client_list[client_h]->m_add_hp += (m_game->m_client_list[client_h]->m_item_list[item_index]->m_instance.special_effect_value2 / 5);
					break;

				case 14: // Magic Diamond	Attack probability(physical&magic) added by the purity formula.
					m_game->m_client_list[client_h]->m_add_attack_ratio += (m_game->m_client_list[client_h]->m_item_list[item_index]->m_instance.special_effect_value2 / 5);
					break;

				case 15: // Magic Emerald	Magical damage decreased(% applied) by the purity formula.	
					m_game->m_client_list[client_h]->m_add_abs_magical_defense += (m_game->m_client_list[client_h]->m_item_list[item_index]->m_instance.special_effect_value2 / 10);
					if (m_game->m_client_list[client_h]->m_add_abs_magical_defense > 80) m_game->m_client_list[client_h]->m_add_abs_magical_defense = 80;
					break;

				case 30: // Magic Sapphire	Phisical damage decreased(% applied) by the purity formula.	
					temp = (m_game->m_client_list[client_h]->m_item_list[item_index]->m_instance.special_effect_value2 / 10);
					m_game->m_client_list[client_h]->m_damage_absorption_armor[to_int(EquipPos::Head)] += temp;
					m_game->m_client_list[client_h]->m_damage_absorption_armor[to_int(EquipPos::Body)] += temp;
					m_game->m_client_list[client_h]->m_damage_absorption_armor[to_int(EquipPos::Arms)] += temp;
					m_game->m_client_list[client_h]->m_damage_absorption_armor[to_int(EquipPos::Leggings)] += temp;
					break;

					// Functions rates confirm.
					// Magic Diamond: Completion rate / 5 = Functions rate. ? Maximum 20. (not%)
					// Magic Ruby: Completion rate / 5 = Functions rate.(%) ? Maximum 20%.
					// Magic Emerald: Completion rate / 10 = Functions rate.(%) ? Maximum 10%.
					// Magic Sapphire: Completion rate / 10 = Functions rate.(%) ? Maximum 10%.

				case 16: // Angel STR//AngelicPendant(STR)
					temp = m_game->m_client_list[client_h]->m_item_list[item_index]->m_instance.enchant_bonus;
					m_game->m_client_list[client_h]->m_angelic_str = temp + 1;
					m_game->m_status_effect_manager->set_angel_flag(client_h, hb::shared::owner_class::Player, 1, temp);
					m_game->send_notify_msg(0, client_h, Notify::SettingSuccess, 0, 0, 0, 0);
					break;
				case 17: // Angel DEX //AngelicPendant(DEX)
					temp = m_game->m_client_list[client_h]->m_item_list[item_index]->m_instance.enchant_bonus;
					m_game->m_client_list[client_h]->m_angelic_dex = temp + 1;
					m_game->m_status_effect_manager->set_angel_flag(client_h, hb::shared::owner_class::Player, 2, temp);
					m_game->send_notify_msg(0, client_h, Notify::SettingSuccess, 0, 0, 0, 0);
					break;
				case 18: // Angel INT//AngelicPendant(INT)
					temp = m_game->m_client_list[client_h]->m_item_list[item_index]->m_instance.enchant_bonus;
					m_game->m_client_list[client_h]->m_angelic_int = temp + 1;
					m_game->m_status_effect_manager->set_angel_flag(client_h, hb::shared::owner_class::Player, 3, temp);
					m_game->send_notify_msg(0, client_h, Notify::SettingSuccess, 0, 0, 0, 0);
					break;
				case 19: // Angel MAG//AngelicPendant(MAG)
					temp = m_game->m_client_list[client_h]->m_item_list[item_index]->m_instance.enchant_bonus;
					m_game->m_client_list[client_h]->m_angelic_mag = temp + 1;
					m_game->m_status_effect_manager->set_angel_flag(client_h, hb::shared::owner_class::Player, 4, temp);
					m_game->send_notify_msg(0, client_h, Notify::SettingSuccess, 0, 0, 0, 0);
					break;

				}
				break;

			case ItemEffectType::AttackArrow:
				if ((m_game->m_client_list[client_h]->m_arrow_index != -1) &&
					(m_game->m_client_list[client_h]->m_item_list[m_game->m_client_list[client_h]->m_arrow_index] == 0)) {
					m_game->m_client_list[client_h]->m_arrow_index = get_arrow_item_index(client_h);
				}
				else if (m_game->m_client_list[client_h]->m_arrow_index == -1)
					m_game->m_client_list[client_h]->m_arrow_index = get_arrow_item_index(client_h);

				if (m_game->m_client_list[client_h]->m_arrow_index == -1) {
					m_game->m_client_list[client_h]->m_attack_dice_throw_sm = 0;
					m_game->m_client_list[client_h]->m_attack_dice_range_sm = 0;
					m_game->m_client_list[client_h]->m_attack_bonus_sm = 0;
					m_game->m_client_list[client_h]->m_attack_dice_throw_l = 0;
					m_game->m_client_list[client_h]->m_attack_dice_range_l = 0;
					m_game->m_client_list[client_h]->m_attack_bonus_l = 0;
				}
				else {
					arrow_index = m_game->m_client_list[client_h]->m_arrow_index;
					m_game->m_client_list[client_h]->m_attack_dice_throw_sm = m_game->m_client_list[client_h]->m_item_list[item_index]->m_item_effect_value1;
					m_game->m_client_list[client_h]->m_attack_dice_range_sm = m_game->m_client_list[client_h]->m_item_list[item_index]->m_item_effect_value2;
					m_game->m_client_list[client_h]->m_attack_bonus_sm = m_game->m_client_list[client_h]->m_item_list[item_index]->m_item_effect_value3;
					m_game->m_client_list[client_h]->m_attack_dice_throw_l = m_game->m_client_list[client_h]->m_item_list[item_index]->m_item_effect_value4;
					m_game->m_client_list[client_h]->m_attack_dice_range_l = m_game->m_client_list[client_h]->m_item_list[item_index]->m_item_effect_value5;
					m_game->m_client_list[client_h]->m_attack_bonus_l = m_game->m_client_list[client_h]->m_item_list[item_index]->m_item_effect_value6;
				}

				m_game->m_client_list[client_h]->m_hit_ratio += m_game->m_client_list[client_h]->m_skill_mastery[m_game->m_client_list[client_h]->m_item_list[item_index]->m_related_skill];

				// Of the prefixes 3.82 gives a bow, only poison is ruled (d-104). The hit itself poisons
				// (CombatManager::attack_landed_bonuses), and a poison arrow's own level gives way to the prefix.
				if (m_game->m_client_list[client_h]->m_item_list[item_index]->m_instance.prefix_type == static_cast<uint8_t>(AttributePrefixType::Poisoning)) {
					m_game->m_client_list[client_h]->m_special_weapon_effect_type = static_cast<int>(AttributePrefixType::Poisoning);
					m_game->m_client_list[client_h]->m_special_weapon_effect_value = m_game->m_client_list[client_h]->m_item_list[item_index]->m_instance.prefix_value;
				}
				break;

			case ItemEffectType::DefenseSpecAbility:
			case ItemEffectType::Defense:
				m_game->m_client_list[client_h]->m_defense_ratio += m_game->m_client_list[client_h]->m_item_list[item_index]->m_item_effect_value1;

				if (m_game->m_client_list[client_h]->m_item_list[item_index]->m_instance.custom_made) {
					m_game->m_client_list[client_h]->m_custom_item_value_defense += m_game->m_client_list[client_h]->m_item_list[item_index]->m_instance.special_effect_value2;

					v2 = (double)m_game->m_client_list[client_h]->m_item_list[item_index]->m_instance.special_effect_value2;
					v3 = (double)m_game->m_client_list[client_h]->m_item_list[item_index]->m_item_effect_value1;
					v1 = (double)(v2 / 100.0f) * v3;

					v1 = v1 / 2.0f;
					m_game->m_client_list[client_h]->m_defense_ratio += (int)v1;
					if (m_game->m_client_list[client_h]->m_defense_ratio <= 0) m_game->m_client_list[client_h]->m_defense_ratio = 1;

				}

				if (m_game->m_client_list[client_h]->m_item_list[item_index]->m_instance.prefix_type != static_cast<uint8_t>(hb::shared::item::AttributePrefixType::None)) {
					swe_type = static_cast<int>(m_game->m_client_list[client_h]->m_item_list[item_index]->m_instance.prefix_type);
					swe_value = m_game->m_client_list[client_h]->m_item_list[item_index]->m_instance.prefix_value;


					switch (swe_type) {
					case 7:
						m_game->m_client_list[client_h]->m_attack_bonus_sm += (int)swe_value * m_game->m_prefix_multiplier[7];
						m_game->m_client_list[client_h]->m_attack_bonus_l += (int)swe_value * m_game->m_prefix_multiplier[7];
						break;

					case 9:
						m_game->m_client_list[client_h]->m_attack_bonus_sm += (int)swe_value * m_game->m_prefix_multiplier[9];
						m_game->m_client_list[client_h]->m_attack_bonus_l += (int)swe_value * m_game->m_prefix_multiplier[9];
						break;

					case 11:
						m_game->m_client_list[client_h]->m_add_trans_mana += (int)swe_value * m_game->m_prefix_multiplier[11];
						if (m_game->m_client_list[client_h]->m_add_trans_mana > 13) m_game->m_client_list[client_h]->m_add_trans_mana = 13;
						break;

					case 12:
						m_game->m_client_list[client_h]->m_add_charge_critical += (int)swe_value * m_game->m_prefix_multiplier[12];
						if (m_game->m_client_list[client_h]->m_add_charge_critical > 20) m_game->m_client_list[client_h]->m_add_charge_critical = 20;
						break;
					}
				}

				if (m_game->m_client_list[client_h]->m_item_list[item_index]->m_instance.secondary_type != static_cast<uint8_t>(hb::shared::item::SecondaryEffectType::None)) {
					swe_type = static_cast<int>(m_game->m_client_list[client_h]->m_item_list[item_index]->m_instance.secondary_type);
					swe_value = m_game->m_client_list[client_h]->m_item_list[item_index]->m_instance.secondary_value;


					switch (swe_type) {
					case 0:  break;
					case 1:  m_game->m_client_list[client_h]->m_add_poison_resistance += (int)swe_value * m_game->m_secondary_multiplier[1]; break;
					case 2:  m_game->m_client_list[client_h]->m_add_attack_ratio += (int)swe_value * m_game->m_secondary_multiplier[2]; break;
					case 3:  m_game->m_client_list[client_h]->m_add_defense_ratio += (int)swe_value * m_game->m_secondary_multiplier[3]; break;
					case 4:  m_game->m_client_list[client_h]->m_add_hp += (int)swe_value * m_game->m_secondary_multiplier[4]; break;
					case 5:  m_game->m_client_list[client_h]->m_add_sp += (int)swe_value * m_game->m_secondary_multiplier[5]; break;
					case 6:  m_game->m_client_list[client_h]->m_add_mp += (int)swe_value * m_game->m_secondary_multiplier[6]; break;
					case 7:  m_game->m_client_list[client_h]->m_add_magic_resistance += (int)swe_value * m_game->m_secondary_multiplier[7]; break;
					case 8:  m_game->m_client_list[client_h]->m_damage_absorption_armor[m_game->m_client_list[client_h]->m_item_list[item_index]->m_equip_pos] += (int)swe_value * m_game->m_secondary_multiplier[8]; break;
					case 9:  m_game->m_client_list[client_h]->m_add_abs_magical_defense += (int)swe_value * m_game->m_secondary_multiplier[9]; break;
					case 10: m_game->m_client_list[client_h]->m_add_combo_damage += (int)swe_value * m_game->m_secondary_multiplier[10]; break;
					case 11: m_game->m_client_list[client_h]->m_add_exp += (int)swe_value * m_game->m_secondary_multiplier[11]; break;
					case 12: m_game->m_client_list[client_h]->m_add_gold += (int)swe_value * m_game->m_secondary_multiplier[12]; break;
					}

					switch (swe_type) {
					case 9: if (m_game->m_client_list[client_h]->m_add_abs_magical_defense > 80) m_game->m_client_list[client_h]->m_add_abs_magical_defense = 80; break;
					}
				}

				switch (equip_pos) {
				case EquipPos::LeftHand:
					m_game->m_client_list[client_h]->m_damage_absorption_shield = (m_game->m_client_list[client_h]->m_item_list[item_index]->m_item_effect_value1) - (m_game->m_client_list[client_h]->m_item_list[item_index]->m_item_effect_value1) / 3;
					break;
				default:
					m_game->m_client_list[client_h]->m_damage_absorption_armor[m_game->m_client_list[client_h]->m_item_list[item_index]->m_equip_pos] += (m_game->m_client_list[client_h]->m_item_list[item_index]->m_item_effect_value2);
					break;
				}

				switch (m_game->m_client_list[client_h]->m_item_list[item_index]->get_item_effect_type()) {
				case ItemEffectType::DefenseSpecAbility:
					m_game->m_client_list[client_h]->m_special_ability_type = m_game->m_client_list[client_h]->m_item_list[item_index]->m_special_effect;
					m_game->m_client_list[client_h]->m_special_ability_last_sec = m_game->m_client_list[client_h]->m_item_list[item_index]->m_special_effect_value1;
					m_game->m_client_list[client_h]->m_special_ability_equip_pos = to_int(equip_pos);

					if ((notify) && (equip_item_id == (int)item_index))
						m_game->send_notify_msg(0, client_h, Notify::SpecialAbilityStatus, 2, m_game->m_client_list[client_h]->m_special_ability_type, m_game->m_client_list[client_h]->m_special_ability_time, 0);
					break;
				}
				break;
			}
		}
	}

	m_game->m_client_list[client_h]->m_defense_ratio += m_game->m_client_list[client_h]->m_angelic_dex * 2;
	health::limit_to(*m_game, health::player(client_h), hb::server::player_stats::get_max_hp(*m_game, client_h));
	if (m_game->m_client_list[client_h]->m_mp > hb::server::player_stats::get_max_mp(*m_game, client_h)) m_game->m_client_list[client_h]->m_mp = hb::server::player_stats::get_max_mp(*m_game, client_h);
	if (m_game->m_client_list[client_h]->m_sp > hb::server::player_stats::get_max_sp(*m_game, client_h)) m_game->m_client_list[client_h]->m_sp = hb::server::player_stats::get_max_sp(*m_game, client_h);
	m_game->send_notify_msg(0, client_h, Notify::Sp, 0, 0, 0, 0);

	if ((prev_sa_type != 0) && (m_game->m_client_list[client_h]->m_special_ability_type == 0) && (notify)) {
		m_game->send_notify_msg(0, client_h, Notify::SpecialAbilityStatus, 4, 0, 0, 0);
		if (m_game->m_client_list[client_h]->m_is_special_ability_enabled) {
			m_game->m_client_list[client_h]->m_is_special_ability_enabled = false;
			m_game->m_client_list[client_h]->m_special_ability_time = SpecialAbilityTimeSec;
			m_game->m_client_list[client_h]->m_appearance.effect_type = 0;
			hb::server::entity_stream::send_event_to_near_client_type_a(*m_game, client_h, hb::shared::owner_class::Player, Type::NullAction, 0, 0, 0);
		}
	}

	if ((prev_sa_type != 0) && (m_game->m_client_list[client_h]->m_special_ability_type != 0) &&
		(prev_sa_type != m_game->m_client_list[client_h]->m_special_ability_type) && (notify)) {
		if (m_game->m_client_list[client_h]->m_is_special_ability_enabled) {
			m_game->send_notify_msg(0, client_h , Notify::SpecialAbilityStatus, 3, 0, 0, 0);
			m_game->m_client_list[client_h]->m_is_special_ability_enabled = false;
			m_game->m_client_list[client_h]->m_special_ability_time = SpecialAbilityTimeSec;
			m_game->m_client_list[client_h]->m_appearance.effect_type = 0;
			hb::server::entity_stream::send_event_to_near_client_type_a(*m_game, client_h, hb::shared::owner_class::Player, Type::NullAction, 0, 0, 0);
		}
	}
}

bool ItemManager::deplete_dest_type_item_use_effect(int client_h, int dX, int dY, short item_index, short dest_item_id)
{
	int ret;

	if (m_game->m_client_list[client_h] == 0) return false;
	if ((item_index < 0) || (item_index >= hb::shared::limits::MaxItems)) return false;
	if (m_game->m_client_list[client_h]->m_item_list[item_index] == 0) return false;

	switch (m_game->m_client_list[client_h]->m_item_list[item_index]->get_item_effect_type()) {
	case ItemEffectType::OccupyFlag:
		ret = m_game->m_war_manager->set_occupy_flag(m_game->m_client_list[client_h]->m_map_index, dX, dY,
			m_game->m_client_list[client_h]->m_item_list[item_index]->m_item_effect_value1,
			0, client_h);
		if (ret) {
			hb::server::player_progression::get_exp(*m_game, client_h, (hb::server::random_util::dice(m_game->m_client_list[client_h]->m_level, 10)));
		}
		else {
			m_game->send_notify_msg(0, client_h, Notify::NotFlagSpot, 0, 0, 0, 0);
		}
		return ret;

	case ItemEffectType::ConstructionKit:
		ret = m_game->m_war_manager->set_construction_kit(m_game->m_client_list[client_h]->m_map_index, dX, dY,
			m_game->m_client_list[client_h]->m_item_list[item_index]->m_item_effect_value1,
			m_game->m_client_list[client_h]->m_item_list[item_index]->m_item_effect_value2,
			client_h);
		if (ret) {
		}
		else {
		}
		return ret;

	case ItemEffectType::Dye:
		if ((dest_item_id >= 0) && (dest_item_id < hb::shared::limits::MaxItems)) {
			if (m_game->m_client_list[client_h]->m_item_list[dest_item_id] != 0) {
				auto* dest = m_game->m_client_list[client_h]->m_item_list[dest_item_id];
				bool is_dye_removal = (m_game->m_client_list[client_h]->m_item_list[item_index]->m_item_effect_value1 == 0);
				if (dest->m_is_dyeable != 0
					&& (is_dye_removal || dest->m_armor_class == armor_class::clothing))
				{
					dest->m_instance.item_color =
						static_cast<char>(m_game->m_client_list[client_h]->m_item_list[item_index]->m_item_effect_value1);
					m_game->send_notify_msg(0, client_h, Notify::ItemColorChange, dest_item_id, dest->m_instance.item_color, 0, 0);
					return true;
				}
				else {
					m_game->send_notify_msg(0, client_h, Notify::ItemColorChange, dest_item_id, -1, 0, 0);
					return false;
				}
			}
		}
		break;

	case ItemEffectType::ArmorDye:
		if ((dest_item_id >= 0) && (dest_item_id < hb::shared::limits::MaxItems)) {
			if (m_game->m_client_list[client_h]->m_item_list[dest_item_id] != 0) {
				auto* dest = m_game->m_client_list[client_h]->m_item_list[dest_item_id];
				if (dest->m_is_dyeable != 0 && dest->m_armor_class == armor_class::armor) {
					dest->m_instance.item_color =
						static_cast<char>(m_game->m_client_list[client_h]->m_item_list[item_index]->m_item_effect_value1);
					m_game->send_notify_msg(0, client_h, Notify::ItemColorChange, dest_item_id, dest->m_instance.item_color, 0, 0);
					return true;
				}
				else {
					m_game->send_notify_msg(0, client_h, Notify::ItemColorChange, dest_item_id, -1, 0, 0);
					return false;
				}
			}
		}
		break;

	case ItemEffectType::WeaponDye:
		if ((dest_item_id >= 0) && (dest_item_id < hb::shared::limits::MaxItems)) {
			if (m_game->m_client_list[client_h]->m_item_list[dest_item_id] != 0) {
				auto* dest = m_game->m_client_list[client_h]->m_item_list[dest_item_id];
				if (dest->m_is_dyeable != 0 && is_weapon_slot(dest->get_equip_pos())) {
					dest->m_instance.item_color =
						static_cast<char>(m_game->m_client_list[client_h]->m_item_list[item_index]->m_item_effect_value1);
					m_game->send_notify_msg(0, client_h, Notify::ItemColorChange, dest_item_id, dest->m_instance.item_color, 0, 0);
					return true;
				}
				else {
					m_game->send_notify_msg(0, client_h, Notify::ItemColorChange, dest_item_id, -1, 0, 0);
					return false;
				}
			}
		}
		break;

	case ItemEffectType::Farming:
		ret = plant_seed_bag(m_game->m_client_list[client_h]->m_map_index, dX, dY,
			m_game->m_client_list[client_h]->m_item_list[item_index]->m_item_effect_value1,
			m_game->m_client_list[client_h]->m_item_list[item_index]->m_item_effect_value2,
			client_h);
		return ret;

	default:
		break;
	}

	return true;
}

void ItemManager::get_hero_mantle_handler(int client_h, int item_id)
{
	int   num, ret, erase_req;
	CItem* item;

	if (m_game->m_client_list[client_h] == 0) return;
	if (m_game->m_client_list[client_h]->m_is_init_complete == false) return;
	if (m_game->m_client_list[client_h]->m_enemy_kill_count < 100) return;
	if (m_game->m_client_list[client_h]->m_side == 0) return;
	if (get_item_space_left(client_h) == 0) {
		send_item_notify_msg(client_h, Notify::CannotCarryMoreItem, 0, 0);
		return;
	}

	// The price of each hero item, in enemy kills and contribution. The whitelist runs before item_id indexes anything,
	// and nothing is spent until the item is in the bag (HH-0273).
	int kill_cost = 0;
	int contribution_cost = 0;
	switch (item_id) {
	case 400: case 401: kill_cost = 300; break;                          // Hero Cape
	case 403: case 404: case 405: case 406: kill_cost = 150; contribution_cost = 20; break; // Hero Helm
	case 407: case 408: case 409: case 410: kill_cost = 100; contribution_cost = 20; break; // Hero Cap
	case 411: case 412: case 413: case 414: kill_cost = 300; contribution_cost = 30; break; // Hero Armour
	case 415: case 416: case 417: case 418: kill_cost = 200; contribution_cost = 20; break; // Hero Robe
	case 419: case 420: case 421: case 422: kill_cost = 100; contribution_cost = 10; break; // Hero Hauberk
	case 423: case 424: case 425: case 426: kill_cost = 150; contribution_cost = 15; break; // Hero Leggings
	default: return;
	}
	if ((m_game->m_client_list[client_h]->m_enemy_kill_count < kill_cost) ||
		(m_game->m_client_list[client_h]->m_contribution < contribution_cost))
		return;

	// Server-authoritative correction for all hero items.
	// Don't trust the client's item_id — derive the correct variant
	// from the server's own m_side and m_sex.
	bool is_elvine = (m_game->m_client_list[client_h]->m_side == 2);
	bool is_female = (m_game->m_client_list[client_h]->m_sex == 2);

	// Cape (400-401): [Aresden, Elvine] — no sex variant
	if (item_id == ItemId::AresdenHeroCape || item_id == ItemId::ElvineHeroCape)
	{
		item_id = is_elvine ? ItemId::ElvineHeroCape : ItemId::AresdenHeroCape;
	}
	// Gendered items (403-426): groups of 4 [Aresden M, Aresden W, Elvine M, Elvine W]
	else if (item_id >= ItemId::AresdenHeroHelmM && item_id <= ItemId::ElvineHeroLeggingsW)
	{
		constexpr int gendered_first = ItemId::AresdenHeroHelmM;
		constexpr int group_size = 4;
		int group_base = gendered_first
			+ ((item_id - gendered_first) / group_size) * group_size;
		int side_offset = is_elvine ? 2 : 0;
		int sex_offset = is_female ? 1 : 0;
		item_id = group_base + side_offset + sex_offset;
	}

	num = 1;
	for(int i = 1; i <= num; i++)
	{
		item = new CItem;
		if (init_item_attr(item, item_id) == false)
		{
			delete item;
		}
		else {

			if (add_client_item_list(client_h, item, &erase_req)) {
				if (m_game->m_client_list[client_h]->m_cur_weight_load < 0) m_game->m_client_list[client_h]->m_cur_weight_load = 0;
				m_game->m_client_list[client_h]->m_enemy_kill_count -= kill_cost;
				m_game->m_client_list[client_h]->m_contribution -= contribution_cost;

				hb::logger::log<log_channel::events>("get HeroItem : Char({}) Player-EK({}) Player-Contr({}) Hero Obtained({})", m_game->m_client_list[client_h]->m_char_name, m_game->m_client_list[client_h]->m_enemy_kill_count, m_game->m_client_list[client_h]->m_contribution, item->m_name);

				item->set_touch_effect_type(TouchEffectType::UniqueOwner);
				item->m_instance.touch_effect_value1 = m_game->m_client_list[client_h]->m_char_id_num1;
				item->m_instance.touch_effect_value2 = m_game->m_client_list[client_h]->m_char_id_num2;
				item->m_instance.touch_effect_value3 = m_game->m_client_list[client_h]->m_char_id_num3;

				ret = send_item_notify_msg(client_h, Notify::ItemObtained, item, 0);
				if (erase_req == 1) delete item;

				hb::server::player_stats::calc_total_weight(*m_game, client_h);

				switch (ret) {
				case sock::Event::QueueFull:
				case sock::Event::SocketError:
				case sock::Event::CriticalError:
				case sock::Event::SocketClosed:
					m_game->delete_client(client_h, true, true);
					return;
				}

				m_game->send_notify_msg(0, client_h, Notify::EnemyKills, m_game->m_client_list[client_h]->m_enemy_kill_count, 0, 0, 0);
				m_game->send_notify_msg(0, client_h, Notify::Contribution, m_game->m_client_list[client_h]->m_contribution, 0, 0, 0);
			}
			else
			{
				delete item;

				hb::server::player_stats::calc_total_weight(*m_game, client_h);

				ret = send_item_notify_msg(client_h, Notify::CannotCarryMoreItem, 0, 0);

				switch (ret) {
				case sock::Event::QueueFull:
				case sock::Event::SocketError:
				case sock::Event::CriticalError:
				case sock::Event::SocketClosed:

					m_game->delete_client(client_h, true, true);
					return;
				}
			}
		}
	}
}

/// <summary>Stores where a pack slot's item draws in the inventory dialog, as the client placed it.</summary>
/// <tags>inventory, item position, forged packet, security</tags>
/// <remarks>The range is the client's inventory drop clamp (x 0..170, y -10..95). A slot index past the pack, or a
/// position outside the range, is refused with a capped security line and the position unchanged (HH-0299; 2.20 clamped
/// only y >= -10 and stored any x). An empty slot is refused silently: a move can cross a consume in flight.</remarks>
void ItemManager::set_item_pos(int client_h, char* data, std::size_t msg_size)
{
	using namespace hb::shared::limits;

	CClient* client = m_game->m_client_list[client_h];
	if (client == nullptr) return;

	const auto* req = m_game->packet_or_refuse<hb::net::PacketRequestSetItemPos>(client_h, data, msg_size);
	if (!req) return;
	const int item_index = req->dir;
	const short x = req->x;
	const short y = req->y;

	if (item_index >= hb::shared::limits::MaxItems)
	{
		hb::server::packet_guard::log_target_refusal(*m_game, client_h, "Set item pos", "no such slot", static_cast<uint16_t>(item_index));
		return;
	}
	if ((x < InventoryPosMinX) || (x > InventoryPosMaxX) || (y < InventoryPosMinY) || (y > InventoryPosMaxY))
	{
		hb::server::packet_guard::log_target_refusal(*m_game, client_h, "Set item pos", std::format("position {},{} out of range", x, y),
			static_cast<uint16_t>(item_index));
		return;
	}
	if (client->m_item_list[item_index] == nullptr) return;

	client->m_item_pos_list[item_index].x = x;
	client->m_item_pos_list[item_index].y = y;
}

void ItemManager::check_unique_item_equipment(int client_h)
{
	int damage;

	if (m_game->m_client_list[client_h] == 0) return;

	for(int i = 0; i < hb::shared::limits::MaxItems; i++)
		if (m_game->m_client_list[client_h]->m_item_list[i] != 0) {
			if ((m_game->m_client_list[client_h]->m_item_list[i]->get_touch_effect_type() == TouchEffectType::UniqueOwner) &&
				(m_game->m_client_list[client_h]->m_is_item_equipped[i])) {

				if ((m_game->m_client_list[client_h]->m_item_list[i]->m_instance.touch_effect_value1 == m_game->m_client_list[client_h]->m_char_id_num1) &&
					(m_game->m_client_list[client_h]->m_item_list[i]->m_instance.touch_effect_value2 == m_game->m_client_list[client_h]->m_char_id_num2) &&
					(m_game->m_client_list[client_h]->m_item_list[i]->m_instance.touch_effect_value3 == m_game->m_client_list[client_h]->m_char_id_num3)) {
				}
				else {
					m_game->send_notify_msg(0, client_h, Notify::ItemReleased, m_game->m_client_list[client_h]->m_item_list[i]->m_equip_pos, i, 0, 0);
					release_item_handler(client_h, i, true);
					damage = hb::server::random_util::dice(10, 10);
					health::apply_delta(*m_game, health::player(client_h), -damage, {}, hp_cause::item_curse);
					if (m_game->m_client_list[client_h]->m_hp <= 0) {
						m_game->m_combat_manager->client_killed_handler(client_h, 0, 0, damage);
					}
				}
			}
		}
}

void ItemManager::exchange_item_handler(int client_h, short item_index, int amount, uint16_t object_id)
{
	short owner_h = 0;
	char  owner_type = 0;

	if (m_game->m_client_list[client_h] == 0) return;
	if ((item_index < 0) || (item_index >= hb::shared::limits::MaxItems)) return;
	if (m_game->m_client_list[client_h]->m_item_list[item_index] == 0) return;
	if (amount < 1) return; // the client's amount dialog sends no amount below 1
	if (m_game->m_client_list[client_h]->m_item_list[item_index]->m_instance.count < static_cast<uint32_t>(amount)) return;
	if (m_game->m_client_list[client_h]->m_is_on_server_change) return;
	if (m_game->m_client_list[client_h]->m_is_exchange_mode) return;

	// The partner is found by its id and its server tile; only a player can trade.
	if (!hb::server::packet_guard::find_give_target(*m_game, client_h, object_id, "Exchange", owner_h, owner_type) ||
		(owner_type != hb::shared::owner_class::Player))
	{
		clear_exchange_status(client_h);
		return;
	}

	if ((m_game->m_client_list[owner_h]->m_is_exchange_mode) || (m_game->m_client_list[owner_h]->m_appearance.is_walking) ||
		(m_game->m_map_list[m_game->m_client_list[owner_h]->m_map_index]->m_is_fight_zone)) {
		clear_exchange_status(client_h);
	}
	else {
		m_game->m_client_list[client_h]->m_is_exchange_mode = true;
		m_game->m_client_list[client_h]->m_exchange_h = owner_h;
		std::memset(m_game->m_client_list[client_h]->m_exchange_name, 0, sizeof(m_game->m_client_list[client_h]->m_exchange_name));
		strcpy(m_game->m_client_list[client_h]->m_exchange_name, m_game->m_client_list[owner_h]->m_char_name);

		// both sides start with no offers and no confirm, whatever an earlier exchange left
		reset_exchange_offers(client_h);
		reset_exchange_offers(owner_h);
		record_exchange_offer(client_h, item_index, amount);

		m_game->m_client_list[owner_h]->m_is_exchange_mode = true;
		m_game->m_client_list[owner_h]->m_exchange_h = client_h;
		std::memset(m_game->m_client_list[owner_h]->m_exchange_name, 0, sizeof(m_game->m_client_list[owner_h]->m_exchange_name));
		strcpy(m_game->m_client_list[owner_h]->m_exchange_name, m_game->m_client_list[client_h]->m_char_name);

		hb::server::notify_sender::send_exchange_item_notify(*m_game, client_h, client_h, Notify::OpenExchangeWindow, exchange_side::mine,
			item_index, m_game->m_client_list[client_h]->m_item_list[item_index], amount);

		hb::server::notify_sender::send_exchange_item_notify(*m_game, client_h, owner_h, Notify::OpenExchangeWindow, exchange_side::theirs,
			item_index, m_game->m_client_list[client_h]->m_item_list[item_index], amount);
	}
}

void ItemManager::set_exchange_item(int client_h, int item_index, int amount)
{
	int ex_h;

	if (m_game->m_client_list[client_h] == 0) return;
	if (m_game->m_client_list[client_h]->m_is_on_server_change) return;
	// The window holds max_exchange_items offers and the client fills no more; a further offer would write past the
	// offer arrays (HH-0272, H3).
	if (m_game->m_client_list[client_h]->exchange_count >= CClient::max_exchange_items) return;
	if (amount < 1) return; // the client's amount dialog sends no amount below 1

	if ((m_game->m_client_list[client_h]->m_is_exchange_mode) && (m_game->m_client_list[client_h]->m_exchange_h != 0)) {
		ex_h = m_game->m_client_list[client_h]->m_exchange_h;
		if ((m_game->m_client_list[ex_h] == 0) || (hb_strnicmp(m_game->m_client_list[client_h]->m_exchange_name, m_game->m_client_list[ex_h]->m_char_name, hb::shared::limits::CharNameLen - 1) != 0)) {

		}
		else {
			if ((item_index < 0) || (item_index >= hb::shared::limits::MaxItems)) return;
			if (m_game->m_client_list[client_h]->m_item_list[item_index] == 0) return;
			if (m_game->m_client_list[client_h]->m_item_list[item_index]->m_instance.count < static_cast<uint32_t>(amount)) return;
			// The offers are frozen from the first confirm, so a trade never completes with contents a confirm did not
			// cover (HH-0272). The client keeps a confirmed player waiting with no button to confirm again, so the confirms
			// cannot simply be reset, and a silently refused add leaves the client's window slot and lock out of step.
			// Cancelling the trade closes both windows and unlocks every item through the client's cancel handler.
			if (m_game->m_client_list[client_h]->m_is_exchange_confirm || m_game->m_client_list[ex_h]->m_is_exchange_confirm)
			{
				clear_exchange_status(ex_h);
				clear_exchange_status(client_h);
				return;
			}

			for(int i = 0; i < m_game->m_client_list[client_h]->exchange_count; i++) {
				if (m_game->m_client_list[client_h]->m_exchange_item_index[i] == (char)item_index) {
					clear_exchange_status(ex_h);
					clear_exchange_status(client_h);
					return;
				}
			}

			record_exchange_offer(client_h, item_index, amount);
			hb::server::notify_sender::send_exchange_item_notify(*m_game, client_h, client_h, Notify::set_exchange_item, exchange_side::mine,
				item_index, m_game->m_client_list[client_h]->m_item_list[item_index], amount);

			hb::server::notify_sender::send_exchange_item_notify(*m_game, client_h, ex_h, Notify::set_exchange_item, exchange_side::theirs,
				item_index, m_game->m_client_list[client_h]->m_item_list[item_index], amount);
		}
	}
	else {
	}
}

void ItemManager::confirm_exchange_item(int client_h)
{
	int ex_h;
	int item_weight_a, item_weight_b, weight_left_a, weight_left_b, amount_left;
	CItem* item_a[CClient::max_exchange_items], * item_b[CClient::max_exchange_items];
	CItem* item_acopy[CClient::max_exchange_items], * item_bcopy[CClient::max_exchange_items];

	if (m_game->m_client_list[client_h] == 0) return;
	if (m_game->m_client_list[client_h]->m_is_on_server_change) return;

	if ((m_game->m_client_list[client_h]->m_is_exchange_mode) && (m_game->m_client_list[client_h]->m_exchange_h != 0)) {
		ex_h = m_game->m_client_list[client_h]->m_exchange_h;

		if (client_h == ex_h) return;

		if (m_game->m_client_list[ex_h] != 0) {
			if ((hb_strnicmp(m_game->m_client_list[client_h]->m_exchange_name, m_game->m_client_list[ex_h]->m_char_name, hb::shared::limits::CharNameLen - 1) != 0) ||
				(m_game->m_client_list[ex_h]->m_is_exchange_mode != true) ||
				(hb_strnicmp(m_game->m_client_list[ex_h]->m_exchange_name, m_game->m_client_list[client_h]->m_char_name, hb::shared::limits::CharNameLen - 1) != 0)) {
				clear_exchange_status(client_h);
				clear_exchange_status(ex_h);
				return;
			}
			else {
				m_game->m_client_list[client_h]->m_is_exchange_confirm = true;
				if (m_game->m_client_list[ex_h]->m_is_exchange_confirm) {

					// Every offered slot on both sides must still hold the item the partner was shown, with at least the
					// offered amount, before anything is created or counted (HH-0272, H4).
					if (!exchange_offers_intact(client_h) || !exchange_offers_intact(ex_h))
					{
						clear_exchange_status(client_h);
						clear_exchange_status(ex_h);
						return;
					}

					weight_left_a = hb::server::player_stats::calc_max_load(*m_game, client_h) - hb::server::player_stats::calc_total_weight(*m_game, client_h);
					weight_left_b = hb::server::player_stats::calc_max_load(*m_game, ex_h) - hb::server::player_stats::calc_total_weight(*m_game, ex_h);

					item_weight_a = 0;
					for(int i = 0; i < m_game->m_client_list[client_h]->exchange_count; i++) {
						item_weight_a += get_item_weight(m_game->m_client_list[client_h]->m_item_list[m_game->m_client_list[client_h]->m_exchange_item_index[i]],
							m_game->m_client_list[client_h]->m_exchange_item_amount[i]);
					}
					item_weight_b = 0;
					for(int i = 0; i < m_game->m_client_list[ex_h]->exchange_count; i++) {
						item_weight_b += get_item_weight(m_game->m_client_list[ex_h]->m_item_list[m_game->m_client_list[ex_h]->m_exchange_item_index[i]],
							m_game->m_client_list[ex_h]->m_exchange_item_amount[i]);
					}

					if ((weight_left_a < item_weight_b) || (weight_left_b < item_weight_a)) {
						clear_exchange_status(client_h);
						clear_exchange_status(ex_h);
						return;
					}

					// Each side must have the slots the transfer needs, or a received item would land on the ground (2.20
					// checked for a free slot here). client_h receives first, while its own offers still fill their slots;
					// ex_h receives after its offers have left.
					if ((exchange_slots_needed(ex_h, client_h, false) > get_item_space_left(client_h)) ||
						(exchange_slots_needed(client_h, ex_h, true) > get_item_space_left(ex_h) + exchange_slots_vacated(ex_h)))
					{
						clear_exchange_status(client_h);
						clear_exchange_status(ex_h);
						return;
					}

					for(int i = 0; i < m_game->m_client_list[client_h]->exchange_count; i++) {
						if (m_game->m_client_list[client_h]->m_item_list[m_game->m_client_list[client_h]->m_exchange_item_index[i]]->is_stackable()) {
							item_a[i] = new CItem;
							init_item_attr(item_a[i], m_game->m_client_list[client_h]->m_item_list[m_game->m_client_list[client_h]->m_exchange_item_index[i]]->m_name);
							item_a[i]->m_instance.count = m_game->m_client_list[client_h]->m_exchange_item_amount[i];

							item_acopy[i] = new CItem;
							init_item_attr(item_acopy[i], m_game->m_client_list[client_h]->m_item_list[m_game->m_client_list[client_h]->m_exchange_item_index[i]]->m_name);
							copy_item_contents(item_acopy[i], item_a[i]);
							item_acopy[i]->m_instance.count = m_game->m_client_list[client_h]->m_exchange_item_amount[i];
						}
						else {
							item_a[i] = (CItem*)m_game->m_client_list[client_h]->m_item_list[m_game->m_client_list[client_h]->m_exchange_item_index[i]];
							item_a[i]->m_instance.count = m_game->m_client_list[client_h]->m_exchange_item_amount[i];

							item_acopy[i] = new CItem;
							init_item_attr(item_acopy[i], m_game->m_client_list[client_h]->m_item_list[m_game->m_client_list[client_h]->m_exchange_item_index[i]]->m_name);
							copy_item_contents(item_acopy[i], item_a[i]);
							item_acopy[i]->m_instance.count = m_game->m_client_list[client_h]->m_exchange_item_amount[i];
						}
					}

					for(int i = 0; i < m_game->m_client_list[ex_h]->exchange_count; i++) {
						if (m_game->m_client_list[ex_h]->m_item_list[m_game->m_client_list[ex_h]->m_exchange_item_index[i]]->is_stackable()) {
							item_b[i] = new CItem;
							init_item_attr(item_b[i], m_game->m_client_list[ex_h]->m_item_list[m_game->m_client_list[ex_h]->m_exchange_item_index[i]]->m_name);
							item_b[i]->m_instance.count = m_game->m_client_list[ex_h]->m_exchange_item_amount[i];

							item_bcopy[i] = new CItem;
							init_item_attr(item_bcopy[i], m_game->m_client_list[ex_h]->m_item_list[m_game->m_client_list[ex_h]->m_exchange_item_index[i]]->m_name);
							copy_item_contents(item_bcopy[i], item_b[i]);
							item_bcopy[i]->m_instance.count = m_game->m_client_list[ex_h]->m_exchange_item_amount[i];
						}
						else {
							item_b[i] = (CItem*)m_game->m_client_list[ex_h]->m_item_list[m_game->m_client_list[ex_h]->m_exchange_item_index[i]];
							item_b[i]->m_instance.count = m_game->m_client_list[ex_h]->m_exchange_item_amount[i];

							item_bcopy[i] = new CItem;
							init_item_attr(item_bcopy[i], m_game->m_client_list[ex_h]->m_item_list[m_game->m_client_list[ex_h]->m_exchange_item_index[i]]->m_name);
							copy_item_contents(item_bcopy[i], item_b[i]);
							item_bcopy[i]->m_instance.count = m_game->m_client_list[ex_h]->m_exchange_item_amount[i];
						}
					}

					for(int i = 0; i < m_game->m_client_list[ex_h]->exchange_count; i++) {
						add_item(client_h, item_b[i], 0);
						item_log(ItemLogAction::Exchange, ex_h, client_h, item_bcopy[i]);
						delete item_bcopy[i];
						item_bcopy[i] = 0;
						if (m_game->m_client_list[ex_h]->m_item_list[m_game->m_client_list[ex_h]->m_exchange_item_index[i]]->is_stackable()) {
							amount_left = static_cast<int>(m_game->m_client_list[ex_h]->m_item_list[m_game->m_client_list[ex_h]->m_exchange_item_index[i]]->m_instance.count) - m_game->m_client_list[ex_h]->m_exchange_item_amount[i];
							if (amount_left < 0) amount_left = 0;
							set_item_count(ex_h, m_game->m_client_list[ex_h]->m_exchange_item_index[i], amount_left);
						}
						else {
							release_item_handler(ex_h, m_game->m_client_list[ex_h]->m_exchange_item_index[i], true);
							m_game->send_notify_msg(0, ex_h, Notify::GiveItemFinEraseItem, m_game->m_client_list[ex_h]->m_exchange_item_index[i], m_game->m_client_list[ex_h]->m_exchange_item_amount[i], 0, m_game->m_client_list[client_h]->m_char_name);
							m_game->m_client_list[ex_h]->m_item_list[m_game->m_client_list[ex_h]->m_exchange_item_index[i]] = 0;
						}
					}

					for(int i = 0; i < m_game->m_client_list[client_h]->exchange_count; i++) {
						add_item(ex_h, item_a[i], 0);
						item_log(ItemLogAction::Exchange, client_h, ex_h, item_acopy[i]);
						delete item_acopy[i];
						item_acopy[i] = 0;

						if (m_game->m_client_list[client_h]->m_item_list[m_game->m_client_list[client_h]->m_exchange_item_index[i]]->is_stackable()) {
							amount_left = static_cast<int>(m_game->m_client_list[client_h]->m_item_list[m_game->m_client_list[client_h]->m_exchange_item_index[i]]->m_instance.count) - m_game->m_client_list[client_h]->m_exchange_item_amount[i];
							if (amount_left < 0) amount_left = 0;
							set_item_count(client_h, m_game->m_client_list[client_h]->m_exchange_item_index[i], amount_left);
						}
						else {
							release_item_handler(client_h, m_game->m_client_list[client_h]->m_exchange_item_index[i], true);
							m_game->send_notify_msg(0, client_h, Notify::GiveItemFinEraseItem, m_game->m_client_list[client_h]->m_exchange_item_index[i], m_game->m_client_list[client_h]->m_exchange_item_amount[i], 0, m_game->m_client_list[ex_h]->m_char_name);
							m_game->m_client_list[client_h]->m_item_list[m_game->m_client_list[client_h]->m_exchange_item_index[i]] = 0;
						}
					}

					m_game->m_client_list[client_h]->m_is_exchange_mode = false;
					std::memset(m_game->m_client_list[client_h]->m_exchange_name, 0, sizeof(m_game->m_client_list[client_h]->m_exchange_name));
					m_game->m_client_list[client_h]->m_exchange_h = 0;
					reset_exchange_offers(client_h);

					m_game->m_client_list[ex_h]->m_is_exchange_mode = false;
					std::memset(m_game->m_client_list[ex_h]->m_exchange_name, 0, sizeof(m_game->m_client_list[ex_h]->m_exchange_name));
					m_game->m_client_list[ex_h]->m_exchange_h = 0;
					reset_exchange_offers(ex_h);

					m_game->send_notify_msg(0, client_h, Notify::ExchangeItemComplete, 0, 0, 0, 0);
					m_game->send_notify_msg(0, ex_h, Notify::ExchangeItemComplete, 0, 0, 0, 0);

					hb::server::player_stats::calc_total_weight(*m_game, client_h);
					hb::server::player_stats::calc_total_weight(*m_game, ex_h);
					return;
				}
			}
		}
		else {
			clear_exchange_status(client_h);
			return;
		}
	}
}

int ItemManager::get_item_space_left(int client_h)
{
	int total_item;

	total_item = 0;
	for(int i = 0; i < hb::shared::limits::MaxItems; i++)
		if (m_game->m_client_list[client_h]->m_item_list[i] != 0) total_item++;

	return (hb::shared::limits::MaxItems - total_item);
}

bool ItemManager::add_item(int client_h, CItem* item, char mode)
{
	int ret, erase_req;

	if (add_client_item_list(client_h, item, &erase_req)) {
		ret = send_item_notify_msg(client_h, Notify::ItemObtained, item, 0);
		if (erase_req == 1) delete item;

		return true;
	}
	else {
		m_game->m_map_list[m_game->m_client_list[client_h]->m_map_index]->set_item(m_game->m_client_list[client_h]->m_x,
			m_game->m_client_list[client_h]->m_y,
			item);

		hb::server::entity_stream::send_ground_item_event(*m_game, CommonEvent::ItemDrop, m_game->m_client_list[client_h]->m_map_index,
			m_game->m_client_list[client_h]->m_x, m_game->m_client_list[client_h]->m_y, item);

		ret = send_item_notify_msg(client_h, Notify::CannotCarryMoreItem, 0, 0);

		return true;
	}

	return false;
}

int ItemManager::send_item_notify_msg(int client_h, uint16_t msg_type, CItem* item, int v1)
{
	int ret = 0;

	if (m_game->m_client_list[client_h] == 0) return 0;

	switch (msg_type) {
	case Notify::ItemObtained:
	{
		hb::net::PacketNotifyItemGained pkt{};
		pkt.header.msg_id = MsgId::Notify;
		pkt.header.msg_type = msg_type;
		pkt.is_new = 1;
		pkt.is_equipped = 0;
		pkt.item = ItemManager::item_instance_of(*item);
		ret = m_game->m_client_list[client_h]->m_socket->send_msg(reinterpret_cast<char*>(&pkt), sizeof(pkt));
	}
	break;

	case Notify::ItemPurchased:
	{
		// v1 the price paid
		hb::net::PacketNotifyItemBought pkt{};
		pkt.header.msg_id = MsgId::Notify;
		pkt.header.msg_type = msg_type;
		pkt.is_new = 1;
		pkt.item = ItemManager::item_instance_of(*item);
		pkt.cost = static_cast<uint32_t>(v1);
		ret = m_game->m_client_list[client_h]->m_socket->send_msg(reinterpret_cast<char*>(&pkt), sizeof(pkt));
	}
	break;

	case Notify::CannotCarryMoreItem:
	{
		hb::net::PacketNotifyEmpty pkt{};
		pkt.header.msg_id = MsgId::Notify;
		pkt.header.msg_type = msg_type;
		ret = m_game->m_client_list[client_h]->m_socket->send_msg(reinterpret_cast<char*>(&pkt), sizeof(pkt));
	}
	break;
	}

	return ret;
}

int ItemManager::send_item_banked(int client_h, int bank_index, CItem* item, bool is_new)
{
	if (m_game->m_client_list[client_h] == nullptr) return 0;

	hb::net::PacketNotifyItemBanked pkt{};
	pkt.header.msg_id = MsgId::Notify;
	pkt.header.msg_type = Notify::ItemToBank;
	pkt.bank_index = static_cast<uint16_t>(bank_index);
	pkt.is_new = is_new ? 1 : 0;
	pkt.item = ItemManager::item_instance_of(*item);
	return m_game->m_client_list[client_h]->m_socket->send_msg(reinterpret_cast<char*>(&pkt), sizeof(pkt));
}

bool ItemManager::check_item_receive_condition(int client_h, CItem* item)
{
	

	if (m_game->m_client_list[client_h] == 0) return false;

	if (m_game->m_client_list[client_h]->m_cur_weight_load + get_item_weight(item, static_cast<int>(item->m_instance.count)) > hb::server::player_stats::calc_max_load(*m_game, client_h))
		return false;

	for(int i = 0; i < hb::shared::limits::MaxItems; i++)
		if (m_game->m_client_list[client_h]->m_item_list[i] == 0) return true;

	return false;
}

void ItemManager::build_item_handler(int client_h, char* data, std::size_t msg_size)
{
	char name[hb::shared::limits::ItemNameLen], element_item_id[6];
	int    x, z, match, player_skill_level, result, total_value, result_value, temp, item_count[hb::shared::limits::MaxItems];
	CItem* item;
	bool   flag;
	double v1, v2, v3;
	uint32_t  dw_temp;
	uint16_t   w_temp;

	if (m_game->m_client_list[client_h] == 0) return;
	// Before the character is in the world item_deplete_handler takes nothing, so the materials would be free;
	// during a server change the save is skipped, so a craft would leave the product and the saved materials
	if (!m_game->m_client_list[client_h]->m_is_init_complete) return;
	if (m_game->m_client_list[client_h]->m_is_on_server_change) return;
	m_game->m_client_list[client_h]->m_skill_msg_recv_count++;

	const auto* pkt = m_game->packet_or_refuse<hb::net::PacketRequestBuildItem>(client_h, data, msg_size);
	if (!pkt) return;
	std::memset(name, 0, sizeof(name));
	memcpy(name, pkt->name, sizeof(name) - 1);


	std::memset(element_item_id, 0, sizeof(element_item_id));
	for(int i = 0; i < 6; i++) {
		element_item_id[i] = static_cast<char>(pkt->item_ids[i]);
	}

	flag = true;
	while (flag) {
		flag = false;
		for(int i = 0; i <= 4; i++)
			if ((element_item_id[i] == -1) && (element_item_id[i + 1] != -1)) {
				element_item_id[i] = element_item_id[i + 1];
				element_item_id[i + 1] = -1;
				flag = true;
			}
	}

	// What the recipe takes from each offered slot, recorded by the match; 0 is a slot that matched nothing
	std::array<int, 6> charged{};

	player_skill_level = m_game->m_client_list[client_h]->m_skill_mastery[13];
	result = hb::server::random_util::dice(1, 100);

	if (result > player_skill_level) {
		m_game->send_notify_msg(0, client_h, Notify::BuildItemFail, 0, 0, 0, 0);
		return;
	}

	for(int i = 0; i < 6; i++)
		if (element_item_id[i] != -1) {
			const int slot = element_item_id[i];
			if ((slot < 0) || (slot >= hb::shared::limits::MaxItems) || (m_game->m_client_list[client_h]->m_item_list[slot] == nullptr)
				|| m_game->m_client_list[client_h]->m_is_item_equipped[slot] || is_offered_in_exchange(client_h, slot)) {
				m_game->send_notify_msg(0, client_h, Notify::BuildItemFail, 0, 0, 0, 0);
				return;
			}
		}

	for(int i = 0; i < hb::shared::limits::MaxBuildItems; i++)
		if (m_game->m_build_item_list[i] != 0) {
			if (memcmp(m_game->m_build_item_list[i]->m_name, name, hb::shared::limits::ItemNameLen - 1) == 0) {

				if (m_game->m_build_item_list[i]->m_skill_limit > m_game->m_client_list[client_h]->m_skill_mastery[13]) return;

				for (x = 0; x < hb::shared::limits::MaxItems; x++)
					if (m_game->m_client_list[client_h]->m_item_list[x] != 0)
						item_count[x] = static_cast<int>(m_game->m_client_list[client_h]->m_item_list[x]->m_instance.count);
					else item_count[x] = 0;

				match = 0;
				total_value = 0;

				for (x = 0; x < 6; x++) {
					if (m_game->m_build_item_list[i]->m_material_item_count[x] == 0) {
						match++;
					}
					else {
						for (z = 0; z < 6; z++)
							if ((element_item_id[z] != -1) && (charged[z] == 0)) {

								if ((m_game->m_client_list[client_h]->m_item_list[element_item_id[z]]->m_id_num == m_game->m_build_item_list[i]->m_material_item_id[x]) &&
									(item_count[element_item_id[z]] >= m_game->m_build_item_list[i]->m_material_item_count[x])) {
									dw_temp = m_game->m_client_list[client_h]->m_item_list[element_item_id[z]]->m_instance.special_effect_value2;
									if (dw_temp > m_game->m_client_list[client_h]->m_skill_mastery[13]) {
										dw_temp = dw_temp - (dw_temp - m_game->m_client_list[client_h]->m_skill_mastery[13]) / 2;
									}

									total_value += (dw_temp * m_game->m_build_item_list[i]->m_material_item_value[x]);
									item_count[element_item_id[z]] -= m_game->m_build_item_list[i]->m_material_item_count[x];
									match++;
									charged[z] = m_game->m_build_item_list[i]->m_material_item_count[x];

									break;
								}
							}
					}
				}

				// An offered slot the recipe did not use refuses the request: 2.20 and 3.82 charged by position, so a stray
				// item in front was taken and a material kept (HH-0445)
				for (z = 0; z < 6; z++)
					if ((element_item_id[z] != -1) && (charged[z] == 0)) match = 0;

				if (match != 6) {
					m_game->send_notify_msg(0, client_h, Notify::BuildItemFail, 0, 0, 0, 0);
					return;
				}

				v2 = (double)m_game->m_build_item_list[i]->m_max_value;
				if (total_value <= 0)
					v3 = 1.0f;
				else v3 = (double)total_value;
				v1 = (double)(v3 / v2) * 100.0f;

				total_value = (int)v1;

				item = new CItem;
				if (init_item_attr(item, m_game->m_build_item_list[i]->m_name) == false) {
					delete item;
					return;
				}

				item->m_instance.custom_made = 1;

				if (item->get_item_type() == hb::shared::item::item_type::material) {
					temp = hb::server::random_util::dice(1, (player_skill_level / 2) + 1) - 1;
					item->m_instance.special_effect_value2 = (player_skill_level / 2) + temp;
					item->set_touch_effect_type(TouchEffectType::ID);
					item->m_instance.touch_effect_value1 = static_cast<short>(hb::server::random_util::dice(1, 100000));
					item->m_instance.touch_effect_value2 = static_cast<short>(hb::server::random_util::dice(1, 100000));
					item->m_instance.touch_effect_value3 = static_cast<short>(GameClock::GetTimeMS());

				}
				else {
					uint16_t build_attr = m_game->m_build_item_list[i]->m_attribute;
					item->m_instance.prefix_value = static_cast<uint8_t>(build_attr & 0x0F);
					item->m_instance.prefix_type = static_cast<uint8_t>((build_attr >> 4) & 0x0F);
					item->m_instance.enchant_bonus = static_cast<uint8_t>((build_attr >> 12) & 0x0F);

					result_value = (total_value - m_game->m_build_item_list[i]->m_average_value);

					if (result_value > 0) {
						v2 = (double)result_value;
						v3 = (double)(100 - m_game->m_build_item_list[i]->m_average_value);
						v1 = (v2 / v3) * 100.0f;
						item->m_instance.special_effect_value2 = (int)v1;
					}
					else if (result_value < 0) {
						v2 = (double)(result_value);
						v3 = (double)(m_game->m_build_item_list[i]->m_average_value);
						v1 = (v2 / v3) * 100.0f;
						item->m_instance.special_effect_value2 = (int)v1;
					}
					else item->m_instance.special_effect_value2 = 0;

					v2 = (double)item->m_instance.special_effect_value2;
					v3 = (double)item->m_durability;
					v1 = (v2 / 100.0f) * v3;

					w_temp = (int)item->m_durability;
					w_temp += (int)v1;

					item->set_touch_effect_type(TouchEffectType::ID);
					item->m_instance.touch_effect_value1 = static_cast<short>(hb::server::random_util::dice(1, 100000));
					item->m_instance.touch_effect_value2 = static_cast<short>(hb::server::random_util::dice(1, 100000));
					item->m_instance.touch_effect_value3 = static_cast<short>(GameClock::GetTimeMS());

					if (w_temp <= 0)
						w_temp = 1;
					else w_temp = (uint16_t)w_temp;

					if (w_temp <= item->m_durability * 2) {
						item->m_durability = w_temp;
						item->m_instance.special_effect_value1 = (short)w_temp;
						item->m_instance.cur_durability = item->m_durability;
					}
					else item->m_instance.special_effect_value1 = (short)item->m_durability;

					item->m_instance.item_color = 2;
				}

				hb::logger::log("Custom-Item({}) Value({}) Life({}/{})", item->m_name, item->m_instance.special_effect_value2, item->m_instance.cur_durability, item->m_durability);

				const int purity = item->m_instance.special_effect_value2;
				const int built_item_type = item->m_item_type;
				add_item(client_h, item, 0);
				m_game->send_notify_msg(0, client_h, Notify::BuildItemSuccess, purity, built_item_type, 0, 0);

				for (x = 0; x < 6; x++)
					if (charged[x] > 0) {
						const int slot = element_item_id[x];
						set_item_count(client_h, slot, m_game->m_client_list[client_h]->m_item_list[slot]->m_instance.count - charged[x]);
					}

				if (m_game->m_build_item_list[i]->m_max_skill > m_game->m_client_list[client_h]->m_skill_mastery[13])
					m_game->m_skill_manager->calculate_ssn_skill_index(client_h, 13, 1);

				hb::server::player_progression::get_exp(*m_game, client_h, hb::server::random_util::dice(1, (m_game->m_build_item_list[i]->m_skill_limit / 4))); //m_game->m_client_list[client_h]->m_exp_stock += m_game->dice(1, (m_game->m_build_item_list[i]->m_skill_limit/4));

				return;
			}
		}

}

void ItemManager::adjust_rare_item_value(CItem* item)
{
	uint32_t swe_type, swe_value;
	double v1, v2, v3;

	if (item->m_instance.prefix_type != static_cast<uint8_t>(hb::shared::item::AttributePrefixType::None)) {
		swe_type = static_cast<int>(item->m_instance.prefix_type);
		swe_value = item->m_instance.prefix_value;
		switch (swe_type) {
		case 0: break;

		case 5:
			item->m_swing_speed--;
			if (item->m_swing_speed < 0) item->m_swing_speed = 0;
			break;

		case 6:
			v2 = (double)item->m_weight;
			v3 = (double)(swe_value * m_game->m_prefix_multiplier[6]);
			v1 = (v3 / 100.0f) * v2;
			item->m_weight -= (int)v1;

			if (item->m_weight < 1) item->m_weight = 1;
			break;

		case 8:
		case 9:
			v2 = (double)item->m_durability;
			v3 = (double)(swe_value * m_game->m_prefix_multiplier[swe_type]);
			v1 = (v3 / 100.0f) * v2;
			item->m_durability += (int)v1;
			break;
		}
	}
}

/// <summary>Rolls a value in [min_val, max_val], weighted toward the low end.</summary>
/// <tags>item attributes, rare item, prefix value</tags>
int ItemManager::roll_attribute_value(int min_val, int max_val)
{
	if (max_val <= 0) return 0;
	if (min_val >= max_val) return min_val;

	static const int weights[] = { 10000, 7400, 5000, 3000, 2000, 1000, 500, 400, 300, 200, 100, 70, 30 };

	int range = max_val - min_val + 1;
	int total = 0;
	for (int i = 0; i < range; i++)
		total += (i < 13) ? weights[i] : weights[12];

	int roll = rand() % total;
	int cumulative = 0;
	for (int i = 0; i < range; i++)
	{
		cumulative += (i < 13) ? weights[i] : weights[12];
		if (roll < cumulative) return min_val + i;
	}
	return min_val;
}

/// <summary>Rolls a primary prefix for a new attack, defense or mana-save item, plus a secondary effect with a 40% chance (the original rate); returns false for an item with no applicable effect type.</summary>
/// <tags>item attributes, rare item, prefix, secondary effect</tags>
bool ItemManager::generate_item_attributes(CItem* item)
{
	if (item == nullptr) return false;

	AttributePrefixType primaryType = AttributePrefixType::None;
	int primaryValue = 0;
	SecondaryEffectType secondaryType = SecondaryEffectType::None;
	int secondaryValue = 0;
	int item_color = 0;

	if (item->get_item_effect_type() == ItemEffectType::Attack) {
		int roll = rand() % 10000;
		int cumul = 0;

		struct { int weight; AttributePrefixType type; int color; } attackPrimary[] = {
			{ 299,  AttributePrefixType::Light,      16 },
			{ 700,  AttributePrefixType::Strong,     16 },
			{ 1500, AttributePrefixType::Critical,   18 },
			{ 2000, AttributePrefixType::Agile,      16 },
			{ 2000, AttributePrefixType::Righteous,  20 },
			{ 1600, AttributePrefixType::Poisoning,  17 },
			{ 1600, AttributePrefixType::Sharp,      19 },
			{ 301,  AttributePrefixType::Ancient,    21 },
		};

		for (auto& entry : attackPrimary) {
			cumul += entry.weight;
			if (roll < cumul) {
				primaryType = entry.type;
				item_color = entry.color;
				int idx = static_cast<int>(entry.type);
				primaryValue = roll_attribute_value(m_game->m_prefix_min_value[idx], m_game->m_prefix_max_value[idx]);
				break;
			}
		}

		if (rand() % 100 < 40) {
		int secRoll = rand() % 10000;
		int secCumul = 0;

		struct { int weight; SecondaryEffectType type; int minVal; int maxVal; int fixedVal; } attackSecondary[] = {
			{ 4999, SecondaryEffectType::HittingProb,       3, 13, 0 },
			{ 3500, SecondaryEffectType::ConsecutiveAttack,  1, 7,  0 },
			{ 1000, SecondaryEffectType::GoldBonus,          0, 0,  5 },
			{ 501,  SecondaryEffectType::ExperienceBonus,    0, 0,  2 },
		};

		for (auto& entry : attackSecondary) {
			secCumul += entry.weight;
			if (secRoll < secCumul) {
				secondaryType = entry.type;
				if (entry.fixedVal > 0) {
					secondaryValue = entry.fixedVal;
				} else {
					secondaryValue = roll_attribute_value(entry.minVal, entry.maxVal);
				}
				break;
			}
		}
		} // end 40% secondary chance
	}
	else if (item->get_item_effect_type() == ItemEffectType::Defense) {
		int roll = rand() % 10000;
		int cumul = 0;

		struct { int weight; AttributePrefixType type; bool halved; } defensePrimary[] = {
			{ 5999, AttributePrefixType::Strong,         false },
			{ 3000, AttributePrefixType::Light,          false },
			{ 555,  AttributePrefixType::ManaConverting,  true },
			{ 446,  AttributePrefixType::CritChance,      true },
		};

		for (auto& entry : defensePrimary) {
			cumul += entry.weight;
			if (roll < cumul) {
				primaryType = entry.type;
				item_color = 0;
				int idx = static_cast<int>(entry.type);
				primaryValue = roll_attribute_value(m_game->m_prefix_min_value[idx], m_game->m_prefix_max_value[idx]);
				if (entry.halved) primaryValue = primaryValue / 2;
				break;
			}
		}

		if (rand() % 100 < 40) {
		int secRoll = rand() % 10001;
		int secCumul = 0;

		struct { int weight; SecondaryEffectType type; int minVal; int maxVal; } defenseSecondary[] = {
			{ 1000, SecondaryEffectType::DefenseRatio,      3, 13 },
			{ 3000, SecondaryEffectType::PoisonResistance,  3, 13 },
			{ 1500, SecondaryEffectType::SPRecovery,        1, 13 },
			{ 1000, SecondaryEffectType::HPRecovery,        1, 13 },
			{ 1000, SecondaryEffectType::MPRecovery,        1, 13 },
			{ 1900, SecondaryEffectType::MagicResistance,   3, 13 },
			{ 400,  SecondaryEffectType::PhysicalAbsorb,    3, 13 },
			{ 201,  SecondaryEffectType::MagicAbsorb,       3, 13 },
		};

		for (auto& entry : defenseSecondary) {
			secCumul += entry.weight;
			if (secRoll < secCumul) {
				secondaryType = entry.type;
				secondaryValue = roll_attribute_value(entry.minVal, entry.maxVal);
				break;
			}
		}
		} // end 40% secondary chance
	}
	else if (item->get_item_effect_type() == ItemEffectType::AttackManaSave) {
		primaryType = AttributePrefixType::Special;
		item_color = 5;
		{
			int idx = static_cast<int>(AttributePrefixType::Special);
			primaryValue = roll_attribute_value(m_game->m_prefix_min_value[idx], m_game->m_prefix_max_value[idx]);
		}

		// same secondary pool as the attack weapons
		if (rand() % 100 < 40) {
		int secRoll = rand() % 10000;
		int secCumul = 0;

		struct { int weight; SecondaryEffectType type; int minVal; int maxVal; int fixedVal; } manaSaveSecondary[] = {
			{ 4999, SecondaryEffectType::HittingProb,       3, 13, 0 },
			{ 3500, SecondaryEffectType::ConsecutiveAttack,  1, 7,  0 },
			{ 1000, SecondaryEffectType::GoldBonus,          0, 0,  5 },
			{ 501,  SecondaryEffectType::ExperienceBonus,    0, 0,  2 },
		};

		for (auto& entry : manaSaveSecondary) {
			secCumul += entry.weight;
			if (secRoll < secCumul) {
				secondaryType = entry.type;
				if (entry.fixedVal > 0) {
					secondaryValue = entry.fixedVal;
				} else {
					secondaryValue = roll_attribute_value(entry.minVal, entry.maxVal);
				}
				break;
			}
		}
		} // end 40% secondary chance
	}
	else {
		return false;
	}

	// Clamp values to nibble range (0-15)
	if (primaryValue > 15) primaryValue = 15;
	if (secondaryValue > 15) secondaryValue = 15;

	item->m_instance.item_color = (char)item_color;
	item->m_instance.custom_made = 0;
	item->m_instance.prefix_type = static_cast<uint8_t>(primaryType);
	item->m_instance.prefix_value = static_cast<uint8_t>(primaryValue);
	item->m_instance.secondary_type = static_cast<uint8_t>(secondaryType);
	item->m_instance.secondary_value = static_cast<uint8_t>(secondaryValue);
	item->m_instance.enchant_bonus = 0;

	adjust_rare_item_value(item);
	item->m_instance.cur_durability = item->m_durability;
	return true;
}

void ItemManager::request_sell_item_list_handler(int client_h, char* data, std::size_t msg_size)
{
	int amount;
	char index;

	if (m_game->m_client_list[client_h] == 0) return;

	const auto* req = m_game->packet_or_refuse<hb::net::PacketRequestSellItemList>(client_h, data, msg_size);
	if (!req) return;

	for(int i = 0; i < 12; i++) {
		index = static_cast<char>(req->entries[i].index);
		amount = req->entries[i].amount;

		if ((index == -1) || (index < 0) || (index >= hb::shared::limits::MaxItems)) return;
		if (m_game->m_client_list[client_h]->m_item_list[index] == 0) return;

		req_sell_item_confirm_handler(client_h, index, amount);
		if (m_game->m_client_list[client_h] == 0) return;
	}
}

int ItemManager::get_item_weight(CItem* item, int count)
{
	if (count < 0) count = 1;
	return CItem::calc_item_stack_weight(item->get_effective_weight(), count);
}

bool ItemManager::copy_item_contents(CItem* copy, CItem* original)
{
	if (original == 0) return false;
	if (copy == 0) return false;

	copy->m_id_num = original->m_id_num;
	copy->m_item_type = original->m_item_type;
	copy->m_equip_pos = original->m_equip_pos;
	copy->m_item_effect_type = original->m_item_effect_type;
	copy->m_item_effect_value1 = original->m_item_effect_value1;
	copy->m_item_effect_value2 = original->m_item_effect_value2;
	copy->m_item_effect_value3 = original->m_item_effect_value3;
	copy->m_item_effect_value4 = original->m_item_effect_value4;
	copy->m_item_effect_value5 = original->m_item_effect_value5;
	copy->m_item_effect_value6 = original->m_item_effect_value6;
	copy->m_durability = original->m_durability;
	copy->m_special_effect = original->m_special_effect;

	copy->m_special_effect_value1 = original->m_special_effect_value1;
	copy->m_special_effect_value2 = original->m_special_effect_value2;

	copy->m_weapon_class = original->m_weapon_class;
	copy->m_swing_speed = original->m_swing_speed;

	copy->m_sell_price = original->m_sell_price;
	copy->m_weight = original->m_weight;
	copy->m_level_requirement = original->m_level_requirement;
	copy->m_gender_requirement = original->m_gender_requirement;

	copy->m_related_skill = original->m_related_skill;

	copy->m_item_sub_type = original->m_item_sub_type;
	copy->m_hide_armor = original->m_hide_armor;
	copy->m_is_skirt = original->m_is_skirt;
	copy->m_stackable = original->m_stackable;
	copy->m_is_dyeable = original->m_is_dyeable;
	copy->m_armor_class = original->m_armor_class;
	copy->m_set_id = original->m_set_id;

	copy->m_instance = original->m_instance;
	copy->m_display_id = original->m_display_id;

	return true;
}

bool ItemManager::item_log(int action, int give_h, int recv_h, CItem* item, bool force_item_log)
{
	if (item == 0) return false;
	if (m_game->m_client_list[give_h] == 0) return false;

	switch (action) {

	case ItemLogAction::Exchange:
		if (m_game->m_client_list[recv_h] == 0) return false;
		hb::logger::log<log_channel::trade>("{}{} IP({}) Exchange {} at {}({},{}) -> {}", is_item_suspicious(item) ? "[SUSPICIOUS] " : "", m_game->m_client_list[give_h]->m_char_name, m_game->m_client_list[give_h]->m_ip_address, format_item_info(item), m_game->m_client_list[give_h]->m_map_name, m_game->m_client_list[give_h]->m_x, m_game->m_client_list[give_h]->m_y, m_game->m_client_list[recv_h]->m_char_name);
		break;

	case ItemLogAction::Give:
		if (m_game->m_client_list[recv_h] == 0) return false;
		hb::logger::log<log_channel::trade>("{}{} IP({}) Give {} at {}({},{}) -> {}", is_item_suspicious(item) ? "[SUSPICIOUS] " : "", m_game->m_client_list[give_h]->m_char_name, m_game->m_client_list[give_h]->m_ip_address, format_item_info(item), m_game->m_client_list[give_h]->m_map_name, m_game->m_client_list[give_h]->m_x, m_game->m_client_list[give_h]->m_y, m_game->m_client_list[recv_h]->m_char_name);
		break;

	case ItemLogAction::Drop:
		hb::logger::log<log_channel::drops>("{} IP({}) Drop {} at {}({},{})", m_game->m_client_list[give_h]->m_char_name, m_game->m_client_list[give_h]->m_ip_address, format_item_info(item), m_game->m_client_list[give_h]->m_map_name, m_game->m_client_list[give_h]->m_x, m_game->m_client_list[give_h]->m_y);
		break;

	case ItemLogAction::get:
		hb::logger::log<log_channel::drops>("{} IP({}) get {} at {}({},{})", m_game->m_client_list[give_h]->m_char_name, m_game->m_client_list[give_h]->m_ip_address, format_item_info(item), m_game->m_client_list[give_h]->m_map_name, m_game->m_client_list[give_h]->m_x, m_game->m_client_list[give_h]->m_y);
		break;

	case ItemLogAction::Make:
		hb::logger::log<log_channel::crafting>("{} IP({}) Make {} at {}({},{})", m_game->m_client_list[give_h]->m_char_name, m_game->m_client_list[give_h]->m_ip_address, format_item_info(item), m_game->m_client_list[give_h]->m_map_name, m_game->m_client_list[give_h]->m_x, m_game->m_client_list[give_h]->m_y);
		break;

	case ItemLogAction::Deplete:
		hb::logger::log<log_channel::items_misc>("{} IP({}) {} {} at {}({},{})", m_game->m_client_list[give_h]->m_char_name, m_game->m_client_list[give_h]->m_ip_address, "Deplete", format_item_info(item), m_game->m_client_list[give_h]->m_map_name, m_game->m_client_list[give_h]->m_x, m_game->m_client_list[give_h]->m_y);
		break;

	case ItemLogAction::Buy:
		hb::logger::log<log_channel::shop>("{} IP({}) {} {} at {}({},{})", m_game->m_client_list[give_h]->m_char_name, m_game->m_client_list[give_h]->m_ip_address, "Buy", format_item_info(item), m_game->m_client_list[give_h]->m_map_name, m_game->m_client_list[give_h]->m_x, m_game->m_client_list[give_h]->m_y);
		break;

	case ItemLogAction::Sell:
		hb::logger::log<log_channel::shop>("{} IP({}) {} {} at {}({},{})", m_game->m_client_list[give_h]->m_char_name, m_game->m_client_list[give_h]->m_ip_address, "Sell", format_item_info(item), m_game->m_client_list[give_h]->m_map_name, m_game->m_client_list[give_h]->m_x, m_game->m_client_list[give_h]->m_y);
		break;

	case ItemLogAction::Retrieve:
		hb::logger::log<log_channel::bank>("{} IP({}) {} {} at {}({},{})", m_game->m_client_list[give_h]->m_char_name, m_game->m_client_list[give_h]->m_ip_address, "Retrieve", format_item_info(item), m_game->m_client_list[give_h]->m_map_name, m_game->m_client_list[give_h]->m_x, m_game->m_client_list[give_h]->m_y);
		break;

	case ItemLogAction::Deposit:
		hb::logger::log<log_channel::bank>("{} IP({}) {} {} at {}({},{})", m_game->m_client_list[give_h]->m_char_name, m_game->m_client_list[give_h]->m_ip_address, "Deposit", format_item_info(item), m_game->m_client_list[give_h]->m_map_name, m_game->m_client_list[give_h]->m_x, m_game->m_client_list[give_h]->m_y);
		break;

	case ItemLogAction::UpgradeFail:
		hb::logger::log<log_channel::upgrades>("{} IP({}) Upgrade {} {} at {}({},{})", m_game->m_client_list[give_h]->m_char_name, m_game->m_client_list[give_h]->m_ip_address, false ? "Success" : "Fail", format_item_info(item), m_game->m_client_list[give_h]->m_map_name, m_game->m_client_list[give_h]->m_x, m_game->m_client_list[give_h]->m_y);
		break;

	case ItemLogAction::UpgradeSuccess:
		hb::logger::log<log_channel::upgrades>("{} IP({}) Upgrade {} {} at {}({},{})", m_game->m_client_list[give_h]->m_char_name, m_game->m_client_list[give_h]->m_ip_address, true ? "Success" : "Fail", format_item_info(item), m_game->m_client_list[give_h]->m_map_name, m_game->m_client_list[give_h]->m_x, m_game->m_client_list[give_h]->m_y);
		break;

	default:
		return false;
	}
	return true;
}

bool ItemManager::item_log(int action, int client_h, char* name, CItem* item)
{
	if (item == 0) return false;
	if (check_good_item(item) == false) return false;
	if (action != ItemLogAction::NewGenDrop)
	{
		if (m_game->m_client_list[client_h] == 0) return false;
	}
	char temp1[120];
	std::memset(temp1, 0, sizeof(temp1));
	if (m_game->m_client_list[client_h] != 0) m_game->m_client_list[client_h]->m_socket->get_peer_address(temp1);

	switch (action) {

	case ItemLogAction::NewGenDrop:
		hb::logger::log<log_channel::items_misc>("{} IP({}) {} {} at {}({},{})", name ? name : "Unknown", "", "NpcDrop", format_item_info(item), "", 0, 0);
		break;

	case ItemLogAction::SkillLearn:
	case ItemLogAction::MagicLearn:
		if (name == 0) return false;
		if (m_game->m_client_list[client_h] == 0) return false;
		hb::logger::log<log_channel::items_misc>("{} IP({}) {} {} at {}({},{})", m_game->m_client_list[client_h]->m_char_name, temp1, "Learn", format_item_info(item), m_game->m_client_list[client_h]->m_map_name, m_game->m_client_list[client_h]->m_x, m_game->m_client_list[client_h]->m_y);
		break;

	case ItemLogAction::SummonMonster:
		if (name == 0) return false;
		if (m_game->m_client_list[client_h] == 0) return false;
		hb::logger::log<log_channel::items_misc>("{} IP({}) {} {} at {}({},{})", m_game->m_client_list[client_h]->m_char_name, temp1, "Summon", format_item_info(item), m_game->m_client_list[client_h]->m_map_name, m_game->m_client_list[client_h]->m_x, m_game->m_client_list[client_h]->m_y);
		break;

	case ItemLogAction::Poisoned:
		if (m_game->m_client_list[client_h] == 0) return false;
		hb::logger::log<log_channel::items_misc>("{} IP({}) {} {} at {}({},{})", m_game->m_client_list[client_h]->m_char_name, temp1, "Poisoned", format_item_info(item), m_game->m_client_list[client_h]->m_map_name, m_game->m_client_list[client_h]->m_x, m_game->m_client_list[client_h]->m_y);
		break;

	case ItemLogAction::Repair:
		if (name == 0) return false;
		if (m_game->m_client_list[client_h] == 0) return false;
		hb::logger::log<log_channel::items_misc>("{} IP({}) {} {} at {}({},{})", m_game->m_client_list[client_h]->m_char_name, temp1, "Repair", format_item_info(item), m_game->m_client_list[client_h]->m_map_name, m_game->m_client_list[client_h]->m_x, m_game->m_client_list[client_h]->m_y);
		break;

	default:
		return false;
	}
	return true;
}

bool ItemManager::check_good_item(CItem* item)
{
	if (item == 0) return false;

	if (item->m_id_num == 90)
	{
		if (item->m_instance.count > 10000) return true;  // Gold  10000   .
		else return false;
	}
	switch (item->m_id_num) {
	case 259:
	case 290:
	case 291:
	case 292:
	case 300:
	case 305:
	case 308:
	case 311:
	case 334:
	case 335:
	case 336:
	case 338:
	case 380:
	case 381:
	case 382:
	case 391:
	case 400:
	case 401:
	case 490:
	case 491:
	case 492:
	case 508:
	case 581:
	case 610:
	case 611:
	case 612:
	case 613:
	case 614:
	case 616:
	case 618:

	case 620:
	case 621:
	case 622:

	case 630:
	case 631:

	case 632:
	case 633:
	case 634:
	case 635:
	case 636:
	case 637:
	case 638:
	case 639:
	case 640:
	case 641:

	case 642:
	case 643:

	case 644:
	case 645:
	case 646:
	case 647:

	case 650:
	case 656:
	case 657:

	case 700:
	case 701:
	case 702:
	case 703:
	case 704:
	case 705:
	case 706:
	case 707:
	case 708:
	case 709:
	case 710:
	case 711:
	case 712:
	case 713:
	case 714:
	case 715:

	case 720:
	case 721:
	case 722:
	case 723:

	case 724:
	case 725:
	case 726:
	case 727:
	case 728:
	case 729:
	case 730:
	case 731:
	case 732:
	case 733:

	case 734:
	case 735:

	case 736:
	case 737:
	case 738:
	case 924:

		return true;
		break;
	default:
		if (!(item->has_special_attributes())) return false;
		else if (item->m_id_num > 30) return true;
		else return false;
	}
}

bool ItemManager::check_and_convert_plus_weapon_item(int client_h, int item_index)
{
	if (m_game->m_client_list[client_h] == 0) return false;
	if (m_game->m_client_list[client_h]->m_item_list[item_index] == 0) return false;

	switch (m_game->m_client_list[client_h]->m_item_list[item_index]->m_id_num) {
	case 4:  // Dagger +1
	case 9:  // Short Sword +1
	case 13: // Main Gauge +1
	case 16: // Gradius +1
	case 18: // Long Sword +1
	case 19: // Long Sword +2
	case 21: // Excaliber +1
	case 24: // Sabre +1
	case 26: // Scimitar +1
	case 27: // Scimitar +2
	case 29: // Falchoin +1
	case 30: // Falchion +2
	case 32: // Esterk +1
	case 33: // Esterk +2
	case 35: // Rapier +1
	case 36: // Rapier +2
	case 39: // Broad Sword +1
	case 40: // Broad Sword +2
	case 43: // Bastad Sword +1
	case 44: // Bastad Sword +2
	case 47: // Claymore +1
	case 48: // Claymore +2
	case 51: // Great Sword +1
	case 52: // Great Sword +2
	case 55: // Flameberge +1
	case 56: // Flameberge +2
	case 60: // Light Axe +1
	case 61: // Light Axe +2
	case 63: // Tomahoc +1
	case 64: // Tomohoc +2
	case 66: // Sexon Axe +1
	case 67: // Sexon Axe +2
	case 69: // Double Axe +1
	case 70: // Double Axe +2
	case 72: // War Axe +1
	case 73: // War Axe +2

	case 580: // Battle Axe +1
	case 581: // Battle Axe +2
	case 582: // Sabre +2
		return true;
		break;
	}
	return false;
}

void ItemManager::req_create_slate_handler(int client_h, char* data, std::size_t msg_size)
{
	int ret;
	char item_id[4], ctr[4];
	char slate_colour;
	bool is_slate_present = false;
	CItem* item;
	int slate_type, erase_req;

	if (m_game->m_client_list[client_h] == 0) return;
	if (m_game->m_client_list[client_h]->m_is_on_server_change) return;

	for(int i = 0; i < 4; i++) {
		item_id[i] = 0;
		ctr[i] = 0;
	}
	const auto* pkt = m_game->packet_or_refuse<hb::net::PacketRequestItemSlots>(client_h, data, msg_size);
	if (!pkt) return;

	if (hb::server::random_util::dice(1, 100) < static_cast<uint32_t>(m_game->m_slate_success_rate)) is_slate_present = true;

	try {
		for(int i = 0; i < 4; i++) {
			item_id[i] = static_cast<char>(pkt->item_ids[i]);

			// the index is range-checked before it reads the bag (HH-0273)
			if ((item_id[i] < 0) || (item_id[i] >= hb::shared::limits::MaxItems) || (m_game->m_client_list[client_h]->m_item_list[item_id[i]] == 0)) {
				is_slate_present = false;
				m_game->send_notify_msg(0, client_h, Notify::SlateCreateFail, 0, 0, 0, 0);
				return;
			}

			if (m_game->m_client_list[client_h]->m_item_list[item_id[i]]->m_id_num == 868)
				ctr[0] = 1;
			else if (m_game->m_client_list[client_h]->m_item_list[item_id[i]]->m_id_num == 869)
				ctr[1] = 1;
			else if (m_game->m_client_list[client_h]->m_item_list[item_id[i]]->m_id_num == 870)
				ctr[2] = 1;
			else if (m_game->m_client_list[client_h]->m_item_list[item_id[i]]->m_id_num == 871)
				ctr[3] = 1;
		}
	}
	catch (...) {
		is_slate_present = false;
		m_game->send_notify_msg(0, client_h, Notify::SlateCreateFail, 0, 0, 0, 0);
		hb::logger::warn<log_channel::security>("Slate hack: IP={} player={}, creating slates without required item", m_game->m_client_list[client_h]->m_ip_address, m_game->m_client_list[client_h]->m_char_name);
		m_game->delete_client(client_h, true, true);
		return;
	}

	if (ctr[0] != 1 || ctr[1] != 1 || ctr[2] != 1 || ctr[3] != 1) {
		is_slate_present = false;
		return;
	}

	if (!is_slate_present) {
		for(int i = 0; i < 4; i++) {
			if (m_game->m_client_list[client_h]->m_item_list[item_id[i]] != 0) {
				item_deplete_handler(client_h, item_id[i], false);
			}
		}
		m_game->send_notify_msg(0, client_h, Notify::SlateCreateFail, 0, 0, 0, 0);
		return;
	}

	for(int i = 0; i < 4; i++) {
		if (m_game->m_client_list[client_h]->m_item_list[item_id[i]] != 0) {
			item_deplete_handler(client_h, item_id[i], false);
		}
	}

	item = new CItem;

	int i = hb::server::random_util::dice(1, 1000);

	if (i < 50) { // Hp slate
		slate_type = 1;
		slate_colour = 32;
	}
	else if (i < 250) { // Bezerk slate
		slate_type = 2;
		slate_colour = 3;
	}
	else if (i < 750) { // Exp slate
		slate_type = 4;
		slate_colour = 7;
	}
	else if (i < 950) { // Mana slate
		slate_type = 3;
		slate_colour = 37;
	}
	else if (i < 1001) { // Hp slate
		slate_type = 1;
		slate_colour = 32;
	}

	m_game->send_notify_msg(0, client_h, Notify::SlateCreateSuccess, slate_type, 0, 0, 0);

	if (init_item_attr(item, 867) == false) {
		delete item;
		return;
	}
	else {
		item->set_touch_effect_type(TouchEffectType::ID);
		item->m_instance.touch_effect_value1 = static_cast<short>(hb::server::random_util::dice(1, 100000));
		item->m_instance.touch_effect_value2 = static_cast<short>(hb::server::random_util::dice(1, 100000));
		item->m_instance.touch_effect_value3 = (short)GameClock::GetTimeMS();

		item_log(ItemLogAction::get, client_h, -1, item);

		item->m_instance.special_effect_value2 = slate_type;
		item->m_instance.item_color = slate_colour;
		if (add_client_item_list(client_h, item, &erase_req)) {
			ret = send_item_notify_msg(client_h, Notify::ItemObtained, item, 0);
			if (erase_req == 1) delete item;
			switch (ret) {
			case sock::Event::QueueFull:
			case sock::Event::SocketError:
			case sock::Event::CriticalError:
			case sock::Event::SocketClosed:
				m_game->delete_client(client_h, true, true);
				return;
			}
		}
		else {
			m_game->m_map_list[m_game->m_client_list[client_h]->m_map_index]->set_item(m_game->m_client_list[client_h]->m_x, m_game->m_client_list[client_h]->m_y, item);
			hb::server::entity_stream::send_ground_item_event(*m_game, CommonEvent::ItemDrop, m_game->m_client_list[client_h]->m_map_index,
				m_game->m_client_list[client_h]->m_x, m_game->m_client_list[client_h]->m_y, item);
			ret = send_item_notify_msg(client_h, Notify::CannotCarryMoreItem, 0, 0);

			switch (ret) {
			case sock::Event::QueueFull:
			case sock::Event::SocketError:
			case sock::Event::CriticalError:
			case sock::Event::SocketClosed:
				m_game->delete_client(client_h, true, true);
				break;
			}
		}
	}
	return;
}

void ItemManager::set_slate_flag(int client_h, short type, bool flag)
{
	if (m_game->m_client_list[client_h] == 0) return;

	if (type == SlateClearNotify) {
		m_game->m_client_list[client_h]->m_status.slate_invincible = false;
		m_game->m_client_list[client_h]->m_status.slate_mana = false;
		m_game->m_client_list[client_h]->m_status.slate_exp = false;
		return;
	}

	if (flag) {
		if (type == 1) { // Invincible slate
			m_game->m_client_list[client_h]->m_status.slate_invincible = true;
		}
		else if (type == 3) { // Mana slate
			m_game->m_client_list[client_h]->m_status.slate_mana = true;
		}
		else if (type == 4) { // Exp slate
			m_game->m_client_list[client_h]->m_status.slate_exp = true;
		}
	}
	else {
		if (m_game->m_client_list[client_h]->m_status.slate_invincible) {
			m_game->m_client_list[client_h]->m_status.slate_invincible = false;
		}
		else if (m_game->m_client_list[client_h]->m_status.slate_mana) {
			m_game->m_client_list[client_h]->m_status.slate_mana = false;
		}
		else if (m_game->m_client_list[client_h]->m_status.slate_exp) {
			m_game->m_client_list[client_h]->m_status.slate_exp = false;
		}
	}

	hb::server::entity_stream::send_event_to_near_client_type_a(*m_game, client_h, hb::shared::owner_class::Player, Type::NullAction, 0, 0, 0);
}

void ItemManager::clear_exchange_status(int to_h)
{
	if ((to_h <= 0) || (to_h >= MaxClients)) return;
	if (m_game->m_client_list[to_h] == 0) return;

	if (m_game->m_client_list[to_h]->m_exchange_name)
		m_game->send_notify_msg(0, to_h, Notify::cancel_exchange_item, 0, 0, 0, 0, 0, 0,
			0, 0, 0, 0, 0);

	m_game->m_client_list[to_h]->m_initial_check_time = false;
	m_game->m_client_list[to_h]->m_alter_item_drop_index = 0;
	m_game->m_client_list[to_h]->m_exchange_h = 0;

	m_game->m_client_list[to_h]->m_is_exchange_mode = false;
	// 2.20 cleared the confirm here; without it a cancelled trade's confirm carried into the next one (HH-0272)
	reset_exchange_offers(to_h);

	std::memset(m_game->m_client_list[to_h]->m_exchange_name, 0, sizeof(m_game->m_client_list[to_h]->m_exchange_name));

}

void ItemManager::reset_exchange_offers(int client_h)
{
	CClient& client = *m_game->m_client_list[client_h];
	client.m_is_exchange_confirm = false;
	client.exchange_count = 0;
	for (int i = 0; i < CClient::max_exchange_items; i++)
	{
		client.m_exchange_item_id[i] = 0;
		client.m_exchange_item_index[i] = -1;
		client.m_exchange_item_amount[i] = 0;
		client.m_exchange_item_data[i] = {};
	}
}

/// <summary>Records an offer of a validated, occupied slot, as the partner is shown it.</summary>
/// <tags>exchange, trade</tags>
/// <remarks>The caller checks there is room.</remarks>
void ItemManager::record_exchange_offer(int client_h, int item_index, int amount)
{
	CClient& client = *m_game->m_client_list[client_h];
	const CItem& item = *client.m_item_list[item_index];
	const int offer = client.exchange_count++;
	client.m_exchange_item_index[offer] = static_cast<char>(item_index);
	client.m_exchange_item_amount[offer] = amount;
	client.m_exchange_item_id[offer] = item.m_id_num;
	client.m_exchange_item_data[offer] = item.m_instance;
}

/// <summary>Whether item_index is one of the slots the client has offered in its open exchange.</summary>
/// <tags>exchange, trade</tags>
/// <remarks>The client locks an offered slot, so an honest client never drops, gives, sells or uses one.</remarks>
bool ItemManager::is_offered_in_exchange(int client_h, int item_index) const
{
	const CClient& client = *m_game->m_client_list[client_h];
	if (!client.m_is_exchange_mode) return false;
	for (int i = 0; i < client.exchange_count; i++)
	{
		if (client.m_exchange_item_index[i] == item_index) return true;
	}
	return false;
}

namespace
{
	/// <summary>The fields the partner was shown or that make the item worth something, all but the count.</summary>
	bool same_instance_apart_from_count(const hb::shared::item::item_instance_data& a, const hb::shared::item::item_instance_data& b)
	{
		return (a.touch_effect_type == b.touch_effect_type) && (a.touch_effect_value1 == b.touch_effect_value1) &&
			(a.touch_effect_value2 == b.touch_effect_value2) && (a.touch_effect_value3 == b.touch_effect_value3) &&
			(a.special_effect_value1 == b.special_effect_value1) && (a.special_effect_value2 == b.special_effect_value2) &&
			(a.special_effect_value3 == b.special_effect_value3) && (a.cur_durability == b.cur_durability) &&
			(a.item_color == b.item_color) && (a.custom_made == b.custom_made) && (a.prefix_type == b.prefix_type) &&
			(a.prefix_value == b.prefix_value) && (a.secondary_type == b.secondary_type) &&
			(a.secondary_value == b.secondary_value) && (a.enchant_bonus == b.enchant_bonus);
	}
}

/// <summary>Whether every offered slot still holds the item recorded at offer time: same id and attributes, and for a stack at least the offered amount (the 2.20 rule), for a single item the same count.</summary>
/// <tags>exchange, trade</tags>
/// <remarks>An honest client cannot change an offered slot, since it locks it.</remarks>
bool ItemManager::exchange_offers_intact(int client_h) const
{
	const CClient& client = *m_game->m_client_list[client_h];
	for (int i = 0; i < client.exchange_count; i++)
	{
		const int index = client.m_exchange_item_index[i];
		if ((index < 0) || (index >= hb::shared::limits::MaxItems)) return false;
		const CItem* item = client.m_item_list[index];
		if ((item == nullptr) || (item->m_id_num != client.m_exchange_item_id[i])) return false;

		const hb::shared::item::item_instance_data& offered = client.m_exchange_item_data[i];
		if (!same_instance_apart_from_count(item->m_instance, offered)) return false;
		if (item->is_stackable())
		{
			if (item->m_instance.count < static_cast<uint64_t>(client.m_exchange_item_amount[i])) return false;
		}
		else if (item->m_instance.count != offered.count)
		{
			return false;
		}
	}
	return true;
}

/// <summary>Whether confirm empties the client's slot item_index: an offered single item, or a stack offered in full.</summary>
bool ItemManager::exchange_vacates_slot(int client_h, int item_index) const
{
	const CClient& client = *m_game->m_client_list[client_h];
	for (int i = 0; i < client.exchange_count; i++)
	{
		if (client.m_exchange_item_index[i] != item_index) continue;
		const CItem* item = client.m_item_list[item_index];
		return !item->is_stackable() || (item->m_instance.count <= static_cast<uint64_t>(client.m_exchange_item_amount[i]));
	}
	return false;
}

/// <summary>How many slots the client's offers vacate when the exchange goes through.</summary>
/// <tags>exchange, trade</tags>
int ItemManager::exchange_slots_vacated(int client_h) const
{
	const CClient& client = *m_game->m_client_list[client_h];
	int vacated = 0;
	for (int i = 0; i < client.exchange_count; i++)
	{
		if (exchange_vacates_slot(client_h, client.m_exchange_item_index[i])) vacated++;
	}
	return vacated;
}

/// <summary>How many new slots receiver_h needs for giver_h's offers.</summary>
/// <tags>exchange, trade</tags>
/// <remarks>A stack merges into any item of its id the receiver still holds (add_client_item_list), so it needs no slot; when the receiver's own offers leave first, a slot they vacate is no merge target. Two stacks of one id from the giver need one slot between them.</remarks>
int ItemManager::exchange_slots_needed(int giver_h, int receiver_h, bool receiver_offers_leave_first) const
{
	const CClient& giver = *m_game->m_client_list[giver_h];
	const CClient& receiver = *m_game->m_client_list[receiver_h];

	auto receiver_keeps_id = [&](short id_num)
	{
		for (int slot = 0; slot < hb::shared::limits::MaxItems; slot++)
		{
			const CItem* held = receiver.m_item_list[slot];
			if ((held == nullptr) || (held->m_id_num != id_num)) continue;
			if (receiver_offers_leave_first && exchange_vacates_slot(receiver_h, slot)) continue;
			return true;
		}
		return false;
	};

	short new_stack_ids[CClient::max_exchange_items]{};
	int new_stacks = 0;
	int needed = 0;
	for (int i = 0; i < giver.exchange_count; i++)
	{
		const CItem* item = giver.m_item_list[giver.m_exchange_item_index[i]];
		if (item->is_stackable())
		{
			if (receiver_keeps_id(item->m_id_num)) continue;
			if (std::find(new_stack_ids, new_stack_ids + new_stacks, item->m_id_num) != new_stack_ids + new_stacks) continue;
			new_stack_ids[new_stacks++] = item->m_id_num;
		}
		needed++;
	}
	return needed;
}

void ItemManager::cancel_exchange_item(int client_h)
{
	int ex_h;

	ex_h = m_game->m_client_list[client_h]->m_exchange_h;
	clear_exchange_status(ex_h);
	clear_exchange_status(client_h);
}

bool ItemManager::check_is_item_upgrade_success(int client_h, int item_index, int som_h, bool bonus)
{
	int value, prob, result;

	if (m_game->m_client_list[client_h]->m_item_list[som_h] == 0) return false;

	value = m_game->m_client_list[client_h]->m_item_list[item_index]->m_instance.enchant_bonus;

	switch (value) {
	case 0: prob = 30; break;  // +1 :90%     +1~+2
	case 1: prob = 25; break;  // +2 :80%      +3
	case 2: prob = 20; break;  // +3 :48%      +4 
	case 3: prob = 15; break;  // +4 :24%      +5
	case 4: prob = 10; break;  // +5 :9.6%     +6
	case 5: prob = 10; break;  // +6 :2.8%     +7
	case 6: prob = 8; break;  // +7 :0.57%    +8
	case 7: prob = 8; break;  // +8 :0.05%    +9
	case 8: prob = 5; break;  // +9 :0.004%   +10
	case 9: prob = 3; break;  // +10:0.00016%
	default: prob = 1; break;
	}

	if ((m_game->m_client_list[client_h]->m_item_list[item_index]->m_instance.custom_made) && (m_game->m_client_list[client_h]->m_item_list[item_index]->m_instance.special_effect_value2 > 100)) {
		if (prob > 20)
			prob += (m_game->m_client_list[client_h]->m_item_list[item_index]->m_instance.special_effect_value2 / 10);
		else if (prob > 7)
			prob += (m_game->m_client_list[client_h]->m_item_list[item_index]->m_instance.special_effect_value2 / 20);
		else
			prob += (m_game->m_client_list[client_h]->m_item_list[item_index]->m_instance.special_effect_value2 / 40);
	}
	if (bonus) prob *= 2;

	prob *= 100;
	result = hb::server::random_util::dice(1, 10000);

	if (prob >= result) {
		item_log(ItemLogAction::UpgradeSuccess, client_h, (int)-1, m_game->m_client_list[client_h]->m_item_list[item_index]);
		return true;
	}

	item_log(ItemLogAction::UpgradeFail, client_h, (int)-1, m_game->m_client_list[client_h]->m_item_list[item_index]);

	return false;
}

void ItemManager::reload_item_configs()
{
	hb::server::db::content_source configDb = hb::server::db::open_world_content();
	if (!configDb)
	{
		hb::logger::log("Item config reload failed: {} unavailable", hb::server::db::world_content_file());
		return;
	}

	for(int i = 0; i < MaxItemTypes; i++)
	{
		if (m_game->m_item_config_list[i] != 0)
		{
			delete m_game->m_item_config_list[i];
			m_game->m_item_config_list[i] = 0;
		}
	}

	if (!load_item_configs(configDb, m_game->m_item_config_list, MaxItemTypes))
	{
		hb::logger::log("Item config reload failed");
		return;
	}

	hb::server::config_distribution::build_magic_manual_index(*m_game);
	hb::server::config_distribution::compute_config_hashes(*m_game);
	hb::logger::log("Item configs reloaded successfully");
}

/// <summary>True when a Merien stone may upgrade this item on the given route (5 shields, 6 armor): not the Strong prefix and not one of the ids the upgrade refuses. Shared by the upgrade handler and the character load.</summary>
/// <tags>item upgrade, merien, durability</tags>
bool ItemManager::is_merien_upgradable(const CItem& item, int route)
{
	if (item.m_instance.prefix_type == static_cast<uint8_t>(hb::shared::item::AttributePrefixType::Strong)) return false;
	switch (route) {
	case 5:
		return item.m_id_num != 620;
	case 6:
		switch (item.m_id_num) {
		case 621: case 622:
		case 700: case 701: case 702: case 704: case 706: case 707: case 708:
		case 710: case 711: case 712: case 713:
		case 724: case 725: case 726: case 728: case 729: case 730: case 731:
			return false;
		default:
			return true;
		}
	default:
		return false;
	}
}

/// <summary>The Merien durability route an item takes in the upgrade handler: 5 for shields, 6 for armor, 0 when Merien gives it no durability bonus (other kinds, or an item the upgrade refuses).</summary>
/// <tags>item upgrade, merien, durability</tags>
int ItemManager::merien_durability_route(const CItem& item)
{
	int route = 0;
	if (item.get_item_sub_type() == hb::shared::item::item_sub_type::accessory) return 0;
	if (item.get_weapon_class() == hb::shared::item::weapon_class::bow) return 0;
	if (item.get_weapon_class() == hb::shared::item::weapon_class::wand) return 0;
	if (item.get_equip_pos() == EquipPos::LeftHand) route = 5;
	else if (item.get_item_sub_type() == hb::shared::item::item_sub_type::armor) route = 6;
	return (route != 0 && is_merien_upgradable(item, route)) ? route : 0;
}

void ItemManager::request_item_upgrade_handler(int client_h, int item_index)
{
	int item_x, item_y, so_m, so_x, som_h, sox_h, value; // v2.172
	double v1, v2, v3;
	short item_upgrade = 2;

	int bugint = 0;

	if (m_game->m_client_list[client_h] == 0) return;
	if ((item_index < 0) || (item_index >= hb::shared::limits::MaxItems)) return;
	if (m_game->m_client_list[client_h]->m_item_list[item_index] == 0) return;

	value = m_game->m_client_list[client_h]->m_item_list[item_index]->m_instance.enchant_bonus;
	if (value >= 15 || value < 0) {
		m_game->send_notify_msg(0, client_h, Notify::ItemUpgradeFail, 1, 0, 0, 0);
		return;
	}
	// The outcome every ItemAttributeChange below carries is read against this (the client once diffed its own copy).
	const int enchant_before = value;

	auto upgrade_ep = m_game->m_client_list[client_h]->m_item_list[item_index]->get_equip_pos();
	auto upgrade_wc = m_game->m_client_list[client_h]->m_item_list[item_index]->get_weapon_class();
	auto upgrade_ist = m_game->m_client_list[client_h]->m_item_list[item_index]->get_item_sub_type();
	int upgrade_route;
	if (upgrade_ist == hb::shared::item::item_sub_type::accessory)
		upgrade_route = 46; // pendants/accessories
	else if (upgrade_wc == hb::shared::item::weapon_class::bow)
		upgrade_route = 3;  // bows
	else if (upgrade_wc == hb::shared::item::weapon_class::wand)
		upgrade_route = 8;  // wands
	else if (upgrade_ep == EquipPos::LeftHand)
		upgrade_route = 5;  // shields
	else if (upgrade_ist == hb::shared::item::item_sub_type::weapon)
		upgrade_route = 1;  // melee weapons
	else if (upgrade_ist == hb::shared::item::item_sub_type::armor)
		upgrade_route = 6;  // armor
	else if (upgrade_ep == EquipPos::Back)
		upgrade_route = 13; // capes
	else
		upgrade_route = 0;

	switch (upgrade_route) {
	case 46: // Pendants/accessories
		if (m_game->m_client_list[client_h]->m_item_list[item_index]->get_item_type() != hb::shared::item::item_type::equipment)
		{
			m_game->send_notify_msg(0, client_h, Notify::ItemUpgradeFail, 2, 0, 0, 0);
			return; // Pendants are type Equip
		}
		if (m_game->m_client_list[client_h]->m_item_list[item_index]->m_equip_pos < 11)
		{
			m_game->send_notify_msg(0, client_h, Notify::ItemUpgradeFail, 2, 0, 0, 0);
			return; // Pendants are left finger or more
		}
		if (m_game->m_client_list[client_h]->m_item_list[item_index]->get_item_effect_type() != ItemEffectType::add_effect)
		{
			m_game->send_notify_msg(0, client_h, Notify::ItemUpgradeFail, 2, 0, 0, 0);
			return; // Pendants are EffectType add_effect
		}
		switch (m_game->m_client_list[client_h]->m_item_list[item_index]->m_item_effect_value1) {
		default: // Other items are not upgradable
			m_game->send_notify_msg(0, client_h, Notify::ItemUpgradeFail, 2, 0, 0, 0);
			return; // Pendants are EffectType 14

		case 16: // AngelicPendant(STR)
		case 17: // AngelicPendant(DEX)
		case 18: // AngelicPendant(INT)
		case 19: // AngelicPendant(MAG)
			if (m_game->m_client_list[client_h]->m_gizon_item_upgrade_left <= 0)
			{
				m_game->send_notify_msg(0, client_h, Notify::ItemUpgradeFail, 3, 0, 0, 0);
				return;
			}
			if (value >= 10)
			{
				m_game->send_notify_msg(0, client_h, Notify::ItemUpgradeFail, 3, 0, 0, 0);
				return;
			}
			switch (value) {
			case 0:	item_upgrade = 10; break;
			case 1: item_upgrade = 11; break;
			case 2: item_upgrade = 13; break;
			case 3: item_upgrade = 16; break;
			case 4: item_upgrade = 20; break;
			case 5: item_upgrade = 25; break;
			case 6: item_upgrade = 31; break;
			case 7: item_upgrade = 38; break;
			case 8: item_upgrade = 46; break;
			case 9: item_upgrade = 55; break;
			default:
				m_game->send_notify_msg(0, client_h, Notify::ItemUpgradeFail, 3, 0, 0, 0);
				return;
				break;
			}
			if ((m_game->m_client_list[client_h]->m_item_list[item_index]->m_instance.touch_effect_value1 != m_game->m_client_list[client_h]->m_char_id_num1)
				|| (m_game->m_client_list[client_h]->m_item_list[item_index]->m_instance.touch_effect_value2 != m_game->m_client_list[client_h]->m_char_id_num2)
				|| (m_game->m_client_list[client_h]->m_item_list[item_index]->m_instance.touch_effect_value3 != m_game->m_client_list[client_h]->m_char_id_num3))
			{
				m_game->send_notify_msg(0, client_h, Notify::ItemUpgradeFail, 2, 0, 0, 0);
				return;
			}
			if ((m_game->m_client_list[client_h]->m_gizon_item_upgrade_left - item_upgrade) < 0)
			{
				m_game->send_notify_msg(0, client_h, Notify::ItemUpgradeFail, 3, 0, 0, 0);
				return;
			}
			int dice_pta = hb::server::random_util::dice(1, 100);
			if (dice_pta <= 70)
			{
				m_game->m_client_list[client_h]->m_gizon_item_upgrade_left -= item_upgrade;
				m_game->send_notify_msg(0, client_h, Notify::GizonItemUpgradeLeft, m_game->m_client_list[client_h]->m_gizon_item_upgrade_left, 0, 0, 0);
				value++;
				if (value > 10) value = 10;
				m_game->m_client_list[client_h]->m_item_list[item_index]->m_instance.enchant_bonus = value;

				hb::server::notify_sender::send_item_attribute_change(*m_game, client_h, item_index, m_game->m_client_list[client_h]->m_item_list[item_index], enchant_before);
				item_log(ItemLogAction::UpgradeSuccess, client_h, (int)-1, m_game->m_client_list[client_h]->m_item_list[item_index]);
			}
			else
			{
				m_game->m_client_list[client_h]->m_gizon_item_upgrade_left--;
				m_game->send_notify_msg(0, client_h, Notify::GizonItemUpgradeLeft, m_game->m_client_list[client_h]->m_gizon_item_upgrade_left, 0, 0, 0);
				m_game->send_notify_msg(0, client_h, Notify::ItemUpgradeFail, 3, 0, 0, 0);
			}
			return;
			break;
		}
		break;

	case 1: // weapons upgrade
		switch (m_game->m_client_list[client_h]->m_item_list[item_index]->m_id_num) {
		case 703:
		case 709: // DarkKnightFlameberge 
		case 718: // DarkKnightGreatSword
		case 727: // DarkKnightFlamebergW
		case 736:
		case 737: // DarkKnightAxe
		case 745: // DarkKnightHammer
			if (m_game->m_client_list[client_h]->m_gizon_item_upgrade_left <= 0)
			{
				m_game->send_notify_msg(0, client_h, Notify::ItemUpgradeFail, 3, 0, 0, 0);
				return;
			}

			item_upgrade = (value * (value + 6) / 8) + 2;

			if ((m_game->m_client_list[client_h]->m_item_list[item_index]->m_instance.touch_effect_value1 != m_game->m_client_list[client_h]->m_char_id_num1) ||
				(m_game->m_client_list[client_h]->m_item_list[item_index]->m_instance.touch_effect_value2 != m_game->m_client_list[client_h]->m_char_id_num2) ||
				(m_game->m_client_list[client_h]->m_item_list[item_index]->m_instance.touch_effect_value3 != m_game->m_client_list[client_h]->m_char_id_num3))
			{
				if (value != 0) {
					m_game->send_notify_msg(0, client_h, Notify::ItemUpgradeFail, 2, 0, 0, 0);
					return;
				}
			}

			if ((m_game->m_client_list[client_h]->m_gizon_item_upgrade_left - item_upgrade) < 0)
			{
				m_game->send_notify_msg(0, client_h, Notify::ItemUpgradeFail, 3, 0, 0, 0);
				return;
			}

			m_game->m_client_list[client_h]->m_gizon_item_upgrade_left -= item_upgrade;

			m_game->send_notify_msg(0, client_h, Notify::GizonItemUpgradeLeft, m_game->m_client_list[client_h]->m_gizon_item_upgrade_left, 0, 0, 0);

			if ((value == 0) && m_game->m_client_list[client_h]->m_item_list[item_index]->m_id_num == 703)
			{
				item_x = m_game->m_client_list[client_h]->m_item_pos_list[item_index].x;
				item_y = m_game->m_client_list[client_h]->m_item_pos_list[item_index].y;

				delete m_game->m_client_list[client_h]->m_item_list[item_index];
				m_game->m_client_list[client_h]->m_item_list[item_index] = 0;

				m_game->m_client_list[client_h]->m_item_list[item_index] = new CItem;
				m_game->m_client_list[client_h]->m_item_pos_list[item_index].x = item_x;
				m_game->m_client_list[client_h]->m_item_pos_list[item_index].y = item_y;

				if (init_item_attr(m_game->m_client_list[client_h]->m_item_list[item_index], 709) == false) {
					hb::server::notify_sender::send_item_attribute_change(*m_game, client_h, item_index, m_game->m_client_list[client_h]->m_item_list[item_index], enchant_before);
					return;
				}

				m_game->m_client_list[client_h]->m_item_list[item_index]->set_touch_effect_type(TouchEffectType::UniqueOwner);
				m_game->m_client_list[client_h]->m_item_list[item_index]->m_instance.touch_effect_value1 = m_game->m_client_list[client_h]->m_char_id_num1;
				m_game->m_client_list[client_h]->m_item_list[item_index]->m_instance.touch_effect_value2 = m_game->m_client_list[client_h]->m_char_id_num2;
				m_game->m_client_list[client_h]->m_item_list[item_index]->m_instance.touch_effect_value3 = m_game->m_client_list[client_h]->m_char_id_num3;

				value += 1;
				if (value > 15) value = 15;
				m_game->m_client_list[client_h]->m_item_list[item_index]->m_instance.enchant_bonus = value;


				hb::server::notify_sender::send_gizon_item_change(*m_game, client_h, item_index, m_game->m_client_list[client_h]->m_item_list[item_index]);
				item_log(ItemLogAction::UpgradeSuccess, client_h, (int)-1, m_game->m_client_list[client_h]->m_item_list[item_index]);
				break;

			}
			else if ((value == 0) && (m_game->m_client_list[client_h]->m_item_list[item_index]->m_id_num == 709))
			{

				item_x = m_game->m_client_list[client_h]->m_item_pos_list[item_index].x;
				item_y = m_game->m_client_list[client_h]->m_item_pos_list[item_index].y;

				delete m_game->m_client_list[client_h]->m_item_list[item_index];
				m_game->m_client_list[client_h]->m_item_list[item_index] = 0;

				m_game->m_client_list[client_h]->m_item_list[item_index] = new CItem;
				m_game->m_client_list[client_h]->m_item_pos_list[item_index].x = item_x;
				m_game->m_client_list[client_h]->m_item_pos_list[item_index].y = item_y;

				if (init_item_attr(m_game->m_client_list[client_h]->m_item_list[item_index], 709) == false) {
					hb::server::notify_sender::send_item_attribute_change(*m_game, client_h, item_index, m_game->m_client_list[client_h]->m_item_list[item_index], enchant_before);
					return;
				}

				m_game->m_client_list[client_h]->m_item_list[item_index]->set_touch_effect_type(TouchEffectType::UniqueOwner);
				m_game->m_client_list[client_h]->m_item_list[item_index]->m_instance.touch_effect_value1 = m_game->m_client_list[client_h]->m_char_id_num1;
				m_game->m_client_list[client_h]->m_item_list[item_index]->m_instance.touch_effect_value2 = m_game->m_client_list[client_h]->m_char_id_num2;
				m_game->m_client_list[client_h]->m_item_list[item_index]->m_instance.touch_effect_value3 = m_game->m_client_list[client_h]->m_char_id_num3;

				value += 1;
				if (value > 15) value = 15;
				m_game->m_client_list[client_h]->m_item_list[item_index]->m_instance.enchant_bonus = value;


				hb::server::notify_sender::send_gizon_item_change(*m_game, client_h, item_index, m_game->m_client_list[client_h]->m_item_list[item_index]);

				item_log(ItemLogAction::UpgradeSuccess, client_h, (int)-1, m_game->m_client_list[client_h]->m_item_list[item_index]);
				break;
			}
			else if ((value == 0) && (m_game->m_client_list[client_h]->m_item_list[item_index]->m_id_num == 745))
			{

				item_x = m_game->m_client_list[client_h]->m_item_pos_list[item_index].x;
				item_y = m_game->m_client_list[client_h]->m_item_pos_list[item_index].y;

				delete m_game->m_client_list[client_h]->m_item_list[item_index];
				m_game->m_client_list[client_h]->m_item_list[item_index] = 0;

				m_game->m_client_list[client_h]->m_item_list[item_index] = new CItem;
				m_game->m_client_list[client_h]->m_item_pos_list[item_index].x = item_x;
				m_game->m_client_list[client_h]->m_item_pos_list[item_index].y = item_y;

				if (init_item_attr(m_game->m_client_list[client_h]->m_item_list[item_index], 745) == false) {
					hb::server::notify_sender::send_item_attribute_change(*m_game, client_h, item_index, m_game->m_client_list[client_h]->m_item_list[item_index], enchant_before);
					return;
				}

				m_game->m_client_list[client_h]->m_item_list[item_index]->set_touch_effect_type(TouchEffectType::UniqueOwner);
				m_game->m_client_list[client_h]->m_item_list[item_index]->m_instance.touch_effect_value1 = m_game->m_client_list[client_h]->m_char_id_num1;
				m_game->m_client_list[client_h]->m_item_list[item_index]->m_instance.touch_effect_value2 = m_game->m_client_list[client_h]->m_char_id_num2;
				m_game->m_client_list[client_h]->m_item_list[item_index]->m_instance.touch_effect_value3 = m_game->m_client_list[client_h]->m_char_id_num3;

				value += 1;
				if (value > 15) value = 15;
				m_game->m_client_list[client_h]->m_item_list[item_index]->m_instance.enchant_bonus = value;


				hb::server::notify_sender::send_gizon_item_change(*m_game, client_h, item_index, m_game->m_client_list[client_h]->m_item_list[item_index]);

				item_log(ItemLogAction::UpgradeSuccess, client_h, (int)-1, m_game->m_client_list[client_h]->m_item_list[item_index]);
				break;
			}
			else if ((value == 0) && (m_game->m_client_list[client_h]->m_item_list[item_index]->m_id_num == 737))
			{

				item_x = m_game->m_client_list[client_h]->m_item_pos_list[item_index].x;
				item_y = m_game->m_client_list[client_h]->m_item_pos_list[item_index].y;

				delete m_game->m_client_list[client_h]->m_item_list[item_index];
				m_game->m_client_list[client_h]->m_item_list[item_index] = 0;

				m_game->m_client_list[client_h]->m_item_list[item_index] = new CItem;
				m_game->m_client_list[client_h]->m_item_pos_list[item_index].x = item_x;
				m_game->m_client_list[client_h]->m_item_pos_list[item_index].y = item_y;

				if (init_item_attr(m_game->m_client_list[client_h]->m_item_list[item_index], 737) == false) {
					hb::server::notify_sender::send_item_attribute_change(*m_game, client_h, item_index, m_game->m_client_list[client_h]->m_item_list[item_index], enchant_before);
					return;
				}

				m_game->m_client_list[client_h]->m_item_list[item_index]->set_touch_effect_type(TouchEffectType::UniqueOwner);
				m_game->m_client_list[client_h]->m_item_list[item_index]->m_instance.touch_effect_value1 = m_game->m_client_list[client_h]->m_char_id_num1;
				m_game->m_client_list[client_h]->m_item_list[item_index]->m_instance.touch_effect_value2 = m_game->m_client_list[client_h]->m_char_id_num2;
				m_game->m_client_list[client_h]->m_item_list[item_index]->m_instance.touch_effect_value3 = m_game->m_client_list[client_h]->m_char_id_num3;

				value += 1;
				if (value > 15) value = 15;
				m_game->m_client_list[client_h]->m_item_list[item_index]->m_instance.enchant_bonus = value;


				hb::server::notify_sender::send_gizon_item_change(*m_game, client_h, item_index, m_game->m_client_list[client_h]->m_item_list[item_index]);

				item_log(ItemLogAction::UpgradeSuccess, client_h, (int)-1, m_game->m_client_list[client_h]->m_item_list[item_index]);
				break;
			}
			else
			{
				value += 1;
				if (value > 15) value = 15;
				m_game->m_client_list[client_h]->m_item_list[item_index]->m_instance.enchant_bonus = value;

				hb::server::notify_sender::send_item_attribute_change(*m_game, client_h, item_index, m_game->m_client_list[client_h]->m_item_list[item_index], enchant_before);
				item_log(ItemLogAction::UpgradeSuccess, client_h, (int)-1, m_game->m_client_list[client_h]->m_item_list[item_index]);
			}
			break;

		default:

			if (m_game->m_client_list[client_h]->m_item_list[item_index]->m_instance.prefix_type == static_cast<uint8_t>(hb::shared::item::AttributePrefixType::Ancient)) {
					m_game->send_notify_msg(0, client_h, Notify::ItemUpgradeFail, 2, 0, 0, 0);
					return;
			}
			so_x = so_m = 0;
			for(int i = 0; i < hb::shared::limits::MaxItems; i++)
				if (m_game->m_client_list[client_h]->m_item_list[i] != 0) {
					switch (m_game->m_client_list[client_h]->m_item_list[i]->m_id_num) {
					case 656: so_x++; sox_h = i; break;
					case 657: so_m++; som_h = i; break;
					}
				}
			if (so_x > 0) {
				if (check_is_item_upgrade_success(client_h, item_index, sox_h) == false) {
					hb::server::notify_sender::send_item_attribute_change(*m_game, client_h, item_index, m_game->m_client_list[client_h]->m_item_list[item_index], enchant_before);
					value = m_game->m_client_list[client_h]->m_item_list[item_index]->m_instance.enchant_bonus; // v2.172
					if (value >= 1) item_deplete_handler(client_h, item_index, false);
					item_deplete_handler(client_h, sox_h, false);
					return;
				}

				if (m_game->m_client_list[client_h]->m_item_list[item_index]->m_instance.custom_made) {
					value++;
					if (value > 10)
						value = 10;
					else {
						m_game->m_client_list[client_h]->m_item_list[item_index]->m_instance.enchant_bonus = value;
		
						item_deplete_handler(client_h, sox_h, false);
					}
				}
				else {
					value++;
					if (value > 7)
						value = 7;
					else {
						m_game->m_client_list[client_h]->m_item_list[item_index]->m_instance.enchant_bonus = value;
		
						item_deplete_handler(client_h, sox_h, false);
					}
				}
			}

			hb::server::notify_sender::send_item_attribute_change(*m_game, client_h, item_index, m_game->m_client_list[client_h]->m_item_list[item_index], enchant_before);
			break;
		}
		break;

	case 3:
		hb::server::notify_sender::send_item_attribute_change(*m_game, client_h, item_index, m_game->m_client_list[client_h]->m_item_list[item_index], enchant_before);
		break;

	case 5:
		if (!is_merien_upgradable(*m_game->m_client_list[client_h]->m_item_list[item_index], 5)) {
			m_game->send_notify_msg(0, client_h, Notify::ItemUpgradeFail, 2, 0, 0, 0);
			return;
		}

		so_x = so_m = 0;
		for(int i = 0; i < hb::shared::limits::MaxItems; i++)
			if (m_game->m_client_list[client_h]->m_item_list[i] != 0) {
				switch (m_game->m_client_list[client_h]->m_item_list[i]->m_id_num) {
				case 656: so_x++; sox_h = i; break;
				case 657: so_m++; som_h = i; break;
				}
			}

		if (so_m > 0) {
			if (check_is_item_upgrade_success(client_h, item_index, som_h, true) == false) {
				hb::server::notify_sender::send_item_attribute_change(*m_game, client_h, item_index, m_game->m_client_list[client_h]->m_item_list[item_index], enchant_before);
				value = m_game->m_client_list[client_h]->m_item_list[item_index]->m_instance.enchant_bonus; // v2.172
				if (value >= 1) item_deplete_handler(client_h, item_index, false);
				item_deplete_handler(client_h, som_h, false);
				return;
			}

			value++;
			if (value > merien_max_level)
				value = merien_max_level;
			else {
				m_game->m_client_list[client_h]->m_item_list[item_index]->m_instance.enchant_bonus = value;


				if (m_game->m_client_list[client_h]->m_item_list[item_index]->m_instance.custom_made) {
					// +20%
					v1 = (double)m_game->m_client_list[client_h]->m_item_list[item_index]->m_durability;
					v2 = 0.2f * v1;
					v3 = v1 + v2;
				}
				else {
					// +15%
					v1 = (double)m_game->m_client_list[client_h]->m_item_list[item_index]->m_durability;
					v2 = 0.15f * v1;
					v3 = v1 + v2;
				}
				m_game->m_client_list[client_h]->m_item_list[item_index]->m_instance.special_effect_value1 = (short)v3;
				if (m_game->m_client_list[client_h]->m_item_list[item_index]->m_instance.special_effect_value1 < 0)
					m_game->m_client_list[client_h]->m_item_list[item_index]->m_instance.special_effect_value1 = m_game->m_client_list[client_h]->m_item_list[item_index]->m_durability;

				m_game->m_client_list[client_h]->m_item_list[item_index]->m_durability = m_game->m_client_list[client_h]->m_item_list[item_index]->m_instance.special_effect_value1;
				item_deplete_handler(client_h, som_h, false);
			}
		}
		hb::server::notify_sender::send_item_attribute_change(*m_game, client_h, item_index, m_game->m_client_list[client_h]->m_item_list[item_index], enchant_before);
		break;

	case 6: // armors upgrade
		if (!is_merien_upgradable(*m_game->m_client_list[client_h]->m_item_list[item_index], 6)) {
			m_game->send_notify_msg(0, client_h, Notify::ItemUpgradeFail, 2, 0, 0, 0);
			return;
		}
		{
			so_x = so_m = 0;
			for(int i = 0; i < hb::shared::limits::MaxItems; i++)
				if (m_game->m_client_list[client_h]->m_item_list[i] != 0) {
					switch (m_game->m_client_list[client_h]->m_item_list[i]->m_id_num) {
					case 656: so_x++; sox_h = i; break;
					case 657: so_m++; som_h = i; break;
					}
				}
			if (so_m > 0) {
				if (check_is_item_upgrade_success(client_h, item_index, som_h, true) == false) {
					hb::server::notify_sender::send_item_attribute_change(*m_game, client_h, item_index, m_game->m_client_list[client_h]->m_item_list[item_index], enchant_before);
					value = m_game->m_client_list[client_h]->m_item_list[item_index]->m_instance.enchant_bonus;
					if (value >= 1) item_deplete_handler(client_h, item_index, false);
					item_deplete_handler(client_h, som_h, false);
					return;
				}
				value++;
				if (value > merien_max_level)
					value = merien_max_level;
				else {
					m_game->m_client_list[client_h]->m_item_list[item_index]->m_instance.enchant_bonus = value;
	

					if (m_game->m_client_list[client_h]->m_item_list[item_index]->m_instance.custom_made) {
						v1 = (double)m_game->m_client_list[client_h]->m_item_list[item_index]->m_durability;
						v2 = 0.2f * v1;
						v3 = v1 + v2;
					}
					else {
						v1 = (double)m_game->m_client_list[client_h]->m_item_list[item_index]->m_durability;
						v2 = 0.15f * v1;
						v3 = v1 + v2;
					}
					m_game->m_client_list[client_h]->m_item_list[item_index]->m_instance.special_effect_value1 = (short)v3;
					if (m_game->m_client_list[client_h]->m_item_list[item_index]->m_instance.special_effect_value1 < 0)
						m_game->m_client_list[client_h]->m_item_list[item_index]->m_instance.special_effect_value1 = m_game->m_client_list[client_h]->m_item_list[item_index]->m_durability;

					m_game->m_client_list[client_h]->m_item_list[item_index]->m_durability = m_game->m_client_list[client_h]->m_item_list[item_index]->m_instance.special_effect_value1;
					item_deplete_handler(client_h, som_h, false);
				}
			}
			hb::server::notify_sender::send_item_attribute_change(*m_game, client_h, item_index, m_game->m_client_list[client_h]->m_item_list[item_index], enchant_before);
			break;
		}
		break;

	case 8: // wands upgrade 
		switch (m_game->m_client_list[client_h]->m_item_list[item_index]->m_id_num) {
		case 291: // MagicWand(LLF)

		case 714:
		case 732:
		case 738:
		case 746:

			if ((m_game->m_client_list[client_h]->m_item_list[item_index]->m_instance.touch_effect_value1 != m_game->m_client_list[client_h]->m_char_id_num1) ||
				(m_game->m_client_list[client_h]->m_item_list[item_index]->m_instance.touch_effect_value2 != m_game->m_client_list[client_h]->m_char_id_num2) ||
				(m_game->m_client_list[client_h]->m_item_list[item_index]->m_instance.touch_effect_value3 != m_game->m_client_list[client_h]->m_char_id_num3))
			{
				if (value != 0) {
					m_game->send_notify_msg(0, client_h, Notify::ItemUpgradeFail, 2, 0, 0, 0);
					return;
				}
			}

			if (m_game->m_client_list[client_h]->m_gizon_item_upgrade_left <= 0)
			{
				m_game->send_notify_msg(0, client_h, Notify::ItemUpgradeFail, 3, 0, 0, 0);
				return;
			}
			item_upgrade = (value * (value + 6) / 8) + 2;

			if ((m_game->m_client_list[client_h]->m_gizon_item_upgrade_left - item_upgrade) < 0)
			{
				m_game->send_notify_msg(0, client_h, Notify::ItemUpgradeFail, 3, 0, 0, 0);
				return;
			}

			m_game->m_client_list[client_h]->m_gizon_item_upgrade_left -= item_upgrade;
			m_game->send_notify_msg(0, client_h, Notify::GizonItemUpgradeLeft, m_game->m_client_list[client_h]->m_gizon_item_upgrade_left, 0, 0, 0);

			if (value == 0) {
				m_game->m_client_list[client_h]->m_item_list[item_index]->set_touch_effect_type(TouchEffectType::UniqueOwner);
				m_game->m_client_list[client_h]->m_item_list[item_index]->m_instance.touch_effect_value1 = m_game->m_client_list[client_h]->m_char_id_num1;
				m_game->m_client_list[client_h]->m_item_list[item_index]->m_instance.touch_effect_value2 = m_game->m_client_list[client_h]->m_char_id_num2;
				m_game->m_client_list[client_h]->m_item_list[item_index]->m_instance.touch_effect_value3 = m_game->m_client_list[client_h]->m_char_id_num3;
			}

			if ((value == 11) && ((m_game->m_client_list[client_h]->m_item_list[item_index]->m_id_num == 714) || (m_game->m_client_list[client_h]->m_item_list[item_index]->m_id_num == 738)))
			{
				item_x = m_game->m_client_list[client_h]->m_item_pos_list[item_index].x;
				item_y = m_game->m_client_list[client_h]->m_item_pos_list[item_index].y;

				delete m_game->m_client_list[client_h]->m_item_list[item_index];
				m_game->m_client_list[client_h]->m_item_list[item_index] = 0;

				m_game->m_client_list[client_h]->m_item_list[item_index] = new CItem;

				m_game->m_client_list[client_h]->m_item_pos_list[item_index].x = item_x;
				m_game->m_client_list[client_h]->m_item_pos_list[item_index].y = item_y;

				if (init_item_attr(m_game->m_client_list[client_h]->m_item_list[item_index], 738) == false) {
					hb::server::notify_sender::send_item_attribute_change(*m_game, client_h, item_index, m_game->m_client_list[client_h]->m_item_list[item_index], enchant_before);
					return;
				}

				m_game->m_client_list[client_h]->m_item_list[item_index]->set_touch_effect_type(TouchEffectType::UniqueOwner);
				m_game->m_client_list[client_h]->m_item_list[item_index]->m_instance.touch_effect_value1 = m_game->m_client_list[client_h]->m_char_id_num1;
				m_game->m_client_list[client_h]->m_item_list[item_index]->m_instance.touch_effect_value2 = m_game->m_client_list[client_h]->m_char_id_num2;
				m_game->m_client_list[client_h]->m_item_list[item_index]->m_instance.touch_effect_value3 = m_game->m_client_list[client_h]->m_char_id_num3;

				value += 1;
				if (value > 15) value = 15;
				m_game->m_client_list[client_h]->m_item_list[item_index]->m_instance.enchant_bonus = value;


				hb::server::notify_sender::send_gizon_item_change(*m_game, client_h, item_index, m_game->m_client_list[client_h]->m_item_list[item_index]);
				item_log(ItemLogAction::UpgradeSuccess, client_h, (int)-1, m_game->m_client_list[client_h]->m_item_list[item_index]);
				break;

			}
			else if ((value == 15) && (m_game->m_client_list[client_h]->m_item_list[item_index]->m_id_num == 738))
			{
				item_x = m_game->m_client_list[client_h]->m_item_pos_list[item_index].x;
				item_y = m_game->m_client_list[client_h]->m_item_pos_list[item_index].y;

				delete m_game->m_client_list[client_h]->m_item_list[item_index];
				m_game->m_client_list[client_h]->m_item_list[item_index] = 0;

				m_game->m_client_list[client_h]->m_item_list[item_index] = new CItem;

				m_game->m_client_list[client_h]->m_item_pos_list[item_index].x = item_x;
				m_game->m_client_list[client_h]->m_item_pos_list[item_index].y = item_y;

				if (init_item_attr(m_game->m_client_list[client_h]->m_item_list[item_index], 746) == false) {
					hb::server::notify_sender::send_item_attribute_change(*m_game, client_h, item_index, m_game->m_client_list[client_h]->m_item_list[item_index], enchant_before);
					return;
				}

				m_game->m_client_list[client_h]->m_item_list[item_index]->set_touch_effect_type(TouchEffectType::UniqueOwner);
				m_game->m_client_list[client_h]->m_item_list[item_index]->m_instance.touch_effect_value1 = m_game->m_client_list[client_h]->m_char_id_num1;
				m_game->m_client_list[client_h]->m_item_list[item_index]->m_instance.touch_effect_value2 = m_game->m_client_list[client_h]->m_char_id_num2;
				m_game->m_client_list[client_h]->m_item_list[item_index]->m_instance.touch_effect_value3 = m_game->m_client_list[client_h]->m_char_id_num3;

				value += 1;
				if (value > 15) value = 15;
				m_game->m_client_list[client_h]->m_item_list[item_index]->m_instance.enchant_bonus = value;


				hb::server::notify_sender::send_gizon_item_change(*m_game, client_h, item_index, m_game->m_client_list[client_h]->m_item_list[item_index]);
				item_log(ItemLogAction::UpgradeSuccess, client_h, (int)-1, m_game->m_client_list[client_h]->m_item_list[item_index]);
				break;

			}
			else if ((value == 15) && (m_game->m_client_list[client_h]->m_item_list[item_index]->m_id_num == 746))
			{
				item_x = m_game->m_client_list[client_h]->m_item_pos_list[item_index].x;
				item_y = m_game->m_client_list[client_h]->m_item_pos_list[item_index].y;

				delete m_game->m_client_list[client_h]->m_item_list[item_index];
				m_game->m_client_list[client_h]->m_item_list[item_index] = 0;

				m_game->m_client_list[client_h]->m_item_list[item_index] = new CItem;

				m_game->m_client_list[client_h]->m_item_pos_list[item_index].x = item_x;
				m_game->m_client_list[client_h]->m_item_pos_list[item_index].y = item_y;

				if (init_item_attr(m_game->m_client_list[client_h]->m_item_list[item_index], 892) == false) {
					hb::server::notify_sender::send_item_attribute_change(*m_game, client_h, item_index, m_game->m_client_list[client_h]->m_item_list[item_index], enchant_before);
					return;
				}

				m_game->m_client_list[client_h]->m_item_list[item_index]->set_touch_effect_type(TouchEffectType::UniqueOwner);
				m_game->m_client_list[client_h]->m_item_list[item_index]->m_instance.touch_effect_value1 = m_game->m_client_list[client_h]->m_char_id_num1;
				m_game->m_client_list[client_h]->m_item_list[item_index]->m_instance.touch_effect_value2 = m_game->m_client_list[client_h]->m_char_id_num2;
				m_game->m_client_list[client_h]->m_item_list[item_index]->m_instance.touch_effect_value3 = m_game->m_client_list[client_h]->m_char_id_num3;

				value += 1;
				if (value > 15) value = 15;
				m_game->m_client_list[client_h]->m_item_list[item_index]->m_instance.enchant_bonus = value;


				hb::server::notify_sender::send_gizon_item_change(*m_game, client_h, item_index, m_game->m_client_list[client_h]->m_item_list[item_index]);
				item_log(ItemLogAction::UpgradeSuccess, client_h, (int)-1, m_game->m_client_list[client_h]->m_item_list[item_index]);
				break;

			}
			else
			{
				value += 1;
				if (value > 15) value = 15;
				m_game->m_client_list[client_h]->m_item_list[item_index]->m_instance.enchant_bonus = value;

				hb::server::notify_sender::send_item_attribute_change(*m_game, client_h, item_index, m_game->m_client_list[client_h]->m_item_list[item_index], enchant_before);
				item_log(ItemLogAction::UpgradeSuccess, client_h, (int)-1, m_game->m_client_list[client_h]->m_item_list[item_index]);
				break;
			}

		default:
			so_x = so_m = 0;
			for(int i = 0; i < hb::shared::limits::MaxItems; i++)
				if (m_game->m_client_list[client_h]->m_item_list[i] != 0) {
					switch (m_game->m_client_list[client_h]->m_item_list[i]->m_id_num) {
					case 656: so_x++; sox_h = i; break;
					case 657: so_m++; som_h = i; break;
					}
				}
			if (so_x > 0) {
				if (check_is_item_upgrade_success(client_h, item_index, sox_h) == false) {
					hb::server::notify_sender::send_item_attribute_change(*m_game, client_h, item_index, m_game->m_client_list[client_h]->m_item_list[item_index], enchant_before);
					value = m_game->m_client_list[client_h]->m_item_list[item_index]->m_instance.enchant_bonus; // v2.172
					if (value >= 1) item_deplete_handler(client_h, item_index, false);
					item_deplete_handler(client_h, sox_h, false);
					return;
				}

				value++;
				if (value > 7)
					value = 7;
				else {
					m_game->m_client_list[client_h]->m_item_list[item_index]->m_instance.enchant_bonus = value;
	
					item_deplete_handler(client_h, sox_h, false);
				}
			}

			hb::server::notify_sender::send_item_attribute_change(*m_game, client_h, item_index, m_game->m_client_list[client_h]->m_item_list[item_index], enchant_before);

			break;
		}
		break;

	case 13:
		switch (m_game->m_client_list[client_h]->m_item_list[item_index]->m_id_num) {
		case 400:
		case 401:
			so_x = so_m = 0;
			for(int i = 0; i < hb::shared::limits::MaxItems; i++)
				if (m_game->m_client_list[client_h]->m_item_list[i] != 0) {
					switch (m_game->m_client_list[client_h]->m_item_list[i]->m_id_num) {
					case 656: so_x++; sox_h = i; break;
					case 657: so_m++; som_h = i; break;
					}
				}

			if (so_m < 1) {
				return;
			}

			bugint = m_game->m_client_list[client_h]->m_item_list[item_index]->m_id_num;
			if ((m_game->m_client_list[client_h]->m_item_list[item_index]->m_instance.touch_effect_value1 != m_game->m_client_list[client_h]->m_char_id_num1) ||
				(m_game->m_client_list[client_h]->m_item_list[item_index]->m_instance.touch_effect_value2 != m_game->m_client_list[client_h]->m_char_id_num2) ||
				(m_game->m_client_list[client_h]->m_item_list[item_index]->m_instance.touch_effect_value3 != m_game->m_client_list[client_h]->m_char_id_num3))
			{
				m_game->send_notify_msg(0, client_h, Notify::ItemUpgradeFail, 2, 0, 0, 0);
				return;
			}

			if ((m_game->m_client_list[client_h]->m_contribution < 50) || (m_game->m_client_list[client_h]->m_enemy_kill_count < 50))
			{
				m_game->send_notify_msg(0, client_h, Notify::ItemUpgradeFail, 3, 0, 0, 0);
				return;
			}

			m_game->m_client_list[client_h]->m_contribution -= 50;
			m_game->m_client_list[client_h]->m_enemy_kill_count -= 50;
			m_game->send_notify_msg(0, client_h, Notify::EnemyKills, m_game->m_client_list[client_h]->m_enemy_kill_count, 0, 0, 0);

			if (value == 0)
			{
				item_x = m_game->m_client_list[client_h]->m_item_pos_list[item_index].x;
				item_y = m_game->m_client_list[client_h]->m_item_pos_list[item_index].y;

				delete m_game->m_client_list[client_h]->m_item_list[item_index];
				m_game->m_client_list[client_h]->m_item_list[item_index] = 0;

				m_game->m_client_list[client_h]->m_item_list[item_index] = new CItem;

				m_game->m_client_list[client_h]->m_item_pos_list[item_index].x = item_x;
				m_game->m_client_list[client_h]->m_item_pos_list[item_index].y = item_y;

				if (bugint == 400) {
					if (init_item_attr(m_game->m_client_list[client_h]->m_item_list[item_index], 427) == false) {
						hb::server::notify_sender::send_item_attribute_change(*m_game, client_h, item_index, m_game->m_client_list[client_h]->m_item_list[item_index], enchant_before);
						return;
					}
				}
				else {
					if (init_item_attr(m_game->m_client_list[client_h]->m_item_list[item_index], 428) == false) {
						hb::server::notify_sender::send_item_attribute_change(*m_game, client_h, item_index, m_game->m_client_list[client_h]->m_item_list[item_index], enchant_before);
						return;
					}
				}

				m_game->m_client_list[client_h]->m_item_list[item_index]->set_touch_effect_type(TouchEffectType::UniqueOwner);
				m_game->m_client_list[client_h]->m_item_list[item_index]->m_instance.touch_effect_value1 = m_game->m_client_list[client_h]->m_char_id_num1;
				m_game->m_client_list[client_h]->m_item_list[item_index]->m_instance.touch_effect_value2 = m_game->m_client_list[client_h]->m_char_id_num2;
				m_game->m_client_list[client_h]->m_item_list[item_index]->m_instance.touch_effect_value3 = m_game->m_client_list[client_h]->m_char_id_num3;

				item_deplete_handler(client_h, som_h, false);

				hb::server::notify_sender::send_gizon_item_change(*m_game, client_h, item_index, m_game->m_client_list[client_h]->m_item_list[item_index]);
				item_log(ItemLogAction::UpgradeSuccess, client_h, (int)-1, m_game->m_client_list[client_h]->m_item_list[item_index]);
				break;

			}

		default: break;
		}
		break;

	default:
		hb::server::notify_sender::send_item_attribute_change(*m_game, client_h, item_index, m_game->m_client_list[client_h]->m_item_list[item_index], enchant_before);
		break;
	}
}

char ItemManager::check_hero_item_equipped(int client_h)
{
	short hero_leggings, hero_hauberk, hero_armor, hero_helm;

	if (m_game->m_client_list[client_h] == 0) return 0;

	hero_helm = m_game->m_client_list[client_h]->m_item_equipment_status[to_int(EquipPos::Head)];
	hero_armor = m_game->m_client_list[client_h]->m_item_equipment_status[to_int(EquipPos::Body)];
	hero_hauberk = m_game->m_client_list[client_h]->m_item_equipment_status[to_int(EquipPos::Arms)];
	hero_leggings = m_game->m_client_list[client_h]->m_item_equipment_status[to_int(EquipPos::Leggings)];

	if ((hero_helm < 0) || (hero_leggings < 0) || (hero_armor < 0) || (hero_hauberk < 0)) return 0;

	if (m_game->m_client_list[client_h]->m_item_list[hero_helm] == 0) return 0;
	if (m_game->m_client_list[client_h]->m_item_list[hero_leggings] == 0) return 0;
	if (m_game->m_client_list[client_h]->m_item_list[hero_armor] == 0) return 0;
	if (m_game->m_client_list[client_h]->m_item_list[hero_hauberk] == 0) return 0;

	if ((m_game->m_client_list[client_h]->m_item_list[hero_helm]->m_id_num == 403) &&
		(m_game->m_client_list[client_h]->m_item_list[hero_armor]->m_id_num == 411) &&
		(m_game->m_client_list[client_h]->m_item_list[hero_hauberk]->m_id_num == 419) &&
		(m_game->m_client_list[client_h]->m_item_list[hero_leggings]->m_id_num == 423)) return 1;

	if ((m_game->m_client_list[client_h]->m_item_list[hero_helm]->m_id_num == 407) &&
		(m_game->m_client_list[client_h]->m_item_list[hero_armor]->m_id_num == 415) &&
		(m_game->m_client_list[client_h]->m_item_list[hero_hauberk]->m_id_num == 419) &&
		(m_game->m_client_list[client_h]->m_item_list[hero_leggings]->m_id_num == 423)) return 2;

	if ((m_game->m_client_list[client_h]->m_item_list[hero_helm]->m_id_num == 404) &&
		(m_game->m_client_list[client_h]->m_item_list[hero_armor]->m_id_num == 412) &&
		(m_game->m_client_list[client_h]->m_item_list[hero_hauberk]->m_id_num == 420) &&
		(m_game->m_client_list[client_h]->m_item_list[hero_leggings]->m_id_num == 424)) return 1;

	if ((m_game->m_client_list[client_h]->m_item_list[hero_helm]->m_id_num == 408) &&
		(m_game->m_client_list[client_h]->m_item_list[hero_armor]->m_id_num == 416) &&
		(m_game->m_client_list[client_h]->m_item_list[hero_hauberk]->m_id_num == 420) &&
		(m_game->m_client_list[client_h]->m_item_list[hero_leggings]->m_id_num == 424)) return 2;

	if ((m_game->m_client_list[client_h]->m_item_list[hero_helm]->m_id_num == 405) &&
		(m_game->m_client_list[client_h]->m_item_list[hero_armor]->m_id_num == 413) &&
		(m_game->m_client_list[client_h]->m_item_list[hero_hauberk]->m_id_num == 421) &&
		(m_game->m_client_list[client_h]->m_item_list[hero_leggings]->m_id_num == 425)) return 1;

	if ((m_game->m_client_list[client_h]->m_item_list[hero_helm]->m_id_num == 409) &&
		(m_game->m_client_list[client_h]->m_item_list[hero_armor]->m_id_num == 417) &&
		(m_game->m_client_list[client_h]->m_item_list[hero_hauberk]->m_id_num == 421) &&
		(m_game->m_client_list[client_h]->m_item_list[hero_leggings]->m_id_num == 425)) return 2;

	if ((m_game->m_client_list[client_h]->m_item_list[hero_helm]->m_id_num == 406) &&
		(m_game->m_client_list[client_h]->m_item_list[hero_armor]->m_id_num == 414) &&
		(m_game->m_client_list[client_h]->m_item_list[hero_hauberk]->m_id_num == 422) &&
		(m_game->m_client_list[client_h]->m_item_list[hero_leggings]->m_id_num == 426)) return 1;

	if ((m_game->m_client_list[client_h]->m_item_list[hero_helm]->m_id_num == 410) &&
		(m_game->m_client_list[client_h]->m_item_list[hero_armor]->m_id_num == 418) &&
		(m_game->m_client_list[client_h]->m_item_list[hero_hauberk]->m_id_num == 422) &&
		(m_game->m_client_list[client_h]->m_item_list[hero_leggings]->m_id_num == 426)) return 2;

	return 0;
}

bool ItemManager::plant_seed_bag(int map_index, int dX, int dY, int item_effect_value1, int item_effect_value2, int client_h)
{
	int naming_value, tX, tY;
	short owner_h;
	char owner_type, name[hb::shared::limits::NpcNameLen], npc_waypoint_index[11];
	constexpr const char* npc_name = "Crop";
	int ret;

	if (m_game->m_map_list[m_game->m_client_list[client_h]->m_map_index]->m_total_agriculture >= 200) {
		m_game->send_notify_msg(0, client_h, Notify::NoMoreAgriculture, 0, 0, 0, 0);
		return false;
	}

	if (item_effect_value2 > m_game->m_client_list[client_h]->m_skill_mastery[2]) {
		m_game->send_notify_msg(0, client_h, Notify::AgricultureSkillLimit, 0, 0, 0, 0);
		return false;
	}

	naming_value = m_game->m_map_list[m_game->m_client_list[client_h]->m_map_index]->get_empty_naming_value();

	if (naming_value == -1) {
		hb::logger::warn("Agriculture: no free naming value on map {}", m_game->m_map_list[m_game->m_client_list[client_h]->m_map_index]->m_name);
	}
	else {
		m_game->m_map_list[m_game->m_client_list[client_h]->m_map_index]->get_owner(&owner_h, &owner_type, dX, dY);
		if (owner_h != 0 && owner_type == hb::shared::owner_class::Npc && m_game->m_npc_list[owner_h]->m_action_limit == 5) {
			m_game->m_map_list[m_game->m_client_list[client_h]->m_map_index]->set_naming_value_empty(naming_value);
			m_game->send_notify_msg(0, client_h, Notify::AgricultureNoArea, 0, 0, 0, 0);
			return false;
		}
		else {
			if (m_game->m_map_list[m_game->m_client_list[client_h]->m_map_index]->get_is_farm(dX, dY) == false) {
				m_game->m_map_list[m_game->m_client_list[client_h]->m_map_index]->set_naming_value_empty(naming_value);
				m_game->send_notify_msg(0, client_h, Notify::AgricultureNoArea, 0, 0, 0, 0);
				return false;
			}

			int npc_config_id = m_game->m_entity_manager->find_npc_config_id(hb::shared::owner::Crops, -1);
			if (npc_config_id == -1) {
				hb::logger::warn("Agriculture: no NPC config of type {} ('{}')", static_cast<int>(hb::shared::owner::Crops), npc_name);
				m_game->m_map_list[m_game->m_client_list[client_h]->m_map_index]->set_naming_value_empty(naming_value);
				return false;
			}
			std::memset(name, 0, sizeof(name));
			std::snprintf(name, sizeof(name), "XX%d", naming_value);
			name[0] = '_';
			name[1] = map_index + 65;

			std::memset(npc_waypoint_index, 0, sizeof(npc_waypoint_index));
			tX = dX;
			tY = dY;

			ret = m_game->m_entity_manager->create_new_npc(npc_config_id, name, m_game->m_map_list[m_game->m_client_list[client_h]->m_map_index]->m_name, 0, 0, MoveType::Random, &tX, &tY, npc_waypoint_index, 0, 0, 0, false, true);
			if (ret == false) {
				hb::logger::warn("Agriculture: create_new_npc failed for '{}' at ({},{})", npc_name, tX, tY);
				m_game->m_map_list[map_index]->set_naming_value_empty(naming_value);
			}
			else {
				m_game->m_map_list[m_game->m_client_list[client_h]->m_map_index]->get_owner(&owner_h, &owner_type, tX, tY);
				if (m_game->m_npc_list[owner_h] == 0) return false;
				m_game->m_npc_list[owner_h]->m_crop_type = item_effect_value1;
				switch (item_effect_value1) {
				case 1: m_game->m_npc_list[owner_h]->m_crop_skill = item_effect_value2; break;
				case 2: m_game->m_npc_list[owner_h]->m_crop_skill = item_effect_value2; break;
				case 3: m_game->m_npc_list[owner_h]->m_crop_skill = item_effect_value2; break;
				case 4: m_game->m_npc_list[owner_h]->m_crop_skill = item_effect_value2; break;
				case 5: m_game->m_npc_list[owner_h]->m_crop_skill = item_effect_value2; break;
				case 6: m_game->m_npc_list[owner_h]->m_crop_skill = item_effect_value2; break;
				case 7: m_game->m_npc_list[owner_h]->m_crop_skill = item_effect_value2; break;
				case 8: m_game->m_npc_list[owner_h]->m_crop_skill = item_effect_value2; break;
				case 9: m_game->m_npc_list[owner_h]->m_crop_skill = item_effect_value2; break;
				case 10: m_game->m_npc_list[owner_h]->m_crop_skill = item_effect_value2; break;
				case 11: m_game->m_npc_list[owner_h]->m_crop_skill = item_effect_value2; break;
				case 12: m_game->m_npc_list[owner_h]->m_crop_skill = item_effect_value2; break;
				case 13: m_game->m_npc_list[owner_h]->m_crop_skill = item_effect_value2; break;
				default: m_game->m_npc_list[owner_h]->m_crop_skill = 100; break;
				}
				m_game->m_npc_list[owner_h]->m_appearance.special_frame = 1;
				hb::server::entity_stream::send_event_to_near_client_type_a(*m_game, owner_h, hb::shared::owner_class::Npc, MsgType::Confirm, 0, 0, 0);
				hb::logger::log("Agriculture: skill={} type={} plant={} at ({},{}) total={}", static_cast<int>(m_game->m_npc_list[owner_h]->m_crop_skill), static_cast<int>(m_game->m_npc_list[owner_h]->m_crop_type), npc_name, tX, tY, m_game->m_map_list[m_game->m_client_list[client_h]->m_map_index]->m_total_agriculture);
				return true;
			}
		}
	}
	return false;
}

void ItemManager::request_repair_all_items_handler(int client_h)
{
	int price;
	double d1, d2, d3;
	if (m_game->m_client_list[client_h] == 0) return;
	if (m_game->m_client_list[client_h]->m_is_init_complete == false) return;

	m_game->m_client_list[client_h]->total_item_repair = 0;

	for(int i = 0; i < hb::shared::limits::MaxItems; i++) {
		if (m_game->m_client_list[client_h]->m_item_list[i] != 0) {

			if (m_game->m_client_list[client_h]->m_item_list[i]->m_durability > 0)
			{
				if (m_game->m_client_list[client_h]->m_item_list[i]->m_instance.cur_durability == m_game->m_client_list[client_h]->m_item_list[i]->m_durability)
					continue;
				if (m_game->m_client_list[client_h]->m_item_list[i]->m_instance.cur_durability <= 0)
					price = (m_game->m_client_list[client_h]->m_item_list[i]->m_sell_price / 2);
				else
				{
					d1 = (double)(m_game->m_client_list[client_h]->m_item_list[i]->m_instance.cur_durability);
					if (m_game->m_client_list[client_h]->m_item_list[i]->m_durability != 0)
						d2 = (double)(m_game->m_client_list[client_h]->m_item_list[i]->m_durability);
					else
						d2 = (double)1.0f;
					d3 = (double)((d1 / d2) * 0.5f);
					d2 = (double)(m_game->m_client_list[client_h]->m_item_list[i]->m_sell_price);
					d3 = (d3 * d2);
					price = ((m_game->m_client_list[client_h]->m_item_list[i]->m_sell_price / 2) - static_cast<int32_t>(d3));
				}
				m_game->m_client_list[client_h]->m_repair_all[m_game->m_client_list[client_h]->total_item_repair].index = i;
				m_game->m_client_list[client_h]->m_repair_all[m_game->m_client_list[client_h]->total_item_repair].price = price;
				m_game->m_client_list[client_h]->m_repair_all[m_game->m_client_list[client_h]->total_item_repair].item_id = m_game->m_client_list[client_h]->m_item_list[i]->m_id_num;
				m_game->m_client_list[client_h]->m_repair_all[m_game->m_client_list[client_h]->total_item_repair].item_data = m_game->m_client_list[client_h]->m_item_list[i]->m_instance;
				m_game->m_client_list[client_h]->total_item_repair++;
			}
		}
	}
	m_game->send_notify_msg(0, client_h, Notify::RepairAllPrices, 0, 0, 0, 0);
}

void ItemManager::request_repair_all_items_confirm_handler(int client_h)
{
	int      ret, totalPrice = 0;

	if (m_game->m_client_list[client_h] == 0) return;
	if (m_game->m_client_list[client_h]->m_is_init_complete == false) return;
	if (m_game->m_client_list[client_h]->m_is_processing_allowed == false) return;

	// A quoted slot is repaired, and charged for, only while it still holds the item quoted: same id, attributes,
	// durability and count. An item swapped in after the quote is neither repaired nor charged (HH-0273).
	CClient& client = *m_game->m_client_list[client_h];
	auto still_quoted = [&](int entry)
	{
		const int index = client.m_repair_all[entry].index;
		if ((index < 0) || (index >= hb::shared::limits::MaxItems)) return false;
		const CItem* item = client.m_item_list[index];
		return (item != nullptr) && (item->m_id_num == client.m_repair_all[entry].item_id) &&
			(item->m_instance.count == client.m_repair_all[entry].item_data.count) &&
			same_instance_apart_from_count(item->m_instance, client.m_repair_all[entry].item_data);
	};

	for(int i = 0; i < m_game->m_client_list[client_h]->total_item_repair; i++) {
		if (still_quoted(i)) totalPrice += m_game->m_client_list[client_h]->m_repair_all[i].price;
	}

	if (get_item_count_by_id(client_h, hb::shared::item::ItemId::Gold) < static_cast<uint64_t>(totalPrice))
	{
		{
			hb::net::PacketNotifyNotEnoughGold pkt{};
			pkt.header.msg_id = MsgId::Notify;
			pkt.header.msg_type = Notify::NotEnoughGold;
			pkt.item_index = 0;
			ret = m_game->m_client_list[client_h]->m_socket->send_msg(reinterpret_cast<char*>(&pkt), sizeof(pkt));
		}
		switch (ret) {
		case sock::Event::QueueFull:
		case sock::Event::SocketError:
		case sock::Event::CriticalError:
		case sock::Event::SocketClosed:
			m_game->delete_client(client_h, true, true);
			break;
		}

	}
	else
	{
		for(int i = 0; i < m_game->m_client_list[client_h]->total_item_repair; i++)
		{
			if (still_quoted(i)) {
				m_game->m_client_list[client_h]->m_item_list[m_game->m_client_list[client_h]->m_repair_all[i].index]->m_instance.cur_durability = m_game->m_client_list[client_h]->m_item_list[m_game->m_client_list[client_h]->m_repair_all[i].index]->m_durability;
				m_game->send_notify_msg(0, client_h, Notify::ItemRepaired, m_game->m_client_list[client_h]->m_repair_all[i].index, m_game->m_client_list[client_h]->m_item_list[m_game->m_client_list[client_h]->m_repair_all[i].index]->m_instance.cur_durability, 0, 0);
			}
		}
		// the quote is spent: a second confirm without a new quote repairs and charges nothing
		m_game->m_client_list[client_h]->total_item_repair = 0;
		set_item_count_by_id(client_h, hb::shared::item::ItemId::Gold, get_item_count_by_id(client_h, hb::shared::item::ItemId::Gold) - totalPrice);
		hb::server::player_stats::calc_total_weight(*m_game, client_h);
	}
}

void ItemManager::lotery_handler(int client_h)
{
	CItem* item;
	int     item_id;
	if (m_game->m_client_list[client_h] == 0) return;
	switch (hb::server::random_util::dice(1, 17)) {
	case 1:item_id = 656; break; // XelimaStone
	case 2:item_id = 657; break; // MerienStone
	case 3:item_id = 650; break; // ZemstoneOfSacrifice
	case 4:item_id = 881; break; // ArmorDye(Indigo)
	case 5:item_id = 882; break; // ArmorDye(CrimsonRed)
	case 6:item_id = 883; break; // ArmorDye(Gold)
	case 7:item_id = 884; break; // ArmorDye(Aqua)
	case 8:item_id = 885; break; // ArmorDye(Pink)
	case 9:item_id = 886; break; // ArmorDye(Violet)
	case 10:item_id = 887; break; // ArmorDye(Blue)
	case 11:item_id = 888; break; // ArmorDye(Khaki)
	case 12:item_id = 889; break; // ArmorDye(Yellow)
	case 13:item_id = 890; break; // ArmorDye(Red)
	case 14:item_id = 971; break; // ArmorDye(Green)
	case 15:item_id = 972; break; // ArmorDye(Black)
	case 16:item_id = 973; break; // ArmorDye(Knight)
	case 17:item_id = 970; break; // CritCandy
	}

	if (hb::server::random_util::dice(1, 120) <= 3) item_id = 650;//ZemstoneOfSacrifice

	item = new CItem;
	if (m_game->m_item_manager->init_item_attr(item, item_id) == false) {
		delete item;
	}
	else {
		m_game->m_map_list[m_game->m_client_list[client_h]->m_map_index]->set_item(m_game->m_client_list[client_h]->m_x,
			m_game->m_client_list[client_h]->m_y, item);
		hb::server::entity_stream::send_ground_item_event(*m_game, CommonEvent::ItemDrop, m_game->m_client_list[client_h]->m_map_index,
			m_game->m_client_list[client_h]->m_x, m_game->m_client_list[client_h]->m_y, item);
	}

}

void ItemManager::get_angel_handler(int client_h, char* data, size_t msg_size)
{
	int   angel, item_id;
	CItem* item;
	int   ret, erase_req;
	if (m_game->m_client_list[client_h] == 0)					 return;
	if (m_game->m_client_list[client_h]->m_is_init_complete == false) return;
	if (m_game->m_client_list[client_h]->m_is_killed) return;
	if (m_game->m_item_manager->get_item_space_left(client_h) == 0)
	{
		m_game->m_item_manager->send_item_notify_msg(client_h, Notify::CannotCarryMoreItem, 0, 0);
		return;
	}
	const auto* req = m_game->packet_or_refuse<hb::net::PacketRequestAngelPendant>(client_h, data, msg_size);
	if (!req) return;
	angel = req->angel_id;

	// Refusals answer with AngelFailed (client HandleAngelFailed: 1 failed, 2 too few majestic points), HH-0277.
	constexpr int angel_failed = 1;
	constexpr int angel_too_few_majestic = 2;
	constexpr int angel_cost = 5;
	if (m_game->m_client_list[client_h]->m_gizon_item_upgrade_left < angel_cost)
	{
		m_game->send_notify_msg(0, client_h, Notify::AngelFailed, angel_too_few_majestic, 0, 0, 0);
		return;
	}

	switch (angel) {
	case 1: item_id = hb::shared::item::ItemId::AngelicPendantSTR; break;
	case 2: item_id = hb::shared::item::ItemId::AngelicPendantDEX; break;
	case 3: item_id = hb::shared::item::ItemId::AngelicPendantINT; break;
	case 4: item_id = hb::shared::item::ItemId::AngelicPendantMAG; break;
	default:
		hb::logger::log("NPC craft request for invalid item");
		m_game->send_notify_msg(0, client_h, Notify::AngelFailed, angel_failed, 0, 0, 0);
		return;
	}

	hb::logger::log("PC({}) requesting Angel ({}, ItemID:{}). {}({} {})", m_game->m_client_list[client_h]->m_char_name, angel, item_id, m_game->m_client_list[client_h]->m_map_name, m_game->m_client_list[client_h]->m_x, m_game->m_client_list[client_h]->m_y);

	item = new CItem;
	if ((m_game->m_item_manager->init_item_attr(item, item_id)))
	{
		item->set_touch_effect_type(TouchEffectType::UniqueOwner);
		item->m_instance.touch_effect_value1 = m_game->m_client_list[client_h]->m_char_id_num1;
		item->m_instance.touch_effect_value2 = m_game->m_client_list[client_h]->m_char_id_num2;
		item->m_instance.touch_effect_value3 = m_game->m_client_list[client_h]->m_char_id_num3;
		if (m_game->m_item_manager->add_client_item_list(client_h, item, &erase_req))
		{
			// Paid only once the pendant is in the bag: a full bag used to cost the points too.
			m_game->m_client_list[client_h]->m_gizon_item_upgrade_left -= angel_cost;
			if (m_game->m_client_list[client_h]->m_cur_weight_load < 0) m_game->m_client_list[client_h]->m_cur_weight_load = 0;

			hb::logger::log<log_channel::events>("get Angel : Char({}) Player-Majestic-Points({}) Angel Obtained(ID:{})", m_game->m_client_list[client_h]->m_char_name, m_game->m_client_list[client_h]->m_gizon_item_upgrade_left, item_id);

			ret = m_game->m_item_manager->send_item_notify_msg(client_h, Notify::ItemObtained, item, 0);
			if (erase_req == 1) delete item;

			hb::server::player_stats::calc_total_weight(*m_game, client_h);

			switch (ret) {
			case sock::Event::QueueFull:
			case sock::Event::SocketError:
			case sock::Event::CriticalError:
			case sock::Event::SocketClosed:
				m_game->delete_client(client_h, true, true);
				return;
			}

			m_game->send_notify_msg(0, client_h, Notify::GizonItemUpgradeLeft, m_game->m_client_list[client_h]->m_gizon_item_upgrade_left, 0, 0, 0);
		}
		else
		{
			delete item;

			hb::server::player_stats::calc_total_weight(*m_game, client_h);

			ret = m_game->m_item_manager->send_item_notify_msg(client_h, Notify::CannotCarryMoreItem, 0, 0);

			switch (ret) {
			case sock::Event::QueueFull:
			case sock::Event::SocketError:
			case sock::Event::CriticalError:
			case sock::Event::SocketClosed:
				m_game->delete_client(client_h, true, true);
				return;
			}
		}
	}
	else
	{
		hb::logger::log("get_angel_handler: init_item_attr failed for ItemID {}. Item not found in config.", item_id);
		delete item;
		m_game->send_notify_msg(0, client_h, Notify::AngelFailed, angel_failed, 0, 0, 0);
	}
}
