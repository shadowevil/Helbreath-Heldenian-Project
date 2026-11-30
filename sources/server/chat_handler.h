#pragma once

#include <cstddef>

class CGame;

namespace hb::server::chat_handler
{

bool is_blocked_by(const CGame& game, int sender_h, int receiver_h);

void chat_msg_handler(CGame& game, int client_h, char * data, size_t msg_size);

} // namespace hb::server::chat_handler
