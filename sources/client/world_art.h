#pragma once

#include <cstdint>
#include <string>
#include <utility>
#include <vector>

class CGame;

/// <summary>The map's pictures from the asset archives (HH-0609): ground tiles, rooms, objects and dynamic objects, and the
/// lookup that turns a map file's (sheet, frame) pairs into them.</summary>
/// <tags>map tiles, map objects, rooms, holiday tiles, asset archive, map loading</tags>
/// <remarks>Map files (mapdata/*.amd) still name the old sprite numbers. CMapData translates every cell once, as it reads the
/// file, through tiles.json and rooms.json (ground) and objects.json (objects); nothing is translated at draw time.
/// m_tile_spr holds one whole-sheet sprite per picture: the tile sheets from slot 0, then the rooms, then the object sheets;
/// a room's holiday variant waits at holiday_slot_offset past its room and is swapped in by update_holiday_tiles.</remarks>
namespace hb::client
{

/// <summary>A ground picture: an m_tile_spr slot and a frame of it.</summary>
/// <remarks>The default, slot 0 frame 0, is what the map file's pair (0, 0) translates to: tile 0.</remarks>
struct ground_ref
{
	std::uint16_t slot = 0;
	std::uint16_t frame = 0;
};

/// <summary>One map object of objects.json, resolved to its sheet sprite.</summary>
struct world_object
{
	/// <summary>The objects.json key; object_shadows.json keys on it.</summary>
	std::string name;
	/// <summary>Its sheet (an index of world_art::object_sheets), that sheet's m_tile_spr slot and its frame there.</summary>
	std::uint16_t sheet = 0;
	std::uint16_t slot = 0;
	std::uint16_t frame = 0;
	/// <summary>The map file's pair for it; the object lights still key on it.</summary>
	std::int16_t map_sheet = 0;
	std::int16_t map_frame = 0;
	/// <summary>Drawn only at this detail level or above.</summary>
	std::uint8_t min_detail = 0;
	bool is_tree = false;
	/// <summary>Drawn averaged, its shadow lighter, while it covers the player.</summary>
	bool fade_over_player = false;
	/// <summary>The object id drawn in its place at detail level 0; 0 for none.</summary>
	std::uint16_t low_detail = 0;
};

/// <summary>One world sheet to load into m_tile_spr: its slot, archive entry and whether it is drawn with the alpha effect.</summary>
struct world_sheet
{
	std::uint16_t slot = 0;
	std::string entry;
	bool alpha_effect = true;
};

/// <summary>tiles.json, rooms.json and objects.json parsed: the lookup tables and the sheets they name. Plain data, made off
/// the main thread by world_art::parse and installed on it by world_art::install.</summary>
struct world_tables
{
	/// <summary>[map sheet][map frame]; slot no_slot where unmapped.</summary>
	std::vector<std::vector<ground_ref>> ground;
	/// <summary>[map sheet][map frame]; 0 where unmapped.</summary>
	std::vector<std::vector<std::uint16_t>> object_ids;
	std::vector<world_object> objects;
	std::vector<std::string> object_sheets;
	std::vector<std::pair<std::uint16_t, std::uint16_t>> holiday_swaps;
	/// <summary>Every sheet for m_tile_spr: the tile sheets, the rooms (and their holiday variants), the object sheets.</summary>
	std::vector<world_sheet> sheets;
};

/// <summary>The world picture tables, installed once by the loading screen and read by the map loader and the draw code.</summary>
class world_art
{
public:
	/// <summary>A slot no sprite is loaded at: a cell whose map pair has no picture draws nothing.</summary>
	static constexpr std::uint16_t no_slot = 0xFFFF;
	/// <summary>Where a room's holiday variant is loaded, past its room's slot.</summary>
	static constexpr std::uint16_t holiday_slot_offset = 1000;

	static world_art& get();

	/// <summary>Reads tiles.json, rooms.json and objects.json into out. False, with an error logged, when a config is missing or
	/// malformed. Touches no game state: safe on the loading worker.</summary>
	static bool parse(world_tables& out);

	/// <summary>Makes these tables the world's (a copy) and loads their sheets into game.m_tile_spr. Main thread.</summary>
	void install(CGame& game, const world_tables& tables);

	/// <summary>The ground picture of a map file's tile pair; slot no_slot when it has none.</summary>
	ground_ref ground(int map_sheet, int map_frame) const;

	/// <summary>The object id of a map file's object pair: 1-based into objects(); 0 when the pair is empty or has no picture.</summary>
	std::uint16_t object_id(int map_sheet, int map_frame) const;

	/// <summary>The object of an id from object_id; nullptr for 0 or an unknown id.</summary>
	const world_object* object(std::uint16_t id) const;

	/// <summary>Every object, in id order (id = index + 1).</summary>
	const std::vector<world_object>& objects() const { return m_tables.objects; }

	/// <summary>The object sheets' entry paths, in objects.json order.</summary>
	const std::vector<std::string>& object_sheets() const { return m_tables.object_sheets; }

	/// <summary>The (room slot, holiday slot) pairs update_holiday_tiles swaps.</summary>
	const std::vector<std::pair<std::uint16_t, std::uint16_t>>& holiday_swaps() const { return m_tables.holiday_swaps; }

private:
	world_tables m_tables;
};

/// <summary>Loads the fish, mineral and flag sheets (world/dynamic_objects) into m_sprite[ItemDynamicPivotPoint + 0..2].</summary>
void load_dynamic_object_sprites(CGame& game);

}
