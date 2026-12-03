#include "game.h"
#include "network_message_manager.h"
#include "packet/shared_packets.h"
#include "dialog_box_ids.h"
#include "dialog_box_bank.h"
#include "log.h"
#include <memory>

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

			if (game->get_dialog_box_manager().is_enabled(DialogBoxId::Bank) == true)
			{
				auto* bank_dlg = game->get_dialog_box_manager().get_dialog_as<DialogBox_Bank>(DialogBoxId::Bank);
				if (bank_dlg) bank_dlg->m_scroll_offset = hb::shared::limits::MaxBankItems - 12;
			}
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
} // namespace NetworkMessageHandlers
