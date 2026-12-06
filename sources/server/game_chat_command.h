#pragma once

#include <cstddef>
#include <string>
#include <vector>
#include <memory>

class CGame;

class GameChatCommand
{
public:
	virtual ~GameChatCommand() = default;
	virtual const char* get_name() const = 0;
	virtual int get_default_level() const { return 0; }
	virtual bool requires_gm_mode() const { return get_default_level() > 0; }
	/// <summary>Whether a use is written to the commands audit channel; false only for a read-only command a client repeats
	/// on its own (/online's auto-refresh).</summary>
	virtual bool audited() const { return true; }
	virtual bool execute(CGame* game, int client_h, const char* args) = 0;
};

class GameChatCommandManager
{
public:
	static GameChatCommandManager& get();

	void initialize(CGame* game);
	void register_command(std::unique_ptr<GameChatCommand> command);

	/// <summary>Runs the registered command a chat message starting with '/' names; returns true when the message was consumed.</summary>
	/// <tags>chat command, permission, gm mode, audit</tags>
	/// <remarks>The required admin level comes from the command permission table (the database is the sole authority; a command not configured there defaults to Administrator). Level 0 means anyone may use it; any other level also needs GM mode on, except /gm itself. A caller below the level gets no reply and the message goes on as chat. Each executed command is logged.</remarks>
	bool process_command(int client_h, const char* message, size_t msg_size);

private:
	GameChatCommandManager() = default;
	~GameChatCommandManager() = default;
	GameChatCommandManager(const GameChatCommandManager&) = delete;
	GameChatCommandManager& operator=(const GameChatCommandManager&) = delete;

	void register_built_in_commands();
	void seed_command_permissions();
	void log_command(int client_h, const char* command);

	CGame* m_game = nullptr;
	std::vector<std::unique_ptr<GameChatCommand>> m_commands;
	bool m_initialized = false;
};
