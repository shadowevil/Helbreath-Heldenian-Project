#pragma once

// Server address launch flags (HH-0169): --login-host=H, --login-port=N, --game-port=N point a client at a
// scratch server. Debug builds only, like the agent bridge flags (claude_testing.h, d-027), so a Release
// client always talks to its built-in address. A flag that is not given leaves the built-in value alone.
#include "claude_testing.h"

#ifdef DEF_CLAUDE_TESTING

#include "log.h"
#include <charconv>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace hb::client
{
	constexpr int server_port_min = 1;
	constexpr int server_port_max = 65535;
	constexpr std::size_t server_host_max_length = 253;

	struct server_address_overrides
	{
		std::optional<std::string> login_host;
		std::optional<int> login_port;
		std::optional<int> game_port;
	};

	/// <summary>Returns the value of a "--name=value" token, or nullopt when the token is not that flag.</summary>
	/// <remarks>A bare "--name" (the space form) gives an empty value, which the callers reject as invalid.</remarks>
	inline std::optional<std::string_view> flag_value(std::string_view token, std::string_view name)
	{
		if (!token.starts_with(name))
		{
			return std::nullopt;
		}
		token.remove_prefix(name.size());
		if (token.empty())
		{
			return std::string_view{};
		}
		if (token.front() != '=')
		{
			return std::nullopt; // a longer flag that merely starts with this name
		}
		token.remove_prefix(1);
		return token;
	}

	inline std::optional<int> parse_server_port(std::string_view flag, std::string_view value)
	{
		int parsed = 0;
		const auto [end, error] = std::from_chars(value.data(), value.data() + value.size(), parsed);
		if (value.empty() || error != std::errc{} || end != value.data() + value.size()
			|| parsed < server_port_min || parsed > server_port_max)
		{
			hb::logger::error("server address: invalid '{}={}', expected a port in {}-{}; keeping the default",
				flag, value, server_port_min, server_port_max);
			return std::nullopt;
		}
		return parsed;
	}

	/// <summary>Reads the --login-host, --login-port and --game-port flags from a whitespace-separated command line and ignores every other token.</summary>
	/// <tags>launch flags, scratch server</tags>
	/// <remarks>One pair of surrounding quotes is stripped first (lpCmdLine keeps them). A bad value is logged as an error and that flag is dropped; call it after hb::logger::initialize.</remarks>
	inline server_address_overrides parse_server_address_flags(std::string_view cmd_line)
	{
		constexpr std::string_view whitespace = " \t\r\n";
		constexpr std::string_view host_flag = "--login-host";
		constexpr std::string_view login_port_flag = "--login-port";
		constexpr std::string_view game_port_flag = "--game-port";

		server_address_overrides overrides;
		while (true)
		{
			const auto start = cmd_line.find_first_not_of(whitespace);
			if (start == std::string_view::npos)
			{
				break;
			}
			cmd_line.remove_prefix(start);
			std::string_view token = cmd_line.substr(0, cmd_line.find_first_of(whitespace));
			cmd_line.remove_prefix(token.size());
			if (token.size() >= 2 && token.front() == '"' && token.back() == '"')
			{
				token = token.substr(1, token.size() - 2);
			}

			if (const auto host = flag_value(token, host_flag))
			{
				if (host->empty() || host->size() > server_host_max_length)
				{
					hb::logger::error("server address: invalid '{}', expected --login-host=HOST (1-{} characters); keeping the default",
						token, server_host_max_length);
				}
				else
				{
					overrides.login_host = std::string(*host);
				}
			}
			else if (const auto login_port = flag_value(token, login_port_flag))
			{
				if (const auto port = parse_server_port(login_port_flag, *login_port))
				{
					overrides.login_port = port;
				}
			}
			else if (const auto game_port = flag_value(token, game_port_flag))
			{
				if (const auto port = parse_server_port(game_port_flag, *game_port))
				{
					overrides.game_port = port;
				}
			}
		}
		return overrides;
	}
}

#endif
