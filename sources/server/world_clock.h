#pragma once

class CGame;

namespace hb::server::world_clock
{

void check_day_or_night_mode(CGame& game);

void weather_processor(CGame& game);

} // namespace hb::server::world_clock
