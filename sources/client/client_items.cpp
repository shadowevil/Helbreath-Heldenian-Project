#include "client_items.h"
#include "config_sync.h"
#include "game.h"
#include "item/item.h"
#include "item_sprite_metadata.h"
#include "local_cache_manager.h"
#include "log.h"
#include "net_constants.h"
#include "net_messages.h"
#include "packet/packet_item_config.h"
#include "server_text.h"
#include "sprite.h"

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <span>
#include <string>

namespace hb::client
{
	/// <summary>Copies the gameplay fields of a validated item config entry.</summary>
	static void read_item_config(const hb::net::PacketItemConfigEntry& entry, CItem& item)
	{
		item.m_id_num = entry.itemId;
		item.m_item_type = entry.itemType;
		item.m_item_sub_type = entry.itemSubType;
		item.m_equip_pos = entry.equipPos;
		item.m_weapon_class = entry.weaponClass;
		item.m_item_effect_type = entry.effectType;
		item.m_item_effect_value1 = entry.effectValue1;
		item.m_item_effect_value2 = entry.effectValue2;
		item.m_item_effect_value3 = entry.effectValue3;
		item.m_item_effect_value4 = entry.effectValue4;
		item.m_item_effect_value5 = entry.effectValue5;
		item.m_item_effect_value6 = entry.effectValue6;
		item.m_durability = entry.durability;
		item.m_special_effect = entry.specialEffect;
		item.m_sell_price = entry.sellPrice;
		item.m_weight = entry.weight;
		item.m_swing_speed = entry.swingSpeed;
		item.m_level_requirement = entry.levelRequirement;
		item.m_gender_requirement = entry.genderRequirement;
		item.m_special_effect_value1 = entry.specialEffectValue1;
		item.m_special_effect_value2 = entry.specialEffectValue2;
		item.m_related_skill = entry.relatedSkill;
		item.m_hide_armor = entry.hideArmor;
		item.m_is_skirt = entry.isSkirt;
		item.m_stackable = entry.stackable;
		item.m_is_dyeable = entry.isDyeable;
		item.m_armor_class = entry.armorClass;
		item.m_set_id = entry.setId;
		item.m_instance.item_color = static_cast<uint8_t>(entry.itemColor);
		item.m_display_id = entry.displayId;
		item.m_plus_max = entry.plusMax;
		for (int n = 0; n < hb::shared::item::max_made_plus; ++n)
		{
			const hb::net::PacketItemPlusNumbers& plus = entry.plusNumbers[n];
			item.m_plus_numbers[n] = { .level = plus.level, .durability = plus.durability, .price = plus.price, .weight = plus.weight };
		}
	}

	bool cache_process_item_config(CGame* game, char* data, uint32_t msg_size)
	{
		auto& progress = game->m_config_progress.of(ConfigCacheType::Items);
		auto& download = game->m_item_config_download;
		const bool replaying = LocalCacheManager::get().is_replaying();
		hb::net::PacketItemConfigHeader header{};
		if (msg_size < sizeof(header) || msg_size > hb::shared::limits::ConfigPageSize)
			return download.reject_page(progress);
		std::memcpy(&header, data, sizeof(header));
		if (header.header.msg_id != hb::shared::net::MsgId::ItemConfigContents
			|| header.header.msg_type != hb::shared::net::MsgType::Confirm
			|| (replaying && (progress.complete || header.packetIndex != progress.next_page)))
			return download.reject_page(progress);

		const config_page page{header.packetIndex, header.itemCount, header.totalItems};
		const std::span<const char> payload(data + sizeof(header), msg_size - sizeof(header));
		if (!download.read_page<hb::net::PacketItemConfigEntry>(progress, page, payload, "item.",
			[](const hb::net::PacketItemConfigEntry& entry) { return entry.itemId > 0 ? entry.itemId : -1; },
			read_item_config, game->m_item_config_list, replaying))
			return false;

		record_config_page(game, ConfigCacheType::Items, page, data, msg_size);
		return true;
	}

	CItem* get_item_config(const CGame* game, int item_id)
	{
		if (item_id <= 0 || static_cast<std::size_t>(item_id) >= game->m_item_config_list.size()) return nullptr;
		return game->m_item_config_list[item_id].get();
	}

	std::string get_item_base_name(const CItem& config)
	{
		return server_text::text(config.m_name_key);
	}

	item_draw_ref get_item_draw(CGame* game, int16_t display_id, int atlas_type, bool is_female)
	{
		if (display_id >= 0)
		{
			const auto* entry = item_sprite_manager::get().find(display_id);
			if (entry != nullptr)
			{
				auto* atlas_spr = game->m_item_sprites.get(static_cast<size_t>(atlas_type));
				if (atlas_spr != nullptr)
				{
					int16_t frame = 0;
					if (entry->is_equippable)
					{
						const auto& gd = is_female ? entry->female : entry->male;
						switch (atlas_type)
						{
						case item_atlas::equip:  frame = gd.equip_frame;  break;
						case item_atlas::ground: frame = gd.ground_frame; break;
						case item_atlas::pack:   frame = gd.pack_frame;   break;
						}
					}
					else
					{
						// Non-equippable items (accessories, potions, etc.) have no equip
						// sprite — redirect equip requests to the pack atlas instead.
						if (atlas_type == item_atlas::equip)
							atlas_spr = game->m_item_sprites.get(static_cast<size_t>(item_atlas::pack));

						switch (atlas_type)
						{
						case item_atlas::ground: frame = entry->ground_frame;    break;
						default:                 frame = entry->inventory_frame; break;
						}
					}
					item_draw_ref ref;
					ref.sprite = atlas_spr;
					ref.frame = frame;
					return ref;
				}
			}
		}

		hb::logger::warn("get_item_draw: unmapped display_id={} atlas_type={}", display_id, atlas_type);
		item_draw_ref ref;
		ref.sprite = hb::shared::sprite::GetNullSprite();
		ref.frame = 0;
		return ref;
	}

	item_draw_ref get_item_draw(CGame* game, const CItem* config, int atlas_type)
	{
		if (config == nullptr)
			return { hb::shared::sprite::GetNullSprite(), 0 };
		return get_item_draw(game, config->m_display_id, atlas_type, config->sprite_is_female());
	}

	bool item_drop_history(CGame* game, short item_id)
	{
		bool flag = false;
		if (game->m_item_drop_cnt == 0)
		{
			game->m_item_drop_id[game->m_item_drop_cnt] = item_id;
			game->m_item_drop_cnt++;
			return true;
		}
		if ((1 <= game->m_item_drop_cnt) && (20 >= game->m_item_drop_cnt))
		{
			for (int i = 0; i < game->m_item_drop_cnt; i++)
			{
				if (game->m_item_drop_id[i] == item_id)
				{
					flag = true;
					break;
				}
			}
			if (flag)
			{
				if (game->m_item_drop)
					return false;
				else
					return true;
			}

			game->m_item_drop_id[game->m_item_drop_cnt] = item_id;
			game->m_item_drop_cnt++;
		}
		return true;
	}
}
