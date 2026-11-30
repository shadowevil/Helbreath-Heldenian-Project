#pragma once

#include <cstddef>

class CGame;

namespace hb::server::connection_monitor
{

void check_client_response_time(CGame& game);

void check_connection_handler(CGame& game, int client_h, char* data, std::size_t msg_size, bool already_responded = false);

} // namespace hb::server::connection_monitor
