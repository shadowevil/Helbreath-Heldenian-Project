#pragma once

class CGame;
struct item_sprite_entry;

/// <summary>Loads the item pictures from the asset archives into the game's sprite slots (HH-0609): the item atlas, the doll
/// sheets and the worn-equipment models.</summary>
/// <tags>sprite loading, items, item atlas, equipment models, doll, asset archive</tags>
/// <remarks>The slots are the ones the renderers already address. Every model sprite holds all 8 directions of one body pose.</remarks>
namespace hb::client
{

/// <summary>Loads the three item atlas sheets (items/atlas/000..002.png: equip, ground, pack) into m_item_sprites[0..2].</summary>
void load_item_atlas_sprites(CGame& game);

/// <summary>Loads the character dialog's paper-doll sheets (user_interface/doll) into m_sprite[ItemEquipPivotPoint + 0, 18, 19, 40, 58, 59].</summary>
void load_doll_sprites(CGame& game);

/// <summary>Loads the 12 male and 12 female pose sprites of one equippable item from items/models/&lt;folder&gt;/NNN.png into
/// m_equip_sprites (slot equip_sprite::index); a pose with no picture stays empty. NNN is the pose, plus 12 for female.</summary>
void load_item_model_sprites(CGame& game, const item_sprite_entry& entry);

}
