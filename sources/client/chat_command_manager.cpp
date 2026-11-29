#include "chat_command_manager.h"
#include "game.h"
#include <cstring>

ChatCommandManager& ChatCommandManager::get()
{
	static ChatCommandManager instance;
	return instance;
}

void ChatCommandManager::initialize(CGame* game)
{
	if (m_initialized)
		return;

	m_game = game;
	register_built_in_commands();
	m_initialized = true;
}

void ChatCommandManager::register_command(std::unique_ptr<ChatCommand> command)
{
	m_commands.push_back(std::move(command));
}

/// <summary>Runs the registered command named by a "/command args" chat line.</summary>
/// <tags>slash command, dispatch</tags>
/// <remarks>The name must be followed by a space, tab or the end of the line, so "/foo" does not match "/foobar".
/// The arguments passed on skip the whitespace after the name.</remarks>
bool ChatCommandManager::process_command(const char* message)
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

		if (std::strncmp(command, cmdName, cmdLen) == 0)
		{
			char nextChar = command[cmdLen];
			if (nextChar == '\0' || nextChar == ' ' || nextChar == '\t')
			{
				const char* args = command + cmdLen;
				while (*args == ' ' || *args == '\t')
					args++;

				return cmd->execute(m_game, args);
			}
		}
	}

	return false;
}

void ChatCommandManager::register_built_in_commands()
{

}
