#pragma once

#include <cstddef>

class CGame;

namespace hb::server::init_data
{

void request_init_data_handler(CGame& game, int client_h, char * data, char key, size_t msg_size = 0);

} // namespace hb::server::init_data
