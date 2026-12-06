#include "game_chat_command.h"
#include "game_cmd_whisper.h"
#include "game_cmd_block.h"
#include "game_cmd_unblock.h"
#include "game_cmd_gm.h"
#include "game_cmd_regen.h"
#include "game_cmd_create_item.h"
#include "game_cmd_give_item.h"
#include "game_cmd_spawn.h"
#include "game_cmd_goto.h"
#include "game_cmd_come.h"
#include "game_cmd_invis.h"
#include "game_cmd_save_all.h"
#include "game_cmd_event.h"
#include "game_cmd_online.h"
#include "game_cmd_spectate.h"
#include "cmd_traffic.h"
#include "game.h"
#include "notify_sender.h"
#include "client.h"
#include "admin_level.h"
#include "operator_store.h"
#include <cstring>
#include <cstdio>
#include "log.h"
#include "server_log_channels.h"
#include "string_compat.h"
#include "time_utils.h"
#include "server_command.h"

GameChatCommandManager& GameChatCommandManager::get()
{
	static GameChatCommandManager instance;
	return instance;
}

void GameChatCommandManager::initialize(CGame* game)
{
	if (m_initialized)
		return;

	m_game = game;
	register_built_in_commands();
	seed_command_permissions();
	m_initialized = true;
}

void GameChatCommandManager::register_command(std::unique_ptr<GameChatCommand> command)
{
	m_commands.push_back(std::move(command));
}

bool GameChatCommandManager::process_command(int client_h, const char* message, size_t msg_size)
{
	if (m_game == nullptr || message == nullptr)
		return false;

	if (message[0] != '/')
		return false;

	const char* command = message + 1;

	for (const auto& cmd : m_commands)
	{
		const char* cmdName = cmd->get_name();
		size_t cmdLen = std::strlen(cmdName);

		if (hb_strnicmp(command, cmdName, cmdLen) == 0)
		{
			char nextChar = command[cmdLen];
			if (nextChar == '\0' || nextChar == ' ' || nextChar == '\t')
			{
				const char* args = command + cmdLen;
				while (*args == ' ' || *args == '\t')
					args++;

				int required_level = hb::server::admin::get_command_required_level(*m_game, cmd->get_name());

				// While the server disconnects everybody nobody moves or heals by a command opened to players (d-119)
				if (m_game->m_on_exit_process && required_level < hb::shared::admin::GameMaster
					&& cmd->get_default_level() >= hb::shared::admin::GameMaster)
					return false;

				if (required_level > 0)
				{
					int player_level = m_game->m_client_list[client_h]->m_admin_level;
					if (player_level < required_level)
						return false;

					if (cmd->requires_gm_mode() && !m_game->m_client_list[client_h]->m_is_gm_mode)
					{
						hb::server::notify_sender::send_notice(*m_game, client_h, "notice.gm.mode_required");
						return true;
					}
				}

				if (cmd->audited())
					log_command(client_h, message);
				return cmd->execute(m_game, client_h, args);
			}
		}
	}

	return false;
}

void GameChatCommandManager::log_command(int client_h, const char* command)
{
	if (m_game == nullptr || m_game->m_client_list[client_h] == nullptr)
		return;

	// the commands audit channel, logistics.db audit_events (HH-0148)
	hb::logger::log<hb::log_channel::commands>("{}: {}", m_game->m_client_list[client_h]->m_char_name, command);
}

void GameChatCommandManager::register_built_in_commands()
{
	register_command(std::make_unique<GameCmdWhisper>());
	register_command(std::make_unique<GameCmdBlock>());
	register_command(std::make_unique<GameCmdUnblock>());
	register_command(std::make_unique<GameCmdGM>());
	register_command(std::make_unique<GameCmdRegen>());
	register_command(std::make_unique<GameCmdCreateItem>());
	register_command(std::make_unique<GameCmdGiveItem>());
	register_command(std::make_unique<GameCmdSpawn>());
	register_command(std::make_unique<GameCmdGoto>());
	register_command(std::make_unique<GameCmdCome>());
	register_command(std::make_unique<GameCmdInvis>());
	register_command(std::make_unique<GameCmdSaveAll>());
	register_command(std::make_unique<GameCmdEvent>());
	register_command(std::make_unique<GameCmdOnline>());
	register_command(std::make_unique<GameCmdSpectate>());
#ifdef DEF_CLAUDE_TESTING
	// Debug only: the "traffic" permission row this seeds stays in the player DB but is inert in Release (no command there).
	register_command(std::make_unique<GameCmdTraffic>());
#endif
}

void GameChatCommandManager::seed_command_permissions()
{
	if (m_game == nullptr)
		return;

	bool changed = false;
	for (const auto& cmd : m_commands)
	{
		const char* name = cmd->get_name();
		if (m_game->m_command_permissions.find(name) == m_game->m_command_permissions.end())
		{
			CommandPermission perm;
			perm.admin_level = cmd->get_default_level();
			m_game->m_command_permissions[name] = perm;
			changed = true;

			hb::logger::log("Command '/{}' registered (default level: {})", name, cmd->get_default_level());
		}
	}

	if (changed)
	{
		save_command_permissions(hb::server::db::open_player_database(), m_game);
	}
}
