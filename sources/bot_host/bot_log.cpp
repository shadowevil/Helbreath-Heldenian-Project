// bot_log.cpp: the bot host's hb::logger backend (d-157), modelled on the client's and server's.

#include "log.h"
#include "log_backend.h"
#include "bot_log_channels.h"
#include <iostream>
#include <iterator>
#include <string>
#include <string_view>

static constexpr std::string_view channel_filenames[] =
{
	"bot_host.log",       // main
	"bot_network.log",    // network
	"bot_sessions.log",   // sessions
	"bot_brain.log",      // brain
};
static_assert(std::size(channel_filenames) == static_cast<size_t>(hb::log_channel::count));

/// <summary>Removes ANSI colour sequences (ESC [ ... final byte) from a log line for the console copy.</summary>
/// <tags>console, ansi colour, logging</tags>
/// <remarks>A console without virtual-terminal processing prints the raw escape bytes; the files never carry them.</remarks>
static std::string strip_ansi(std::string_view line)
{
	std::string out;
	out.reserve(line.size());
	for (size_t i = 0; i < line.size(); ++i)
	{
		if (line[i] == '\x1b' && i + 1 < line.size() && line[i + 1] == '[')
		{
			i += 2;
			while (i < line.size() && (line[i] < '@' || line[i] > '~')) ++i;
			continue;
		}
		out.push_back(line[i]);
	}
	return out;
}

/// <summary>Writes every line to the console without colour codes.</summary>
/// <tags>logging, console, bot host</tags>
class bot_log_backend : public hb::logger::log_backend
{
protected:
	void write_console([[maybe_unused]] int channel, std::string_view colored_line) override
	{
		std::cout << strip_ansi(colored_line) << '\n';
	}
};

static bot_log_backend s_backend;

static std::string_view bot_channel_namer(int ch)
{
	return hb::channel_name(static_cast<hb::log_channel>(ch));
}

void hb::logger::initialize(std::string_view log_directory)
{
	log_backend::config cfg;
	cfg.directory = log_directory;
	cfg.filenames = channel_filenames;
	cfg.channel_count = static_cast<int>(hb::log_channel::count);
	cfg.channel_namer = bot_channel_namer;
	s_backend.init(cfg);
}

void hb::logger::detail::write(int channel, int level, std::string_view message)
{
	s_backend.write(channel, level, message);
}

void hb::logger::shutdown()
{
	s_backend.close();
}
