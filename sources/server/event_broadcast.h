#pragma once

class CGame;

namespace hb::server::event_broadcast
{

void broadcast_server_message(CGame& game, const char* message);

} // namespace hb::server::event_broadcast
