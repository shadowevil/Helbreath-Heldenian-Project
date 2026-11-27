#include "game.h"
#include "screen_on_game.h"

namespace NetworkMessageHandlers {

void handle_crafting_success(CGame* game, char* data, uint32_t msg_size)
{
	auto* screen = game->get_active_screen_as<Screen_OnGame>();
	if (screen) screen->get_crafting_manager().handle_crafting_success(data, msg_size);
}

void handle_crafting_fail(CGame* game, char* data, uint32_t msg_size)
{
	auto* screen = game->get_active_screen_as<Screen_OnGame>();
	if (screen) screen->get_crafting_manager().handle_crafting_fail(data, msg_size);
}

void handle_build_item_success(CGame* game, char* data, uint32_t msg_size)
{
	auto* screen = game->get_active_screen_as<Screen_OnGame>();
	if (screen) screen->get_crafting_manager().handle_build_item_success(data, msg_size);
}

void handle_build_item_fail(CGame* game, char* data, uint32_t msg_size)
{
	auto* screen = game->get_active_screen_as<Screen_OnGame>();
	if (screen) screen->get_crafting_manager().handle_build_item_fail(data, msg_size);
}

void handle_portion_success(CGame* game, char* data, uint32_t msg_size)
{
	auto* screen = game->get_active_screen_as<Screen_OnGame>();
	if (screen) screen->get_crafting_manager().handle_portion_success(data, msg_size);
}

void handle_portion_fail(CGame* game, char* data, uint32_t msg_size)
{
	auto* screen = game->get_active_screen_as<Screen_OnGame>();
	if (screen) screen->get_crafting_manager().handle_portion_fail(data, msg_size);
}

void handle_low_portion_skill(CGame* game, char* data, uint32_t msg_size)
{
	auto* screen = game->get_active_screen_as<Screen_OnGame>();
	if (screen) screen->get_crafting_manager().handle_low_portion_skill(data, msg_size);
}

void handle_no_matching_portion(CGame* game, char* data, uint32_t msg_size)
{
	auto* screen = game->get_active_screen_as<Screen_OnGame>();
	if (screen) screen->get_crafting_manager().handle_no_matching_portion(data, msg_size);
}

} // namespace NetworkMessageHandlers
