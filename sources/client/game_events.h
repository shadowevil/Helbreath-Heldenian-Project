// Game-defined event ids (user range 1000+); engine events 0-999 are in event.h.

#pragma once

#include "event.h"

namespace game_event_id {

constexpr uint32_t timer_tick   = hb::shared::render::event_id::user + 0;

} // namespace game_event_id
