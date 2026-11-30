#include "shop_handler.h"

#include <vector>
#include "game.h"
#include "client.h"
#include "packet/shared_packets.h"
#include "log.h"
#include "time_utils.h"

using namespace hb::shared::net;
using namespace hb::server::net;
using namespace hb::server::config;

namespace hb::server::shop_handler
{

void request_shop_contents_handler(CGame& game, int client_h, char* data, std::size_t msg_size)
{
	if (game.m_client_list[client_h] == 0) return;
	if (!game.m_is_shop_data_available) {
		return;
	}

	const auto* req = game.packet_or_refuse<hb::net::PacketShopRequest>(client_h, data, msg_size);
	if (!req) return;

	int16_t npc_config_id = req->npcConfigId;

	auto mappingIt = game.m_npc_shop_mappings.find(static_cast<int>(npc_config_id));
	if (mappingIt == game.m_npc_shop_mappings.end()) {
		hb::logger::log("Shop request for NPC config {} - no shop mapping found", npc_config_id);
		return;
	}

	int shop_id = mappingIt->second;

	// The stock in season (d-088), read per request so a running server turns over. An empty list is still sent:
	// the client then says the shop has no items.
	std::vector<int16_t> listed;
	if (const auto shopIt = game.m_shop_data.find(shop_id); shopIt != game.m_shop_data.end())
	{
		const int month = hb::time::local_time::now().month;
		for (const int16_t id : shopIt->second.item_ids)
		{
			if (hb::server::config::is_sold_in_month(game.m_loaded_server_config.values.shops.seasonal_stock, id, month))
			{
				listed.push_back(id);
			}
		}
	}

	uint16_t itemCount = static_cast<uint16_t>(listed.size());
	if (itemCount > hb::net::MAX_SHOP_ITEMS) {
		itemCount = hb::net::MAX_SHOP_ITEMS;
	}

	const std::size_t packetSize = sizeof(hb::net::PacketShopResponseHeader) + (itemCount * sizeof(int16_t));
	std::vector<char> packet(packetSize);
	char* resp_data = packet.data();

	auto* resp = reinterpret_cast<hb::net::PacketShopResponseHeader*>(resp_data);
	resp->header.msg_id = MSGID_RESPONSE_SHOP_CONTENTS;
	resp->header.msg_type = MsgType::Confirm;
	resp->npcConfigId = npc_config_id;
	resp->shopId = static_cast<int16_t>(shop_id);
	resp->itemCount = itemCount;

	int16_t* item_ids = reinterpret_cast<int16_t*>(resp_data + sizeof(hb::net::PacketShopResponseHeader));
	for (uint16_t i = 0; i < itemCount; i++) {
		item_ids[i] = listed[i];
	}

	game.m_client_list[client_h]->m_socket->send_msg(resp_data, static_cast<uint32_t>(packetSize));

	hb::logger::log("Sent shop contents: NPC config {}, shop {}, {} items", npc_config_id, shop_id, itemCount);
}

} // namespace hb::server::shop_handler
