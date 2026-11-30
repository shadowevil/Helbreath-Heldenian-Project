// screen_on_game_network.cpp: Network message dispatch for gameplay screen
//
// Routes game server messages to existing handler functions.

#include "screen_on_game.h"
#include "game.h"
#include "chat_manager.h"
#include "game_mode_manager.h"
#include "network_message_manager.h"
#include "teleport_manager.h"
#include "shop_manager.h"
#include "player.h"
#include "packet/shared_packets.h"
#include "log.h"

using namespace hb::shared::net;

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
		NetworkMessageHandlers::common_event_handler(m_game, data, msg_size);
		return true;

	case MsgId::EntityUpdates:
		m_game->entity_updates_handler(data, msg_size);
		return true;

	case MsgId::CommandChatMsg:
		hb::client::chat_msg_handler(m_game, data, msg_size);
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
		NetworkMessageHandlers::civil_right_admission_handler(m_game, data, msg_size);
		return true;

	case MsgId::ResponseRetrieveItem:
		m_game->retrieve_item_handler(data, msg_size);
		return true;

	case MSGID_RESPONSE_SHOP_CONTENTS:
		shop_manager::get().handle_response(data, msg_size);
		return true;

	case MsgId::ResponseNoticement:
		NetworkMessageHandlers::noticement_handler(m_game, data, msg_size);
		return true;

	case MsgId::DynamicObject:
		NetworkMessageHandlers::dynamic_object_handler(m_game, data, msg_size);
		return true;

	case MsgId::ResponseChargedTeleport:
		teleport_manager::get().handle_charged_teleport(data, msg_size);
		return true;

	case MsgId::ResponseTeleportList:
		teleport_manager::get().handle_teleport_list(data, msg_size);
		return true;

	case MsgId::ResponseHeldenianTpList:
		teleport_manager::get().handle_heldenian_teleport_list(data, msg_size);
		return true;
	}

	return false;
}
