#include "magic_manager.h"
#include "wire_text.h"
#include "game.h"
#include "forced_logout.h"
#include <algorithm>
#include <format>
#include <cstdlib>
#include "status_effect_manager.h"
#include "item.h"
#include "combat_manager.h"
#include "entity_manager.h"
#include "dynamic_object_manager.h"
#include "delay_event_manager.h"
#include "item_manager.h"
#include "skill_manager.h"
#include "packet/shared_packets.h"
#include "object_id_range.h"
#include "skill.h"
#include "db/world_loaders.h"
#include "db/world_content.h"
#include "log.h"
#include "server_log_channels.h"
#include "action/health.h"
#include "random_util.h"
#include "entity_stream.h"
#include "player_stats.h"
#include "server_command.h"
#include "config_distribution.h"
#include "teleport_handler.h"
#include "net_constants.h"
#include "game/action/cast_range.h"

using namespace hb::shared::net;

using hb::log_channel;
using namespace hb::shared::action;
using namespace hb::server::net;
using namespace hb::server::config;
using namespace hb::shared::item;
using namespace hb::shared::direction;
namespace sock = hb::shared::net::socket;
namespace dynamic_object = hb::shared::dynamic_object;
namespace smap = hb::server::map;
namespace sdelay = hb::server::delay_event;
namespace health = hb::server::action::health;
namespace hp_cause = hb::server::action::hp_cause;
using namespace hb::server::npc;
using namespace hb::server::skill;

extern char G_cData50000[50000];

static int _tmp_iMCProb[] = { 0, 300, 250, 200, 150, 100, 80, 70, 60, 50, 40 };
static int _tmp_iMLevelPenalty[] = { 0,   5,   5,   8,   8,  10, 14, 28, 32, 36, 40 };

/// The ice attack ratio a player's spell passes to the ice resist roll (d-055, HH-0215). 3.82 takes it from the elemental damage bonus (m_iAddDamageWater * 4), a 3.82-only system the server does not have, so it is 0. 2.20's spell hit ratio cannot stand in: 3.82's roll widens the die by it, and spells 80+ add 10000.
static constexpr int spell_ice_attack_ratio = 0;

bool MagicManager::send_client_magic_configs(int client_h)
{
	if (m_game->m_client_list[client_h] == 0) {
		return false;
	}

	constexpr size_t maxPacketSize = hb::shared::limits::ConfigPageSize;
	constexpr size_t headerSize = sizeof(hb::net::PacketMagicConfigHeader);
	constexpr size_t entrySize = sizeof(hb::net::PacketMagicConfigEntry);
	constexpr size_t maxEntriesPerPacket = (maxPacketSize - headerSize) / entrySize;

	int totalMagics = 0;
	for(int i = 0; i < hb::shared::limits::MaxMagicType; i++) {
		if (m_game->m_magic_config_list[i] != 0) {
			totalMagics++;
		}
	}

	int magicsSent = 0;
	int packetIndex = 0;

	do
	{
		std::memset(G_cData50000, 0, sizeof(G_cData50000));

		auto* pktHeader = reinterpret_cast<hb::net::PacketMagicConfigHeader*>(G_cData50000);
		pktHeader->header.msg_id = MsgId::MagicConfigContents;
		pktHeader->header.msg_type = MsgType::Confirm;
		pktHeader->totalMagics = static_cast<uint16_t>(totalMagics);
		pktHeader->packetIndex = static_cast<uint16_t>(packetIndex);

		auto* entries = reinterpret_cast<hb::net::PacketMagicConfigEntry*>(G_cData50000 + headerSize);

		uint16_t entriesInPacket = 0;
		int skipped = 0;

		for(int i = 0; i < hb::shared::limits::MaxMagicType && entriesInPacket < maxEntriesPerPacket; i++) {
			if (m_game->m_magic_config_list[i] == 0) {
				continue;
			}

			if (skipped < magicsSent) {
				skipped++;
				continue;
			}

			const CMagic* magic = m_game->m_magic_config_list[i];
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

		int ret = m_game->m_client_list[client_h]->m_socket->send_msg(G_cData50000, static_cast<int>(packetSize));
		switch (ret) {
		case sock::Event::QueueFull:
		case sock::Event::SocketError:
		case sock::Event::CriticalError:
		case sock::Event::SocketClosed:
			hb::logger::log("Failed to send magic configs: Client({}) Packet({})", client_h, packetIndex);
			m_game->delete_client(client_h, true, true);
			return false;
		}

		magicsSent += entriesInPacket;
		packetIndex++;
	} while (magicsSent < totalMagics);

	return true;
}

int MagicManager::client_motion_magic_handler(int client_h, short sX, short sY, direction dir)
{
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

	if (m_game->m_client_list[client_h]->m_status.invisibility) {
		m_game->m_status_effect_manager->set_invisibility_flag(client_h, hb::shared::owner_class::Player, false);
		m_game->m_delay_event_manager->remove_from_delay_event_list(client_h, hb::shared::owner_class::Player, hb::shared::magic::Invisibility);
		m_game->m_client_list[client_h]->m_magic_effect_status[hb::shared::magic::Invisibility] = 0;
	}

	m_game->m_client_list[client_h]->m_dir = dir;

	return 1; // the action pipeline sends the MotionConfirm
}

/// <summary>The working state that player_magic_handler's stages share: the 3.82 function's locals, unchanged.</summary>
struct MagicManager::player_cast_context
{
	int client_h;
	int dX, dY;
	short type;
	bool item_effect;
	int v1;
	uint16_t targetObjectID;

	short sX, sY, owner_h, magic_circle, rx, ry, level_magic;
	direction dir;
	char owner_type, name[hb::shared::limits::CharNameLen], item_name[hb::shared::limits::ItemNameLen], npc_waypoint[11], cName_Master[hb::shared::limits::CharNameLen], scan_message[256];
	double dv1, dv2, dv3, dv4;
	int err, ret, result, dice_res, naming_value, followers_num, erase_req, whether_bonus;
	int tX, tY, mana_cost, magic_attr;
	CItem* item;
	uint32_t time;
	short eq_status;
	int map_side;
	bool is_from_item;         // cast by an item, whatever item_effect becomes later
	bool is_fizzled = false;   // a fail roll ended it
	bool is_refused = false;   // an item's cast that did nothing
};

bool MagicManager::player_magic_handler(int client_h, int dX, int dY, short type, bool item_effect, int v1, uint16_t targetObjectID)
{
	player_cast_context c{client_h, dX, dY, type, item_effect, v1, targetObjectID};
	c.map_side = 0;
	c.is_from_item = item_effect;

	c.time = GameClock::GetTimeMS();
	if (!player_magic_admit(c)) return false;

	if (!player_magic_aim(c)) return false;

	if (!player_magic_gate(c)) return false;

	player_magic_cast_chance(c);

	player_magic_mana_cost(c);

	if (!player_magic_fail_rolls(c)) return c.is_fizzled;

	if (!player_magic_power(c)) return false;

	c.magic_attr = m_game->m_magic_config_list[c.type]->m_attribute;
	player_magic_reveal_caster(c);

	if (!player_magic_civil_rules(c)) return false;

	if (player_magic_is_immune_target(c)) return refuse_cast(c);

	if (m_game->m_magic_config_list[c.type]->m_delay_time == 0) {
		switch (m_game->m_magic_config_list[c.type]->m_type) {
		case hb::shared::magic::DamageSpot:
			player_magic_damage_spot(c);
			break;

		case hb::shared::magic::HpUpSpot:
			player_magic_hp_up_spot(c);
			break;

		case hb::shared::magic::DamageArea:
			player_magic_damage_area(c);
			break;

		case hb::shared::magic::SpDownSpot:
			break;

		case hb::shared::magic::SpDownArea:
			player_magic_sp_down_area(c);
			break;

		case hb::shared::magic::Polymorph:
			if (!player_magic_polymorph(c)) return !c.is_refused;
			break;

		case hb::shared::magic::Cancellation:
			player_magic_cancellation(c);
			break;

		case hb::shared::magic::DamageAreaNoSpotSpDown:
			player_magic_damage_area_no_spot_sp_down(c);
			break;

		case hb::shared::magic::DamageLinear:
			player_magic_damage_linear(c);
			break;

		case hb::shared::magic::IceLinear:
			if (!player_magic_ice_linear(c)) return !c.is_refused;
			break;

		case hb::shared::magic::Inhibition:
			if (!player_magic_inhibition(c)) return !c.is_refused;
			break;

		case hb::shared::magic::Tremor:
			player_magic_tremor(c);
			break;

		case hb::shared::magic::DamageAreaNoSpot:
			player_magic_damage_area_no_spot(c);
			break;

		case hb::shared::magic::SpUpArea:
			player_magic_sp_up_area(c);
			break;

		case hb::shared::magic::DamageLinearSpDown:
			if (!player_magic_damage_linear_sp_down(c)) return !c.is_refused;
			break;

		case hb::shared::magic::Teleport:
			player_magic_teleport(c);
			break;

		case hb::shared::magic::Summon:
			if (!player_magic_summon(c)) return !c.is_refused;
			break;

		case hb::shared::magic::Create:

			if (!player_magic_create(c)) return !c.is_refused;
			break;

		case hb::shared::magic::Protect:
			if (!player_magic_protect(c)) return !c.is_refused;
			break;

		case hb::shared::magic::Scan:
			if (!player_magic_scan(c)) return !c.is_refused;
			break;

		case hb::shared::magic::HoldObject:
			if (!player_magic_hold(c)) return !c.is_refused;
			break;

		case hb::shared::magic::Invisibility:
			if (!player_magic_invisibility(c)) return !c.is_refused;
			break;

		case hb::shared::magic::CreateDynamic:
			if (!player_magic_create_dynamic(c)) return !c.is_refused;
			break;

		case hb::shared::magic::Possession:
			if (!player_magic_possession(c)) return !c.is_refused;
			break;

		case hb::shared::magic::Confuse:
			if (!player_magic_confuse(c)) return !c.is_refused;
			break;

		case hb::shared::magic::Poison:
			if (!player_magic_poison(c)) return !c.is_refused;
			break;

		case hb::shared::magic::Berserk:
			if (!player_magic_berserk(c)) return !c.is_refused;
			break;

		case hb::shared::magic::DamageAreaArmorBreak:
			player_magic_damage_area_armor_break(c);
			break;

		case hb::shared::magic::Resurrection:
			if (!player_magic_resurrection(c)) return !c.is_refused;
			break;

		case hb::shared::magic::Ice:
			if (!player_magic_ice(c)) return !c.is_refused;
			break;

		default:
			break;
		}
	}
	else {
		if (!player_magic_delayed(c)) return !c.is_refused;
	}

	player_magic_finish(c);
	return true;
}

/// <summary>Ends a cast: pays the mana (none with a mana slate), trains the magic skill, sends the Mp notify and shows the spell.</summary>
/// <tags>mana, cast</tags>
void MagicManager::player_magic_finish(player_cast_context& c)
{
	if (m_game->m_client_list[c.client_h] == 0) return;

	if (m_game->m_client_list[c.client_h]->m_status.slate_mana) {
		c.mana_cost = 0;
	}

	m_game->m_client_list[c.client_h]->m_mp -= c.mana_cost; // value1 Mana Cost
	if (m_game->m_client_list[c.client_h]->m_mp < 0)
		m_game->m_client_list[c.client_h]->m_mp = 0;

	m_game->m_skill_manager->calculate_ssn_skill_index(c.client_h, 4, 1);

	m_game->send_notify_msg(0, c.client_h, Notify::Mp, 0, 0, 0, 0);

	hb::server::entity_stream::send_magic_effect_event(*m_game, m_game->m_client_list[c.client_h]->m_map_index,
		m_game->m_client_list[c.client_h]->m_x, m_game->m_client_list[c.client_h]->m_y, c.dX, c.dY, (c.type + 100), m_game->m_client_list[c.client_h]->m_type);
}

/// <summary>Marks an item's cast that did nothing, so that the item is kept (d-131). True when the cast came from an item.</summary>
/// <tags>cast, scroll, item kept</tags>
/// <remarks>Such a cast pays no mana, trains nothing and shows no spell: a kept scroll would train Magic for free. A cast of the player's own goes on as before.</remarks>
bool MagicManager::refuse_item_cast(player_cast_context& c)
{
	if (!c.is_from_item) return false;
	c.is_refused = true;
	return true;
}

/// <summary>Ends a cast that did nothing: the player's own pays for it, an item's is refused. Always false.</summary>
/// <tags>cast, refusal</tags>
bool MagicManager::refuse_cast(player_cast_context& c)
{
	if (!refuse_item_cast(c)) player_magic_finish(c);
	return false;
}

/// <summary>Admits the cast: the caster must exist and be initialised, and the magic pause is cleared.</summary>
/// <tags>cast</tags>
bool MagicManager::player_magic_admit(player_cast_context& c)
{
	if (m_game->m_client_list[c.client_h] == 0) return false;
	if (m_game->m_client_list[c.client_h]->m_is_init_complete == false) return false;
	m_game->m_client_list[c.client_h]->m_magic_pause_time = false;
	return true;
}

/// <summary>Aims the cast: clamps the target tile to the caster's view, snaps it to the aimed object's current server-side position when it is within auto-aim range (lag compensation), and keeps it on the map.</summary>
/// <tags>aim, auto-aim, viewport</tags>
bool MagicManager::player_magic_aim(player_cast_context& c)
{
	int casterX = m_game->m_client_list[c.client_h]->m_x;
	int casterY = m_game->m_client_list[c.client_h]->m_y;

	c.dX = hb::shared::action::clamp_cast_column(c.dX, casterX);
	c.dY = hb::shared::action::clamp_cast_row(c.dY, casterY);

	if (c.targetObjectID != 0)
	{
		int targetMapIndex = m_game->m_client_list[c.client_h]->m_map_index;
		int targetX = -1, targetY = -1;

		if (hb::shared::object_id::is_player_id(c.targetObjectID))
		{
			if ((c.targetObjectID > 0) && (c.targetObjectID < MaxClients) && m_game->m_client_list[c.targetObjectID] != nullptr)
			{
				// A player hidden from the caster cannot be named: snapping to his id would find his tile.
				if ((m_game->m_client_list[c.targetObjectID]->m_map_index == targetMapIndex) &&
					!hb::server::entity_stream::hidden_from(*m_game->m_client_list[c.targetObjectID], c.targetObjectID, *m_game->m_client_list[c.client_h], c.client_h))
				{
					targetX = m_game->m_client_list[c.targetObjectID]->m_x;
					targetY = m_game->m_client_list[c.targetObjectID]->m_y;
				}
			}
		}
		else
		{
			int npcIndex = hb::shared::object_id::ToNpcIndex(c.targetObjectID);
			if ((npcIndex > 0) && (npcIndex < MaxNpcs) && m_game->m_npc_list[npcIndex] != nullptr)
			{
				if (m_game->m_npc_list[npcIndex]->m_map_index == targetMapIndex)
				{
					targetX = m_game->m_npc_list[npcIndex]->m_x;
					targetY = m_game->m_npc_list[npcIndex]->m_y;
				}
			}
		}

		if (targetX >= 0 && targetY >= 0)
		{
			int distX = abs(targetX - c.dX);
			int distY = abs(targetY - c.dY);
			if (distX <= MaxAutoAimRange && distY <= MaxAutoAimRange &&
				hb::shared::action::in_cast_range(targetX - casterX, targetY - casterY))
			{
				c.dX = targetX;
				c.dY = targetY;
			}
		}
	}

	if ((c.dX < 0) || (c.dX >= m_game->m_map_list[m_game->m_client_list[c.client_h]->m_map_index]->m_size_x) ||
		(c.dY < 0) || (c.dY >= m_game->m_map_list[m_game->m_client_list[c.client_h]->m_map_index]->m_size_y)) return false;
	return true;
}

/// <summary>Applies the cast gates: rate limit, map, spell, mastery, INT, no-attack zones, inhibition, equipped hands and the precast count; returns false when the cast is refused.</summary>
/// <tags>cast, anti-cheat, no-attack zone, precast</tags>
bool MagicManager::player_magic_gate(player_cast_context& c)
{
	if (((c.time - m_game->m_client_list[c.client_h]->m_recent_attack_time) < 1000) && (c.item_effect == 0)) {
		hb::logger::warn<log_channel::security>("Fast cast detection: IP={} player={}, magic casting too fast", m_game->m_client_list[c.client_h]->m_ip_address, m_game->m_client_list[c.client_h]->m_char_name);
		return false;
	}
	m_game->m_client_list[c.client_h]->m_recent_attack_time = c.time;
	m_game->m_client_list[c.client_h]->m_last_action_time = c.time;

	if (m_game->m_client_list[c.client_h]->m_map_index < 0) return false;
	if (m_game->m_map_list[m_game->m_client_list[c.client_h]->m_map_index] == 0) return false;

	if ((c.type < 0) || (c.type >= 100))     return false;
	if (m_game->m_magic_config_list[c.type] == 0) return false;

	if ((c.item_effect == false) && (m_game->m_client_list[c.client_h]->m_magic_mastery[c.type] != 1)) return false;

	if (c.item_effect == false && m_game->m_magic_config_list[c.type]->m_intelligence_limit >
		(m_game->m_client_list[c.client_h]->m_int + m_game->m_client_list[c.client_h]->m_angelic_int))
	{
		m_game->send_notify_msg(0, c.client_h, Notify::NoticeMsg, 0, 0, 0,
			"Insufficient Intelligence to cast this spell.");
		return false;
	}

	// Only block offensive magic in no-attack zones; allow friendly spells (healing, buffs, teleport, create, etc.)
	if ((m_game->m_map_list[m_game->m_client_list[c.client_h]->m_map_index]->m_is_attack_enabled == false)
		&& c.type != 14)
	{

		switch (m_game->m_magic_config_list[c.type]->m_type)
		{
		case hb::shared::magic::DamageSpot:
		case hb::shared::magic::DamageArea:
		case hb::shared::magic::SpDownSpot:
		case hb::shared::magic::SpDownArea:
		case hb::shared::magic::HoldObject:
		case hb::shared::magic::Possession:
		case hb::shared::magic::Confuse:
		case hb::shared::magic::Poison:
		case hb::shared::magic::DamageLinear:
		case hb::shared::magic::DamageAreaNoSpot:
		case hb::shared::magic::Tremor:
		case hb::shared::magic::Ice:
		case hb::shared::magic::DamageAreaNoSpotSpDown:
		case hb::shared::magic::IceLinear:
		case hb::shared::magic::DamageAreaArmorBreak:
		case hb::shared::magic::DamageLinearSpDown:
		case hb::shared::magic::Inhibition:
			return false;
		}
	}

	if ((m_game->m_client_list[c.client_h]->m_status.inhibition_casting) && (c.item_effect != true)) {
		hb::server::entity_stream::send_event_to_near_client_type_a(*m_game, c.client_h, hb::shared::owner_class::Player, Type::Damage, Sentinel::MagicFailed, -1, 0);
		return false;
	}

	if (m_game->m_client_list[c.client_h]->m_item_equipment_status[to_int(EquipPos::RightHand)] != -1) {
		auto weapon_class = m_game->m_client_list[c.client_h]->get_equipped_weapon_class();
		if (weapon_class != hb::shared::item::weapon_class::wand) return false;
	}

	if ((m_game->m_client_list[c.client_h]->m_item_equipment_status[to_int(EquipPos::LeftHand)] != -1) ||
		(m_game->m_client_list[c.client_h]->m_item_equipment_status[to_int(EquipPos::TwoHand)] != -1)) return false;

	// spell_count -1 marks a cast interrupted by damage
	if ((c.item_effect == false) && (m_game->m_client_list[c.client_h]->m_spell_count == -1)) {
		m_game->m_client_list[c.client_h]->m_spell_count = 0;
		return false;
	}

	if (m_game->m_client_list[c.client_h]->m_inhibition) {
		hb::server::entity_stream::send_event_to_near_client_type_a(*m_game, c.client_h, hb::shared::owner_class::Player, Type::Damage, Sentinel::MagicFailed, -1, 0);
		return false;
	}

	if (m_game->m_magic_config_list[c.type]->m_type == 32) { // Invisiblity
		c.eq_status = m_game->m_client_list[c.client_h]->m_item_equipment_status[to_int(EquipPos::RightHand)];
		if ((c.eq_status != -1) && (m_game->m_client_list[c.client_h]->m_item_list[c.eq_status] != 0)) {
			if ((m_game->m_client_list[c.client_h]->m_item_list[c.eq_status]->m_id_num == 865) || (m_game->m_client_list[c.client_h]->m_item_list[c.eq_status]->m_id_num == 866)) {
				c.item_effect = true;
			}
		}
	}
	return true;
}

/// <summary>Computes the cast success chance (magic circle, INT, level, weather, weapon) and the weather bonus.</summary>
/// <tags>cast chance, weather</tags>
void MagicManager::player_magic_cast_chance(player_cast_context& c)
{
	c.sX = m_game->m_client_list[c.client_h]->m_x;
	c.sY = m_game->m_client_list[c.client_h]->m_y;

	c.magic_circle = (c.type / 10) + 1;
	if (m_game->m_client_list[c.client_h]->m_skill_mastery[4] == 0)
		c.dv1 = 1.0f;
	else c.dv1 = (double)m_game->m_client_list[c.client_h]->m_skill_mastery[4];

	if (c.item_effect) c.dv1 = (double)100.0f;
	c.dv2 = (double)(c.dv1 / 100.0f);
	c.dv3 = (double)_tmp_iMCProb[c.magic_circle];
	c.dv1 = c.dv2 * c.dv3;
	c.result = (int)c.dv1;

	if ((m_game->m_client_list[c.client_h]->m_int + m_game->m_client_list[c.client_h]->m_angelic_int) > 50)
		c.result += ((m_game->m_client_list[c.client_h]->m_int + m_game->m_client_list[c.client_h]->m_angelic_int) - 50) / 2;

	c.level_magic = (m_game->m_client_list[c.client_h]->m_level / 10);
	if (c.magic_circle != c.level_magic) {
		if (c.magic_circle > c.level_magic) {
			c.dv1 = (double)(m_game->m_client_list[c.client_h]->m_level - c.level_magic * 10);
			c.dv2 = (double)abs(c.magic_circle - c.level_magic) * _tmp_iMLevelPenalty[c.magic_circle];
			c.dv3 = (double)abs(c.magic_circle - c.level_magic) * 10;
			c.dv4 = (c.dv1 / c.dv3) * c.dv2;
			c.result -= abs(abs(c.magic_circle - c.level_magic) * _tmp_iMLevelPenalty[c.magic_circle] - (int)c.dv4);
		}
		else {
			c.result += 5 * abs(c.magic_circle - c.level_magic);
		}
	}

	switch (m_game->m_map_list[m_game->m_client_list[c.client_h]->m_map_index]->m_weather_status) {
	case 0: break;
	case 1: c.result = c.result - (c.result / 24); break;
	case 2:	c.result = c.result - (c.result / 12); break;
	case 3: c.result = c.result - (c.result / 5);  break;
	}

	if (m_game->m_client_list[c.client_h]->m_special_weapon_effect_type == 10) {
		c.dv1 = (double)c.result;
		c.dv2 = (double)(m_game->m_client_list[c.client_h]->m_special_weapon_effect_value * m_game->m_prefix_multiplier[10]);
		c.dv3 = c.dv1 + c.dv2;
		c.result = (int)c.dv3;
	}

	if (c.result <= 0) c.result = 1;

	c.whether_bonus = get_weather_magic_bonus_effect(c.type, m_game->m_map_list[m_game->m_client_list[c.client_h]->m_map_index]->m_weather_status);
}

/// <summary>Computes the mana cost: raised in safe attack mode outside fight zones, lowered by the mana save ratio.</summary>
/// <tags>mana, mana save</tags>
void MagicManager::player_magic_mana_cost(player_cast_context& c)
{
	c.mana_cost = m_game->m_magic_config_list[c.type]->m_value_1;
	if ((m_game->m_client_list[c.client_h]->m_is_safe_attack_mode) &&
		(m_game->m_map_list[m_game->m_client_list[c.client_h]->m_map_index]->m_is_fight_zone == false)) {
		c.mana_cost += (c.mana_cost / 2) - (c.mana_cost / 10);
	}

	if (m_game->m_client_list[c.client_h]->m_mana_save_ratio > 0) {
		c.dv1 = (double)m_game->m_client_list[c.client_h]->m_mana_save_ratio;
		c.dv2 = (double)(c.dv1 / 100.0f);
		c.dv3 = (double)c.mana_cost;
		c.dv1 = c.dv2 * c.dv3;
		c.dv2 = c.dv3 - c.dv1;
		c.mana_cost = (int)c.dv2;

		if (c.mana_cost <= 0) c.mana_cost = 1;
	}
}

/// <summary>Decides whether the cast fails: the success-chance roll, hunger or no stamina (10% chance), or not enough mana; returns false on failure.</summary>
/// <tags>mana, hunger, fail roll</tags>
bool MagicManager::player_magic_fail_rolls(player_cast_context& c)
{
	if (c.result < 100) {
		c.dice_res = hb::server::random_util::dice(1, 100);
		if (c.result < c.dice_res) {
			hb::server::entity_stream::send_event_to_near_client_type_a(*m_game, c.client_h, hb::shared::owner_class::Player, Type::Damage, Sentinel::MagicFailed, -1, 0);
			c.is_fizzled = true;
			return false;
		}
	}

	if (((m_game->m_client_list[c.client_h]->m_hunger_status <= 10) || (m_game->m_client_list[c.client_h]->m_sp <= 0)) && (hb::server::random_util::dice(1, 1000) <= 100)) {
		hb::server::entity_stream::send_event_to_near_client_type_a(*m_game, c.client_h, hb::shared::owner_class::Player, Type::Damage, Sentinel::MagicFailed, -1, 0);
		c.is_fizzled = true;
		return false;
	}

	if (m_game->m_client_list[c.client_h]->m_mp < c.mana_cost) {
		return false;
	}
	return true;
}

/// <summary>Computes the spell's hit ratio from magic skill, MAG and the level penalty; a category 1 spell is refused when the caster stands on a tile with attribute bits 0x05.</summary>
/// <tags>hit ratio, magic circle</tags>
bool MagicManager::player_magic_power(player_cast_context& c)
{
	c.result = m_game->m_client_list[c.client_h]->m_skill_mastery[4];
	if ((m_game->m_client_list[c.client_h]->m_mag + m_game->m_client_list[c.client_h]->m_angelic_mag) > 50) c.result += ((m_game->m_client_list[c.client_h]->m_mag + m_game->m_client_list[c.client_h]->m_angelic_mag) - 50);

	c.level_magic = (m_game->m_client_list[c.client_h]->m_level / 10);
	if (c.magic_circle != c.level_magic) {
		if (c.magic_circle > c.level_magic) {
			c.dv1 = (double)(m_game->m_client_list[c.client_h]->m_level - c.level_magic * 10);
			c.dv2 = (double)abs(c.magic_circle - c.level_magic) * _tmp_iMLevelPenalty[c.magic_circle];
			c.dv3 = (double)abs(c.magic_circle - c.level_magic) * 10;
			c.dv4 = (c.dv1 / c.dv3) * c.dv2;

			c.result -= abs(abs(c.magic_circle - c.level_magic) * _tmp_iMLevelPenalty[c.magic_circle] - (int)c.dv4);
		}
		else {
			c.result += 5 * abs(c.magic_circle - c.level_magic);
		}
	}

	c.result += m_game->m_client_list[c.client_h]->m_add_attack_ratio;
	if (c.result <= 0) c.result = 1;

	if (c.type >= 80) c.result += 10000;

	if (m_game->m_magic_config_list[c.type]->m_type == 28) {
		c.result += 10000;
	}

	if (m_game->m_magic_config_list[c.type]->m_category == 1) {
		if (m_game->m_map_list[m_game->m_client_list[c.client_h]->m_map_index]->get_attribute(c.sX, c.sY, 0x00000005) != 0) return false;
	}
	return true;
}

/// <summary>Breaks the caster's invisibility when a spell is cast.</summary>
/// <tags>invisibility</tags>
void MagicManager::player_magic_reveal_caster(player_cast_context& c)
{
	if (m_game->m_client_list[c.client_h]->m_status.invisibility) {
		m_game->m_status_effect_manager->set_invisibility_flag(c.client_h, hb::shared::owner_class::Player, false);
		m_game->m_delay_event_manager->remove_from_delay_event_list(c.client_h, hb::shared::owner_class::Player, hb::shared::magic::Invisibility);
		m_game->m_client_list[c.client_h]->m_magic_effect_status[hb::shared::magic::Invisibility] = 0;
	}
}

/// <summary>Refuses spells between civilians and combatants of opposing sides outside a crusade.</summary>
/// <tags>civilian, combatant, crusade</tags>
bool MagicManager::player_magic_civil_rules(player_cast_context& c)
{
	m_game->m_map_list[m_game->m_client_list[c.client_h]->m_map_index]->get_owner(&c.owner_h, &c.owner_type, c.dX, c.dY);
	if ((m_game->m_is_crusade_mode == false) && (c.owner_type == hb::shared::owner_class::Player)) {
		if ((m_game->m_client_list[c.client_h]->m_is_player_civil != true) && (m_game->m_client_list[c.owner_h]->m_is_player_civil)) {
			if (m_game->m_client_list[c.client_h]->m_side != m_game->m_client_list[c.owner_h]->m_side) return false;
		}
		else if ((m_game->m_client_list[c.client_h]->m_is_player_civil) && (m_game->m_client_list[c.owner_h]->m_is_player_civil == false)) {
			switch (m_game->m_magic_config_list[c.type]->m_type) {
			case 1:  // hb::shared::magic::DamageSpot
			case 4:  // hb::shared::magic::SpDownSpot 4
			case 8:  // hb::shared::magic::Teleport 8
			case 10: // hb::shared::magic::Create 10
			case 11: // hb::shared::magic::Protect 11
			case 12: // hb::shared::magic::HoldObject 12
			case 16: // hb::shared::magic::Confuse
			case 17: // hb::shared::magic::Poison
			case 32: // hb::shared::magic::Resurrection
				return false;
			}
		}
	}
	return true;
}

/// <summary>Whether the spell acts on the one player on the target tile and that player may not be touched (HH-0465): it is refused like any target the spell cannot take.</summary>
/// <tags>cast, immunity, buff, heal</tags>
/// <remarks>Harmful spells and Scan end in the resist checks, healing in effect_hp_up_spot; area spells, Summon and Resurrection test their own targets.</remarks>
bool MagicManager::player_magic_is_immune_target(const player_cast_context& c) const
{
	switch (m_game->m_magic_config_list[c.type]->m_type) {
	case hb::shared::magic::Polymorph:
	case hb::shared::magic::Cancellation:
	case hb::shared::magic::Inhibition:
	case hb::shared::magic::Protect:
	case hb::shared::magic::Berserk:
		break;

	case hb::shared::magic::Invisibility:
		if (m_game->m_magic_config_list[c.type]->m_value_4 == 1) break;
		return false; // value 2 reveals an area

	case hb::shared::magic::Poison:
		if (m_game->m_magic_config_list[c.type]->m_value_4 == 0) break;
		return false; // value 1 poisons: the resist checks protect the target, the caster is a criminal as ever

	default:
		return false;
	}

	short owner_h = 0;
	char owner_type = 0;
	m_game->m_map_list[m_game->m_client_list[c.client_h]->m_map_index]->get_owner(&owner_h, &owner_type, c.dX, c.dY);
	return hb::server::forced_logout::is_untouchable(*m_game, owner_h, owner_type);
}

/// <summary>Deals the spell's damage to whoever stands on the target tile, unless it resists the magic.</summary>
/// <tags>damage</tags>
void MagicManager::player_magic_damage_spot(player_cast_context& c)
{
	m_game->m_map_list[m_game->m_client_list[c.client_h]->m_map_index]->get_owner(&c.owner_h, &c.owner_type, c.dX, c.dY);
	if (m_game->m_combat_manager->check_resisting_magic_success(m_game->m_client_list[c.client_h]->m_dir, c.owner_h, c.owner_type, c.result) == false)
		m_game->m_combat_manager->effect_damage_spot(c.client_h, hb::shared::owner_class::Player, c.owner_h, c.owner_type, m_game->m_magic_config_list[c.type]->m_value_4, m_game->m_magic_config_list[c.type]->m_value_5, m_game->m_magic_config_list[c.type]->m_value_6 + c.whether_bonus, true, c.magic_attr);

	m_game->m_map_list[m_game->m_client_list[c.client_h]->m_map_index]->get_dead_owner(&c.owner_h, &c.owner_type, c.dX, c.dY);
	if ((c.owner_type == hb::shared::owner_class::Player) && (m_game->m_client_list[c.owner_h] != 0) && (m_game->m_client_list[c.owner_h]->m_hp > 0)) {
		if (m_game->m_combat_manager->check_resisting_magic_success(m_game->m_client_list[c.client_h]->m_dir, c.owner_h, c.owner_type, c.result) == false)
			m_game->m_combat_manager->effect_damage_spot(c.client_h, hb::shared::owner_class::Player, c.owner_h, c.owner_type, m_game->m_magic_config_list[c.type]->m_value_4, m_game->m_magic_config_list[c.type]->m_value_5, m_game->m_magic_config_list[c.type]->m_value_6 + c.whether_bonus, true, c.magic_attr);
	}
}

/// <summary>Heals whoever stands on the target tile.</summary>
/// <tags>heal, hp</tags>
void MagicManager::player_magic_hp_up_spot(player_cast_context& c)
{
	m_game->m_map_list[m_game->m_client_list[c.client_h]->m_map_index]->get_owner(&c.owner_h, &c.owner_type, c.dX, c.dY);
	m_game->m_combat_manager->effect_hp_up_spot(c.client_h, hb::shared::owner_class::Player, c.owner_h, c.owner_type, m_game->m_magic_config_list[c.type]->m_value_4, m_game->m_magic_config_list[c.type]->m_value_5, m_game->m_magic_config_list[c.type]->m_value_6);
}

/// <summary>Deals the spell's damage on the target tile and in the area around it, unless a target resists the magic.</summary>
/// <tags>damage, area</tags>
void MagicManager::player_magic_damage_area(player_cast_context& c)
{
	m_game->m_map_list[m_game->m_client_list[c.client_h]->m_map_index]->get_owner(&c.owner_h, &c.owner_type, c.dX, c.dY);
	if (m_game->m_combat_manager->check_resisting_magic_success(m_game->m_client_list[c.client_h]->m_dir, c.owner_h, c.owner_type, c.result) == false)
		m_game->m_combat_manager->effect_damage_spot(c.client_h, hb::shared::owner_class::Player, c.owner_h, c.owner_type, m_game->m_magic_config_list[c.type]->m_value_4, m_game->m_magic_config_list[c.type]->m_value_5, m_game->m_magic_config_list[c.type]->m_value_6 + c.whether_bonus, true, c.magic_attr);

	m_game->m_map_list[m_game->m_client_list[c.client_h]->m_map_index]->get_dead_owner(&c.owner_h, &c.owner_type, c.dX, c.dY);
	if ((c.owner_type == hb::shared::owner_class::Player) && (m_game->m_client_list[c.owner_h] != 0) && (m_game->m_client_list[c.owner_h]->m_hp > 0)) {
		if (m_game->m_combat_manager->check_resisting_magic_success(m_game->m_client_list[c.client_h]->m_dir, c.owner_h, c.owner_type, c.result) == false)
			m_game->m_combat_manager->effect_damage_spot(c.client_h, hb::shared::owner_class::Player, c.owner_h, c.owner_type, m_game->m_magic_config_list[c.type]->m_value_4, m_game->m_magic_config_list[c.type]->m_value_5, m_game->m_magic_config_list[c.type]->m_value_6 + c.whether_bonus, true, c.magic_attr);
	}

	for(int iy = c.dY - m_game->m_magic_config_list[c.type]->m_value_3; iy <= c.dY + m_game->m_magic_config_list[c.type]->m_value_3; iy++)
		for(int ix = c.dX - m_game->m_magic_config_list[c.type]->m_value_2; ix <= c.dX + m_game->m_magic_config_list[c.type]->m_value_2; ix++) {
			m_game->m_map_list[m_game->m_client_list[c.client_h]->m_map_index]->get_owner(&c.owner_h, &c.owner_type, ix, iy);
			if (m_game->m_combat_manager->check_resisting_magic_success(m_game->m_client_list[c.client_h]->m_dir, c.owner_h, c.owner_type, c.result) == false)
				m_game->m_combat_manager->effect_damage_spot_damage_move(c.client_h, hb::shared::owner_class::Player, c.owner_h, c.owner_type, c.dX, c.dY, m_game->m_magic_config_list[c.type]->m_value_7, m_game->m_magic_config_list[c.type]->m_value_8, m_game->m_magic_config_list[c.type]->m_value_9 + c.whether_bonus, false, c.magic_attr);

			m_game->m_map_list[m_game->m_client_list[c.client_h]->m_map_index]->get_dead_owner(&c.owner_h, &c.owner_type, ix, iy);
			if ((c.owner_type == hb::shared::owner_class::Player) && (m_game->m_client_list[c.owner_h] != 0) && (m_game->m_client_list[c.owner_h]->m_hp > 0)) {
				if (m_game->m_combat_manager->check_resisting_magic_success(m_game->m_client_list[c.client_h]->m_dir, c.owner_h, c.owner_type, c.result) == false)
					m_game->m_combat_manager->effect_damage_spot_damage_move(c.client_h, hb::shared::owner_class::Player, c.owner_h, c.owner_type, c.dX, c.dY, m_game->m_magic_config_list[c.type]->m_value_7, m_game->m_magic_config_list[c.type]->m_value_8, m_game->m_magic_config_list[c.type]->m_value_9 + c.whether_bonus, false, c.magic_attr);
			}
		}
}

/// <summary>Drains stamina on the target tile and in the area around it, unless a target resists the magic.</summary>
/// <tags>stamina, area</tags>
void MagicManager::player_magic_sp_down_area(player_cast_context& c)
{
	m_game->m_map_list[m_game->m_client_list[c.client_h]->m_map_index]->get_owner(&c.owner_h, &c.owner_type, c.dX, c.dY);
	if (m_game->m_combat_manager->check_resisting_magic_success(m_game->m_client_list[c.client_h]->m_dir, c.owner_h, c.owner_type, c.result) == false)
		m_game->m_combat_manager->effect_sp_down_spot(c.client_h, hb::shared::owner_class::Player, c.owner_h, c.owner_type, m_game->m_magic_config_list[c.type]->m_value_4, m_game->m_magic_config_list[c.type]->m_value_5, m_game->m_magic_config_list[c.type]->m_value_6);
	for(int iy = c.dY - m_game->m_magic_config_list[c.type]->m_value_3; iy <= c.dY + m_game->m_magic_config_list[c.type]->m_value_3; iy++)
		for(int ix = c.dX - m_game->m_magic_config_list[c.type]->m_value_2; ix <= c.dX + m_game->m_magic_config_list[c.type]->m_value_2; ix++) {
			m_game->m_map_list[m_game->m_client_list[c.client_h]->m_map_index]->get_owner(&c.owner_h, &c.owner_type, ix, iy);
			if (m_game->m_combat_manager->check_resisting_magic_success(m_game->m_client_list[c.client_h]->m_dir, c.owner_h, c.owner_type, c.result) == false)
				m_game->m_combat_manager->effect_sp_down_spot(c.client_h, hb::shared::owner_class::Player, c.owner_h, c.owner_type, m_game->m_magic_config_list[c.type]->m_value_7, m_game->m_magic_config_list[c.type]->m_value_8, m_game->m_magic_config_list[c.type]->m_value_9);
		}
}

/// <summary>Transforms the player or NPC on the target tile for the spell's duration and schedules the end of the effect.</summary>
/// <tags>polymorph, transformation</tags>
bool MagicManager::player_magic_polymorph(player_cast_context& c)
{
	m_game->m_map_list[m_game->m_client_list[c.client_h]->m_map_index]->get_owner(&c.owner_h, &c.owner_type, c.dX, c.dY);
	if (1) { // m_game->m_combat_manager->check_resisting_magic_success(m_game->m_client_list[client_h]->m_dir, owner_h, owner_type, result) == false) {
		switch (c.owner_type) {
		case hb::shared::owner_class::Player:
			if (m_game->m_client_list[c.owner_h] == 0) { player_magic_finish(c); return false; }
			if (m_game->m_client_list[c.owner_h]->m_magic_effect_status[hb::shared::magic::Polymorph] != 0) { player_magic_finish(c); return false; }
			m_game->m_client_list[c.owner_h]->m_magic_effect_status[hb::shared::magic::Polymorph] = (char)m_game->m_magic_config_list[c.type]->m_value_4;
			m_game->m_client_list[c.owner_h]->m_original_type = m_game->m_client_list[c.owner_h]->m_type;
			m_game->m_client_list[c.owner_h]->m_type = 18;
			hb::server::entity_stream::send_event_to_near_client_type_a(*m_game, c.owner_h, hb::shared::owner_class::Player, Type::NullAction, 0, 0, 0);
			break;

		case hb::shared::owner_class::Npc:
			if (m_game->m_npc_list[c.owner_h] == 0) { player_magic_finish(c); return false; }
			if (m_game->m_npc_list[c.owner_h]->m_magic_effect_status[hb::shared::magic::Polymorph] != 0) { player_magic_finish(c); return false; }
			m_game->m_npc_list[c.owner_h]->m_magic_effect_status[hb::shared::magic::Polymorph] = (char)m_game->m_magic_config_list[c.type]->m_value_4;
			m_game->m_npc_list[c.owner_h]->m_original_type = m_game->m_npc_list[c.owner_h]->m_type;
			m_game->m_npc_list[c.owner_h]->m_type = 18;
			hb::server::entity_stream::send_event_to_near_client_type_a(*m_game, c.owner_h, hb::shared::owner_class::Npc, Type::NullAction, 0, 0, 0);
			break;
		}

		m_game->m_delay_event_manager->register_delay_event(sdelay::Type::MagicRelease, hb::shared::magic::Polymorph, c.time + (m_game->m_magic_config_list[c.type]->m_last_time * 1000),
			c.owner_h, c.owner_type, 0, 0, 0, m_game->m_magic_config_list[c.type]->m_value_4, 0, 0);

		if (c.owner_type == hb::shared::owner_class::Player)
			m_game->send_notify_msg(0, c.owner_h, Notify::MagicEffectOn, hb::shared::magic::Polymorph, m_game->m_magic_config_list[c.type]->m_value_4, 0, 0);
	}
	return true;
}

/// <summary>Strips the magical status effects from the player on the target tile: invisibility, illusion, shields, magic and arrow protection, berserk, ice and paralysis.</summary>
/// <tags>cancellation, dispel, status effect</tags>
void MagicManager::player_magic_cancellation(player_cast_context& c)
{
	m_game->m_map_list[m_game->m_client_list[c.client_h]->m_map_index]->get_owner(&c.owner_h, &c.owner_type, c.dX, c.dY);
	if ((c.owner_type == hb::shared::owner_class::Player) && (m_game->m_client_list[c.owner_h] != 0) && (m_game->m_client_list[c.owner_h]->m_hp > 0)) {
		// Removes Invisibility Flag 0x0010
		m_game->m_status_effect_manager->set_invisibility_flag(c.owner_h, c.owner_type, false);

		// Removes Illusion Flag 0x01000000
		m_game->m_status_effect_manager->set_illusion_flag(c.owner_h, c.owner_type, false);

		// Removes Defense Shield Flag 0x02000000
		// Removes Great Defense Shield Flag 0x02000000
		m_game->m_status_effect_manager->set_defense_shield_flag(c.owner_h, c.owner_type, false);

		// Removes Absolute Magic Protection Flag 0x04000000	
		// Removes Protection From Magic Flag 0x04000000
		m_game->m_status_effect_manager->set_magic_protection_flag(c.owner_h, c.owner_type, false);

		// Removes Protection From Arrow Flag 0x08000000
		m_game->m_status_effect_manager->set_protection_from_arrow_flag(c.owner_h, c.owner_type, false);

		// Removes Illusion Movement Flag 0x00200000
		m_game->m_status_effect_manager->set_illusion_movement_flag(c.owner_h, c.owner_type, false);

		// Removes Berserk Flag 0x0020
		m_game->m_status_effect_manager->set_berserk_flag(c.owner_h, c.owner_type, false);

		//Removes ice-added 
		m_game->m_status_effect_manager->set_ice_flag(c.owner_h, c.owner_type, false);

		//Remove paralyse

		m_game->m_delay_event_manager->remove_from_delay_event_list(c.owner_h, hb::shared::owner_class::Player, hb::shared::magic::Ice);
		m_game->m_delay_event_manager->register_delay_event(sdelay::Type::MagicRelease, hb::shared::magic::Ice, c.time + (m_game->m_magic_config_list[c.type]->m_last_time),
			c.owner_h, c.owner_type, 0, 0, 0, m_game->m_magic_config_list[c.type]->m_value_4, 0, 0);

		m_game->m_delay_event_manager->remove_from_delay_event_list(c.owner_h, hb::shared::owner_class::Player, hb::shared::magic::HoldObject);
		m_game->m_delay_event_manager->register_delay_event(sdelay::Type::MagicRelease, hb::shared::magic::HoldObject, c.time + (m_game->m_magic_config_list[c.type]->m_last_time),
			c.owner_h, c.owner_type, 0, 0, 0, m_game->m_magic_config_list[c.type]->m_value_4, 0, 0);

		m_game->m_delay_event_manager->remove_from_delay_event_list(c.owner_h, hb::shared::owner_class::Player, hb::shared::magic::Inhibition);
		m_game->m_delay_event_manager->register_delay_event(sdelay::Type::MagicRelease, hb::shared::magic::Inhibition, c.time + (m_game->m_magic_config_list[c.type]->m_last_time),
			c.owner_h, c.owner_type, 0, 0, 0, m_game->m_magic_config_list[c.type]->m_value_4, 0, 0);

		m_game->m_delay_event_manager->remove_from_delay_event_list(c.owner_h, hb::shared::owner_class::Player, hb::shared::magic::Invisibility);
		m_game->m_delay_event_manager->register_delay_event(sdelay::Type::MagicRelease, hb::shared::magic::Invisibility, c.time + (m_game->m_magic_config_list[c.type]->m_last_time),
			c.owner_h, c.owner_type, 0, 0, 0, m_game->m_magic_config_list[c.type]->m_value_4, 0, 0);

		m_game->m_delay_event_manager->remove_from_delay_event_list(c.owner_h, hb::shared::owner_class::Player, hb::shared::magic::Berserk);
		m_game->m_delay_event_manager->register_delay_event(sdelay::Type::MagicRelease, hb::shared::magic::Berserk, c.time + (m_game->m_magic_config_list[c.type]->m_last_time),
			c.owner_h, c.owner_type, 0, 0, 0, m_game->m_magic_config_list[c.type]->m_value_4, 0, 0);

		m_game->m_delay_event_manager->remove_from_delay_event_list(c.owner_h, hb::shared::owner_class::Player, hb::shared::magic::Protect);
		m_game->m_delay_event_manager->register_delay_event(sdelay::Type::MagicRelease, hb::shared::magic::Protect, c.time + (m_game->m_magic_config_list[c.type]->m_last_time),
			c.owner_h, c.owner_type, 0, 0, 0, m_game->m_magic_config_list[c.type]->m_value_4, 0, 0);

		m_game->m_delay_event_manager->remove_from_delay_event_list(c.owner_h, hb::shared::owner_class::Player, hb::shared::magic::Confuse);
		m_game->m_delay_event_manager->register_delay_event(sdelay::Type::MagicRelease, hb::shared::magic::Confuse, c.time + (m_game->m_magic_config_list[c.type]->m_last_time),
			c.owner_h, c.owner_type, 0, 0, 0, m_game->m_magic_config_list[c.type]->m_value_4, 0, 0);

		hb::server::entity_stream::send_event_to_near_client_type_a(*m_game, c.owner_h, hb::shared::owner_class::Player, Type::NullAction, 0, 0, 0);
	}
}

/// <summary>Deals the spell's damage and drains stamina on every tile of the area around the target, unless a target resists the magic.</summary>
/// <tags>damage, stamina, area</tags>
void MagicManager::player_magic_damage_area_no_spot_sp_down(player_cast_context& c)
{
	for(int iy = c.dY - m_game->m_magic_config_list[c.type]->m_value_3; iy <= c.dY + m_game->m_magic_config_list[c.type]->m_value_3; iy++)
		for(int ix = c.dX - m_game->m_magic_config_list[c.type]->m_value_2; ix <= c.dX + m_game->m_magic_config_list[c.type]->m_value_2; ix++) {
			m_game->m_map_list[m_game->m_client_list[c.client_h]->m_map_index]->get_owner(&c.owner_h, &c.owner_type, ix, iy);
			if (m_game->m_combat_manager->check_resisting_magic_success(m_game->m_client_list[c.client_h]->m_dir, c.owner_h, c.owner_type, c.result) == false) {
				m_game->m_combat_manager->effect_damage_spot_damage_move(c.client_h, hb::shared::owner_class::Player, c.owner_h, c.owner_type, c.dX, c.dY, m_game->m_magic_config_list[c.type]->m_value_4, m_game->m_magic_config_list[c.type]->m_value_5, m_game->m_magic_config_list[c.type]->m_value_6 + c.whether_bonus, false, c.magic_attr);
				m_game->m_combat_manager->effect_sp_down_spot(c.client_h, hb::shared::owner_class::Player, c.owner_h, c.owner_type, m_game->m_magic_config_list[c.type]->m_value_7, m_game->m_magic_config_list[c.type]->m_value_8, m_game->m_magic_config_list[c.type]->m_value_9);
			}

			m_game->m_map_list[m_game->m_client_list[c.client_h]->m_map_index]->get_dead_owner(&c.owner_h, &c.owner_type, ix, iy);
			if ((c.owner_type == hb::shared::owner_class::Player) && (m_game->m_client_list[c.owner_h] != 0) &&
				(m_game->m_client_list[c.owner_h]->m_hp > 0)) {
				if (m_game->m_combat_manager->check_resisting_magic_success(m_game->m_client_list[c.client_h]->m_dir, c.owner_h, c.owner_type, c.result) == false) {
					m_game->m_combat_manager->effect_damage_spot_damage_move(c.client_h, hb::shared::owner_class::Player, c.owner_h, c.owner_type, c.dX, c.dY, m_game->m_magic_config_list[c.type]->m_value_4, m_game->m_magic_config_list[c.type]->m_value_5, m_game->m_magic_config_list[c.type]->m_value_6 + c.whether_bonus, false, c.magic_attr);
					m_game->m_combat_manager->effect_sp_down_spot(c.client_h, hb::shared::owner_class::Player, c.owner_h, c.owner_type, m_game->m_magic_config_list[c.type]->m_value_7, m_game->m_magic_config_list[c.type]->m_value_8, m_game->m_magic_config_list[c.type]->m_value_9);
				}
			}
		}
}

/// <summary>Fires a line from the caster toward the target tile that damages whoever stands along it, unless they resist the magic.</summary>
/// <tags>damage, line</tags>
void MagicManager::player_magic_damage_linear(player_cast_context& c)
{
	c.sX = m_game->m_client_list[c.client_h]->m_x;
	c.sY = m_game->m_client_list[c.client_h]->m_y;

	for(int i = 2; i < 10; i++) {
		c.err = 0;
		CMisc::GetPoint2(c.sX, c.sY, c.dX, c.dY, &c.tX, &c.tY, &c.err, i);

		m_game->m_map_list[m_game->m_client_list[c.client_h]->m_map_index]->get_owner(&c.owner_h, &c.owner_type, c.tX, c.tY);
		if (m_game->m_combat_manager->check_resisting_magic_success(m_game->m_client_list[c.client_h]->m_dir, c.owner_h, c.owner_type, c.result) == false)
			m_game->m_combat_manager->effect_damage_spot_damage_move(c.client_h, hb::shared::owner_class::Player, c.owner_h, c.owner_type, c.sX, c.sY, m_game->m_magic_config_list[c.type]->m_value_7, m_game->m_magic_config_list[c.type]->m_value_8, m_game->m_magic_config_list[c.type]->m_value_9 + c.whether_bonus, false, c.magic_attr);

		m_game->m_map_list[m_game->m_client_list[c.client_h]->m_map_index]->get_dead_owner(&c.owner_h, &c.owner_type, c.tX, c.tY);
		if ((c.owner_type == hb::shared::owner_class::Player) && (m_game->m_client_list[c.owner_h] != 0) &&
			(m_game->m_client_list[c.owner_h]->m_hp > 0)) {
			if (m_game->m_combat_manager->check_resisting_magic_success(m_game->m_client_list[c.client_h]->m_dir, c.owner_h, c.owner_type, c.result) == false)
				m_game->m_combat_manager->effect_damage_spot(c.client_h, hb::shared::owner_class::Player, c.owner_h, c.owner_type, m_game->m_magic_config_list[c.type]->m_value_7, m_game->m_magic_config_list[c.type]->m_value_8, m_game->m_magic_config_list[c.type]->m_value_9 + c.whether_bonus, false, c.magic_attr);
		}

		m_game->m_map_list[m_game->m_client_list[c.client_h]->m_map_index]->get_owner(&c.owner_h, &c.owner_type, c.tX - 1, c.tY);
		if (m_game->m_combat_manager->check_resisting_magic_success(m_game->m_client_list[c.client_h]->m_dir, c.owner_h, c.owner_type, c.result) == false)
			m_game->m_combat_manager->effect_damage_spot_damage_move(c.client_h, hb::shared::owner_class::Player, c.owner_h, c.owner_type, c.sX, c.sY, m_game->m_magic_config_list[c.type]->m_value_7, m_game->m_magic_config_list[c.type]->m_value_8, m_game->m_magic_config_list[c.type]->m_value_9 + c.whether_bonus, false, c.magic_attr);

		m_game->m_map_list[m_game->m_client_list[c.client_h]->m_map_index]->get_dead_owner(&c.owner_h, &c.owner_type, c.tX - 1, c.tY);
		if ((c.owner_type == hb::shared::owner_class::Player) && (m_game->m_client_list[c.owner_h] != 0) &&
			(m_game->m_client_list[c.owner_h]->m_hp > 0)) {
			if (m_game->m_combat_manager->check_resisting_magic_success(m_game->m_client_list[c.client_h]->m_dir, c.owner_h, c.owner_type, c.result) == false)
				m_game->m_combat_manager->effect_damage_spot(c.client_h, hb::shared::owner_class::Player, c.owner_h, c.owner_type, m_game->m_magic_config_list[c.type]->m_value_7, m_game->m_magic_config_list[c.type]->m_value_8, m_game->m_magic_config_list[c.type]->m_value_9 + c.whether_bonus, false, c.magic_attr);
		}

		m_game->m_map_list[m_game->m_client_list[c.client_h]->m_map_index]->get_owner(&c.owner_h, &c.owner_type, c.tX + 1, c.tY);
		if (m_game->m_combat_manager->check_resisting_magic_success(m_game->m_client_list[c.client_h]->m_dir, c.owner_h, c.owner_type, c.result) == false)
			m_game->m_combat_manager->effect_damage_spot_damage_move(c.client_h, hb::shared::owner_class::Player, c.owner_h, c.owner_type, c.sX, c.sY, m_game->m_magic_config_list[c.type]->m_value_7, m_game->m_magic_config_list[c.type]->m_value_8, m_game->m_magic_config_list[c.type]->m_value_9 + c.whether_bonus, false, c.magic_attr);

		m_game->m_map_list[m_game->m_client_list[c.client_h]->m_map_index]->get_dead_owner(&c.owner_h, &c.owner_type, c.tX + 1, c.tY);
		if ((c.owner_type == hb::shared::owner_class::Player) && (m_game->m_client_list[c.owner_h] != 0) &&
			(m_game->m_client_list[c.owner_h]->m_hp > 0)) {
			if (m_game->m_combat_manager->check_resisting_magic_success(m_game->m_client_list[c.client_h]->m_dir, c.owner_h, c.owner_type, c.result) == false)
				m_game->m_combat_manager->effect_damage_spot(c.client_h, hb::shared::owner_class::Player, c.owner_h, c.owner_type, m_game->m_magic_config_list[c.type]->m_value_7, m_game->m_magic_config_list[c.type]->m_value_8, m_game->m_magic_config_list[c.type]->m_value_9 + c.whether_bonus, false, c.magic_attr);
		}

		m_game->m_map_list[m_game->m_client_list[c.client_h]->m_map_index]->get_owner(&c.owner_h, &c.owner_type, c.tX, c.tY - 1);
		if (m_game->m_combat_manager->check_resisting_magic_success(m_game->m_client_list[c.client_h]->m_dir, c.owner_h, c.owner_type, c.result) == false)
			m_game->m_combat_manager->effect_damage_spot_damage_move(c.client_h, hb::shared::owner_class::Player, c.owner_h, c.owner_type, c.sX, c.sY, m_game->m_magic_config_list[c.type]->m_value_7, m_game->m_magic_config_list[c.type]->m_value_8, m_game->m_magic_config_list[c.type]->m_value_9 + c.whether_bonus, false, c.magic_attr);

		m_game->m_map_list[m_game->m_client_list[c.client_h]->m_map_index]->get_dead_owner(&c.owner_h, &c.owner_type, c.tX, c.tY - 1);
		if ((c.owner_type == hb::shared::owner_class::Player) && (m_game->m_client_list[c.owner_h] != 0) &&
			(m_game->m_client_list[c.owner_h]->m_hp > 0)) {
			if (m_game->m_combat_manager->check_resisting_magic_success(m_game->m_client_list[c.client_h]->m_dir, c.owner_h, c.owner_type, c.result) == false)
				m_game->m_combat_manager->effect_damage_spot(c.client_h, hb::shared::owner_class::Player, c.owner_h, c.owner_type, m_game->m_magic_config_list[c.type]->m_value_7, m_game->m_magic_config_list[c.type]->m_value_8, m_game->m_magic_config_list[c.type]->m_value_9 + c.whether_bonus, false, c.magic_attr);
		}

		m_game->m_map_list[m_game->m_client_list[c.client_h]->m_map_index]->get_owner(&c.owner_h, &c.owner_type, c.tX, c.tY + 1);
		if (m_game->m_combat_manager->check_resisting_magic_success(m_game->m_client_list[c.client_h]->m_dir, c.owner_h, c.owner_type, c.result) == false)
			m_game->m_combat_manager->effect_damage_spot_damage_move(c.client_h, hb::shared::owner_class::Player, c.owner_h, c.owner_type, c.sX, c.sY, m_game->m_magic_config_list[c.type]->m_value_7, m_game->m_magic_config_list[c.type]->m_value_8, m_game->m_magic_config_list[c.type]->m_value_9 + c.whether_bonus, false, c.magic_attr);

		m_game->m_map_list[m_game->m_client_list[c.client_h]->m_map_index]->get_dead_owner(&c.owner_h, &c.owner_type, c.tX, c.tY + 1);
		if ((c.owner_type == hb::shared::owner_class::Player) && (m_game->m_client_list[c.owner_h] != 0) &&
			(m_game->m_client_list[c.owner_h]->m_hp > 0)) {
			if (m_game->m_combat_manager->check_resisting_magic_success(m_game->m_client_list[c.client_h]->m_dir, c.owner_h, c.owner_type, c.result) == false)
				m_game->m_combat_manager->effect_damage_spot(c.client_h, hb::shared::owner_class::Player, c.owner_h, c.owner_type, m_game->m_magic_config_list[c.type]->m_value_7, m_game->m_magic_config_list[c.type]->m_value_8, m_game->m_magic_config_list[c.type]->m_value_9 + c.whether_bonus, false, c.magic_attr);
		}

		if ((abs(c.tX - c.dX) <= 1) && (abs(c.tY - c.dY) <= 1)) break;
	}

	for(int iy = c.dY - m_game->m_magic_config_list[c.type]->m_value_3; iy <= c.dY + m_game->m_magic_config_list[c.type]->m_value_3; iy++)
		for(int ix = c.dX - m_game->m_magic_config_list[c.type]->m_value_2; ix <= c.dX + m_game->m_magic_config_list[c.type]->m_value_2; ix++) {
			m_game->m_map_list[m_game->m_client_list[c.client_h]->m_map_index]->get_owner(&c.owner_h, &c.owner_type, ix, iy);
			if (m_game->m_combat_manager->check_resisting_magic_success(m_game->m_client_list[c.client_h]->m_dir, c.owner_h, c.owner_type, c.result) == false)
				m_game->m_combat_manager->effect_damage_spot_damage_move(c.client_h, hb::shared::owner_class::Player, c.owner_h, c.owner_type, c.dX, c.dY, m_game->m_magic_config_list[c.type]->m_value_7, m_game->m_magic_config_list[c.type]->m_value_8, m_game->m_magic_config_list[c.type]->m_value_9 + c.whether_bonus, false, c.magic_attr);

			m_game->m_map_list[m_game->m_client_list[c.client_h]->m_map_index]->get_dead_owner(&c.owner_h, &c.owner_type, ix, iy);
			if ((c.owner_type == hb::shared::owner_class::Player) && (m_game->m_client_list[c.owner_h] != 0) &&
				(m_game->m_client_list[c.owner_h]->m_hp > 0)) {
				if (m_game->m_combat_manager->check_resisting_magic_success(m_game->m_client_list[c.client_h]->m_dir, c.owner_h, c.owner_type, c.result) == false)
					m_game->m_combat_manager->effect_damage_spot_damage_move(c.client_h, hb::shared::owner_class::Player, c.owner_h, c.owner_type, c.dX, c.dY, m_game->m_magic_config_list[c.type]->m_value_7, m_game->m_magic_config_list[c.type]->m_value_8, m_game->m_magic_config_list[c.type]->m_value_9 + c.whether_bonus, false, c.magic_attr);
			}
		}

	m_game->m_map_list[m_game->m_client_list[c.client_h]->m_map_index]->get_owner(&c.owner_h, &c.owner_type, c.dX, c.dY);
	if (m_game->m_combat_manager->check_resisting_magic_success(m_game->m_client_list[c.client_h]->m_dir, c.owner_h, c.owner_type, c.result) == false)
		m_game->m_combat_manager->effect_damage_spot(c.client_h, hb::shared::owner_class::Player, c.owner_h, c.owner_type, m_game->m_magic_config_list[c.type]->m_value_4, m_game->m_magic_config_list[c.type]->m_value_5, m_game->m_magic_config_list[c.type]->m_value_6 + c.whether_bonus, true, c.magic_attr); // v1.41 false

	m_game->m_map_list[m_game->m_client_list[c.client_h]->m_map_index]->get_dead_owner(&c.owner_h, &c.owner_type, c.dX, c.dY);
	if ((c.owner_type == hb::shared::owner_class::Player) && (m_game->m_client_list[c.owner_h] != 0) &&
		(m_game->m_client_list[c.owner_h]->m_hp > 0)) {
		if (m_game->m_combat_manager->check_resisting_magic_success(m_game->m_client_list[c.client_h]->m_dir, c.owner_h, c.owner_type, c.result) == false)
			m_game->m_combat_manager->effect_damage_spot(c.client_h, hb::shared::owner_class::Player, c.owner_h, c.owner_type, m_game->m_magic_config_list[c.type]->m_value_4, m_game->m_magic_config_list[c.type]->m_value_5, m_game->m_magic_config_list[c.type]->m_value_6 + c.whether_bonus, true, c.magic_attr); // v1.41 false
	}
}

/// <summary>Fires a line of ice from the caster toward the target tile that damages, and may freeze, whoever stands along it.</summary>
/// <tags>ice, freeze, line</tags>
bool MagicManager::player_magic_ice_linear(player_cast_context& c)
{
	c.sX = m_game->m_client_list[c.client_h]->m_x;
	c.sY = m_game->m_client_list[c.client_h]->m_y;

	for(int i = 2; i < 10; i++) {
		c.err = 0;
		CMisc::GetPoint2(c.sX, c.sY, c.dX, c.dY, &c.tX, &c.tY, &c.err, i);

		m_game->m_map_list[m_game->m_client_list[c.client_h]->m_map_index]->get_owner(&c.owner_h, &c.owner_type, c.tX, c.tY);
		if (m_game->m_combat_manager->check_resisting_magic_success(m_game->m_client_list[c.client_h]->m_dir, c.owner_h, c.owner_type, c.result) == false) {
			m_game->m_combat_manager->effect_damage_spot_damage_move(c.client_h, hb::shared::owner_class::Player, c.owner_h, c.owner_type, c.sX, c.sY, m_game->m_magic_config_list[c.type]->m_value_7, m_game->m_magic_config_list[c.type]->m_value_8, m_game->m_magic_config_list[c.type]->m_value_9 + c.whether_bonus, false, c.magic_attr);
			switch (c.owner_type) {
			case hb::shared::owner_class::Player:
				if (m_game->m_client_list[c.owner_h] == 0) { player_magic_finish(c); return false; }
				if (m_game->m_client_list[c.owner_h]->m_hp < 0) { player_magic_finish(c); return false; }
				if ((m_game->m_client_list[c.owner_h]->m_hp > 0) && (m_game->m_combat_manager->check_resisting_ice_success(m_game->m_client_list[c.client_h]->m_dir, c.owner_h, c.owner_type, spell_ice_attack_ratio) == false)) {
					if (m_game->m_client_list[c.owner_h]->m_magic_effect_status[hb::shared::magic::Ice] == 0) {
						m_game->m_client_list[c.owner_h]->m_magic_effect_status[hb::shared::magic::Ice] = 1;
						m_game->m_status_effect_manager->set_ice_flag(c.owner_h, c.owner_type, true);
						m_game->m_delay_event_manager->register_delay_event(sdelay::Type::MagicRelease, hb::shared::magic::Ice, c.time + (m_game->m_magic_config_list[c.type]->m_value_10 * 1000),
							c.owner_h, c.owner_type, 0, 0, 0, 1, 0, 0);
						m_game->send_notify_msg(0, c.owner_h, Notify::MagicEffectOn, hb::shared::magic::Ice, 1, 0, 0);
					}
				}
				break;

			case hb::shared::owner_class::Npc:
				if (m_game->m_npc_list[c.owner_h] == 0) { player_magic_finish(c); return false; }
				if ((m_game->m_npc_list[c.owner_h]->m_hp > 0) && (m_game->m_combat_manager->check_resisting_ice_success(m_game->m_client_list[c.client_h]->m_dir, c.owner_h, c.owner_type, spell_ice_attack_ratio) == false)) {
					if (m_game->m_npc_list[c.owner_h]->m_magic_effect_status[hb::shared::magic::Ice] == 0) {
						m_game->m_npc_list[c.owner_h]->m_magic_effect_status[hb::shared::magic::Ice] = 1;
						m_game->m_status_effect_manager->set_ice_flag(c.owner_h, c.owner_type, true);
						m_game->m_delay_event_manager->register_delay_event(sdelay::Type::MagicRelease, hb::shared::magic::Ice, c.time + (m_game->m_magic_config_list[c.type]->m_value_10 * 1000),
							c.owner_h, c.owner_type, 0, 0, 0, 1, 0, 0);
					}
				}
				break;
			}
		}

		m_game->m_map_list[m_game->m_client_list[c.client_h]->m_map_index]->get_dead_owner(&c.owner_h, &c.owner_type, c.tX, c.tY);
		if ((c.owner_type == hb::shared::owner_class::Player) && (m_game->m_client_list[c.owner_h] != 0) &&
			(m_game->m_client_list[c.owner_h]->m_hp > 0)) {
			if (m_game->m_combat_manager->check_resisting_magic_success(m_game->m_client_list[c.client_h]->m_dir, c.owner_h, c.owner_type, c.result) == false) {
				m_game->m_combat_manager->effect_damage_spot(c.client_h, hb::shared::owner_class::Player, c.owner_h, c.owner_type, m_game->m_magic_config_list[c.type]->m_value_7, m_game->m_magic_config_list[c.type]->m_value_8, m_game->m_magic_config_list[c.type]->m_value_9 + c.whether_bonus, false, c.magic_attr);
				switch (c.owner_type) {
				case hb::shared::owner_class::Player:
					if (m_game->m_client_list[c.owner_h] == 0) { player_magic_finish(c); return false; }
					if (m_game->m_client_list[c.owner_h]->m_is_gm_mode) break;
					if ((m_game->m_client_list[c.owner_h]->m_hp > 0) && (m_game->m_combat_manager->check_resisting_ice_success(m_game->m_client_list[c.client_h]->m_dir, c.owner_h, c.owner_type, spell_ice_attack_ratio) == false)) {
						if (m_game->m_client_list[c.owner_h]->m_magic_effect_status[hb::shared::magic::Ice] == 0) {
							m_game->m_client_list[c.owner_h]->m_magic_effect_status[hb::shared::magic::Ice] = 1;
							m_game->m_status_effect_manager->set_ice_flag(c.owner_h, c.owner_type, true);
							m_game->m_delay_event_manager->register_delay_event(sdelay::Type::MagicRelease, hb::shared::magic::Ice, c.time + (m_game->m_magic_config_list[c.type]->m_value_10 * 1000),
								c.owner_h, c.owner_type, 0, 0, 0, 1, 0, 0);
							m_game->send_notify_msg(0, c.owner_h, Notify::MagicEffectOn, hb::shared::magic::Ice, 1, 0, 0);
						}
					}
					break;

				case hb::shared::owner_class::Npc:
					if (m_game->m_npc_list[c.owner_h] == 0) { player_magic_finish(c); return false; }
					if ((m_game->m_npc_list[c.owner_h]->m_hp > 0) && (m_game->m_combat_manager->check_resisting_ice_success(m_game->m_client_list[c.client_h]->m_dir, c.owner_h, c.owner_type, spell_ice_attack_ratio) == false)) {
						if (m_game->m_npc_list[c.owner_h]->m_magic_effect_status[hb::shared::magic::Ice] == 0) {
							m_game->m_npc_list[c.owner_h]->m_magic_effect_status[hb::shared::magic::Ice] = 1;
							m_game->m_status_effect_manager->set_ice_flag(c.owner_h, c.owner_type, true);
							m_game->m_delay_event_manager->register_delay_event(sdelay::Type::MagicRelease, hb::shared::magic::Ice, c.time + (m_game->m_magic_config_list[c.type]->m_value_10 * 1000),
								c.owner_h, c.owner_type, 0, 0, 0, 1, 0, 0);
						}
					}
					break;
				}
			}
		}

		m_game->m_map_list[m_game->m_client_list[c.client_h]->m_map_index]->get_owner(&c.owner_h, &c.owner_type, c.tX - 1, c.tY);
		if (m_game->m_combat_manager->check_resisting_magic_success(m_game->m_client_list[c.client_h]->m_dir, c.owner_h, c.owner_type, c.result) == false) {
			m_game->m_combat_manager->effect_damage_spot_damage_move(c.client_h, hb::shared::owner_class::Player, c.owner_h, c.owner_type, c.sX, c.sY, m_game->m_magic_config_list[c.type]->m_value_7, m_game->m_magic_config_list[c.type]->m_value_8, m_game->m_magic_config_list[c.type]->m_value_9 + c.whether_bonus, false, c.magic_attr);
			switch (c.owner_type) {
			case hb::shared::owner_class::Player:
				if (m_game->m_client_list[c.owner_h] == 0) { player_magic_finish(c); return false; }
				if ((m_game->m_client_list[c.owner_h]->m_hp > 0) && (m_game->m_combat_manager->check_resisting_ice_success(m_game->m_client_list[c.client_h]->m_dir, c.owner_h, c.owner_type, spell_ice_attack_ratio) == false)) {
					if (m_game->m_client_list[c.owner_h]->m_magic_effect_status[hb::shared::magic::Ice] == 0) {
						m_game->m_client_list[c.owner_h]->m_magic_effect_status[hb::shared::magic::Ice] = 1;
						m_game->m_status_effect_manager->set_ice_flag(c.owner_h, c.owner_type, true);
						m_game->m_delay_event_manager->register_delay_event(sdelay::Type::MagicRelease, hb::shared::magic::Ice, c.time + (m_game->m_magic_config_list[c.type]->m_value_10 * 1000),
							c.owner_h, c.owner_type, 0, 0, 0, 1, 0, 0);
						m_game->send_notify_msg(0, c.owner_h, Notify::MagicEffectOn, hb::shared::magic::Ice, 1, 0, 0);
					}
				}
				break;

			case hb::shared::owner_class::Npc:
				if (m_game->m_npc_list[c.owner_h] == 0) { player_magic_finish(c); return false; }
				if ((m_game->m_npc_list[c.owner_h]->m_hp > 0) && (m_game->m_combat_manager->check_resisting_ice_success(m_game->m_client_list[c.client_h]->m_dir, c.owner_h, c.owner_type, spell_ice_attack_ratio) == false)) {
					if (m_game->m_npc_list[c.owner_h]->m_magic_effect_status[hb::shared::magic::Ice] == 0) {
						m_game->m_npc_list[c.owner_h]->m_magic_effect_status[hb::shared::magic::Ice] = 1;
						m_game->m_status_effect_manager->set_ice_flag(c.owner_h, c.owner_type, true);
						m_game->m_delay_event_manager->register_delay_event(sdelay::Type::MagicRelease, hb::shared::magic::Ice, c.time + (m_game->m_magic_config_list[c.type]->m_value_10 * 1000),
							c.owner_h, c.owner_type, 0, 0, 0, 1, 0, 0);
					}
				}
				break;
			}
		}

		m_game->m_map_list[m_game->m_client_list[c.client_h]->m_map_index]->get_dead_owner(&c.owner_h, &c.owner_type, c.tX - 1, c.tY);
		if ((c.owner_type == hb::shared::owner_class::Player) && (m_game->m_client_list[c.owner_h] != 0) &&
			(m_game->m_client_list[c.owner_h]->m_hp > 0)) {
			if (m_game->m_combat_manager->check_resisting_magic_success(m_game->m_client_list[c.client_h]->m_dir, c.owner_h, c.owner_type, c.result) == false) {
				m_game->m_combat_manager->effect_damage_spot(c.client_h, hb::shared::owner_class::Player, c.owner_h, c.owner_type, m_game->m_magic_config_list[c.type]->m_value_7, m_game->m_magic_config_list[c.type]->m_value_8, m_game->m_magic_config_list[c.type]->m_value_9 + c.whether_bonus, false, c.magic_attr);
				switch (c.owner_type) {
				case hb::shared::owner_class::Player:
					if (m_game->m_client_list[c.owner_h] == 0) { player_magic_finish(c); return false; }
					if (m_game->m_client_list[c.owner_h]->m_is_gm_mode) break;
					if ((m_game->m_client_list[c.owner_h]->m_hp > 0) && (m_game->m_combat_manager->check_resisting_ice_success(m_game->m_client_list[c.client_h]->m_dir, c.owner_h, c.owner_type, spell_ice_attack_ratio) == false)) {
						if (m_game->m_client_list[c.owner_h]->m_magic_effect_status[hb::shared::magic::Ice] == 0) {
							m_game->m_client_list[c.owner_h]->m_magic_effect_status[hb::shared::magic::Ice] = 1;
							m_game->m_status_effect_manager->set_ice_flag(c.owner_h, c.owner_type, true);
							m_game->m_delay_event_manager->register_delay_event(sdelay::Type::MagicRelease, hb::shared::magic::Ice, c.time + (m_game->m_magic_config_list[c.type]->m_value_10 * 1000),
								c.owner_h, c.owner_type, 0, 0, 0, 1, 0, 0);
							m_game->send_notify_msg(0, c.owner_h, Notify::MagicEffectOn, hb::shared::magic::Ice, 1, 0, 0);
						}
					}
					break;

				case hb::shared::owner_class::Npc:
					if (m_game->m_npc_list[c.owner_h] == 0) { player_magic_finish(c); return false; }
					if ((m_game->m_npc_list[c.owner_h]->m_hp > 0) && (m_game->m_combat_manager->check_resisting_ice_success(m_game->m_client_list[c.client_h]->m_dir, c.owner_h, c.owner_type, spell_ice_attack_ratio) == false)) {
						if (m_game->m_npc_list[c.owner_h]->m_magic_effect_status[hb::shared::magic::Ice] == 0) {
							m_game->m_npc_list[c.owner_h]->m_magic_effect_status[hb::shared::magic::Ice] = 1;
							m_game->m_status_effect_manager->set_ice_flag(c.owner_h, c.owner_type, true);
							m_game->m_delay_event_manager->register_delay_event(sdelay::Type::MagicRelease, hb::shared::magic::Ice, c.time + (m_game->m_magic_config_list[c.type]->m_value_10 * 1000),
								c.owner_h, c.owner_type, 0, 0, 0, 1, 0, 0);
						}
					}
					break;
				}
			}
		}

		m_game->m_map_list[m_game->m_client_list[c.client_h]->m_map_index]->get_owner(&c.owner_h, &c.owner_type, c.tX + 1, c.tY);
		if (m_game->m_combat_manager->check_resisting_magic_success(m_game->m_client_list[c.client_h]->m_dir, c.owner_h, c.owner_type, c.result) == false) {
			m_game->m_combat_manager->effect_damage_spot_damage_move(c.client_h, hb::shared::owner_class::Player, c.owner_h, c.owner_type, c.sX, c.sY, m_game->m_magic_config_list[c.type]->m_value_7, m_game->m_magic_config_list[c.type]->m_value_8, m_game->m_magic_config_list[c.type]->m_value_9 + c.whether_bonus, false, c.magic_attr);
			switch (c.owner_type) {
			case hb::shared::owner_class::Player:
				if (m_game->m_client_list[c.owner_h] == 0) { player_magic_finish(c); return false; }
				if ((m_game->m_client_list[c.owner_h]->m_hp > 0) && (m_game->m_combat_manager->check_resisting_ice_success(m_game->m_client_list[c.client_h]->m_dir, c.owner_h, c.owner_type, spell_ice_attack_ratio) == false)) {
					if (m_game->m_client_list[c.owner_h]->m_magic_effect_status[hb::shared::magic::Ice] == 0) {
						m_game->m_client_list[c.owner_h]->m_magic_effect_status[hb::shared::magic::Ice] = 1;
						m_game->m_status_effect_manager->set_ice_flag(c.owner_h, c.owner_type, true);
						m_game->m_delay_event_manager->register_delay_event(sdelay::Type::MagicRelease, hb::shared::magic::Ice, c.time + (m_game->m_magic_config_list[c.type]->m_value_10 * 1000),
							c.owner_h, c.owner_type, 0, 0, 0, 1, 0, 0);
						m_game->send_notify_msg(0, c.owner_h, Notify::MagicEffectOn, hb::shared::magic::Ice, 1, 0, 0);
					}
				}
				break;

			case hb::shared::owner_class::Npc:
				if (m_game->m_npc_list[c.owner_h] == 0) { player_magic_finish(c); return false; }
				if ((m_game->m_npc_list[c.owner_h]->m_hp > 0) && (m_game->m_combat_manager->check_resisting_ice_success(m_game->m_client_list[c.client_h]->m_dir, c.owner_h, c.owner_type, spell_ice_attack_ratio) == false)) {
					if (m_game->m_npc_list[c.owner_h]->m_magic_effect_status[hb::shared::magic::Ice] == 0) {
						m_game->m_npc_list[c.owner_h]->m_magic_effect_status[hb::shared::magic::Ice] = 1;
						m_game->m_status_effect_manager->set_ice_flag(c.owner_h, c.owner_type, true);
						m_game->m_delay_event_manager->register_delay_event(sdelay::Type::MagicRelease, hb::shared::magic::Ice, c.time + (m_game->m_magic_config_list[c.type]->m_value_10 * 1000),
							c.owner_h, c.owner_type, 0, 0, 0, 1, 0, 0);
					}
				}
				break;
			}
		}

		m_game->m_map_list[m_game->m_client_list[c.client_h]->m_map_index]->get_dead_owner(&c.owner_h, &c.owner_type, c.tX + 1, c.tY);
		if ((c.owner_type == hb::shared::owner_class::Player) && (m_game->m_client_list[c.owner_h] != 0) &&
			(m_game->m_client_list[c.owner_h]->m_hp > 0)) {
			if (m_game->m_combat_manager->check_resisting_magic_success(m_game->m_client_list[c.client_h]->m_dir, c.owner_h, c.owner_type, c.result) == false) {
				m_game->m_combat_manager->effect_damage_spot(c.client_h, hb::shared::owner_class::Player, c.owner_h, c.owner_type, m_game->m_magic_config_list[c.type]->m_value_7, m_game->m_magic_config_list[c.type]->m_value_8, m_game->m_magic_config_list[c.type]->m_value_9 + c.whether_bonus, false, c.magic_attr);
				switch (c.owner_type) {
				case hb::shared::owner_class::Player:
					if (m_game->m_client_list[c.owner_h] == 0) { player_magic_finish(c); return false; }
					if (m_game->m_client_list[c.owner_h]->m_is_gm_mode) break;
					if ((m_game->m_client_list[c.owner_h]->m_hp > 0) && (m_game->m_combat_manager->check_resisting_ice_success(m_game->m_client_list[c.client_h]->m_dir, c.owner_h, c.owner_type, spell_ice_attack_ratio) == false)) {
						if (m_game->m_client_list[c.owner_h]->m_magic_effect_status[hb::shared::magic::Ice] == 0) {
							m_game->m_client_list[c.owner_h]->m_magic_effect_status[hb::shared::magic::Ice] = 1;
							m_game->m_status_effect_manager->set_ice_flag(c.owner_h, c.owner_type, true);
							m_game->m_delay_event_manager->register_delay_event(sdelay::Type::MagicRelease, hb::shared::magic::Ice, c.time + (m_game->m_magic_config_list[c.type]->m_value_10 * 1000),
								c.owner_h, c.owner_type, 0, 0, 0, 1, 0, 0);
							m_game->send_notify_msg(0, c.owner_h, Notify::MagicEffectOn, hb::shared::magic::Ice, 1, 0, 0);
						}
					}
					break;

				case hb::shared::owner_class::Npc:
					if (m_game->m_npc_list[c.owner_h] == 0) { player_magic_finish(c); return false; }
					if ((m_game->m_npc_list[c.owner_h]->m_hp > 0) && (m_game->m_combat_manager->check_resisting_ice_success(m_game->m_client_list[c.client_h]->m_dir, c.owner_h, c.owner_type, spell_ice_attack_ratio) == false)) {
						if (m_game->m_npc_list[c.owner_h]->m_magic_effect_status[hb::shared::magic::Ice] == 0) {
							m_game->m_npc_list[c.owner_h]->m_magic_effect_status[hb::shared::magic::Ice] = 1;
							m_game->m_status_effect_manager->set_ice_flag(c.owner_h, c.owner_type, true);
							m_game->m_delay_event_manager->register_delay_event(sdelay::Type::MagicRelease, hb::shared::magic::Ice, c.time + (m_game->m_magic_config_list[c.type]->m_value_10 * 1000),
								c.owner_h, c.owner_type, 0, 0, 0, 1, 0, 0);
						}
					}
					break;
				}
			}
		}

		m_game->m_map_list[m_game->m_client_list[c.client_h]->m_map_index]->get_owner(&c.owner_h, &c.owner_type, c.tX, c.tY - 1);
		if (m_game->m_combat_manager->check_resisting_magic_success(m_game->m_client_list[c.client_h]->m_dir, c.owner_h, c.owner_type, c.result) == false) {
			m_game->m_combat_manager->effect_damage_spot_damage_move(c.client_h, hb::shared::owner_class::Player, c.owner_h, c.owner_type, c.sX, c.sY, m_game->m_magic_config_list[c.type]->m_value_7, m_game->m_magic_config_list[c.type]->m_value_8, m_game->m_magic_config_list[c.type]->m_value_9 + c.whether_bonus, false, c.magic_attr);
			switch (c.owner_type) {
			case hb::shared::owner_class::Player:
				if (m_game->m_client_list[c.owner_h] == 0) { player_magic_finish(c); return false; }
				if ((m_game->m_client_list[c.owner_h]->m_hp > 0) && (m_game->m_combat_manager->check_resisting_ice_success(m_game->m_client_list[c.client_h]->m_dir, c.owner_h, c.owner_type, spell_ice_attack_ratio) == false)) {
					if (m_game->m_client_list[c.owner_h]->m_magic_effect_status[hb::shared::magic::Ice] == 0) {
						m_game->m_client_list[c.owner_h]->m_magic_effect_status[hb::shared::magic::Ice] = 1;
						m_game->m_status_effect_manager->set_ice_flag(c.owner_h, c.owner_type, true);
						m_game->m_delay_event_manager->register_delay_event(sdelay::Type::MagicRelease, hb::shared::magic::Ice, c.time + (m_game->m_magic_config_list[c.type]->m_value_10 * 1000),
							c.owner_h, c.owner_type, 0, 0, 0, 1, 0, 0);
						m_game->send_notify_msg(0, c.owner_h, Notify::MagicEffectOn, hb::shared::magic::Ice, 1, 0, 0);
					}
				}
				break;

			case hb::shared::owner_class::Npc:
				if (m_game->m_npc_list[c.owner_h] == 0) { player_magic_finish(c); return false; }
				if ((m_game->m_npc_list[c.owner_h]->m_hp > 0) && (m_game->m_combat_manager->check_resisting_ice_success(m_game->m_client_list[c.client_h]->m_dir, c.owner_h, c.owner_type, spell_ice_attack_ratio) == false)) {
					if (m_game->m_npc_list[c.owner_h]->m_magic_effect_status[hb::shared::magic::Ice] == 0) {
						m_game->m_npc_list[c.owner_h]->m_magic_effect_status[hb::shared::magic::Ice] = 1;
						m_game->m_status_effect_manager->set_ice_flag(c.owner_h, c.owner_type, true);
						m_game->m_delay_event_manager->register_delay_event(sdelay::Type::MagicRelease, hb::shared::magic::Ice, c.time + (m_game->m_magic_config_list[c.type]->m_value_10 * 1000),
							c.owner_h, c.owner_type, 0, 0, 0, 1, 0, 0);
					}
				}
				break;
			}
		}

		m_game->m_map_list[m_game->m_client_list[c.client_h]->m_map_index]->get_dead_owner(&c.owner_h, &c.owner_type, c.tX, c.tY - 1);
		if ((c.owner_type == hb::shared::owner_class::Player) && (m_game->m_client_list[c.owner_h] != 0) &&
			(m_game->m_client_list[c.owner_h]->m_hp > 0)) {
			if (m_game->m_combat_manager->check_resisting_magic_success(m_game->m_client_list[c.client_h]->m_dir, c.owner_h, c.owner_type, c.result) == false) {
				m_game->m_combat_manager->effect_damage_spot(c.client_h, hb::shared::owner_class::Player, c.owner_h, c.owner_type, m_game->m_magic_config_list[c.type]->m_value_7, m_game->m_magic_config_list[c.type]->m_value_8, m_game->m_magic_config_list[c.type]->m_value_9 + c.whether_bonus, false, c.magic_attr);
				switch (c.owner_type) {
				case hb::shared::owner_class::Player:
					if (m_game->m_client_list[c.owner_h] == 0) { player_magic_finish(c); return false; }
					if (m_game->m_client_list[c.owner_h]->m_is_gm_mode) break;
					if ((m_game->m_client_list[c.owner_h]->m_hp > 0) && (m_game->m_combat_manager->check_resisting_ice_success(m_game->m_client_list[c.client_h]->m_dir, c.owner_h, c.owner_type, spell_ice_attack_ratio) == false)) {
						if (m_game->m_client_list[c.owner_h]->m_magic_effect_status[hb::shared::magic::Ice] == 0) {
							m_game->m_client_list[c.owner_h]->m_magic_effect_status[hb::shared::magic::Ice] = 1;
							m_game->m_status_effect_manager->set_ice_flag(c.owner_h, c.owner_type, true);
							m_game->m_delay_event_manager->register_delay_event(sdelay::Type::MagicRelease, hb::shared::magic::Ice, c.time + (m_game->m_magic_config_list[c.type]->m_value_10 * 1000),
								c.owner_h, c.owner_type, 0, 0, 0, 1, 0, 0);
							m_game->send_notify_msg(0, c.owner_h, Notify::MagicEffectOn, hb::shared::magic::Ice, 1, 0, 0);
						}
					}
					break;

				case hb::shared::owner_class::Npc:
					if (m_game->m_npc_list[c.owner_h] == 0) { player_magic_finish(c); return false; }
					if ((m_game->m_npc_list[c.owner_h]->m_hp > 0) && (m_game->m_combat_manager->check_resisting_ice_success(m_game->m_client_list[c.client_h]->m_dir, c.owner_h, c.owner_type, spell_ice_attack_ratio) == false)) {
						if (m_game->m_npc_list[c.owner_h]->m_magic_effect_status[hb::shared::magic::Ice] == 0) {
							m_game->m_npc_list[c.owner_h]->m_magic_effect_status[hb::shared::magic::Ice] = 1;
							m_game->m_status_effect_manager->set_ice_flag(c.owner_h, c.owner_type, true);
							m_game->m_delay_event_manager->register_delay_event(sdelay::Type::MagicRelease, hb::shared::magic::Ice, c.time + (m_game->m_magic_config_list[c.type]->m_value_10 * 1000),
								c.owner_h, c.owner_type, 0, 0, 0, 1, 0, 0);
						}
					}
					break;
				}
			}
		}

		m_game->m_map_list[m_game->m_client_list[c.client_h]->m_map_index]->get_owner(&c.owner_h, &c.owner_type, c.tX, c.tY + 1);
		if (m_game->m_combat_manager->check_resisting_magic_success(m_game->m_client_list[c.client_h]->m_dir, c.owner_h, c.owner_type, c.result) == false) {
			m_game->m_combat_manager->effect_damage_spot_damage_move(c.client_h, hb::shared::owner_class::Player, c.owner_h, c.owner_type, c.sX, c.sY, m_game->m_magic_config_list[c.type]->m_value_7, m_game->m_magic_config_list[c.type]->m_value_8, m_game->m_magic_config_list[c.type]->m_value_9 + c.whether_bonus, false, c.magic_attr);
			switch (c.owner_type) {
			case hb::shared::owner_class::Player:
				if (m_game->m_client_list[c.owner_h] == 0) { player_magic_finish(c); return false; }
				if ((m_game->m_client_list[c.owner_h]->m_hp > 0) && (m_game->m_combat_manager->check_resisting_ice_success(m_game->m_client_list[c.client_h]->m_dir, c.owner_h, c.owner_type, spell_ice_attack_ratio) == false)) {
					if (m_game->m_client_list[c.owner_h]->m_magic_effect_status[hb::shared::magic::Ice] == 0) {
						m_game->m_client_list[c.owner_h]->m_magic_effect_status[hb::shared::magic::Ice] = 1;
						m_game->m_status_effect_manager->set_ice_flag(c.owner_h, c.owner_type, true);
						m_game->m_delay_event_manager->register_delay_event(sdelay::Type::MagicRelease, hb::shared::magic::Ice, c.time + (m_game->m_magic_config_list[c.type]->m_value_10 * 1000),
							c.owner_h, c.owner_type, 0, 0, 0, 1, 0, 0);
						m_game->send_notify_msg(0, c.owner_h, Notify::MagicEffectOn, hb::shared::magic::Ice, 1, 0, 0);
					}
				}
				break;

			case hb::shared::owner_class::Npc:
				if (m_game->m_npc_list[c.owner_h] == 0) { player_magic_finish(c); return false; }
				if ((m_game->m_npc_list[c.owner_h]->m_hp > 0) && (m_game->m_combat_manager->check_resisting_ice_success(m_game->m_client_list[c.client_h]->m_dir, c.owner_h, c.owner_type, spell_ice_attack_ratio) == false)) {
					if (m_game->m_npc_list[c.owner_h]->m_magic_effect_status[hb::shared::magic::Ice] == 0) {
						m_game->m_npc_list[c.owner_h]->m_magic_effect_status[hb::shared::magic::Ice] = 1;
						m_game->m_status_effect_manager->set_ice_flag(c.owner_h, c.owner_type, true);
						m_game->m_delay_event_manager->register_delay_event(sdelay::Type::MagicRelease, hb::shared::magic::Ice, c.time + (m_game->m_magic_config_list[c.type]->m_value_10 * 1000),
							c.owner_h, c.owner_type, 0, 0, 0, 1, 0, 0);
					}
				}
				break;
			}
		}

		m_game->m_map_list[m_game->m_client_list[c.client_h]->m_map_index]->get_dead_owner(&c.owner_h, &c.owner_type, c.tX, c.tY + 1);
		if ((c.owner_type == hb::shared::owner_class::Player) && (m_game->m_client_list[c.owner_h] != 0) &&
			(m_game->m_client_list[c.owner_h]->m_hp > 0)) {
			if (m_game->m_combat_manager->check_resisting_magic_success(m_game->m_client_list[c.client_h]->m_dir, c.owner_h, c.owner_type, c.result) == false) {
				m_game->m_combat_manager->effect_damage_spot(c.client_h, hb::shared::owner_class::Player, c.owner_h, c.owner_type, m_game->m_magic_config_list[c.type]->m_value_7, m_game->m_magic_config_list[c.type]->m_value_8, m_game->m_magic_config_list[c.type]->m_value_9 + c.whether_bonus, false, c.magic_attr);
				switch (c.owner_type) {
				case hb::shared::owner_class::Player:
					if (m_game->m_client_list[c.owner_h] == 0) { player_magic_finish(c); return false; }
					if (m_game->m_client_list[c.owner_h]->m_is_gm_mode) break;
					if ((m_game->m_client_list[c.owner_h]->m_hp > 0) && (m_game->m_combat_manager->check_resisting_ice_success(m_game->m_client_list[c.client_h]->m_dir, c.owner_h, c.owner_type, spell_ice_attack_ratio) == false)) {
						if (m_game->m_client_list[c.owner_h]->m_magic_effect_status[hb::shared::magic::Ice] == 0) {
							m_game->m_client_list[c.owner_h]->m_magic_effect_status[hb::shared::magic::Ice] = 1;
							m_game->m_status_effect_manager->set_ice_flag(c.owner_h, c.owner_type, true);
							m_game->m_delay_event_manager->register_delay_event(sdelay::Type::MagicRelease, hb::shared::magic::Ice, c.time + (m_game->m_magic_config_list[c.type]->m_value_10 * 1000),
								c.owner_h, c.owner_type, 0, 0, 0, 1, 0, 0);
							m_game->send_notify_msg(0, c.owner_h, Notify::MagicEffectOn, hb::shared::magic::Ice, 1, 0, 0);
						}
					}
					break;

				case hb::shared::owner_class::Npc:
					if (m_game->m_npc_list[c.owner_h] == 0) { player_magic_finish(c); return false; }
					if ((m_game->m_npc_list[c.owner_h]->m_hp > 0) && (m_game->m_combat_manager->check_resisting_ice_success(m_game->m_client_list[c.client_h]->m_dir, c.owner_h, c.owner_type, spell_ice_attack_ratio) == false)) {
						if (m_game->m_npc_list[c.owner_h]->m_magic_effect_status[hb::shared::magic::Ice] == 0) {
							m_game->m_npc_list[c.owner_h]->m_magic_effect_status[hb::shared::magic::Ice] = 1;
							m_game->m_status_effect_manager->set_ice_flag(c.owner_h, c.owner_type, true);
							m_game->m_delay_event_manager->register_delay_event(sdelay::Type::MagicRelease, hb::shared::magic::Ice, c.time + (m_game->m_magic_config_list[c.type]->m_value_10 * 1000),
								c.owner_h, c.owner_type, 0, 0, 0, 1, 0, 0);
						}
					}
					break;
				}
			}
		}

		if ((abs(c.tX - c.dX) <= 1) && (abs(c.tY - c.dY) <= 1)) break;
	}

	for(int iy = c.dY - m_game->m_magic_config_list[c.type]->m_value_3; iy <= c.dY + m_game->m_magic_config_list[c.type]->m_value_3; iy++)
		for(int ix = c.dX - m_game->m_magic_config_list[c.type]->m_value_2; ix <= c.dX + m_game->m_magic_config_list[c.type]->m_value_2; ix++) {
			m_game->m_map_list[m_game->m_client_list[c.client_h]->m_map_index]->get_owner(&c.owner_h, &c.owner_type, ix, iy);
			if (m_game->m_combat_manager->check_resisting_magic_success(m_game->m_client_list[c.client_h]->m_dir, c.owner_h, c.owner_type, c.result) == false) {
				m_game->m_combat_manager->effect_damage_spot_damage_move(c.client_h, hb::shared::owner_class::Player, c.owner_h, c.owner_type, c.dX, c.dY, m_game->m_magic_config_list[c.type]->m_value_7, m_game->m_magic_config_list[c.type]->m_value_8, m_game->m_magic_config_list[c.type]->m_value_9 + c.whether_bonus, false, c.magic_attr);
				switch (c.owner_type) {
				case hb::shared::owner_class::Player:
					if (m_game->m_client_list[c.owner_h] == 0) { player_magic_finish(c); return false; }
					if (m_game->m_client_list[c.owner_h]->m_is_gm_mode) break;
					if ((m_game->m_client_list[c.owner_h]->m_hp > 0) && (m_game->m_combat_manager->check_resisting_ice_success(m_game->m_client_list[c.client_h]->m_dir, c.owner_h, c.owner_type, spell_ice_attack_ratio) == false)) {
						if (m_game->m_client_list[c.owner_h]->m_magic_effect_status[hb::shared::magic::Ice] == 0) {
							m_game->m_client_list[c.owner_h]->m_magic_effect_status[hb::shared::magic::Ice] = 1;
							m_game->m_status_effect_manager->set_ice_flag(c.owner_h, c.owner_type, true);
							m_game->m_delay_event_manager->register_delay_event(sdelay::Type::MagicRelease, hb::shared::magic::Ice, c.time + (m_game->m_magic_config_list[c.type]->m_value_10 * 1000),
								c.owner_h, c.owner_type, 0, 0, 0, 1, 0, 0);
							m_game->send_notify_msg(0, c.owner_h, Notify::MagicEffectOn, hb::shared::magic::Ice, 1, 0, 0);
						}
					}
					break;

				case hb::shared::owner_class::Npc:
					if (m_game->m_npc_list[c.owner_h] == 0) { player_magic_finish(c); return false; }
					if ((m_game->m_npc_list[c.owner_h]->m_hp > 0) && (m_game->m_combat_manager->check_resisting_ice_success(m_game->m_client_list[c.client_h]->m_dir, c.owner_h, c.owner_type, spell_ice_attack_ratio) == false)) {
						if (m_game->m_npc_list[c.owner_h]->m_magic_effect_status[hb::shared::magic::Ice] == 0) {
							m_game->m_npc_list[c.owner_h]->m_magic_effect_status[hb::shared::magic::Ice] = 1;
							m_game->m_status_effect_manager->set_ice_flag(c.owner_h, c.owner_type, true);
							m_game->m_delay_event_manager->register_delay_event(sdelay::Type::MagicRelease, hb::shared::magic::Ice, c.time + (m_game->m_magic_config_list[c.type]->m_value_10 * 1000),
								c.owner_h, c.owner_type, 0, 0, 0, 1, 0, 0);
						}
					}
					break;
				}
			}

			m_game->m_map_list[m_game->m_client_list[c.client_h]->m_map_index]->get_dead_owner(&c.owner_h, &c.owner_type, ix, iy);
			if ((c.owner_type == hb::shared::owner_class::Player) && (m_game->m_client_list[c.owner_h] != 0) &&
				(m_game->m_client_list[c.owner_h]->m_hp > 0)) {
				if (m_game->m_combat_manager->check_resisting_magic_success(m_game->m_client_list[c.client_h]->m_dir, c.owner_h, c.owner_type, c.result) == false) {
					m_game->m_combat_manager->effect_damage_spot_damage_move(c.client_h, hb::shared::owner_class::Player, c.owner_h, c.owner_type, c.dX, c.dY, m_game->m_magic_config_list[c.type]->m_value_7, m_game->m_magic_config_list[c.type]->m_value_8, m_game->m_magic_config_list[c.type]->m_value_9 + c.whether_bonus, false, c.magic_attr);
					switch (c.owner_type) {
					case hb::shared::owner_class::Player:
						if (m_game->m_client_list[c.owner_h] == 0) { player_magic_finish(c); return false; }
						if ((m_game->m_client_list[c.owner_h]->m_hp > 0) && (m_game->m_combat_manager->check_resisting_ice_success(m_game->m_client_list[c.client_h]->m_dir, c.owner_h, c.owner_type, spell_ice_attack_ratio) == false)) {
							if (m_game->m_client_list[c.owner_h]->m_magic_effect_status[hb::shared::magic::Ice] == 0) {
								m_game->m_client_list[c.owner_h]->m_magic_effect_status[hb::shared::magic::Ice] = 1;
								m_game->m_status_effect_manager->set_ice_flag(c.owner_h, c.owner_type, true);
								m_game->m_delay_event_manager->register_delay_event(sdelay::Type::MagicRelease, hb::shared::magic::Ice, c.time + (m_game->m_magic_config_list[c.type]->m_value_10 * 1000),
									c.owner_h, c.owner_type, 0, 0, 0, 1, 0, 0);
								m_game->send_notify_msg(0, c.owner_h, Notify::MagicEffectOn, hb::shared::magic::Ice, 1, 0, 0);
							}
						}
						break;

					case hb::shared::owner_class::Npc:
						if (m_game->m_npc_list[c.owner_h] == 0) { player_magic_finish(c); return false; }
						if ((m_game->m_npc_list[c.owner_h]->m_hp > 0) && (m_game->m_combat_manager->check_resisting_ice_success(m_game->m_client_list[c.client_h]->m_dir, c.owner_h, c.owner_type, spell_ice_attack_ratio) == false)) {
							if (m_game->m_npc_list[c.owner_h]->m_magic_effect_status[hb::shared::magic::Ice] == 0) {
								m_game->m_npc_list[c.owner_h]->m_magic_effect_status[hb::shared::magic::Ice] = 1;
								m_game->m_status_effect_manager->set_ice_flag(c.owner_h, c.owner_type, true);
								m_game->m_delay_event_manager->register_delay_event(sdelay::Type::MagicRelease, hb::shared::magic::Ice, c.time + (m_game->m_magic_config_list[c.type]->m_value_10 * 1000),
									c.owner_h, c.owner_type, 0, 0, 0, 1, 0, 0);
							}
						}
						break;
					}
				}
			}
		}

	m_game->m_map_list[m_game->m_client_list[c.client_h]->m_map_index]->get_owner(&c.owner_h, &c.owner_type, c.dX, c.dY);
	if (m_game->m_combat_manager->check_resisting_magic_success(m_game->m_client_list[c.client_h]->m_dir, c.owner_h, c.owner_type, c.result) == false) {
		m_game->m_combat_manager->effect_damage_spot(c.client_h, hb::shared::owner_class::Player, c.owner_h, c.owner_type, m_game->m_magic_config_list[c.type]->m_value_4, m_game->m_magic_config_list[c.type]->m_value_5, m_game->m_magic_config_list[c.type]->m_value_6 + c.whether_bonus, true, c.magic_attr); // v1.41 false
		switch (c.owner_type) {
		case hb::shared::owner_class::Player:
			if (m_game->m_client_list[c.owner_h] == 0) { player_magic_finish(c); return false; }
			if ((m_game->m_client_list[c.owner_h]->m_hp > 0) && (m_game->m_combat_manager->check_resisting_ice_success(m_game->m_client_list[c.client_h]->m_dir, c.owner_h, c.owner_type, spell_ice_attack_ratio) == false)) {
				if (m_game->m_client_list[c.owner_h]->m_magic_effect_status[hb::shared::magic::Ice] == 0) {
					m_game->m_client_list[c.owner_h]->m_magic_effect_status[hb::shared::magic::Ice] = 1;
					m_game->m_status_effect_manager->set_ice_flag(c.owner_h, c.owner_type, true);
					m_game->m_delay_event_manager->register_delay_event(sdelay::Type::MagicRelease, hb::shared::magic::Ice, c.time + (m_game->m_magic_config_list[c.type]->m_value_10 * 1000),
						c.owner_h, c.owner_type, 0, 0, 0, 1, 0, 0);
					m_game->send_notify_msg(0, c.owner_h, Notify::MagicEffectOn, hb::shared::magic::Ice, 1, 0, 0);
				}
			}
			break;

		case hb::shared::owner_class::Npc:
			if (m_game->m_npc_list[c.owner_h] == 0) { player_magic_finish(c); return false; }
			if ((m_game->m_npc_list[c.owner_h]->m_hp > 0) && (m_game->m_combat_manager->check_resisting_ice_success(m_game->m_client_list[c.client_h]->m_dir, c.owner_h, c.owner_type, spell_ice_attack_ratio) == false)) {
				if (m_game->m_npc_list[c.owner_h]->m_magic_effect_status[hb::shared::magic::Ice] == 0) {
					m_game->m_npc_list[c.owner_h]->m_magic_effect_status[hb::shared::magic::Ice] = 1;
					m_game->m_status_effect_manager->set_ice_flag(c.owner_h, c.owner_type, true);
					m_game->m_delay_event_manager->register_delay_event(sdelay::Type::MagicRelease, hb::shared::magic::Ice, c.time + (m_game->m_magic_config_list[c.type]->m_value_10 * 1000),
						c.owner_h, c.owner_type, 0, 0, 0, 1, 0, 0);
				}
			}
			break;
		}
	}

	m_game->m_map_list[m_game->m_client_list[c.client_h]->m_map_index]->get_dead_owner(&c.owner_h, &c.owner_type, c.dX, c.dY);
	if ((c.owner_type == hb::shared::owner_class::Player) && (m_game->m_client_list[c.owner_h] != 0) &&
		(m_game->m_client_list[c.owner_h]->m_hp > 0)) {
		if (m_game->m_combat_manager->check_resisting_magic_success(m_game->m_client_list[c.client_h]->m_dir, c.owner_h, c.owner_type, c.result) == false) {
			m_game->m_combat_manager->effect_damage_spot(c.client_h, hb::shared::owner_class::Player, c.owner_h, c.owner_type, m_game->m_magic_config_list[c.type]->m_value_4, m_game->m_magic_config_list[c.type]->m_value_5, m_game->m_magic_config_list[c.type]->m_value_6 + c.whether_bonus, true, c.magic_attr); // v1.41 false
			switch (c.owner_type) {
			case hb::shared::owner_class::Player:
				if (m_game->m_client_list[c.owner_h] == 0) { player_magic_finish(c); return false; }
				if ((m_game->m_client_list[c.owner_h]->m_hp > 0) && (m_game->m_combat_manager->check_resisting_ice_success(m_game->m_client_list[c.client_h]->m_dir, c.owner_h, c.owner_type, spell_ice_attack_ratio) == false)) {
					if (m_game->m_client_list[c.owner_h]->m_magic_effect_status[hb::shared::magic::Ice] == 0) {
						m_game->m_client_list[c.owner_h]->m_magic_effect_status[hb::shared::magic::Ice] = 1;
						m_game->m_status_effect_manager->set_ice_flag(c.owner_h, c.owner_type, true);
						m_game->m_delay_event_manager->register_delay_event(sdelay::Type::MagicRelease, hb::shared::magic::Ice, c.time + (m_game->m_magic_config_list[c.type]->m_value_10 * 1000),
							c.owner_h, c.owner_type, 0, 0, 0, 1, 0, 0);
						m_game->send_notify_msg(0, c.owner_h, Notify::MagicEffectOn, hb::shared::magic::Ice, 1, 0, 0);
					}
				}
				break;

			case hb::shared::owner_class::Npc:
				if (m_game->m_npc_list[c.owner_h] == 0) { player_magic_finish(c); return false; }
				if ((m_game->m_npc_list[c.owner_h]->m_hp > 0) && (m_game->m_combat_manager->check_resisting_ice_success(m_game->m_client_list[c.client_h]->m_dir, c.owner_h, c.owner_type, spell_ice_attack_ratio) == false)) {
					if (m_game->m_npc_list[c.owner_h]->m_magic_effect_status[hb::shared::magic::Ice] == 0) {
						m_game->m_npc_list[c.owner_h]->m_magic_effect_status[hb::shared::magic::Ice] = 1;
						m_game->m_status_effect_manager->set_ice_flag(c.owner_h, c.owner_type, true);
						m_game->m_delay_event_manager->register_delay_event(sdelay::Type::MagicRelease, hb::shared::magic::Ice, c.time + (m_game->m_magic_config_list[c.type]->m_value_10 * 1000),
							c.owner_h, c.owner_type, 0, 0, 0, 1, 0, 0);
					}
				}
				break;
			}
		}
	}
	return true;
}

/// <summary>Inhibits the player on the target tile from casting; refused for GMs, a player already inhibited, a protected player and a player on the caster's side.</summary>
/// <tags>inhibition, silence</tags>
bool MagicManager::player_magic_inhibition(player_cast_context& c)
{
	m_game->m_map_list[m_game->m_client_list[c.client_h]->m_map_index]->get_owner(&c.owner_h, &c.owner_type, c.dX, c.dY);
	switch (c.owner_type) {
	case hb::shared::owner_class::Player:
		if (m_game->m_client_list[c.owner_h] == 0) { player_magic_finish(c); return false; }
		if (m_game->m_client_list[c.owner_h]->m_is_gm_mode) { player_magic_finish(c); return false; }
		if (m_game->m_client_list[c.owner_h]->m_magic_effect_status[hb::shared::magic::Inhibition] != 0) { player_magic_finish(c); return false; }
		if (m_game->m_client_list[c.owner_h]->m_magic_effect_status[hb::shared::magic::Protect] == 5) { player_magic_finish(c); return false; }
		if (m_game->m_client_list[c.client_h]->m_side == m_game->m_client_list[c.owner_h]->m_side) { player_magic_finish(c); return false; }
		if (memcmp(m_game->m_client_list[c.client_h]->m_location, "NONE", 4) == 0) { player_magic_finish(c); return false; }

		m_game->m_client_list[c.owner_h]->m_inhibition = true;
		m_game->m_delay_event_manager->register_delay_event(sdelay::Type::MagicRelease, hb::shared::magic::Inhibition, c.time + (m_game->m_magic_config_list[c.type]->m_last_time * 1000),
			c.owner_h, c.owner_type, 0, 0, 0, m_game->m_magic_config_list[c.type]->m_value_4, 0, 0);
		break;
	}
	return true;
}

/// <summary>Deals the spell's damage on the target tile and in the area around it, unless a target resists the magic.</summary>
/// <tags>tremor, damage, area</tags>
void MagicManager::player_magic_tremor(player_cast_context& c)
{
	m_game->m_map_list[m_game->m_client_list[c.client_h]->m_map_index]->get_owner(&c.owner_h, &c.owner_type, c.dX, c.dY);
	if (m_game->m_combat_manager->check_resisting_magic_success(m_game->m_client_list[c.client_h]->m_dir, c.owner_h, c.owner_type, c.result) == false)
		m_game->m_combat_manager->effect_damage_spot(c.client_h, hb::shared::owner_class::Player, c.owner_h, c.owner_type, m_game->m_magic_config_list[c.type]->m_value_4, m_game->m_magic_config_list[c.type]->m_value_5, m_game->m_magic_config_list[c.type]->m_value_6 + c.whether_bonus, true, c.magic_attr);

	m_game->m_map_list[m_game->m_client_list[c.client_h]->m_map_index]->get_dead_owner(&c.owner_h, &c.owner_type, c.dX, c.dY);
	if ((c.owner_type == hb::shared::owner_class::Player) && (m_game->m_client_list[c.owner_h] != 0) &&
		(m_game->m_client_list[c.owner_h]->m_hp > 0)) {
		if (m_game->m_combat_manager->check_resisting_magic_success(m_game->m_client_list[c.client_h]->m_dir, c.owner_h, c.owner_type, c.result) == false)
			m_game->m_combat_manager->effect_damage_spot(c.client_h, hb::shared::owner_class::Player, c.owner_h, c.owner_type, m_game->m_magic_config_list[c.type]->m_value_4, m_game->m_magic_config_list[c.type]->m_value_5, m_game->m_magic_config_list[c.type]->m_value_6 + c.whether_bonus, true, c.magic_attr);
	}

	for(int iy = c.dY - m_game->m_magic_config_list[c.type]->m_value_3; iy <= c.dY + m_game->m_magic_config_list[c.type]->m_value_3; iy++)
		for(int ix = c.dX - m_game->m_magic_config_list[c.type]->m_value_2; ix <= c.dX + m_game->m_magic_config_list[c.type]->m_value_2; ix++) {
			m_game->m_map_list[m_game->m_client_list[c.client_h]->m_map_index]->get_owner(&c.owner_h, &c.owner_type, ix, iy);
			if (m_game->m_combat_manager->check_resisting_magic_success(m_game->m_client_list[c.client_h]->m_dir, c.owner_h, c.owner_type, c.result) == false)
				m_game->m_combat_manager->effect_damage_spot(c.client_h, hb::shared::owner_class::Player, c.owner_h, c.owner_type, m_game->m_magic_config_list[c.type]->m_value_7, m_game->m_magic_config_list[c.type]->m_value_8, m_game->m_magic_config_list[c.type]->m_value_9 + c.whether_bonus, false, c.magic_attr);

			m_game->m_map_list[m_game->m_client_list[c.client_h]->m_map_index]->get_dead_owner(&c.owner_h, &c.owner_type, ix, iy);
			if ((c.owner_type == hb::shared::owner_class::Player) && (m_game->m_client_list[c.owner_h] != 0) &&
				(m_game->m_client_list[c.owner_h]->m_hp > 0)) {
				if (m_game->m_combat_manager->check_resisting_magic_success(m_game->m_client_list[c.client_h]->m_dir, c.owner_h, c.owner_type, c.result) == false)
					m_game->m_combat_manager->effect_damage_spot(c.client_h, hb::shared::owner_class::Player, c.owner_h, c.owner_type, m_game->m_magic_config_list[c.type]->m_value_7, m_game->m_magic_config_list[c.type]->m_value_8, m_game->m_magic_config_list[c.type]->m_value_9 + c.whether_bonus, false, c.magic_attr);
			}
		}
}

/// <summary>Deals the spell's damage on every tile of the area around the target, with no separate hit on the centre, unless a target resists the magic.</summary>
/// <tags>damage, area</tags>
void MagicManager::player_magic_damage_area_no_spot(player_cast_context& c)
{
	for(int iy = c.dY - m_game->m_magic_config_list[c.type]->m_value_3; iy <= c.dY + m_game->m_magic_config_list[c.type]->m_value_3; iy++)
		for(int ix = c.dX - m_game->m_magic_config_list[c.type]->m_value_2; ix <= c.dX + m_game->m_magic_config_list[c.type]->m_value_2; ix++) {
			m_game->m_map_list[m_game->m_client_list[c.client_h]->m_map_index]->get_owner(&c.owner_h, &c.owner_type, ix, iy);
			if (m_game->m_combat_manager->check_resisting_magic_success(m_game->m_client_list[c.client_h]->m_dir, c.owner_h, c.owner_type, c.result) == false)
				m_game->m_combat_manager->effect_damage_spot_damage_move(c.client_h, hb::shared::owner_class::Player, c.owner_h, c.owner_type, c.dX, c.dY, m_game->m_magic_config_list[c.type]->m_value_7, m_game->m_magic_config_list[c.type]->m_value_8, m_game->m_magic_config_list[c.type]->m_value_9 + c.whether_bonus, false, c.magic_attr);

			m_game->m_map_list[m_game->m_client_list[c.client_h]->m_map_index]->get_dead_owner(&c.owner_h, &c.owner_type, ix, iy);
			if ((c.owner_type == hb::shared::owner_class::Player) && (m_game->m_client_list[c.owner_h] != 0) &&
				(m_game->m_client_list[c.owner_h]->m_hp > 0)) {
				if (m_game->m_combat_manager->check_resisting_magic_success(m_game->m_client_list[c.client_h]->m_dir, c.owner_h, c.owner_type, c.result) == false)
					m_game->m_combat_manager->effect_damage_spot_damage_move(c.client_h, hb::shared::owner_class::Player, c.owner_h, c.owner_type, c.dX, c.dY, m_game->m_magic_config_list[c.type]->m_value_7, m_game->m_magic_config_list[c.type]->m_value_8, m_game->m_magic_config_list[c.type]->m_value_9 + c.whether_bonus, false, c.magic_attr);
			}
		}
}

/// <summary>Restores stamina on the target tile and in the area around it.</summary>
/// <tags>stamina, area</tags>
void MagicManager::player_magic_sp_up_area(player_cast_context& c)
{
	m_game->m_map_list[m_game->m_client_list[c.client_h]->m_map_index]->get_owner(&c.owner_h, &c.owner_type, c.dX, c.dY);
	m_game->m_combat_manager->effect_sp_up_spot(c.client_h, hb::shared::owner_class::Player, c.owner_h, c.owner_type, m_game->m_magic_config_list[c.type]->m_value_4, m_game->m_magic_config_list[c.type]->m_value_5, m_game->m_magic_config_list[c.type]->m_value_6);
	for(int iy = c.dY - m_game->m_magic_config_list[c.type]->m_value_3; iy <= c.dY + m_game->m_magic_config_list[c.type]->m_value_3; iy++)
		for(int ix = c.dX - m_game->m_magic_config_list[c.type]->m_value_2; ix <= c.dX + m_game->m_magic_config_list[c.type]->m_value_2; ix++) {
			m_game->m_map_list[m_game->m_client_list[c.client_h]->m_map_index]->get_owner(&c.owner_h, &c.owner_type, ix, iy);
			m_game->m_combat_manager->effect_sp_up_spot(c.client_h, hb::shared::owner_class::Player, c.owner_h, c.owner_type, m_game->m_magic_config_list[c.type]->m_value_7, m_game->m_magic_config_list[c.type]->m_value_8, m_game->m_magic_config_list[c.type]->m_value_9);
		}
}

/// <summary>Fires a line from the caster toward the target tile that damages and drains stamina from whoever stands along it, unless they resist the magic.</summary>
/// <tags>damage, stamina, line</tags>
bool MagicManager::player_magic_damage_linear_sp_down(player_cast_context& c)
{
	c.sX = m_game->m_client_list[c.client_h]->m_x;
	c.sY = m_game->m_client_list[c.client_h]->m_y;

	for(int i = 2; i < 10; i++) {
		c.err = 0;
		CMisc::GetPoint2(c.sX, c.sY, c.dX, c.dY, &c.tX, &c.tY, &c.err, i);

		m_game->m_map_list[m_game->m_client_list[c.client_h]->m_map_index]->get_owner(&c.owner_h, &c.owner_type, c.tX, c.tY);
		if (m_game->m_combat_manager->check_resisting_magic_success(m_game->m_client_list[c.client_h]->m_dir, c.owner_h, c.owner_type, c.result) == false) {
			m_game->m_combat_manager->effect_damage_spot_damage_move(c.client_h, hb::shared::owner_class::Player, c.owner_h, c.owner_type, c.sX, c.sY, m_game->m_magic_config_list[c.type]->m_value_7, m_game->m_magic_config_list[c.type]->m_value_8, m_game->m_magic_config_list[c.type]->m_value_9 + c.whether_bonus, false, c.magic_attr);
			switch (c.owner_type) {
			case hb::shared::owner_class::Player:
				if (m_game->m_client_list[c.owner_h] == 0) { player_magic_finish(c); return false; }
				if (m_game->m_combat_manager->check_resisting_magic_success(m_game->m_client_list[c.client_h]->m_dir, c.owner_h, c.owner_type, c.result) == false) {
					m_game->m_combat_manager->effect_damage_spot(c.client_h, hb::shared::owner_class::Player, c.owner_h, c.owner_type, m_game->m_magic_config_list[c.type]->m_value_4, m_game->m_magic_config_list[c.type]->m_value_5, m_game->m_magic_config_list[c.type]->m_value_6 + c.whether_bonus, true, c.magic_attr);
					m_game->m_combat_manager->effect_sp_down_spot(c.client_h, hb::shared::owner_class::Player, c.owner_h, c.owner_type, m_game->m_magic_config_list[c.type]->m_value_7, m_game->m_magic_config_list[c.type]->m_value_8, m_game->m_magic_config_list[c.type]->m_value_9);
					m_game->m_combat_manager->armor_life_decrement(c.client_h, c.owner_h, c.owner_type, m_game->m_magic_config_list[c.type]->m_value_10);
				}
				break;

			case hb::shared::owner_class::Npc:
				if (m_game->m_npc_list[c.owner_h] == 0) { player_magic_finish(c); return false; }
				if (m_game->m_combat_manager->check_resisting_magic_success(m_game->m_client_list[c.client_h]->m_dir, c.owner_h, c.owner_type, c.result) == false) {
					m_game->m_combat_manager->effect_damage_spot(c.client_h, hb::shared::owner_class::Player, c.owner_h, c.owner_type, m_game->m_magic_config_list[c.type]->m_value_4, m_game->m_magic_config_list[c.type]->m_value_5, m_game->m_magic_config_list[c.type]->m_value_6 + c.whether_bonus, true, c.magic_attr);
					m_game->m_combat_manager->effect_sp_down_spot(c.client_h, hb::shared::owner_class::Player, c.owner_h, c.owner_type, m_game->m_magic_config_list[c.type]->m_value_7, m_game->m_magic_config_list[c.type]->m_value_8, m_game->m_magic_config_list[c.type]->m_value_9);
					m_game->m_combat_manager->armor_life_decrement(c.client_h, c.owner_h, c.owner_type, m_game->m_magic_config_list[c.type]->m_value_10);
				}
				break;
			}
		}

		m_game->m_map_list[m_game->m_client_list[c.client_h]->m_map_index]->get_dead_owner(&c.owner_h, &c.owner_type, c.tX, c.tY);
		if ((c.owner_type == hb::shared::owner_class::Player) && (m_game->m_client_list[c.owner_h] != 0) &&
			(m_game->m_client_list[c.owner_h]->m_hp > 0)) {
			if (m_game->m_combat_manager->check_resisting_magic_success(m_game->m_client_list[c.client_h]->m_dir, c.owner_h, c.owner_type, c.result) == false) {
				m_game->m_combat_manager->effect_damage_spot(c.client_h, hb::shared::owner_class::Player, c.owner_h, c.owner_type, m_game->m_magic_config_list[c.type]->m_value_7, m_game->m_magic_config_list[c.type]->m_value_8, m_game->m_magic_config_list[c.type]->m_value_9 + c.whether_bonus, false, c.magic_attr);
				switch (c.owner_type) {
				case hb::shared::owner_class::Player:
					if (m_game->m_client_list[c.owner_h] == 0) { player_magic_finish(c); return false; }
					if (m_game->m_combat_manager->check_resisting_magic_success(m_game->m_client_list[c.client_h]->m_dir, c.owner_h, c.owner_type, c.result) == false) {
						m_game->m_combat_manager->effect_damage_spot(c.client_h, hb::shared::owner_class::Player, c.owner_h, c.owner_type, m_game->m_magic_config_list[c.type]->m_value_4, m_game->m_magic_config_list[c.type]->m_value_5, m_game->m_magic_config_list[c.type]->m_value_6 + c.whether_bonus, true, c.magic_attr);
						m_game->m_combat_manager->effect_sp_down_spot(c.client_h, hb::shared::owner_class::Player, c.owner_h, c.owner_type, m_game->m_magic_config_list[c.type]->m_value_7, m_game->m_magic_config_list[c.type]->m_value_8, m_game->m_magic_config_list[c.type]->m_value_9);
						m_game->m_combat_manager->armor_life_decrement(c.client_h, c.owner_h, c.owner_type, m_game->m_magic_config_list[c.type]->m_value_10);
					}
					break;

				case hb::shared::owner_class::Npc:
					if (m_game->m_npc_list[c.owner_h] == 0) { player_magic_finish(c); return false; }
					if (m_game->m_combat_manager->check_resisting_magic_success(m_game->m_client_list[c.client_h]->m_dir, c.owner_h, c.owner_type, c.result) == false) {
						m_game->m_combat_manager->effect_damage_spot(c.client_h, hb::shared::owner_class::Player, c.owner_h, c.owner_type, m_game->m_magic_config_list[c.type]->m_value_4, m_game->m_magic_config_list[c.type]->m_value_5, m_game->m_magic_config_list[c.type]->m_value_6 + c.whether_bonus, true, c.magic_attr);
						m_game->m_combat_manager->effect_sp_down_spot(c.client_h, hb::shared::owner_class::Player, c.owner_h, c.owner_type, m_game->m_magic_config_list[c.type]->m_value_7, m_game->m_magic_config_list[c.type]->m_value_8, m_game->m_magic_config_list[c.type]->m_value_9);
						m_game->m_combat_manager->armor_life_decrement(c.client_h, c.owner_h, c.owner_type, m_game->m_magic_config_list[c.type]->m_value_10);
					}
					break;
				}
			}
		}

		m_game->m_map_list[m_game->m_client_list[c.client_h]->m_map_index]->get_owner(&c.owner_h, &c.owner_type, c.tX - 1, c.tY);
		if (m_game->m_combat_manager->check_resisting_magic_success(m_game->m_client_list[c.client_h]->m_dir, c.owner_h, c.owner_type, c.result) == false) {
			m_game->m_combat_manager->effect_damage_spot_damage_move(c.client_h, hb::shared::owner_class::Player, c.owner_h, c.owner_type, c.sX, c.sY, m_game->m_magic_config_list[c.type]->m_value_7, m_game->m_magic_config_list[c.type]->m_value_8, m_game->m_magic_config_list[c.type]->m_value_9 + c.whether_bonus, false, c.magic_attr);
			switch (c.owner_type) {
			case hb::shared::owner_class::Player:
				if (m_game->m_client_list[c.owner_h] == 0) { player_magic_finish(c); return false; }
				if (m_game->m_combat_manager->check_resisting_magic_success(m_game->m_client_list[c.client_h]->m_dir, c.owner_h, c.owner_type, c.result) == false) {
					m_game->m_combat_manager->effect_damage_spot(c.client_h, hb::shared::owner_class::Player, c.owner_h, c.owner_type, m_game->m_magic_config_list[c.type]->m_value_4, m_game->m_magic_config_list[c.type]->m_value_5, m_game->m_magic_config_list[c.type]->m_value_6 + c.whether_bonus, true, c.magic_attr);
					m_game->m_combat_manager->effect_sp_down_spot(c.client_h, hb::shared::owner_class::Player, c.owner_h, c.owner_type, m_game->m_magic_config_list[c.type]->m_value_7, m_game->m_magic_config_list[c.type]->m_value_8, m_game->m_magic_config_list[c.type]->m_value_9);
					m_game->m_combat_manager->armor_life_decrement(c.client_h, c.owner_h, c.owner_type, m_game->m_magic_config_list[c.type]->m_value_10);
				}
				break;

			case hb::shared::owner_class::Npc:
				if (m_game->m_npc_list[c.owner_h] == 0) { player_magic_finish(c); return false; }
				if (m_game->m_combat_manager->check_resisting_magic_success(m_game->m_client_list[c.client_h]->m_dir, c.owner_h, c.owner_type, c.result) == false) {

					m_game->m_combat_manager->effect_damage_spot(c.client_h, hb::shared::owner_class::Player, c.owner_h, c.owner_type, m_game->m_magic_config_list[c.type]->m_value_4, m_game->m_magic_config_list[c.type]->m_value_5, m_game->m_magic_config_list[c.type]->m_value_6 + c.whether_bonus, true, c.magic_attr);
					m_game->m_combat_manager->effect_sp_down_spot(c.client_h, hb::shared::owner_class::Player, c.owner_h, c.owner_type, m_game->m_magic_config_list[c.type]->m_value_7, m_game->m_magic_config_list[c.type]->m_value_8, m_game->m_magic_config_list[c.type]->m_value_9);
					m_game->m_combat_manager->armor_life_decrement(c.client_h, c.owner_h, c.owner_type, m_game->m_magic_config_list[c.type]->m_value_10);
				}
				break;
			}
		}

		m_game->m_map_list[m_game->m_client_list[c.client_h]->m_map_index]->get_dead_owner(&c.owner_h, &c.owner_type, c.tX - 1, c.tY);
		if ((c.owner_type == hb::shared::owner_class::Player) && (m_game->m_client_list[c.owner_h] != 0) &&
			(m_game->m_client_list[c.owner_h]->m_hp > 0)) {
			if (m_game->m_combat_manager->check_resisting_magic_success(m_game->m_client_list[c.client_h]->m_dir, c.owner_h, c.owner_type, c.result) == false) {
				m_game->m_combat_manager->effect_damage_spot(c.client_h, hb::shared::owner_class::Player, c.owner_h, c.owner_type, m_game->m_magic_config_list[c.type]->m_value_7, m_game->m_magic_config_list[c.type]->m_value_8, m_game->m_magic_config_list[c.type]->m_value_9 + c.whether_bonus, false, c.magic_attr);
				switch (c.owner_type) {
				case hb::shared::owner_class::Player:
					if (m_game->m_client_list[c.owner_h] == 0) { player_magic_finish(c); return false; }
					if (m_game->m_combat_manager->check_resisting_magic_success(m_game->m_client_list[c.client_h]->m_dir, c.owner_h, c.owner_type, c.result) == false) {
						m_game->m_combat_manager->effect_damage_spot(c.client_h, hb::shared::owner_class::Player, c.owner_h, c.owner_type, m_game->m_magic_config_list[c.type]->m_value_4, m_game->m_magic_config_list[c.type]->m_value_5, m_game->m_magic_config_list[c.type]->m_value_6 + c.whether_bonus, true, c.magic_attr);
						m_game->m_combat_manager->effect_sp_down_spot(c.client_h, hb::shared::owner_class::Player, c.owner_h, c.owner_type, m_game->m_magic_config_list[c.type]->m_value_7, m_game->m_magic_config_list[c.type]->m_value_8, m_game->m_magic_config_list[c.type]->m_value_9);
						m_game->m_combat_manager->armor_life_decrement(c.client_h, c.owner_h, c.owner_type, m_game->m_magic_config_list[c.type]->m_value_10);
					}
					break;

				case hb::shared::owner_class::Npc:
					if (m_game->m_npc_list[c.owner_h] == 0) { player_magic_finish(c); return false; }
					if (m_game->m_combat_manager->check_resisting_magic_success(m_game->m_client_list[c.client_h]->m_dir, c.owner_h, c.owner_type, c.result) == false) {
						m_game->m_combat_manager->effect_damage_spot(c.client_h, hb::shared::owner_class::Player, c.owner_h, c.owner_type, m_game->m_magic_config_list[c.type]->m_value_4, m_game->m_magic_config_list[c.type]->m_value_5, m_game->m_magic_config_list[c.type]->m_value_6 + c.whether_bonus, true, c.magic_attr);
						m_game->m_combat_manager->effect_sp_down_spot(c.client_h, hb::shared::owner_class::Player, c.owner_h, c.owner_type, m_game->m_magic_config_list[c.type]->m_value_7, m_game->m_magic_config_list[c.type]->m_value_8, m_game->m_magic_config_list[c.type]->m_value_9);
						m_game->m_combat_manager->armor_life_decrement(c.client_h, c.owner_h, c.owner_type, m_game->m_magic_config_list[c.type]->m_value_10);
					}
					break;
				}
			}
		}

		m_game->m_map_list[m_game->m_client_list[c.client_h]->m_map_index]->get_owner(&c.owner_h, &c.owner_type, c.tX + 1, c.tY);
		if (m_game->m_combat_manager->check_resisting_magic_success(m_game->m_client_list[c.client_h]->m_dir, c.owner_h, c.owner_type, c.result) == false) {
			m_game->m_combat_manager->effect_damage_spot_damage_move(c.client_h, hb::shared::owner_class::Player, c.owner_h, c.owner_type, c.sX, c.sY, m_game->m_magic_config_list[c.type]->m_value_7, m_game->m_magic_config_list[c.type]->m_value_8, m_game->m_magic_config_list[c.type]->m_value_9 + c.whether_bonus, false, c.magic_attr);
			switch (c.owner_type) {
			case hb::shared::owner_class::Player:
				if (m_game->m_client_list[c.owner_h] == 0) { player_magic_finish(c); return false; }
				if (m_game->m_combat_manager->check_resisting_magic_success(m_game->m_client_list[c.client_h]->m_dir, c.owner_h, c.owner_type, c.result) == false) {
					m_game->m_combat_manager->effect_damage_spot(c.client_h, hb::shared::owner_class::Player, c.owner_h, c.owner_type, m_game->m_magic_config_list[c.type]->m_value_4, m_game->m_magic_config_list[c.type]->m_value_5, m_game->m_magic_config_list[c.type]->m_value_6 + c.whether_bonus, true, c.magic_attr);
					m_game->m_combat_manager->effect_sp_down_spot(c.client_h, hb::shared::owner_class::Player, c.owner_h, c.owner_type, m_game->m_magic_config_list[c.type]->m_value_7, m_game->m_magic_config_list[c.type]->m_value_8, m_game->m_magic_config_list[c.type]->m_value_9);
					m_game->m_combat_manager->armor_life_decrement(c.client_h, c.owner_h, c.owner_type, m_game->m_magic_config_list[c.type]->m_value_10);
				}
				break;

			case hb::shared::owner_class::Npc:
				if (m_game->m_npc_list[c.owner_h] == 0) { player_magic_finish(c); return false; }
				if (m_game->m_combat_manager->check_resisting_magic_success(m_game->m_client_list[c.client_h]->m_dir, c.owner_h, c.owner_type, c.result) == false) {
					m_game->m_combat_manager->effect_damage_spot(c.client_h, hb::shared::owner_class::Player, c.owner_h, c.owner_type, m_game->m_magic_config_list[c.type]->m_value_4, m_game->m_magic_config_list[c.type]->m_value_5, m_game->m_magic_config_list[c.type]->m_value_6 + c.whether_bonus, true, c.magic_attr);
					m_game->m_combat_manager->effect_sp_down_spot(c.client_h, hb::shared::owner_class::Player, c.owner_h, c.owner_type, m_game->m_magic_config_list[c.type]->m_value_7, m_game->m_magic_config_list[c.type]->m_value_8, m_game->m_magic_config_list[c.type]->m_value_9);
					m_game->m_combat_manager->armor_life_decrement(c.client_h, c.owner_h, c.owner_type, m_game->m_magic_config_list[c.type]->m_value_10);
				}
				break;
			}
		}

		m_game->m_map_list[m_game->m_client_list[c.client_h]->m_map_index]->get_dead_owner(&c.owner_h, &c.owner_type, c.tX + 1, c.tY);
		if ((c.owner_type == hb::shared::owner_class::Player) && (m_game->m_client_list[c.owner_h] != 0) &&
			(m_game->m_client_list[c.owner_h]->m_hp > 0)) {
			if (m_game->m_combat_manager->check_resisting_magic_success(m_game->m_client_list[c.client_h]->m_dir, c.owner_h, c.owner_type, c.result) == false) {
				m_game->m_combat_manager->effect_damage_spot(c.client_h, hb::shared::owner_class::Player, c.owner_h, c.owner_type, m_game->m_magic_config_list[c.type]->m_value_7, m_game->m_magic_config_list[c.type]->m_value_8, m_game->m_magic_config_list[c.type]->m_value_9 + c.whether_bonus, false, c.magic_attr);
				switch (c.owner_type) {
				case hb::shared::owner_class::Player:
					if (m_game->m_client_list[c.owner_h] == 0) { player_magic_finish(c); return false; }
					if (m_game->m_combat_manager->check_resisting_magic_success(m_game->m_client_list[c.client_h]->m_dir, c.owner_h, c.owner_type, c.result) == false) {
						m_game->m_combat_manager->effect_damage_spot(c.client_h, hb::shared::owner_class::Player, c.owner_h, c.owner_type, m_game->m_magic_config_list[c.type]->m_value_4, m_game->m_magic_config_list[c.type]->m_value_5, m_game->m_magic_config_list[c.type]->m_value_6 + c.whether_bonus, true, c.magic_attr);
						m_game->m_combat_manager->effect_sp_down_spot(c.client_h, hb::shared::owner_class::Player, c.owner_h, c.owner_type, m_game->m_magic_config_list[c.type]->m_value_7, m_game->m_magic_config_list[c.type]->m_value_8, m_game->m_magic_config_list[c.type]->m_value_9);
						m_game->m_combat_manager->armor_life_decrement(c.client_h, c.owner_h, c.owner_type, m_game->m_magic_config_list[c.type]->m_value_10);
					}
					break;

				case hb::shared::owner_class::Npc:
					if (m_game->m_npc_list[c.owner_h] == 0) { player_magic_finish(c); return false; }
					if (m_game->m_combat_manager->check_resisting_magic_success(m_game->m_client_list[c.client_h]->m_dir, c.owner_h, c.owner_type, c.result) == false) {
						m_game->m_combat_manager->effect_damage_spot(c.client_h, hb::shared::owner_class::Player, c.owner_h, c.owner_type, m_game->m_magic_config_list[c.type]->m_value_4, m_game->m_magic_config_list[c.type]->m_value_5, m_game->m_magic_config_list[c.type]->m_value_6 + c.whether_bonus, true, c.magic_attr);
						m_game->m_combat_manager->effect_sp_down_spot(c.client_h, hb::shared::owner_class::Player, c.owner_h, c.owner_type, m_game->m_magic_config_list[c.type]->m_value_7, m_game->m_magic_config_list[c.type]->m_value_8, m_game->m_magic_config_list[c.type]->m_value_9);
						m_game->m_combat_manager->armor_life_decrement(c.client_h, c.owner_h, c.owner_type, m_game->m_magic_config_list[c.type]->m_value_10);
					}
					break;
				}
			}
		}

		m_game->m_map_list[m_game->m_client_list[c.client_h]->m_map_index]->get_owner(&c.owner_h, &c.owner_type, c.tX, c.tY - 1);
		if (m_game->m_combat_manager->check_resisting_magic_success(m_game->m_client_list[c.client_h]->m_dir, c.owner_h, c.owner_type, c.result) == false) {
			m_game->m_combat_manager->effect_damage_spot_damage_move(c.client_h, hb::shared::owner_class::Player, c.owner_h, c.owner_type, c.sX, c.sY, m_game->m_magic_config_list[c.type]->m_value_7, m_game->m_magic_config_list[c.type]->m_value_8, m_game->m_magic_config_list[c.type]->m_value_9 + c.whether_bonus, false, c.magic_attr);
			switch (c.owner_type) {
			case hb::shared::owner_class::Player:
				if (m_game->m_client_list[c.owner_h] == 0) { player_magic_finish(c); return false; }
				if (m_game->m_combat_manager->check_resisting_magic_success(m_game->m_client_list[c.client_h]->m_dir, c.owner_h, c.owner_type, c.result) == false) {
					m_game->m_combat_manager->effect_damage_spot(c.client_h, hb::shared::owner_class::Player, c.owner_h, c.owner_type, m_game->m_magic_config_list[c.type]->m_value_4, m_game->m_magic_config_list[c.type]->m_value_5, m_game->m_magic_config_list[c.type]->m_value_6 + c.whether_bonus, true, c.magic_attr);
					m_game->m_combat_manager->effect_sp_down_spot(c.client_h, hb::shared::owner_class::Player, c.owner_h, c.owner_type, m_game->m_magic_config_list[c.type]->m_value_7, m_game->m_magic_config_list[c.type]->m_value_8, m_game->m_magic_config_list[c.type]->m_value_9);
					m_game->m_combat_manager->armor_life_decrement(c.client_h, c.owner_h, c.owner_type, m_game->m_magic_config_list[c.type]->m_value_10);
				}
				break;

			case hb::shared::owner_class::Npc:
				if (m_game->m_npc_list[c.owner_h] == 0) { player_magic_finish(c); return false; }
				if (m_game->m_combat_manager->check_resisting_magic_success(m_game->m_client_list[c.client_h]->m_dir, c.owner_h, c.owner_type, c.result) == false) {
					m_game->m_combat_manager->effect_damage_spot(c.client_h, hb::shared::owner_class::Player, c.owner_h, c.owner_type, m_game->m_magic_config_list[c.type]->m_value_4, m_game->m_magic_config_list[c.type]->m_value_5, m_game->m_magic_config_list[c.type]->m_value_6 + c.whether_bonus, true, c.magic_attr);
					m_game->m_combat_manager->effect_sp_down_spot(c.client_h, hb::shared::owner_class::Player, c.owner_h, c.owner_type, m_game->m_magic_config_list[c.type]->m_value_7, m_game->m_magic_config_list[c.type]->m_value_8, m_game->m_magic_config_list[c.type]->m_value_9);
					m_game->m_combat_manager->armor_life_decrement(c.client_h, c.owner_h, c.owner_type, m_game->m_magic_config_list[c.type]->m_value_10);
				}
				break;
			}
		}

		m_game->m_map_list[m_game->m_client_list[c.client_h]->m_map_index]->get_dead_owner(&c.owner_h, &c.owner_type, c.tX, c.tY - 1);
		if ((c.owner_type == hb::shared::owner_class::Player) && (m_game->m_client_list[c.owner_h] != 0) &&
			(m_game->m_client_list[c.owner_h]->m_hp > 0)) {
			if (m_game->m_combat_manager->check_resisting_magic_success(m_game->m_client_list[c.client_h]->m_dir, c.owner_h, c.owner_type, c.result) == false) {
				m_game->m_combat_manager->effect_damage_spot(c.client_h, hb::shared::owner_class::Player, c.owner_h, c.owner_type, m_game->m_magic_config_list[c.type]->m_value_7, m_game->m_magic_config_list[c.type]->m_value_8, m_game->m_magic_config_list[c.type]->m_value_9 + c.whether_bonus, false, c.magic_attr);
				switch (c.owner_type) {
				case hb::shared::owner_class::Player:
					if (m_game->m_client_list[c.owner_h] == 0) { player_magic_finish(c); return false; }
					if (m_game->m_combat_manager->check_resisting_magic_success(m_game->m_client_list[c.client_h]->m_dir, c.owner_h, c.owner_type, c.result) == false) {
						m_game->m_combat_manager->effect_damage_spot(c.client_h, hb::shared::owner_class::Player, c.owner_h, c.owner_type, m_game->m_magic_config_list[c.type]->m_value_4, m_game->m_magic_config_list[c.type]->m_value_5, m_game->m_magic_config_list[c.type]->m_value_6 + c.whether_bonus, true, c.magic_attr);
						m_game->m_combat_manager->effect_sp_down_spot(c.client_h, hb::shared::owner_class::Player, c.owner_h, c.owner_type, m_game->m_magic_config_list[c.type]->m_value_7, m_game->m_magic_config_list[c.type]->m_value_8, m_game->m_magic_config_list[c.type]->m_value_9);
						m_game->m_combat_manager->armor_life_decrement(c.client_h, c.owner_h, c.owner_type, m_game->m_magic_config_list[c.type]->m_value_10);
					}
					break;

				case hb::shared::owner_class::Npc:
					if (m_game->m_npc_list[c.owner_h] == 0) { player_magic_finish(c); return false; }
					if (m_game->m_combat_manager->check_resisting_magic_success(m_game->m_client_list[c.client_h]->m_dir, c.owner_h, c.owner_type, c.result) == false) {
						m_game->m_combat_manager->effect_damage_spot(c.client_h, hb::shared::owner_class::Player, c.owner_h, c.owner_type, m_game->m_magic_config_list[c.type]->m_value_4, m_game->m_magic_config_list[c.type]->m_value_5, m_game->m_magic_config_list[c.type]->m_value_6 + c.whether_bonus, true, c.magic_attr);
						m_game->m_combat_manager->effect_sp_down_spot(c.client_h, hb::shared::owner_class::Player, c.owner_h, c.owner_type, m_game->m_magic_config_list[c.type]->m_value_7, m_game->m_magic_config_list[c.type]->m_value_8, m_game->m_magic_config_list[c.type]->m_value_9);
						m_game->m_combat_manager->armor_life_decrement(c.client_h, c.owner_h, c.owner_type, m_game->m_magic_config_list[c.type]->m_value_10);
					}
					break;
				}
			}
		}

		m_game->m_map_list[m_game->m_client_list[c.client_h]->m_map_index]->get_owner(&c.owner_h, &c.owner_type, c.tX, c.tY + 1);
		if (m_game->m_combat_manager->check_resisting_magic_success(m_game->m_client_list[c.client_h]->m_dir, c.owner_h, c.owner_type, c.result) == false) {
			m_game->m_combat_manager->effect_damage_spot_damage_move(c.client_h, hb::shared::owner_class::Player, c.owner_h, c.owner_type, c.sX, c.sY, m_game->m_magic_config_list[c.type]->m_value_7, m_game->m_magic_config_list[c.type]->m_value_8, m_game->m_magic_config_list[c.type]->m_value_9 + c.whether_bonus, false, c.magic_attr);
			switch (c.owner_type) {
			case hb::shared::owner_class::Player:
				if (m_game->m_client_list[c.owner_h] == 0) { player_magic_finish(c); return false; }
				if (m_game->m_combat_manager->check_resisting_magic_success(m_game->m_client_list[c.client_h]->m_dir, c.owner_h, c.owner_type, c.result) == false) {
					m_game->m_combat_manager->effect_damage_spot(c.client_h, hb::shared::owner_class::Player, c.owner_h, c.owner_type, m_game->m_magic_config_list[c.type]->m_value_4, m_game->m_magic_config_list[c.type]->m_value_5, m_game->m_magic_config_list[c.type]->m_value_6 + c.whether_bonus, true, c.magic_attr);
					m_game->m_combat_manager->effect_sp_down_spot(c.client_h, hb::shared::owner_class::Player, c.owner_h, c.owner_type, m_game->m_magic_config_list[c.type]->m_value_7, m_game->m_magic_config_list[c.type]->m_value_8, m_game->m_magic_config_list[c.type]->m_value_9);
					m_game->m_combat_manager->armor_life_decrement(c.client_h, c.owner_h, c.owner_type, m_game->m_magic_config_list[c.type]->m_value_10);
				}
				break;

			case hb::shared::owner_class::Npc:
				if (m_game->m_npc_list[c.owner_h] == 0) { player_magic_finish(c); return false; }
				if (m_game->m_combat_manager->check_resisting_magic_success(m_game->m_client_list[c.client_h]->m_dir, c.owner_h, c.owner_type, c.result) == false) {
					m_game->m_combat_manager->effect_damage_spot(c.client_h, hb::shared::owner_class::Player, c.owner_h, c.owner_type, m_game->m_magic_config_list[c.type]->m_value_4, m_game->m_magic_config_list[c.type]->m_value_5, m_game->m_magic_config_list[c.type]->m_value_6 + c.whether_bonus, true, c.magic_attr);
					m_game->m_combat_manager->effect_sp_down_spot(c.client_h, hb::shared::owner_class::Player, c.owner_h, c.owner_type, m_game->m_magic_config_list[c.type]->m_value_7, m_game->m_magic_config_list[c.type]->m_value_8, m_game->m_magic_config_list[c.type]->m_value_9);
					m_game->m_combat_manager->armor_life_decrement(c.client_h, c.owner_h, c.owner_type, m_game->m_magic_config_list[c.type]->m_value_10);
				}
				break;
			}
		}

		m_game->m_map_list[m_game->m_client_list[c.client_h]->m_map_index]->get_dead_owner(&c.owner_h, &c.owner_type, c.tX, c.tY + 1);
		if ((c.owner_type == hb::shared::owner_class::Player) && (m_game->m_client_list[c.owner_h] != 0) &&
			(m_game->m_client_list[c.owner_h]->m_hp > 0)) {
			if (m_game->m_combat_manager->check_resisting_magic_success(m_game->m_client_list[c.client_h]->m_dir, c.owner_h, c.owner_type, c.result) == false) {
				m_game->m_combat_manager->effect_damage_spot(c.client_h, hb::shared::owner_class::Player, c.owner_h, c.owner_type, m_game->m_magic_config_list[c.type]->m_value_7, m_game->m_magic_config_list[c.type]->m_value_8, m_game->m_magic_config_list[c.type]->m_value_9 + c.whether_bonus, false, c.magic_attr);
				switch (c.owner_type) {
				case hb::shared::owner_class::Player:
					if (m_game->m_client_list[c.owner_h] == 0) { player_magic_finish(c); return false; }
					if (m_game->m_combat_manager->check_resisting_magic_success(m_game->m_client_list[c.client_h]->m_dir, c.owner_h, c.owner_type, c.result) == false) {
						m_game->m_combat_manager->effect_damage_spot(c.client_h, hb::shared::owner_class::Player, c.owner_h, c.owner_type, m_game->m_magic_config_list[c.type]->m_value_4, m_game->m_magic_config_list[c.type]->m_value_5, m_game->m_magic_config_list[c.type]->m_value_6 + c.whether_bonus, true, c.magic_attr);
						m_game->m_combat_manager->effect_sp_down_spot(c.client_h, hb::shared::owner_class::Player, c.owner_h, c.owner_type, m_game->m_magic_config_list[c.type]->m_value_7, m_game->m_magic_config_list[c.type]->m_value_8, m_game->m_magic_config_list[c.type]->m_value_9);
						m_game->m_combat_manager->armor_life_decrement(c.client_h, c.owner_h, c.owner_type, m_game->m_magic_config_list[c.type]->m_value_10);
					}
					break;

				case hb::shared::owner_class::Npc:
					if (m_game->m_npc_list[c.owner_h] == 0) { player_magic_finish(c); return false; }
					if (m_game->m_combat_manager->check_resisting_magic_success(m_game->m_client_list[c.client_h]->m_dir, c.owner_h, c.owner_type, c.result) == false) {
						m_game->m_combat_manager->effect_damage_spot(c.client_h, hb::shared::owner_class::Player, c.owner_h, c.owner_type, m_game->m_magic_config_list[c.type]->m_value_4, m_game->m_magic_config_list[c.type]->m_value_5, m_game->m_magic_config_list[c.type]->m_value_6 + c.whether_bonus, true, c.magic_attr);
						m_game->m_combat_manager->effect_sp_down_spot(c.client_h, hb::shared::owner_class::Player, c.owner_h, c.owner_type, m_game->m_magic_config_list[c.type]->m_value_7, m_game->m_magic_config_list[c.type]->m_value_8, m_game->m_magic_config_list[c.type]->m_value_9);
						m_game->m_combat_manager->armor_life_decrement(c.client_h, c.owner_h, c.owner_type, m_game->m_magic_config_list[c.type]->m_value_10);
					}
					break;
				}
			}
		}

		if ((abs(c.tX - c.dX) <= 1) && (abs(c.tY - c.dY) <= 1)) break;
	}

	for(int iy = c.dY - m_game->m_magic_config_list[c.type]->m_value_3; iy <= c.dY + m_game->m_magic_config_list[c.type]->m_value_3; iy++)
		for(int ix = c.dX - m_game->m_magic_config_list[c.type]->m_value_2; ix <= c.dX + m_game->m_magic_config_list[c.type]->m_value_2; ix++) {
			m_game->m_map_list[m_game->m_client_list[c.client_h]->m_map_index]->get_owner(&c.owner_h, &c.owner_type, ix, iy);
			if (m_game->m_combat_manager->check_resisting_magic_success(m_game->m_client_list[c.client_h]->m_dir, c.owner_h, c.owner_type, c.result) == false) {
				m_game->m_combat_manager->effect_damage_spot_damage_move(c.client_h, hb::shared::owner_class::Player, c.owner_h, c.owner_type, c.dX, c.dY, m_game->m_magic_config_list[c.type]->m_value_7, m_game->m_magic_config_list[c.type]->m_value_8, m_game->m_magic_config_list[c.type]->m_value_9 + c.whether_bonus, false, c.magic_attr);
				switch (c.owner_type) {
				case hb::shared::owner_class::Player:
					if (m_game->m_client_list[c.owner_h] == 0) { player_magic_finish(c); return false; }
					if (m_game->m_combat_manager->check_resisting_magic_success(m_game->m_client_list[c.client_h]->m_dir, c.owner_h, c.owner_type, c.result) == false) {
						m_game->m_combat_manager->effect_damage_spot(c.client_h, hb::shared::owner_class::Player, c.owner_h, c.owner_type, m_game->m_magic_config_list[c.type]->m_value_4, m_game->m_magic_config_list[c.type]->m_value_5, m_game->m_magic_config_list[c.type]->m_value_6 + c.whether_bonus, true, c.magic_attr);
						m_game->m_combat_manager->effect_sp_down_spot(c.client_h, hb::shared::owner_class::Player, c.owner_h, c.owner_type, m_game->m_magic_config_list[c.type]->m_value_7, m_game->m_magic_config_list[c.type]->m_value_8, m_game->m_magic_config_list[c.type]->m_value_9);
						m_game->m_combat_manager->armor_life_decrement(c.client_h, c.owner_h, c.owner_type, m_game->m_magic_config_list[c.type]->m_value_10);
					}
					break;

				case hb::shared::owner_class::Npc:
					if (m_game->m_npc_list[c.owner_h] == 0) { player_magic_finish(c); return false; }
					if (m_game->m_combat_manager->check_resisting_magic_success(m_game->m_client_list[c.client_h]->m_dir, c.owner_h, c.owner_type, c.result) == false) {
						m_game->m_combat_manager->effect_damage_spot(c.client_h, hb::shared::owner_class::Player, c.owner_h, c.owner_type, m_game->m_magic_config_list[c.type]->m_value_4, m_game->m_magic_config_list[c.type]->m_value_5, m_game->m_magic_config_list[c.type]->m_value_6 + c.whether_bonus, true, c.magic_attr);
						m_game->m_combat_manager->effect_sp_down_spot(c.client_h, hb::shared::owner_class::Player, c.owner_h, c.owner_type, m_game->m_magic_config_list[c.type]->m_value_7, m_game->m_magic_config_list[c.type]->m_value_8, m_game->m_magic_config_list[c.type]->m_value_9);
						m_game->m_combat_manager->armor_life_decrement(c.client_h, c.owner_h, c.owner_type, m_game->m_magic_config_list[c.type]->m_value_10);
					}
					break;
				}
			}

			m_game->m_map_list[m_game->m_client_list[c.client_h]->m_map_index]->get_dead_owner(&c.owner_h, &c.owner_type, ix, iy);
			if ((c.owner_type == hb::shared::owner_class::Player) && (m_game->m_client_list[c.owner_h] != 0) &&
				(m_game->m_client_list[c.owner_h]->m_hp > 0)) {
				if (m_game->m_combat_manager->check_resisting_magic_success(m_game->m_client_list[c.client_h]->m_dir, c.owner_h, c.owner_type, c.result) == false) {
					m_game->m_combat_manager->effect_damage_spot_damage_move(c.client_h, hb::shared::owner_class::Player, c.owner_h, c.owner_type, c.dX, c.dY, m_game->m_magic_config_list[c.type]->m_value_7, m_game->m_magic_config_list[c.type]->m_value_8, m_game->m_magic_config_list[c.type]->m_value_9 + c.whether_bonus, false, c.magic_attr);
					switch (c.owner_type) {
					case hb::shared::owner_class::Player:
						if (m_game->m_client_list[c.owner_h] == 0) { player_magic_finish(c); return false; }
						if (m_game->m_combat_manager->check_resisting_magic_success(m_game->m_client_list[c.client_h]->m_dir, c.owner_h, c.owner_type, c.result) == false) {
							m_game->m_combat_manager->effect_damage_spot(c.client_h, hb::shared::owner_class::Player, c.owner_h, c.owner_type, m_game->m_magic_config_list[c.type]->m_value_4, m_game->m_magic_config_list[c.type]->m_value_5, m_game->m_magic_config_list[c.type]->m_value_6 + c.whether_bonus, true, c.magic_attr);
							m_game->m_combat_manager->effect_sp_down_spot(c.client_h, hb::shared::owner_class::Player, c.owner_h, c.owner_type, m_game->m_magic_config_list[c.type]->m_value_7, m_game->m_magic_config_list[c.type]->m_value_8, m_game->m_magic_config_list[c.type]->m_value_9);
							m_game->m_combat_manager->armor_life_decrement(c.client_h, c.owner_h, c.owner_type, m_game->m_magic_config_list[c.type]->m_value_10);
						}
						break;

					case hb::shared::owner_class::Npc:
						if (m_game->m_npc_list[c.owner_h] == 0) { player_magic_finish(c); return false; }
						if (m_game->m_combat_manager->check_resisting_magic_success(m_game->m_client_list[c.client_h]->m_dir, c.owner_h, c.owner_type, c.result) == false) {
							m_game->m_combat_manager->effect_damage_spot(c.client_h, hb::shared::owner_class::Player, c.owner_h, c.owner_type, m_game->m_magic_config_list[c.type]->m_value_4, m_game->m_magic_config_list[c.type]->m_value_5, m_game->m_magic_config_list[c.type]->m_value_6 + c.whether_bonus, true, c.magic_attr);
							m_game->m_combat_manager->effect_sp_down_spot(c.client_h, hb::shared::owner_class::Player, c.owner_h, c.owner_type, m_game->m_magic_config_list[c.type]->m_value_7, m_game->m_magic_config_list[c.type]->m_value_8, m_game->m_magic_config_list[c.type]->m_value_9);
							m_game->m_combat_manager->armor_life_decrement(c.client_h, c.owner_h, c.owner_type, m_game->m_magic_config_list[c.type]->m_value_10);
						}
						break;
					}
				}
			}
		}

	m_game->m_map_list[m_game->m_client_list[c.client_h]->m_map_index]->get_owner(&c.owner_h, &c.owner_type, c.dX, c.dY);
	if (m_game->m_combat_manager->check_resisting_magic_success(m_game->m_client_list[c.client_h]->m_dir, c.owner_h, c.owner_type, c.result) == false) {
		m_game->m_combat_manager->effect_damage_spot(c.client_h, hb::shared::owner_class::Player, c.owner_h, c.owner_type, m_game->m_magic_config_list[c.type]->m_value_4, m_game->m_magic_config_list[c.type]->m_value_5, m_game->m_magic_config_list[c.type]->m_value_6 + c.whether_bonus, true, c.magic_attr); // v1.41 false
		switch (c.owner_type) {
		case hb::shared::owner_class::Player:
			if (m_game->m_client_list[c.owner_h] == 0) { player_magic_finish(c); return false; }
			if (m_game->m_combat_manager->check_resisting_magic_success(m_game->m_client_list[c.client_h]->m_dir, c.owner_h, c.owner_type, c.result) == false) {
				m_game->m_combat_manager->effect_damage_spot(c.client_h, hb::shared::owner_class::Player, c.owner_h, c.owner_type, m_game->m_magic_config_list[c.type]->m_value_4, m_game->m_magic_config_list[c.type]->m_value_5, m_game->m_magic_config_list[c.type]->m_value_6 + c.whether_bonus, true, c.magic_attr);
				m_game->m_combat_manager->effect_sp_down_spot(c.client_h, hb::shared::owner_class::Player, c.owner_h, c.owner_type, m_game->m_magic_config_list[c.type]->m_value_7, m_game->m_magic_config_list[c.type]->m_value_8, m_game->m_magic_config_list[c.type]->m_value_9);
				m_game->m_combat_manager->armor_life_decrement(c.client_h, c.owner_h, c.owner_type, m_game->m_magic_config_list[c.type]->m_value_10);
			}
			break;

		case hb::shared::owner_class::Npc:
			if (m_game->m_npc_list[c.owner_h] == 0) { player_magic_finish(c); return false; }
			if (m_game->m_combat_manager->check_resisting_magic_success(m_game->m_client_list[c.client_h]->m_dir, c.owner_h, c.owner_type, c.result) == false) {
				m_game->m_combat_manager->effect_damage_spot(c.client_h, hb::shared::owner_class::Player, c.owner_h, c.owner_type, m_game->m_magic_config_list[c.type]->m_value_4, m_game->m_magic_config_list[c.type]->m_value_5, m_game->m_magic_config_list[c.type]->m_value_6 + c.whether_bonus, true, c.magic_attr);
				m_game->m_combat_manager->effect_sp_down_spot(c.client_h, hb::shared::owner_class::Player, c.owner_h, c.owner_type, m_game->m_magic_config_list[c.type]->m_value_7, m_game->m_magic_config_list[c.type]->m_value_8, m_game->m_magic_config_list[c.type]->m_value_9);
				m_game->m_combat_manager->armor_life_decrement(c.client_h, c.owner_h, c.owner_type, m_game->m_magic_config_list[c.type]->m_value_10);
			}
			break;
		}
	}

	m_game->m_map_list[m_game->m_client_list[c.client_h]->m_map_index]->get_dead_owner(&c.owner_h, &c.owner_type, c.dX, c.dY);
	if ((c.owner_type == hb::shared::owner_class::Player) && (m_game->m_client_list[c.owner_h] != 0) &&
		(m_game->m_client_list[c.owner_h]->m_hp > 0)) {
		if (m_game->m_combat_manager->check_resisting_magic_success(m_game->m_client_list[c.client_h]->m_dir, c.owner_h, c.owner_type, c.result) == false) {
			m_game->m_combat_manager->effect_damage_spot(c.client_h, hb::shared::owner_class::Player, c.owner_h, c.owner_type, m_game->m_magic_config_list[c.type]->m_value_4, m_game->m_magic_config_list[c.type]->m_value_5, m_game->m_magic_config_list[c.type]->m_value_6 + c.whether_bonus, true, c.magic_attr); // v1.41 false
			switch (c.owner_type) {
			case hb::shared::owner_class::Player:
				if (m_game->m_client_list[c.owner_h] == 0) { player_magic_finish(c); return false; }
				if (m_game->m_combat_manager->check_resisting_magic_success(m_game->m_client_list[c.client_h]->m_dir, c.owner_h, c.owner_type, c.result) == false) {
					m_game->m_combat_manager->effect_damage_spot(c.client_h, hb::shared::owner_class::Player, c.owner_h, c.owner_type, m_game->m_magic_config_list[c.type]->m_value_4, m_game->m_magic_config_list[c.type]->m_value_5, m_game->m_magic_config_list[c.type]->m_value_6 + c.whether_bonus, true, c.magic_attr);
					m_game->m_combat_manager->effect_sp_down_spot(c.client_h, hb::shared::owner_class::Player, c.owner_h, c.owner_type, m_game->m_magic_config_list[c.type]->m_value_7, m_game->m_magic_config_list[c.type]->m_value_8, m_game->m_magic_config_list[c.type]->m_value_9);
					m_game->m_combat_manager->armor_life_decrement(c.client_h, c.owner_h, c.owner_type, m_game->m_magic_config_list[c.type]->m_value_10);
				}
				break;

			case hb::shared::owner_class::Npc:
				if (m_game->m_npc_list[c.owner_h] == 0) { player_magic_finish(c); return false; }
				if (m_game->m_combat_manager->check_resisting_magic_success(m_game->m_client_list[c.client_h]->m_dir, c.owner_h, c.owner_type, c.result) == false) {
					m_game->m_combat_manager->effect_damage_spot(c.client_h, hb::shared::owner_class::Player, c.owner_h, c.owner_type, m_game->m_magic_config_list[c.type]->m_value_4, m_game->m_magic_config_list[c.type]->m_value_5, m_game->m_magic_config_list[c.type]->m_value_6 + c.whether_bonus, true, c.magic_attr);
					m_game->m_combat_manager->effect_sp_down_spot(c.client_h, hb::shared::owner_class::Player, c.owner_h, c.owner_type, m_game->m_magic_config_list[c.type]->m_value_7, m_game->m_magic_config_list[c.type]->m_value_8, m_game->m_magic_config_list[c.type]->m_value_9);
					m_game->m_combat_manager->armor_life_decrement(c.client_h, c.owner_h, c.owner_type, m_game->m_magic_config_list[c.type]->m_value_10);

				}
				break;
			}
		}
	}
	return true;
}

/// <summary>Teleports the caster when the caster targets themselves (spell value 4 = 1).</summary>
/// <tags>teleport</tags>
void MagicManager::player_magic_teleport(player_cast_context& c)
{
	m_game->m_map_list[m_game->m_client_list[c.client_h]->m_map_index]->get_owner(&c.owner_h, &c.owner_type, c.dX, c.dY);

	switch (m_game->m_magic_config_list[c.type]->m_value_4) {
	case 1:
		if ((c.owner_type == hb::shared::owner_class::Player) && (c.owner_h == c.client_h)) {
			hb::server::teleport_handler::request_teleport_handler(*m_game, c.client_h, "1   ");
		}
		break;
	}
}

/// <summary>Summons a creature, picked from the summon thresholds, to follow the player on the target tile; refused in fight zones, as a spell on Heldenian maps, and when that player already has as many followers as magic skill / 20 allows.</summary>
/// <tags>summon, follower, pet</tags>
bool MagicManager::player_magic_summon(player_cast_context& c)
{
	{
		// Only an item summons on a Heldenian map; the refused spell still costs its mana (3.82)
		if (!c.item_effect && m_game->m_map_list[m_game->m_client_list[c.client_h]->m_map_index]->m_is_heldenian_map) return true;
		if (m_game->m_map_list[m_game->m_client_list[c.client_h]->m_map_index]->m_is_fight_zone)
		{
			refuse_item_cast(c);
			return false;
		}

		m_game->m_map_list[m_game->m_client_list[c.client_h]->m_map_index]->get_owner(&c.owner_h, &c.owner_type, c.dX, c.dY);
		if ((c.owner_h == 0) || (c.owner_type != hb::shared::owner_class::Player) ||
			hb::server::forced_logout::is_untouchable(*m_game, c.owner_h, c.owner_type)) return !refuse_item_cast(c);

		c.followers_num = m_game->m_entity_manager->get_follower_number(c.owner_h, c.owner_type);
		if (c.followers_num >= (m_game->m_client_list[c.client_h]->m_skill_mastery[4] / 20))
		{
			m_game->send_notify_msg(0, c.client_h, Notify::NoticeMsg, 0, 0, 0,
				"You cannot control any more creatures.");
			return !refuse_item_cast(c);
		}

		int mastery = m_game->m_client_list[c.client_h]->m_skill_mastery[4];
		int total_weight = 0;
		for (const auto& entry : m_game->m_summon_thresholds)
		{
			if (mastery >= entry.min_mastery)
				total_weight += entry.weight;
		}

		if (total_weight <= 0)
			return !refuse_item_cast(c);

		int roll = hb::server::random_util::dice(1, total_weight);
		int cumulative = 0;
		int selected_npc_id = -1;
		for (const auto& entry : m_game->m_summon_thresholds)
		{
			if (mastery >= entry.min_mastery)
			{
				cumulative += entry.weight;
				if (roll <= cumulative)
				{
					selected_npc_id = entry.npc_id;
					break;
				}
			}
		}

		if (selected_npc_id < 0)
			return !refuse_item_cast(c);

		c.naming_value = m_game->m_map_list[m_game->m_client_list[c.client_h]->m_map_index]->get_empty_naming_value();
		if (c.naming_value == -1)
		{
			m_game->send_notify_msg(0, c.client_h, Notify::NoticeMsg, 0, 0, 0,
				"The summoning fails - too many creatures in this area.");
			return !refuse_item_cast(c);
		}

		std::memset(c.name, 0, sizeof(c.name));
		std::snprintf(c.name, sizeof(c.name), "XX%d", c.naming_value);
		c.name[0] = '_';
		c.name[1] = m_game->m_client_list[c.client_h]->m_map_index + 65;

		if (m_game->m_entity_manager->create_new_npc(selected_npc_id, c.name, m_game->m_map_list[m_game->m_client_list[c.client_h]->m_map_index]->m_name, 0, 0, MoveType::Random, &c.dX, &c.dY, c.npc_waypoint, 0, 0, m_game->m_client_list[c.client_h]->m_side, false, true) == false)
		{
			m_game->m_map_list[m_game->m_client_list[c.client_h]->m_map_index]->set_naming_value_empty(c.naming_value);
			m_game->send_notify_msg(0, c.client_h, Notify::NoticeMsg, 0, 0, 0,
				"The summoning fails.");
			return !refuse_item_cast(c);
		}

		std::memset(c.cName_Master, 0, sizeof(c.cName_Master));
		switch (c.owner_type)
		{
		case hb::shared::owner_class::Player:
			memcpy(c.cName_Master, m_game->m_client_list[c.owner_h]->m_char_name, hb::shared::limits::CharNameLen - 1);
			break;
		case hb::shared::owner_class::Npc:
			memcpy(c.cName_Master, m_game->m_npc_list[c.owner_h]->m_name, 5);
			break;
		}
		if (m_game->m_entity_manager != 0) m_game->m_entity_manager->set_npc_follow_mode(c.name, c.cName_Master, c.owner_type);
	}
	return true;
}

/// <summary>Creates the item the spell names (value 4, for example Meat or Baguette) on the walkable target tile and announces it as a ground drop.</summary>
/// <tags>create food, item creation</tags>
bool MagicManager::player_magic_create(player_cast_context& c)
{
	if (m_game->m_map_list[m_game->m_client_list[c.client_h]->m_map_index]->get_is_move_allowed_tile(c.dX, c.dY) == false)
		{ player_magic_finish(c); return false; }

	c.item = new CItem;

	switch (m_game->m_magic_config_list[c.type]->m_value_4) {
	case 1:
		if (hb::server::random_util::dice(1, 2) == 1)
			std::snprintf(c.item_name, sizeof(c.item_name), "Meat");
		else std::snprintf(c.item_name, sizeof(c.item_name), "Baguette");
		break;
	}

	m_game->m_item_manager->init_item_attr(c.item, c.item_name);

	c.item->set_touch_effect_type(TouchEffectType::ID);
	c.item->m_instance.touch_effect_value1 = static_cast<short>(hb::server::random_util::dice(1, 100000));
	c.item->m_instance.touch_effect_value2 = static_cast<short>(hb::server::random_util::dice(1, 100000));
	c.item->m_instance.touch_effect_value3 = (short)GameClock::GetTimeMS();

	m_game->m_map_list[m_game->m_client_list[c.client_h]->m_map_index]->set_item(c.dX, c.dY, c.item);

	m_game->m_item_manager->item_log(ItemLogAction::Drop, c.client_h, (int)-1, c.item);

	hb::server::entity_stream::send_ground_item_event(*m_game, CommonEvent::ItemDrop, m_game->m_client_list[c.client_h]->m_map_index, c.dX, c.dY, c.item);
	return true;
}

/// <summary>Gives the player or NPC on the target tile the protection effect the spell names and schedules its end.</summary>
/// <tags>protection, buff</tags>
bool MagicManager::player_magic_protect(player_cast_context& c)
{
	m_game->m_map_list[m_game->m_client_list[c.client_h]->m_map_index]->get_owner(&c.owner_h, &c.owner_type, c.dX, c.dY);

	switch (c.owner_type) {
	case hb::shared::owner_class::Player:
		if (m_game->m_client_list[c.owner_h] == 0) { player_magic_finish(c); return false; }
		if (m_game->m_client_list[c.owner_h]->m_magic_effect_status[hb::shared::magic::Protect] != 0) { player_magic_finish(c); return false; }
		if (memcmp(m_game->m_client_list[c.client_h]->m_location, "NONE", 4) == 0) { player_magic_finish(c); return false; }

		m_game->m_client_list[c.owner_h]->m_magic_effect_status[hb::shared::magic::Protect] = (char)m_game->m_magic_config_list[c.type]->m_value_4;
		switch (m_game->m_magic_config_list[c.type]->m_value_4) {
		case 1:
			m_game->m_status_effect_manager->set_protection_from_arrow_flag(c.owner_h, hb::shared::owner_class::Player, true);
			break;
		case 2:
		case 5:
			m_game->m_status_effect_manager->set_magic_protection_flag(c.owner_h, hb::shared::owner_class::Player, true);
			break;
		case 3:
		case 4:
			m_game->m_status_effect_manager->set_defense_shield_flag(c.owner_h, hb::shared::owner_class::Player, true);
			break;
		}
		break;

	case hb::shared::owner_class::Npc:
		if (m_game->m_npc_list[c.owner_h] == 0) { player_magic_finish(c); return false; }
		if (m_game->m_npc_list[c.owner_h]->m_magic_effect_status[hb::shared::magic::Protect] != 0) { player_magic_finish(c); return false; }
		if (m_game->m_npc_list[c.owner_h]->m_action_limit != 0) { player_magic_finish(c); return false; }
		m_game->m_npc_list[c.owner_h]->m_magic_effect_status[hb::shared::magic::Protect] = (char)m_game->m_magic_config_list[c.type]->m_value_4;

		switch (m_game->m_magic_config_list[c.type]->m_value_4) {
		case 1:
			m_game->m_status_effect_manager->set_protection_from_arrow_flag(c.owner_h, hb::shared::owner_class::Npc, true);
			break;
		case 2:
		case 5:
			m_game->m_status_effect_manager->set_magic_protection_flag(c.owner_h, hb::shared::owner_class::Npc, true);
			break;
		case 3:
		case 4:
			m_game->m_status_effect_manager->set_defense_shield_flag(c.owner_h, hb::shared::owner_class::Npc, true);
			break;
		}
		break;
	}

	m_game->m_delay_event_manager->register_delay_event(sdelay::Type::MagicRelease, hb::shared::magic::Protect, c.time + (m_game->m_magic_config_list[c.type]->m_last_time * 1000),
		c.owner_h, c.owner_type, 0, 0, 0, m_game->m_magic_config_list[c.type]->m_value_4, 0, 0);

	if (c.owner_type == hb::shared::owner_class::Player)
		m_game->send_notify_msg(0, c.owner_h, Notify::MagicEffectOn, hb::shared::magic::Protect, m_game->m_magic_config_list[c.type]->m_value_4, 0, 0);
	return true;
}

/// <summary>Shows the caster the HP and MP of the player or NPC on the target tile, unless it resists the magic.</summary>
/// <tags>scan, detect</tags>
bool MagicManager::player_magic_scan(player_cast_context& c)
{
	std::memset(c.scan_message, 0, sizeof(c.scan_message));
	m_game->m_map_list[m_game->m_client_list[c.client_h]->m_map_index]->get_owner(&c.owner_h, &c.owner_type, c.dX, c.dY);
	if (m_game->m_combat_manager->check_resisting_magic_success(m_game->m_client_list[c.client_h]->m_dir, c.owner_h, c.owner_type, c.result) == false) {
		switch (c.owner_type) {
		case hb::shared::owner_class::Player:
			if (m_game->m_client_list[c.owner_h] == 0) { player_magic_finish(c); return false; }
			std::snprintf(c.scan_message, sizeof(c.scan_message), " Player: %s HP:%d MP:%d.", m_game->m_client_list[c.owner_h]->m_char_name, m_game->m_client_list[c.owner_h]->m_hp, m_game->m_client_list[c.owner_h]->m_mp);
			hb::server::admin::show_client_msg(*m_game, c.client_h, c.scan_message);
			break;

		case hb::shared::owner_class::Npc:
			if (m_game->m_npc_list[c.owner_h] == 0) { player_magic_finish(c); return false; }
			std::snprintf(c.scan_message, sizeof(c.scan_message), " NPC: %s HP:%d MP:%d", m_game->m_npc_list[c.owner_h]->m_npc_name, m_game->m_npc_list[c.owner_h]->m_hp, m_game->m_npc_list[c.owner_h]->m_mana);
			hb::server::admin::show_client_msg(*m_game, c.client_h, c.scan_message);
			break;
		}
		hb::server::entity_stream::send_magic_effect_event(*m_game, m_game->m_client_list[c.client_h]->m_map_index,
			m_game->m_client_list[c.client_h]->m_x, m_game->m_client_list[c.client_h]->m_y, c.dX, c.dY, 10, 10);
	}
	return true;
}

/// <summary>Holds the player or NPC on the target tile for the spell's duration and schedules its end, unless it resists; refused for GMs and for targets with poison resistance of 500 or more.</summary>
/// <tags>hold, paralysis</tags>
bool MagicManager::player_magic_hold(player_cast_context& c)
{
	m_game->m_map_list[m_game->m_client_list[c.client_h]->m_map_index]->get_owner(&c.owner_h, &c.owner_type, c.dX, c.dY);
	if (m_game->m_combat_manager->check_resisting_magic_success(m_game->m_client_list[c.client_h]->m_dir, c.owner_h, c.owner_type, c.result) == false) {

		switch (c.owner_type) {
		case hb::shared::owner_class::Player:
			if (m_game->m_client_list[c.owner_h] == 0) { player_magic_finish(c); return false; }
			if (m_game->m_client_list[c.owner_h]->m_is_gm_mode) { player_magic_finish(c); return false; }
			if (m_game->m_client_list[c.owner_h]->m_magic_effect_status[hb::shared::magic::HoldObject] != 0) { player_magic_finish(c); return false; }
			if (m_game->m_client_list[c.owner_h]->m_add_poison_resistance >= 500) { player_magic_finish(c); return false; }
			if (memcmp(m_game->m_client_list[c.client_h]->m_location, "NONE", 4) == 0) { player_magic_finish(c); return false; }
			if (c.owner_type == hb::shared::owner_class::Player) {

				if (m_game->m_map_list[m_game->m_client_list[c.owner_h]->m_map_index]->get_attribute(c.sX, c.sY, 0x00000006) != 0) { player_magic_finish(c); return false; }
				if (m_game->m_map_list[m_game->m_client_list[c.owner_h]->m_map_index]->get_attribute(c.dX, c.dY, 0x00000006) != 0) { player_magic_finish(c); return false; }
			}

			if (strcmp(m_game->m_map_list[m_game->m_client_list[c.client_h]->m_map_index]->m_name, "middleland") != 0 &&
				m_game->m_is_crusade_mode == false &&
				m_game->m_client_list[c.client_h]->m_side == m_game->m_client_list[c.owner_h]->m_side)
				{ player_magic_finish(c); return false; }

			m_game->m_client_list[c.owner_h]->m_magic_effect_status[hb::shared::magic::HoldObject] = (char)m_game->m_magic_config_list[c.type]->m_value_4;
			break;

		case hb::shared::owner_class::Npc:
			if (m_game->m_npc_list[c.owner_h] == 0) { player_magic_finish(c); return false; }
			if (m_game->m_npc_list[c.owner_h]->m_magic_level >= 6) { player_magic_finish(c); return false; }
			if (m_game->m_npc_list[c.owner_h]->m_magic_effect_status[hb::shared::magic::HoldObject] != 0) { player_magic_finish(c); return false; }
			m_game->m_npc_list[c.owner_h]->m_magic_effect_status[hb::shared::magic::HoldObject] = (char)m_game->m_magic_config_list[c.type]->m_value_4;
			break;
		}

		m_game->m_delay_event_manager->register_delay_event(sdelay::Type::MagicRelease, hb::shared::magic::HoldObject, c.time + (m_game->m_magic_config_list[c.type]->m_last_time * 1000),
			c.owner_h, c.owner_type, 0, 0, 0, m_game->m_magic_config_list[c.type]->m_value_4, 0, 0);

		if (c.owner_type == hb::shared::owner_class::Player)
			m_game->send_notify_msg(0, c.owner_h, Notify::MagicEffectOn, hb::shared::magic::HoldObject, m_game->m_magic_config_list[c.type]->m_value_4, 0, 0);
	}
	return true;
}

/// <summary>Makes the player or NPC on the target tile invisible and schedules the end of the effect.</summary>
/// <tags>invisibility, buff</tags>
bool MagicManager::player_magic_invisibility(player_cast_context& c)
{
	switch (m_game->m_magic_config_list[c.type]->m_value_4) {
	case 1:
		m_game->m_map_list[m_game->m_client_list[c.client_h]->m_map_index]->get_owner(&c.owner_h, &c.owner_type, c.dX, c.dY);

		switch (c.owner_type) {
		case hb::shared::owner_class::Player:
			if (m_game->m_client_list[c.owner_h] == 0) return refuse_cast(c);
			if ((c.owner_h != c.client_h) && ((memcmp(m_game->m_client_list[c.client_h]->m_location, "elvhunter", 9) == 0) || (memcmp(m_game->m_client_list[c.client_h]->m_location, "arehunter", 9) == 0)) && ((memcmp(m_game->m_client_list[c.owner_h]->m_location, "elvhunter", 9) != 0) || (memcmp(m_game->m_client_list[c.owner_h]->m_location, "arehunter", 9) != 0))) return refuse_cast(c);
			if (m_game->m_client_list[c.owner_h]->m_magic_effect_status[hb::shared::magic::Invisibility] != 0) return refuse_cast(c);
			if (memcmp(m_game->m_client_list[c.client_h]->m_location, "NONE", 4) == 0) return refuse_cast(c);

			m_game->m_client_list[c.owner_h]->m_magic_effect_status[hb::shared::magic::Invisibility] = (char)m_game->m_magic_config_list[c.type]->m_value_4;
			m_game->m_status_effect_manager->set_invisibility_flag(c.owner_h, c.owner_type, true);
			m_game->m_combat_manager->remove_from_target(c.owner_h, hb::shared::owner_class::Player, hb::shared::magic::Invisibility);
			break;

		case hb::shared::owner_class::Npc:
			if (m_game->m_npc_list[c.owner_h] == 0) return refuse_cast(c);
			if (m_game->m_npc_list[c.owner_h]->m_magic_effect_status[hb::shared::magic::Invisibility] != 0) return refuse_cast(c);

			if (m_game->m_npc_list[c.owner_h]->m_action_limit == 0) {
				m_game->m_npc_list[c.owner_h]->m_magic_effect_status[hb::shared::magic::Invisibility] = (char)m_game->m_magic_config_list[c.type]->m_value_4;
				m_game->m_status_effect_manager->set_invisibility_flag(c.owner_h, c.owner_type, true);
				m_game->m_combat_manager->remove_from_target(c.owner_h, hb::shared::owner_class::Npc, hb::shared::magic::Invisibility);
			}
			break;
		}

		m_game->m_delay_event_manager->register_delay_event(sdelay::Type::MagicRelease, hb::shared::magic::Invisibility, c.time + (m_game->m_magic_config_list[c.type]->m_last_time * 1000),
			c.owner_h, c.owner_type, 0, 0, 0, m_game->m_magic_config_list[c.type]->m_value_4, 0, 0);

		if (c.owner_type == hb::shared::owner_class::Player)
			m_game->send_notify_msg(0, c.owner_h, Notify::MagicEffectOn, hb::shared::magic::Invisibility, m_game->m_magic_config_list[c.type]->m_value_4, 0, 0);
		break;

	case 2:
		if (memcmp(m_game->m_client_list[c.client_h]->m_location, "NONE", 4) == 0) return refuse_cast(c);
		if ((memcmp(m_game->m_client_list[c.client_h]->m_location, "elvhunter", 9) == 0) || (memcmp(m_game->m_client_list[c.client_h]->m_location, "arehunter", 9) == 0)) return refuse_cast(c);

		for(int ix = c.dX - 8; ix <= c.dX + 8; ix++)
			for(int iy = c.dY - 8; iy <= c.dY + 8; iy++) {
				m_game->m_map_list[m_game->m_client_list[c.client_h]->m_map_index]->get_owner(&c.owner_h, &c.owner_type, ix, iy);
				if (c.owner_h != 0) {
					switch (c.owner_type) {
					case hb::shared::owner_class::Player:
						if (m_game->m_client_list[c.owner_h] == 0) { player_magic_finish(c); return false; }
						if (hb::server::forced_logout::is_untouchable(*m_game, c.owner_h, c.owner_type)) break;
						if (m_game->m_client_list[c.owner_h]->m_magic_effect_status[hb::shared::magic::Invisibility] != 0) {
							m_game->m_client_list[c.owner_h]->m_magic_effect_status[hb::shared::magic::Invisibility] = 0;
							m_game->m_status_effect_manager->set_invisibility_flag(c.owner_h, c.owner_type, false);
							m_game->m_delay_event_manager->remove_from_delay_event_list(c.owner_h, c.owner_type, hb::shared::magic::Invisibility);
						}
						break;

					case hb::shared::owner_class::Npc:
						if (m_game->m_npc_list[c.owner_h] == 0) { player_magic_finish(c); return false; }
						if (m_game->m_npc_list[c.owner_h]->m_magic_effect_status[hb::shared::magic::Invisibility] != 0) {
							m_game->m_npc_list[c.owner_h]->m_magic_effect_status[hb::shared::magic::Invisibility] = 0;
							m_game->m_status_effect_manager->set_invisibility_flag(c.owner_h, c.owner_type, false);
							m_game->m_delay_event_manager->remove_from_delay_event_list(c.owner_h, c.owner_type, hb::shared::magic::Invisibility);
						}
						break;
					}
				}
			}
		break;
	}
	return true;
}

/// <summary>Creates a dynamic world object (fire, spike, poison cloud and similar) on the target tile; refused in the towns and farms outside a crusade.</summary>
/// <tags>dynamic object, fire wall</tags>
bool MagicManager::player_magic_create_dynamic(player_cast_context& c)
{

	if (m_game->m_is_crusade_mode == false) {
		if (strcmp(m_game->m_map_list[m_game->m_client_list[c.client_h]->m_map_index]->m_name, "aresden") == 0) return false;
		if (strcmp(m_game->m_map_list[m_game->m_client_list[c.client_h]->m_map_index]->m_name, "elvine") == 0) return false;
		if (strcmp(m_game->m_map_list[m_game->m_client_list[c.client_h]->m_map_index]->m_name, "arefarm") == 0) return false;
		if (strcmp(m_game->m_map_list[m_game->m_client_list[c.client_h]->m_map_index]->m_name, "elvfarm") == 0) return false;
	}

	switch (m_game->m_magic_config_list[c.type]->m_value_10) {
	case dynamic_object::PCloudBegin:

	case dynamic_object::Fire:   // Fire .
	case dynamic_object::Spike:  // Spike

		switch (m_game->m_magic_config_list[c.type]->m_value_11) {
		case 1:
			c.dir = CMisc::get_next_move_dir(m_game->m_client_list[c.client_h]->m_x, m_game->m_client_list[c.client_h]->m_y, c.dX, c.dY);
			switch (c.dir) {
			case 1:	c.rx = 1; c.ry = 0;   break;
			case 2: c.rx = 1; c.ry = 1;   break;
			case 3: c.rx = 0; c.ry = 1;   break;
			case 4: c.rx = -1; c.ry = 1;  break;
			case 5: c.rx = 1; c.ry = 0;   break;
			case 6: c.rx = -1; c.ry = -1; break;
			case 7: c.rx = 0; c.ry = -1;  break;
			case 8: c.rx = 1; c.ry = -1;  break;
			}

			m_game->m_dynamic_object_manager->add_dynamic_object_list(c.client_h, hb::shared::owner_class::PlayerIndirect, m_game->m_magic_config_list[c.type]->m_value_10, m_game->m_client_list[c.client_h]->m_map_index,
				c.dX, c.dY, m_game->m_magic_config_list[c.type]->m_last_time * 1000);

			m_game->m_combat_manager->analyze_criminal_action(c.client_h, c.dX, c.dY);

			for(int i = 1; i <= m_game->m_magic_config_list[c.type]->m_value_12; i++) {
				m_game->m_dynamic_object_manager->add_dynamic_object_list(c.client_h, hb::shared::owner_class::PlayerIndirect, m_game->m_magic_config_list[c.type]->m_value_10, m_game->m_client_list[c.client_h]->m_map_index,
					c.dX + i * c.rx, c.dY + i * c.ry, m_game->m_magic_config_list[c.type]->m_last_time * 1000);
				m_game->m_combat_manager->analyze_criminal_action(c.client_h, c.dX + i * c.rx, c.dY + i * c.ry);

				m_game->m_dynamic_object_manager->add_dynamic_object_list(c.client_h, hb::shared::owner_class::PlayerIndirect, m_game->m_magic_config_list[c.type]->m_value_10, m_game->m_client_list[c.client_h]->m_map_index,
					c.dX - i * c.rx, c.dY - i * c.ry, m_game->m_magic_config_list[c.type]->m_last_time * 1000);
				m_game->m_combat_manager->analyze_criminal_action(c.client_h, c.dX - i * c.rx, c.dY - i * c.ry);
			}
			break;

		case 2:
			bool flag = false;
			int cx, cy;
			for(int ix = c.dX - m_game->m_magic_config_list[c.type]->m_value_12; ix <= c.dX + m_game->m_magic_config_list[c.type]->m_value_12; ix++)
				for(int iy = c.dY - m_game->m_magic_config_list[c.type]->m_value_12; iy <= c.dY + m_game->m_magic_config_list[c.type]->m_value_12; iy++) {
					m_game->m_dynamic_object_manager->add_dynamic_object_list(c.client_h, hb::shared::owner_class::PlayerIndirect, m_game->m_magic_config_list[c.type]->m_value_10, m_game->m_client_list[c.client_h]->m_map_index,
						ix, iy, m_game->m_magic_config_list[c.type]->m_last_time * 1000, m_game->m_magic_config_list[c.type]->m_value_5);

					if (m_game->m_combat_manager->analyze_criminal_action(c.client_h, ix, iy, true)) {
						flag = true;
						cx = ix;
						cy = iy;
					}
				}
			if (flag) m_game->m_combat_manager->analyze_criminal_action(c.client_h, cx, cy);
			break;
		}
		break;

	case dynamic_object::IceStorm:
		m_game->m_dynamic_object_manager->add_dynamic_object_list(c.client_h, hb::shared::owner_class::PlayerIndirect, m_game->m_magic_config_list[c.type]->m_value_10, m_game->m_client_list[c.client_h]->m_map_index,
			c.dX, c.dY, m_game->m_magic_config_list[c.type]->m_last_time * 1000,
			m_game->m_client_list[c.client_h]->m_skill_mastery[4]);
		break;

	default:
		break;
	}
	return true;
}

/// <summary>Picks up the item lying on the empty target tile into the caster's inventory; the caster must belong to a side.</summary>
/// <tags>possession, item pickup</tags>
bool MagicManager::player_magic_possession(player_cast_context& c)
{
	{
		if (m_game->m_client_list[c.client_h]->m_side == 0) { player_magic_finish(c); return false; }

		m_game->m_map_list[m_game->m_client_list[c.client_h]->m_map_index]->get_owner(&c.owner_h, &c.owner_type, c.dX, c.dY);
		if (c.owner_h != 0) return true;

		CItem* remain = nullptr;
		c.item = m_game->m_map_list[m_game->m_client_list[c.client_h]->m_map_index]->get_item(c.dX, c.dY, &remain);
		if (c.item != 0) {
			if (m_game->m_item_manager->add_client_item_list(c.client_h, c.item, &c.erase_req)) {

				m_game->m_item_manager->item_log(ItemLogAction::get, c.client_h, (int)-1, c.item);

				c.ret = m_game->m_item_manager->send_item_notify_msg(c.client_h, Notify::ItemObtained, c.item, 0);
				if (c.erase_req == 1)
				{
					delete c.item;
					c.item = nullptr;
				}

				switch (c.ret) {
				case sock::Event::QueueFull:
				case sock::Event::SocketError:
				case sock::Event::CriticalError:
				case sock::Event::SocketClosed:
					m_game->delete_client(c.client_h, true, true);
					return false;
				}

				hb::server::entity_stream::send_ground_item_event(*m_game, CommonEvent::SetItem,
					m_game->m_client_list[c.client_h]->m_map_index, c.dX, c.dY, remain);
			}
			else
			{

				m_game->m_map_list[m_game->m_client_list[c.client_h]->m_map_index]->set_item(c.dX, c.dY, c.item);

				c.ret = m_game->m_item_manager->send_item_notify_msg(c.client_h, Notify::CannotCarryMoreItem, 0, 0);

				switch (c.ret) {
				case sock::Event::QueueFull:
				case sock::Event::SocketError:
				case sock::Event::CriticalError:
				case sock::Event::SocketClosed:
					m_game->delete_client(c.client_h, true, true);
					return false;
				}
			}
		}
	}
	return true;
}

/// <summary>Confuses players of the opposing side on the target tile or in the area around it, unless they resist, and schedules the end of the effect.</summary>
/// <tags>confusion, illusion</tags>
bool MagicManager::player_magic_confuse(player_cast_context& c)
{
	switch (m_game->m_magic_config_list[c.type]->m_value_4) {
	case 1: // confuse Language.
	case 2: // Confusion, Mass Confusion 	
		for(int iy = c.dY - m_game->m_magic_config_list[c.type]->m_value_3; iy <= c.dY + m_game->m_magic_config_list[c.type]->m_value_3; iy++)
			for(int ix = c.dX - m_game->m_magic_config_list[c.type]->m_value_2; ix <= c.dX + m_game->m_magic_config_list[c.type]->m_value_2; ix++) {
				m_game->m_map_list[m_game->m_client_list[c.client_h]->m_map_index]->get_owner(&c.owner_h, &c.owner_type, ix, iy);
				if (c.owner_type == hb::shared::owner_class::Player) {
					if (m_game->m_client_list[c.owner_h] == 0) { player_magic_finish(c); return false; }
					if ((m_game->m_combat_manager->check_resisting_magic_success(m_game->m_client_list[c.client_h]->m_dir, c.owner_h, c.owner_type, c.result) == false) && (m_game->m_client_list[c.client_h]->m_side != m_game->m_client_list[c.owner_h]->m_side)) {
						if (m_game->m_client_list[c.owner_h]->m_magic_effect_status[hb::shared::magic::Confuse] != 0) break; // Confuse  .
						m_game->m_client_list[c.owner_h]->m_magic_effect_status[hb::shared::magic::Confuse] = (char)m_game->m_magic_config_list[c.type]->m_value_4;

						m_game->m_delay_event_manager->register_delay_event(sdelay::Type::MagicRelease, hb::shared::magic::Confuse, c.time + (m_game->m_magic_config_list[c.type]->m_last_time * 1000),
							c.owner_h, c.owner_type, 0, 0, 0, m_game->m_magic_config_list[c.type]->m_value_4, 0, 0);

						m_game->send_notify_msg(0, c.owner_h, Notify::MagicEffectOn, hb::shared::magic::Confuse, m_game->m_magic_config_list[c.type]->m_value_4, 0, 0);
					}
				}
			}
		break;

	case 3: // Ilusion, Mass-Ilusion
		for(int iy = c.dY - m_game->m_magic_config_list[c.type]->m_value_3; iy <= c.dY + m_game->m_magic_config_list[c.type]->m_value_3; iy++)
			for(int ix = c.dX - m_game->m_magic_config_list[c.type]->m_value_2; ix <= c.dX + m_game->m_magic_config_list[c.type]->m_value_2; ix++) {
				m_game->m_map_list[m_game->m_client_list[c.client_h]->m_map_index]->get_owner(&c.owner_h, &c.owner_type, ix, iy);
				if (c.owner_type == hb::shared::owner_class::Player) {
					if (m_game->m_client_list[c.owner_h] == 0) { player_magic_finish(c); return false; }
					if ((m_game->m_combat_manager->check_resisting_magic_success(m_game->m_client_list[c.client_h]->m_dir, c.owner_h, c.owner_type, c.result) == false) && (m_game->m_client_list[c.client_h]->m_side != m_game->m_client_list[c.owner_h]->m_side)) {
						if (m_game->m_client_list[c.owner_h]->m_magic_effect_status[hb::shared::magic::Confuse] != 0) break; // Confuse  .
						m_game->m_client_list[c.owner_h]->m_magic_effect_status[hb::shared::magic::Confuse] = (char)m_game->m_magic_config_list[c.type]->m_value_4;

						switch (m_game->m_magic_config_list[c.type]->m_value_4) {
						case 3:
							m_game->m_status_effect_manager->set_illusion_flag(c.owner_h, hb::shared::owner_class::Player, true);
							break;
						}

						m_game->m_delay_event_manager->register_delay_event(sdelay::Type::MagicRelease, hb::shared::magic::Confuse, c.time + (m_game->m_magic_config_list[c.type]->m_last_time * 1000),
							c.owner_h, c.owner_type, 0, 0, 0, m_game->m_magic_config_list[c.type]->m_value_4, 0, 0);

						m_game->send_notify_msg(0, c.owner_h, Notify::MagicEffectOn, hb::shared::magic::Confuse, m_game->m_magic_config_list[c.type]->m_value_4, c.client_h, 0);
					}
				}
			}
		break;

	case 4: // Ilusion Movement
		if (m_game->m_client_list[c.client_h]->m_magic_effect_status[hb::shared::magic::Invisibility] != 0) break;
		for(int iy = c.dY - m_game->m_magic_config_list[c.type]->m_value_3; iy <= c.dY + m_game->m_magic_config_list[c.type]->m_value_3; iy++)
			for(int ix = c.dX - m_game->m_magic_config_list[c.type]->m_value_2; ix <= c.dX + m_game->m_magic_config_list[c.type]->m_value_2; ix++) {
				m_game->m_map_list[m_game->m_client_list[c.client_h]->m_map_index]->get_owner(&c.owner_h, &c.owner_type, ix, iy);
				if (c.owner_type == hb::shared::owner_class::Player) {
					if (m_game->m_client_list[c.owner_h] == 0) { player_magic_finish(c); return false; }
					if ((m_game->m_combat_manager->check_resisting_magic_success(m_game->m_client_list[c.client_h]->m_dir, c.owner_h, c.owner_type, c.result) == false) && (m_game->m_client_list[c.client_h]->m_side != m_game->m_client_list[c.owner_h]->m_side)) {
						if (m_game->m_client_list[c.owner_h]->m_magic_effect_status[hb::shared::magic::Confuse] != 0) break;
						m_game->m_client_list[c.owner_h]->m_magic_effect_status[hb::shared::magic::Confuse] = (char)m_game->m_magic_config_list[c.type]->m_value_4;
						switch (m_game->m_magic_config_list[c.type]->m_value_4) {
						case 4:
							m_game->m_status_effect_manager->set_illusion_movement_flag(c.owner_h, hb::shared::owner_class::Player, true);
							break;
						}

						m_game->m_delay_event_manager->register_delay_event(sdelay::Type::MagicRelease, hb::shared::magic::Confuse, c.time + (m_game->m_magic_config_list[c.type]->m_last_time * 1000),
							c.owner_h, c.owner_type, 0, 0, 0, m_game->m_magic_config_list[c.type]->m_value_4, 0, 0);

						m_game->send_notify_msg(0, c.owner_h, Notify::MagicEffectOn, hb::shared::magic::Confuse, m_game->m_magic_config_list[c.type]->m_value_4, c.client_h, 0);
					}
				}
			}
	}
	return true;
}

/// <summary>Poisons the player or NPC on the target tile unless it resists the magic or the poison; refused for GMs.</summary>
/// <tags>poison, criminal action</tags>
bool MagicManager::player_magic_poison(player_cast_context& c)
{
	m_game->m_map_list[m_game->m_client_list[c.client_h]->m_map_index]->get_owner(&c.owner_h, &c.owner_type, c.dX, c.dY);

	if (m_game->m_magic_config_list[c.type]->m_value_4 == 1) {
		switch (c.owner_type) {
		case hb::shared::owner_class::Player:
			if (m_game->m_client_list[c.owner_h] == 0) { player_magic_finish(c); return false; }
			if (m_game->m_client_list[c.owner_h]->m_is_gm_mode) { player_magic_finish(c); return false; }
			if (memcmp(m_game->m_client_list[c.client_h]->m_location, "NONE", 4) == 0) { player_magic_finish(c); return false; }

			m_game->m_combat_manager->analyze_criminal_action(c.client_h, c.dX, c.dY);

			if (m_game->m_combat_manager->check_resisting_magic_success(m_game->m_client_list[c.client_h]->m_dir, c.owner_h, c.owner_type, c.result) == false) {
				if (m_game->m_combat_manager->check_resisting_poison_success(c.owner_h, c.owner_type) == false) {
					m_game->m_client_list[c.owner_h]->m_is_poisoned = true;
					m_game->m_client_list[c.owner_h]->m_poison_level = m_game->m_magic_config_list[c.type]->m_value_5;
					m_game->m_client_list[c.owner_h]->m_poison_time = c.time;
					m_game->m_status_effect_manager->set_poison_flag(c.owner_h, c.owner_type, true);
					m_game->send_notify_msg(0, c.owner_h, Notify::MagicEffectOn, hb::shared::magic::Poison, m_game->m_magic_config_list[c.type]->m_value_5, 0, 0);

				}
			}
			break;

		case hb::shared::owner_class::Npc:
			if (m_game->m_npc_list[c.owner_h] == 0) { player_magic_finish(c); return false; }
			if (m_game->m_npc_list[c.owner_h]->m_hp > 0) { player_magic_finish(c); return false; }
			if (m_game->m_combat_manager->check_resisting_magic_success(m_game->m_client_list[c.client_h]->m_dir, c.owner_h, c.owner_type, c.result) == false) {
				if (m_game->m_combat_manager->check_resisting_poison_success(c.owner_h, c.owner_type) == false) {

				}
			}
			break;
		}
	}
	else if (m_game->m_magic_config_list[c.type]->m_value_4 == 0) {
		switch (c.owner_type) {
		case hb::shared::owner_class::Player:
			if (m_game->m_client_list[c.owner_h] == 0) { player_magic_finish(c); return false; }

			if (m_game->m_client_list[c.owner_h]->m_is_poisoned) {
				m_game->m_client_list[c.owner_h]->m_is_poisoned = false;
				m_game->m_status_effect_manager->set_poison_flag(c.owner_h, c.owner_type, false);
				m_game->send_notify_msg(0, c.owner_h, Notify::MagicEffectOff, hb::shared::magic::Poison, 0, 0, 0);
				m_game->send_notify_msg(0, c.owner_h, Notify::NoticeMsg, 0, 0, 0, "Poison has been cured.");
			}
			break;

		case hb::shared::owner_class::Npc:
			if (m_game->m_npc_list[c.owner_h] == 0) { player_magic_finish(c); return false; }
			break;
		}
	}
	return true;
}

/// <summary>Makes the player or NPC on the target tile berserk and schedules the end of the effect.</summary>
/// <tags>berserk, buff</tags>
bool MagicManager::player_magic_berserk(player_cast_context& c)
{
	switch (m_game->m_magic_config_list[c.type]->m_value_4) {
	case 1:
		m_game->m_map_list[m_game->m_client_list[c.client_h]->m_map_index]->get_owner(&c.owner_h, &c.owner_type, c.dX, c.dY);

		switch (c.owner_type) {
		case hb::shared::owner_class::Player:
			if (m_game->m_client_list[c.owner_h] == 0) { player_magic_finish(c); return false; }
			if (m_game->m_client_list[c.owner_h]->m_magic_effect_status[hb::shared::magic::Berserk] != 0) { player_magic_finish(c); return false; }
			m_game->m_client_list[c.owner_h]->m_magic_effect_status[hb::shared::magic::Berserk] = (char)m_game->m_magic_config_list[c.type]->m_value_4;
			m_game->m_status_effect_manager->set_berserk_flag(c.owner_h, c.owner_type, true);
			break;

		case hb::shared::owner_class::Npc:
			if (m_game->m_npc_list[c.owner_h] == 0) { player_magic_finish(c); return false; }
			if (m_game->m_npc_list[c.owner_h]->m_magic_effect_status[hb::shared::magic::Berserk] != 0) { player_magic_finish(c); return false; }
			if (m_game->m_npc_list[c.owner_h]->m_action_limit != 0) { player_magic_finish(c); return false; }
			if (m_game->m_client_list[c.client_h]->m_side != m_game->m_npc_list[c.owner_h]->m_side) { player_magic_finish(c); return false; }

			m_game->m_npc_list[c.owner_h]->m_magic_effect_status[hb::shared::magic::Berserk] = (char)m_game->m_magic_config_list[c.type]->m_value_4;
			m_game->m_status_effect_manager->set_berserk_flag(c.owner_h, c.owner_type, true);
			break;
		}

		m_game->m_delay_event_manager->register_delay_event(sdelay::Type::MagicRelease, hb::shared::magic::Berserk, c.time + (m_game->m_magic_config_list[c.type]->m_last_time * 1000),
			c.owner_h, c.owner_type, 0, 0, 0, m_game->m_magic_config_list[c.type]->m_value_4, 0, 0);

		if (c.owner_type == hb::shared::owner_class::Player)
			m_game->send_notify_msg(0, c.owner_h, Notify::MagicEffectOn, hb::shared::magic::Berserk, m_game->m_magic_config_list[c.type]->m_value_4, 0, 0);
		break;
	}
	return true;
}

/// <summary>Deals the spell's damage in the area around the target and wears down the armor life of every target that fails to resist the magic.</summary>
/// <tags>damage, armour break, area</tags>
void MagicManager::player_magic_damage_area_armor_break(player_cast_context& c)
{
	hb::logger::debug<log_channel::events>("ArmorBreak: caster={} target_area=({},{}) radius=({},{}) value10={}",
		c.client_h, c.dX, c.dY, m_game->m_magic_config_list[c.type]->m_value_2, m_game->m_magic_config_list[c.type]->m_value_3, m_game->m_magic_config_list[c.type]->m_value_10);
	for(int iy = c.dY - m_game->m_magic_config_list[c.type]->m_value_3; iy <= c.dY + m_game->m_magic_config_list[c.type]->m_value_3; iy++)
		for(int ix = c.dX - m_game->m_magic_config_list[c.type]->m_value_2; ix <= c.dX + m_game->m_magic_config_list[c.type]->m_value_2; ix++) {
			m_game->m_map_list[m_game->m_client_list[c.client_h]->m_map_index]->get_owner(&c.owner_h, &c.owner_type, ix, iy);
			if (m_game->m_combat_manager->check_resisting_magic_success(m_game->m_client_list[c.client_h]->m_dir, c.owner_h, c.owner_type, c.result) == false) {
				m_game->m_combat_manager->effect_damage_spot_damage_move(c.client_h, hb::shared::owner_class::Player, c.owner_h, c.owner_type, c.dX, c.dY, m_game->m_magic_config_list[c.type]->m_value_7, m_game->m_magic_config_list[c.type]->m_value_8, m_game->m_magic_config_list[c.type]->m_value_9 + c.whether_bonus, false, c.magic_attr);
				hb::logger::debug<log_channel::events>("ArmorBreak: calling armor_life_decrement on owner_h={} owner_type={}", c.owner_h, (int)c.owner_type);
				m_game->m_combat_manager->armor_life_decrement(c.client_h, c.owner_h, c.owner_type, m_game->m_magic_config_list[c.type]->m_value_10);
			}

			m_game->m_map_list[m_game->m_client_list[c.client_h]->m_map_index]->get_dead_owner(&c.owner_h, &c.owner_type, ix, iy);
			if ((c.owner_type == hb::shared::owner_class::Player) && (m_game->m_client_list[c.owner_h] != 0) &&
				(m_game->m_client_list[c.owner_h]->m_hp > 0)) {
				if (m_game->m_combat_manager->check_resisting_magic_success(m_game->m_client_list[c.client_h]->m_dir, c.owner_h, c.owner_type, c.result) == false) {
					m_game->m_combat_manager->effect_damage_spot_damage_move(c.client_h, hb::shared::owner_class::Player, c.owner_h, c.owner_type, c.dX, c.dY, m_game->m_magic_config_list[c.type]->m_value_7, m_game->m_magic_config_list[c.type]->m_value_8, m_game->m_magic_config_list[c.type]->m_value_9 + c.whether_bonus, false, c.magic_attr);
					m_game->m_combat_manager->armor_life_decrement(c.client_h, c.owner_h, c.owner_type, m_game->m_magic_config_list[c.type]->m_value_10);
				}
			}
		}
}

/// <summary>Revives the dead player on the target tile with half of their maximum HP.</summary>
/// <tags>resurrection, revive</tags>
/// <remarks>The caster can use it once per 10 minutes (special_ability_time is set to SpecialAbilityTimeSec / 2).</remarks>
bool MagicManager::player_magic_resurrection(player_cast_context& c)
{
	if (m_game->m_client_list[c.client_h]->m_special_ability_time != 0) { player_magic_finish(c); return false; }
	m_game->m_client_list[c.client_h]->m_special_ability_time = SpecialAbilityTimeSec / 2;
	m_game->m_map_list[m_game->m_client_list[c.client_h]->m_map_index]->get_dead_owner(&c.owner_h, &c.owner_type, c.dX, c.dY);
	switch (c.owner_type) {
	case hb::shared::owner_class::Player:
		if (m_game->m_client_list[c.owner_h] == 0) { player_magic_finish(c); return false; }
		if (m_game->m_client_list[c.owner_h]->m_is_killed == false) { player_magic_finish(c); return false; }
		if (hb::server::forced_logout::is_untouchable(*m_game, c.owner_h, c.owner_type)) { player_magic_finish(c); return false; }
		m_game->m_client_list[c.owner_h]->m_is_killed = false;
		m_game->m_client_list[c.owner_h]->m_skill_using_status[19] = false; // Pretend Corpse: death does not end it (HH-0507)
		health::set(*m_game, health::player(c.owner_h), hb::server::player_stats::get_max_hp(*m_game, c.owner_h) / 2, hp_cause::revive);
		m_game->send_notify_msg(0, c.owner_h, Notify::Hp, 0, 0, 0, 0);
		// Make Player stand up. (Currently, by a fake damage). 
		m_game->m_map_list[m_game->m_client_list[c.owner_h]->m_map_index]->clear_dead_owner(c.dX, c.dY);
		m_game->m_map_list[m_game->m_client_list[c.owner_h]->m_map_index]->set_owner(c.owner_h, hb::shared::owner_class::Player, c.dX, c.dY);
		hb::server::entity_stream::send_event_to_near_client_type_a(*m_game, c.owner_h, hb::shared::owner_class::Player, Type::Damage, 0, 0, 0);
		m_game->send_notify_msg(0, c.owner_h, Notify::Hp, 0, 0, 0, 0);
		break;
	case hb::shared::owner_class::Npc:
		{ player_magic_finish(c); return false; }
		break;
	}
	return true;
}

/// <summary>Damages every target in the area around the target tile, unless it resists the magic, and freezes players and NPCs that fail the ice resist roll.</summary>
/// <tags>ice, freeze, area</tags>
bool MagicManager::player_magic_ice(player_cast_context& c)
{
	for(int iy = c.dY - m_game->m_magic_config_list[c.type]->m_value_3; iy <= c.dY + m_game->m_magic_config_list[c.type]->m_value_3; iy++)
		for(int ix = c.dX - m_game->m_magic_config_list[c.type]->m_value_2; ix <= c.dX + m_game->m_magic_config_list[c.type]->m_value_2; ix++) {

			m_game->m_map_list[m_game->m_client_list[c.client_h]->m_map_index]->get_owner(&c.owner_h, &c.owner_type, ix, iy);
			if (m_game->m_combat_manager->check_resisting_magic_success(m_game->m_client_list[c.client_h]->m_dir, c.owner_h, c.owner_type, c.result) == false) {
				m_game->m_combat_manager->effect_damage_spot_damage_move(c.client_h, hb::shared::owner_class::Player, c.owner_h, c.owner_type, c.dX, c.dY, m_game->m_magic_config_list[c.type]->m_value_4, m_game->m_magic_config_list[c.type]->m_value_5, m_game->m_magic_config_list[c.type]->m_value_6 + c.whether_bonus, true, c.magic_attr);
				switch (c.owner_type) {
				case hb::shared::owner_class::Player:
					if (m_game->m_client_list[c.owner_h] == 0) { player_magic_finish(c); return false; }
					if (m_game->m_client_list[c.owner_h]->m_is_gm_mode) break;
					if ((m_game->m_client_list[c.owner_h]->m_hp > 0) && (m_game->m_combat_manager->check_resisting_ice_success(m_game->m_client_list[c.client_h]->m_dir, c.owner_h, c.owner_type, spell_ice_attack_ratio) == false)) {
						if (m_game->m_client_list[c.owner_h]->m_magic_effect_status[hb::shared::magic::Ice] == 0) {
							m_game->m_client_list[c.owner_h]->m_magic_effect_status[hb::shared::magic::Ice] = 1;
							m_game->m_status_effect_manager->set_ice_flag(c.owner_h, c.owner_type, true);
							m_game->m_delay_event_manager->register_delay_event(sdelay::Type::MagicRelease, hb::shared::magic::Ice, c.time + (m_game->m_magic_config_list[c.type]->m_value_10 * 1000),
								c.owner_h, c.owner_type, 0, 0, 0, 1, 0, 0);
							m_game->send_notify_msg(0, c.owner_h, Notify::MagicEffectOn, hb::shared::magic::Ice, 1, 0, 0);
						}
					}
					break;

				case hb::shared::owner_class::Npc:
					if (m_game->m_npc_list[c.owner_h] == 0) { player_magic_finish(c); return false; }
					if ((m_game->m_npc_list[c.owner_h]->m_hp > 0) && (m_game->m_combat_manager->check_resisting_ice_success(m_game->m_client_list[c.client_h]->m_dir, c.owner_h, c.owner_type, spell_ice_attack_ratio) == false)) {
						if (m_game->m_npc_list[c.owner_h]->m_magic_effect_status[hb::shared::magic::Ice] == 0) {
							m_game->m_npc_list[c.owner_h]->m_magic_effect_status[hb::shared::magic::Ice] = 1;
							m_game->m_status_effect_manager->set_ice_flag(c.owner_h, c.owner_type, true);
							m_game->m_delay_event_manager->register_delay_event(sdelay::Type::MagicRelease, hb::shared::magic::Ice, c.time + (m_game->m_magic_config_list[c.type]->m_value_10 * 1000),
								c.owner_h, c.owner_type, 0, 0, 0, 1, 0, 0);
						}
					}
					break;
				}

			}

			m_game->m_map_list[m_game->m_client_list[c.client_h]->m_map_index]->get_dead_owner(&c.owner_h, &c.owner_type, ix, iy);
			if ((c.owner_type == hb::shared::owner_class::Player) && (m_game->m_client_list[c.owner_h] != 0) &&
				(m_game->m_client_list[c.owner_h]->m_hp > 0)) {
				if (m_game->m_combat_manager->check_resisting_magic_success(m_game->m_client_list[c.client_h]->m_dir, c.owner_h, c.owner_type, c.result) == false) {

					m_game->m_combat_manager->effect_damage_spot(c.client_h, hb::shared::owner_class::Player, c.owner_h, c.owner_type, m_game->m_magic_config_list[c.type]->m_value_4, m_game->m_magic_config_list[c.type]->m_value_5, m_game->m_magic_config_list[c.type]->m_value_6 + c.whether_bonus, true, c.magic_attr);
					if ((m_game->m_client_list[c.owner_h]->m_hp > 0) && (m_game->m_combat_manager->check_resisting_ice_success(m_game->m_client_list[c.client_h]->m_dir, c.owner_h, c.owner_type, spell_ice_attack_ratio) == false)) {
						if (m_game->m_client_list[c.owner_h]->m_magic_effect_status[hb::shared::magic::Ice] == 0) {
							m_game->m_client_list[c.owner_h]->m_magic_effect_status[hb::shared::magic::Ice] = 1;
							m_game->m_status_effect_manager->set_ice_flag(c.owner_h, c.owner_type, true);
							m_game->m_delay_event_manager->register_delay_event(sdelay::Type::MagicRelease, hb::shared::magic::Ice, c.time + (m_game->m_magic_config_list[c.type]->m_value_10 * 1000),
								c.owner_h, c.owner_type, 0, 0, 0, 1, 0, 0);

							m_game->send_notify_msg(0, c.owner_h, Notify::MagicEffectOn, hb::shared::magic::Ice, 1, 0, 0);
						}
					}
				}
			}
		}
	return true;
}

/// <summary>Starts the resurrection wand's delayed cast: a dead player on the caster's side is offered the resurrection and the caster's special-ability timer starts.</summary>
/// <tags>resurrection, delayed spell, special ability</tags>
bool MagicManager::player_magic_delayed(player_cast_context& c)
{

	if (m_game->m_magic_config_list[c.type]->m_type == hb::shared::magic::Resurrection) {
		if (m_game->m_client_list[c.client_h] != 0 && m_game->m_client_list[c.client_h]->m_special_ability_time == 0 &&
			m_game->m_client_list[c.client_h]->m_is_special_ability_enabled == false) {
			m_game->m_map_list[m_game->m_client_list[c.client_h]->m_map_index]->get_dead_owner(&c.owner_h, &c.owner_type, c.dX, c.dY);
			if (c.owner_type == hb::shared::owner_class::Player && m_game->m_client_list[c.owner_h] != 0 &&
				!hb::server::forced_logout::is_untouchable(*m_game, c.owner_h, c.owner_type)) {
				// GM's can ressurect ne1, and players must be on same side to ressurect

				if (m_game->m_client_list[c.owner_h]->m_side != m_game->m_client_list[c.client_h]->m_side) {
					return false;
				}
				if (m_game->m_client_list[c.owner_h]->m_hp <= 0) {
					m_game->m_client_list[c.owner_h]->m_is_being_resurrected = true;
					m_game->m_client_list[c.owner_h]->m_resurrect_offer_time = GameClock::GetTimeMS();
					m_game->send_notify_msg(0, c.owner_h, Notify::ResurrectPlayer, 0, 0, 0, 0);
					m_game->m_client_list[c.client_h]->m_is_special_ability_enabled = true;
					m_game->m_client_list[c.client_h]->m_special_ability_start_time = c.time;
					m_game->m_client_list[c.client_h]->m_special_ability_last_sec = 0;
					m_game->m_client_list[c.client_h]->m_special_ability_time = m_game->m_magic_config_list[c.type]->m_delay_time;

					m_game->m_client_list[c.client_h]->m_appearance.effect_type = 4;
					m_game->send_notify_msg(0, c.client_h, Notify::SpecialAbilityStatus, 1, m_game->m_client_list[c.client_h]->m_special_ability_type, m_game->m_client_list[c.client_h]->m_special_ability_last_sec, 0);
					hb::server::entity_stream::send_event_to_near_client_type_a(*m_game, c.client_h, hb::shared::owner_class::Player, Type::NullAction, 0, 0, 0);
				}
			}
		}
	}
	return true;
}

bool MagicManager::request_study_magic_handler(int client_h, const char* name, bool is_purchase)
{
	char magic_name[31];
	uint64_t gold_count;
	int req_int, cost, ret;
	bool magic = true;

	if (m_game->m_client_list[client_h] == 0) return false;
	if (m_game->m_client_list[client_h]->m_is_init_complete == false) return false;

	std::memset(magic_name, 0, sizeof(magic_name));
	memcpy(magic_name, name, 30);

	ret = get_magic_number(magic_name, &req_int, &cost);
	if (ret == -1) {

	}
	else {
		if (is_purchase) {
			if (m_game->m_magic_config_list[ret]->m_gold_cost < 0) magic = false;
			gold_count = m_game->m_item_manager->get_item_count_by_id(client_h, hb::shared::item::ItemId::Gold);
			if (static_cast<uint64_t>(cost) > gold_count)  magic = false;
			// Bought spells are studied only in a wizard tower (a "wzdtwr" map, either town's), as in 2.20
			// (m_bIsOnTower, d-074). The magician who sells them stands only there. A refusal gets MagicStudyFail.
			if (m_game->m_client_list[client_h]->m_is_inside_wizard_tower == false) magic = false;
		}
		if (m_game->m_client_list[client_h]->m_magic_mastery[ret] != 0) return false;

		if ((req_int <= (m_game->m_client_list[client_h]->m_int + m_game->m_client_list[client_h]->m_angelic_int)) && (magic)) {

			if (is_purchase) m_game->m_item_manager->set_item_count_by_id(client_h, hb::shared::item::ItemId::Gold, gold_count - cost);

			hb::server::player_stats::calc_total_weight(*m_game, client_h);

			m_game->m_client_list[client_h]->m_magic_mastery[ret] = 1;

			{

				hb::net::PacketNotifyMagicStudySuccess pkt{};
				pkt.header.msg_id = MsgId::Notify;
				pkt.header.msg_type = Notify::MagicStudySuccess;
				pkt.magic_id = static_cast<uint8_t>(ret);
				hb::server::wire_text(magic_name).copy(pkt.magic_name, sizeof(pkt.magic_name)); // a 30-character name fills the field, with no terminator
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
			return true;
		}
		else {
			{

				hb::net::PacketNotifyMagicStudyFail pkt{};
				pkt.header.msg_id = MsgId::Notify;
				pkt.header.msg_type = Notify::MagicStudyFail;
				pkt.result = 1;
				pkt.magic_id = static_cast<uint8_t>(ret);
				hb::server::wire_text(magic_name).copy(pkt.magic_name, sizeof(pkt.magic_name)); // a 30-character name fills the field, with no terminator
				pkt.cost = static_cast<int32_t>(cost);
				pkt.req_int = static_cast<int32_t>(req_int);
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
	}
	return false;
}

int MagicManager::get_magic_number(char* magic_name, int* req_int, int* cost)
{
	
	char tmp_name[31];

	std::memset(tmp_name, 0, sizeof(tmp_name));
	strcpy(tmp_name, magic_name);

	for(int i = 0; i < hb::shared::limits::MaxMagicType; i++)
		if (m_game->m_magic_config_list[i] != 0) {
			if (memcmp(tmp_name, m_game->m_magic_config_list[i]->m_name, 30) == 0) {
				*req_int = (int)m_game->m_magic_config_list[i]->m_intelligence_limit;
				*cost = (int)m_game->m_magic_config_list[i]->m_gold_cost;

				return i;
			}
		}

	return -1;
}

int MagicManager::get_weather_magic_bonus_effect(short type, char wheather_status)
{
	int wheather_bonus;

	wheather_bonus = 0;
	switch (wheather_status) {
	case 0: break;
	case 1:
	case 2:
	case 3:
		switch (type) {
		case 10:
		case 37:
		case 43:
		case 51:
			wheather_bonus = 1;
			break;

		case 20:
		case 30:
			wheather_bonus = -1;
			break;
		}
		break;
	}
	return wheather_bonus;
}

void MagicManager::get_magic_ability_handler(int client_h)
{
	if (m_game->m_client_list[client_h] == 0) return;
	if (m_game->m_client_list[client_h]->m_skill_mastery[4] != 0) return;

	m_game->m_client_list[client_h]->m_skill_mastery[4] = 20;
	m_game->send_notify_msg(0, client_h, Notify::Skill, 4, m_game->m_client_list[client_h]->m_skill_mastery[4], 0, 0);
	m_game->m_skill_manager->check_total_skill_mastery_points(client_h, 4);
}

void MagicManager::reload_magic_configs()
{
	hb::server::db::content_source configDb = hb::server::db::open_world_content();
	if (!configDb)
	{
		hb::logger::log("Magic config reload failed: {} unavailable", hb::server::db::world_content_file());
		return;
	}

	for(int i = 0; i < hb::shared::limits::MaxMagicType; i++)
	{
		if (m_game->m_magic_config_list[i] != 0)
		{
			delete m_game->m_magic_config_list[i];
			m_game->m_magic_config_list[i] = 0;
		}
	}

	if (!load_magic_configs(configDb, m_game))
	{
		hb::logger::log("Magic config reload failed");
		return;
	}

	hb::server::config_distribution::compute_config_hashes(*m_game);
	hb::logger::log("Magic configs reloaded successfully");
}
