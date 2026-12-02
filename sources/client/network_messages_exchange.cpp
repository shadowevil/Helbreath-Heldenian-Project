#include "game.h"
#include "event_list_manager.h"
#include "inventory_manager.h"
#include "network_message_manager.h"
#include "packet/shared_packets.h"
#include "lan_eng.h"
#include "localization.h"
#include "dialog_box_ids.h"
#include "dialog_box_exchange.h"
#include "audio_manager.h"
#include <cstring>
#include <cstdio>

namespace NetworkMessageHandlers {
	void HandleExchangeItemComplete(CGame* game, char* data, uint32_t msg_size)
	{
		event_list_manager::get().add_event(hb::client::tr("notice.exchange.completed"), 10);
		game->get_dialog_box_manager().disable_dialog_box(DialogBoxId::Exchange);
		game->get_dialog_box_manager().disable_dialog_box(DialogBoxId::ConfirmExchange);
		audio_manager::get().play_game_sound(sound_type::effect, 23, 5);
	}

	void HandleCancelExchangeItem(CGame* game, char* data, uint32_t msg_size)
	{
		audio_manager::get().play_game_sound(sound_type::effect, 24, 5);
		event_list_manager::get().add_event(hb::client::tr("notice.exchange.canceled"), 10);
		event_list_manager::get().add_event(hb::client::tr("notice.exchange.other_player_may_have_canceled"), 10);

		// Explicitly clear item disabled flags before disabling dialogs.
		// disable_dialog_box(Exchange) also clears these, but if exchange info
		// was partially cleared by item removal, flags could get stuck.
		auto* exDlg = game->get_dialog_box_manager().get_dialog_as<DialogBox_Exchange>(DialogBoxId::Exchange);
		for (int i = 0; i < 4; i++)
		{
			int slot = exDlg->m_slots[i].inv_slot;
			if (slot >= 0 && slot < hb::shared::limits::MaxItems)
				inventory_manager::get().unlock_item(slot);
		}

		game->get_dialog_box_manager().disable_dialog_box(DialogBoxId::ConfirmExchange);
		game->get_dialog_box_manager().disable_dialog_box(DialogBoxId::Exchange);
	}
} // namespace NetworkMessageHandlers
