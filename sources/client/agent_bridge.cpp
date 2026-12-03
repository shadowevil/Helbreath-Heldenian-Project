// agent_bridge.cpp: the debug-only agent command channel (HH-0037, HH-0038). See agent_bridge.h for the wire format.
#include "agent_bridge.h"

#ifdef DEF_CLAUDE_TESTING

#include "game.h"
#include "net_link.h"
#include "net_messages.h"
#include "network_message_manager.h"
#include "fixed_text.h"
#include "asset_library.h"
#include "action/action_controller.h"
#include "entity_updates.h"
#include "magic_casting_system.h"
#include "client_items.h"
#include "client_npc_config.h"
#include "game_mode_manager.h"
#include "screen_on_game.h"
#include "player.h"
#include "renderer.h"
#include "input.h"
#include "version.h"
#include "log.h"
#include "updater_file_ops.h" // hb::updater::get_exe_path, the client's existing cross-platform exe lookup
#include "window.h"
#include "ccontrols.h"
#include "dialog_box_manager.h"
#include "audio_manager.h"
#include "teleport_manager.h"
#include "weather_manager.h"
#include "cursor_target.h"
#include "action_id.h"
#include "game/action/action_def.h"
#include "owner_type.h"
#include "map_data.h"
#include "frame_trace.h"
#include "animation/animation_data.h"
#include "animation/tuning.h"
#include "build_item_manager.h"
#include "dialog_box_item_upgrade.h"
#include "dialog_box_manufacture.h"
#include "packet/shared_packets.h"
#include "packet/packet_entity.h"
#include "packet/packet_notify.h"
#include "packet_send_helpers.h"
#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <optional>
#include <format>
#include <fstream>
#include <iterator>
#include <limits>
#include <numeric>
#include <span>
#include <vector>

namespace hb::client
{
	constexpr std::size_t max_line_bytes = 64 * 1024;        // a request line longer than this drops the client
	constexpr std::size_t max_read_per_poll = 256 * 1024;    // bounds the work one update spends reading
	constexpr std::size_t max_outbound_bytes = 4 * 1024 * 1024; // a client that stops reading is dropped
	constexpr std::size_t max_deferred = 16;
	constexpr std::size_t max_screenshot_name = 96;
	constexpr std::uintmax_t screenshot_folder_cap = 20ull * 1024 * 1024; // d-028: SDL's 20 MB default
	constexpr auto screenshot_deadline = std::chrono::seconds(10); // no presented frame by then = an error
	constexpr char temp_prefix = '~'; // outside the name whitelist, so it never meets a real name
	constexpr int max_json_depth = 32;  // deeper values are refused: copy and dump of json recurse

	// UTF-8 for logs and replies; path::string() throws on Windows for names outside the code page
	static std::string path_utf8(const std::filesystem::path& path)
	{
		const std::u8string text = path.u8string();
		return std::string(reinterpret_cast<const char*>(text.data()), text.size());
	}

	static bool is_temp_name(const std::filesystem::path& path)
	{
		const auto& name = path.filename().native(); // wide on Windows, narrow elsewhere; no conversion
		return !name.empty() && name.front() == temp_prefix;
	}

	// The repo root is the first ancestor holding both sources/ and staged/, searched from the executable's
	// folder (game/client in a dev tree), then from the working directory; else <cwd>/build/screenshots
	static std::filesystem::path resolve_screenshot_dir()
	{
		std::error_code ec;
		const std::filesystem::path cwd = std::filesystem::current_path(ec);
		const std::string exe = hb::updater::get_exe_path();
		const std::array<std::filesystem::path, 2> starts = {
			exe.empty() ? std::filesystem::path{} : std::filesystem::path(exe).parent_path(), cwd};
		for (const std::filesystem::path& start : starts)
		{
			for (std::filesystem::path dir = start; !dir.empty(); dir = dir.parent_path())
			{
				if (std::filesystem::is_directory(dir / "sources", ec) && std::filesystem::is_directory(dir / "staged", ec))
				{
					return dir / "build" / "screenshots";
				}
				if (dir == dir.parent_path())
				{
					break;
				}
			}
		}
		return cwd / "build" / "screenshots";
	}

	static constexpr bool is_ascii_alnum(char c)
	{
		return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9');
	}

	static bool is_reserved_device_name(std::string_view stem)
	{
		// Windows refuses these as file names whatever the extension
		constexpr std::array<std::string_view, 4> plain = {"con", "prn", "aux", "nul"};
		std::string lower(stem);
		std::transform(lower.begin(), lower.end(), lower.begin(),
			[](char c) { return (c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : c; });
		if (std::find(plain.begin(), plain.end(), lower) != plain.end())
		{
			return true;
		}
		return lower.size() == 4 && (lower.starts_with("com") || lower.starts_with("lpt")) && lower[3] >= '1' && lower[3] <= '9';
	}

	// A bare file name: [A-Za-z0-9._-] only, ends in .png, no leading dot, no "..", no device name
	static bool valid_screenshot_name(std::string_view name)
	{
		constexpr std::string_view extension = ".png";
		if (name.size() <= extension.size() || name.size() > max_screenshot_name || name.front() == '.'
			|| !name.ends_with(extension) || name.find("..") != std::string_view::npos)
		{
			return false;
		}
		const bool allowed = std::all_of(name.begin(), name.end(), [](char c)
		{
			return is_ascii_alnum(c) || c == '.' || c == '_' || c == '-';
		});
		return allowed && !is_reserved_device_name(name.substr(0, name.find('.')));
	}

	// Width and height from the PNG signature and IHDR chunk; false if the file is not a PNG
	static bool read_png_size(const std::filesystem::path& path, std::uint32_t& width, std::uint32_t& height)
	{
		std::array<unsigned char, 24> header{};
		std::ifstream file(path, std::ios::binary);
		if (!file.read(reinterpret_cast<char*>(header.data()), header.size()))
		{
			return false;
		}
		constexpr std::array<unsigned char, 8> signature = {0x89, 'P', 'N', 'G', '\r', '\n', 0x1A, '\n'};
		if (!std::equal(signature.begin(), signature.end(), header.begin())
			|| header[12] != 'I' || header[13] != 'H' || header[14] != 'D' || header[15] != 'R')
		{
			return false;
		}
		const auto be32 = [&header](std::size_t at)
		{
			return (std::uint32_t{header[at]} << 24) | (std::uint32_t{header[at + 1]} << 16)
				| (std::uint32_t{header[at + 2]} << 8) | std::uint32_t{header[at + 3]};
		};
		width = be32(16);
		height = be32(20);
		return true;
	}

	static agent_bridge::json screen_id_or_null(const IGameScreen* screen)
	{
		if (screen == nullptr || screen->get_type_id() == nullptr)
		{
			return nullptr;
		}
		return screen->get_type_id();
	}

	// What takes input now: an overlay hides the base screen's controls (update_screens_impl suppresses it)
	static IGameScreen* input_surface()
	{
		IGameScreen* overlay = GameModeManager::get_active_overlay();
		return overlay != nullptr ? overlay : GameModeManager::get_active_screen();
	}

	static std::string screen_owner(const IGameScreen* screen)
	{
		return std::string("screen:") + (screen != nullptr && screen->get_type_id() != nullptr ? screen->get_type_id() : "none");
	}

	// the world screen is up with a player and a loaded map
	static bool in_world(CGame& game)
	{
		return game.on_game() != nullptr && game.m_player != nullptr && game.m_map_data != nullptr;
	}

	// characters, not bytes: count the UTF-8 lead bytes
	static std::size_t utf8_length(const std::string& text)
	{
		return static_cast<std::size_t>(std::count_if(text.begin(), text.end(),
			[](char c) { return (static_cast<unsigned char>(c) & 0xC0) != 0x80; }));
	}

	// The one dispatch table; ping's commands[] is built from it, so the list never drifts from the code
	const agent_bridge::command_entry agent_bridge::commands[] = {
		{"ping", &agent_bridge::run_ping, ""},
		{"get_state", &agent_bridge::run_get_state, ""},
		{"screenshot", &agent_bridge::run_screenshot, "name path"},
		{"probe_point", &agent_bridge::run_probe_point, "x y space"},
		{"mouse_move", &agent_bridge::run_mouse_move, "x y space timeout_ms"},
		{"click", &agent_bridge::run_click, "x y space button count shift ctrl timeout_ms"},
		{"mouse_down", &agent_bridge::run_mouse_down, "x y space button timeout_ms"},
		{"mouse_up", &agent_bridge::run_mouse_up, "x y space button timeout_ms"},
		{"wheel", &agent_bridge::run_wheel, "x y space notches timeout_ms"},
		{"key", &agent_bridge::run_key, "name shift ctrl alt repeat timeout_ms"},
		{"text", &agent_bridge::run_text, "value timeout_ms"},
		{"set_text", &agent_bridge::run_set_text, "value clear timeout_ms"},
		{"modifiers", &agent_bridge::run_modifiers, "shift ctrl alt timeout_ms"},
		{"wait_for", &agent_bridge::run_wait_for, "conditions timeout_ms since"},
		{"widgets", &agent_bridge::run_widgets, ""},
		{"widget_click", &agent_bridge::run_widget_click, "name button count shift ctrl timeout_ms"},
		{"journal_query", &agent_bridge::run_journal_query, "channels types exclude_types object_id message_contains from_ms to_ms after_seq before_seq max"},
		{"journal_drain", &agent_bridge::run_journal_drain, "channels types exclude_types object_id message_contains since max"},
		{"journal_config", &agent_bridge::run_journal_config, "channels capacity test_log"},
		{"entities", &agent_bridge::run_entities, "kinds radius max on_screen"},
		{"tile_to_screen", &agent_bridge::run_tile_to_screen, "x y"},
		{"walk_to", &agent_bridge::run_walk_to, "x y timeout_ms wait"},
		{"close_window", &agent_bridge::run_close_window, "name dialog_id"},
		{"set_audio", &agent_bridge::run_set_audio, "master music effects"},
		{"frame_trace", &agent_bridge::run_frame_trace, "action capacity max object_id"},
		{"anim_tune", &agent_bridge::run_anim_tune, "action object_id anim dir speed_pct loop paused frame path"},
		{"manufacture_test", &agent_bridge::run_manufacture_test, "action item_id item_count progress skill index"},
		{"dialog_test", &agent_bridge::run_dialog_test, "action points pending stones item role progress items"},
		{"motion_test", &agent_bridge::run_motion_test, "action dir run n allow_occupied resume dx dy short magic x y target_id attack_type move"},
		{"entity_test", &agent_bridge::run_entity_test, "action object_id ms frame x y radius"},
		{"effect_test", &agent_bridge::run_effect_test, "type sx sy dx dy frame"},
		{"weather_test", &agent_bridge::run_weather_test, "type"},
		{"send_packet", &agent_bridge::run_send_packet, "sub_type payload x y dir v1 v2 v3 v4 text msg_id msg_type hex"},
	};

	agent_bridge::agent_bridge()
		: m_acceptor(m_io), m_client(m_io)
	{
	}

	agent_bridge::~agent_bridge()
	{
		std::error_code ec;
		m_client.close(ec);
		m_acceptor.close(ec);
	}

	bool agent_bridge::start(std::uint16_t port)
	{
		try
		{
			static_cast<void>(agent_journal::get()); // brings the log observer up before the first command
			return open_listener(port);
		}
		catch (const std::exception& failure)
		{
			disable("start", failure.what());
		}
		catch (...)
		{
			disable("start", "unknown");
		}
		return false;
	}

	void agent_bridge::poll(CGame& active_game)
	{
		try
		{
			poll_client(active_game);
		}
		catch (const std::exception& failure)
		{
			disable("poll", failure.what());
		}
		catch (...)
		{
			disable("poll", "unknown");
		}
	}

	void agent_bridge::on_pre_present(hb::shared::render::IRenderer& renderer)
	{
		try
		{
			capture_due(renderer);
		}
		catch (const std::exception& failure)
		{
			disable("capture", failure.what());
		}
		catch (...)
		{
			disable("capture", "unknown");
		}
	}

	void agent_bridge::frame_presented()
	{
		try
		{
			advance_on_frame();
		}
		catch (const std::exception& failure)
		{
			disable("frame", failure.what());
		}
		catch (...)
		{
			disable("frame", "unknown");
		}
	}

	void agent_bridge::disable(std::string_view where, std::string_view what)
	{
		hb::logger::warn("agent bridge: {} failed ({}) - bridge disabled", where, what);
		try
		{
			release_held(); // nothing the bridge pressed stays down
		}
		catch (...)
		{
		}
		m_jobs.clear();
		std::error_code ignored;
		m_client.close(ignored);
		m_acceptor.close(ignored);
		m_listening = false;
		m_connected = false;
		m_inbound.clear();
		m_outbound.clear();
		m_deferred.clear();
	}

	bool agent_bridge::open_listener(std::uint16_t port)
	{
		// Opened and bound by hand: the endpoint constructor would set reuse_address, which on Windows lets a
		// second process bind the same port
		const asio::ip::tcp::endpoint endpoint(asio::ip::address_v4::loopback(), port);
		std::error_code ec;
		m_acceptor.open(endpoint.protocol(), ec);
		if (!ec)
		{
			m_acceptor.bind(endpoint, ec);
		}
		if (!ec)
		{
			m_acceptor.listen(asio::socket_base::max_listen_connections, ec);
		}
		if (!ec)
		{
			m_acceptor.non_blocking(true, ec);
		}
		if (ec)
		{
			hb::logger::warn("agent bridge: could not listen on 127.0.0.1:{} ({}) - bridge disabled", port, ec.message());
			std::error_code ignored;
			m_acceptor.close(ignored);
			return false;
		}
		m_listening = true;

		m_screenshot_dir = resolve_screenshot_dir();
		std::filesystem::create_directories(m_screenshot_dir, ec);
		// a temporary left by a crash mid-save would otherwise sit there forever
		for (std::filesystem::directory_iterator it(m_screenshot_dir, ec), end; !ec && it != end; it.increment(ec))
		{
			std::error_code entry_ec;
			if (it->is_regular_file(entry_ec) && it->path().extension() == ".png" && is_temp_name(it->path()))
			{
				std::filesystem::remove(it->path(), entry_ec);
			}
		}
		hb::logger::log("agent bridge: listening on 127.0.0.1:{} (debug testing hook), screenshots in {}", port,
			path_utf8(m_screenshot_dir));
		return true;
	}

	void agent_bridge::poll_client(CGame& active_game)
	{
		if (!m_listening)
		{
			return;
		}
		if (m_handler == nullptr)
		{
			// the exact handler and window SFMLWindow delivers real events to
			m_window = active_game.get_window();
			m_handler = m_window != nullptr ? m_window->get_event_handler() : nullptr;
		}
		if (!m_connected)
		{
			accept_client();
			if (!m_connected)
			{
				return;
			}
		}
		if (!read_client())
		{
			return;
		}

		// walk the buffer by offset and erase the consumed part once: per-line erases are quadratic
		const std::string inbound = std::move(m_inbound);
		m_inbound.clear();
		std::size_t start = 0;
		for (std::size_t newline = inbound.find('\n'); m_connected && newline != std::string::npos;
			newline = inbound.find('\n', start))
		{
			std::string_view line(inbound.data() + start, newline - start);
			start = newline + 1;
			if (!line.empty() && line.back() == '\r')
			{
				line.remove_suffix(1); // tolerate CRLF from a line-oriented client
			}
			if (line.size() > max_line_bytes)
			{
				queue_reply(nullptr, {}, std::format("request line exceeds {} bytes", max_line_bytes));
			}
			else if (!line.empty())
			{
				dispatch_line(line, active_game);
			}
		}
		if (!m_connected)
		{
			return;
		}
		m_inbound.assign(inbound, std::min(start, inbound.size()));
		if (m_inbound.size() > max_line_bytes)
		{
			queue_reply(nullptr, {}, std::format("request line exceeds {} bytes", max_line_bytes));
			flush_outbound();
			drop_client("request line over the cap - dropping client");
			return;
		}

		advance_input(active_game);
		settle_waits(active_game);
		settle_walk(active_game);
		expire_deferred();
		flush_outbound();
	}

	void agent_bridge::capture_due(hb::shared::render::IRenderer& renderer)
	{
		if (!m_connected || m_deferred.empty())
		{
			return;
		}
		// take the list first: a capture failure can queue a reply that drops the client and clears it
		std::vector<deferred_reply> due;
		std::erase_if(m_deferred, [&due](deferred_reply& pending)
		{
			if (pending.kind != deferred_kind::screenshot)
			{
				return false;
			}
			due.push_back(std::move(pending));
			return true;
		});
		for (const deferred_reply& pending : due)
		{
			if (!m_connected)
			{
				break; // a reply backlog dropped the client: nobody is left to answer
			}
			json result = json::object();
			std::string error;
			capture_screenshot(renderer, pending.file_name, result, error);
			queue_reply(pending.id, result, error);
		}
		flush_outbound();
	}

	void agent_bridge::accept_client()
	{
		std::error_code ec;
		m_acceptor.accept(m_client, ec);
		if (ec)
		{
			return; // would_block: nobody is waiting
		}
		// set on the accepted socket itself; it is not inherited from the acceptor everywhere
		m_client.non_blocking(true, ec);
		if (!ec)
		{
			m_client.set_option(asio::ip::tcp::no_delay(true), ec);
		}
		if (ec)
		{
			std::error_code ignored;
			m_client.close(ignored);
			return;
		}
		m_connected = true;
		m_inbound.clear();
		m_outbound.clear();
		m_deferred.clear(); // a fresh connection inherits nothing from the last one
		hb::logger::log("agent bridge: client connected");
	}

	bool agent_bridge::read_client()
	{
		std::array<char, 16 * 1024> buffer{};
		std::size_t total = 0;
		while (total < max_read_per_poll)
		{
			std::error_code ec;
			const std::size_t bytes = m_client.read_some(asio::buffer(buffer), ec);
			if (ec == asio::error::would_block || ec == asio::error::try_again)
			{
				break;
			}
			if (ec || bytes == 0)
			{
				drop_client("client disconnected");
				return false;
			}
			m_inbound.append(buffer.data(), bytes);
			total += bytes;
		}
		return true;
	}

	void agent_bridge::dispatch_line(std::string_view line, CGame& active_game)
	{
		// The parser itself is iterative; a container deeper than the limit is skipped, never stored, so the
		// request copied and dumped below stays shallow
		bool too_deep = false;
		const json::parser_callback_t depth_limit = [&too_deep](int depth, json::parse_event_t event, json&)
		{
			if ((event == json::parse_event_t::object_start || event == json::parse_event_t::array_start)
				&& depth >= max_json_depth)
			{
				too_deep = true;
				return false;
			}
			return true;
		};
		const json request = json::parse(line, depth_limit, false);
		if (request.is_discarded())
		{
			queue_reply(nullptr, {}, "invalid JSON");
			return;
		}
		if (too_deep)
		{
			queue_reply(nullptr, {}, std::format("request nests deeper than {} levels", max_json_depth));
			return;
		}
		if (!request.is_object())
		{
			queue_reply(nullptr, {}, "request must be a JSON object");
			return;
		}
		const json id = request.value("id", json(nullptr));
		if (!id.is_null() && !id.is_string() && !id.is_number())
		{
			queue_reply(nullptr, {}, "id must be a string, a number or null");
			return;
		}

		const auto cmd = request.find("cmd");
		if (cmd == request.end() || !cmd->is_string())
		{
			queue_reply(id, {}, "request needs a string 'cmd'");
			return;
		}
		json args = json::object();
		if (const auto found = request.find("args"); found != request.end() && !found->is_null())
		{
			if (!found->is_object())
			{
				queue_reply(id, {}, "args must be an object");
				return;
			}
			args = *found;
		}

		const std::string& name = cmd->get_ref<const std::string&>();
		const auto entry = std::find_if(std::begin(commands), std::end(commands),
			[&name](const command_entry& candidate) { return candidate.name == name; });
		if (entry == std::end(commands))
		{
			queue_reply(id, {}, "unknown cmd: " + name.substr(0, 64));
			return;
		}

		// a misspelt key (channel for channels) must not be ignored: the command would run unfiltered
		for (const auto& [key, value] : args.items())
		{
			bool known = false;
			for (std::size_t at = 0; at < entry->arg_keys.size() && !known;)
			{
				const std::size_t end = std::min(entry->arg_keys.find(' ', at), entry->arg_keys.size());
				known = entry->arg_keys.substr(at, end - at) == key;
				at = end + 1;
			}
			if (!known)
			{
				queue_reply(id, {}, std::format("unknown argument '{}' for {}", key.substr(0, 64), entry->name));
				return;
			}
		}

		json result = json::object();
		std::string error;
		try
		{
			if (!(this->*(entry->run))(id, args, active_game, result, error))
			{
				return; // deferred: answered on a later frame
			}
		}
		catch (const std::exception& failure)
		{
			// the backstop: a command must never unwind into the frame loop
			result = json::object();
			error = std::format("command '{}' failed: {}", entry->name, failure.what());
		}
		queue_reply(id, result, error);
	}

	void agent_bridge::queue_reply(const json& id, const json& result, const std::string& error)
	{
		if (!m_connected)
		{
			return;
		}
		json reply;
		reply["id"] = id;
		reply["ok"] = error.empty();
		if (error.empty())
		{
			reply["result"] = result.is_null() ? json::object() : result;
		}
		else
		{
			reply["error"] = error;
		}
		// replace: a legacy name in a non-UTF-8 code page must not throw out of the frame loop
		m_outbound += reply.dump(-1, ' ', false, json::error_handler_t::replace);
		m_outbound += '\n';
		if (m_outbound.size() > max_outbound_bytes)
		{
			drop_client("reply backlog over the cap - dropping client");
		}
	}

	bool agent_bridge::flush_outbound()
	{
		while (m_connected && !m_outbound.empty())
		{
			std::error_code ec;
			const std::size_t bytes = m_client.write_some(asio::buffer(m_outbound), ec);
			if (ec == asio::error::would_block || ec == asio::error::try_again)
			{
				return true; // the rest goes on the next poll
			}
			if (ec)
			{
				drop_client("reply send failed - dropping client");
				return false;
			}
			m_outbound.erase(0, bytes);
		}
		return m_connected;
	}

	void agent_bridge::drop_client(std::string_view reason)
	{
		hb::logger::log("agent bridge: {}", reason);
		std::error_code ignored;
		m_client.close(ignored);
		m_connected = false;
		m_inbound.clear();
		m_outbound.clear();
		// a deferred reply sent into a new connection would answer a request that client never made
		m_deferred.clear();
		// and nothing the bridge pressed stays down for the next one
		m_jobs.clear();
		m_walk.reset();
		release_held();
	}

	void agent_bridge::expire_deferred()
	{
		// screenshots only: a wait that times out is an ordinary outcome, answered by settle_waits
		const clock::time_point now = clock::now();
		std::vector<json> expired;
		std::erase_if(m_deferred, [&](const deferred_reply& pending)
		{
			if (pending.kind != deferred_kind::screenshot || pending.deadline > now)
			{
				return false;
			}
			expired.push_back(pending.id);
			return true;
		});
		for (const json& id : expired)
		{
			queue_reply(id, {}, std::format("no frame was presented within {} s (minimized?)", screenshot_deadline.count()));
		}
	}

	//-------------------------------------------------------------------------
	// commands
	//-------------------------------------------------------------------------

	bool agent_bridge::run_ping(const json&, const json&, CGame&, json& result, std::string&)
	{
		namespace version = hb::shared::version;
		result["pong"] = true;
		result["build"] = version::version_string(version::component::client);
		result["release"] = version::release_version(version::component::client);
		result["channel"] = version::channel_name();
		result["build_id"] = version::build_id();
		result["source_clean"] = version::source_clean();
		result["commit"] = version::commit_sha();
		result["protocol_version"] = version::protocol_version;
		result["bridge_protocol"] = bridge_protocol;
		json names = json::array();
		for (const command_entry& entry : commands)
		{
			names.push_back(entry.name);
		}
		result["commands"] = std::move(names);
		return true;
	}

	bool agent_bridge::run_get_state(const json&, const json&, CGame& active_game, json& result, std::string&)
	{
		result = state_snapshot(active_game);
		return true;
	}

	agent_bridge::json agent_bridge::state_snapshot(CGame& active_game) const
	{
		// read-only; flat keys, because wait_for reads top-level keys only
		json result;
		result["screen"] = screen_id_or_null(GameModeManager::get_active_screen());
		result["overlay"] = screen_id_or_null(GameModeManager::get_active_overlay());
		result["transitioning"] = GameModeManager::is_transitioning();
		result["mouse_x"] = hb::shared::input::get_mouse_x(); // UI units (800x600 design space)
		result["mouse_y"] = hb::shared::input::get_mouse_y();
		if (const auto* window = active_game.get_window())
		{
			result["window_w"] = window->get_width();
			result["window_h"] = window->get_height();
		}

		Screen_OnGame* on_game = active_game.on_game();
		result["in_world"] = on_game != nullptr && active_game.m_player != nullptr;
		if (on_game != nullptr && active_game.m_player != nullptr)
		{
			result["character"] = active_game.m_player->m_player_name;
			result["player_x"] = active_game.m_player->m_player_x;
			result["player_y"] = active_game.m_player->m_player_y;
			result["map"] = active_game.m_map_name;
			result["hp"] = active_game.m_player->m_hp;
			result["mp"] = active_game.m_player->m_mp;
			result["sp"] = active_game.m_player->m_sp;
			result["level"] = active_game.m_player->m_level;
			// the object under the pointer (CursorTarget's focus), as the cursor and the HUD see it
			if (CursorTarget::has_focused_object())
			{
				result["target"] = {{"name", CursorTarget::get_focused_name()},
					{"x", CursorTarget::get_focused_map_x()}, {"y", CursorTarget::get_focused_map_y()}};
			}
			else
			{
				result["target"] = nullptr;
			}
			const int top = on_game->get_dialog_box_manager().get_top_id();
			result["top_dialog"] = top != 0 ? json(top) : json(nullptr);
		}

		// focus on a screen that exposes its CControls (the overlay first: it takes the input). Field text never
		// leaves the client; a masked field reports neither its text nor its length.
		IGameScreen* front = input_surface();
		cc::control_collection* controls = front != nullptr ? front->agent_controls() : nullptr;
		result["focus_id"] = nullptr;
		if (controls != nullptr)
		{
			const int focused = controls->focused_id();
			result["focus_id"] = focused >= 0 ? json(focused) : json(nullptr); // -1 = nothing focused
			if (const auto* field = dynamic_cast<const cc::text_input*>(controls->find(focused)))
			{
				result["focus_masked"] = field->is_hidden();
				if (!field->is_hidden())
				{
					result["focus_text_length"] = utf8_length(field->text());
				}
			}
		}

		result["latch_shift"] = m_latch_shift;
		result["latch_ctrl"] = m_latch_ctrl;
		result["latch_alt"] = m_latch_alt;
		result["input_pending"] = m_jobs.size();
		return result;
	}

	bool agent_bridge::run_screenshot(const json& id, const json& args, CGame&, json&, std::string& error)
	{
		if (args.contains("path"))
		{
			error = "screenshot takes 'name', a bare file name saved under build/screenshots/; 'path' is refused";
			return true;
		}
		const auto name = args.find("name");
		if (name == args.end() || !name->is_string())
		{
			error = "screenshot requires a string 'name'";
			return true;
		}
		const std::string& file_name = name->get_ref<const std::string&>();
		if (!valid_screenshot_name(file_name))
		{
			error = std::format("invalid name: a bare file name of [A-Za-z0-9._-], at most {} characters, ending in .png",
				max_screenshot_name);
			return true;
		}
		if (m_deferred.size() >= max_deferred)
		{
			error = "too many requests pending";
			return true;
		}
		// captured just before the next present, then answered
		m_deferred.push_back(deferred_reply{.id = id, .kind = deferred_kind::screenshot, .file_name = file_name,
			.deadline = clock::now() + screenshot_deadline});
		return false;
	}

	void agent_bridge::capture_screenshot(hb::shared::render::IRenderer& renderer, const std::string& file_name,
		json& result, std::string& error)
	{
		const std::filesystem::path final_path = m_screenshot_dir / file_name;
		// the temporary keeps the .png suffix: the image writer picks its format from the extension
		const std::filesystem::path temp_path = m_screenshot_dir / (temp_prefix + file_name);
		std::error_code ec;
		std::filesystem::create_directories(m_screenshot_dir, ec);
		const bool overwritten = std::filesystem::exists(final_path, ec);
		// the renderer takes a narrow path, which cannot name a folder outside the code page on Windows
		std::string narrow_temp;
		try
		{
			narrow_temp = temp_path.string();
		}
		catch (const std::exception&)
		{
			error = "the screenshot folder cannot be named in the system code page: " + path_utf8(m_screenshot_dir);
			return;
		}
		if (!renderer.screenshot(narrow_temp.c_str()))
		{
			std::filesystem::remove(temp_path, ec);
			error = "the renderer could not capture the frame";
			return;
		}
		// rename into place so a reader polling for the name never sees half a file
		std::filesystem::rename(temp_path, final_path, ec);
		if (ec)
		{
			std::error_code ignored;
			std::filesystem::remove(temp_path, ignored);
			error = "could not move the screenshot into place: " + ec.message();
			return;
		}
		std::uint32_t width = 0;
		std::uint32_t height = 0;
		if (!read_png_size(final_path, width, height))
		{
			error = "the saved file is not a readable PNG";
			return;
		}
		result["name"] = file_name;
		result["bytes"] = std::filesystem::file_size(final_path, ec);
		result["width"] = width;
		result["height"] = height;
		result["overwritten"] = overwritten;
		enforce_folder_cap(final_path);
	}

	void agent_bridge::enforce_folder_cap(const std::filesystem::path& keep)
	{
		struct shot
		{
			std::filesystem::path path;
			std::filesystem::file_time_type written;
			std::uintmax_t bytes;
		};
		std::vector<shot> shots;
		std::uintmax_t total = 0;
		std::error_code ec;
		for (std::filesystem::directory_iterator it(m_screenshot_dir, ec), end; !ec && it != end; it.increment(ec))
		{
			const std::filesystem::path& path = it->path();
			std::error_code entry_ec;
			if (!it->is_regular_file(entry_ec) || path.extension() != ".png" || is_temp_name(path))
			{
				continue;
			}
			const std::uintmax_t bytes = it->file_size(entry_ec);
			if (entry_ec)
			{
				continue; // unreadable size: neither counted nor deleted
			}
			const auto written = it->last_write_time(entry_ec);
			total += bytes;
			if (path != keep && !entry_ec)
			{
				shots.push_back(shot{path, written, bytes});
			}
		}
		std::sort(shots.begin(), shots.end(), [](const shot& a, const shot& b) { return a.written < b.written; });
		for (const shot& oldest : shots)
		{
			if (total <= screenshot_folder_cap)
			{
				break;
			}
			if (std::filesystem::remove(oldest.path, ec))
			{
				total -= oldest.bytes;
			}
		}
	}

	//-------------------------------------------------------------------------
	// input (HH-0038)
	//-------------------------------------------------------------------------

	constexpr std::size_t max_jobs = 16;
	constexpr std::size_t max_text_bytes = 256;
	// CControls reads at most this many typed characters per update, so a text step carries no more
	constexpr std::size_t chars_per_step = static_cast<std::size_t>(cc::input_state::max_typed_chars);
	constexpr int max_coordinate = 16384;
	constexpr int default_job_timeout_ms = 10000;
	constexpr int default_wait_timeout_ms = 5000;
	constexpr int max_timeout_ms = 60000;
	constexpr std::size_t max_waits = 8;
	constexpr std::size_t max_wait_conditions = 16;
	constexpr int max_wheel_notches = 20;
	constexpr int wheel_delta_per_notch = 120; // as SFMLWindow converts a wheel step
	constexpr std::uint32_t text_char_message = 0x0102; // the WM_CHAR-style id SFMLWindow passes to on_text_input

	namespace bridge_keys
	{
		struct key_name
		{
			std::string_view name;
			KeyCode code;
		};
	}

	// SDL's names (lowercase); single letters, digits and f1-f12 are derived in key_from_name
	constexpr std::array named_keys = {
		bridge_keys::key_name{"up", KeyCode::Up}, bridge_keys::key_name{"down", KeyCode::Down}, bridge_keys::key_name{"left", KeyCode::Left},
		bridge_keys::key_name{"right", KeyCode::Right}, bridge_keys::key_name{"enter", KeyCode::Enter}, bridge_keys::key_name{"escape", KeyCode::Escape},
		bridge_keys::key_name{"backspace", KeyCode::Backspace}, bridge_keys::key_name{"delete", KeyCode::Delete},
		bridge_keys::key_name{"home", KeyCode::Home}, bridge_keys::key_name{"end", KeyCode::End}, bridge_keys::key_name{"tab", KeyCode::Tab},
		bridge_keys::key_name{"space", KeyCode::Space}, bridge_keys::key_name{"insert", KeyCode::Insert},
		bridge_keys::key_name{"page_up", KeyCode::PageUp}, bridge_keys::key_name{"page_down", KeyCode::PageDown},
		bridge_keys::key_name{"plus", KeyCode::Equal}, bridge_keys::key_name{"minus", KeyCode::Hyphen}, bridge_keys::key_name{"grave", KeyCode::Grave},
		bridge_keys::key_name{"shift", KeyCode::LShift}, bridge_keys::key_name{"ctrl", KeyCode::LControl}, bridge_keys::key_name{"alt", KeyCode::LAlt},
	};

	static std::optional<KeyCode> key_from_name(std::string_view name)
	{
		if (name.size() == 1)
		{
			const char c = name.front();
			if (c >= 'a' && c <= 'z')
			{
				return static_cast<KeyCode>(c - 'a' + 'A');
			}
			if (c >= '0' && c <= '9')
			{
				return static_cast<KeyCode>(c);
			}
		}
		if (name.size() >= 2 && name.size() <= 3 && name.front() == 'f')
		{
			int number = 0;
			const auto [end, ec] = std::from_chars(name.data() + 1, name.data() + name.size(), number);
			if (ec == std::errc{} && end == name.data() + name.size() && number >= 1 && number <= 12)
			{
				return static_cast<KeyCode>(static_cast<int>(KeyCode::F1) + number - 1);
			}
		}
		for (const bridge_keys::key_name& known : named_keys)
		{
			if (known.name == name)
			{
				return known.code;
			}
		}
		return std::nullopt;
	}

	// UTF-8 to code points; false on malformed or overlong input, a surrogate, or a control character
	static bool decode_text(std::string_view text, std::vector<std::uint32_t>& out)
	{
		for (std::size_t i = 0; i < text.size();)
		{
			const auto lead = static_cast<unsigned char>(text[i]);
			std::uint32_t cp = 0;
			std::size_t length = 0;
			std::uint32_t minimum = 0;
			if (lead < 0x80)
			{
				cp = lead;
				length = 1;
			}
			else if ((lead & 0xE0) == 0xC0)
			{
				cp = lead & 0x1Fu;
				length = 2;
				minimum = 0x80;
			}
			else if ((lead & 0xF0) == 0xE0)
			{
				cp = lead & 0x0Fu;
				length = 3;
				minimum = 0x800;
			}
			else if ((lead & 0xF8) == 0xF0)
			{
				cp = lead & 0x07u;
				length = 4;
				minimum = 0x10000;
			}
			else
			{
				return false;
			}
			if (i + length > text.size())
			{
				return false;
			}
			for (std::size_t j = 1; j < length; ++j)
			{
				const auto next = static_cast<unsigned char>(text[i + j]);
				if ((next & 0xC0) != 0x80)
				{
					return false;
				}
				cp = (cp << 6) | (next & 0x3Fu);
			}
			if (cp < minimum || cp < 32 || cp == 127 || (cp >= 0x80 && cp < 0xA0) || (cp >= 0xD800 && cp <= 0xDFFF)
				|| cp > 0x10FFFF)
			{
				return false;
			}
			out.push_back(cp);
			i += length;
		}
		return true;
	}

	static bool read_bool(const agent_bridge::json& args, std::string_view key, bool& out, std::string& error)
	{
		const auto found = args.find(key);
		if (found == args.end() || found->is_null())
		{
			return true;
		}
		if (!found->is_boolean())
		{
			error = std::format("'{}' must be a boolean", key);
			return false;
		}
		out = found->get<bool>();
		return true;
	}

	static bool read_int(const agent_bridge::json& args, std::string_view key, bool required, int low, int high, int& out,
		std::string& error)
	{
		const auto found = args.find(key);
		if (found == args.end() || found->is_null())
		{
			if (required)
			{
				error = std::format("'{}' is required", key);
			}
			return !required;
		}
		// an unsigned value above INT64_MAX would wrap negative through get<int64_t>, so it is checked as unsigned
		const bool in_range = found->is_number_unsigned()
			? high >= 0 && found->get<std::uint64_t>() <= static_cast<std::uint64_t>(high)
				&& (low <= 0 || found->get<std::uint64_t>() >= static_cast<std::uint64_t>(low))
			: found->is_number_integer() && found->get<std::int64_t>() >= low && found->get<std::int64_t>() <= high;
		if (!in_range)
		{
			error = std::format("'{}' must be an integer in {}..{}", key, low, high);
			return false;
		}
		out = found->get<int>();
		return true;
	}

	static bool read_button(const agent_bridge::json& args, int& button, std::string& error)
	{
		button = hb::shared::input::MouseButton::Left;
		const auto found = args.find("button");
		if (found == args.end() || found->is_null())
		{
			return true;
		}
		const std::string name = found->is_string() ? found->get<std::string>() : std::string{};
		if (name == "left")
		{
			return true;
		}
		if (name == "right")
		{
			button = hb::shared::input::MouseButton::Right;
			return true;
		}
		if (name == "middle")
		{
			button = hb::shared::input::MouseButton::Middle;
			return true;
		}
		error = "'button' must be left, right or middle";
		return false;
	}

	// x and y, and whether they are window pixels ("space": "window") rather than UI units (the default)
	static bool read_point(const agent_bridge::json& args, int& x, int& y, bool& window_space, std::string& error)
	{
		if (!read_int(args, "x", true, -max_coordinate, max_coordinate, x, error)
			|| !read_int(args, "y", true, -max_coordinate, max_coordinate, y, error))
		{
			return false;
		}
		const auto space = args.find("space");
		window_space = space != args.end() && *space == "window";
		if (window_space || space == args.end() || space->is_null() || *space == "ui" || *space == "logical")
		{
			return true;
		}
		error = "'space' must be ui or window";
		return false;
	}

	bool agent_bridge::resolve_xy(const json& args, CGame&, int& x, int& y, std::string& error) const
	{
		bool window_space = false;
		if (!read_point(args, x, y, window_space, error))
		{
			return false;
		}
		if (window_space)
		{
			if (m_window == nullptr)
			{
				error = "no window to map window pixels through";
				return false;
			}
			m_window->window_to_ui(x, y, x, y); // the mapping real mouse input uses, clamp included
		}
		else if (m_window != nullptr)
		{
			m_window->clamp_ui(x, y); // a UI point reaches only as far as a real mouse can
		}
		return true;
	}

	bool agent_bridge::read_job_timeout(const json& args, std::chrono::milliseconds& timeout, std::string& error) const
	{
		// counted from when the job reaches the front of the queue, not from when it was queued
		int timeout_ms = default_job_timeout_ms;
		if (!read_int(args, "timeout_ms", false, 1, max_timeout_ms, timeout_ms, error))
		{
			return false;
		}
		timeout = std::chrono::milliseconds(timeout_ms);
		return true;
	}

	bool agent_bridge::enqueue(const json& id, input_job job, std::string& error)
	{
		if (m_handler == nullptr)
		{
			error = "the window has no event handler to inject into";
			return false;
		}
		if (m_jobs.size() >= max_jobs)
		{
			error = "too many input commands pending";
			return false;
		}
		job.id = id;
		m_jobs.push_back(std::move(job));
		return true;
	}

	void agent_bridge::modifier_steps(bool shift, bool ctrl, bool alt, bool press, std::vector<input_step>& steps) const
	{
		// a modifier already latched stays as the latch has it
		const step_kind kind = press ? step_kind::key_down : step_kind::key_up;
		if (shift && !m_latch_shift)
		{
			steps.push_back(input_step{.kind = kind, .key = KeyCode::LShift});
		}
		if (ctrl && !m_latch_ctrl)
		{
			steps.push_back(input_step{.kind = kind, .key = KeyCode::LControl});
		}
		if (alt && !m_latch_alt)
		{
			steps.push_back(input_step{.kind = kind, .key = KeyCode::LAlt});
		}
	}

	void agent_bridge::advance_input(CGame& active_game)
	{
		if (m_jobs.empty() || m_handler == nullptr)
		{
			return;
		}
		input_job& job = m_jobs.front();
		if (!job.started)
		{
			job.started = true;
			job.deadline = clock::now() + job.timeout;
		}
		if (clock::now() >= job.deadline)
		{
			const bool transitioning = GameModeManager::is_transitioning();
			const json id = job.id;
			m_jobs.pop_front();
			release_held();
			queue_reply(id, {}, transitioning ? "input timed out waiting for a screen transition to end"
				: "input timed out waiting for presented frames");
			return;
		}
		// a real mouse over the window moves the cursor too; re-assert the job's position every update
		if (job.pointer && job.next > 0)
		{
			m_handler->on_mouse_move(job.pointer_x, job.pointer_y);
		}
		if (job.next >= job.steps.size() || !m_frame_since_step)
		{
			return;
		}
		const input_step& step = job.steps[job.next];
		// input is suppressed while a screen fades: hold presses until it ends, but never hold a release
		const bool release = step.kind == step_kind::button_up || step.kind == step_kind::key_up;
		if (GameModeManager::is_transitioning() && !release)
		{
			return;
		}
		if (!job.widget.empty() && (job.next == 0 || step.kind == step_kind::button_down))
		{
			// a widget click aims where the widget is NOW: the queue may run it after a transition or a re-layout
			int x = 0;
			int y = 0;
			bool enabled = true;
			std::string why;
			if (!widget_centre(active_game, job.widget, x, y, enabled, why))
			{
				const json id = job.id;
				const std::string error = "widget_stale: " + why;
				m_jobs.pop_front();
				release_held();
				queue_reply(id, {}, error);
				return;
			}
			for (std::size_t i = job.next; i < job.steps.size(); ++i)
			{
				job.steps[i].x = x;
				job.steps[i].y = y;
			}
			job.pointer_x = x;
			job.pointer_y = y;
			job.result["x"] = x;
			job.result["y"] = y;
		}
		if (job.report_front && step.kind == job.front_step)
		{
			// taken before the press runs: a press can change the screen, and the queue can run later than it was asked
			job.result["consumed_by"] = front_at(active_game, step.x, step.y);
			const json& reached = job.result["consumed_by"];
			journal_record(journal_channel::ui_window, "click_consumed", [&](journal_fields& fields)
			{
				fields.add("x", step.x).add("y", step.y).add("kind", reached.value("kind", std::string{}))
					.add("owner", reached.value("owner", std::string{})).add("name", reached.value("name", std::string{}));
			});
		}
		execute(step);
		if (step.kind == step_kind::move)
		{
			job.pointer_x = step.x;
			job.pointer_y = step.y;
		}
		++job.next;
		m_frame_since_step = false;
	}

	void agent_bridge::advance_on_frame()
	{
		m_frame_since_step = true;
		if (m_jobs.empty() || m_jobs.front().next < m_jobs.front().steps.size())
		{
			return;
		}
		// the frame after the last step is on screen, so a follow-up get_state or screenshot sees the effect
		const input_job done = std::move(m_jobs.front());
		m_jobs.pop_front();
		queue_reply(done.id, done.result, {});
		flush_outbound();
	}

	void agent_bridge::execute(const input_step& step)
	{
		switch (step.kind)
		{
		case step_kind::move:
			m_handler->on_mouse_move(step.x, step.y);
			m_last_x = step.x;
			m_last_y = step.y;
			break;
		case step_kind::button_down:
			m_handler->on_mouse_button_down(step.button, step.x, step.y);
			m_held_buttons.insert(step.button);
			m_last_x = step.x;
			m_last_y = step.y;
			break;
		case step_kind::button_up:
			m_handler->on_mouse_button_up(step.button, step.x, step.y);
			m_held_buttons.erase(step.button);
			break;
		case step_kind::wheel:
			m_handler->on_mouse_wheel(step.delta, step.x, step.y);
			break;
		case step_kind::key_down:
			m_handler->on_key_down(step.key);
			m_held_keys.insert(step.key);
			break;
		case step_kind::key_up:
			m_handler->on_key_up(step.key);
			m_held_keys.erase(step.key);
			break;
		case step_kind::chars:
			for (const std::uint32_t cp : step.chars)
			{
				m_handler->on_text_input(m_window->get_handle(), text_char_message, cp, 0);
			}
			break;
		case step_kind::settle:
			break;
		}
	}

	void agent_bridge::release_held()
	{
		if (m_handler != nullptr)
		{
			for (const int button : m_held_buttons)
			{
				m_handler->on_mouse_button_up(button, m_last_x, m_last_y);
			}
			for (const KeyCode key : m_held_keys)
			{
				m_handler->on_key_up(key);
			}
		}
		m_held_buttons.clear();
		m_held_keys.clear();
		m_latch_shift = false;
		m_latch_ctrl = false;
		m_latch_alt = false;
	}

	bool agent_bridge::run_probe_point(const json&, const json& args, CGame& active_game, json& result,
		std::string& error)
	{
		int x = 0;
		int y = 0;
		bool from_window = false;
		if (!read_point(args, x, y, from_window, error))
		{
			return true;
		}
		if (m_window == nullptr)
		{
			error = "no window";
			return true;
		}
		int ui_x = x;
		int ui_y = y;
		int window_x = x;
		int window_y = y;
		if (from_window)
		{
			m_window->window_to_ui(x, y, ui_x, ui_y);
		}
		else
		{
			m_window->ui_to_window(x, y, window_x, window_y);
		}
		result["logical"] = {ui_x, ui_y};
		result["window"] = {window_x, window_y};
		result["window_size"] = {m_window->get_width(), m_window->get_height()};
		if (active_game.m_Renderer != nullptr)
		{
			const hb::shared::geometry::GamePoint world = active_game.m_Renderer->ui_to_world({ui_x, ui_y});
			result["world"] = {world.x, world.y};
		}
		result["front"] = front_at(active_game, ui_x, ui_y);
		int tile_x = 0;
		int tile_y = 0;
		if (in_world(active_game) && tile_at_ui(active_game, ui_x, ui_y, tile_x, tile_y))
		{
			result["tile"] = {tile_x, tile_y};
			result["object"] = nullptr;
			result["item"] = nullptr;
			const int cell_x = tile_x - active_game.m_map_data->m_pivot_x;
			const int cell_y = tile_y - active_game.m_map_data->m_pivot_y;
			if (cell_x >= 0 && cell_y >= 0 && cell_x < hb::client::config::MapDataSizeX && cell_y < hb::client::config::MapDataSizeY)
			{
				std::vector<std::pair<std::pair<int, int>, json>> rows;
				cell_rows(active_game, cell_x, cell_y, rows);
				for (auto& entry : rows)
				{
					json& slot = entry.second["kind"] == "item" ? result["item"] : result["object"];
					if (slot.is_null())
					{
						slot = std::move(entry.second);
					}
				}
			}
		}
		return true;
	}

	bool agent_bridge::run_mouse_move(const json& id, const json& args, CGame& active_game, json&, std::string& error)
	{
		input_job job;
		int x = 0;
		int y = 0;
		if (!resolve_xy(args, active_game, x, y, error) || !read_job_timeout(args, job.timeout, error))
		{
			return true;
		}
		job.steps.push_back(input_step{.kind = step_kind::move, .x = x, .y = y});
		job.pointer = true;
		job.pointer_x = x;
		job.pointer_y = y;
		job.result = {{"x", x}, {"y", y}};
		return !enqueue(id, std::move(job), error);
	}

	bool agent_bridge::run_click(const json& id, const json& args, CGame& active_game, json&, std::string& error)
	{
		int x = 0;
		int y = 0;
		if (!resolve_xy(args, active_game, x, y, error))
		{
			return true;
		}
		return queue_click(id, args, x, y, json::object(), error);
	}

	/// <summary>Queues the click shared by click and widget_click: args carry button, count, shift, ctrl and
	/// timeout_ms; extra keys are merged into the reply. Returns false when queued; the reply then comes when the
	/// job finishes.</summary>
	/// <tags>click, input queue</tags>
	bool agent_bridge::queue_click(const json& id, const json& args, int x, int y, const json& extra, std::string& error,
		const std::string& widget)
	{
		input_job job;
		job.widget = widget;
		int button = 0;
		int count = 1;
		bool shift = false;
		bool ctrl = false;
		if (!read_button(args, button, error)
			|| !read_int(args, "count", false, 1, 3, count, error) || !read_bool(args, "shift", shift, error)
			|| !read_bool(args, "ctrl", ctrl, error) || !read_job_timeout(args, job.timeout, error))
		{
			return true;
		}
		modifier_steps(shift, ctrl, false, true, job.steps);
		job.steps.push_back(input_step{.kind = step_kind::move, .x = x, .y = y});
		for (int i = 0; i < count; ++i)
		{
			job.steps.push_back(input_step{.kind = step_kind::button_down, .x = x, .y = y, .button = button});
			job.steps.push_back(input_step{.kind = step_kind::button_up, .x = x, .y = y, .button = button});
		}
		modifier_steps(shift, ctrl, false, false, job.steps);
		job.pointer = true;
		job.pointer_x = x;
		job.pointer_y = y;
		job.result = {{"x", x}, {"y", y}, {"button", button}, {"count", count}};
		job.result.update(extra);
		job.report_front = true;
		return !enqueue(id, std::move(job), error);
	}

	bool agent_bridge::run_widgets(const json&, const json&, CGame& active_game, json& result, std::string&)
	{
		IGameScreen* surface = input_surface();
		result["surface"] = screen_id_or_null(surface);
		result["overlay"] = GameModeManager::get_active_overlay() != nullptr;
		result["transitioning"] = GameModeManager::is_transitioning();
		json list = json::array();
		for (const widget_row& row : control_rows(surface))
		{
			list.push_back(widget_json(row));
		}
		if (GameModeManager::get_active_overlay() == nullptr)
		{
			for (const widget_row& row : dialog_rows(active_game))
			{
				list.push_back(widget_json(row));
			}
		}
		result["widgets"] = std::move(list);
		return true;
	}

	bool agent_bridge::run_widget_click(const json& id, const json& args, CGame& active_game, json&, std::string& error)
	{
		const auto name = args.find("name");
		if (name == args.end() || !name->is_string())
		{
			error = "widget_click requires a string 'name' (see widgets)";
			return true;
		}
		const std::string& wanted = name->get_ref<const std::string&>();
		int x = 0;
		int y = 0;
		bool enabled = true;
		if (!widget_centre(active_game, wanted, x, y, enabled, error))
		{
			return true;
		}
		return queue_click(id, args, x, y, json{{"widget", wanted}, {"enabled", enabled}}, error, wanted);
	}

	/// <summary>Lists every widget that takes input now: the overlay's or screen's controls, and the dialogs when
	/// no overlay is up.</summary>
	/// <tags>widget, overlay</tags>
	std::vector<agent_bridge::widget_row> agent_bridge::input_rows(CGame& active_game) const
	{
		std::vector<widget_row> rows = control_rows(input_surface());
		if (GameModeManager::get_active_overlay() == nullptr)
		{
			std::vector<widget_row> dialogs = dialog_rows(active_game);
			rows.insert(rows.end(), std::make_move_iterator(dialogs.begin()), std::make_move_iterator(dialogs.end()));
		}
		return rows;
	}

	/// <summary>Returns the clamped centre of a named, visible widget; false with `error` set when there is none.</summary>
	/// <tags>widget</tags>
	bool agent_bridge::widget_centre(CGame& active_game, const std::string& name, int& x, int& y, bool& enabled,
		std::string& error) const
	{
		const std::vector<widget_row> rows = input_rows(active_game);
		const auto found = std::find_if(rows.begin(), rows.end(), [&](const widget_row& row) { return row.name == name; });
		if (found == rows.end())
		{
			error = "no widget named '" + name + "' on the screen that takes input (see widgets)";
			return false;
		}
		if (!found->visible || found->w <= 0 || found->h <= 0)
		{
			error = "widget '" + name + "' is not visible";
			return false;
		}
		x = found->x + found->w / 2;
		y = found->y + found->h / 2;
		if (m_window != nullptr)
		{
			m_window->clamp_ui(x, y);
		}
		enabled = found->enabled;
		return true;
	}

	std::vector<agent_bridge::widget_row> agent_bridge::control_rows(IGameScreen* surface) const
	{
		std::vector<widget_row> rows;
		cc::control_collection* controls = surface != nullptr ? surface->agent_controls() : nullptr;
		if (controls == nullptr || controls->root() == nullptr)
		{
			return rows;
		}
		const std::span<const IGameScreen::agent_control_name> names = surface->agent_control_names();
		// the fallback name for a control the screen's table misses, so the gap is visible in `widgets`
		const std::string prefix = surface->get_type_id() != nullptr ? surface->get_type_id() : "screen";
		const std::string owner = screen_owner(surface);
		const int focused = controls->focused_id();
		controls->root()->walk([&](const cc::control& control)
		{
			const auto* field = dynamic_cast<const cc::text_input*>(&control);
			if (field == nullptr && dynamic_cast<const cc::button*>(&control) == nullptr
				&& dynamic_cast<const cc::toggle_button*>(&control) == nullptr)
			{
				return; // panels and labels take no input
			}
			const cc::rect bounds = control.screen_bounds();
			const auto add_row = [&](std::string name, int part_x, int part_w)
			{
				widget_row row;
				row.name = std::move(name);
				row.kind = field != nullptr ? "text_field" : "button";
				row.owner = owner;
				row.x = bounds.x + part_x;
				row.y = bounds.y;
				row.w = part_w > 0 ? part_w : bounds.w;
				row.h = bounds.h;
				row.enabled = control.is_effectively_enabled();
				row.visible = control.is_effectively_visible();
				row.focused = control.id() == focused;
				if (field != nullptr)
				{
					row.is_field = true;
					row.masked = field->is_hidden();
					row.length = row.masked ? 0 : utf8_length(field->text()); // a masked field leaks neither text nor length
				}
				rows.push_back(std::move(row));
			};
			bool named = false;
			for (const IGameScreen::agent_control_name& entry : names)
			{
				if (entry.id == control.id())
				{
					add_row(std::string(entry.name), entry.part_x, entry.part_w);
					named = true;
				}
			}
			if (!named)
			{
				add_row(std::format("{}.#{}", prefix, control.id()), 0, 0);
			}
		});
		return rows;
	}

	std::vector<agent_bridge::widget_row> agent_bridge::dialog_rows(CGame& active_game) const
	{
		std::vector<widget_row> rows;
		Screen_OnGame* on_game = active_game.on_game();
		if (on_game == nullptr || active_game.m_player == nullptr)
		{
			return rows;
		}
		DialogBoxManager& dialogs = on_game->get_dialog_box_manager();
		const int top = dialogs.get_top_id();
		for (const IDialogBox* dialog : dialogs.agent_dialogs_top_to_bottom())
		{
			widget_row row;
			row.name = DialogBoxManager::agent_dialog_name(dialog->get_id());
			row.kind = "window";
			row.owner = "dialog:" + row.name;
			row.x = dialog->m_x;
			row.y = dialog->m_y;
			row.w = dialog->m_size_x;
			row.h = dialog->m_size_y;
			row.focused = static_cast<int>(dialog->get_id()) == top;
			row.is_dialog = true;
			row.dialog_id = static_cast<int>(dialog->get_id());
			rows.push_back(std::move(row));
		}
		return rows;
	}

	agent_bridge::json agent_bridge::widget_json(const widget_row& row) const
	{
		json out = {{"name", row.name}, {"kind", row.kind}, {"owner", row.owner},
			{"rect", {{"x", row.x}, {"y", row.y}, {"w", row.w}, {"h", row.h}}},
			{"enabled", row.enabled}, {"visible", row.visible}, {"focused", row.focused}};
		if (m_window != nullptr)
		{
			int left = 0;
			int top = 0;
			int right = 0;
			int bottom = 0;
			m_window->ui_to_window(row.x, row.y, left, top);
			m_window->ui_to_window(row.x + row.w, row.y + row.h, right, bottom);
			out["window_rect"] = {{"x", left}, {"y", top}, {"w", right - left}, {"h", bottom - top}};
		}
		if (row.is_field)
		{
			out["masked"] = row.masked;
			if (!row.masked)
			{
				out["length"] = row.length;
			}
		}
		if (row.is_dialog)
		{
			out["dialog_id"] = row.dialog_id;
		}
		return out;
	}

	agent_bridge::json agent_bridge::front_at(CGame& active_game, int x, int y) const
	{
		IGameScreen* overlay = GameModeManager::get_active_overlay();
		IGameScreen* surface = input_surface();
		const std::string owner = screen_owner(surface);
		if (GameModeManager::is_transitioning())
		{
			return {{"kind", "transition"}, {"owner", owner}}; // input is suppressed while a screen fades
		}
		const std::vector<widget_row> rows = control_rows(surface);
		for (auto it = rows.rbegin(); it != rows.rend(); ++it) // later controls draw on top
		{
			// CControls never hovers or presses a disabled or hidden control, so a click goes through it
			if (it->visible && it->enabled && it->contains(x, y))
			{
				return {{"kind", "widget"}, {"owner", owner}, {"name", it->name}};
			}
		}
		if (overlay != nullptr)
		{
			return {{"kind", "modal"}, {"owner", owner}}; // an overlay swallows what its controls do not take
		}
		for (const widget_row& row : dialog_rows(active_game))
		{
			if (row.contains(x, y))
			{
				return {{"kind", "window"}, {"owner", row.owner}, {"name", row.name}};
			}
		}
		if (active_game.on_game() != nullptr && active_game.m_player != nullptr)
		{
			return {{"kind", "world"}, {"owner", owner}};
		}
		return {{"kind", "screen"}, {"owner", owner}};
	}

	bool agent_bridge::run_mouse_down(const json& id, const json& args, CGame& active_game, json&, std::string& error)
	{
		input_job job;
		int x = 0;
		int y = 0;
		int button = 0;
		if (!resolve_xy(args, active_game, x, y, error) || !read_button(args, button, error)
			|| !read_job_timeout(args, job.timeout, error))
		{
			return true;
		}
		job.steps.push_back(input_step{.kind = step_kind::move, .x = x, .y = y});
		job.steps.push_back(input_step{.kind = step_kind::button_down, .x = x, .y = y, .button = button});
		job.pointer = true;
		job.pointer_x = x;
		job.pointer_y = y;
		job.report_front = true;
		job.result = {{"x", x}, {"y", y}, {"button", button}};
		return !enqueue(id, std::move(job), error);
	}

	bool agent_bridge::run_mouse_up(const json& id, const json& args, CGame& active_game, json&, std::string& error)
	{
		input_job job;
		int x = 0;
		int y = 0;
		int button = 0;
		if (!resolve_xy(args, active_game, x, y, error) || !read_button(args, button, error)
			|| !read_job_timeout(args, job.timeout, error))
		{
			return true;
		}
		// a release at a new point ends a drag there
		job.steps.push_back(input_step{.kind = step_kind::move, .x = x, .y = y});
		job.steps.push_back(input_step{.kind = step_kind::button_up, .x = x, .y = y, .button = button});
		job.pointer = true;
		job.pointer_x = x;
		job.pointer_y = y;
		job.report_front = true;
		job.front_step = step_kind::button_up;
		job.result = {{"x", x}, {"y", y}, {"button", button}};
		return !enqueue(id, std::move(job), error);
	}

	bool agent_bridge::run_wheel(const json& id, const json& args, CGame& active_game, json&, std::string& error)
	{
		input_job job;
		int x = 0;
		int y = 0;
		int notches = 0;
		if (!resolve_xy(args, active_game, x, y, error)
			|| !read_int(args, "notches", true, -max_wheel_notches, max_wheel_notches, notches, error)
			|| !read_job_timeout(args, job.timeout, error))
		{
			return true;
		}
		job.steps.push_back(input_step{.kind = step_kind::move, .x = x, .y = y});
		job.steps.push_back(input_step{.kind = step_kind::wheel, .x = x, .y = y, .delta = notches * wheel_delta_per_notch});
		job.pointer = true;
		job.pointer_x = x;
		job.pointer_y = y;
		job.result = {{"x", x}, {"y", y}, {"notches", notches}};
		return !enqueue(id, std::move(job), error);
	}

	bool agent_bridge::run_key(const json& id, const json& args, CGame&, json&, std::string& error)
	{
		input_job job;
		bool shift = false;
		bool ctrl = false;
		bool alt = false;
		bool repeat = false;
		const auto name = args.find("name");
		if (name == args.end() || !name->is_string())
		{
			error = "key requires a string 'name'";
			return true;
		}
		const std::optional<KeyCode> code = key_from_name(name->get_ref<const std::string&>());
		if (!code)
		{
			error = "unknown key name";
			return true;
		}
		if (!read_bool(args, "shift", shift, error) || !read_bool(args, "ctrl", ctrl, error)
			|| !read_bool(args, "alt", alt, error) || !read_bool(args, "repeat", repeat, error)
			|| !read_job_timeout(args, job.timeout, error))
		{
			return true;
		}
		if (repeat)
		{
			error = "'repeat' is not supported; hold a key with the modifiers latch or send presses";
			return true;
		}
		modifier_steps(shift, ctrl, alt, true, job.steps);
		job.steps.push_back(input_step{.kind = step_kind::key_down, .key = *code});
		job.steps.push_back(input_step{.kind = step_kind::key_up, .key = *code});
		modifier_steps(shift, ctrl, alt, false, job.steps);
		job.result = {{"name", *name}};
		return !enqueue(id, std::move(job), error);
	}

	bool agent_bridge::run_text(const json& id, const json& args, CGame&, json&, std::string& error)
	{
		// the value is never echoed or logged: it may be going into a password field
		input_job job;
		const auto value = args.find("value");
		std::vector<std::uint32_t> chars;
		if (value == args.end() || !value->is_string())
		{
			error = "text requires a string 'value'";
			return true;
		}
		const std::string& text = value->get_ref<const std::string&>();
		if (text.size() > max_text_bytes || !decode_text(text, chars))
		{
			error = std::format("'value' must be valid UTF-8 of at most {} bytes with no control characters", max_text_bytes);
			return true;
		}
		if (!read_job_timeout(args, job.timeout, error))
		{
			return true;
		}
		// Characters go only to a field that is focused when the frame's input is read, and the game drops them
		// otherwise. One presented frame first lets a focus change from the step before (a click, ctrl+a and
		// backspace) land, so the first character is never the one lost.
		job.steps.push_back(input_step{.kind = step_kind::settle});
		for (std::size_t at = 0; at < chars.size(); at += chars_per_step)
		{
			const std::size_t end = std::min(chars.size(), at + chars_per_step);
			job.steps.push_back(input_step{.kind = step_kind::chars, .chars = {chars.begin() + at, chars.begin() + end}});
		}
		job.result = {{"chars", chars.size()}};
		return !enqueue(id, std::move(job), error);
	}

	bool agent_bridge::run_set_text(const json& id, const json& args, CGame& active_game, json& result,
		std::string& error)
	{
		// select all (ctrl+a) and delete it, then type: the same keys a player would use on a CControls field
		bool clear = true;
		if (!read_bool(args, "clear", clear, error))
		{
			return true;
		}
		std::vector<input_step> clearing;
		if (clear)
		{
			modifier_steps(false, true, false, true, clearing);
			clearing.push_back(input_step{.kind = step_kind::key_down, .key = KeyCode::A});
			clearing.push_back(input_step{.kind = step_kind::key_up, .key = KeyCode::A});
			modifier_steps(false, true, false, false, clearing);
			clearing.push_back(input_step{.kind = step_kind::key_down, .key = KeyCode::Backspace});
			clearing.push_back(input_step{.kind = step_kind::key_up, .key = KeyCode::Backspace});
		}
		if (!run_text(id, args, active_game, result, error))
		{
			// queued by run_text: put the clearing steps in front of its typing
			input_job& job = m_jobs.back();
			job.steps.insert(job.steps.begin(), clearing.begin(), clearing.end());
			job.result["cleared"] = clear;
			return false;
		}
		return true;
	}

	bool agent_bridge::run_modifiers(const json& id, const json& args, CGame&, json& result, std::string& error)
	{
		bool shift = m_latch_shift;
		bool ctrl = m_latch_ctrl;
		bool alt = m_latch_alt;
		input_job job;
		if (!read_bool(args, "shift", shift, error) || !read_bool(args, "ctrl", ctrl, error)
			|| !read_bool(args, "alt", alt, error) || !read_job_timeout(args, job.timeout, error))
		{
			return true;
		}
		// a latched modifier is a held key: press or release only what changes
		const auto change = [&job](bool from, bool to, KeyCode key)
		{
			if (from != to)
			{
				job.steps.push_back(input_step{.kind = to ? step_kind::key_down : step_kind::key_up, .key = key});
			}
		};
		change(m_latch_shift, shift, KeyCode::LShift);
		change(m_latch_ctrl, ctrl, KeyCode::LControl);
		change(m_latch_alt, alt, KeyCode::LAlt);
		job.result = {{"shift", shift}, {"ctrl", ctrl}, {"alt", alt}};
		if (job.steps.empty())
		{
			result = job.result;
			return true;
		}
		if (!enqueue(id, std::move(job), error))
		{
			return true;
		}
		m_latch_shift = shift;
		m_latch_ctrl = ctrl;
		m_latch_alt = alt;
		return false;
	}

	bool agent_bridge::run_wait_for(const json& id, const json& args, CGame&, json&, std::string& error)
	{
		const auto conditions = args.find("conditions");
		if (conditions == args.end() || !conditions->is_array() || conditions->empty()
			|| conditions->size() > max_wait_conditions)
		{
			error = std::format("wait_for requires 'conditions', an array of 1..{} conditions", max_wait_conditions);
			return true;
		}
		std::vector<wait_condition> parsed;
		for (std::size_t index = 0; index < conditions->size(); ++index)
		{
			const json& entry = (*conditions)[index];
			wait_condition condition;
			condition.source = entry;
			const std::string where = std::format("condition {}: ", index);
			if (!entry.is_object())
			{
				error = where + "not an object";
				return true;
			}
			if (const auto channel = entry.find("channel"); channel != entry.end() && channel->is_string())
			{
				// event form: {channel, type?, match?, object_id?, message_contains?}
				condition.channel = channel->get<std::string>();
				const auto type = entry.find("type");
				if (type != entry.end() && !type->is_null())
				{
					if (!type->is_string())
					{
						error = where + "'type' must be a string";
						return true;
					}
					condition.type = type->get<std::string>();
				}
				condition.match = entry.value("match", json::object());
				if (!condition.match.is_object())
				{
					error = where + "'match' must be an object";
					return true;
				}
				std::string reason;
				if (!read_data_filter(entry, condition.data, reason))
				{
					error = where + reason;
					return true;
				}
			}
			else if (const auto state = entry.find("state"); state != entry.end() && state->is_string())
			{
				const auto equals = entry.find("equals");
				if (equals == entry.end())
				{
					error = where + "a state condition needs 'equals'";
					return true;
				}
				condition.is_state = true;
				condition.state_key = state->get<std::string>();
				condition.equals = *equals;
			}
			else
			{
				error = where + "must be {\"state\": key, \"equals\": value} or an event {\"channel\": prefix, ...}";
				return true;
			}
			parsed.push_back(std::move(condition));
		}
		int timeout_ms = default_wait_timeout_ms;
		int since = 0;
		if (!read_int(args, "timeout_ms", false, 0, max_timeout_ms, timeout_ms, error)
			|| !read_int(args, "since", false, 0, std::numeric_limits<int>::max(), since, error))
		{
			return true;
		}
		const auto waits = std::count_if(m_deferred.begin(), m_deferred.end(),
			[](const deferred_reply& pending) { return pending.kind == deferred_kind::wait; });
		if (static_cast<std::size_t>(waits) >= max_waits)
		{
			error = "too many waits pending";
			return true;
		}
		deferred_reply wait{.id = id, .kind = deferred_kind::wait, .conditions = *conditions,
			.deadline = clock::now() + std::chrono::milliseconds(timeout_ms)};
		wait.parsed = std::move(parsed);
		// event conditions match only what arrives from HERE on; the trail defaults to the same point, so a timed-out
		// reply never replays an older matching event, and a caller wanting history names a `since`
		wait.scan_seq = agent_journal::get().next_seq();
		wait.match_from = wait.scan_seq;
		wait.trail_since = args.contains("since") && !args["since"].is_null() ? static_cast<std::uint64_t>(since) : wait.scan_seq;
		m_deferred.push_back(std::move(wait));
		return false; // settle_waits answers it, in this poll if it already holds
	}

	bool agent_bridge::event_satisfies(const wait_condition& condition, const journal_event& recorded, const json& data)
	{
		if (!journal_channel_matches(recorded.channel, condition.channel))
		{
			return false;
		}
		if (!condition.type.empty() && condition.type != recorded.type)
		{
			return false;
		}
		if (!condition.data.admits(recorded.data))
		{
			return false;
		}
		for (const auto& [key, value] : condition.match.items())
		{
			const auto found = data.find(key);
			if (found == data.end() || *found != value)
			{
				return false;
			}
		}
		return true;
	}

	/// <summary>Appends the events since the wait's trail start, as a drain reply. The drain only observes, so a wait
	/// never swallows the dropped counter a caller's own journal_drain must see.</summary>
	/// <tags>wait_for, journal</tags>
	void agent_bridge::append_wait_trail(const deferred_reply& wait, json& result) const
	{
		std::vector<journal_event> drained;
		const agent_journal::drain_result drain = agent_journal::get().drain(wait.trail_since, journal_default_drain_max,
			journal_selector{}, drained, journal_drain_accounting::observe);
		result["cursor"] = drain.cursor;
		result["dropped"] = drain.dropped;
		result["truncated"] = drain.truncated;
		result["raw"] = drained.size();
		result["scan_from"] = wait.match_from; // where MATCHING began, which is not where the trail began
		result["events"] = journal_events_json(drained);
	}

	void agent_bridge::settle_waits(CGame& active_game)
	{
		const auto is_wait = [](const deferred_reply& pending) { return pending.kind == deferred_kind::wait; };
		if (!std::any_of(m_deferred.begin(), m_deferred.end(), is_wait))
		{
			return;
		}
		const json state = state_snapshot(active_game);
		const clock::time_point now = clock::now();

		// ONE bounded peek for every wait holding an event condition, from the oldest scan point; what it could
		// not reach this poll is reached on the next
		std::vector<journal_event> events;
		std::vector<json> event_data;
		std::uint64_t scanned_through = 0;
		bool peeked = false;
		std::uint64_t lowest_scan = 0;
		for (const deferred_reply& pending : m_deferred)
		{
			const bool has_event = is_wait(pending)
				&& std::any_of(pending.parsed.begin(), pending.parsed.end(), [](const wait_condition& c) { return !c.is_state; });
			if (has_event && (!peeked || pending.scan_seq < lowest_scan))
			{
				lowest_scan = pending.scan_seq;
				peeked = true;
			}
		}
		if (peeked)
		{
			scanned_through = agent_journal::get().peek(lowest_scan, journal_default_drain_max, events);
			event_data.reserve(events.size());
			for (const journal_event& recorded : events)
			{
				json parsed = json::parse(recorded.data, nullptr, false);
				event_data.push_back(parsed.is_object() ? std::move(parsed) : json::object());
			}
		}

		std::vector<std::pair<json, json>> settled;
		std::erase_if(m_deferred, [&](deferred_reply& pending)
		{
			if (!is_wait(pending))
			{
				return false;
			}
			json result = json::object();
			for (std::size_t i = 0; i < pending.parsed.size() && !result.contains("matched"); ++i)
			{
				const wait_condition& condition = pending.parsed[i];
				if (condition.is_state)
				{
					const auto found = state.find(condition.state_key);
					if (found != state.end() && *found == condition.equals)
					{
						result["matched"] = {{"index", i}, {"condition", condition.source}, {"observed", *found}};
					}
					continue;
				}
				for (std::size_t e = 0; e < events.size(); ++e)
				{
					if (events[e].seq >= pending.scan_seq && event_satisfies(condition, events[e], event_data[e]))
					{
						result["matched"] = {{"index", i}, {"condition", condition.source},
							{"event", journal_event_json(events[e])}};
						break;
					}
				}
			}
			const bool satisfied = result.contains("matched");
			if (!satisfied && now < pending.deadline)
			{
				pending.scan_seq = std::max(pending.scan_seq, scanned_through);
				return false;
			}
			// a timeout is an ordinary outcome: ok, satisfied false, with the state as it was
			result["satisfied"] = satisfied;
			result["state"] = state;
			append_wait_trail(pending, result);
			settled.emplace_back(pending.id, std::move(result));
			return true;
		});
		for (const auto& [id, result] : settled)
		{
			queue_reply(id, result, {});
		}
	}

	//-------------------------------------------------------------------------
	// the journal commands
	//-------------------------------------------------------------------------

	constexpr std::size_t min_coalesced_run = 3; // identical consecutive events in one reply collapse to a counted row

	static bool read_string_list(const agent_bridge::json& args, std::string_view key, std::vector<std::string>& out,
		std::string& error)
	{
		const auto found = args.find(key);
		if (found == args.end() || found->is_null())
		{
			return true;
		}
		if (!found->is_array() || !std::all_of(found->begin(), found->end(), [](const agent_bridge::json& e) { return e.is_string(); }))
		{
			error = std::format("'{}' must be an array of strings", key);
			return false;
		}
		for (const agent_bridge::json& entry : *found)
		{
			out.push_back(entry.get<std::string>());
		}
		return true;
	}

	// a non-negative number, or absent
	static bool read_optional_u64(const agent_bridge::json& args, std::string_view key, std::optional<std::uint64_t>& out,
		std::string& error)
	{
		out.reset();
		const auto found = args.find(key);
		if (found == args.end() || found->is_null())
		{
			return true;
		}
		if (!found->is_number_integer() || found->get<std::int64_t>() < 0)
		{
			error = std::format("'{}' must be a non-negative integer", key);
			return false;
		}
		out = found->get<std::uint64_t>();
		return true;
	}

	static bool read_event_max(const agent_bridge::json& args, std::size_t fallback, std::size_t& out, std::string& error)
	{
		int requested = static_cast<int>(fallback);
		if (!read_int(args, "max", false, 1, static_cast<int>(journal_max_capacity), requested, error))
		{
			return false;
		}
		out = static_cast<std::size_t>(requested);
		return true;
	}

	bool agent_bridge::read_data_filter(const json& args, journal_data_filter& out, std::string& error)
	{
		std::optional<std::uint64_t> object_id;
		if (!read_optional_u64(args, "object_id", object_id, error))
		{
			return false;
		}
		if (object_id)
		{
			out.set_object_id(static_cast<std::int64_t>(*object_id));
		}
		const auto needle = args.find("message_contains");
		if (needle != args.end() && !needle->is_null())
		{
			if (!needle->is_string())
			{
				error = "'message_contains' must be a string";
				return false;
			}
			out.set_message_contains(needle->get<std::string>());
		}
		return true;
	}

	bool agent_bridge::read_selector(const json& args, journal_selector& out, std::string& error)
	{
		return read_string_list(args, "channels", out.channels, error) && read_string_list(args, "types", out.types, error)
			&& read_string_list(args, "exclude_types", out.exclude_types, error) && read_data_filter(args, out.data, error);
	}

	bool agent_bridge::read_window(const json& args, journal_window& out, std::string& error)
	{
		if (!read_optional_u64(args, "from_ms", out.from_ms, error) || !read_optional_u64(args, "to_ms", out.to_ms, error)
			|| !read_optional_u64(args, "after_seq", out.after_seq, error)
			|| !read_optional_u64(args, "before_seq", out.before_seq, error))
		{
			return false;
		}
		if (out.from_ms && out.to_ms && *out.from_ms > *out.to_ms)
		{
			error = "from_ms must not be later than to_ms";
			return false;
		}
		if (out.after_seq && out.before_seq && *out.after_seq >= *out.before_seq)
		{
			error = "after_seq must be below before_seq";
			return false;
		}
		return true;
	}

	agent_bridge::json agent_bridge::journal_event_json(const journal_event& recorded)
	{
		json parsed = json::parse(recorded.data, nullptr, false);
		return {{"seq", recorded.seq}, {"t_ms", recorded.t_ms}, {"frame", recorded.frame},
			{"channel", std::string(journal_channel_name(recorded.channel))}, {"type", recorded.type},
			{"data", parsed.is_object() ? std::move(parsed) : json::object()}};
	}

	/// <summary>Builds the reply rows for journal events, collapsing runs of identical events. Runs are consecutive
	/// in this reply (after the filter); a reader counts with `count`.</summary>
	/// <tags>journal, coalesced runs</tags>
	agent_bridge::json agent_bridge::journal_events_json(const std::vector<journal_event>& events)
	{
		json rows = json::array();
		for (std::size_t start = 0; start < events.size();)
		{
			std::size_t past_run = start + 1;
			while (past_run < events.size() && events[start].channel == events[past_run].channel
				&& events[start].type == events[past_run].type && events[start].data == events[past_run].data)
			{
				++past_run;
			}
			json row = journal_event_json(events[start]);
			if (past_run - start >= min_coalesced_run)
			{
				row["count"] = past_run - start;
				row["seq_last"] = events[past_run - 1].seq;
				row["t_ms_last"] = events[past_run - 1].t_ms;
			}
			rows.push_back(std::move(row));
			start = past_run;
		}
		return rows;
	}

	bool agent_bridge::run_journal_drain(const json&, const json& args, CGame&, json& result, std::string& error)
	{
		journal_selector selector;
		int since = 0;
		std::size_t max_events = journal_default_drain_max;
		if (!read_selector(args, selector, error) || !read_int(args, "since", false, 0, std::numeric_limits<int>::max(), since, error)
			|| !read_event_max(args, journal_default_drain_max, max_events, error))
		{
			return true;
		}
		std::vector<journal_event> drained;
		const agent_journal::drain_result drain = agent_journal::get().drain(static_cast<std::uint64_t>(since), max_events,
			selector, drained, journal_drain_accounting::consume);
		result["cursor"] = drain.cursor; // pass as the next `since`
		result["dropped"] = drain.dropped; // evicted unread since the previous drain: never silent
		result["truncated"] = drain.truncated;
		result["raw"] = drained.size();
		result["events"] = journal_events_json(drained);
		return true;
	}

	bool agent_bridge::run_journal_query(const json&, const json& args, CGame&, json& result, std::string& error)
	{
		journal_selector selector;
		journal_window window;
		std::size_t max_events = journal_default_query_max;
		if (!read_selector(args, selector, error) || !read_window(args, window, error)
			|| !read_event_max(args, journal_default_query_max, max_events, error))
		{
			return true;
		}
		std::vector<journal_event> newest_first;
		const agent_journal::query_result query = agent_journal::get().query(window, max_events, selector, newest_first);
		std::reverse(newest_first.begin(), newest_first.end()); // rows are oldest first, collapsed as a drain's are
		json echoed = json::object();
		const auto echo = [&echoed](std::string_view key, const std::optional<std::uint64_t>& bound)
		{
			if (bound)
			{
				echoed[key] = *bound;
			}
		};
		echo("from_ms", window.from_ms);
		echo("to_ms", window.to_ms);
		echo("after_seq", window.after_seq);
		echo("before_seq", window.before_seq);
		result["live"] = window.is_live();
		result["window"] = std::move(echoed);
		result["now_ms"] = query.now_ms;
		result["newest_seq"] = query.newest_seq;
		result["oldest_seq_retained"] = query.oldest_seq_retained;
		result["oldest_t_ms_retained"] = query.oldest_t_ms_retained;
		result["more_older"] = query.more_older;
		if (query.more_older)
		{
			result["older_before_seq"] = query.older_before_seq;
		}
		result["raw"] = newest_first.size();
		result["events"] = journal_events_json(newest_first);
		return true;
	}

	bool agent_bridge::run_journal_config(const json&, const json& args, CGame&, json& result, std::string& error)
	{
		agent_journal& journal = agent_journal::get();
		// keys are PREFIX selectors applied in sorted key order, so a narrow one ("net.packet") overrides the
		// broad one ("net") it extends
		if (const auto found = args.find("channels"); found != args.end() && !found->is_null())
		{
			if (!found->is_object() || !std::all_of(found->begin(), found->end(), [](const json& v) { return v.is_boolean(); }))
			{
				error = "channels must be an object of channel prefix -> bool";
				return true;
			}
			for (const auto& [selector, wanted] : found->items())
			{
				bool any = false;
				for (const journal_channel channel : journal_channels)
				{
					if (journal_channel_matches(channel, selector))
					{
						journal.set_enabled(channel, wanted.get<bool>());
						any = true;
					}
				}
				if (!any)
				{
					error = "no channel matches selector: " + selector;
					return true;
				}
			}
		}
		if (const auto found = args.find("capacity"); found != args.end() && !found->is_null())
		{
			if (!found->is_number_integer() || found->get<std::int64_t>() < 0)
			{
				error = "capacity must be a non-negative integer";
				return true;
			}
			journal.set_capacity(found->get<std::size_t>());
		}
		// a diagnostic aid: logs one line at the named level, so a caller can see it land in client.warnings or
		// client.errors (the log sink's end-to-end check)
		if (const auto found = args.find("test_log"); found != args.end() && !found->is_null())
		{
			if (!found->is_string() || (found->get<std::string>() != "warn" && found->get<std::string>() != "error"))
			{
				error = "test_log must be \"warn\" or \"error\"";
				return true;
			}
			if (found->get<std::string>() == "warn")
			{
				hb::logger::warn("agent bridge: journal sink test line");
			}
			else
			{
				hb::logger::error("agent bridge: journal sink test line");
			}
		}
		// the RESOLVED configuration, so a caller never has to assume its write took
		json channels = json::object();
		for (const journal_channel channel : journal_channels)
		{
			channels[std::string(journal_channel_name(channel))] = journal.enabled(channel);
		}
		result["channels"] = std::move(channels);
		result["capacity"] = journal.capacity();
		return true;
	}


	//-------------------------------------------------------------------------
	// world commands (HH-0042): entities, tile_to_screen, walk_to, close_window, set_audio
	//-------------------------------------------------------------------------

	constexpr int world_tile_size = 32;  // world units per tile (the draw loop's TILE_SIZE)
	// The cursor picks tile floor((camera + pointer + 15) / 32) (CGame's m_mcx rule, screen_on_game.cpp), so a
	// tile's centre is its draw origin, tile * 32 - camera
	constexpr int world_pick_bias = 15;
	constexpr int default_walk_timeout_ms = 15000;
	constexpr int walk_stall_ms = 2500;  // no tile change for this long while not at the goal = blocked
	constexpr int default_entity_max = 100;
	constexpr int max_dialog_id = 256; // above every registered dialog id

	// the HUD pieces that stay up: closing one has no way back short of a restart
	static bool is_permanent_dialog(DialogBoxId::Type id)
	{
		return id == DialogBoxId::HudPanel || id == DialogBoxId::StatusOverlay;
	}

	static int floor_div(int value, int divisor)
	{
		int quotient = value / divisor;
		if ((value % divisor != 0) && ((value < 0) != (divisor < 0)))
		{
			--quotient;
		}
		return quotient;
	}

	static int chebyshev(int ax, int ay, int bx, int by)
	{
		return std::max(std::abs(ax - bx), std::abs(ay - by));
	}

	// the friendly characters a player talks to or is guarded by; every other creature is a "creature"
	static bool is_friendly_npc(short type)
	{
		namespace owner = hb::shared::owner;
		switch (type)
		{
		case owner::ShopKeeper: case owner::Gandalf: case owner::Howard: case owner::Guard: case owner::Tom:
		case owner::William: case owner::Kennedy: case owner::McGaffin: case owner::Perry: case owner::Devlin:
			return true;
		default:
			return false;
		}
	}

	/// <summary>Returns a tile's centre as UI units and window pixels, through the camera and the world rect.</summary>
	/// <tags>tile, camera</tags>
	bool agent_bridge::tile_point(CGame& active_game, int tile_x, int tile_y, json& point, bool& on_screen) const
	{
		if (active_game.m_Renderer == nullptr)
		{
			return false;
		}
		// Where the tile shows: the composite draws the world the camera's sub-pixel remainder left/up (rounded, as
		// picking reads it back)
		const int world_x = tile_x * world_tile_size - active_game.m_Camera.get_x() - active_game.m_Camera.pick_offset_x();
		const int world_y = tile_y * world_tile_size - active_game.m_Camera.get_y() - active_game.m_Camera.pick_offset_y();
		const hb::shared::geometry::GamePoint ui = active_game.m_Renderer->world_to_ui({world_x, world_y});
		int window_x = ui.x;
		int window_y = ui.y;
		if (m_window != nullptr)
		{
			m_window->ui_to_window(ui.x, ui.y, window_x, window_y);
		}
		point = {{"logical", {ui.x, ui.y}}, {"window", {window_x, window_y}}};
		// the world target is logical-sized (the world rect in world units), so these bounds are the world rect
		on_screen = world_x >= 0 && world_x <= LOGICAL_MAX_X() && world_y >= 0 && world_y <= LOGICAL_MAX_Y();
		return true;
	}

	/// <summary>Returns the map tile under a UI point, by the rule the cursor picks with; false outside the loaded map.</summary>
	/// <tags>tile picking</tags>
	bool agent_bridge::tile_at_ui(CGame& active_game, int ui_x, int ui_y, int& tile_x, int& tile_y) const
	{
		if (active_game.m_Renderer == nullptr || active_game.m_map_data == nullptr)
		{
			return false;
		}
		const hb::shared::geometry::GamePoint world = active_game.m_Renderer->ui_to_world({ui_x, ui_y});
		tile_x = floor_div(active_game.m_Camera.get_x() + active_game.m_Camera.pick_offset_x() + world.x + world_pick_bias, world_tile_size);
		tile_y = floor_div(active_game.m_Camera.get_y() + active_game.m_Camera.pick_offset_y() + world.y + world_pick_bias, world_tile_size);
		return true;
	}

	/// <summary>Lists the entities and the ground item on one loaded map cell, as rows ordered by (distance, id).</summary>
	/// <tags>map cell, entity</tags>
	void agent_bridge::cell_rows(CGame& active_game, int cell_x, int cell_y, std::vector<std::pair<std::pair<int, int>, json>>& out) const
	{
		namespace owner = hb::shared::owner;
		const CTile& cell = active_game.m_map_data->m_data[cell_x][cell_y];
		const int tile_x = active_game.m_map_data->m_pivot_x + cell_x;
		const int tile_y = active_game.m_map_data->m_pivot_y + cell_y;
		// A cell a departed owner left keeps its object id with owner type 0 (map_data's leave path); it is not drawn,
		// so it is not listed either (as the debug menu).
		const bool has_object = cell.m_object_id != 0 && cell.m_owner_type != 0
			&& cell.m_object_id != active_game.m_player->m_player_object_id;
		const bool has_dead = cell.m_dead_object_id != 0 && cell.m_dead_owner_type != 0;
		const bool has_item = cell.m_item_id > 0 && cell.m_item_id < static_cast<short>(active_game.m_item_config_list.size());
		if (!has_object && !has_dead && !has_item)
		{
			return;
		}
		const int distance = chebyshev(active_game.m_player->m_player_x, active_game.m_player->m_player_y, tile_x, tile_y);
		json point;
		bool on_screen = false;
		tile_point(active_game, tile_x, tile_y, point, on_screen);
		const auto base_row = [&](int object_id, short type, const std::string& listed_name, short config_id, bool dead)
		{
			std::string name = listed_name;
			if (owner::is_npc(type))
			{
				name = hb::client::get_npc_config_name_by_id(&active_game, config_id);
			}
			json row = {{"object_id", object_id},
				{"kind", owner::is_player(type) ? "player" : (is_friendly_npc(type) ? "npc" : "creature")},
				{"name", name}, {"type", type}, {"tile", {tile_x, tile_y}}, {"distance", distance},
				{"on_screen", on_screen}, {"point", point}, {"dead", dead}};
			if (owner::is_npc(type))
			{
				row["npc_config_id"] = config_id;
			}
			return row;
		};
		if (has_object)
		{
			out.emplace_back(std::pair{distance, static_cast<int>(cell.m_object_id)},
				base_row(cell.m_object_id, cell.m_owner_type, cell.m_owner_name, cell.m_npc_config_id, false));
		}
		if (has_dead)
		{
			out.emplace_back(std::pair{distance, static_cast<int>(cell.m_dead_object_id)},
				base_row(cell.m_dead_object_id, cell.m_dead_owner_type, cell.m_dead_owner_name, cell.m_dead_npc_config_id, true));
		}
		if (has_item)
		{
			const CItem* config = hb::client::get_item_config(&active_game, cell.m_item_id);
			out.emplace_back(std::pair{distance, 100000 + cell.m_item_id},
				json{{"kind", "item"}, {"name", config != nullptr ? hb::client::get_item_base_name(*config) : std::string{}},
					{"item_id", cell.m_item_id}, {"tile", {tile_x, tile_y}}, {"distance", distance},
					{"on_screen", on_screen}, {"point", point}});
		}
	}

	bool agent_bridge::run_entities(const json&, const json& args, CGame& active_game, json& result, std::string& error)
	{
		if (!in_world(active_game))
		{
			error = "entities needs the world (not logged in)";
			return true;
		}
		std::vector<std::string> kinds;
		if (!read_string_list(args, "kinds", kinds, error))
		{
			return true;
		}
		for (const std::string& kind : kinds)
		{
			if (kind != "player" && kind != "npc" && kind != "creature" && kind != "item")
			{
				error = "unknown kind '" + kind + "' (player, npc, creature, item)";
				return true;
			}
		}
		int radius = 0;
		int max_count = default_entity_max;
		bool on_screen_only = false;
		if (!read_int(args, "radius", false, 0, 200, radius, error) || !read_int(args, "max", false, 1, 1000, max_count, error)
			|| !read_bool(args, "on_screen", on_screen_only, error))
		{
			return true;
		}
		std::vector<std::pair<std::pair<int, int>, json>> rows;
		for (int cell_x = 0; cell_x < hb::client::config::MapDataSizeX; ++cell_x)
		{
			for (int cell_y = 0; cell_y < hb::client::config::MapDataSizeY; ++cell_y)
			{
				cell_rows(active_game, cell_x, cell_y, rows);
			}
		}
		std::erase_if(rows, [&](const auto& entry)
		{
			const json& row = entry.second;
			return (!kinds.empty() && std::find(kinds.begin(), kinds.end(), row["kind"].get<std::string>()) == kinds.end())
				|| (radius > 0 && row["distance"].get<int>() > radius) || (on_screen_only && !row["on_screen"].get<bool>());
		});
		std::sort(rows.begin(), rows.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
		const std::size_t total = rows.size();
		const std::size_t kept = std::min<std::size_t>(total, static_cast<std::size_t>(max_count));
		json list = json::array();
		for (std::size_t i = 0; i < kept; ++i)
		{
			list.push_back(std::move(rows[i].second));
		}
		result["player_tile"] = {active_game.m_player->m_player_x, active_game.m_player->m_player_y};
		result["map"] = active_game.m_map_name;
		result["total"] = total;
		result["count"] = kept;
		result["truncated"] = kept < total;
		result["entities"] = std::move(list);
		return true;
	}

	bool agent_bridge::run_tile_to_screen(const json&, const json& args, CGame& active_game, json& result, std::string& error)
	{
		int tile_x = 0;
		int tile_y = 0;
		if (!in_world(active_game))
		{
			error = "tile_to_screen needs the world (not logged in)";
			return true;
		}
		if (!read_int(args, "x", true, -100000, 100000, tile_x, error) || !read_int(args, "y", true, -100000, 100000, tile_y, error))
		{
			return true;
		}
		json point;
		bool on_screen = false;
		if (!tile_point(active_game, tile_x, tile_y, point, on_screen))
		{
			error = "no renderer";
			return true;
		}
		result["tile"] = {tile_x, tile_y};
		result["in_bounds"] = tile_x >= 0 && tile_y >= 0 && tile_x < active_game.m_map_data->m_map_size_x
			&& tile_y < active_game.m_map_data->m_map_size_y;
		result["on_screen"] = on_screen;
		result["logical"] = point["logical"];
		result["window"] = point["window"];
		result["player_tile"] = {active_game.m_player->m_player_x, active_game.m_player->m_player_y};
		int back_x = 0;
		int back_y = 0;
		if (tile_at_ui(active_game, point["logical"][0].get<int>(), point["logical"][1].get<int>(), back_x, back_y))
		{
			result["resolves_to"] = {back_x, back_y};
			result["round_trip"] = back_x == tile_x && back_y == tile_y;
		}
		return true;
	}

	bool agent_bridge::run_walk_to(const json& id, const json& args, CGame& active_game, json& result, std::string& error)
	{
		int goal_x = 0;
		int goal_y = 0;
		int timeout_ms = default_walk_timeout_ms;
		bool wait = true;
		if (!in_world(active_game))
		{
			error = "walk_to needs the world (not logged in)";
			return true;
		}
		if (!read_int(args, "x", true, 0, 100000, goal_x, error) || !read_int(args, "y", true, 0, 100000, goal_y, error)
			|| !read_int(args, "timeout_ms", false, 1, max_timeout_ms, timeout_ms, error) || !read_bool(args, "wait", wait, error))
		{
			return true;
		}
		CPlayer& player = *active_game.m_player;
		if (goal_x >= active_game.m_map_data->m_map_size_x || goal_y >= active_game.m_map_data->m_map_size_y)
		{
			error = std::format("walk_to refused: ({},{}) is outside the map", goal_x, goal_y);
			return true;
		}
		// what a real ground click refuses (CGame's click handling): a dead player, a teleport, a damage move
		if (player.m_hp <= 0)
		{
			error = "walk_to refused: the player is dead";
			return true;
		}
		if (teleport_manager::get().is_active())
		{
			error = "walk_to refused: a teleport is in progress";
			return true;
		}
		if (player.m_damage_move != 0)
		{
			error = "walk_to refused: the player is being knocked back";
			return true;
		}
		// a real ground click's own move: a free controller takes the command, destination and turn choice; one
		// already moving only gets the new destination (the quick-action path)
		const char command = player.m_Controller.get_command();
		if (player.m_Controller.is_command_available())
		{
			player.m_Controller.set_command(hb::shared::action::Type::Move);
			player.m_Controller.set_destination(static_cast<short>(goal_x), static_cast<short>(goal_y));
			player.m_Controller.calculate_player_turn(player.m_player_x, player.m_player_y, active_game.m_map_data.get());
		}
		else if (hb::shared::action::is_step(command))
		{
			player.m_Controller.set_destination(static_cast<short>(goal_x), static_cast<short>(goal_y));
		}
		else
		{
			error = "walk_to refused: the player is busy with another command";
			return true;
		}
		if (m_walk)
		{
			finish_walk("superseded");
		}
		walk_job job;
		job.id = id;
		job.goal_x = goal_x;
		job.goal_y = goal_y;
		job.from_x = player.m_player_x;
		job.from_y = player.m_player_y;
		job.last_x = job.from_x;
		job.last_y = job.from_y;
		job.map = active_game.m_map_name;
		job.started = clock::now();
		job.last_progress = job.started;
		job.deadline = job.started + std::chrono::milliseconds(timeout_ms);
		if (!wait)
		{
			result = {{"status", "walking"}, {"goal", {goal_x, goal_y}}, {"from", {job.from_x, job.from_y}}};
			return true;
		}
		m_walk = std::move(job);
		return false; // settle_walk answers when the player arrives, is blocked or the time is up
	}

	void agent_bridge::finish_walk(std::string_view status, std::string_view reason)
	{
		if (!m_walk)
		{
			return;
		}
		const walk_job job = *m_walk;
		m_walk.reset();
		json result = {{"status", std::string(status)}, {"goal", {job.goal_x, job.goal_y}}, {"from", {job.from_x, job.from_y}},
			{"at", {job.last_x, job.last_y}}, {"map", job.map},
			{"elapsed_ms", std::chrono::duration_cast<std::chrono::milliseconds>(clock::now() - job.started).count()}};
		if (!reason.empty())
		{
			result["reason"] = std::string(reason);
		}
		queue_reply(job.id, result, {});
	}

	void agent_bridge::settle_walk(CGame& active_game)
	{
		if (!m_walk)
		{
			return;
		}
		walk_job& job = *m_walk;
		if (!in_world(active_game))
		{
			finish_walk("blocked", "left the world");
			return;
		}
		const CPlayer& player = *active_game.m_player;
		const clock::time_point now = clock::now();
		if (active_game.m_map_name != job.map)
		{
			job.last_x = player.m_player_x;
			job.last_y = player.m_player_y;
			finish_walk("blocked", "the map changed");
			return;
		}
		if (player.m_player_x != job.last_x || player.m_player_y != job.last_y)
		{
			job.last_x = player.m_player_x;
			job.last_y = player.m_player_y;
			job.last_progress = now;
		}
		CPlayerController& controller = active_game.m_player->m_Controller;
		const char command = controller.get_command();
		// the way a right click stops a moving player: the destination becomes the player's own tile
		const auto stop_walking = [&]() { controller.set_destination(player.m_player_x, player.m_player_y); };
		if (player.m_player_x == job.goal_x && player.m_player_y == job.goal_y && controller.is_command_available())
		{
			finish_walk("arrived");
		}
		else if (now >= job.deadline)
		{
			stop_walking();
			finish_walk("timeout");
		}
		else if (now - job.last_progress > std::chrono::milliseconds(walk_stall_ms) && controller.is_command_available())
		{
			stop_walking();
			finish_walk("blocked", "no step led nearer for 2.5 s");
		}
		else if ((!hb::shared::action::is_step(command) && command != hb::shared::action::Type::stop)
			|| controller.get_destination_x() != job.goal_x || controller.get_destination_y() != job.goal_y)
		{
			// someone else (the player, a click) took the controller or moved the destination
			finish_walk("superseded", "another command took the controller");
		}
	}

	bool agent_bridge::run_close_window(const json&, const json& args, CGame& active_game, json& result, std::string& error)
	{
		Screen_OnGame* on_game = active_game.on_game();
		if (on_game == nullptr || active_game.m_player == nullptr)
		{
			error = "close_window needs the world (not logged in)";
			return true;
		}
		DialogBoxManager& dialogs = on_game->get_dialog_box_manager();
		const auto name = args.find("name");
		const auto dialog_id = args.find("dialog_id");
		json closed = json::array();
		const auto close_one = [&](const IDialogBox* dialog)
		{
			const int box_id = static_cast<int>(dialog->get_id());
			const bool was_enabled = dialogs.is_enabled(box_id);
			dialogs.disable_dialog_box(box_id);
			// a dialog's on_disable can cancel the close: list only the ones that really closed
			if (was_enabled && !dialogs.is_enabled(box_id))
			{
				closed.push_back({{"name", DialogBoxManager::agent_dialog_name(dialog->get_id())}, {"dialog_id", box_id}});
			}
		};
		if (name != args.end() && name->is_string())
		{
			const std::string& wanted = name->get_ref<const std::string&>();
			if (wanted != "all")
			{
				const IDialogBox* known = nullptr;
				for (int box_id = 0; box_id < max_dialog_id && known == nullptr; ++box_id)
				{
					const IDialogBox* candidate = dialogs.get_dialog_box(box_id);
					if (candidate != nullptr && DialogBoxManager::agent_dialog_name(candidate->get_id()) == wanted)
					{
						known = candidate;
					}
				}
				if (known == nullptr)
				{
					error = "close_window: unknown window name '" + wanted.substr(0, 64) + "' (see widgets for the open ones)";
					return true;
				}
				if (is_permanent_dialog(known->get_id()))
				{
					error = "close_window refuses '" + wanted + "': it is part of the always-on HUD";
					return true;
				}
			}
			for (const IDialogBox* dialog : dialogs.agent_dialogs_top_to_bottom())
			{
				if ((wanted == "all" && !is_permanent_dialog(dialog->get_id()))
					|| DialogBoxManager::agent_dialog_name(dialog->get_id()) == wanted)
				{
					close_one(dialog);
				}
			}
		}
		else if (dialog_id != args.end() && dialog_id->is_number_integer())
		{
			if (is_permanent_dialog(static_cast<DialogBoxId::Type>(dialog_id->get<int>())))
			{
				error = "close_window refuses dialog_id " + std::to_string(dialog_id->get<int>()) + ": it is part of the always-on HUD";
				return true;
			}
			for (const IDialogBox* dialog : dialogs.agent_dialogs_top_to_bottom())
			{
				if (static_cast<int>(dialog->get_id()) == dialog_id->get<int>())
				{
					close_one(dialog);
				}
			}
		}
		else
		{
			error = "close_window requires 'name' (a dialog name or \"all\") or an integer 'dialog_id'";
			return true;
		}
		result["closed"] = std::move(closed);
		return true;
	}

	bool agent_bridge::run_set_audio(const json&, const json& args, CGame&, json& result, std::string& error)
	{
		// audio_manager's setters change the live mixer only: nothing here writes settings.json (config_manager
		// holds the saved values and is not touched)
		audio_manager& audio = audio_manager::get();
		int master = audio.get_master_volume();
		int music = audio.get_music_volume();
		int effects = audio.get_sound_volume();
		const bool set_master = args.contains("master") && !args["master"].is_null();
		const bool set_music = args.contains("music") && !args["music"].is_null();
		const bool set_effects = args.contains("effects") && !args["effects"].is_null();
		if (!read_int(args, "master", false, 0, 100, master, error) || !read_int(args, "music", false, 0, 100, music, error)
			|| !read_int(args, "effects", false, 0, 100, effects, error))
		{
			return true;
		}
		if (set_master)
		{
			audio.set_master_volume(master);
		}
		if (set_music)
		{
			audio.set_music_volume(music);
		}
		if (set_effects)
		{
			audio.set_sound_volume(effects);
		}
		result["master"] = audio.get_master_volume();
		result["music"] = audio.get_music_volume();
		result["effects"] = audio.get_sound_volume();
		result["persisted"] = false;
		return true;
	}

	constexpr std::size_t send_packet_reply_bytes = 256; // the reply echoes at most this many bytes of what went out

	// An integer argument that may use the whole range of a wire field; absent or null leaves 'out' (zero) alone
	static bool read_wide(const agent_bridge::json& args, std::string_view key, std::int64_t low, std::int64_t high,
		std::int64_t& out, std::string& error)
	{
		const auto found = args.find(key);
		if (found == args.end() || found->is_null())
		{
			return true;
		}
		const bool in_range = found->is_number_unsigned()
			? found->get<std::uint64_t>() <= static_cast<std::uint64_t>(high)
			: found->is_number_integer() && found->get<std::int64_t>() >= low && found->get<std::int64_t>() <= high;
		if (!in_range)
		{
			error = std::format("'{}' must be an integer in {}..{}", key, low, high);
			return false;
		}
		out = found->is_number_unsigned() ? static_cast<std::int64_t>(found->get<std::uint64_t>()) : found->get<std::int64_t>();
		return true;
	}

	// Hex digits with optional whitespace between bytes; false on an odd digit count or a stray character
	static bool decode_hex(std::string_view text, std::vector<char>& bytes)
	{
		int high = -1;
		for (const char c : text)
		{
			if (c == ' ' || c == '\t' || c == '\r' || c == '\n')
			{
				continue;
			}
			int digit = 0;
			if (c >= '0' && c <= '9') digit = c - '0';
			else if (c >= 'a' && c <= 'f') digit = c - 'a' + 10;
			else if (c >= 'A' && c <= 'F') digit = c - 'A' + 10;
			else return false;
			if (high < 0)
			{
				high = digit;
			}
			else
			{
				bytes.push_back(static_cast<char>((high << 4) | digit));
				high = -1;
			}
		}
		return high < 0;
	}

	static std::string encode_hex(const char* data, std::size_t size)
	{
		std::string text;
		text.reserve(size * 2);
		for (std::size_t i = 0; i < size; ++i)
		{
			text += std::format("{:02x}", static_cast<unsigned char>(data[i]));
		}
		return text;
	}

	/// <summary>Exploit testing: one hand-built game packet through the live link (net_link::send, so
	/// framing, encryption and the link's own size cap apply). Two forms.</summary>
	/// <tags>send_packet, exploit testing</tags>
	/// <remarks>Common: a CommandCommon packet from sub_type (the header's msg_type) and an optional hex payload, the bytes
	/// of that sub-type's protocol 5 struct after the header; no payload is the header-only form. Raw: msg_id, msg_type
	/// and hex, the payload after the 6-byte header (u32 msg_id + u16 msg_type, little-endian), which the bridge
	/// prepends.</remarks>
	bool agent_bridge::run_send_packet(const json&, const json& args, CGame& active_game, json& result, std::string& error)
	{
		const bool raw = args.contains("hex") || args.contains("msg_id") || args.contains("msg_type");
		const bool common = args.contains("sub_type");
		if (raw == common)
		{
			error = "give either sub_type (a CommandCommon packet) or msg_id, msg_type and hex (a raw packet), not both or neither";
			return true;
		}

		std::vector<char> bytes;
		if (common)
		{
			for (const std::string_view legacy : { "x", "y", "dir", "v1", "v2", "v3", "v4", "text" })
			{
				if (args.contains(legacy))
				{
					error = std::format("'{}' is gone: protocol 5 has one layout per sub_type, so give the bytes after the header as 'payload' (hex)", legacy);
					return true;
				}
			}
			std::int64_t sub_type = 0;
			if (!read_wide(args, "sub_type", 0, 65535, sub_type, error))
			{
				return true;
			}
			const auto envelope = hb::net::make_common_request<hb::net::PacketRequestHeaderOnly>(static_cast<std::uint16_t>(sub_type));
			const char* first = reinterpret_cast<const char*>(&envelope);
			bytes.assign(first, first + sizeof(envelope));
			const auto payload = args.find("payload");
			if (payload != args.end() && !payload->is_null())
			{
				if (!payload->is_string() || !decode_hex(payload->get<std::string>(), bytes))
				{
					error = "'payload' must be a string of an even number of hex digits (whitespace allowed)";
					return true;
				}
			}
		}
		else
		{
			std::int64_t msg_id = 0, msg_type = 0;
			if (!read_wide(args, "msg_id", 0, std::numeric_limits<std::uint32_t>::max(), msg_id, error)
				|| !read_wide(args, "msg_type", 0, 65535, msg_type, error))
			{
				return true;
			}
			if (!args.contains("msg_id") || !args.contains("msg_type") || !args.contains("hex") || !args["hex"].is_string())
			{
				error = "a raw packet needs 'msg_id', 'msg_type' and 'hex' (a string)";
				return true;
			}
			hb::net::PacketHeader header{};
			header.msg_id = static_cast<std::uint32_t>(msg_id);
			header.msg_type = static_cast<std::uint16_t>(msg_type);
			const char* first = reinterpret_cast<const char*>(&header);
			bytes.assign(first, first + sizeof(header));
			if (!decode_hex(args["hex"].get<std::string>(), bytes))
			{
				error = "'hex' must be an even number of hex digits (whitespace allowed)";
				return true;
			}
		}

		if (bytes.size() > static_cast<std::size_t>(hb::shared::limits::MsgBufferSize))
		{
			error = std::format("the packet is {} bytes; the client's cap is {}", bytes.size(), hb::shared::limits::MsgBufferSize);
			return true;
		}

		if (!hb::client::send_game_packet_raw(&active_game, bytes.data(), static_cast<std::uint32_t>(bytes.size())))
		{
			error = "the packet was not sent: no open game link, or the link refused it";
			return true;
		}
		const std::size_t shown = std::min(bytes.size(), send_packet_reply_bytes);
		result["form"] = common ? "common" : "raw";
		result["size"] = bytes.size();
		result["bytes"] = encode_hex(bytes.data(), shown);
		result["truncated"] = shown < bytes.size();
		return true;
	}

	// three decimals keep a read's rows short on the wire
	static double round_ms(double value)
	{
		return std::round(value * 1000.0) / 1000.0;
	}

	// Bytes as MB, to the same three places
	static double to_mb(std::uint64_t bytes)
	{
		return round_ms(static_cast<double>(bytes) / (1024.0 * 1024.0));
	}

	static agent_bridge::json frame_trace_summary(const std::vector<frame_sample>& samples)
	{
		agent_bridge::json summary = {{"frames", samples.size()}};
		if (samples.empty())
		{
			return summary;
		}
		std::vector<double> present;
		present.reserve(samples.size());
		double work_total = 0.0, work_max = 0.0, call_total = 0.0, call_max = 0.0, draw_total = 0.0, draw_max = 0.0;
		double texture_total = 0.0, texture_max = 0.0, background_total = 0.0, background_max = 0.0;
		std::uint64_t updates = 0, texture_loads = 0, gpu_max = 0, cpu_max = 0, background_draws = 0;
		int unlock[4] = {};
		int world = 0, moving = 0, still_while_moving = 0, still_while_moving_fractional = 0;
		int tracked = 0, tracked_moving = 0;
		for (const frame_sample& sample : samples)
		{
			tracked += sample.tracked_found;
			tracked_moving += sample.tracked_found && sample.tracked_moving;
			present.push_back(sample.present_ms);
			work_total += sample.work_ms;
			work_max = std::max(work_max, sample.work_ms);
			call_total += sample.present_call_ms;
			call_max = std::max(call_max, sample.present_call_ms);
			updates += sample.updates;
			texture_loads += sample.texture_loads;
			texture_total += sample.texture_ms;
			texture_max = std::max(texture_max, sample.texture_ms);
			gpu_max = std::max(gpu_max, sample.resident_gpu_bytes);
			cpu_max = std::max(cpu_max, sample.resident_cpu_bytes);
			for (int bit = 0; bit < 4; ++bit)
			{
				unlock[bit] += (sample.unlock >> bit) & 1;
			}
			if (sample.in_world)
			{
				++world;
				draw_total += sample.draw_objects_ms;
				draw_max = std::max(draw_max, sample.draw_objects_ms);
				background_total += sample.background_ms;
				background_max = std::max(background_max, sample.background_ms);
				background_draws += sample.background_draws;
				if (sample.moving)
				{
					++moving;
					still_while_moving += sample.camera_dx == 0 && sample.camera_dy == 0;
					still_while_moving_fractional += sample.camera_fdx == 0.0f && sample.camera_fdy == 0.0f;
				}
			}
		}
		std::vector<double> sorted = present;
		std::sort(sorted.begin(), sorted.end());
		const auto percentile = [&sorted](double p)
		{
			return round_ms(sorted[std::min(sorted.size() - 1, static_cast<std::size_t>(p * static_cast<double>(sorted.size())))]);
		};
		const double median = sorted[sorted.size() / 2];
		const double count = static_cast<double>(samples.size());
		// a hitch: a present gap half again the median (a dropped or late frame)
		const auto hitches = std::count_if(present.begin(), present.end(), [median](double ms) { return ms > median * 1.5; });

		summary["present_ms"] = {{"min", round_ms(sorted.front())}, {"p50", round_ms(median)}, {"p95", percentile(0.95)},
			{"p99", percentile(0.99)}, {"max", round_ms(sorted.back())},
			{"avg", round_ms(std::accumulate(present.begin(), present.end(), 0.0) / count)}};
		summary["hitches"] = hitches;
		summary["work_ms"] = {{"avg", round_ms(work_total / count)}, {"max", round_ms(work_max)}};
		summary["present_call_ms"] = {{"avg", round_ms(call_total / count)}, {"max", round_ms(call_max)}};
		summary["updates_per_frame"] = round_ms(static_cast<double>(updates) / count);
		summary["unlock"] = {{"movement", unlock[0]}, {"rotation", unlock[1]}, {"animation_end", unlock[2]},
			{"attack_cooldown", unlock[3]}};
		summary["texture"] = {{"loads", texture_loads}, {"ms", round_ms(texture_total)}, {"frame_max_ms", round_ms(texture_max)},
			{"resident_gpu_max_mb", to_mb(gpu_max)}, {"resident_gpu_now_mb", to_mb(samples.back().resident_gpu_bytes)},
			{"resident_cpu_max_mb", to_mb(cpu_max)}, {"resident_cpu_now_mb", to_mb(samples.back().resident_cpu_bytes)}};
		summary["world_frames"] = world;
		summary["moving_frames"] = moving;
		summary["still_while_moving"] = still_while_moving;  // whole-pixel camera
		summary["still_while_moving_fractional"] = still_while_moving_fractional;  // with the sub-pixel remainder
		summary["tracked_frames"] = tracked;  // frames the tracked entity was on a loaded cell
		summary["tracked_moving_frames"] = tracked_moving;
		if (world > 0)
		{
			summary["draw_objects_ms"] = {{"avg", round_ms(draw_total / world)}, {"max", round_ms(draw_max)}};
			summary["background_ms"] = {{"avg", round_ms(background_total / world)}, {"max", round_ms(background_max)}};
			summary["background_draws_per_frame"] = round_ms(static_cast<double>(background_draws) / world);
		}
		return summary;
	}

	/// <summary>Runs frame_trace (HH-0141): arm {capacity} starts an empty ring; read {max} returns the most
	/// recent rows and a summary of all held; clear stops and drops the ring.</summary>
	/// <tags>frame trace</tags>
	bool agent_bridge::run_frame_trace(const json&, const json& args, CGame& active_game, json& result, std::string& error)
	{
		frame_trace& trace = frame_trace::get();
		const auto action = args.find("action");
		if (action == args.end() || !action->is_string())
		{
			error = "'action' must be \"arm\", \"read\" or \"clear\"";
			return true;
		}
		const std::string& name = action->get_ref<const std::string&>();
		if (name == "arm")
		{
			int capacity = static_cast<int>(frame_trace::default_capacity);
			int object_id = 0;
			if (!read_int(args, "capacity", false, 1, static_cast<int>(frame_trace::max_capacity), capacity, error)
				|| !read_int(args, "object_id", false, 0, UINT16_MAX, object_id, error))
			{
				return true;
			}
			const hb::shared::render::IRenderer* renderer = active_game.m_Renderer;
			trace.arm(static_cast<std::size_t>(capacity), renderer ? renderer->get_texture_load_count() : 0,
				renderer ? renderer->get_texture_load_ms() : 0.0, renderer ? renderer->get_pacing_spin_ms() : 0.0,
				static_cast<std::uint16_t>(object_id));
		}
		else if (name == "read")
		{
			int max = static_cast<int>(frame_trace::default_capacity);
			if (!read_int(args, "max", false, 0, static_cast<int>(frame_trace::max_capacity), max, error))
			{
				return true;
			}
			const std::vector<frame_sample> held = trace.samples();
			result["summary"] = frame_trace_summary(held);
			if (const auto* window = active_game.get_window())
			{
				const hb::shared::render::display_settings& display = window->get_display_settings();
				result["display"] = {{"vsync", display.vsync}, {"refresh_cap", display.refresh_rate},
					{"monitor_hz", round_ms(window->get_refresh_rate())}};
			}
			result["columns"] = {"frame", "at_ms", "present_ms", "work_ms", "present_call_ms", "updates", "unlock",
				"in_world", "time_sample", "camera_x", "camera_y", "camera_dx", "camera_dy", "camera_fx", "camera_fy",
				"camera_fdx", "camera_fdy", "moving", "progress", "offset_x", "offset_y", "draw_objects_ms", "texture_loads",
				"texture_ms", "resident_gpu_mb", "resident_cpu_mb", "tracked_found", "tracked_tile_x", "tracked_tile_y",
				"tracked_moving", "tracked_progress", "tracked_offset_x", "tracked_offset_y", "tracked_action",
				"tracked_anim_frame", "background_ms", "background_draws", "pacing_spin_ms"};
			result["tracked_id"] = trace.tracked_id();
			json rows = json::array();
			const std::size_t first = held.size() - std::min(held.size(), static_cast<std::size_t>(max));
			for (std::size_t i = first; i < held.size(); ++i)
			{
				const frame_sample& s = held[i];
				rows.push_back({s.frame, round_ms(s.at_ms), round_ms(s.present_ms), round_ms(s.work_ms), round_ms(s.present_call_ms),
					s.updates, s.unlock, s.in_world, s.time_sample, s.camera_x, s.camera_y, s.camera_dx, s.camera_dy,
					round_ms(s.camera_fx), round_ms(s.camera_fy), round_ms(s.camera_fdx), round_ms(s.camera_fdy), s.moving,
					round_ms(s.progress), round_ms(s.offset_x), round_ms(s.offset_y), round_ms(s.draw_objects_ms),
					s.texture_loads, round_ms(s.texture_ms), to_mb(s.resident_gpu_bytes), to_mb(s.resident_cpu_bytes),
					s.tracked_found, s.tracked_tile_x, s.tracked_tile_y, s.tracked_moving, round_ms(s.tracked_progress),
					round_ms(s.tracked_offset_x), round_ms(s.tracked_offset_y), s.tracked_action, s.tracked_anim_frame,
					round_ms(s.background_ms), s.background_draws, round_ms(s.pacing_spin_ms)});
			}
			result["rows"] = std::move(rows);
		}
		else if (name == "clear")
		{
			trace.clear();
		}
		else
		{
			error = "'action' must be \"arm\", \"read\" or \"clear\"";
			return true;
		}
		result["armed"] = trace.armed();
		result["capacity"] = trace.capacity();
		result["held"] = trace.held();
		result["recorded"] = trace.recorded();
		return true;
	}

	/// <summary>Runs anim_tune (HH-0140 G4 S5), the animation tuning view. hold {object_id, anim, dir, speed_pct,
	/// loop} plays one entity's clip on the view's clock; set {speed_pct, paused, loop, frame}
	/// changes it (frame scrubs, paused); release gives the entity back; reload {path} reloads the
	/// clip library (default general/config/animations.json, an archive entry path); status reports. Every reply carries the
	/// view's state.</summary>
	/// <tags>animation tuning, anim_tune</tags>
	bool agent_bridge::run_anim_tune(const json&, const json& args, CGame& active_game, json& result, std::string& error)
	{
		namespace anim = hb::client::animation;
		anim::tuning& view = anim::tuning::get();
		const auto action = args.find("action");
		const std::string name = action != args.end() && action->is_string() ? action->get<std::string>() : std::string();
		int speed_pct = static_cast<int>(std::lround(view.speed() * 100.0));
		bool loop = view.loop();
		if (!read_int(args, "speed_pct", false, 1, 1000, speed_pct, error) || !read_bool(args, "loop", loop, error))
		{
			return true;
		}
		if (name == "hold")
		{
			int object_id = 0;
			int anim_action = 0;
			int dir = 5;
			if (!read_int(args, "object_id", true, 1, UINT16_MAX, object_id, error)
				|| !read_int(args, "anim", true, 0, hb::client::config::TotalAction - 1, anim_action, error)
				|| !read_int(args, "dir", false, 1, 8, dir, error))
			{
				return true;
			}
			if (!in_world(active_game))
			{
				error = "not in the world";
				return true;
			}
			// d-040: the local player's controller keeps its own timeline
			if (object_id == active_game.m_player->m_player_object_id)
			{
				error = "the local player cannot be held";
				return true;
			}
			view.hold(static_cast<uint16_t>(object_id), anim_action, static_cast<hb::shared::direction::direction>(dir),
				speed_pct / 100.0, loop);
		}
		else if (name == "set")
		{
			bool paused = view.paused();
			int frame = -1;
			if (!read_bool(args, "paused", paused, error) || !read_int(args, "frame", false, 0, INT8_MAX, frame, error))
			{
				return true;
			}
			view.set_speed(speed_pct / 100.0);
			view.set_loop(loop);
			view.set_paused(paused);
			if (frame >= 0)
			{
				view.seek(frame);
			}
		}
		else if (name == "release")
		{
			view.release();
		}
		else if (name == "reload")
		{
			const auto path = args.find("path");
			if (path != args.end() && !path->is_null() && !path->is_string())
			{
				error = "'path' must be a string";
				return true;
			}
			const std::string file = path != args.end() && path->is_string() ? path->get<std::string>()
				: std::string("general/config/animations.json");
			bool loaded = false;
			try
			{
				loaded = anim::library::get().load(hb::client::asset_library::get().read_text(file));
			}
			catch (const std::exception& e)
			{
				hb::logger::error("animations reload: {}", e.what());
			}
			result["loaded"] = loaded;
			view.restart();
		}
		else if (name != "status")
		{
			error = "'action' must be \"hold\", \"set\", \"release\", \"reload\" or \"status\"";
			return true;
		}
		result["object_id"] = view.object_id();
		result["anim"] = view.action();
		result["dir"] = static_cast<int>(view.dir());
		result["speed_pct"] = static_cast<int>(std::lround(view.speed() * 100.0));
		result["paused"] = view.paused();
		result["loop"] = view.loop();
		result["driven"] = view.driven();
		result["frame"] = view.frame();
		result["frame_ms"] = view.frame_ms();
		result["view_ms"] = round_ms(view.view_ms());
		return true;
	}

	/// <summary>Runs manufacture_test (HH-0073), which drives the manufacture dialog into states a live session rarely
	/// reaches. open {progress, skill} (re)opens the recipe list; skill lists it as if Manufacturing
	/// were that high (client side only); progress at or above 0 then picks that display slot, as a click
	/// would; success {item_id, item_count} and fail feed a made-up build-item result through the
	/// real crafting handler; clear {index} empties one recipe display slot, as a rebuild would;
	/// status reports. Every reply carries the dialog's state.</summary>
	/// <tags>manufacture, recipe</tags>
	bool agent_bridge::run_manufacture_test(const json&, const json& args, CGame& active_game, json& result, std::string& error)
	{
		Screen_OnGame* on_game = active_game.on_game();
		if (on_game == nullptr || !in_world(active_game))
		{
			error = "manufacture_test needs the world (not logged in)";
			return true;
		}
		DialogBoxManager& dialogs = on_game->get_dialog_box_manager();
		auto& recipes = build_item_manager::get().get_display_list();
		const auto action = args.find("action");
		const std::string name = action != args.end() && action->is_string() ? action->get<std::string>() : std::string();
		if (name == "open")
		{
			int progress = -1;
			auto& skill = active_game.m_player->m_skill_mastery[13];
			int list_skill = skill;
			if (!read_int(args, "progress", false, -1, static_cast<int>(recipes.size()) - 1, progress, error)
				|| !read_int(args, "skill", false, 0, 100, list_skill, error))
			{
				return true;
			}
			// skill lists the recipes as if Manufacturing were that high; only this client-side rebuild sees it
			const uint8_t held_skill = skill;
			skill = static_cast<uint8_t>(list_skill);
			dialogs.disable_dialog_box(DialogBoxId::Manufacture);
			dialogs.enable_dialog_box(DialogBoxId::Manufacture, DialogBoxId::Magic, 0, 0);
			skill = held_skill;
			if (progress >= 0)
			{
				auto* manufacture = dialogs.get_dialog_as<DialogBox_Manufacture>(DialogBoxId::Manufacture);
				manufacture->m_mode = DialogBox_Manufacture::mode::manufacture_waiting;
				manufacture->m_progress = progress;
			}
		}
		else if (name == "success")
		{
			int item_id = 1;
			int item_count = 0;
			if (!read_int(args, "item_id", false, INT16_MIN, INT16_MAX, item_id, error)
				|| !read_int(args, "item_count", false, INT16_MIN, INT16_MAX, item_count, error))
			{
				return true;
			}
			hb::net::PacketNotifyBuildItemResult packet{};
			packet.item_id = static_cast<int16_t>(item_id);
			packet.item_count = static_cast<int16_t>(item_count);
			on_game->get_crafting_manager().handle_build_item_success(reinterpret_cast<char*>(&packet), sizeof(packet));
		}
		else if (name == "fail")
		{
			on_game->get_crafting_manager().handle_build_item_fail(nullptr, 0);
		}
		else if (name == "clear")
		{
			int index = 0;
			if (!read_int(args, "index", true, 0, static_cast<int>(recipes.size()) - 1, index, error))
			{
				return true;
			}
			recipes[index].reset();
		}
		else if (name != "status")
		{
			error = "'action' must be \"open\", \"success\", \"fail\", \"clear\" or \"status\"";
			return true;
		}
		const auto* manufacture = dialogs.get_dialog_as<DialogBox_Manufacture>(DialogBoxId::Manufacture);
		result["enabled"] = dialogs.is_enabled(DialogBoxId::Manufacture);
		result["mode"] = static_cast<int>(manufacture->m_mode);
		result["progress"] = manufacture->m_progress;
		result["slot_1"] = manufacture->m_slot_1;
		result["recipes"] = static_cast<int>(std::count_if(recipes.begin(), recipes.end(),
			[](const auto& recipe) { return recipe != nullptr; }));
		return true;
	}

	namespace bridge_dialog_test
	{
		// The player values dialog_test overrides, held until restore puts them back
		struct dialog_test_held
		{
			bool held = false;
			int lu_point = 0;
			int16_t lu_str = 0;
			int gizon = 0;
		};
	}
	static bridge_dialog_test::dialog_test_held g_dialog_test_held;

	static bool has_item(const CGame& game, int index)
	{
		return index >= 0 && index < hb::shared::limits::MaxItems && game.m_player->m_item_list[index] != nullptr;
	}

	/// <summary>Runs the defending-town report through the normal incoming notification handler.</summary>
	static void show_crusade_report_test(CGame& game, std::string_view action, nlohmann::json& result)
	{
		const CPlayer& player = *game.m_player;
		const std::string_view map_name = player.m_aresden ? "aresden" : "elvine";
		hb::net::PacketNotifyGrandMagicReport packet{};
		packet.header.msg_id = hb::shared::net::MsgId::Notify;
		packet.header.msg_type = hb::shared::net::Notify::grand_magic_result;
		write_fixed_text(packet.map_name, map_name);
		if (action == "crusade_report_destroyed")
			packet.crashed_structures = 1;
		if (action != "crusade_report_no_damage")
			packet.structure_damage = 25;
		packet.active_structures = 2;

		auto& dialogs = game.on_game()->get_dialog_box_manager();
		dialogs.disable_dialog_box(DialogBoxId::Text);
		NetworkMessageManager incoming(&game);
		incoming.process_message(packet.header.msg_id, reinterpret_cast<char*>(&packet), sizeof(packet));
		result["map"] = map_name;
		result["dialog_open"] = dialogs.is_enabled(DialogBoxId::Text);
		result["lines"] = game.on_game()->m_msg_text_list;
	}

	/// <summary>Runs the Elvine warning through the normal incoming notification handler.</summary>
	static void show_elvine_bombing_warning_test(CGame& game, nlohmann::json& result)
	{
		constexpr std::int16_t elvine_bombing_phase = 3;
		hb::net::PacketNotifyMeteorStrikeComing packet{};
		packet.header.msg_id = hb::shared::net::MsgId::Notify;
		packet.header.msg_type = hb::shared::net::Notify::meteor_strike_coming;
		packet.phase = elvine_bombing_phase;

		NetworkMessageManager incoming(&game);
		incoming.process_message(packet.header.msg_id, reinterpret_cast<char*>(&packet), sizeof(packet));
		result["text"] = game.on_game()->m_top_msg;
	}

	/// <summary>Runs dialog_test (HH-0092): opens a dialog in a state a test character cannot reach, with made-up client-side values.
	/// It sends nothing itself and changes nothing on the server. Close it with close_window, then restore.</summary>
	/// <tags>dialog_test, crusade, manufacture</tags>
	/// <remarks>An open dialog runs its own update: the crusade dialogs request middleland's map status every 10 s, as they do live, and a click sends what a click sends.
	/// Sub-commands:
	/// item_upgrade {stones, item}: the stone upgrade with its slot panel; item (an inventory index) fills the slot.
	/// majestic {points}: the majestic stat table with that many points.
	/// level_up {points, pending}: level-up with points to spend (hover a + to light it); pending adds strength.
	/// crusade {role}: the soldier (1), constructor (2) or commander (3) dialog.
	/// manufacture {progress, items}: a recipe as buildable, with items (inventory indices) in its slots.
	/// crusade_report_no_damage, crusade_report_destroyed, crusade_report_damaged: show the signed-in
	/// citizen's defending-town report. elvine_bombing_warning: show the Elvine top-screen warning.
	/// restore: puts back the level-up points, pending strength and majestic points it changed.</remarks>
	bool agent_bridge::run_dialog_test(const json&, const json& args, CGame& active_game, json& result, std::string& error)
	{
		Screen_OnGame* on_game = active_game.on_game();
		if (on_game == nullptr || !in_world(active_game))
		{
			error = "dialog_test needs the world (not logged in)";
			return true;
		}
		DialogBoxManager& dialogs = on_game->get_dialog_box_manager();
		CPlayer& player = *active_game.m_player;
		const auto action = args.find("action");
		const std::string name = action != args.end() && action->is_string() ? action->get<std::string>() : std::string();
		if (name == "crusade_report_no_damage" || name == "crusade_report_destroyed" || name == "crusade_report_damaged")
		{
			if (!player.m_citizen)
				error = "a Crusade defender report needs an Aresden or Elvine citizen";
			else
				show_crusade_report_test(active_game, name, result);
			return true;
		}
		if (name == "elvine_bombing_warning")
		{
			show_elvine_bombing_warning_test(active_game, result);
			return true;
		}
		const auto hold = [&]
		{
			if (!g_dialog_test_held.held)
			{
				g_dialog_test_held = {true, player.m_lu_point, player.m_lu_str, on_game->m_gizon_item_upgrade_left};
			}
		};
		const auto reopen = [&](DialogBoxId::Type id, int type)
		{
			dialogs.disable_dialog_box(id);
			dialogs.enable_dialog_box(id, type, 0, 0);
		};

		if (name == "item_upgrade")
		{
			int stones = 3;
			int item = -1;
			if (!read_int(args, "stones", false, 0, 99, stones, error) || !read_int(args, "item", false, -1, hb::shared::limits::MaxItems - 1, item, error))
			{
				return true;
			}
			if (item >= 0 && !has_item(active_game, item))
			{
				error = "'item' is an empty inventory slot";
				return true;
			}
			reopen(DialogBoxId::ItemUpgrade, static_cast<int>(DialogBox_ItemUpgrade::mode::select_upgrade_type));
			auto* upgrade = dialogs.get_dialog_as<DialogBox_ItemUpgrade>(DialogBoxId::ItemUpgrade);
			upgrade->m_mode = DialogBox_ItemUpgrade::mode::stone_upgrade;
			upgrade->m_stone_xelima_count = stones;
			upgrade->m_stone_merien_count = stones;
			upgrade->m_selected_item_index = item;
		}
		else if (name == "majestic")
		{
			int points = 50;
			if (!read_int(args, "points", false, 1, 9999, points, error))
			{
				return true;
			}
			hold();
			on_game->m_gizon_item_upgrade_left = points;
			reopen(DialogBoxId::ChangeStatsMajestic, 0);
		}
		else if (name == "level_up")
		{
			int points = 10;
			int pending = 0;
			if (!read_int(args, "points", false, 1, 9999, points, error) || !read_int(args, "pending", false, 0, 99, pending, error))
			{
				return true;
			}
			hold();
			player.m_lu_point = points;
			player.m_lu_str = static_cast<int16_t>(pending);
			reopen(DialogBoxId::LevelUpSetting, 0);
		}
		else if (name == "crusade")
		{
			int role = 1;
			if (!read_int(args, "role", false, 1, 3, role, error))
			{
				return true;
			}
			constexpr DialogBoxId::Type roles[] = {DialogBoxId::CrusadeSoldier, DialogBoxId::CrusadeConstructor, DialogBoxId::CrusadeCommander};
			reopen(roles[role - 1], 0);
		}
		else if (name == "manufacture")
		{
			auto& recipes = build_item_manager::get().get_display_list();
			int progress = 0;
			if (!read_int(args, "progress", false, 0, static_cast<int>(recipes.size()) - 1, progress, error))
			{
				return true;
			}
			std::array<int, 6> slots;
			slots.fill(-1);
			const auto items = args.find("items");
			if (items != args.end())
			{
				if (!items->is_array() || items->size() > slots.size())
				{
					error = "'items' must be an array of up to 6 inventory indices";
					return true;
				}
				for (std::size_t i = 0; i < items->size(); ++i)
				{
					const json& index = (*items)[i];
					if (!index.is_number_integer() || !has_item(active_game, index.get<int>()))
					{
						error = std::format("'items'[{}] is not an inventory index holding an item", i);
						return true;
					}
					slots[i] = index.get<int>();
				}
			}
			// Opening rebuilds the recipe list, so the slot is checked after it
			reopen(DialogBoxId::Manufacture, DialogBoxId::Magic);
			if (!recipes[progress])
			{
				error = std::format("no recipe is listed at {}", progress);
				return true;
			}
			recipes[progress]->m_build_enabled = true;
			auto* manufacture = dialogs.get_dialog_as<DialogBox_Manufacture>(DialogBoxId::Manufacture);
			manufacture->m_mode = DialogBox_Manufacture::mode::manufacture_waiting;
			manufacture->m_progress = progress;
			manufacture->m_slot_1 = slots[0];
			manufacture->m_slot_2 = slots[1];
			manufacture->m_slot_3 = slots[2];
			manufacture->m_slot_4 = slots[3];
			manufacture->m_slot_5 = slots[4];
			manufacture->m_slot_6 = slots[5];
		}
		else if (name == "restore")
		{
			if (g_dialog_test_held.held)
			{
				player.m_lu_point = g_dialog_test_held.lu_point;
				player.m_lu_str = g_dialog_test_held.lu_str;
				on_game->m_gizon_item_upgrade_left = g_dialog_test_held.gizon;
				g_dialog_test_held = {};
			}
		}
		else
		{
			error = "'action' must be item_upgrade, majestic, level_up, crusade, manufacture, restore, "
				"crusade_report_no_damage, crusade_report_destroyed, crusade_report_damaged or elvine_bombing_warning";
			return true;
		}
		result["lu_point"] = player.m_lu_point;
		result["lu_str"] = player.m_lu_str;
		result["majestic_points"] = on_game->m_gizon_item_upgrade_left;
		result["holding"] = g_dialog_test_held.held;
		return true;
	}

	// The most steps one motion_test burst sends: the ring's capacity. Each timing refusal adds 1000 to a level
	// the server drains 1 per ms and disconnects above 10000, so leave 10 s between bursts.
	constexpr int motion_test_max_burst = hb::client::action::in_flight_capacity;
	// The time a burst waits after the last one, so the refusals never add up to a disconnect.
	constexpr std::chrono::milliseconds motion_test_burst_cooldown{10000};
	// How far forge_origin may shift the claimed origin, per axis.
	constexpr int motion_test_max_forge = 3;

	static std::optional<std::chrono::steady_clock::time_point> g_motion_test_last_burst;

	/// <summary>True when the tile is in the loaded map window, where set_owner can place the player.</summary>
	static bool in_map_window(const CMapData& map, int x, int y)
	{
		return x >= map.m_pivot_x && x < map.m_pivot_x + hb::client::config::MapDataSizeX
			&& y >= map.m_pivot_y && y < map.m_pivot_y + hb::client::config::MapDataSizeY;
	}

	/// <summary>True when any entity stands on the path of `steps` tiles from (x, y) toward dir.</summary>
	static bool path_occupied(CMapData& map, int x, int y, int dir, int steps)
	{
		std::string name;
		short owner_type = 0;
		hb::shared::entity::PlayerStatus owner_status{};
		uint16_t object_id = 0;
		for (int step = 1; step <= steps; ++step)
		{
			const int tile_x = x + hb::shared::direction::OffsetX[dir] * step;
			const int tile_y = y + hb::shared::direction::OffsetY[dir] * step;
			owner_type = 0;
			if (map.get_owner(static_cast<short>(tile_x), static_cast<short>(tile_y), name, &owner_type, &owner_status, &object_id)
				&& owner_type != 0)
			{
				return true;
			}
		}
		return false;
	}

	/// <summary>Runs motion_test (HH-0134): motion requests a click cannot make, to observe the server's replies and the client's
	/// reconcile in the journal (state.player: motion_sent, motion_reply, reconcile). Every reply carries the player's tile,
	/// the requests in flight and the controller state.</summary>
	/// <tags>motion_test, reconcile, too fast</tags>
	/// <remarks>Sub-commands:
	/// step {dir, run, allow_occupied}: one predicted step toward dir (1-8), skipping the client's tile gate, as the walk sends it.
	/// burst {dir, n, run, allow_occupied, resume}: n predicted steps (1..in_flight_capacity) back to back, ignoring
	/// the lock: the later ones are over the server's budget. One burst per 10 s; an early one is refused, the
	/// error naming the cooldown_ms left. resume: true leaves the walk commanded to the last step's tile (Move or
	/// Run), so a too_fast wait or a re-path resumes it (step takes resume too).
	/// forge_origin {dir, dx, dy}: a Move that claims the origin (player + dx, dy); sent only, no prediction.
	/// cast {magic, x, y, target_id}: a spell release (PacketRequestCastMagic) for spell magic (0-99) aimed at tile
	/// (x, y) (default the player's tile) with target_id (default 0) as the object under the cursor; the server
	/// snaps the aim to that object when it stands within auto-aim range of (x, y). Sent only: no cast motion goes
	/// first, so the server's own gates (mastery, mana, the 1 s cast rate) still decide.
	/// attack_burst {x, y, n, move, attack_type, target_id}: n Attack requests (move: true sends AttackMove) at tile
	/// (x, y), 1..in_flight_capacity, back to back with no lock between them, to check the server's swing burst
	/// limit (HH-0235). The facing is the direction toward (x, y); target_id defaults to the entity standing on
	/// that tile (0 if none), attack_type to 0. Sent only: no swing is animated and no step predicted, so the
	/// later requests are the server's to accept or refuse. Shares the 10 s burst cooldown.
	/// status: the reply fields only.
	/// short: true (step and cast) sends the request one byte short of its struct instead, sent only
	/// (no prediction, no in-flight entry, no reply): the server refuses it as forged and adds a violation, 1000 to a
	/// level that drains 1 per ms and disconnects above 10000, so about 10 inside a few seconds disconnect.
	/// step and burst refuse a path with an entity on it unless allow_occupied is true (the entity-bump test). The
	/// predicted step then puts the player in that entity's map cell, so the entity vanishes locally until the server
	/// next sends it. Every action but status needs the player alive, standing (command stop) and not teleporting.</remarks>
	bool agent_bridge::run_motion_test(const json&, const json& args, CGame& active_game, json& result, std::string& error)
	{
		if (!in_world(active_game))
		{
			error = "motion_test needs the world (not logged in)";
			return true;
		}
		CPlayer& player = *active_game.m_player;
		const auto action = args.find("action");
		const std::string name = action != args.end() && action->is_string() ? action->get<std::string>() : std::string();
		const auto write_status = [&]
		{
			result["x"] = player.m_player_x;
			result["y"] = player.m_player_y;
			result["in_flight"] = player.m_Controller.get_command_count();
			result["state"] = static_cast<int>(player.m_Controller.action().state());
		};
		if (name != "status")
		{
			if (name != "step" && name != "burst" && name != "forge_origin" && name != "cast"
				&& name != "attack_burst")
			{
				error = "'action' must be \"step\", \"burst\", \"forge_origin\", \"cast\", \"attack_burst\" or \"status\"";
				return true;
			}
			if (player.m_hp <= 0 || teleport_manager::get().is_requested() || teleport_manager::get().is_active()
				|| player.m_Controller.get_command() != hb::shared::action::Type::stop)
			{
				error = "motion_test needs the player alive, standing and not teleporting";
				return true;
			}
			bool send_short = false;
			if (!read_bool(args, "short", send_short, error))
			{
				return true;
			}
			if (send_short && name != "step" && name != "cast")
			{
				error = "'short' applies to step and cast";
				return true;
			}
			if (name == "cast")
			{
				int magic = 0;
				int target_x = player.m_player_x;
				int target_y = player.m_player_y;
				int target_id = 0;
				if (!read_int(args, "magic", true, 0, hb::shared::limits::MaxMagicType - 1, magic, error)
					|| !read_int(args, "x", false, 0, std::numeric_limits<int16_t>::max(), target_x, error)
					|| !read_int(args, "y", false, 0, std::numeric_limits<int16_t>::max(), target_y, error)
					|| !read_int(args, "target_id", false, 0, std::numeric_limits<uint16_t>::max(), target_id, error))
				{
					return true;
				}
				if (send_short)
				{
					const auto pkt = hb::net::make_cast_magic(
						static_cast<int16_t>(target_x), static_cast<int16_t>(target_y), static_cast<int16_t>(magic),
						static_cast<uint16_t>(target_id));
					hb::client::send_game_packet_impl(&active_game, pkt, sizeof(pkt) - 1, false);
				}
				else
				{
					hb::client::send_cast_magic(&active_game, static_cast<int16_t>(target_x), static_cast<int16_t>(target_y),
						static_cast<int16_t>(magic), static_cast<uint16_t>(target_id));
				}
				result["sent_bytes"] = static_cast<int>(sizeof(hb::net::PacketRequestCastMagic)) - (send_short ? 1 : 0);
				write_status();
				return true;
			}
			if (name == "attack_burst")
			{
				int target_x = 0;
				int target_y = 0;
				int count = 1;
				int attack_type = 0;
				int target_id = 0;
				bool attack_move = false;
				if (!read_int(args, "x", true, 0, std::numeric_limits<int16_t>::max(), target_x, error)
					|| !read_int(args, "y", true, 0, std::numeric_limits<int16_t>::max(), target_y, error)
					|| !read_int(args, "n", true, 1, motion_test_max_burst, count, error)
					|| !read_int(args, "attack_type", false, 0, std::numeric_limits<int16_t>::max(), attack_type, error)
					|| !read_bool(args, "move", attack_move, error))
				{
					return true;
				}
				const auto attack_dir = CMisc::get_next_move_dir(player.m_player_x, player.m_player_y,
					static_cast<short>(target_x), static_cast<short>(target_y));
				if (attack_dir == 0)
				{
					error = "attack_burst needs a target tile other than the player's own";
					return true;
				}
				const auto now = std::chrono::steady_clock::now();
				if (g_motion_test_last_burst && now - *g_motion_test_last_burst < motion_test_burst_cooldown)
				{
					const auto left = std::chrono::duration_cast<std::chrono::milliseconds>(
						motion_test_burst_cooldown - (now - *g_motion_test_last_burst));
					error = std::format("one burst per {} ms: cooldown_ms {}", motion_test_burst_cooldown.count(), left.count());
					return true;
				}
				// the object on the tile, as a click would send it, unless the caller names one
				if (args.find("target_id") != args.end())
				{
					if (!read_int(args, "target_id", true, 0, std::numeric_limits<uint16_t>::max(), target_id, error))
					{
						return true;
					}
				}
				else if (in_map_window(*active_game.m_map_data, target_x, target_y))
				{
					std::string owner_name;
					short owner_type = 0;
					hb::shared::entity::PlayerStatus owner_status{};
					uint16_t owner_id = 0;
					if (active_game.m_map_data->get_owner(static_cast<short>(target_x), static_cast<short>(target_y), owner_name,
						&owner_type, &owner_status, &owner_id) && owner_type != 0)
					{
						target_id = owner_id;
					}
				}
				g_motion_test_last_burst = now;
				player.m_player_dir = attack_dir;
				const uint16_t swing = attack_move ? hb::shared::action::Type::AttackMove : hb::shared::action::Type::Attack;
				for (int sent = 0; sent < count; ++sent)
				{
					hb::client::action::send_motion(&active_game, swing, attack_dir, hb::client::action::motion_payload{
						.target_x = static_cast<int16_t>(target_x),
						.target_y = static_cast<int16_t>(target_y),
						.attack_type = static_cast<int16_t>(attack_type),
						.target_id = static_cast<uint16_t>(target_id)});
				}
				result["target_id"] = target_id;
				result["dir"] = static_cast<int>(attack_dir);
				write_status();
				return true;
			}
			int dir = 0;
			bool run = false;
			if (!read_int(args, "dir", true, 1, 8, dir, error) || !read_bool(args, "run", run, error))
			{
				return true;
			}
			const auto move_dir = static_cast<hb::shared::direction::direction>(dir);
			if (name == "forge_origin")
			{
				if (run)
				{
					error = "forge_origin sends a Move: 'run' does not apply";
					return true;
				}
				int dx = 1;
				int dy = 0;
				if (!read_int(args, "dx", false, -motion_test_max_forge, motion_test_max_forge, dx, error)
					|| !read_int(args, "dy", false, -motion_test_max_forge, motion_test_max_forge, dy, error))
				{
					return true;
				}
				if (dx == 0 && dy == 0)
				{
					error = "forge_origin needs a nonzero 'dx' or 'dy'";
					return true;
				}
				// send_motion reads the origin from the player's tile: claim the forged one for this send only
				player.m_player_x = static_cast<short>(player.m_player_x + dx);
				player.m_player_y = static_cast<short>(player.m_player_y + dy);
				hb::client::action::send_motion(&active_game, hb::shared::action::Type::Move, move_dir);
				player.m_player_x = static_cast<short>(player.m_player_x - dx);
				player.m_player_y = static_cast<short>(player.m_player_y - dy);
			}
			else if (send_short)
			{
				// a step one byte short of PacketCommandMotion: refused before the server reads it, so no seq is taken
				const auto pkt = hb::net::make_motion(run ? hb::shared::action::Type::Run : hb::shared::action::Type::Move,
					0, player.m_player_x, player.m_player_y, static_cast<uint8_t>(move_dir));
				hb::client::send_game_packet_impl(&active_game, pkt, sizeof(pkt) - 1);
				result["sent_bytes"] = static_cast<int>(sizeof(pkt)) - 1;
			}
			else
			{
				int steps = 1;
				bool allow_occupied = false;
				bool resume = false;
				if ((name == "burst" && !read_int(args, "n", true, 1, motion_test_max_burst, steps, error))
					|| !read_bool(args, "allow_occupied", allow_occupied, error)
					|| !read_bool(args, "resume", resume, error))
				{
					return true;
				}
				const auto now = std::chrono::steady_clock::now();
				if (name == "burst" && g_motion_test_last_burst && now - *g_motion_test_last_burst < motion_test_burst_cooldown)
				{
					const auto left = std::chrono::duration_cast<std::chrono::milliseconds>(
						motion_test_burst_cooldown - (now - *g_motion_test_last_burst));
					error = std::format("one burst per {} ms: cooldown_ms {}", motion_test_burst_cooldown.count(), left.count());
					return true;
				}
				const int end_x = player.m_player_x + hb::shared::direction::OffsetX[dir] * steps;
				const int end_y = player.m_player_y + hb::shared::direction::OffsetY[dir] * steps;
				if (!in_map_window(*active_game.m_map_data, end_x, end_y))
				{
					error = std::format("the last step's tile ({}, {}) is outside the loaded map window", end_x, end_y);
					return true;
				}
				if (!allow_occupied && path_occupied(*active_game.m_map_data, player.m_player_x, player.m_player_y, dir, steps))
				{
					error = "an entity stands on the path (allow_occupied: true sends it anyway)";
					return true;
				}
				if (name == "burst")
				{
					g_motion_test_last_burst = now;
				}
				const uint16_t step_action = run ? hb::shared::action::Type::Run : hb::shared::action::Type::Move;
				for (int step = 0; step < steps; ++step)
				{
					hb::client::action::send_step(&active_game, step_action, move_dir);
				}
				if (resume)
				{
					// Walk on to the last step's tile: a re-path or wait reconcile keeps this command and goes on
					// from the server tile once the lock ends
					player.m_Controller.set_command(static_cast<char>(step_action));
					player.m_Controller.set_destination(static_cast<short>(end_x), static_cast<short>(end_y));
				}
			}
		}
		write_status();
		return true;
	}

	/// <summary>Runs entity_test (HH-0207 T6 and T7, HH-0237): hooks on the EntityUpdates path. The journal (net.packet,
	/// net.warnings) shows what each did: entity_updates, entity_updates_refused, entity_update_unheld, entity_test_*.
	/// Every reply carries forget_armed, hold_armed and the number of held frames.</summary>
	/// <tags>entity_test, entity updates, exploit testing</tags>
	/// <remarks>Sub-commands:
	/// forget {object_id}: the next entry WITH a body for that id (appear or state) is applied as a body-less stop on
	/// its tile, so the client sees an update for an id it does not hold: it must drop it (entity_update_unheld) and
	/// send nothing (HH-0248). The id then stays unheld until it leaves and enters the view again.
	/// Arm it before the entity comes into view; an id the client already holds just stops.
	/// feed {frame, object_id}: handles a hand-built frame through the real handler, to see it refused and the session
	/// survive (T7). frame: valid (one leave entry for object_id, default 29999, accepted), truncated (the valid
	/// frame one byte short), trailing (the valid frame plus one byte), bad_op (an op past the last). The reply
	/// carries the decoder's verdict as `decoder`.
	/// hold {object_id, ms}: the next EntityUpdates frame with a body entry (for object_id when not 0) is held back, its
	/// other entries too, then handled as if it had just arrived: after ms (1..60000), or on release when ms is
	/// omitted. Hold, walk the entity out of the map window, release (HH-0237).
	/// release: handles every held frame now.
	/// clear: disarms forget and hold and discards held frames.
	/// tile {x, y}: one map cell's raw owner fields (HH-0247): object_id, owner_type, name, and the dead owner's, with
	/// the window origin. A cell a departed owner left keeps its id with owner_type 0.
	/// cell_dump {x, y, radius 0..8}: every cell in the square that holds an owner id or a dead owner, as `cells`.
	/// status: the reply fields only.</remarks>
	bool agent_bridge::run_entity_test(const json&, const json& args, CGame& active_game, json& result, std::string& error)
	{
		auto& hooks = active_game.m_entity_test;
		const auto action = args.find("action");
		const std::string name = action != args.end() && action->is_string() ? action->get<std::string>() : std::string();
		const auto write_status = [&]
		{
			result["forget_armed"] = hooks.forget_armed;
			result["hold_armed"] = hooks.hold_armed;
			result["held_frames"] = hooks.held.size();
		};

		if (name == "forget" || name == "hold")
		{
			int object_id = 0;
			if (!read_int(args, "object_id", name == "forget", 0, 65535, object_id, error))
			{
				return true;
			}
			if (name == "forget")
			{
				if (object_id == 0)
				{
					error = "'object_id' must be 1..65535";
					return true;
				}
				hooks.forget_armed = true;
				hooks.forget_id = static_cast<uint16_t>(object_id);
			}
			else
			{
				int ms = 0;
				const bool timed = args.contains("ms") && !args["ms"].is_null();
				if (!read_int(args, "ms", false, 1, 60000, ms, error))
				{
					return true;
				}
				if (hooks.held.size() >= CGame::entity_test_max_held)
				{
					hb::client::journal_record(hb::client::journal_channel::net_packet, "entity_test_hold_refused", [&](hb::client::journal_fields& fields)
					{
						fields.add("held_frames", hooks.held.size()).add("max", CGame::entity_test_max_held);
					});
					error = std::format("{} frames are already held: release or clear first", CGame::entity_test_max_held);
					return true;
				}
				hooks.hold_armed = true;
				hooks.hold_id = static_cast<uint16_t>(object_id);
				hooks.hold_until_release = !timed;
				hooks.hold_ms = ms;
			}
		}
		else if (name == "release")
		{
			hb::client::entity_test_release_all(&active_game);
		}
		else if (name == "clear")
		{
			hooks.forget_armed = false;
			hooks.hold_armed = false;
			hooks.held.clear();
		}
		else if (name == "feed")
		{
			const auto frame_arg = args.find("frame");
			const std::string kind = frame_arg != args.end() && frame_arg->is_string() ? frame_arg->get<std::string>() : std::string();
			int object_id = hb::shared::object_id::NpcMax - 1;
			if (!read_int(args, "object_id", false, 1, 65535, object_id, error))
			{
				return true;
			}
			if (kind != "valid" && kind != "truncated" && kind != "trailing" && kind != "bad_op")
			{
				error = "'frame' must be valid, truncated, trailing or bad_op";
				return true;
			}
			hb::net::PacketHeader header{};
			header.msg_id = hb::shared::net::MsgId::EntityUpdates;
			header.msg_type = 1;
			hb::net::EntityEntryHead head{};
			head.op = (kind == "bad_op") ? static_cast<std::uint8_t>(hb::net::entity_op::count) : static_cast<std::uint8_t>(hb::net::entity_op::leave);
			head.meta = static_cast<std::uint8_t>(hb::shared::entity_kind::creature << hb::net::entity_meta::kind_shift);
			head.object_id = static_cast<std::uint16_t>(object_id);
			std::vector<char> bytes(sizeof(header) + sizeof(head));
			std::memcpy(bytes.data(), &header, sizeof(header));
			std::memcpy(bytes.data() + sizeof(header), &head, sizeof(head));
			if (kind == "truncated")
			{
				bytes.pop_back();
			}
			else if (kind == "trailing")
			{
				bytes.push_back(0);
			}
			std::vector<hb::net::entity_entry> entries;
			result["decoder"] = hb::net::entity_updates_refusal_name(hb::net::decode_entity_updates(bytes.data(), bytes.size(), entries));
			result["bytes"] = bytes.size();
			hb::client::entity_updates_handler(&active_game, bytes.data(), static_cast<uint32_t>(bytes.size()));
		}
		else if (name == "tile" || name == "cell_dump")
		{
			int tile_x = 0;
			int tile_y = 0;
			int radius = 0;
			if (!read_int(args, "x", true, 0, 65535, tile_x, error) || !read_int(args, "y", true, 0, 65535, tile_y, error)
				|| (name == "cell_dump" && !read_int(args, "radius", false, 0, 8, radius, error)))
			{
				return true;
			}
			const CMapData& map = *active_game.m_map_data;
			result["pivot"] = {map.m_pivot_x, map.m_pivot_y};
			const auto cell_json = [&](int x, int y)
			{
				const CTile& cell = map.m_data[x - map.m_pivot_x][y - map.m_pivot_y];
				return json{{"tile", {x, y}}, {"object_id", cell.m_object_id}, {"owner_type", cell.m_owner_type}, {"name", cell.m_owner_name},
					{"dead_object_id", cell.m_dead_object_id}, {"dead_owner_type", cell.m_dead_owner_type}};
			};
			const auto in_window = [&](int x, int y)
			{
				return x >= map.m_pivot_x && y >= map.m_pivot_y && x < map.m_pivot_x + hb::client::config::MapDataSizeX
					&& y < map.m_pivot_y + hb::client::config::MapDataSizeY;
			};
			if (name == "tile")
			{
				if (!in_window(tile_x, tile_y))
				{
					error = "tile is outside the map window";
					return true;
				}
				result["cell"] = cell_json(tile_x, tile_y);
			}
			else
			{
				json cells = json::array();
				for (int y = tile_y - radius; y <= tile_y + radius; y++)
				{
					for (int x = tile_x - radius; x <= tile_x + radius; x++)
					{
						if (!in_window(x, y))
						{
							continue;
						}
						const CTile& cell = map.m_data[x - map.m_pivot_x][y - map.m_pivot_y];
						if (cell.m_object_id != 0 || cell.m_owner_type != 0 || cell.m_dead_object_id != 0)
						{
							cells.push_back(cell_json(x, y));
						}
					}
				}
				result["cells"] = std::move(cells);
			}
		}
		else if (name != "status")
		{
			error = "action must be forget, feed, hold, release, clear, tile, cell_dump or status";
			return true;
		}
		write_status();
		return true;
	}

	/// <summary>Spawns one client effect by type between two tiles (defaulting to the player's tile and one five
	/// tiles east), so short-lived effects such as lightning can be captured without a server cast.</summary>
	bool agent_bridge::run_effect_test(const json&, const json& args, CGame& active_game, json& result, std::string& error)
	{
		if (!active_game.m_player || !active_game.m_effect_manager)
		{
			error = "not in game";
			return true;
		}
		const int player_x = active_game.m_player->m_player_x;
		const int player_y = active_game.m_player->m_player_y;
		int type = 0;
		int sx = player_x;
		int sy = player_y;
		int dx = player_x + 5;
		int dy = player_y;
		int frame = 0;
		if (!read_int(args, "type", true, 1, 32767, type, error)
			|| !read_int(args, "sx", false, 0, 1023, sx, error)
			|| !read_int(args, "sy", false, 0, 1023, sy, error)
			|| !read_int(args, "dx", false, 0, 1023, dx, error)
			|| !read_int(args, "dy", false, 0, 1023, dy, error)
			|| !read_int(args, "frame", false, -100, 100, frame, error))
		{
			return true;
		}
		active_game.m_effect_manager->add_effect(static_cast<EffectType>(type), sx, sy, dx, dy, static_cast<char>(frame));
		result["type"] = type;
		result["from"] = {sx, sy};
		result["to"] = {dx, dy};
		return true;
	}

	/// <summary>Starts client weather of a type (1-3 rain, 4-6 snow) or stops it (0), as the server's weather notice
	/// would, so weather draws can be measured without waiting for the server to change it.</summary>
	bool agent_bridge::run_weather_test(const json&, const json& args, CGame& active_game, json& result, std::string& error)
	{
		if (!active_game.m_player)
		{
			error = "not in game";
			return true;
		}
		int type = 0;
		if (!read_int(args, "type", true, 0, 6, type, error))
			return true;
		weather_manager::get().set_weather(type != 0, static_cast<char>(type));
		result["type"] = type;
		result["active"] = weather_manager::get().is_active();
		return true;
	}
}

#endif
