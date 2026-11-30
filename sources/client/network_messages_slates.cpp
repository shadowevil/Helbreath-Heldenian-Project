#include "game.h"
#include "event_list_manager.h"
#include "network_message_manager.h"
#include "packet/shared_packets.h"
#include "lan_eng.h"
#include <cstdio>
#include <cstring>
#include "screen_on_game.h"

namespace NetworkMessageHandlers {
	void HandleSlateCreateSuccess(CGame* game, char* data, uint32_t msg_size)
	{
		event_list_manager::get().add_event(DEF_MSG_NOTIFY_SLATE_CREATESUCCESS, 10);
	}

	void HandleSlateCreateFail(CGame* game, char* data, uint32_t msg_size)
	{
		event_list_manager::get().add_event(DEF_MSG_NOTIFY_SLATE_CREATEFAIL, 10);
	}

	void HandleSlateInvincible(CGame* game, char* data, uint32_t msg_size)
	{
		event_list_manager::get().add_event(DEF_MSG_NOTIFY_SLATE_INVINCIBLE, 10);
		game->on_game()->m_using_slate = true;
	}

	void HandleSlateMana(CGame* game, char* data, uint32_t msg_size)
	{
		event_list_manager::get().add_event(DEF_MSG_NOTIFY_SLATE_MANA, 10);
		game->on_game()->m_using_slate = true;
	}

	void HandleSlateExp(CGame* game, char* data, uint32_t msg_size)
	{
		event_list_manager::get().add_event(DEF_MSG_NOTIFY_SLATE_EXP, 10);
		game->on_game()->m_using_slate = true;
	}

	void HandleSlateStatus(CGame* game, char* data, uint32_t msg_size)
	{
		event_list_manager::get().add_event(DEF_MSG_NOTIFY_SLATECLEAR, 10);
		game->on_game()->m_using_slate = false;
	}
} // namespace NetworkMessageHandlers
