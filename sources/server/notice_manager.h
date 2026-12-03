#pragma once

#include <string>

class CGame;

namespace hb::server::notice_manager
{

bool read_notify_msg_list_file(CGame& game, const std::string& fn);

void notice_handler(CGame& game);

void request_noticement_handler(CGame& game, int client_h);

} // namespace hb::server::notice_manager
