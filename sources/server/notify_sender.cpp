#include "notify_sender.h"

#include <cstring>
#include "game.h"
#include "item.h"
#include "item_manager.h"
#include "packet/shared_packets.h"

using namespace hb::shared::net;
using namespace hb::server::net;
using namespace hb::server::config;

namespace hb::server::notify_sender
{

void send_item_attribute_change(CGame& game, int client_h, int item_index, CItem* item, int enchant_before)
{
	if (game.m_client_list[client_h] == nullptr) return;

	hb::net::PacketNotifyItemAttributes pkt{};
	pkt.header.msg_id = MsgId::Notify;
	pkt.header.msg_type = Notify::ItemAttributeChange;
	pkt.item_index = static_cast<int16_t>(item_index);
	if (enchant_before < 0) {
		pkt.upgrade_result = item_upgrade_result::none;
	}
	else {
		pkt.upgrade_result = (item->m_instance.enchant_bonus != enchant_before) ? item_upgrade_result::success
			: item_upgrade_result::failed;
	}
	item->copy_attributes_to(pkt);
	pkt.special_effect_value1 = item->m_instance.special_effect_value1;
	pkt.special_effect_value2 = item->m_instance.special_effect_value2;
	game.m_client_list[client_h]->m_socket->send_msg(reinterpret_cast<char*>(&pkt), sizeof(pkt));
}

void send_gizon_item_change(CGame& game, int client_h, int item_index, CItem* item)
{
	if (game.m_client_list[client_h] == nullptr) return;

	hb::net::PacketNotifyGizonItemChange pkt{};
	pkt.header.msg_id = MsgId::Notify;
	pkt.header.msg_type = Notify::GizoneItemChange;
	pkt.item_index = static_cast<int16_t>(item_index);
	pkt.item_type = item->m_item_type;
	pkt.cur_durability = item->m_instance.cur_durability;
	std::memcpy(pkt.item_name, item->m_name, sizeof(pkt.item_name));
	pkt.item_color = item->m_instance.item_color;
	pkt.spec_value2 = static_cast<uint8_t>(item->m_instance.special_effect_value2);
	item->copy_attributes_to(pkt);
	pkt.item_id = item->m_id_num;
	game.m_client_list[client_h]->m_socket->send_msg(reinterpret_cast<char*>(&pkt), sizeof(pkt));
}

void send_exchange_item_notify(CGame& game, int from_h, int to_h, uint16_t msg_type, uint8_t side, int item_index, CItem* item, int amount)
{
	if (game.m_client_list[to_h] == nullptr) return;

	hb::net::PacketNotifyExchangeOffer pkt{};
	pkt.header.msg_id = MsgId::Notify;
	pkt.header.msg_type = msg_type;
	pkt.side = side;
	pkt.item_index = (side == exchange_side::mine) ? static_cast<uint8_t>(item_index) : 0xFF;
	pkt.amount = static_cast<int32_t>(amount);
	std::memcpy(pkt.owner_name, game.m_client_list[from_h]->m_char_name, sizeof(pkt.owner_name));
	pkt.item = ItemManager::item_instance_of(*item);
	game.m_client_list[to_h]->m_socket->send_msg(reinterpret_cast<char*>(&pkt), sizeof(pkt));
}

void send_crusade_state(CGame& game, int to_h, bool active, int duty)
{
	if (game.m_client_list[to_h] == nullptr) return;
	hb::net::PacketNotifyCrusadeState pkt{};
	pkt.header.msg_id = MsgId::Notify;
	pkt.header.msg_type = Notify::Crusade;
	pkt.active = active ? 1 : 0;
	pkt.duty = static_cast<uint8_t>(duty);
	game.m_client_list[to_h]->m_socket->send_msg(reinterpret_cast<char*>(&pkt), sizeof(pkt));
}

void send_crusade_result(CGame& game, int to_h, int winner_side)
{
	if (game.m_client_list[to_h] == nullptr) return;
	hb::net::PacketNotifyCrusadeResult pkt{};
	pkt.header.msg_id = MsgId::Notify;
	pkt.header.msg_type = Notify::CrusadeResult;
	pkt.winner_side = static_cast<uint8_t>(winner_side);
	game.m_client_list[to_h]->m_socket->send_msg(reinterpret_cast<char*>(&pkt), sizeof(pkt));
}

void send_crusade_contribution(CGame& game, int to_h, int contribution)
{
	if (game.m_client_list[to_h] == nullptr) return;
	hb::net::PacketNotifyCrusadeContribution pkt{};
	pkt.header.msg_id = MsgId::Notify;
	pkt.header.msg_type = Notify::CrusadeContribution;
	pkt.contribution = static_cast<int32_t>(contribution);
	game.m_client_list[to_h]->m_socket->send_msg(reinterpret_cast<char*>(&pkt), sizeof(pkt));
}

} // namespace hb::server::notify_sender
