#include "client_skills.h"
#include "game.h"
#include "event_list_manager.h"
#include "lan_eng.h"
#include "local_cache_manager.h"
#include "packet/shared_packets.h"
#include "screen_on_game.h"
#include "skill.h"

#include <cstddef>
#include <memory>

using namespace hb::shared::action;

namespace hb::client
{
	bool cache_process_skill_config(CGame* game, char* data, uint32_t msg_size)
	{
		LocalCacheManager::get().accumulate_packet(ConfigCacheType::Skills, data, msg_size);

		constexpr size_t headerSize = sizeof(hb::net::PacketSkillConfigHeader);
		constexpr size_t entrySize = sizeof(hb::net::PacketSkillConfigEntry);

		if (msg_size < headerSize) {
			return false;
		}

		const auto* pktHeader = reinterpret_cast<const hb::net::PacketSkillConfigHeader*>(data);
		uint16_t skillCount = pktHeader->skillCount;
		uint16_t totalSkills = pktHeader->totalSkills;

		if (msg_size < headerSize + (skillCount * entrySize)) {
			return false;
		}

		const auto* entries = reinterpret_cast<const hb::net::PacketSkillConfigEntry*>(data + headerSize);

		for (uint16_t i = 0; i < skillCount; i++) {
			const auto& entry = entries[i];
			int skillId = entry.skillId;

			if (skillId < 0 || skillId >= hb::shared::limits::MaxSkillType) {
				continue;
			}

			if (game->m_skill_cfg_list[skillId] != 0) {
				game->m_skill_cfg_list[skillId].reset();
			}

			game->m_skill_cfg_list[skillId] = std::make_unique<CSkill>();
			CSkill* skill = game->m_skill_cfg_list[skillId].get();
			skill->m_name = entry.name;
			skill->m_is_useable = (entry.useable != 0);
			skill->m_use_method = entry.useMethod;
			// Apply mastery level if already received from init_item_list
			skill->m_level = static_cast<int>(game->m_player->m_skill_mastery[skillId]);
		}

		int totalLoaded = 0;
		for (int j = 0; j < hb::shared::limits::MaxSkillType; j++) {
			if (game->m_skill_cfg_list[j] != 0) totalLoaded++;
		}
		if (totalLoaded >= totalSkills && !LocalCacheManager::get().is_replaying()) {
			if (LocalCacheManager::get().finalize_and_save(ConfigCacheType::Skills)) {
			}
			else {
			}
		}

		return true;
	}

	void clear_skill_using_status(CGame* game)
	{
		if (game->on_game()->m_skill_using_status == true)
		{
			event_list_manager::get().add_event(CLEAR_SKILL_USING_STATUS1, 10);//"
			game->get_dialog_box_manager().disable_crafting_dialogs();
			if ((game->m_player->m_player_type >= 1) && (game->m_player->m_player_type <= 6)/* && (!m_player->m_playerAppearance.is_walking)*/) {
				game->m_player->m_Controller.set_command(Type::stop);
				game->m_player->m_Controller.set_destination(game->m_player->m_player_x, game->m_player->m_player_y);
			}
		}
		game->on_game()->m_skill_using_status = false;
	}
} // namespace hb::client
