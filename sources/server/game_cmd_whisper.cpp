#include "game_cmd_whisper.h"
#include "game.h"
#include "db/text_copy.h"
#include "notify_sender.h"
#include "string_compat.h"
#include "wire_text.h"

#include <string>
#include <string_view>

using namespace hb::shared::net;
using namespace hb::server::config;
/// <summary>Switches whisper mode on for the named online player (first word, case-insensitive), or off when no name is given.</summary>
/// <tags>chat</tags>
/// <remarks>Whispering to yourself is ignored.</remarks>
bool GameCmdWhisper::execute(CGame* game, int client_h, const char* args)
{
	if (game->m_client_list[client_h] == nullptr)
		return true;

	if (args == nullptr || args[0] == '\0')
	{
		game->m_client_list[client_h]->m_whisper_player_index = -1;
		hb::server::db::copy_text(game->m_client_list[client_h]->m_whisper_player_name, {});
		game->m_client_list[client_h]->m_is_checking_whisper_player = false;

		hb::server::notify_sender::send_notice(*game, client_h, "notice.whisper.mode_disabled");
		return true;
	}

	const std::string_view request = std::string_view(args).substr(0, hb::shared::limits::CharNameLen - 1);
	const std::string name(request.substr(0, request.find_first_of(" \t")));
	if (name.empty())
		return true;

	game->m_client_list[client_h]->m_whisper_player_index = -1;

	for(int i = 1; i < MaxClients; i++)
	{
		if (game->m_client_list[i] != nullptr &&
			hb_strnicmp(game->m_client_list[i]->m_char_name, name.c_str(), hb::shared::limits::CharNameLen - 1) == 0)
		{
			if (i == client_h)
				return true;

			game->m_client_list[client_h]->m_whisper_player_index = i;
			hb::server::db::copy_text(game->m_client_list[client_h]->m_whisper_player_name,
				hb::server::wire_text(game->m_client_list[i]->m_char_name));
			break;
		}
	}

	if (game->m_client_list[client_h]->m_whisper_player_index == -1)
	{
		hb::server::notify_sender::send_notice(*game, client_h, "notice.whisper.player_not_connected",
			{{"player_name", name}});
	}
	else
	{
		const auto& target = game->m_client_list[client_h]->m_whisper_player_name;
		game->send_notify_msg(0, client_h, Notify::WhisperModeOn, 0, 0, 0, target);
		hb::server::notify_sender::send_notice(*game, client_h, "notice.whisper.mode_enabled",
			{{"player_name", hb::server::wire_text(target)}});
	}

	return true;
}
