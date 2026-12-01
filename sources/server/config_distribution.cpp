#include "config_distribution.h"
#include "game.h"
#include "client.h"
#include "item.h"
#include "magic.h"
#include "npc.h"
#include "skill.h"
#include "net_messages.h"
#include "net_constants.h"
#include "packet/shared_packets.h"
#include "db/world_content.h"
#include "sha256.h"
#include "log.h"
#include <algorithm>
#include <cstddef>
#include <cstdio>
#include <cstring>
#include <string>
#include <string_view>
#include <vector>

using namespace hb::shared::net;
using namespace hb::server::net;
using namespace hb::server::config;
using namespace hb::shared::action;
using namespace hb::shared::direction;
using namespace hb::shared::item;
namespace sock = hb::shared::net::socket;

extern char	G_cData50000[50000];

namespace hb::server::config_distribution
{

bool send_client_npc_configs(CGame& game, int client_h)
{
	if (game.m_client_list[client_h] == 0) {
		return false;
	}

	constexpr size_t maxPacketSize = hb::shared::limits::ConfigPageSize;
	constexpr size_t headerSize = sizeof(hb::net::PacketNpcConfigHeader);
	constexpr size_t entrySize = sizeof(hb::net::PacketNpcConfigEntry);
	constexpr size_t maxEntriesPerPacket = (maxPacketSize - headerSize) / entrySize;

	int totalNpcs = 0;
	for(int i = 0; i < MaxNpcTypes; i++) {
		if (game.m_npc_config_list[i] != 0) {
			totalNpcs++;
		}
	}

	int npcsSent = 0;
	int packetIndex = 0;

	do
	{
		std::memset(G_cData50000, 0, sizeof(G_cData50000));

		auto* pktHeader = reinterpret_cast<hb::net::PacketNpcConfigHeader*>(G_cData50000);
		pktHeader->header.msg_id = MsgId::NpcConfigContents;
		pktHeader->header.msg_type = MsgType::Confirm;
		pktHeader->totalNpcs = static_cast<uint16_t>(totalNpcs);
		pktHeader->packetIndex = static_cast<uint16_t>(packetIndex);

		auto* entries = reinterpret_cast<hb::net::PacketNpcConfigEntry*>(G_cData50000 + headerSize);

		uint16_t entriesInPacket = 0;
		int skipped = 0;

		for(int i = 0; i < MaxNpcTypes && entriesInPacket < maxEntriesPerPacket; i++) {
			if (game.m_npc_config_list[i] == 0) {
				continue;
			}

			if (skipped < npcsSent) {
				skipped++;
				continue;
			}

			const CNpc* npc = game.m_npc_config_list[i];
			auto& entry = entries[entriesInPacket];

			entry.npcId = static_cast<int16_t>(i);
			entry.npcType = npc->m_type;
			std::memset(entry.name, 0, sizeof(entry.name));
			std::snprintf(entry.name, sizeof(entry.name), "%s", npc->m_npc_name);

			entriesInPacket++;
		}

		pktHeader->npcCount = entriesInPacket;
		size_t packetSize = headerSize + (entriesInPacket * entrySize);

		int ret = game.m_client_list[client_h]->m_socket->send_msg(G_cData50000, static_cast<int>(packetSize));
		switch (ret) {
		case sock::Event::QueueFull:
		case sock::Event::SocketError:
		case sock::Event::CriticalError:
		case sock::Event::SocketClosed:
			hb::logger::log("Failed to send NPC configs: Client({}) Packet({})", client_h, packetIndex);
			game.delete_client(client_h, true, true);
			return false;
		}

		npcsSent += entriesInPacket;
		packetIndex++;
	} while (npcsSent < totalNpcs);

	return true;
}

bool send_client_map_configs(CGame& game, int client_h)
{
	if (game.m_client_list[client_h] == 0) {
		return false;
	}

	constexpr size_t maxPacketSize = hb::shared::limits::ConfigPageSize;
	constexpr size_t headerSize = sizeof(hb::net::PacketMapConfigHeader);
	constexpr size_t entrySize = sizeof(hb::net::PacketMapConfigEntry);
	constexpr size_t maxEntriesPerPacket = (maxPacketSize - headerSize) / entrySize;

	int totalMaps = 0;
	for (int i = 0; i < MaxMaps; i++) {
		if (game.m_map_list[i] != 0 && game.m_map_list[i]->m_display_name[0] != '\0') totalMaps++;
	}

	int mapsSent = 0;
	int packetIndex = 0;

	do
	{
		std::memset(G_cData50000, 0, sizeof(G_cData50000));

		auto* pktHeader = reinterpret_cast<hb::net::PacketMapConfigHeader*>(G_cData50000);
		pktHeader->header.msg_id = MsgId::MapConfigContents;
		pktHeader->header.msg_type = MsgType::Confirm;
		pktHeader->totalMaps = static_cast<uint16_t>(totalMaps);
		pktHeader->packetIndex = static_cast<uint16_t>(packetIndex);

		auto* entries = reinterpret_cast<hb::net::PacketMapConfigEntry*>(G_cData50000 + headerSize);

		uint16_t entriesInPacket = 0;
		int skipped = 0;

		for (int i = 0; i < MaxMaps && entriesInPacket < maxEntriesPerPacket; i++) {
			if (game.m_map_list[i] == 0 || game.m_map_list[i]->m_display_name[0] == '\0') continue;
			if (skipped < mapsSent) { skipped++; continue; }

			auto& entry = entries[entriesInPacket];
			std::memset(&entry, 0, sizeof(entry));
			std::snprintf(entry.map_name, sizeof(entry.map_name), "%s", game.m_map_list[i]->m_name);
			std::snprintf(entry.display_name, sizeof(entry.display_name), "%s", game.m_map_list[i]->m_display_name);
			entriesInPacket++;
		}

		pktHeader->mapCount = entriesInPacket;
		size_t packetSize = headerSize + (entriesInPacket * entrySize);

		int ret = game.m_client_list[client_h]->m_socket->send_msg(G_cData50000, static_cast<int>(packetSize));
		switch (ret) {
		case sock::Event::QueueFull:
		case sock::Event::SocketError:
		case sock::Event::CriticalError:
		case sock::Event::SocketClosed:
			hb::logger::log("Failed to send map configs: Client({}) Packet({})", client_h, packetIndex);
			game.delete_client(client_h, true, true);
			return false;
		}

		mapsSent += entriesInPacket;
		packetIndex++;
	} while (mapsSent < totalMaps);

	return true;
}

void build_magic_manual_index(CGame& game)
{
	game.m_magic_to_manual_item.clear();
	for (int i = 0; i < MaxItemTypes; i++)
	{
		if (game.m_item_config_list[i] == nullptr) continue;
		if (game.m_item_config_list[i]->get_item_effect_type() != ItemEffectType::StudyMagic) continue;
		int magic_idx = game.m_item_config_list[i]->m_item_effect_value1;
		if (magic_idx >= 0 && magic_idx < hb::shared::limits::MaxMagicType)
			game.m_magic_to_manual_item[magic_idx] = game.m_item_config_list[i]->m_id_num;
	}
	hb::logger::log("Built magic-to-manual index: {} entries", game.m_magic_to_manual_item.size());
}

/// <summary>One item's config as it goes over the wire.</summary>
/// <tags>config, item config</tags>
static hb::net::PacketItemConfigEntry item_config_entry(const CItem& item)
{
	hb::net::PacketItemConfigEntry entry{};
	const std::string_view name = item.m_name;
	std::copy_n(name.data(), (std::min)(name.size(), sizeof(entry.name) - 1), entry.name);
	entry.itemId = item.m_id_num;
	entry.itemType = item.m_item_type;
	entry.itemSubType = item.m_item_sub_type;
	entry.equipPos = item.m_equip_pos;
	entry.weaponClass = item.m_weapon_class;
	entry.effectType = item.m_item_effect_type;
	entry.effectValue1 = item.m_item_effect_value1;
	entry.effectValue2 = item.m_item_effect_value2;
	entry.effectValue3 = item.m_item_effect_value3;
	entry.effectValue4 = item.m_item_effect_value4;
	entry.effectValue5 = item.m_item_effect_value5;
	entry.effectValue6 = item.m_item_effect_value6;
	entry.durability = item.m_durability;
	entry.specialEffect = item.m_special_effect;
	entry.sellPrice = item.m_sell_price;
	entry.weight = item.m_weight;
	entry.swingSpeed = item.m_swing_speed;
	entry.levelRequirement = item.m_level_requirement;
	entry.genderRequirement = item.m_gender_requirement;
	entry.specialEffectValue1 = item.m_special_effect_value1;
	entry.specialEffectValue2 = item.m_special_effect_value2;
	entry.relatedSkill = item.m_related_skill;
	entry.hideArmor = item.m_hide_armor;
	entry.isSkirt = item.m_is_skirt;
	entry.stackable = item.m_stackable;
	entry.isDyeable = item.m_is_dyeable;
	entry.armorClass = item.m_armor_class;
	entry.setId = item.m_set_id;
	entry.itemColor = item.m_instance.item_color;
	entry.displayId = item.m_display_id;
	entry.plusMax = item.m_plus_max;
	for (int n = 0; n < hb::shared::item::max_made_plus; n++)
	{
		const hb::shared::item::plus_numbers& plus = item.m_plus_numbers[n];
		entry.plusNumbers[n] = { .level = plus.level, .durability = plus.durability, .price = plus.price, .weight = plus.weight };
	}
	return entry;
}

std::vector<std::vector<char>> build_item_config_packets(const CGame& game)
{
	std::vector<hb::net::PacketItemConfigEntry> entries;
	for (int i = 0; i < MaxItemTypes; i++)
	{
		if (game.m_item_config_list[i] != nullptr) entries.push_back(item_config_entry(*game.m_item_config_list[i]));
	}

	constexpr std::size_t header_size = sizeof(hb::net::PacketItemConfigHeader);
	constexpr std::size_t entry_size = sizeof(hb::net::PacketItemConfigEntry);
	constexpr std::size_t per_packet = (hb::shared::limits::ConfigPageSize - header_size) / entry_size;

	std::vector<std::vector<char>> packets;
	std::size_t first = 0;
	do   // an empty set is one empty page
	{
		const std::size_t count = (std::min)(per_packet, entries.size() - first);
		hb::net::PacketItemConfigHeader header{};
		header.header.msg_id = MsgId::ItemConfigContents;
		header.header.msg_type = MsgType::Confirm;
		header.itemCount = static_cast<uint16_t>(count);
		header.totalItems = static_cast<uint16_t>(entries.size());
		header.packetIndex = static_cast<uint16_t>(packets.size());

		std::vector<char>& packet = packets.emplace_back(header_size + count * entry_size);
		std::memcpy(packet.data(), &header, header_size);
		if (count > 0) std::memcpy(packet.data() + header_size, entries.data() + first, count * entry_size);
		first += per_packet;
	} while (first < entries.size());
	return packets;
}

void compute_config_hashes(CGame& game)
{
	{
		std::vector<uint8_t> allData;
		for (const std::vector<char>& packet : build_item_config_packets(game))
		{
			const uint16_t len = static_cast<uint16_t>(packet.size());
			const uint8_t* lenBytes = reinterpret_cast<const uint8_t*>(&len);
			allData.insert(allData.end(), lenBytes, lenBytes + sizeof(len));
			allData.insert(allData.end(), packet.begin(), packet.end());
		}
		game.m_config_hash[0] = allData.empty() ? std::string{} : hb::shared::util::sha256(allData.data(), allData.size());
	}

	{
		constexpr size_t headerSize = sizeof(hb::net::PacketMagicConfigHeader);
		constexpr size_t entrySize = sizeof(hb::net::PacketMagicConfigEntry);
		constexpr size_t maxEntriesPerPacket = (hb::shared::limits::ConfigPageSize - headerSize) / entrySize;

		std::vector<uint8_t> allData;
		int totalMagics = 0;
		for(int i = 0; i < hb::shared::limits::MaxMagicType; i++) {
			if (game.m_magic_config_list[i] != 0) totalMagics++;
		}

		int magicsSent = 0;
		int packetIndex = 0;
		do
		{
			char buf[hb::shared::limits::ConfigPageSize]{};
			auto* pktHeader = reinterpret_cast<hb::net::PacketMagicConfigHeader*>(buf);
			pktHeader->header.msg_id = MsgId::MagicConfigContents;
			pktHeader->header.msg_type = MsgType::Confirm;
			pktHeader->totalMagics = static_cast<uint16_t>(totalMagics);
			pktHeader->packetIndex = static_cast<uint16_t>(packetIndex);

			auto* entries = reinterpret_cast<hb::net::PacketMagicConfigEntry*>(buf + headerSize);
			uint16_t entriesInPacket = 0;
			int skipped = 0;

			for(int i = 0; i < hb::shared::limits::MaxMagicType && entriesInPacket < maxEntriesPerPacket; i++) {
				if (game.m_magic_config_list[i] == 0) continue;
				if (skipped < magicsSent) { skipped++; continue; }

				const CMagic* magic = game.m_magic_config_list[i];
				auto& entry = entries[entriesInPacket];
				entry.magicId = static_cast<int16_t>(i);
				std::memset(entry.name, 0, sizeof(entry.name));
				std::snprintf(entry.name, sizeof(entry.name), "%s", magic->m_name);
				entry.manaCost = magic->m_value_1;
				entry.intLimit = magic->m_intelligence_limit;
				entry.goldCost = magic->m_gold_cost;
				entry.visible = (magic->m_gold_cost >= 0) ? 1 : 0;
				entry.magicType = magic->m_type;
				entry.aoeRadiusX = magic->m_value_2;
				entry.aoeRadiusY = magic->m_value_3;
				entry.dynamicPattern = magic->m_value_11;
				entry.dynamicRadius = magic->m_value_12;
				entriesInPacket++;
			}

			pktHeader->magicCount = entriesInPacket;
			size_t packetSize = headerSize + (entriesInPacket * entrySize);

			uint16_t len = static_cast<uint16_t>(packetSize);
			const uint8_t* lenBytes = reinterpret_cast<const uint8_t*>(&len);
			allData.push_back(lenBytes[0]);
			allData.push_back(lenBytes[1]);
			allData.insert(allData.end(), reinterpret_cast<uint8_t*>(buf), reinterpret_cast<uint8_t*>(buf) + packetSize);

			magicsSent += entriesInPacket;
			packetIndex++;
		} while (magicsSent < totalMagics);
		game.m_config_hash[1] = allData.empty() ? std::string{} : hb::shared::util::sha256(allData.data(), allData.size());
	}

	{
		constexpr size_t headerSize = sizeof(hb::net::PacketSkillConfigHeader);
		constexpr size_t entrySize = sizeof(hb::net::PacketSkillConfigEntry);
		constexpr size_t maxEntriesPerPacket = (hb::shared::limits::ConfigPageSize - headerSize) / entrySize;

		std::vector<uint8_t> allData;
		int totalSkills = 0;
		for(int i = 0; i < hb::shared::limits::MaxSkillType; i++) {
			if (game.m_skill_config_list[i] != 0) totalSkills++;
		}

		int skillsSent = 0;
		int packetIndex = 0;
		do
		{
			char buf[hb::shared::limits::ConfigPageSize]{};
			auto* pktHeader = reinterpret_cast<hb::net::PacketSkillConfigHeader*>(buf);
			pktHeader->header.msg_id = MsgId::SkillConfigContents;
			pktHeader->header.msg_type = MsgType::Confirm;
			pktHeader->totalSkills = static_cast<uint16_t>(totalSkills);
			pktHeader->packetIndex = static_cast<uint16_t>(packetIndex);

			auto* entries = reinterpret_cast<hb::net::PacketSkillConfigEntry*>(buf + headerSize);
			uint16_t entriesInPacket = 0;
			int skipped = 0;

			for(int i = 0; i < hb::shared::limits::MaxSkillType && entriesInPacket < maxEntriesPerPacket; i++) {
				if (game.m_skill_config_list[i] == 0) continue;
				if (skipped < skillsSent) { skipped++; continue; }

				const CSkill* skill = game.m_skill_config_list[i];
				auto& entry = entries[entriesInPacket];
				entry.skillId = static_cast<int16_t>(i);
				std::memset(entry.name, 0, sizeof(entry.name));
				std::snprintf(entry.name, sizeof(entry.name), "%s", skill->m_name);
				entry.useable = skill->m_is_useable ? 1 : 0;
				entry.useMethod = skill->m_use_method;
				entriesInPacket++;
			}

			pktHeader->skillCount = entriesInPacket;
			size_t packetSize = headerSize + (entriesInPacket * entrySize);

			uint16_t len = static_cast<uint16_t>(packetSize);
			const uint8_t* lenBytes = reinterpret_cast<const uint8_t*>(&len);
			allData.push_back(lenBytes[0]);
			allData.push_back(lenBytes[1]);
			allData.insert(allData.end(), reinterpret_cast<uint8_t*>(buf), reinterpret_cast<uint8_t*>(buf) + packetSize);

			skillsSent += entriesInPacket;
			packetIndex++;
		} while (skillsSent < totalSkills);
		game.m_config_hash[2] = allData.empty() ? std::string{} : hb::shared::util::sha256(allData.data(), allData.size());
	}

	{
		constexpr size_t headerSize = sizeof(hb::net::PacketNpcConfigHeader);
		constexpr size_t entrySize = sizeof(hb::net::PacketNpcConfigEntry);
		constexpr size_t maxEntriesPerPacket = (hb::shared::limits::ConfigPageSize - headerSize) / entrySize;

		std::vector<uint8_t> allData;
		int totalNpcs = 0;
		for(int i = 0; i < MaxNpcTypes; i++) {
			if (game.m_npc_config_list[i] != 0) totalNpcs++;
		}

		int npcsSent = 0;
		int packetIndex = 0;
		do
		{
			char buf[hb::shared::limits::ConfigPageSize]{};
			auto* pktHeader = reinterpret_cast<hb::net::PacketNpcConfigHeader*>(buf);
			pktHeader->header.msg_id = MsgId::NpcConfigContents;
			pktHeader->header.msg_type = MsgType::Confirm;
			pktHeader->totalNpcs = static_cast<uint16_t>(totalNpcs);
			pktHeader->packetIndex = static_cast<uint16_t>(packetIndex);

			auto* entries = reinterpret_cast<hb::net::PacketNpcConfigEntry*>(buf + headerSize);
			uint16_t entriesInPacket = 0;
			int skipped = 0;

			for(int i = 0; i < MaxNpcTypes && entriesInPacket < maxEntriesPerPacket; i++) {
				if (game.m_npc_config_list[i] == 0) continue;
				if (skipped < npcsSent) { skipped++; continue; }

				const CNpc* npc = game.m_npc_config_list[i];
				auto& entry = entries[entriesInPacket];
				entry.npcId = static_cast<int16_t>(i);
				entry.npcType = npc->m_type;
				std::memset(entry.name, 0, sizeof(entry.name));
				std::snprintf(entry.name, sizeof(entry.name), "%s", npc->m_npc_name);
				entriesInPacket++;
			}

			pktHeader->npcCount = entriesInPacket;
			size_t packetSize = headerSize + (entriesInPacket * entrySize);

			uint16_t len = static_cast<uint16_t>(packetSize);
			const uint8_t* lenBytes = reinterpret_cast<const uint8_t*>(&len);
			allData.push_back(lenBytes[0]);
			allData.push_back(lenBytes[1]);
			allData.insert(allData.end(), reinterpret_cast<uint8_t*>(buf), reinterpret_cast<uint8_t*>(buf) + packetSize);

			npcsSent += entriesInPacket;
			packetIndex++;
		} while (npcsSent < totalNpcs);
		game.m_config_hash[3] = allData.empty() ? std::string{} : hb::shared::util::sha256(allData.data(), allData.size());
	}

	{
		constexpr size_t headerSize = sizeof(hb::net::PacketMapConfigHeader);
		constexpr size_t entrySize = sizeof(hb::net::PacketMapConfigEntry);
		constexpr size_t maxEntriesPerPacket = (hb::shared::limits::ConfigPageSize - headerSize) / entrySize;

		std::vector<uint8_t> allData;
		int totalMaps = 0;
		for (int i = 0; i < MaxMaps; i++) {
			if (game.m_map_list[i] != 0 && game.m_map_list[i]->m_display_name[0] != '\0') totalMaps++;
		}

		int mapsSent = 0;
		int packetIndex = 0;
		do
		{
			char buf[hb::shared::limits::ConfigPageSize]{};
			auto* pktHeader = reinterpret_cast<hb::net::PacketMapConfigHeader*>(buf);
			pktHeader->header.msg_id = MsgId::MapConfigContents;
			pktHeader->header.msg_type = MsgType::Confirm;
			pktHeader->totalMaps = static_cast<uint16_t>(totalMaps);
			pktHeader->packetIndex = static_cast<uint16_t>(packetIndex);

			auto* entries = reinterpret_cast<hb::net::PacketMapConfigEntry*>(buf + headerSize);
			uint16_t entriesInPacket = 0;
			int skipped = 0;

			for (int i = 0; i < MaxMaps && entriesInPacket < maxEntriesPerPacket; i++) {
				if (game.m_map_list[i] == 0 || game.m_map_list[i]->m_display_name[0] == '\0') continue;
				if (skipped < mapsSent) { skipped++; continue; }

				auto& entry = entries[entriesInPacket];
				std::memset(&entry, 0, sizeof(entry));
				std::snprintf(entry.map_name, sizeof(entry.map_name), "%s", game.m_map_list[i]->m_name);
				std::snprintf(entry.display_name, sizeof(entry.display_name), "%s", game.m_map_list[i]->m_display_name);
				entriesInPacket++;
			}

			pktHeader->mapCount = entriesInPacket;
			size_t packetSize = headerSize + (entriesInPacket * entrySize);

			uint16_t len = static_cast<uint16_t>(packetSize);
			const uint8_t* lenBytes = reinterpret_cast<const uint8_t*>(&len);
			allData.push_back(lenBytes[0]);
			allData.push_back(lenBytes[1]);
			allData.insert(allData.end(), reinterpret_cast<uint8_t*>(buf), reinterpret_cast<uint8_t*>(buf) + packetSize);

			mapsSent += entriesInPacket;
			packetIndex++;
		} while (mapsSent < totalMaps);
		game.m_config_hash[4] = allData.empty() ? std::string{} : hb::shared::util::sha256(allData.data(), allData.size());
	}

	compute_balance_hash(game);
	compute_color_palette_hash(game);
	compute_attribute_types_hash(game);

	hb::logger::log("Config hashes computed:");
	hb::logger::log("- Items: {}", game.m_config_hash[0]);
	hb::logger::log("- Magic: {}", game.m_config_hash[1]);
	hb::logger::log("- Skills: {}", game.m_config_hash[2]);
	hb::logger::log("- Npcs: {}", game.m_config_hash[3]);
	hb::logger::log("- Maps: {}", game.m_config_hash[4]);
	hb::logger::log("- Balance: {}", game.m_config_hash[5]);
	hb::logger::log("- ColorPalette: {}", game.m_config_hash[6]);
	hb::logger::log("- AttributeTypes: {}", game.m_config_hash[7]);
}

/// <summary>Adds one packet to the bytes a config set is hashed over, as the client's cache holds it: a 2-byte length, then the packet.</summary>
/// <tags>config, hash, cache</tags>
static void append_cached_packet(std::vector<uint8_t>& cached, const char* packet, size_t size)
{
	const auto length = static_cast<uint16_t>(size);
	cached.push_back(static_cast<uint8_t>(length & 0xFF));
	cached.push_back(static_cast<uint8_t>(length >> 8));
	cached.insert(cached.end(), packet, packet + size);
}

void compute_balance_hash(CGame& game)
{
	auto serialized = game.m_formula_engine.serialize();
	if (serialized.empty())
	{
		game.m_config_hash[5].clear();
	}
	else
	{
		hb::net::PacketHeader header{};
		header.msg_id = MsgId::BalanceConfigContents;
		header.msg_type = MsgType::Confirm;
		std::vector<char> packet(sizeof(header) + serialized.size());
		std::memcpy(packet.data(), &header, sizeof(header));
		std::memcpy(packet.data() + sizeof(header), serialized.data(), serialized.size());

		std::vector<uint8_t> cached;
		append_cached_packet(cached, packet.data(), packet.size());
		game.m_config_hash[5] = hb::shared::util::sha256(cached.data(), cached.size());
	}
}

bool send_client_balance_config(CGame& game, int client_h)
{
	if (game.m_client_list[client_h] == nullptr) return false;

	auto serialized = game.m_formula_engine.serialize();
	if (serialized.empty()) return false;

	std::vector<char> buf(sizeof(hb::net::PacketHeader) + serialized.size(), 0);
	auto* header = reinterpret_cast<hb::net::PacketHeader*>(buf.data());
	header->msg_id = MsgId::BalanceConfigContents;
	header->msg_type = MsgType::Confirm;
	std::memcpy(buf.data() + sizeof(hb::net::PacketHeader), serialized.data(), serialized.size());

	int ret = game.m_client_list[client_h]->m_socket->send_msg(buf.data(), static_cast<int>(buf.size()));
	switch (ret) {
	case sock::Event::QueueFull:
	case sock::Event::SocketError:
	case sock::Event::CriticalError:
	case sock::Event::SocketClosed:
		hb::logger::log("Failed to send balance config: Client({})", client_h);
		game.delete_client(client_h, true, true);
		return false;
	}

	return true;
}

void compute_color_palette_hash(CGame& game)
{
	// Build the same packet data the client would receive, then hash it
	constexpr size_t headerSize = sizeof(hb::net::PacketColorPaletteConfigHeader);
	constexpr size_t entrySize = sizeof(hb::net::PacketColorPaletteConfigEntry);
	size_t totalColors = game.m_color_palette.size();

	std::vector<uint8_t> allData;
	size_t colorsSent = 0;
	uint16_t packetIndex = 0;
	constexpr size_t maxEntriesPerPacket = (hb::shared::limits::ConfigPageSize - headerSize) / entrySize;

	do
	{
		char buf[hb::shared::limits::ConfigPageSize]{};
		auto* pktHeader = reinterpret_cast<hb::net::PacketColorPaletteConfigHeader*>(buf);
		pktHeader->header.msg_id = MsgId::ColorPaletteConfigContents;
		pktHeader->header.msg_type = MsgType::Confirm;
		pktHeader->totalColors = static_cast<uint16_t>(totalColors);
		pktHeader->packetIndex = packetIndex;

		auto* entries = reinterpret_cast<hb::net::PacketColorPaletteConfigEntry*>(buf + headerSize);
		uint16_t entriesInPacket = 0;

		for (size_t i = colorsSent; i < totalColors && entriesInPacket < maxEntriesPerPacket; i++)
		{
			entries[entriesInPacket].colorId = game.m_color_palette[i].color_id;
			entries[entriesInPacket].r = game.m_color_palette[i].r;
			entries[entriesInPacket].g = game.m_color_palette[i].g;
			entries[entriesInPacket].b = game.m_color_palette[i].b;
			entriesInPacket++;
		}

		pktHeader->colorCount = entriesInPacket;
		size_t packetSize = headerSize + (entriesInPacket * entrySize);
		append_cached_packet(allData, buf, packetSize);

		colorsSent += entriesInPacket;
		packetIndex++;
	} while (colorsSent < totalColors);

	game.m_config_hash[6] = allData.empty() ? std::string{} : hb::shared::util::sha256(allData.data(), allData.size());
}

bool send_client_color_palette(CGame& game, int client_h)
{
	if (game.m_client_list[client_h] == nullptr) return false;

	constexpr size_t maxPacketSize = hb::shared::limits::ConfigPageSize;
	constexpr size_t headerSize = sizeof(hb::net::PacketColorPaletteConfigHeader);
	constexpr size_t entrySize = sizeof(hb::net::PacketColorPaletteConfigEntry);
	constexpr size_t maxEntriesPerPacket = (maxPacketSize - headerSize) / entrySize;

	size_t totalColors = game.m_color_palette.size();
	size_t colorsSent = 0;
	uint16_t packetIndex = 0;

	do
	{
		std::memset(G_cData50000, 0, sizeof(G_cData50000));

		auto* pktHeader = reinterpret_cast<hb::net::PacketColorPaletteConfigHeader*>(G_cData50000);
		pktHeader->header.msg_id = MsgId::ColorPaletteConfigContents;
		pktHeader->header.msg_type = MsgType::Confirm;
		pktHeader->totalColors = static_cast<uint16_t>(totalColors);
		pktHeader->packetIndex = packetIndex;

		auto* entries = reinterpret_cast<hb::net::PacketColorPaletteConfigEntry*>(G_cData50000 + headerSize);
		uint16_t entriesInPacket = 0;

		for (size_t i = colorsSent; i < totalColors && entriesInPacket < maxEntriesPerPacket; i++)
		{
			entries[entriesInPacket].colorId = game.m_color_palette[i].color_id;
			entries[entriesInPacket].r = game.m_color_palette[i].r;
			entries[entriesInPacket].g = game.m_color_palette[i].g;
			entries[entriesInPacket].b = game.m_color_palette[i].b;
			entriesInPacket++;
		}

		pktHeader->colorCount = entriesInPacket;
		size_t packetSize = headerSize + (entriesInPacket * entrySize);

		int ret = game.m_client_list[client_h]->m_socket->send_msg(G_cData50000, static_cast<int>(packetSize));
		switch (ret) {
		case sock::Event::QueueFull:
		case sock::Event::SocketError:
		case sock::Event::CriticalError:
		case sock::Event::SocketClosed:
			hb::logger::log("Failed to send color palette: Client({})", client_h);
			game.delete_client(client_h, true, true);
			return false;
		}

		colorsSent += entriesInPacket;
		packetIndex++;
	} while (colorsSent < totalColors);

	return true;
}

void build_multiplier_lookup(CGame& game)
{
	// Default all to 1 (safe fallback)
	for (int i = 0; i < 16; i++)
	{
		game.m_prefix_multiplier[i] = 1;
		game.m_prefix_min_value[i] = 1;
		game.m_prefix_max_value[i] = 13;
		game.m_secondary_multiplier[i] = 1;
		game.m_secondary_min_value[i] = 1;
		game.m_secondary_max_value[i] = 13;
	}
	// None types get 0
	game.m_prefix_multiplier[0] = 0;
	game.m_prefix_min_value[0] = 0;
	game.m_prefix_max_value[0] = 0;
	game.m_secondary_multiplier[0] = 0;
	game.m_secondary_min_value[0] = 0;
	game.m_secondary_max_value[0] = 0;

	for (const auto& e : game.m_attribute_prefix_types)
	{
		if (e.prefix_id < 16)
		{
			game.m_prefix_multiplier[e.prefix_id] = e.multiplier;
			game.m_prefix_min_value[e.prefix_id] = e.min_value;
			game.m_prefix_max_value[e.prefix_id] = e.max_value;
		}
	}
	for (const auto& e : game.m_attribute_secondary_types)
	{
		if (e.secondary_id < 16)
		{
			game.m_secondary_multiplier[e.secondary_id] = e.multiplier;
			game.m_secondary_min_value[e.secondary_id] = e.min_value;
			game.m_secondary_max_value[e.secondary_id] = e.max_value;
		}
	}

	hb::logger::log("Attribute multiplier lookup built: {} prefix, {} secondary entries",
		(int)game.m_attribute_prefix_types.size(), (int)game.m_attribute_secondary_types.size());
}

void compute_attribute_types_hash(CGame& game)
{
	constexpr size_t headerSize = sizeof(hb::net::PacketAttributeTypeConfigHeader);
	constexpr size_t prefixEntrySize = sizeof(hb::net::PacketAttributePrefixTypeEntry);
	constexpr size_t secondaryEntrySize = sizeof(hb::net::PacketAttributeSecondaryTypeEntry);

	std::vector<uint8_t> allData;

	{
		char buf[hb::shared::limits::ConfigPageSize]{};
		auto* pktHeader = reinterpret_cast<hb::net::PacketAttributeTypeConfigHeader*>(buf);
		pktHeader->header.msg_id = MsgId::AttributeTypeConfigContents;
		pktHeader->header.msg_type = MsgType::Confirm;
		pktHeader->totalEntries = static_cast<uint16_t>(game.m_attribute_prefix_types.size());
		pktHeader->packetIndex = 0;
		pktHeader->entryType = 0;

		auto* entries = reinterpret_cast<hb::net::PacketAttributePrefixTypeEntry*>(buf + headerSize);
		uint16_t count = 0;
		for (const auto& e : game.m_attribute_prefix_types)
		{
			entries[count].prefix_id = e.prefix_id;
			entries[count].multiplier = e.multiplier;
			count++;
		}
		pktHeader->entryCount = count;
		size_t packetSize = headerSize + (count * prefixEntrySize);
		append_cached_packet(allData, buf, packetSize);
	}

	{
		char buf[hb::shared::limits::ConfigPageSize]{};
		auto* pktHeader = reinterpret_cast<hb::net::PacketAttributeTypeConfigHeader*>(buf);
		pktHeader->header.msg_id = MsgId::AttributeTypeConfigContents;
		pktHeader->header.msg_type = MsgType::Confirm;
		pktHeader->totalEntries = static_cast<uint16_t>(game.m_attribute_secondary_types.size());
		pktHeader->packetIndex = 0;
		pktHeader->entryType = 1;

		auto* entries = reinterpret_cast<hb::net::PacketAttributeSecondaryTypeEntry*>(buf + headerSize);
		uint16_t count = 0;
		for (const auto& e : game.m_attribute_secondary_types)
		{
			entries[count].secondary_id = e.secondary_id;
			entries[count].multiplier = e.multiplier;
			count++;
		}
		pktHeader->entryCount = count;
		size_t packetSize = headerSize + (count * secondaryEntrySize);
		append_cached_packet(allData, buf, packetSize);
	}

	game.m_config_hash[7] = allData.empty() ? std::string{} : hb::shared::util::sha256(allData.data(), allData.size());
}

bool send_client_attribute_types(CGame& game, int client_h)
{
	if (game.m_client_list[client_h] == nullptr) return false;

	constexpr size_t headerSize = sizeof(hb::net::PacketAttributeTypeConfigHeader);
	constexpr size_t prefixEntrySize = sizeof(hb::net::PacketAttributePrefixTypeEntry);
	constexpr size_t secondaryEntrySize = sizeof(hb::net::PacketAttributeSecondaryTypeEntry);

	{
		std::memset(G_cData50000, 0, sizeof(G_cData50000));

		auto* pktHeader = reinterpret_cast<hb::net::PacketAttributeTypeConfigHeader*>(G_cData50000);
		pktHeader->header.msg_id = MsgId::AttributeTypeConfigContents;
		pktHeader->header.msg_type = MsgType::Confirm;
		pktHeader->totalEntries = static_cast<uint16_t>(game.m_attribute_prefix_types.size());
		pktHeader->packetIndex = 0;
		pktHeader->entryType = 0;

		auto* entries = reinterpret_cast<hb::net::PacketAttributePrefixTypeEntry*>(G_cData50000 + headerSize);
		uint16_t count = 0;
		for (const auto& e : game.m_attribute_prefix_types)
		{
			entries[count].prefix_id = e.prefix_id;
			entries[count].multiplier = e.multiplier;
			count++;
		}
		pktHeader->entryCount = count;
		size_t packetSize = headerSize + (count * prefixEntrySize);

		int ret = game.m_client_list[client_h]->m_socket->send_msg(G_cData50000, static_cast<int>(packetSize));
		switch (ret) {
		case sock::Event::QueueFull:
		case sock::Event::SocketError:
		case sock::Event::CriticalError:
		case sock::Event::SocketClosed:
			hb::logger::log("Failed to send attribute prefix types: Client({})", client_h);
			game.delete_client(client_h, true, true);
			return false;
		}
	}

	{
		std::memset(G_cData50000, 0, sizeof(G_cData50000));

		auto* pktHeader = reinterpret_cast<hb::net::PacketAttributeTypeConfigHeader*>(G_cData50000);
		pktHeader->header.msg_id = MsgId::AttributeTypeConfigContents;
		pktHeader->header.msg_type = MsgType::Confirm;
		pktHeader->totalEntries = static_cast<uint16_t>(game.m_attribute_secondary_types.size());
		pktHeader->packetIndex = 0;
		pktHeader->entryType = 1;

		auto* entries = reinterpret_cast<hb::net::PacketAttributeSecondaryTypeEntry*>(G_cData50000 + headerSize);
		uint16_t count = 0;
		for (const auto& e : game.m_attribute_secondary_types)
		{
			entries[count].secondary_id = e.secondary_id;
			entries[count].multiplier = e.multiplier;
			count++;
		}
		pktHeader->entryCount = count;
		size_t packetSize = headerSize + (count * secondaryEntrySize);

		int ret = game.m_client_list[client_h]->m_socket->send_msg(G_cData50000, static_cast<int>(packetSize));
		switch (ret) {
		case sock::Event::QueueFull:
		case sock::Event::SocketError:
		case sock::Event::CriticalError:
		case sock::Event::SocketClosed:
			hb::logger::log("Failed to send attribute secondary types: Client({})", client_h);
			game.delete_client(client_h, true, true);
			return false;
		}
	}

	return true;
}

void reload_attribute_types(CGame& game)
{
	hb::server::db::content_source configDb = hb::server::db::open_world_content();
	if (!configDb) return;

	game.m_attribute_prefix_types.clear();
	game.m_attribute_secondary_types.clear();
	load_attribute_prefix_types(configDb, game.m_attribute_prefix_types);
	load_attribute_secondary_types(configDb, game.m_attribute_secondary_types);
	build_multiplier_lookup(game);
	compute_attribute_types_hash(game);
}

} // namespace hb::server::config_distribution
