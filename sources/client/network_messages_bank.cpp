#include "game.h"
#include "event_list_manager.h"
#include "item_name_formatter.h"
#include "network_message_manager.h"
#include "packet/shared_packets.h"
#include "lan_eng.h"
#include "localization.h"
#include "dialog_box_ids.h"
#include "dialog_box_bank.h"
#include "log.h"
#include <cstring>
#include <cstdio>
#include <format>
#include <string>


namespace NetworkMessageHandlers {
	void HandleItemToBank(CGame* game, char* data, uint32_t msg_size)
	{
		const auto* pkt = hb::net::PacketCast<hb::net::PacketNotifyItemBanked>(data, msg_size);
		if (!pkt) return;

		const int index = static_cast<int>(pkt->bank_index);
		if (index >= hb::shared::limits::MaxBankItems) return;

		if (game->m_player->m_bank_list[index] == 0)
		{
			game->m_player->m_bank_list[index] = std::make_unique<CItem>();
			game->m_player->m_bank_list[index]->m_id_num = pkt->item.item_id;
			apply_item_instance(*game->m_player->m_bank_list[index], pkt->item);

			auto info = item_name_formatter::get().format(pkt->item.item_id, to_instance_data(pkt->item));
			std::string txt;
			if (pkt->item.count == 1) txt = std::format(NOTIFYMSG_ITEMTOBANK3, info.name);
			else txt = std::format(NOTIFYMSG_ITEMTOBANK2, static_cast<uint64_t>(pkt->item.count), info.name);

			if (game->get_dialog_box_manager().is_enabled(DialogBoxId::Bank) == true)
			{
				auto* bank_dlg = game->get_dialog_box_manager().get_dialog_as<DialogBox_Bank>(DialogBoxId::Bank);
				if (bank_dlg) bank_dlg->m_scroll_offset = hb::shared::limits::MaxBankItems - 12;
			}
			event_list_manager::get().add_event(txt.c_str(), 10);
		}
		else if (pkt->is_new == 0)
		{
			// Update existing bank item in-place (e.g., hero item sex swap)
			game->m_player->m_bank_list[index]->m_id_num = pkt->item.item_id;
			apply_item_instance(*game->m_player->m_bank_list[index], pkt->item);
		}
		else
		{
			hb::logger::warn("Bank deposit: bank slot {} is occupied here, item {} is not shown", index, pkt->item.item_id);
		}
	}

	void HandleCannotItemToBank(CGame* game, char* data, uint32_t msg_size)
	{
		event_list_manager::get().add_event(hb::client::tr("notice.bank.deposit_limit"), 10);
	}
} // namespace NetworkMessageHandlers
