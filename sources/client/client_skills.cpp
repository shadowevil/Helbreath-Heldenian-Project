#include "client_skills.h"
#include "config_sync.h"
#include "game.h"
#include "event_list_manager.h"
#include "lan_eng.h"
#include "localization.h"
#include "net_constants.h"
#include "packet/packet_skill_config.h"
#include "screen_on_game.h"
#include "skill.h"

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <span>

using namespace hb::shared::action;

namespace hb::client
{
	bool cache_process_skill_config(CGame* game, char* data, uint32_t msg_size)
	{
		auto& progress = game->m_config_progress.of(ConfigCacheType::Skills);
		auto& download = game->m_skill_config_download;
		hb::net::PacketSkillConfigHeader header{};
		if (msg_size < sizeof(header) || msg_size > hb::shared::limits::ConfigPageSize)
			return download.reject_page(progress);
		std::memcpy(&header, data, sizeof(header));

		const config_page page{header.packetIndex, header.skillCount, header.totalSkills};
		const std::span<const char> payload(data + sizeof(header), msg_size - sizeof(header));
		if (!download.read_page<hb::net::PacketSkillConfigEntry>(progress, page, payload, "skill.",
			[](const hb::net::PacketSkillConfigEntry& entry) { return entry.skillId; },
			[](const hb::net::PacketSkillConfigEntry& entry, CSkill& skill)
			{
				skill.m_is_useable = (entry.useable != 0);
				skill.m_use_method = entry.useMethod;
			}, game->m_skill_cfg_list))
			return false;

		record_config_page(game, ConfigCacheType::Skills, page, data, msg_size);
		if (progress.next_page == 0)
		{
			for (std::size_t id = 0; id < game->m_skill_cfg_list.size(); ++id)
			{
				if (auto& skill = game->m_skill_cfg_list[id])
					skill->m_level = game->m_player->m_skill_mastery[id];
			}
		}
		return true;
	}

	void clear_skill_using_status(CGame* game)
	{
		if (game->on_game()->m_skill_using_status == true)
		{
			event_list_manager::get().add_event(hb::client::tr("notice.skill.stopped"), 10);//"
			game->get_dialog_box_manager().disable_crafting_dialogs();
			if ((game->m_player->m_player_type >= 1) && (game->m_player->m_player_type <= 6)/* && (!m_player->m_playerAppearance.is_walking)*/) {
				game->m_player->m_Controller.set_command(Type::stop);
				game->m_player->m_Controller.set_destination(game->m_player->m_player_x, game->m_player->m_player_y);
			}
		}
		game->on_game()->m_skill_using_status = false;
	}
} // namespace hb::client
