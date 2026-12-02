#pragma once

class CGame;

/// <summary>Loads every creature, npc, pet and player picture from the asset archives into the game's sprite slots (HH-0609).</summary>
/// <tags>sprite loading, entities, npcs, players, pets, hair, underwear, asset archive</tags>
/// <remarks>
/// Driven by general/config/entities.json. An entity's action sheets are entities/&lt;entity&gt;/&lt;action&gt;.png, or the action's
/// "file" alias; a sheet holds the 8 directions N, NE, E, SE, S, SW, W, NW one after another. The slots are the ones the
/// renderers already address, so nothing outside the loading screen changes:
///   npc / creature  m_sprite[Mob + 56 * (npc_type - 10) + pose * 8 + (dir - 1)], pose = position of the action in the entity
///   player body     m_sprite[500 + body * 120 + pose * 8 + (dir - 1)], body = black, white, yellow man then woman
///   pet             m_sprite[TutelaryAngelsPivotPoint + 50 * pet + pose * 8 + (dir - 1)], pet = strength, dexterity, intelligence, magic
///   hair, underwear m_sprite[HairM/W or UndiesM/W + pose + 15 * style], one sprite holding all 8 directions
/// A sheet missing from the archives leaves its slots empty (they draw nothing) and is logged. Every function throws
/// std::runtime_error when entities.json is missing, malformed, holds a negative frame set, or lacks an entity the slots
/// need; the caller lets it reach the loading screen's catch (HH-0167) so the client ends with that message.
/// </remarks>
namespace hb::client
{

/// <summary>Reads entities.json now if no call has yet (every loader below reads it on first use). Thread-safe and touches no
/// game state: the loading worker calls it so the sprite steps find it parsed (HH-0620). Throws like the loaders.</summary>
void parse_entity_config();

/// <summary>Loads the sprites of every entity whose npc_type lies in [first_type, last_type]: creatures, npcs, crusade and heldenian units.</summary>
/// <remarks>The gate (type 91) fills its stand, hurt and death poses at the east and south directions the renderer forces
/// it to: the entity's two sets, left and right, serve directions up to east and the rest.</remarks>
void load_npc_sprites(CGame& game, int first_type, int last_type);

/// <summary>Loads the three player body colours of one sex (black, white, yellow), 12 poses each.</summary>
void load_player_body_sprites(CGame& game, bool female);

/// <summary>Loads the four tutelary angel pets, 6 poses each.</summary>
void load_pet_sprites(CGame& game);

/// <summary>Loads the 8 hair styles and the 8 underwear styles of one sex, 12 poses each.</summary>
void load_player_cosmetic_sprites(CGame& game, bool female);

}
