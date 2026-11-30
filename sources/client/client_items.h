// client_items.h: The item configs the server sends, the art that draws an item, and the drop history

#pragma once

#include <string_view>
#include <cstdint>

#include "sprite.h"

class CGame;
class CItem;

namespace hb::client
{
	struct item_draw_ref
	{
		hb::shared::sprite::ISprite* sprite;
		int16_t frame;
	};

	/// <summary>Reads one item-config packet into the item config list, caches it locally, and returns whether the packet was well formed.</summary>
	/// <tags>item, config, cache, protocol</tags>
	bool cache_process_item_config(CGame* game, char* data, uint32_t msg_size);

	/// <summary>Returns the item config with this id, or nullptr when the id is out of range or has none.</summary>
	/// <tags>item, config</tags>
	CItem* get_item_config(const CGame* game, int item_id);

	/// <summary>Returns the atlas sprite and frame that draw an item's display id in the equip, ground or pack atlas; a null sprite when the id is unmapped.</summary>
	/// <tags>item sprites, atlas, equipment, display id</tags>
	item_draw_ref get_item_draw(CGame* game, int16_t display_id, int atlas_type, bool is_female);

	/// <summary>Returns what draws an item config; the null sprite when there is no config.</summary>
	/// <tags>item sprites, missing item</tags>
	item_draw_ref get_item_draw(CGame* game, const CItem* config, int atlas_type);

	/// <summary>Returns the id of the first item config with this name, or 0 when there is none.</summary>
	/// <tags>item, config, name</tags>
	short find_item_id_by_name(CGame* game, std::string_view item_name);

	/// <summary>Records an item in the drop history; returns false when it was already there and the drop question is off.</summary>
	/// <tags>item, drop, history</tags>
	bool item_drop_history(CGame* game, short item_id);
}
