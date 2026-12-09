// bot_world_view.cpp: the bot's picture of who and what stands where. Notes: bot_world_view.h.

#include "bot_world_view.h"
#include "bot_game_data.h"
#include "bot_wire.h"
#include "entity/dynamic_object_id.h"
#include "game/action/action_result.h"
#include "net_messages.h"
#include "object_id_range.h"
#include "packet/shared_packets.h"
#include <algorithm>
#include <cstdlib>
#include <utility>
#include <vector>

namespace hb::bot_host
{

namespace net = hb::shared::net;

constexpr int view_radius_x = world_view::interest_x + 1;   // the server's interest radius plus a tile
constexpr int view_radius_y = world_view::interest_y + 1;

/// <summary>Whether a dynamic object of this type sets the server's temporary move block (dynamic_object_manager.cpp).</summary>
static bool dynamic_object_blocks(int type)
{
	namespace dyn = hb::shared::dynamic_object;
	return type == dyn::Mineral1 || type == dyn::Mineral2 || type == dyn::AresdenFlag1 || type == dyn::ElvineFlag1;
}

static bool outside_view(tile_pos tile, tile_pos self)
{
	return std::abs(tile.x - self.x) > view_radius_x || std::abs(tile.y - self.y) > view_radius_y;
}

bool seen_entity::is_player() const
{
	return hb::shared::object_id::is_player_id(id);
}

void damage_ring::add(bot_time at_ms, int damage)
{
	marks[next] = {at_ms, damage};
	next = static_cast<std::uint8_t>((next + 1) % kept);
}

int damage_ring::damage_since(bot_time since_ms) const
{
	int total = 0;
	for (const mark& entry : marks)
	{
		if (entry.damage > 0 && entry.at_ms >= since_ms) total += entry.damage;
	}
	return total;
}

int damage_ring::hits_since(bot_time since_ms) const
{
	return static_cast<int>(std::count_if(marks.begin(), marks.end(), [since_ms](const mark& entry)
	{
		return entry.damage > 0 && entry.at_ms >= since_ms;
	}));
}

void world_view::note_step(seen_entity& npc, tile_pos from, tile_pos to, tile_pos self, bot_time now)
{
	constexpr int max_run = 100;
	const auto steps = [self](tile_pos tile) { return std::max(std::abs(tile.x - self.x), std::abs(tile.y - self.y)); };
	const int before = steps(from);
	const int after = steps(to);
	if (after < before)
	{
		npc.closing_steps = std::min(npc.closing_steps + 1, max_run);
		npc.closing_ms = now;
	}
	else if (after > before)
	{
		npc.closing_steps = 0;
	}
}

void world_view::reset(std::uint16_t own_id, tile_pos self)
{
	m_own_id = own_id;
	m_self = self;
	m_entities.clear();
	m_occupied.clear();
	m_dynamic.clear();
	m_blocked_until.clear();
	m_ground.clear();
	m_deaths.clear();
}

void world_view::place(std::uint16_t id, tile_pos tile, bot_time now, int config_id)
{
	if (id == m_own_id) return;
	auto [found, added] = m_entities.try_emplace(id);
	seen_entity& entity = found->second;
	if (!added)
	{
		if (entity.tile != tile)
		{
			if (hb::shared::object_id::is_player_id(id)) entity.active_ms = now;
			else note_step(entity, entity.tile, tile, m_self, now);
		}
		const auto occupied = m_occupied.find(key(entity.tile.x, entity.tile.y));
		if (occupied != m_occupied.end() && --occupied->second <= 0) m_occupied.erase(occupied);
	}
	else
	{
		// Alive again: the server reused the object id of an NPC that died (entity_manager.cpp), so that death is another monster's
		std::erase_if(m_deaths, [id](const seen_death& death) { return death.id == id; });
		const auto lives = m_lives.find(id);
		entity.life = lives != m_lives.end() ? lives->second : 0;
	}
	entity.id = id;
	entity.tile = tile;
	if (config_id >= 0) entity.config_id = config_id;
	++m_occupied[key(tile.x, tile.y)];
}

void world_view::remove(std::uint16_t id)
{
	const auto found = m_entities.find(id);
	if (found == m_entities.end()) return;
	const auto occupied = m_occupied.find(key(found->second.tile.x, found->second.tile.y));
	if (occupied != m_occupied.end() && --occupied->second <= 0) m_occupied.erase(occupied);
	m_entities.erase(found);
}

bool world_view::apply_map_block(tile_pos origin, const char* data, std::size_t size)
{
	const bot_time now = now_ms();
	std::size_t used = 0;
	const auto take = [&]<typename part_type>(const part_type*& out) -> bool
	{
		out = hb::net::PacketCast<part_type>(data + used, size - used);
		if (!out) return false;
		used += sizeof(part_type);
		return true;
	};
	// An owner entry: the player or NPC struct, chosen by the id as the client does (network_messages_map.cpp read_map_data)
	const hb::net::PacketMapDataObjectPlayer* player = nullptr;   // the last owner's struct when it was a player (its name, HH-0670)
	const auto take_owner = [&](std::uint16_t& id, int& config_id) -> bool
	{
		const auto* base = hb::net::PacketCast<hb::net::PacketMapDataObjectBase>(data + used, size - used);
		if (!base) return false;
		id = base->object_id;
		config_id = -1;
		player = nullptr;
		if (hb::shared::object_id::is_player_id(id)) return take(player);
		const hb::net::PacketMapDataObjectNpc* npc = nullptr;
		if (!take(npc)) return false;
		config_id = npc->config_id;
		return true;
	};

	const hb::net::PacketMapDataHeader* header = nullptr;
	if (!take(header)) return false;
	for (int i = 0; i < header->total; ++i)
	{
		const hb::net::PacketMapDataEntryHeader* entry = nullptr;
		if (!take(entry)) return false;
		const tile_pos tile{origin.x + entry->x, origin.y + entry->y};
		std::uint16_t id = 0;
		int config_id = -1;
		if ((entry->flags & 0x01) != 0)
		{
			if (!take_owner(id, config_id)) return false;
			place(id, tile, now, config_id);
			if (player) name_player(id, read_fixed(player->name), player->appearance, player->status);
		}
		if ((entry->flags & 0x02) != 0 && !take_owner(id, config_id)) return false;   // a corpse does not block
		if ((entry->flags & 0x04) != 0)
		{
			const hb::net::PacketMapDataItem* item = nullptr;
			if (!take(item)) return false;
			// Only the top item shows: a stack the bot watched form keeps its history while its top still matches
			std::vector<ground_item>& stack = m_ground[key(tile.x, tile.y)];
			if (stack.empty() || stack.back().item_id != item->item_id) stack = {{item->item_id, item->count, now, 0}};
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
	const bot_time now = now_ms();
	prune_deaths(now);
	for (const auto& entry : m_entries)
	{
		if (entry.object_id == m_own_id)
		{
			apply_own_entry(entry);
			continue;
		}
		apply_entry(entry, now);
	}
}

void world_view::apply_own_entry(const hb::net::entity_entry& entry)
{
	// The owner hears its own state (after a combat-mode toggle), damage, death and appear (entity_stream.cpp owner_receives)
	if (entry.has_body && entry.kind == hb::shared::entity_kind::player) m_own_war_mode = entry.player_body.appearance.is_walking;
	// A cast that failed its roll comes back as a damage event on the caster marked magic_failed (magic_manager.cpp; HH-0668)
	const bool damage = entry.op == hb::net::entity_op::damage || entry.op == hb::net::entity_op::damage_move;
	if (damage && entry.damage.flags == hb::shared::action::damage_flag::magic_failed) ++m_own_fizzles;
}

void world_view::apply_entry(const hb::net::entity_entry& entry, bot_time now)
{
	const tile_pos pos{entry.pos.x, entry.pos.y};
	const int config_id = entry.has_body && entry.kind == hb::shared::entity_kind::creature ? entry.creature_body.config_id : -1;
	const bool dead_body = entry.has_body
		&& (entry.kind == hb::shared::entity_kind::creature ? entry.creature_body.dead != 0 : entry.player_body.dead != 0);
	switch (entry.op)
	{
	case hb::net::entity_op::stop:
	case hb::net::entity_op::move:
	case hb::net::entity_op::run:
	case hb::net::entity_op::get_item:
	case hb::net::entity_op::state:
	case hb::net::entity_op::appear:
		if (dead_body)
		{
			++m_lives[entry.object_id];   // a corpse coming into view: dead (it may have died out of sight), and it cannot be fought
			remove(entry.object_id);
			break;
		}
		place(entry.object_id, pos, now, config_id);
		note_heading(entry);
		if (entry.has_body && entry.kind == hb::shared::entity_kind::player)
		{
			name_player(entry.object_id, read_fixed(entry.player_body.name), entry.player_body.appearance, entry.player_body.status);
		}
		break;
	case hb::net::entity_op::damage_move:
		place(entry.object_id, pos, now);
		on_damage(entry, now);
		break;
	case hb::net::entity_op::damage:
		on_damage(entry, now);
		break;
	case hb::net::entity_op::attack_move:
		place(entry.object_id, pos, now);
		on_attack(entry, now);
		break;
	case hb::net::entity_op::attack:
		on_attack(entry, now);
		break;
	case hb::net::entity_op::dying:   // the body stays as a corpse, which does not block
		note_death(entry.object_id, pos, now);
		++m_lives[entry.object_id];
		remove(entry.object_id);
		break;
	case hb::net::entity_op::leave:
		remove(entry.object_id);
		break;
	case hb::net::entity_op::magic:
		// No tile change and no target on the wire: a player's cast is only stamped (HH-0672)
		if (const auto found = m_entities.find(entry.object_id); found != m_entities.end() && found->second.is_player())
		{
			found->second.cast_ms = now;
			found->second.active_ms = now;
		}
		break;
	default:
		break;
	}
}

void world_view::note_heading(const hb::net::entity_entry& entry)
{
	// A move's or run's dir is the step it took (entity_manager.cpp sets m_dir to the step before it moves); every other op carries the
	// facing only, which a standing monster keeps: a stop clears it, the rest leave it
	const bool step = entry.op == hb::net::entity_op::move || entry.op == hb::net::entity_op::run;
	if (!step && entry.op != hb::net::entity_op::stop) return;
	const auto found = m_entities.find(entry.object_id);
	if (found == m_entities.end()) return;
	found->second.dir = step && entry.dir >= 1 && entry.dir <= hb::net::entity_meta::max_dir ? entry.dir : 0;
}

void world_view::on_damage(const hb::net::entity_entry& entry, bot_time now)
{
	const auto found = m_entities.find(entry.object_id);
	if (found == m_entities.end()) return;
	found->second.damaged_ms = now;
	++found->second.hits_taken;
	if (entry.damage.flags != hb::shared::action::damage_flag::none) return;
	seen_entity& target = found->second;
	const int damage = std::max(entry.damage.damage, 0);
	target.damage_taken += damage;
	target.recent_damage.add(now, damage);
}

void world_view::on_attack(const hb::net::entity_entry& entry, bot_time now)
{
	const seen_entity* attacker = find(entry.object_id);
	if (!attacker) return;
	const tile_pos target{attacker->tile.x + entry.attack.target_dx, attacker->tile.y + entry.attack.target_dy};
	if (attacker->is_player())
	{
		m_entities[entry.object_id].active_ms = now;
		note_player_attack(entry.object_id, target, now);
	}
	else note_npc_attack(entry.object_id, target, now);
}

void world_view::note_player_attack(std::uint16_t attacker, tile_pos target, bot_time now)
{
	if (target == m_self)
	{
		if (const auto found = m_entities.find(attacker); found != m_entities.end()) found->second.hit_me_ms = now;
		return;   // the bot itself is never in m_entities: nothing else stands on its tile
	}
	for (auto& [id, entity] : m_entities)
	{
		if (id != attacker && !entity.is_player() && entity.tile == target) note_player_sign(entity, attacker, now);
	}
}

void world_view::note_npc_attack(std::uint16_t npc, tile_pos target, bot_time now)
{
	const auto found = m_entities.find(npc);
	if (found == m_entities.end()) return;
	found->second.swung_ms = now;
	found->second.swung_at = target;
	if (target == m_self) found->second.hit_me_ms = now;
	for (const auto& [id, entity] : m_entities)
	{
		// The bot itself is never in m_entities: a swing at its own tile is no sign
		if (entity.is_player() && entity.tile == target)
		{
			note_player_sign(found->second, id, now);
			return;
		}
	}
}

void world_view::note_player_sign(seen_entity& npc, std::uint16_t player, bot_time now)
{
	if (!npc.player_last_ms || now - *npc.player_last_ms >= sign_run_gap_ms)
	{
		npc.player_since_ms = now;
		npc.player_id = player;
	}
	npc.player_last_ms = now;
}

void world_view::prune_deaths(bot_time now)
{
	while (!m_deaths.empty() && now - m_deaths.front().at_ms > death_memory_ms) m_deaths.pop_front();
}

void world_view::note_death(std::uint16_t id, tile_pos tile, bot_time now)
{
	const auto found = m_entities.find(id);
	const int config_id = found != m_entities.end() ? found->second.config_id : -1;
	m_deaths.push_back({id, tile, config_id, now});

	// The drop came first when the NPC stood elsewhere in this view (a move in the same server batch as the death): claim the
	// unclaimed drops of the last moments on the death tile
	if (hb::shared::object_id::is_player_id(id)) return;
	const auto stack = m_ground.find(key(tile.x, tile.y));
	if (stack == m_ground.end()) return;
	for (ground_item& item : stack->second)
	{
		if (item.dropped && item.source_npc == 0 && now - item.seen_ms <= drop_match_ms) item.source_npc = id;
	}
}

std::uint16_t world_view::drop_source(tile_pos tile, bot_time now) const
{
	for (const auto& [id, entity] : m_entities)
	{
		if (!entity.is_player() && entity.tile == tile) return id;
	}
	for (auto death = m_deaths.rbegin(); death != m_deaths.rend() && now - death->at_ms <= drop_match_ms; ++death)
	{
		if (death->tile == tile && !hb::shared::object_id::is_player_id(death->id)) return death->id;
	}
	return 0;
}

void world_view::apply_ground_item_event(const char* data, std::size_t size)
{
	const auto* event = hb::net::PacketCast<hb::net::PacketEventGroundItem>(data, size);
	if (!event) return;
	const tile_pos tile{event->x, event->y};
	const bot_time now = now_ms();
	switch (event->header.msg_type)
	{
	case net::CommonEvent::ItemDrop:
	{
		std::vector<ground_item>& stack = m_ground[key(tile.x, tile.y)];
		stack.push_back({event->item_id, event->count, now, drop_source(tile, now), true});
		if (stack.size() > max_tile_items) stack.erase(stack.begin());   // the server's tile holds 12; the bottom is the one lost
		break;
	}
	case net::CommonEvent::SetItem:
	{
		// The top was taken; the event names what is on top now (item_id 0: nothing)
		const auto found = m_ground.find(key(tile.x, tile.y));
		if (found != m_ground.end() && !found->second.empty()) found->second.pop_back();
		if (event->item_id == 0)
		{
			if (found != m_ground.end()) m_ground.erase(found);
			break;
		}
		std::vector<ground_item>& stack = m_ground[key(tile.x, tile.y)];
		if (stack.empty() || stack.back().item_id != event->item_id) stack = {{event->item_id, event->count, now, 0}};
		break;
	}
	default:
		break;
	}
}

cast_attribution world_view::apply_common_event(const char* data, std::size_t size, const game_data& game, int cast_radius,
	bot_time episode_gap_ms)
{
	const auto* header = hb::net::PacketCast<hb::net::PacketHeader>(data, size);
	if (!header) return {};
	if (header->msg_type != net::CommonEvent::Magic)
	{
		apply_ground_item_event(data, size);
		return {};
	}
	const auto* event = hb::net::PacketCast<hb::net::PacketEventMagicEffect>(data, size);
	if (!event) return {};
	return on_npc_cast({{event->x, event->y}, {event->dest_x, event->dest_y}, event->effect_type, event->caster_type}, game, cast_radius,
		episode_gap_ms, now_ms());
}

cast_attribution world_view::on_npc_cast(const cast_event& cast, const game_data& game, int cast_radius, bot_time episode_gap_ms, bot_time now)
{
	constexpr int first_spell_effect = 100;   // a magic id + 100; below it the scan visual (10), no spell
	const auto steps = [](tile_pos a, tile_pos b) { return std::max(std::abs(a.x - b.x), std::abs(a.y - b.y)); };
	const cast_attribution not_at_me{cast_seen::not_at_me, cast};
	if (cast.effect_type < first_spell_effect || cast.target == cast.caster || steps(cast.target, m_self) > cast_radius) return not_at_me;
	if (cast.caster == m_self) return not_at_me;   // its own cast (the bot is never in m_entities)
	// Aimed a tile off at someone standing there (a guard's spell on a monster beside the bot): that one's, not the bot's
	if (cast.target != m_self && m_occupied.contains(key(cast.target.x, cast.target.y))) return not_at_me;
	// The caster: a player on its tile casts it; else the NPC of its type nearest the tile, at most a step off
	seen_entity* caster = nullptr;
	int caster_steps = 2;
	bool tied = false;
	bool player_near = false;   // a player a step off may be the caster a batch behind: only an NPC on the tile itself is sure then
	for (auto& [id, entity] : m_entities)
	{
		const int off = steps(entity.tile, cast.caster);
		if (off > 1) continue;
		if (entity.is_player())
		{
			if (off == 0) return {cast_seen::by_player, cast, id};
			player_near = true;
			continue;
		}
		const npc_info* info = entity.config_id >= 0 ? game.npc(entity.config_id) : nullptr;
		if (info && info->type != cast.caster_type) continue;
		if (off < caster_steps)
		{
			caster = &entity;
			caster_steps = off;
			tied = false;
		}
		else if (off == caster_steps)
		{
			tied = true;
		}
	}
	if (!caster) return {cast_seen::no_caster, cast};
	// A player's owner type (1-6) is shared by some NPC configs (85-96): only an NPC on the tile itself is sure then
	constexpr int last_player_type = 6;
	const bool player_type = cast.caster_type >= 1 && cast.caster_type <= last_player_type;
	if (tied || (caster_steps > 0 && (player_near || player_type))) return {cast_seen::ambiguous, cast};
	const bool fresh = !caster->hit_me_ms || now - *caster->hit_me_ms > episode_gap_ms;
	caster->hit_me_ms = now;
	caster->swung_ms = now;
	caster->swung_at = cast.target;
	return {cast_seen::attributed, cast, caster->id, fresh};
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
	std::vector<tile_pos> tiles;
	for (const auto& [id, entity] : m_entities)
	{
		if (entity.is_player()) tiles.push_back(entity.tile);
	}
	return tiles;
}

void world_view::name_player(std::uint16_t id, std::string_view name, const hb::shared::entity::PlayerAppearance& appearance,
	const hb::shared::entity::PlayerStatus& status)
{
	const auto found = m_entities.find(id);
	if (found == m_entities.end()) return;
	seen_entity& player = found->second;
	if (!name.empty()) player.name = name;
	player.combat_mode = appearance.is_walking;
	// The server refuses a party ask across sides (party_manager.cpp, reason 3); it sets these from m_side (entity_stream.cpp)
	player.side = !status.citizen ? "none" : status.aresden ? "aresden" : "elvine";
	player.pk = status.pk;
	player.hunter = status.hunter;
	player.untouchable = status.gm_mode || status.slate_invincible;
	// Read one by one: the struct is packed (map_data_compose.cpp fills these at every broadcast)
	player.gear = {appearance.helm_item_id, appearance.armor_item_id, appearance.arm_item_id, appearance.pants_item_id, appearance.boots_item_id,
		appearance.weapon_item_id, appearance.shield_item_id, appearance.mantle_item_id};
}

std::vector<const seen_entity*> world_view::players() const
{
	std::vector<const seen_entity*> list;
	for (const auto& [id, entity] : m_entities)
	{
		if (entity.is_player()) list.push_back(&entity);
	}
	return list;
}

std::vector<const seen_entity*> world_view::npcs() const
{
	std::vector<const seen_entity*> list;
	for (const auto& [id, entity] : m_entities)
	{
		if (!entity.is_player()) list.push_back(&entity);
	}
	return list;
}

const seen_entity* world_view::find(std::uint16_t id) const
{
	const auto found = m_entities.find(id);
	return found != m_entities.end() ? &found->second : nullptr;
}

const seen_death* world_view::death_of(std::uint16_t id) const
{
	const auto found = std::find_if(m_deaths.rbegin(), m_deaths.rend(), [id](const seen_death& death) { return death.id == id; });
	return found != m_deaths.rend() ? &*found : nullptr;
}

const std::vector<ground_item>* world_view::items_at(tile_pos tile) const
{
	const auto found = m_ground.find(key(tile.x, tile.y));
	return found != m_ground.end() && !found->second.empty() ? &found->second : nullptr;
}

std::vector<tile_pos> world_view::item_tiles() const
{
	std::vector<tile_pos> tiles;
	tiles.reserve(m_ground.size());
	for (const auto& [tile_key, stack] : m_ground)
	{
		if (!stack.empty()) tiles.push_back(tile_of(tile_key));
	}
	return tiles;
}

std::optional<bool> world_view::take_own_war_mode()
{
	return std::exchange(m_own_war_mode, std::nullopt);
}

void world_view::prune(tile_pos self, bot_time now)
{
	m_self = self;
	std::vector<std::uint16_t> gone;
	for (const auto& [id, entity] : m_entities)
	{
		if (outside_view(entity.tile, self)) gone.push_back(id);
	}
	for (const std::uint16_t id : gone) remove(id);
	std::erase_if(m_ground, [self](const auto& entry) { return outside_view(tile_of(entry.first), self); });
	prune_deaths(now);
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
