#include "build_item_manager.h"
#include "build_item.h"
#include "dialog_box_manufacture.h"
#include "client_log_channels.h"
#include "config_sync.h"
#include "fixed_text.h"
#include "game.h"
#include "log.h"
#include "packet/shared_packets.h"
#include <algorithm>
#include <cstddef>
#include <cstring>
#include <string>

build_item_manager::build_item_manager() = default;
build_item_manager::~build_item_manager() = default;

build_item_manager& build_item_manager::get()
{
	static build_item_manager instance;
	return instance;
}

void build_item_manager::set_game(CGame* game)
{
	m_game = game;
}

void build_item_manager::reset_session()
{
	for (auto& recipe : m_display_recipes) recipe.reset();
}

void build_item_manager::clear_recipes()
{
	for (auto& recipe : m_recipes) recipe.reset();
	reset_session();
}

bool build_item_manager::apply_recipe_page(const char* data, uint32_t msg_size)
{
	constexpr std::size_t header_size = sizeof(hb::net::PacketRecipeConfigHeader);
	constexpr std::size_t entry_size = sizeof(hb::net::PacketRecipeConfigEntry);
	if (msg_size < header_size) return false;

	hb::net::PacketRecipeConfigHeader header{};
	std::memcpy(&header, data, header_size);
	if (msg_size < header_size + header.recipe_count * entry_size) return false;

	if (header.packet_index == 0)
	{
		for (auto& recipe : m_recipes) recipe.reset();
	}
	for (uint16_t i = 0; i < header.recipe_count; i++)
	{
		hb::net::PacketRecipeConfigEntry entry{};
		std::memcpy(&entry, data + header_size + i * entry_size, entry_size);
		if (entry.build_id >= m_recipes.size()) continue;

		auto recipe = std::make_unique<build_item>();
		recipe->m_name = hb::client::read_fixed_text(entry.name);
		recipe->m_item_id = entry.item_id;
		recipe->m_made_plus = entry.made_plus;
		recipe->m_skill_limit = entry.skill_limit;
		recipe->m_max_skill = entry.max_skill;
		for (int slot = 0; slot < 6; slot++)
		{
			recipe->m_element_id[slot + 1] = entry.material_id[slot];
			recipe->m_element_count[slot + 1] = static_cast<uint32_t>((std::max)(entry.material_count[slot], 0));
		}
		m_recipes[entry.build_id] = std::move(recipe);
	}
	return true;
}

bool build_item_manager::update_available_recipes()
{
	for (auto& recipe : m_display_recipes)
	{
		recipe.reset();
	}

	std::size_t index = 0;
	for (const auto& recipe : m_recipes)
	{
		if (!recipe || m_game->m_player->m_skill_mastery[13] < recipe->m_skill_limit)
		{
			continue;
		}
		auto shown = std::make_unique<build_item>(*recipe);

		int item_count[hb::shared::limits::MaxItems];
		for (int j = 0; j < hb::shared::limits::MaxItems; j++)
		{
			const auto& item = m_game->m_player->m_item_list[j];
			item_count[j] = item ? static_cast<int>(item->m_instance.count) : 0;
		}

		int match = 0;
		for (int elem = 1; elem <= 6; elem++)
		{
			const uint32_t count = recipe->m_element_count[elem];
			if (count == 0)
			{
				match++;
				continue;
			}
			for (int j = 0; j < hb::shared::limits::MaxItems; j++)
			{
				const auto& item = m_game->m_player->m_item_list[j];
				if (item && item->m_id_num == recipe->m_element_id[elem] && item->m_instance.count >= count && item_count[j] > 0)
				{
					match++;
					shown->m_element_flag[elem] = true;
					item_count[j] -= static_cast<int>(count);
					break;
				}
			}
		}
		shown->m_build_enabled = (match == 6);
		m_display_recipes[index++] = std::move(shown);
	}
	return true;
}

bool hb::client::cache_process_recipe_config(CGame* game, char* data, uint32_t msg_size)
{
	if (!build_item_manager::get().apply_recipe_page(data, msg_size)) return false;

	hb::net::PacketRecipeConfigHeader header{};
	std::memcpy(&header, data, sizeof(header));
	record_config_page(game, ConfigCacheType::Recipes, { header.packet_index, header.recipe_count, header.total_recipes }, data, msg_size);
	hb::logger::log<hb::log_channel::network>("Recipes loaded ({} in packet, {} total)", int{ header.recipe_count }, int{ header.total_recipes });
	return true;
}

bool build_item_manager::validate_current_recipe()
{
	auto* mfg = m_game->get_dialog_box_manager().get_dialog_as<DialogBox_Manufacture>(DialogBoxId::Manufacture);
	if (!mfg)
	{
		return false;
	}
	const int index = mfg->m_progress;
	if (index < 0 || index >= hb::shared::limits::MaxBuildItems || !m_display_recipes[index])
	{
		return false;
	}
	const build_item& recipe = *m_display_recipes[index];

	const int item_index[7] = {-1, mfg->m_slot_1, mfg->m_slot_2, mfg->m_slot_3, mfg->m_slot_4, mfg->m_slot_5, mfg->m_slot_6};
	int item_count[7] = {};
	bool item_used[7] = {};
	for (int i = 1; i <= 6; i++)
	{
		if (item_index[i] != -1)
		{
			if (item_index[i] < 0 || item_index[i] >= hb::shared::limits::MaxItems || !m_game->m_player->m_item_list[item_index[i]])
			{
				return false;
			}
			item_count[i] = static_cast<int>(m_game->m_player->m_item_list[item_index[i]]->m_instance.count);
		}
	}

	int match = 0;
	for (int elem = 1; elem <= 6; elem++)
	{
		const uint32_t count = recipe.m_element_count[elem];
		if (count == 0)
		{
			match++;
			continue;
		}
		for (int i = 1; i <= 6; i++)
		{
			if (item_index[i] == -1 || item_used[i])
			{
				continue;
			}
			const auto& item = m_game->m_player->m_item_list[item_index[i]];
			if (item->m_id_num == recipe.m_element_id[elem] && item->m_instance.count >= count && item_count[i] > 0)
			{
				match++;
				item_count[i] -= static_cast<int>(count);
				item_used[i] = true;
				break;
			}
		}
	}

	int needed = 0;
	int placed = 0;
	for (int i = 1; i <= 6; i++)
	{
		needed += recipe.m_element_count[i] != 0 ? 1 : 0;
		placed += item_index[i] != -1 ? 1 : 0;
	}
	return match == 6 && needed == placed;
}
