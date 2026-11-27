// screen_on_game_network.cpp: Network message dispatch for gameplay screen
//
// Routes game server messages to existing handler functions.
//
//////////////////////////////////////////////////////////////////////

#include "screen_on_game.h"
#include "game.h"
#include "game_mode_manager.h"
#include "network_message_manager.h"
#include "teleport_manager.h"
#include "shop_manager.h"
#include "player.h"
#include "packet/shared_packets.h"
#include "client_messages.h"
#include "log.h"

using namespace hb::shared::net;
using namespace hb::client::net;

namespace NetworkMessageHandlers {
	void HandlePlayerCharacterContents(CGame* game, char* data, uint32_t msg_size);
	void HandleServerConfigUpdate(CGame* game, char* data, uint32_t msg_size);
}

bool Screen_OnGame::on_game_msg(uint32_t msg_id, uint16_t msg_type, char* data, uint32_t msg_size)
{
	switch (msg_id) {
	case MsgId::Notify:
		if (m_network_message_manager)
			m_network_message_manager->process_message(MsgId::Notify, data, msg_size);
		return true;

	case MsgId::ResponseMotion:
		m_game->motion_response_handler(data, msg_size);
		return true;

	case MsgId::EventCommon:
		m_game->common_event_handler(data, msg_size);
		return true;

	case MsgId::EventMotion:
		m_game->motion_event_handler(data, msg_size);
		return true;

	case MsgId::EventLog:
		m_game->log_event_handler(data, msg_size);
		return true;

	case MsgId::CommandChatMsg:
		m_game->chat_msg_handler(data, msg_size);
		return true;

	case MsgId::PlayerItemListContents:
		m_game->init_item_list(data, msg_size);
		return true;

	case MsgId::PlayerCharacterContents:
		NetworkMessageHandlers::HandlePlayerCharacterContents(m_game, data, msg_size);
		return true;

	case MsgId::ServerConfigUpdate:
		NetworkMessageHandlers::HandleServerConfigUpdate(m_game, data, msg_size);
		return true;

	case MsgId::ResponseCivilRight:
		m_game->civil_right_admission_handler(data, msg_size);
		return true;

	case MsgId::ResponseRetrieveItem:
		m_game->retrieve_item_handler(data, msg_size);
		return true;

	case MsgId::ResponsePanning:
		m_game->response_panning_handler(data, msg_size);
		return true;

	case MSGID_RESPONSE_SHOP_CONTENTS:
		shop_manager::get().handle_response(data, msg_size);
		return true;

	case MsgId::ResponseNoticement:
		m_game->noticement_handler(data, msg_size);
		return true;

	case MsgId::DynamicObject:
		m_game->dynamic_object_handler(data, msg_size);
		return true;

	case ClientMsgId::ResponseChargedTeleport:
		teleport_manager::get().handle_charged_teleport(data, msg_size);
		return true;

	case ClientMsgId::ResponseTeleportList:
		teleport_manager::get().handle_teleport_list(data, msg_size);
		return true;

	case ClientMsgId::ResponseHeldenianTpList:
		teleport_manager::get().handle_heldenian_teleport_list(data, msg_size);
		return true;
	}

	return false;
}
