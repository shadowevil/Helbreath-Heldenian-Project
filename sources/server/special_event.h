#pragma once

class CGame;

namespace hb::server::special_event
{

void special_event_handler(CGame& game);

char get_special_ability(CGame& game, int kind_sa);

void check_special_event(CGame& game, int client_h);

void activate_special_ability_handler(CGame& game, int client_h);

} // namespace hb::server::special_event
