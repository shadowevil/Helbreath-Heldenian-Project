#include "game.h"
#include "fixed_text.h"
#include "client_npc_config.h"
#include "map_names.h"
#include "screen_on_game.h"
#include "dialog_box_ids.h"
#include "dialog_box_npc_talk.h"
#include "entity/owner_type.h"
#include "network_message_manager.h"
#include "packet/shared_packets.h"
#include "server_text.h"
#include <cstddef>
#include <string>
#include <string_view>
#include <utility>

namespace NetworkMessageHandlers {

void handle_quest_counter(CGame* game, char* data, uint32_t msg_size)
{
	auto* screen = game->get_active_screen_as<Screen_OnGame>();
	if (screen) screen->get_quest_manager().handle_quest_counter(data, msg_size);
}

void handle_quest_contents(CGame* game, char* data, uint32_t msg_size)
{
	auto* screen = game->get_active_screen_as<Screen_OnGame>();
	if (screen) screen->get_quest_manager().handle_quest_contents(data, msg_size);
}

void handle_quest_reward(CGame* game, char* data, uint32_t msg_size)
{
	auto* screen = game->get_active_screen_as<Screen_OnGame>();
	if (screen) screen->get_quest_manager().handle_quest_reward(data, msg_size);
}

void handle_quest_completed(CGame* game, char* data, uint32_t msg_size)
{
	auto* screen = game->get_active_screen_as<Screen_OnGame>();
	if (screen) screen->get_quest_manager().handle_quest_completed(data, msg_size);
}

void handle_quest_aborted(CGame* game, char* data, uint32_t msg_size)
{
	auto* screen = game->get_active_screen_as<Screen_OnGame>();
	if (screen) screen->get_quest_manager().handle_quest_aborted(data, msg_size);
}

void npc_talk_handler(CGame* game, char* packet_data, uint32_t msg_size)
{
	namespace text = hb::client::server_text;

	const auto* pkt = hb::net::PacketCast<hb::net::PacketNotifyNpcTalk>(packet_data, msg_size);
	if (!pkt) return;

	const short npc_type = pkt->type;
	const std::string_view target_name = hb::client::read_fixed_text(pkt->target_name).substr(0, 20);

	game->get_dialog_box_manager().enable_dialog_box(DialogBoxId::NpcTalk, pkt->response, npc_type, 0,
		hb::client::read_fixed_text(pkt->text_key));
	if (npc_type < 1 || npc_type > 100) return;

	// A quest offer: after the giver's words, the quest's details and the question, each a line of the talk text
	auto& lines = game->on_game()->m_msg_text_list2;
	int index = game->get_dialog_box_manager().get_dialog_as<DialogBox_NpcTalk>(DialogBoxId::NpcTalk)->m_text_line_count;
	const auto add_line = [&](std::string line)
	{
		if (index >= 0 && index < static_cast<int>(lines.size())) lines[static_cast<std::size_t>(index++)] = std::move(line);
	};
	const auto add_place = [&]()
	{
		if (target_name.starts_with("NONE"))
		{
			add_line(text::text("quest.offer.location_anywhere"));
			return;
		}
		add_line(text::format("quest.offer.map", { { "map", std::string(hb::client::map_names::get_official_map(game, target_name).name) } }));
		if (pkt->x != 0)
			add_line(text::format_count("quest.offer.position", pkt->range, { { "x", std::to_string(pkt->x) }, { "y", std::to_string(pkt->y) } }));
		add_line(text::format_count("quest.offer.contribution", pkt->contribution));
	};

	add_line("  ");
	int question_type = 0;
	switch (npc_type) {
	case 1: // Monster hunt
		add_line(text::format_count("quest.offer.hunt_objective", pkt->target_count, { { "npc",
			std::string(hb::client::get_npc_config_name_by_id(game, pkt->target_config_id).substr(0, hb::shared::limits::NpcNameLen - 1)) } }));
		add_place();
		question_type = 1;
		break;

	case 7: // Scout
		add_line(text::text("quest.offer.scout_objective"));
		add_place();
		question_type = 1;
		break;

	case hb::shared::owner::Slime: // Crusade: enemy rear invasion
		add_line(text::text("quest.offer.rear_invasion_plan"));
		add_line(text::text("quest.offer.rear_invasion_detail"));
		add_line(" ");
		if (target_name.starts_with("NONE"))
			add_line(text::text("quest.offer.teleport_unknown"));
		else
			add_line(text::format("quest.offer.teleport_destination", { { "map", std::string(hb::client::map_names::get_official_map(game, target_name).name) } }));
		question_type = 2;
		break;
	}

	switch (question_type) {
	case 1:
		add_line("  ");
		add_line(text::text("quest.offer.ask_success"));
		add_line(text::text("quest.offer.ask_accept"));
		add_line("  ");
		break;

	case 2:
		add_line("  ");
		add_line(text::text("quest.offer.ask_try"));
		add_line("  ");
		break;

	default: break;
	}
}

} // namespace NetworkMessageHandlers
