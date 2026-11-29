#include "log.h"
#include "log_backend.h"
#include "server_log_channels.h"
#include "server_console.h"
#include "db/logistics_log.h"
#include <iostream>
#include <optional>
#include <type_traits>

// An empty name opens no file. chat and the audit channels left the text logs for logistics.db (HH-0148, d-044):
// audit lines are routed there below; delivered chat lines are written by hb::server::db::record_chat, and what is
// still logged on the chat channel (packet diagnostics) goes to server.log only.
static constexpr std::string_view channel_filenames[] =
{
	"server.log",           // main
	"events.log",           // events
	"",                     // security -> logistics.db audit_events
	"pvpevents.log",        // pvp
	"xsocket.log",          // network
	"logevents.log",        // log_events
	"",                     // chat -> logistics.db chat_messages
	"",                     // commands -> logistics.db audit_events
	"",                     // drops -> logistics.db audit_events
	"",                     // trade -> logistics.db audit_events
	"",                     // shop -> logistics.db audit_events
	"",                     // crafting -> logistics.db audit_events
	"",                     // upgrades -> logistics.db audit_events
	"",                     // bank -> logistics.db audit_events
	"misc.log",             // items_misc
};
static_assert(std::size(channel_filenames) == static_cast<size_t>(hb::log_channel::count));

/// <summary>Returns the audit channel a log channel routes to, if d-044 made it an audit channel of logistics.db.</summary>
static constexpr std::optional<hb::server::db::audit_channel> audit_route(hb::log_channel ch)
{
	using hb::server::db::audit_channel;
	switch (ch)
	{
	case hb::log_channel::trade:    return audit_channel::player_trade;
	case hb::log_channel::shop:     return audit_channel::shop;
	case hb::log_channel::bank:     return audit_channel::bank;
	case hb::log_channel::drops:    return audit_channel::monster_drops;
	case hb::log_channel::crafting: return audit_channel::crafting;
	case hb::log_channel::upgrades: return audit_channel::upgrades;
	case hb::log_channel::commands: return audit_channel::commands;
	case hb::log_channel::security: return audit_channel::security;
	default:                        return std::nullopt;
	}
}

class server_log_backend : public hb::logger::log_backend
{
protected:
	void write_console(int channel, std::string_view colored_line) override
	{
		if (channel != (int)hb::log_channel::main) return;
		GetServerConsole().write_line_raw(colored_line);
	}
};

static server_log_backend s_backend;

static std::string_view server_channel_namer(int ch)
{
	return hb::channel_name(static_cast<hb::log_channel>(ch));
}

void hb::logger::initialize(std::string_view log_directory)
{
	log_backend::config cfg;
	cfg.directory = log_directory;
	cfg.filenames = channel_filenames;
	cfg.channel_count = static_cast<int>(hb::log_channel::count);
	cfg.channel_namer = server_channel_namer;
	s_backend.init(cfg);
}

void hb::logger::detail::write(int channel, int level, std::string_view message)
{
	// an audit line the logistics queue does not take (full, or no database open) goes to server.log under its channel
	if (const auto audit = audit_route(static_cast<hb::log_channel>(channel));
		audit && hb::server::db::record_audit(*audit, level, message))
	{
		return;
	}
	s_backend.write(channel, level, message);
}

void hb::logger::shutdown()
{
	s_backend.close();
}
