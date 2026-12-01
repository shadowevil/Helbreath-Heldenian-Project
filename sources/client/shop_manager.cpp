#include "shop_manager.h"
#include "game.h"
#include "net_link.h"
#include "event_list_manager.h"
#include "packet/packet_shop.h"
#include "packet/packet_helpers.h"
#include "log.h"
#include "agent_journal.h"
#include <algorithm>
#include <cstddef>

using namespace hb::shared::net;

shop_manager::shop_manager() = default;
shop_manager::~shop_manager() = default;

shop_manager& shop_manager::get()
{
	static shop_manager instance;
	return instance;
}

void shop_manager::set_game(CGame* game)
{
	m_game = game;
}

void shop_manager::clear_items()
{
	for (auto& item : m_item_list) item.reset();
}

void shop_manager::reset_session()
{
	clear_items();
	m_pending_npc_config_id = 0;
}

bool shop_manager::has_items() const
{
	return m_item_list[0] != nullptr;
}

void shop_manager::request_shop_menu(int16_t npc_config_id)
{
	send_request(npc_config_id);
}

void shop_manager::send_request(int16_t npc_config_id)
{
	for (int i = 0; i < game_limits::max_menu_items; i++) {
		m_item_list[i].reset();
	}

	char data[sizeof(hb::net::PacketShopRequest)]{};

	auto* req = reinterpret_cast<hb::net::PacketShopRequest*>(data);
	req->header.msg_id = MSGID_REQUEST_SHOP_CONTENTS;
	req->header.msg_type = MsgType::Confirm;
	req->npcConfigId = npc_config_id;

	hb::client::send_game_packet_raw(m_game, data, sizeof(hb::net::PacketShopRequest), false);
}

void shop_manager::handle_response(char* data, uint32_t msg_size)
{
	const auto* resp = hb::net::PacketCast<hb::net::PacketShopResponseHeader>(data, msg_size);
	if (!resp) {
		return;
	}

	// Only the pending shop's reply: another's would replace the items of the shop on screen, or close it
	if (m_pending_npc_config_id == 0 || resp->npcConfigId != m_pending_npc_config_id) {
		return;
	}

	uint16_t itemCount = resp->itemCount;
	// itemCount PacketShopItem follow the header: a message too short for them is ignored (HH-0211).
	if (msg_size < sizeof(hb::net::PacketShopResponseHeader) + std::size_t{itemCount} * sizeof(hb::net::PacketShopItem)) {
		return;
	}

	if (itemCount > game_limits::max_menu_items) {
		itemCount = game_limits::max_menu_items;
	}

	for (int i = 0; i < game_limits::max_menu_items; i++) {
		m_item_list[i].reset();
	}

	const auto* sold = reinterpret_cast<const hb::net::PacketShopItem*>(data + sizeof(hb::net::PacketShopResponseHeader));

	int shopIndex = 0;
	int skippedCount = 0;
	int notFoundCount = 0;
	for (uint16_t i = 0; i < itemCount && shopIndex < game_limits::max_menu_items; i++) {
		int16_t itemId = sold[i].item_id;
		if (itemId <= 0 || itemId >= 5000) {
			skippedCount++;
			continue;
		}
		if (m_game->m_item_config_list[itemId] == nullptr) {
			notFoundCount++;
			skippedCount++;
			continue;
		}

		m_item_list[shopIndex] = std::make_unique<CItem>();
		CItem* item = m_item_list[shopIndex].get();
		CItem* config = m_game->m_item_config_list[itemId].get();

		item->m_id_num = itemId;
		std::ranges::copy(config->m_name, item->m_name);
		item->m_item_type = config->m_item_type;
		item->m_equip_pos = config->m_equip_pos;
		item->m_sell_price = config->m_sell_price;
		item->m_weight = config->m_weight;
		item->m_item_effect_value1 = config->m_item_effect_value1;
		item->m_item_effect_value2 = config->m_item_effect_value2;
		item->m_item_effect_value3 = config->m_item_effect_value3;
		item->m_item_effect_value4 = config->m_item_effect_value4;
		item->m_item_effect_value5 = config->m_item_effect_value5;
		item->m_item_effect_value6 = config->m_item_effect_value6;
		item->m_durability = config->m_durability;
		item->m_level_requirement = config->m_level_requirement;
		item->m_gender_requirement = config->m_gender_requirement;
		item->m_special_effect = config->m_special_effect;
		item->m_swing_speed = config->m_swing_speed;
		item->m_display_id = config->m_display_id;
		item->m_instance.set_made_plus(sold[i].made_plus);
		item->take_numbers(*config);

		shopIndex++;
	}

	if (shopIndex > 0) {
		m_game->get_dialog_box_manager().enable_dialog_box(DialogBoxId::SaleMenu, m_pending_npc_config_id, 0, 0);
		m_pending_npc_config_id = 0;  // clear pending request
	} else {
		event_list_manager::get().add_event("This shop has no items available.", 10);
		m_pending_npc_config_id = 0;
		// The dialog opened empty when it asked for the items
		m_game->get_dialog_box_manager().disable_dialog_box(DialogBoxId::SaleMenu);
	}
}

