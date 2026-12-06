#include "map_data_compose.h"
#include "game.h"
#include "client.h"
#include "npc.h"
#include "map.h"
#include "entity_manager.h"
#include "combat_manager.h"
#include "entity_stream.h"
#include "object_id_range.h"
#include "wire_text.h"
#include "db/text_copy.h"
#include "packet/shared_packets.h"
#include <cstring>

using namespace hb::shared::net;
using namespace hb::server::net;
using namespace hb::server::config;
using namespace hb::shared::action;
using namespace hb::shared::direction;
using namespace hb::shared::item;

namespace hb::server::map_data_compose
{

/// <summary>Build a snapshot of a player's appearance with equipment item_id/display_id populated from their currently equipped items.</summary>
/// <tags>appearance, equipment</tags>
/// <remarks>Called at each broadcast point rather than stored, so it's always in sync with actual inventory.</remarks>
hb::shared::entity::PlayerAppearance build_broadcast_appearance(CGame& game, int client_h)
{
	auto* client = game.m_client_list[client_h];
	auto appr = client->m_appearance;  // copy cosmetic + old type fields

	// Helper: populate item_id + display_id for one equip slot. display_id comes from the item CONFIG template (m_item_config_list), not the player's inventory item instance (which has default -1). Writes through local copies to avoid packed struct ref/ptr issues on GCC.
	auto fill_slot = [&](EquipPos pos, int16_t& out_item_id, int16_t& out_display_id) {
		short slot_index = client->m_item_equipment_status[to_int(pos)];
		if (slot_index >= 0 && client->m_item_list[slot_index] != nullptr) {
			auto* item = client->m_item_list[slot_index];
			out_item_id = item->m_id_num;
			if (item->m_id_num > 0 && item->m_id_num < hb::server::config::MaxItemTypes
				&& game.m_item_config_list[item->m_id_num] != nullptr)
			{
				out_display_id = game.m_item_config_list[item->m_id_num]->m_display_id;
			}
		}
	};

	int16_t helm_id = appr.helm_item_id,     helm_disp = appr.helm_display_id;
	int16_t armor_id = appr.armor_item_id,   armor_disp = appr.armor_display_id;
	int16_t arm_id = appr.arm_item_id,       arm_disp = appr.arm_display_id;
	int16_t pants_id = appr.pants_item_id,   pants_disp = appr.pants_display_id;
	int16_t boots_id = appr.boots_item_id,   boots_disp = appr.boots_display_id;
	int16_t weapon_id = appr.weapon_item_id, weapon_disp = appr.weapon_display_id;
	int16_t shield_id = appr.shield_item_id, shield_disp = appr.shield_display_id;
	int16_t mantle_id = appr.mantle_item_id, mantle_disp = appr.mantle_display_id;

	fill_slot(EquipPos::Head,      helm_id,   helm_disp);
	fill_slot(EquipPos::Body,      armor_id,  armor_disp);
	fill_slot(EquipPos::FullBody,  armor_id,  armor_disp);
	fill_slot(EquipPos::Arms,      arm_id,    arm_disp);
	fill_slot(EquipPos::Leggings,     pants_id,  pants_disp);
	fill_slot(EquipPos::Boots,  boots_id,  boots_disp);
	fill_slot(EquipPos::RightHand, weapon_id, weapon_disp);
	fill_slot(EquipPos::TwoHand,   weapon_id, weapon_disp);
	fill_slot(EquipPos::LeftHand,  shield_id, shield_disp);
	fill_slot(EquipPos::Back,      mantle_id, mantle_disp);

	appr.helm_item_id = helm_id;       appr.helm_display_id = helm_disp;
	appr.armor_item_id = armor_id;     appr.armor_display_id = armor_disp;
	appr.arm_item_id = arm_id;         appr.arm_display_id = arm_disp;
	appr.pants_item_id = pants_id;     appr.pants_display_id = pants_disp;
	appr.boots_item_id = boots_id;     appr.boots_display_id = boots_disp;
	appr.weapon_item_id = weapon_id;   appr.weapon_display_id = weapon_disp;
	appr.shield_item_id = shield_id;   appr.shield_display_id = shield_disp;
	appr.mantle_item_id = mantle_id;   appr.mantle_display_id = mantle_disp;

	short pants_slot = client->m_item_equipment_status[to_int(EquipPos::Leggings)];
	if (pants_slot >= 0 && client->m_item_list[pants_slot] != nullptr)
		appr.is_skirt = (client->m_item_list[pants_slot]->m_is_skirt != 0);

	return appr;
}

// Move location tables auto-calculated from hb::shared::view::InitDataTilesX/Y. Each direction lists the (X,Y) tile offsets revealed when the player moves one step in that direction, terminated by -1.
struct move_loc_tables
{
	int x[9][hb::shared::view::MoveLocMaxEntries];
	int y[9][hb::shared::view::MoveLocMaxEntries];
};

constexpr move_loc_tables build_move_loc_tables()
{
	const int MAX_X = hb::shared::view::InitDataTilesX - 1;
	const int MAX_Y = hb::shared::view::InitDataTilesY - 1;

	move_loc_tables t{};

	auto put = [&t](int dir, int& idx, int x, int y) {
		t.x[dir][idx] = x;
		t.y[dir][idx] = y;
		idx++;
	};
	auto sentinel = [&t](int dir, int idx) {
		t.x[dir][idx] = -1;
		t.y[dir][idx] = -1;
	};

	int n;

	sentinel(0, 0);

	// Direction 1 (North): top row, sweep X 0..MAX_X, Y=0
	n = 0;
	for(int x = 0; x <= MAX_X; x++) put(1, n, x, 0);
	sentinel(1, n);

	// Direction 2 (NE): top row X 0..MAX_X at Y=0, then right column Y=1..MAX_Y at X=MAX_X
	n = 0;
	for(int x = 0; x <= MAX_X; x++) put(2, n, x, 0);
	for(int y = 1; y <= MAX_Y; y++) put(2, n, MAX_X, y);
	sentinel(2, n);

	// Direction 3 (East): right column, sweep Y 0..MAX_Y, X=MAX_X
	n = 0;
	for(int y = 0; y <= MAX_Y; y++) put(3, n, MAX_X, y);
	sentinel(3, n);

	// Direction 4 (SE): right column Y 0..MAX_Y at X=MAX_X, then bottom row X=MAX_X-1..0 at Y=MAX_Y
	n = 0;
	for(int y = 0; y <= MAX_Y; y++) put(4, n, MAX_X, y);
	for(int x = MAX_X - 1; x >= 0; x--) put(4, n, x, MAX_Y);
	sentinel(4, n);

	// Direction 5 (South): bottom row, sweep X 0..MAX_X, Y=MAX_Y
	n = 0;
	for(int x = 0; x <= MAX_X; x++) put(5, n, x, MAX_Y);
	sentinel(5, n);

	// Direction 6 (SW): left column Y 0..MAX_Y at X=0, then bottom row X=1..MAX_X at Y=MAX_Y
	n = 0;
	for(int y = 0; y <= MAX_Y; y++) put(6, n, 0, y);
	for(int x = 1; x <= MAX_X; x++) put(6, n, x, MAX_Y);
	sentinel(6, n);

	// Direction 7 (West): left column, sweep Y 0..MAX_Y, X=0
	n = 0;
	for(int y = 0; y <= MAX_Y; y++) put(7, n, 0, y);
	sentinel(7, n);

	// Direction 8 (NW): top row X 0..MAX_X at Y=0, then left column Y=1..MAX_Y at X=0
	n = 0;
	for(int x = 0; x <= MAX_X; x++) put(8, n, x, 0);
	for(int y = 1; y <= MAX_Y; y++) put(8, n, 0, y);
	sentinel(8, n);

	return t;
}

constexpr move_loc_tables move_loc = build_move_loc_tables();

void fill_player_map_object(CGame& game, hb::net::PacketMapDataObjectPlayer& obj, short owner_h, int viewer_h)
{
	auto* client = game.m_client_list[owner_h];
	obj.base.object_id = static_cast<uint16_t>(owner_h);
	obj.type = client->m_type;
	obj.dir = static_cast<uint8_t>(client->m_dir);
	obj.appearance = build_broadcast_appearance(game, owner_h);
	obj.status = client->m_status;
	obj.status.pk = (client->m_player_kill_count != 0) ? 1 : 0;
	obj.status.citizen = (client->m_side != 0) ? 1 : 0;
	obj.status.aresden = (client->m_side == 1) ? 1 : 0;
	obj.status.hunter = client->m_is_player_civil ? 1 : 0;
	obj.status.relationship = game.m_combat_manager->get_player_relationship(owner_h, viewer_h);
	hb::server::db::copy_text(obj.name, hb::server::wire_text(client->m_char_name));
}

void fill_npc_map_object(CGame& game, hb::net::PacketMapDataObjectNpc& obj, short owner_h, int viewer_h)
{
	auto* npc = game.m_npc_list[owner_h];
	obj.base.object_id = static_cast<uint16_t>(owner_h + hb::shared::object_id::NpcMin);
	obj.config_id = npc->m_npc_config_id;
	obj.dir = static_cast<uint8_t>(npc->m_dir);
	obj.appearance = npc->m_appearance;
	obj.status = npc->m_status;
	obj.status.relationship = game.m_entity_manager->get_npc_relationship(owner_h, viewer_h);
	// Not text: the 5 bytes of the NPC's internal name fill the field with no terminator, so it is copied byte for byte
	std::memcpy(obj.name, npc->m_name, sizeof(obj.name));
}

int compose_init_map_data(CGame& game, short sX, short sY, int client_h, char* data, bool records_known)
{
	int size, tile_exists;
	class CTile* tile;
	unsigned char ucHeader;
	char* cp;

	if (game.m_client_list[client_h] == 0) return 0;

	// Init data replaces everything the client held (its init() wipes the window), so its known set starts again
	// from what this writes (HH-0248)
	if (records_known)
		game.m_client_list[client_h]->m_known_entities.clear();

	cp = data + sizeof(hb::net::PacketMapDataHeader);
	size = sizeof(hb::net::PacketMapDataHeader);
	tile_exists = 0;

	const CMap& init_map = *game.m_map_list[game.m_client_list[client_h]->m_map_index];

	for(int iy = 0; iy < hb::shared::view::InitDataTilesY; iy++)
		for(int ix = 0; ix < hb::shared::view::InitDataTilesX; ix++) {

			if (((sX + ix) == 100) && ((sY + iy) == 100))
				sX = sX;

			// A cell outside the map has no tile to read: it writes no entry, as for an empty cell (HH-0394)
			if (((sX + ix) < 0) || ((sX + ix) >= init_map.m_size_x) || ((sY + iy) < 0) || ((sY + iy) >= init_map.m_size_y))
				continue;

			tile = (class CTile*)(game.m_map_list[game.m_client_list[client_h]->m_map_index]->m_tile + (sX + ix) + (sY + iy) * game.m_map_list[game.m_client_list[client_h]->m_map_index]->m_size_x);

			if ((tile->m_owner != 0) || (tile->m_dead_owner != 0) ||
				(tile->m_item[0] != 0) || (tile->m_dynamic_object_type != 0)) {
				ucHeader = 0;
				if (tile->m_owner != 0) {
					if (tile->m_owner_class == hb::shared::owner_class::Player) {
						if (game.m_client_list[tile->m_owner] != 0) {
							if (!hb::server::entity_stream::hidden_from(*game.m_client_list[tile->m_owner], tile->m_owner, *game.m_client_list[client_h], client_h))
								ucHeader = ucHeader | 0x01;
						}
						else {
							tile->m_owner = 0;
						}
					}

					if (tile->m_owner_class == hb::shared::owner_class::Npc) {
						if (game.m_npc_list[tile->m_owner] != 0) ucHeader = ucHeader | 0x01;
						else tile->m_owner = 0;
					}
				}
				if (tile->m_dead_owner != 0) {
					if (tile->m_dead_owner_class == hb::shared::owner_class::Player) {
						if (game.m_client_list[tile->m_dead_owner] != 0) {
							if (!hb::server::entity_stream::hidden_from(*game.m_client_list[tile->m_dead_owner], tile->m_dead_owner, *game.m_client_list[client_h], client_h))
								ucHeader = ucHeader | 0x02;
						}
						else tile->m_dead_owner = 0;
					}
					if (tile->m_dead_owner_class == hb::shared::owner_class::Npc) {
						if (game.m_npc_list[tile->m_dead_owner] != 0) ucHeader = ucHeader | 0x02;
						else tile->m_dead_owner = 0;
					}
				}
				if (tile->m_item[0] != 0)				ucHeader = ucHeader | 0x04;
				if (tile->m_dynamic_object_type != 0)    ucHeader = ucHeader | 0x08;

				// A tile that holds only a player hidden from this client writes no entry: its x, y would name his tile
				if (ucHeader == 0) continue;
				tile_exists++;

				hb::net::PacketMapDataEntryHeader entryHeader{};
				entryHeader.x = static_cast<int16_t>(ix);
				entryHeader.y = static_cast<int16_t>(iy);
				entryHeader.flags = ucHeader;
				std::memcpy(cp, &entryHeader, sizeof(entryHeader));
				cp += sizeof(entryHeader);
				size += sizeof(entryHeader);

				if ((ucHeader & 0x01) != 0) {
					if (records_known)
						hb::server::entity_stream::mark_known(*game.m_client_list[client_h], client_h, {tile->m_owner, tile->m_owner_class});
					switch (tile->m_owner_class) {
					case hb::shared::owner_class::Player:
					{
						hb::net::PacketMapDataObjectPlayer obj{};
						fill_player_map_object(game, obj, tile->m_owner, client_h);
						if (game.m_client_list[tile->m_owner]->m_is_admin_invisible) {
							obj.status.invisibility = true;
							obj.status.gm_mode = true;
						}
						std::memcpy(cp, &obj, sizeof(obj));
						cp += sizeof(obj);
						size += sizeof(obj);
						break;
					}
					case hb::shared::owner_class::Npc:
					{
						hb::net::PacketMapDataObjectNpc obj{};
						fill_npc_map_object(game, obj, tile->m_owner, client_h);
						std::memcpy(cp, &obj, sizeof(obj));
						cp += sizeof(obj);
						size += sizeof(obj);
						break;
					}
					}
				}

				if ((ucHeader & 0x02) != 0) {
					if (records_known)
						hb::server::entity_stream::mark_known(*game.m_client_list[client_h], client_h, {tile->m_dead_owner, tile->m_dead_owner_class});
					switch (tile->m_dead_owner_class) {
					case hb::shared::owner_class::Player:
					{
						hb::net::PacketMapDataObjectPlayer obj{};
						fill_player_map_object(game, obj, tile->m_dead_owner, client_h);
						if (game.m_client_list[tile->m_dead_owner]->m_is_admin_invisible) {
							obj.status.invisibility = true;
							obj.status.gm_mode = true;
						}
						std::memcpy(cp, &obj, sizeof(obj));
						cp += sizeof(obj);
						size += sizeof(obj);
						break;
					}
					case hb::shared::owner_class::Npc:
					{
						hb::net::PacketMapDataObjectNpc obj{};
						fill_npc_map_object(game, obj, tile->m_dead_owner, client_h);
						std::memcpy(cp, &obj, sizeof(obj));
						cp += sizeof(obj);
						size += sizeof(obj);
						break;
					}
					}
				}

				if (tile->m_item[0] != 0) {
					hb::net::PacketMapDataItem itemObj{};
					itemObj.item_id = tile->m_item[0]->m_id_num;
					itemObj.color = tile->m_item[0]->m_instance.item_color;
					tile->m_item[0]->copy_attributes_to(itemObj);
					itemObj.count = CItem::count_to_v2(tile->m_item[0]->m_instance.count);
					std::memcpy(cp, &itemObj, sizeof(itemObj));
					cp += sizeof(itemObj);
					size += sizeof(itemObj);
				}

				if (tile->m_dynamic_object_type != 0) {
					hb::net::PacketMapDataDynamicObject dynObj{};
					dynObj.object_id = tile->m_dynamic_object_id;
					dynObj.type = tile->m_dynamic_object_type;
					std::memcpy(cp, &dynObj, sizeof(dynObj));
					cp += sizeof(dynObj);
					size += sizeof(dynObj);
				}
			} // Big if
		} // while(1)

	hb::net::PacketMapDataHeader header{};
	header.total = static_cast<int16_t>(tile_exists);
	std::memcpy(data, &header, sizeof(header));
	return size;
}

int compose_move_map_data(CGame& game, short sX, short sY, int client_h, direction dir, char* data)
{
	int ix, iy, size, tile_exists, index;
	class CTile* tile;
	unsigned char ucHeader;
	char* cp;

	if (game.m_client_list[client_h] == 0) return 0;

	cp = data + sizeof(hb::net::PacketMapDataHeader);
	size = sizeof(hb::net::PacketMapDataHeader);
	tile_exists = 0;

	index = 0;

	const CMap& move_map = *game.m_map_list[game.m_client_list[client_h]->m_map_index];

	while (1) {
		ix = move_loc.x[dir][index];
		iy = move_loc.y[dir][index];
		if ((ix == -1) || (iy == -1)) break;

		index++;

		// A cell outside the map has no tile to read: it writes no entry, as for an empty cell (HH-0394)
		if (((sX + ix) < 0) || ((sX + ix) >= move_map.m_size_x) || ((sY + iy) < 0) || ((sY + iy) >= move_map.m_size_y))
			continue;

		tile = (class CTile*)(game.m_map_list[game.m_client_list[client_h]->m_map_index]->m_tile + (sX + ix) + (sY + iy) * game.m_map_list[game.m_client_list[client_h]->m_map_index]->m_size_x);

		if ((tile->m_owner != 0) || (tile->m_dead_owner != 0) ||
			(tile->m_item[0] != 0) || (tile->m_dynamic_object_type != 0)) {

			ucHeader = 0;
			if (tile->m_owner != 0) {
				if (tile->m_owner_class == hb::shared::owner_class::Player) {
					if (game.m_client_list[tile->m_owner] != 0) {
						if (!hb::server::entity_stream::hidden_from(*game.m_client_list[tile->m_owner], tile->m_owner, *game.m_client_list[client_h], client_h))
							ucHeader = ucHeader | 0x01;
					}
					else tile->m_owner = 0;
				}
				if (tile->m_owner_class == hb::shared::owner_class::Npc) {
					if (game.m_npc_list[tile->m_owner] != 0) ucHeader = ucHeader | 0x01;
					else tile->m_owner = 0;
				}
			}
			if (tile->m_dead_owner != 0) {
				if (tile->m_dead_owner_class == hb::shared::owner_class::Player) {
					if (game.m_client_list[tile->m_dead_owner] != 0) {
						if (!hb::server::entity_stream::hidden_from(*game.m_client_list[tile->m_dead_owner], tile->m_dead_owner, *game.m_client_list[client_h], client_h))
							ucHeader = ucHeader | 0x02;
					}
					else tile->m_dead_owner = 0;
				}
				if (tile->m_dead_owner_class == hb::shared::owner_class::Npc) {
					if (game.m_npc_list[tile->m_dead_owner] != 0) ucHeader = ucHeader | 0x02;
					else tile->m_dead_owner = 0;
				}
			}
			if (tile->m_item[0] != 0)				ucHeader = ucHeader | 0x04;
			if (tile->m_dynamic_object_type != 0)    ucHeader = ucHeader | 0x08;

			// A tile that holds only a player hidden from this client writes no entry: its x, y would name his tile
			if (ucHeader == 0) continue;
			tile_exists++;

			hb::net::PacketMapDataEntryHeader entryHeader{};
			entryHeader.x = static_cast<int16_t>(ix);
			entryHeader.y = static_cast<int16_t>(iy);
			entryHeader.flags = ucHeader;
			std::memcpy(cp, &entryHeader, sizeof(entryHeader));
			cp += sizeof(entryHeader);
			size += sizeof(entryHeader);

			if ((ucHeader & 0x01) != 0) {
				hb::server::entity_stream::mark_known(*game.m_client_list[client_h], client_h, {tile->m_owner, tile->m_owner_class});
				switch (tile->m_owner_class) {
				case hb::shared::owner_class::Player:
				{
					hb::net::PacketMapDataObjectPlayer obj{};
					fill_player_map_object(game, obj, tile->m_owner, client_h);
					if (game.m_client_list[client_h]->m_side != game.m_client_list[tile->m_owner]->m_side && client_h != tile->m_owner) {
						obj.status.poisoned = false;
						obj.status.illusion = false;
					}
					if (game.m_client_list[tile->m_owner]->m_is_admin_invisible) {
						obj.status.invisibility = true;
						obj.status.gm_mode = true;
					}
					std::memcpy(cp, &obj, sizeof(obj));
					cp += sizeof(obj);
					size += sizeof(obj);
					break;
				}
				case hb::shared::owner_class::Npc:
				{
					hb::net::PacketMapDataObjectNpc obj{};
					fill_npc_map_object(game, obj, tile->m_owner, client_h);
					std::memcpy(cp, &obj, sizeof(obj));
					cp += sizeof(obj);
					size += sizeof(obj);
					break;
				}
				}
			}

			if ((ucHeader & 0x02) != 0) {
				hb::server::entity_stream::mark_known(*game.m_client_list[client_h], client_h, {tile->m_dead_owner, tile->m_dead_owner_class});
				switch (tile->m_dead_owner_class) {
				case hb::shared::owner_class::Player:
				{
					hb::net::PacketMapDataObjectPlayer obj{};
					fill_player_map_object(game, obj, tile->m_dead_owner, client_h);
					if (game.m_client_list[client_h]->m_side != game.m_client_list[tile->m_dead_owner]->m_side && client_h != tile->m_dead_owner) {
						obj.status.poisoned = false;
						obj.status.illusion = false;
					}
					if (game.m_client_list[tile->m_dead_owner]->m_is_admin_invisible) {
						obj.status.invisibility = true;
						obj.status.gm_mode = true;
					}
					std::memcpy(cp, &obj, sizeof(obj));
					cp += sizeof(obj);
					size += sizeof(obj);
					break;
				}
				case hb::shared::owner_class::Npc:
				{
					hb::net::PacketMapDataObjectNpc obj{};
					fill_npc_map_object(game, obj, tile->m_dead_owner, client_h);
					std::memcpy(cp, &obj, sizeof(obj));
					cp += sizeof(obj);
					size += sizeof(obj);
					break;
				}
				}
			}

			if (tile->m_item[0] != 0) {
				hb::net::PacketMapDataItem itemObj{};
				itemObj.item_id = tile->m_item[0]->m_id_num;
				itemObj.color = tile->m_item[0]->m_instance.item_color;
				itemObj.custom_made = tile->m_item[0]->m_instance.custom_made ? 1 : 0;
				itemObj.prefix_type = static_cast<uint8_t>(tile->m_item[0]->m_instance.prefix_type);
				itemObj.prefix_value = tile->m_item[0]->m_instance.prefix_value;
				itemObj.secondary_type = static_cast<uint8_t>(tile->m_item[0]->m_instance.secondary_type);
				itemObj.secondary_value = tile->m_item[0]->m_instance.secondary_value;
				itemObj.enchant_bonus = tile->m_item[0]->m_instance.enchant_bonus;
				itemObj.count = CItem::count_to_v2(tile->m_item[0]->m_instance.count);
				std::memcpy(cp, &itemObj, sizeof(itemObj));
				cp += sizeof(itemObj);
				size += sizeof(itemObj);
			}

			if (tile->m_dynamic_object_type != 0) {
				hb::net::PacketMapDataDynamicObject dynObj{};
				dynObj.object_id = tile->m_dynamic_object_id;
				dynObj.type = tile->m_dynamic_object_type;
				std::memcpy(cp, &dynObj, sizeof(dynObj));
				cp += sizeof(dynObj);
				size += sizeof(dynObj);
			}

		} //(tile->m_owner != 0)
	} // end While(1)

	hb::net::PacketMapDataHeader header{};
	header.total = static_cast<int16_t>(tile_exists);
	std::memcpy(data, &header, sizeof(header));
	return size;
}

} // namespace hb::server::map_data_compose
