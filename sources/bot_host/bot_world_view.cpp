// bot_world_view.cpp: the bot's picture of who and what stands where. Notes: bot_world_view.h.

#include "bot_world_view.h"
#include "entity/dynamic_object_id.h"
#include "net_messages.h"
#include "object_id_range.h"
#include "packet/shared_packets.h"
#include <cstdlib>
#include <vector>

namespace hb::bot_host
{

namespace net = hb::shared::net;

constexpr int view_radius_x = 13;   // the server's interest radius (entity_stream.h, x +-12, y +-9) plus a tile
constexpr int view_radius_y = 10;

/// <summary>Whether a dynamic object of this type sets the server's temporary move block (dynamic_object_manager.cpp).</summary>
static bool dynamic_object_blocks(int type)
{
	namespace dyn = hb::shared::dynamic_object;
	return type == dyn::Mineral1 || type == dyn::Mineral2 || type == dyn::AresdenFlag1 || type == dyn::ElvineFlag1;
}

void world_view::reset(std::uint16_t own_id)
{
	m_own_id = own_id;
	m_entities.clear();
	m_occupied.clear();
	m_dynamic.clear();
	m_blocked_until.clear();
}

void world_view::place(std::uint16_t id, tile_pos tile)
{
	if (id == m_own_id) return;
	remove(id);
	m_entities[id] = tile;
	++m_occupied[key(tile.x, tile.y)];
}

void world_view::remove(std::uint16_t id)
{
	const auto found = m_entities.find(id);
	if (found == m_entities.end()) return;
	const auto occupied = m_occupied.find(key(found->second.x, found->second.y));
	if (occupied != m_occupied.end() && --occupied->second <= 0) m_occupied.erase(occupied);
	m_entities.erase(found);
}

bool world_view::apply_map_block(tile_pos origin, const char* data, std::size_t size)
{
	std::size_t used = 0;
	const auto take = [&]<typename part_type>(const part_type*& out) -> bool
	{
		out = hb::net::PacketCast<part_type>(data + used, size - used);
		if (!out) return false;
		used += sizeof(part_type);
		return true;
	};
	// An owner entry: the player or NPC struct, chosen by the id as the client does (network_messages_map.cpp read_map_data)
	const auto take_owner = [&](std::uint16_t& id) -> bool
	{
		const auto* base = hb::net::PacketCast<hb::net::PacketMapDataObjectBase>(data + used, size - used);
		if (!base) return false;
		id = base->object_id;
		if (hb::shared::object_id::is_player_id(id))
		{
			const hb::net::PacketMapDataObjectPlayer* player = nullptr;
			return take(player);
		}
		const hb::net::PacketMapDataObjectNpc* npc = nullptr;
		return take(npc);
	};

	const hb::net::PacketMapDataHeader* header = nullptr;
	if (!take(header)) return false;
	for (int i = 0; i < header->total; ++i)
	{
		const hb::net::PacketMapDataEntryHeader* entry = nullptr;
		if (!take(entry)) return false;
		const tile_pos tile{origin.x + entry->x, origin.y + entry->y};
		std::uint16_t id = 0;
		if ((entry->flags & 0x01) != 0)
		{
			if (!take_owner(id)) return false;
			place(id, tile);
		}
		if ((entry->flags & 0x02) != 0 && !take_owner(id)) return false;   // a corpse does not block
		if ((entry->flags & 0x04) != 0)
		{
			const hb::net::PacketMapDataItem* item = nullptr;
			if (!take(item)) return false;
		}
		if ((entry->flags & 0x08) != 0)
		{
			const hb::net::PacketMapDataDynamicObject* dynamic = nullptr;
			if (!take(dynamic)) return false;
			if (dynamic_object_blocks(dynamic->type)) m_dynamic[key(tile.x, tile.y)] = dynamic->object_id;
		}
	}
	return true;
}

void world_view::apply_entity_updates(const char* data, std::size_t size)
{
	if (hb::net::decode_entity_updates(data, size, m_entries) != hb::net::entity_updates_refusal::none) return;
	for (const auto& entry : m_entries)
	{
		switch (entry.op)
		{
		case hb::net::entity_op::stop:
		case hb::net::entity_op::move:
		case hb::net::entity_op::run:
		case hb::net::entity_op::get_item:
		case hb::net::entity_op::state:
		case hb::net::entity_op::appear:
		case hb::net::entity_op::damage_move:
		case hb::net::entity_op::attack_move:
			place(entry.object_id, {entry.pos.x, entry.pos.y});
			break;
		case hb::net::entity_op::dying:   // the body stays as a corpse, which does not block
		case hb::net::entity_op::leave:
			remove(entry.object_id);
			break;
		default:
			break;   // attack, magic, damage: no tile change
		}
	}
}

void world_view::apply_dynamic_object(const char* data, std::size_t size)
{
	const auto* event = hb::net::PacketCast<hb::net::PacketEventDynamicObject>(data, size);
	if (!event) return;
	const std::uint32_t tile = key(event->x, event->y);
	if (event->header.msg_type == net::MsgType::Confirm)
	{
		if (dynamic_object_blocks(event->type)) m_dynamic[tile] = event->object_id;
	}
	else if (event->header.msg_type == net::MsgType::Reject)
	{
		m_dynamic.erase(tile);
	}
}

void world_view::block_until(tile_pos tile, bot_time until_ms)
{
	const auto [found, added] = m_blocked_until.try_emplace(key(tile.x, tile.y), until_ms);
	if (!added && found->second) found->second = until_ms;   // a block for the whole visit stays one
}

void world_view::block_for_map(tile_pos tile)
{
	m_blocked_until[key(tile.x, tile.y)] = std::nullopt;
}

std::vector<tile_pos> world_view::player_tiles() const
{
	constexpr std::uint16_t first_npc_id = 10000;   // the server numbers NPC objects from 10000 (research HH-0654)
	std::vector<tile_pos> tiles;
	for (const auto& [id, tile] : m_entities)
	{
		if (id < first_npc_id && id != m_own_id) tiles.push_back(tile);
	}
	return tiles;
}

void world_view::prune(tile_pos self, bot_time now)
{
	std::vector<std::uint16_t> gone;
	for (const auto& [id, tile] : m_entities)
	{
		if (std::abs(tile.x - self.x) > view_radius_x || std::abs(tile.y - self.y) > view_radius_y) gone.push_back(id);
	}
	for (const std::uint16_t id : gone) remove(id);
	std::erase_if(m_blocked_until, [now](const auto& entry)
	{
		return entry.second && now >= *entry.second;
	});
}

bool world_view::blocked(int x, int y, bot_time now) const
{
	const std::uint32_t tile = key(x, y);
	if (m_occupied.contains(tile) || m_dynamic.contains(tile)) return true;
	const auto found = m_blocked_until.find(tile);
	return found != m_blocked_until.end() && (!found->second || now < *found->second);
}

} // namespace hb::bot_host
