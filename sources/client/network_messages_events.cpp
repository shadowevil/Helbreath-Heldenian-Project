#include "game.h"
#include "network_message_manager.h"
#include "packet/shared_packets.h"
#include "net_messages.h"
#include "lan_eng.h"
#include <cstdio>
#include <cstring>
#include "dialog_box_ids.h"
#include <format>
#include <string>

using namespace hb::shared::net;

namespace NetworkMessageHandlers {
	void HandleSpawnEvent(CGame* game, char* data, uint32_t msg_size)
	{
		const auto* pkt = hb::net::PacketCast<hb::net::PacketNotifySpawnEvent>(data, msg_size);
		if (!pkt) return;
		game->m_monster_id = pkt->monster_id;
		game->m_event_x = pkt->x;
		game->m_event_y = pkt->y;
		game->m_monster_event_time = game->m_cur_time;
	}

	void HandleResurrectPlayer(CGame* game, char* data, uint32_t msg_size)
	{
		game->get_dialog_box_manager().enable_dialog_box(DialogBoxId::Resurrect, 0, 0, 0);
	}

	void common_event_handler(CGame* game, char* data, uint32_t msg_size)
	{
		const auto* header = hb::net::PacketCast<hb::net::PacketHeader>(data, msg_size);
		if (!header) return;
		const uint16_t event_type = header->msg_type;

		switch (event_type) {
		case CommonEvent::ItemDrop:
		case CommonEvent::SetItem:
		{
			const auto* pkt = hb::net::PacketCast<hb::net::PacketEventGroundItem>(data, msg_size);
			if (!pkt) return;
			const short sX = pkt->x;
			const short sY = pkt->y;
			auto idata = hb::shared::item::item_instance_data::from_ground_item_packet(*pkt);
			short item_id = pkt->item_id;
			bool is_drop = (event_type == CommonEvent::ItemDrop);
			if (is_drop && item_id == hb::shared::item::ItemId::Gold)
				game->m_effect_manager->add_effect(EffectType::GOLD_DROP, sX, sY, 0, 0, 0);
			game->m_map_data->set_item(sX, sY, item_id, idata, is_drop);
		}
		break;

		case CommonEvent::Magic:
		{
			const auto* pkt = hb::net::PacketCast<hb::net::PacketEventMagicEffect>(data, msg_size);
			if (!pkt) return;
			game->m_effect_manager->add_effect(static_cast<EffectType>(pkt->effect_type), pkt->x, pkt->y,
				pkt->dest_x, pkt->dest_y, 0, static_cast<uint32_t>(pkt->caster_type));
		}
		break;

		}
	}
} // namespace NetworkMessageHandlers
