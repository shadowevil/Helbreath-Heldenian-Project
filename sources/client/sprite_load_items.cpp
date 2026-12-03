#include "sprite_load_items.h"

#include "asset_library.h"
#include "game.h"
#include "item_sprite_metadata.h"
#include "sprite_builder.h"
#include "sprite_id.h"

#include <array>
#include <cstddef>
#include <string>
#include <string_view>

namespace hb::client
{

constexpr std::size_t atlas_sheets = 3;

/// <summary>A doll sheet and the m_sprite offset from ItemEquipPivotPoint it fills.</summary>
struct doll_slot
{
	std::string_view entry;
	int offset;
};

constexpr std::array<doll_slot, 6> doll_slots{{
	{"user_interface/doll/male_body.png", 0},
	{"user_interface/doll/male_hair.png", 18},
	{"user_interface/doll/male_underwear.png", 19},
	{"user_interface/doll/female_body.png", 40},
	{"user_interface/doll/female_hair.png", 58},
	{"user_interface/doll/female_underwear.png", 59},
}};

void load_item_atlas_sprites(CGame& game)
{
	for (std::size_t i = 0; i < atlas_sheets; i++)
	{
		game.m_item_sprites.set(i, make_whole_sheet_sprite("items/atlas/00" + std::to_string(i) + ".png", false));
	}
}

void load_doll_sprites(CGame& game)
{
	for (const doll_slot& slot : doll_slots)
	{
		game.m_sprite.set(static_cast<std::size_t>(sprite_id::ItemEquipPivotPoint + slot.offset), make_whole_sheet_sprite(slot.entry, false));
	}
}

/// <summary>The entry of pose picture number n of an item model folder: items/models/&lt;folder&gt;/NNN.png.</summary>
static std::string model_entry(std::string_view folder, int n)
{
	std::string number = std::to_string(n);
	number.insert(0, 3 - number.size(), '0');
	return "items/models/" + std::string(folder) + "/" + number + ".png";
}

void load_item_model_sprites(CGame& game, const item_sprite_entry& entry)
{
	if (entry.sprite_folder.empty())
	{
		return;
	}
	for (const bool female : {false, true})
	{
		for (int pose = 0; pose < equip_sprite::sprites_per_item; pose++)
		{
			const int slot = equip_sprite::index(female, entry.id, pose);
			if (slot < 0)
			{
				continue;
			}
			const std::string path = model_entry(entry.sprite_folder, (female ? equip_sprite::sprites_per_item : 0) + pose);
			if (!asset_library::get().sheet(path))
			{
				continue;
			}
			game.m_equip_sprites.set(static_cast<std::size_t>(slot), make_whole_sheet_sprite(path, true));
		}
	}
}

}
