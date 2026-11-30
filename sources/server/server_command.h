#pragma once

#include <string>
#include <vector>
#include <memory>

class CGame;

class ServerCommand
{
public:
	virtual ~ServerCommand() = default;
	virtual const char* get_name() const = 0;
	virtual const char* GetDescription() const = 0;
	virtual const char* GetHelp() const { return GetDescription(); }
	virtual void execute(CGame* game, const char* args) = 0;
};

class ServerCommandManager
{
public:
	static ServerCommandManager& get();

	void initialize(CGame* game);
	void register_command(std::unique_ptr<ServerCommand> command);
	/// <summary>Runs one console line: the first word names the command (matched case-insensitively), the rest is its arguments; returns false for an empty line or an unknown command.</summary>
	/// <tags>console</tags>
	bool process_command(const char* input);

private:
	ServerCommandManager() = default;
	~ServerCommandManager() = default;
	ServerCommandManager(const ServerCommandManager&) = delete;
	ServerCommandManager& operator=(const ServerCommandManager&) = delete;

	void register_built_in_commands();

	CGame* m_game = nullptr;
	std::vector<std::unique_ptr<ServerCommand>> m_commands;
	bool m_initialized = false;
};

namespace hb::server::admin
{

int find_admin_by_account(CGame& game, const char* account_name);

int find_admin_by_char_name(CGame& game, const char* charName);

bool is_client_admin(CGame& game, int client_h);

int get_command_required_level(const CGame& game, const char* cmdName);

int find_client_by_name(const CGame& game, const char* name);

bool gm_teleport_to(CGame& game, int client_h, const char* dest_map, short dest_x, short dest_y);

void show_version(CGame& game, int client_h);

void show_client_msg(CGame& game, int client_h, char* pMsg);

} // namespace hb::server::admin
