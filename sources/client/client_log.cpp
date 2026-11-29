#include "log.h"
#include "log_backend.h"
#include "client_log_channels.h"
#include "client_log_observer.h"
#ifdef _DEBUG
#include "benchmark.h"
#endif
#include <atomic>
#include <iostream>
#include <string>
#include <string_view>
#include <type_traits>

static constexpr std::string_view channel_filenames[] =
{
	"client.log",           // main
	"network.log",          // network
};
static_assert(std::size(channel_filenames) == static_cast<size_t>(hb::log_channel::count));

#ifdef _DEBUG
/// <summary>Removes ANSI colour sequences (ESC [ ... final byte) from a log line for the console copy.</summary>
/// <tags>console, ansi colour, logging</tags>
/// <remarks>The console prints the raw escape bytes when virtual-terminal processing is off; the log files never
/// carry the colours.</remarks>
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

#endif

class client_log_backend : public hb::logger::log_backend
{
protected:
	void write_console(int channel, std::string_view colored_line) override
	{
#ifdef _DEBUG
		(void)channel;
		if (DebugConsole::ansi_colors_enabled())
			std::cout << colored_line << '\n';
		else
			std::cout << strip_ansi(colored_line) << '\n';
#else
		(void)channel; (void)colored_line;
#endif
	}
};

static client_log_backend s_backend;

static std::string_view client_channel_namer(int ch)
{
	return hb::channel_name(static_cast<hb::log_channel>(ch));
}

void hb::logger::initialize(std::string_view log_directory)
{
	log_backend::config cfg;
	cfg.directory = log_directory;
	cfg.filenames = channel_filenames;
	cfg.channel_count = static_cast<int>(hb::log_channel::count);
	cfg.channel_namer = client_channel_namer;
	s_backend.init(cfg);
}

#ifdef DEF_CLAUDE_TESTING
static std::atomic<void*> s_observer_context{nullptr};
static std::atomic<hb::logger::observer_fn> s_observer{nullptr};

/// <summary>Installs the agent journal's observer, replacing any earlier one.</summary>
/// <tags>agent journal, observer, logging</tags>
/// <remarks>The context is stored before the function, so a reader that sees the function also sees its
/// context.</remarks>
void hb::logger::set_observer(observer_fn fn, void* context)
{
	s_observer_context.store(context, std::memory_order_release);
	s_observer.store(fn, std::memory_order_release);
}
#endif

void hb::logger::detail::write(int channel, int level, std::string_view message)
{
	s_backend.write(channel, level, message);
#ifdef DEF_CLAUDE_TESTING
	// after the backend released its lock, so the observer may take its own
	if (const auto observer = s_observer.load(std::memory_order_acquire))
	{
		observer(s_observer_context.load(std::memory_order_acquire), level, message);
	}
#endif
}

void hb::logger::shutdown()
{
	s_backend.close();
}
