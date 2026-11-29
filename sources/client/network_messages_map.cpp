#include "game.h"
#include "network_message_manager.h"
#include "packet/shared_packets.h"
#include "lan_eng.h"
#include "dialog_box_ids.h"
#include "dialog_box_map.h"
#include "screen_on_game.h"
#include "audio_manager.h"
#include <cstdio>
#include <cstring>
#include <format>
#include <string>

namespace NetworkMessageHandlers {
	/// <summary>Stores one page of the crusade structure list; the last page clears the entries after it.</summary>
	/// <tags>crusade, map status, structures, guide map, protocol 5</tags>
	/// <remarks>The page's entries fill the structure list from first_index. A message too short for them, or whose run leaves the list, is ignored.</remarks>
	void HandleMapStatusNext(CGame* game, char* data, uint32_t msg_size)
	{
		const auto* page = hb::net::PacketCast<hb::net::PacketNotifyCrusadeMapPage>(data, msg_size);
		if (!page) return;
		int index = page->first_index;
		const int count = page->count;
		if (index < 0 || index + count > hb::shared::limits::MaxCrusadeStructures
			|| msg_size < sizeof(hb::net::PacketNotifyCrusadeMapPage) + static_cast<std::size_t>(count) * sizeof(hb::net::PacketNotifyMapStatusEntry)) return;
		game->m_status_map_name.assign(page->map_name, strnlen(page->map_name, sizeof(page->map_name)));

		auto& structures = game->on_game()->m_crusade_structure_info;
		const auto* entries = reinterpret_cast<const hb::net::PacketNotifyMapStatusEntry*>(page + 1);
		for (int i = 0; i < count; i++, index++)
		{
			structures[index].type = entries[i].type;
			structures[index].x = entries[i].x;
			structures[index].y = entries[i].y;
			structures[index].side = entries[i].side;
		}

		if (page->is_last != 0)
		{
			for (; index < hb::shared::limits::MaxCrusadeStructures; index++)
			{
				structures[index].type = 0;
				structures[index].x = 0;
				structures[index].y = 0;
				structures[index].side = 0;
			}
		}
	}

	void HandleLockedMap(CGame* game, char* data, uint32_t msg_size)
	{
		int v1;
		char temp[120], txt[120]{};
		const auto* pkt = hb::net::PacketCast<hb::net::PacketNotifyLockedMap>(data, msg_size);
		if (!pkt) return;
		v1 = pkt->seconds_left;
		std::memset(temp, 0, sizeof(temp));
		memcpy(txt, pkt->map_name, sizeof(pkt->map_name));

		game->get_official_map_name(txt, temp);
		std::string msgBuf;
		msgBuf = std::format(NOTIFY_MSG_HANDLER3, v1, temp);
		game->set_top_msg(msgBuf.c_str(), 10);
		audio_manager::get().play_game_sound(sound_type::effect, 25, 0, 0);
	}

	void HandleShowMap(CGame* game, char* data, uint32_t msg_size)
	{
		uint16_t w1, w2;
		const auto* pkt = hb::net::PacketCast<hb::net::PacketNotifyShowMap>(data, msg_size);
		if (!pkt) return;
		w1 = pkt->map_id;
		w2 = pkt->map_type;
		auto& dialogs = game->get_dialog_box_manager();
		if (w2 != 0)
		{
			dialogs.enable_dialog_box(DialogBoxId::Map, 0, w1, 0);
			return;
		}
		// map_type 0: the server has no frame for this map; the client's map kit may still have it. Check
		// first: an already open dialog stays enabled when on_enable refuses, hiding the no-map message.
		if (DialogBox_Map::kit_has_map(game->m_map_name))
			dialogs.enable_dialog_box(DialogBoxId::Map, 0, w1, 0);
		if (!dialogs.is_enabled(DialogBoxId::Map))
			game->add_event_list(NOTIFYMSG_SHOW_MAP1, 10);
	}
} // namespace NetworkMessageHandlers
