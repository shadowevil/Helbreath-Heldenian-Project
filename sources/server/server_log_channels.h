#pragma once

#include <string_view>

namespace hb {

enum class log_channel : int
{
	main,               // server.log
	events,             // events.log
	security,           // logistics.db audit_events (HH-0148)
	pvp,                // pvpevents.log
	network,            // xsocket.log
	log_events,         // logevents.log
	chat,               // diagnostics only, to server.log; chat lines are logistics.db chat_messages
	commands,           // logistics.db audit_events
	drops,              // logistics.db audit_events
	trade,              // logistics.db audit_events
	shop,               // logistics.db audit_events
	crafting,           // logistics.db audit_events
	upgrades,           // logistics.db audit_events
	bank,               // logistics.db audit_events
	items_misc,         // misc.log

	count
};

constexpr std::string_view channel_name(log_channel ch)
{
	switch (ch)
	{
	case log_channel::main:         return "main";
	case log_channel::events:       return "events";
	case log_channel::security:     return "security";
	case log_channel::pvp:          return "pvp";
	case log_channel::network:      return "network";
	case log_channel::log_events:   return "log_events";
	case log_channel::chat:         return "chat";
	case log_channel::commands:     return "commands";
	case log_channel::drops:        return "drops";
	case log_channel::trade:        return "trade";
	case log_channel::shop:         return "shop";
	case log_channel::crafting:     return "crafting";
	case log_channel::upgrades:     return "upgrades";
	case log_channel::bank:         return "bank";
	case log_channel::items_misc:   return "items_misc";
	default:                        return "unknown";
	}
}

} // namespace hb
