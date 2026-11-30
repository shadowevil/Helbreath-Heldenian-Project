#pragma once

#include <cstddef>

class CGame;

namespace hb::server::shop_handler
{

void request_shop_contents_handler(CGame& game, int client_h, char* data, std::size_t msg_size);

} // namespace hb::server::shop_handler
