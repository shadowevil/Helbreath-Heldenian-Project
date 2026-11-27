#include "game.h"
#include "screen_on_game.h"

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

} // namespace NetworkMessageHandlers
