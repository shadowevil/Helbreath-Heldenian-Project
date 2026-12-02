// quest_manager.cpp: Handles client-side quest network messages.

#include "quest_manager.h"
#include "fixed_text.h"
#include "game.h"
#include "client_items.h"
#include "event_list_manager.h"
#include "packet/shared_packets.h"
#include "lan_eng.h"
#include "localization.h"
#include "dialog_box_ids.h"
#include "dialog_box_npc_talk.h"
#include "server_text.h"
#include <cstdio>
#include <format>
#include <string>
#include "screen_on_game.h"
#include "audio_manager.h"

using namespace hb::shared::net;

void quest_manager::handle_quest_counter(char* data, uint32_t msg_size)
{
	const auto* pkt = hb::net::PacketCast<hb::net::PacketNotifyQuestCounter>(data, msg_size);
	if (!pkt) return;
	m_game->on_game()->m_quest.current_count = static_cast<short>(pkt->current_count);
}

void quest_manager::handle_quest_contents(char* data, uint32_t msg_size)
{
	const auto* pkt = hb::net::PacketCast<hb::net::PacketNotifyQuestContents>(data, msg_size);
	if (!pkt) return;
	m_game->on_game()->m_quest.who = pkt->who;
	m_game->on_game()->m_quest.quest_type = pkt->quest_type;
	m_game->on_game()->m_quest.contribution = pkt->contribution;
	m_game->on_game()->m_quest.target_type = pkt->target_config_id;
	m_game->on_game()->m_quest.target_count = pkt->target_count;
	m_game->on_game()->m_quest.x = pkt->x;
	m_game->on_game()->m_quest.y = pkt->y;
	m_game->on_game()->m_quest.range = pkt->range;
	m_game->on_game()->m_quest.is_quest_completed = (pkt->is_completed != 0);
	m_game->on_game()->m_quest.target_name = hb::client::read_fixed_text(pkt->target_name).substr(0, 20);
}

/// <summary>Handles a quest's outcome: on a given reward clears the quest and shows the prize line and the contribution change in the NPC talk text; otherwise shows the not-given talk.</summary>
/// <tags>quest, reward, prize, contribution, protocol 5</tags>
/// <remarks>The prize line comes from reward_kind (experience, or an item named from the item config by item_id; none shows no line), and the contribution line from the server's contribution_change (d-079).</remarks>
void quest_manager::handle_quest_reward(char* data, uint32_t msg_size)
{
	const auto* pkt = hb::net::PacketCast<hb::net::PacketNotifyQuestPrize>(data, msg_size);
	if (!pkt) return;
	const int who = pkt->who;
	const int amount = pkt->amount;
	const int contribution_change = pkt->contribution_change;
	m_game->m_player->m_contribution = pkt->contribution;

	if (pkt->is_given != 0)
	{
		m_game->on_game()->m_quest.who = 0;
		m_game->on_game()->m_quest.quest_type = 0;
		m_game->on_game()->m_quest.contribution = 0;
		m_game->on_game()->m_quest.target_type = 0;
		m_game->on_game()->m_quest.target_count = 0;
		m_game->on_game()->m_quest.x = 0;
		m_game->on_game()->m_quest.y = 0;
		m_game->on_game()->m_quest.range = 0;
		m_game->on_game()->m_quest.current_count = 0;
		m_game->on_game()->m_quest.is_quest_completed = false;
		m_game->get_dialog_box_manager().enable_dialog_box(DialogBoxId::NpcTalk, 0, who + 110, 0, "quest.talk.completed");
		int index = m_game->get_dialog_box_manager().get_dialog_as<DialogBox_NpcTalk>(DialogBoxId::NpcTalk)->m_text_line_count;
		if (index < 0 || index + 3 >= game_limits::max_text_dlg_lines) return;

		namespace text = hb::client::server_text;
		std::string prize_line;
		if (pkt->reward_kind == quest_reward_kind::experience)
		{
			if (amount > 0) prize_line = text::format_count("quest.reward.experience", amount);
		}
		else if (pkt->reward_kind == quest_reward_kind::item)
		{
			const CItem* cfg = hb::client::get_item_config(m_game, pkt->item_id);
			prize_line = text::format_count("quest.reward.item", amount, { { "item", cfg ? cfg->m_name : std::string() } });
		}

		std::string contribution_line;
		if (contribution_change > 0) contribution_line = text::format_count("quest.reward.contribution_up", contribution_change);
		else if (contribution_change < 0) contribution_line = text::format_count("quest.reward.contribution_down", -contribution_change);

		const auto add_line = [&](const std::string& text)
		{
			m_game->on_game()->m_msg_text_list2[index] = text.empty() ? std::string("  ") : text;
			index++;
		};
		add_line({});
		add_line(prize_line);
		add_line({});
		add_line(contribution_line);
	}
	else m_game->get_dialog_box_manager().enable_dialog_box(DialogBoxId::NpcTalk, 0, who + 120, 0, "quest.talk.overburdened");
}

void quest_manager::handle_quest_completed(char* data, uint32_t msg_size)
{
	m_game->on_game()->m_quest.is_quest_completed = true;
	m_game->get_dialog_box_manager().disable_dialog_box(DialogBoxId::Quest);
	m_game->get_dialog_box_manager().enable_dialog_box(DialogBoxId::Quest, 1, 0, 0);
	switch (m_game->m_player->m_player_type) {
	case 1:
	case 2:
	case 3:
		audio_manager::get().play_game_sound(sound_type::character, 21, 0);
		break;
	case 4:
	case 5:
	case 6:
		audio_manager::get().play_game_sound(sound_type::character, 22, 0);
		break;
	}
	audio_manager::get().play_game_sound(sound_type::effect, 23, 0);
	event_list_manager::get().add_event(hb::client::tr("notice.quest.completed"), 10);
}

void quest_manager::handle_quest_aborted(char* data, uint32_t msg_size)
{
	m_game->on_game()->m_quest.quest_type = 0;
	m_game->get_dialog_box_manager().disable_dialog_box(DialogBoxId::Quest);
	m_game->get_dialog_box_manager().enable_dialog_box(DialogBoxId::Quest, 2, 0, 0);
}
