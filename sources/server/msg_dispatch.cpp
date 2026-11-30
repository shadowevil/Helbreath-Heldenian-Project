#include "msg_dispatch.h"
#include "game.h"
#include <cstddef>
#include <cstdint>

namespace hb::server::msg_dispatch
{

bool put_msg_queue(CGame& game, char cFrom, char* data, size_t msg_size, int index, char key, std::uint64_t connection_id)
{
	return game.m_msgQueue.push(cFrom, data, msg_size, index, key, connection_id);
}

bool get_msg_queue(CGame& game, char* pFrom, char* data, size_t* msg_size, int* index, char* key, std::uint64_t* connection_id)
{
	return game.m_msgQueue.pop(pFrom, data, msg_size, index, key, connection_id);
}

} // namespace hb::server::msg_dispatch
