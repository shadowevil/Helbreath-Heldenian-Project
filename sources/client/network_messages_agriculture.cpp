#include "game.h"
#include "event_list_manager.h"
#include "network_message_manager.h"
#include "packet/shared_packets.h"
#include "lan_eng.h"
#include "localization.h"
#include <cstdio>
#include <cstring>

namespace NetworkMessageHandlers {
	void HandleAgricultureNoArea(CGame* game, char* data, uint32_t msg_size)
	{
		event_list_manager::get().add_event(hb::client::tr("notice.farming.invalid_area"), 10);
	}

	void HandleAgricultureSkillLimit(CGame* game, char* data, uint32_t msg_size)
	{
		event_list_manager::get().add_event(hb::client::tr("notice.farming.insufficient_skill"), 10);
	}

	void HandleNoMoreAgriculture(CGame* game, char* data, uint32_t msg_size)
	{
		event_list_manager::get().add_event(hb::client::tr("notice.farming.limit_reached"), 10);
	}
} // namespace NetworkMessageHandlers
