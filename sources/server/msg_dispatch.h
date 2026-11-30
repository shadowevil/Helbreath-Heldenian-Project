#pragma once

#include <cstddef>
#include <cstdint>

class CGame;

namespace hb::server::msg_dispatch
{

/// <param name="connection_id">The sending client's CClient::m_connection_id for Source::Client, 0 otherwise (HH-0180).</param>
bool put_msg_queue(CGame& game, char cFrom, char * data, size_t msg_size, int index, char key, std::uint64_t connection_id = 0);

bool get_msg_queue(CGame& game, char * pFrom, char * data, size_t* msg_size, int * index, char * key, std::uint64_t* connection_id);

} // namespace hb::server::msg_dispatch

namespace hb::server::msg_dispatch
{

void msg_process(CGame& game);

} // namespace hb::server::msg_dispatch
