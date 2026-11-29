#pragma once
#include <cstdint>

class CGame;

class NetworkMessageManager
{
public:
	explicit NetworkMessageManager(CGame* game);
	~NetworkMessageManager() = default;

	/// <summary>Routes one incoming network message to its handler; returns false when the id is not handled.</summary>
	bool process_message(uint32_t msg_id, char* data, uint32_t msg_size);

private:
	CGame* m_game;
};
