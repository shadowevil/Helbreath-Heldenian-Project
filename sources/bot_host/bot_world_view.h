// bot_world_view.h: what one bot knows of the moving parts of its map: players, NPCs (with their config ids and who fought them),
// deaths, ground items, blocking dynamic objects and tiles the server refused.

#pragma once

#include "bot_clock.h"
#include "bot_map.h"
#include "packet/packet_entity.h"
#include <array>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace hb::bot_host
{

class game_data;

/// <summary>What a spell shown on the bot's map came to (HH-0703, world_view::on_npc_cast).</summary>
/// <tags>world view, magic, attacker</tags>
namespace cast_seen
{
enum type : std::uint8_t
{
	not_at_me,    // it landed farther than the cast radius from the bot, or on the caster's own tile, or was no spell (the scan visual)
	by_player,    // a player stands on the caster's tile: the player's cast path (cast_ms and an HP fall) judges it, never as a monster's hit
	attributed,   // one NPC on or next to the caster's tile, of the caster's type, now hits the bot
	no_caster,    // it landed on the bot and no NPC of the caster's type stands there
	ambiguous,    // two NPCs as near the caster's tile both fit: neither is stamped
};
}

/// <summary>A spell's EventCommon Magic as the bot reads it: the caster's tile, the target tile, the effect (a magic id + 100) and the
/// caster's owner type (an npc_configs type for a monster).</summary>
/// <tags>world view, magic</tags>
struct cast_event
{
	tile_pos caster;
	tile_pos target;
	int effect_type = 0;
	int caster_type = 0;
};

/// <summary>The outcome of on_npc_cast: what it came to, the cast itself, and for an attributed cast its NPC and whether this cast starts
/// its hits (no hit on the bot from it within the episode gap before).</summary>
/// <tags>world view, magic, attacker</tags>
struct cast_attribution
{
	cast_seen::type kind = cast_seen::not_at_me;
	cast_event cast;
	std::uint16_t caster_id = 0;
	bool fresh = false;
};

/// <summary>The last kept damage entries, oldest overwritten (HH-0672: a seen player's; HH-0702: the bot's own intake). Fixed size, so
/// a push allocates nothing.</summary>
/// <tags>world view, damage, ring buffer</tags>
struct damage_ring
{
	struct mark
	{
		bot_time at_ms = 0;
		int damage = 0;
	};
	static constexpr std::size_t kept = 16;
	std::array<mark, kept> marks{};
	std::uint8_t next = 0;

	/// <summary>Keeps one entry, over the oldest when full.</summary>
	void add(bot_time at_ms, int damage);
	/// <summary>The damage of the kept entries at or after since_ms.</summary>
	int damage_since(bot_time since_ms) const;
	/// <summary>How many kept entries with damage came at or after since_ms.</summary>
	int hits_since(bot_time since_ms) const;
};

/// <summary>A living player or NPC in view.</summary>
/// <tags>world view, entities</tags>
struct seen_entity
{
	std::uint16_t id = 0;
	tile_pos tile;
	int config_id = -1;                          // an NPC's npc_configs id once a body named it; -1 for players and unknown NPCs
	// Signs a player (another bot included) fights it: their swing at its tile, or its swing at theirs. A run of signs less than
	// courtesy_ms apart (bot_planner.h) keeps its start: who struck first
	std::optional<bot_time> player_since_ms;
	std::optional<bot_time> player_last_ms;
	std::uint16_t player_id = 0;                 // the player of the run's first sign
	std::optional<bot_time> damaged_ms;          // when it last took damage, from anyone
	std::optional<bot_time> swung_ms;            // an NPC's last swing, and the tile it swung at (the bot's own: it is under attack)
	tile_pos swung_at;
	std::optional<bot_time> hit_me_ms;           // an NPC's or a player's (HH-0672) last swing at the bot's own tile then, from any range
	                                             // (HH-0693: a war unit shoots from 3 tiles); stamped at the swing, so the bot's later steps
	                                             // do not lose it; an NPC's spell on the bot too (HH-0703, on_npc_cast)
	std::optional<bot_time> cast_ms;             // a player's last spell (HH-0672): a magic entry names no target, so an HP fall with a
	                                             // hostile caster in view is read as its hit
	std::optional<bot_time> active_ms;           // a player's last step, swing or spell (HH-0767): an idle one is no contestant for prey
	int hits_taken = 0;                          // damage entries seen on it while in view
	int damage_taken = 0;                        // the damage those entries carried (0 for an absorbed hit or an immune target)
	damage_ring recent_damage;                   // the last damage entries (HH-0672): a player heals, so its HP reads from recent damage only
	std::uint32_t life = 0;                      // deaths seen of its object id before it came: a reused id is another monster
	// An NPC's moves towards the bot (HH-0686): steps in a row that brought it nearer, and the last of them. A step away resets the run
	int closing_steps = 0;
	std::optional<bot_time> closing_ms;
	std::uint8_t dir = 0;                        // the direction of its last move or run entry (1..8, hb::shared::direction; HH-0788); 0
	                                             // unknown or standing (a stop entry): the threat memory then reads the tile delta
	// A player's name and combat mode (HH-0670), from the map block's player struct and every entity body; empty until one came
	std::string name;
	bool combat_mode = false;                    // appearance.is_walking: the server refuses a party ask or a trade with such a player
	std::string_view side = "none";              // "aresden", "elvine" or "none" (status citizen and aresden, as bot_character::side names it)
	// A player's PvP standing (HH-0672), from the same status: a criminal (PK count above 0), a Civilian (2.20 hunter mode, d-170), and
	// a GM or a slate-invincible player the server never lets anyone hit
	bool pk = false;
	bool hunter = false;
	bool untouchable = false;
	std::array<std::int16_t, 8> gear{};          // the worn item ids the body shows (helm, armour, arms, pants, boots, weapon, shield, mantle)

	bool is_player() const;
	/// <summary>The damage of the kept entries at or after since_ms.</summary>
	int damage_since(bot_time since_ms) const { return recent_damage.damage_since(since_ms); }
};

/// <summary>A death seen in view: who died where, and when the bot heard of it.</summary>
/// <tags>world view, death, kill</tags>
struct seen_death
{
	std::uint16_t id = 0;
	tile_pos tile;
	int config_id = -1;
	bot_time at_ms = 0;
};

/// <summary>One item on a ground tile, as far as the bot knows it.</summary>
/// <tags>world view, ground item, loot</tags>
/// <remarks>source_npc names the NPC whose death dropped it: the living NPC on the tile when the ItemDrop came (the server sends the
/// drop at once and the dying entry with the next entity batch, so the drop usually comes first), else an NPC that died on the tile
/// up to drop_match_ms before or after. 0 when the item came from a map block, a player's drop, or anything else.</remarks>
struct ground_item
{
	int item_id = 0;
	int count = 0;
	bot_time seen_ms = 0;
	std::uint16_t source_npc = 0;
	bool dropped = false;          // came by an ItemDrop event the bot saw (never a map block's or a SetItem's top)
};

/// <summary>The tiles a bot must not plan through beyond the terrain, the NPCs it may hunt and the items on the ground, as learnt from
/// the server's map data, entity updates and ground item events.</summary>
/// <tags>world view, entities, blockers, ground items</tags>
/// <remarks>What blocks a step on the server (map.cpp get_moveable): a tile owner (any living player or NPC), and a temporary
/// move block, which only the dynamic objects Mineral1, Mineral2, AresdenFlag1 and ElvineFlag1 set (dynamic_object_manager.cpp).
/// Corpses, items and other dynamic objects do not. Invisible players are not seen, so a blocked_entity refusal adds a short-lived
/// block on its tile instead.
/// Ground items: a server tile holds a stack of up to 12 (map.cpp set_item, the newest on top) and GetItem takes the top; nothing on
/// the server records who may pick an item up (verified HH-0664), so the bot keeps each tile's stack as it saw it form: ItemDrop
/// pushes, SetItem (after any pickup) names the new top, item_id 0 for an empty tile. A map block only shows a tile's top item.
/// Entity updates carry no attacker id: a player's attack entry names its target tile (relative to the attacker), which marks the
/// NPC there as fought by a player; an NPC's attack entry on another player's tile marks the NPC too. The server reuses NPC object
/// ids (entity_manager.cpp), so an id seen alive again forgets its death.</remarks>
class world_view
{
public:
	static constexpr bot_time drop_match_ms = 2000;
	static constexpr bot_time death_memory_ms = 30000;
	static constexpr bot_time sign_run_gap_ms = 5000;   // player signs this far apart start a new run (bot_planner courtesy_ms)
	static constexpr std::size_t max_tile_items = 12;   // a server tile's stack (tile.h m_item)
	static constexpr int interest_x = 12;               // the server's interest round the bot (entity_stream.h in_interest: x +-12, y +-9)
	static constexpr int interest_y = 9;

	/// <summary>An NPC's step from one tile to another, measured against the bot's tile self: nearer adds to its closing run (and stamps
	/// it now), farther ends the run, the same distance leaves it (HH-0686).</summary>
	static void note_step(seen_entity& npc, tile_pos from, tile_pos to, tile_pos self, bot_time now);

	/// <summary>The bot's own object id.</summary>
	std::uint16_t own_id() const { return m_own_id; }
	/// <summary>Its own casts that failed their roll (a magic_failed damage event on itself), over the session (HH-0668).</summary>
	int own_fizzles() const { return m_own_fizzles; }

	/// <summary>Forgets everything: a new map (init data). own_id is the bot's own object id, never a blocker; self its tile.</summary>
	void reset(std::uint16_t own_id, tile_pos self);

	/// <summary>The bot's tile when the navigator moves it without a prune (a refused step puts it where the server has it).</summary>
	void set_self(tile_pos self) { m_self = self; }
	/// <summary>The bot's tile as the view has it.</summary>
	tile_pos self() const { return m_self; }

	/// <summary>Applies a map-data block (init data or a MoveConfirm's new edge); entries are relative to origin. False when it does not parse whole.</summary>
	bool apply_map_block(tile_pos origin, const char* data, std::size_t size);

	/// <summary>Applies an EntityUpdates message (header included); a frame that does not decode is ignored whole.</summary>
	void apply_entity_updates(const char* data, std::size_t size);

	/// <summary>Applies a DynamicObject event: Confirm adds, Reject removes.</summary>
	void apply_dynamic_object(const char* data, std::size_t size);

	/// <summary>Applies an EventCommon ItemDrop or SetItem (PacketEventGroundItem); other EventCommon types are ignored.</summary>
	void apply_ground_item_event(const char* data, std::size_t size);

	/// <summary>Applies an EventCommon by its type: ItemDrop and SetItem to the ground items, Magic to on_npc_cast (HH-0703); others are
	/// ignored. game names the monsters' types; cast_radius and episode_gap_ms as on_npc_cast reads them.</summary>
	cast_attribution apply_common_event(const char* data, std::size_t size, const game_data& game, int cast_radius, bot_time episode_gap_ms);

	/// <summary>A spell shown from a caster's tile to a target tile (HH-0703: a monster's spell leaves no attack entry on the bot's tile
	/// when it casts from range, so its hits read as from nobody). A spell (effect 100 or more) that lands within cast_radius tiles of
	/// the bot, not on the caster's own tile, stamps the NPC that cast it as hitting the bot (hit_me_ms; swung_ms at the target tile). One
	/// aimed at another tile with someone standing on it is theirs (a guard's spell on a monster beside the bot).
	/// The caster: a player on the caster's tile makes it a player's cast, which is left alone (the player's cast_ms and an HP fall judge
	/// it; a heal or buff on the bot is no hit). Else the NPC of the caster's type (unknown config ids fit any) on that tile, else next to
	/// it, as the event comes at once and moves come batched; two that fit as near stamp neither, nor does one a step off with a player a
	/// step off too (the player may be the caster, a batch behind), nor one a step off for a player's owner type (1-6, which NPC configs
	/// 85-96 share).</summary>
	cast_attribution on_npc_cast(const cast_event& cast, const game_data& game, int cast_radius, bot_time episode_gap_ms, bot_time now);

	/// <summary>Treats a tile as blocked until until_ms (a blocked_entity refusal on an unseen owner).</summary>
	void block_until(tile_pos tile, bot_time until_ms);

	/// <summary>Treats a tile as blocked while the bot stays on this map (a blocked_terrain refusal the .amd did not predict).</summary>
	void block_for_map(tile_pos tile);

	/// <summary>Drops entities and items farther from the bot than the server's view radius (their updates stop there), old deaths and
	/// expired blocks. self is the bot's tile now, which NPC moves are measured against (closing_steps).</summary>
	void prune(tile_pos self, bot_time now);

	/// <summary>Whether a living player or NPC is known to stand on the tile.</summary>
	bool occupied(int x, int y) const { return m_occupied.contains(key(x, y)); }

	/// <summary>Whether the tile is blocked by an entity, a blocking dynamic object or a refusal block still in force.</summary>
	bool blocked(int x, int y, bot_time now) const;

	std::size_t entity_count() const { return m_entities.size(); }

	/// <summary>The tiles of the other players in view (object ids below the NPC range; the bot itself is never listed).</summary>
	std::vector<tile_pos> player_tiles() const;

	/// <summary>The living NPCs in view.</summary>
	std::vector<const seen_entity*> npcs() const;

	/// <summary>The other players in view (HH-0670: with their names once a body or map block named them).</summary>
	std::vector<const seen_entity*> players() const;

	/// <summary>The living player or NPC with this id; nullptr when it is not in view.</summary>
	const seen_entity* find(std::uint16_t id) const;

	/// <summary>Deaths seen in the last death_memory_ms, the oldest first.</summary>
	const std::deque<seen_death>& deaths() const { return m_deaths; }

	/// <summary>The death of this id, when one was seen in the last death_memory_ms.</summary>
	const seen_death* death_of(std::uint16_t id) const;
	/// <summary>The deaths of this object id the bot learnt of, a dying seen or a corpse come into view (seen_entity::life counts the
	/// same): more than a mark's life means that monster is dead (HH-0788).</summary>
	std::uint32_t lives_of(std::uint16_t id) const
	{
		const auto found = m_lives.find(id);
		return found != m_lives.end() ? found->second : 0;
	}

	/// <summary>The stack on a tile as the bot knows it, the top last; nullptr when it knows of no item there.</summary>
	const std::vector<ground_item>* items_at(tile_pos tile) const;

	/// <summary>The tiles with a known item on them (HH-0768), in no order.</summary>
	std::vector<tile_pos> item_tiles() const;

	/// <summary>The bot's own war (combat) mode when an entry about itself named it since the last call (the server echoes the state
	/// after a ToggleCombatMode); nullopt when none did.</summary>
	std::optional<bool> take_own_war_mode();

private:
	static std::uint32_t key(int x, int y) { return (static_cast<std::uint32_t>(x) << 16) | (static_cast<std::uint32_t>(y) & 0xFFFF); }
	static tile_pos tile_of(std::uint32_t tile_key) { return {static_cast<int>(tile_key >> 16), static_cast<int>(static_cast<std::int16_t>(tile_key & 0xFFFF))}; }

	/// <summary>Moves (or adds) an entity to a tile, keeping what is known of it; config_id is set when not -1. An NPC's step towards
	/// the bot's tile adds to its closing run, a step away ends it.</summary>
	void place(std::uint16_t id, tile_pos tile, bot_time now, int config_id = -1);
	void remove(std::uint16_t id);
	/// <summary>A player's name, combat mode, side, PvP standing and worn gear from a body or a map block, when the player is in view.</summary>
	void name_player(std::uint16_t id, std::string_view name, const hb::shared::entity::PlayerAppearance& appearance,
		const hb::shared::entity::PlayerStatus& status);
	void apply_entry(const hb::net::entity_entry& entry, bot_time now);
	void apply_own_entry(const hb::net::entity_entry& entry);
	/// <summary>The heading of an entity in view (seen_entity::dir, HH-0788): a move's or run's dir, cleared by a stop.</summary>
	void note_heading(const hb::net::entity_entry& entry);
	/// <summary>A damage entry on an entity in view: its last damage time, hits and the damage they carried.</summary>
	void on_damage(const hb::net::entity_entry& entry, bot_time now);
	/// <summary>An attack entry: the swing's target tile, for player signs and attackers.</summary>
	void on_attack(const hb::net::entity_entry& entry, bot_time now);
	/// <summary>A player's swing at a tile: the NPC standing there gets a player sign; a swing at the bot's own tile stamps the player as
	/// hitting it (HH-0672).</summary>
	void note_player_attack(std::uint16_t attacker, tile_pos target, bot_time now);
	/// <summary>An NPC's swing at a tile: when another player stands there, the NPC gets a player sign (it fights them).</summary>
	void note_npc_attack(std::uint16_t npc, tile_pos target, bot_time now);
	/// <summary>Adds a player sign to an NPC, starting a new run when the last sign is sign_run_gap_ms old.</summary>
	static void note_player_sign(seen_entity& npc, std::uint16_t player, bot_time now);
	/// <summary>Forgets deaths older than death_memory_ms.</summary>
	void prune_deaths(bot_time now);
	void note_death(std::uint16_t id, tile_pos tile, bot_time now);
	/// <summary>The NPC an ItemDrop on this tile came from: the living NPC on it, else one that died there just before.</summary>
	std::uint16_t drop_source(tile_pos tile, bot_time now) const;

	std::uint16_t m_own_id = 0;
	tile_pos m_self;                                             // the bot's tile as of the last init data or confirmed step
	std::unordered_map<std::uint16_t, seen_entity> m_entities;      // living players and NPCs by object id
	std::unordered_map<std::uint32_t, int> m_occupied;           // tile key -> living entities on it
	std::unordered_map<std::uint32_t, std::uint16_t> m_dynamic;  // tile key -> blocking dynamic object id
	std::unordered_map<std::uint32_t, std::optional<bot_time>> m_blocked_until;   // tile key -> expiry (nullopt: for the map visit)
	std::unordered_map<std::uint32_t, std::vector<ground_item>> m_ground;          // tile key -> stack, the top last
	std::deque<seen_death> m_deaths;
	std::unordered_map<std::uint16_t, std::uint32_t> m_lives;   // object id -> deaths seen of it (dying, or a corpse), for seen_entity.life
	std::optional<bool> m_own_war_mode;
	int m_own_fizzles = 0;
	std::vector<hb::net::entity_entry> m_entries;   // decode buffer, reused for every EntityUpdates
};

} // namespace hb::bot_host
