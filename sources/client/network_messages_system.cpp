#include "game.h"
#include "config_sync.h"
#include "fixed_text.h"
#include "login_version.h"
#include "game_timer.h"
#include "event_list_manager.h"
#include "localization.h"
#include "server_text.h"
#include "floating_text_manager.h"
#include "game_mode_manager.h"
#include "audio_manager.h"
#include "weather_manager.h"
#include "teleport_manager.h"

#include "network_message_manager.h"
#include "packet/shared_packets.h"
#include "lan_eng.h"
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <deque>
#include <optional>
#include <span>
#include <cstdio>
#include <cmath>
#include <format>
#include <string>
#include <string_view>
#include "screen_on_game.h"
#include "agent_journal.h"
#include "dialog_box_ids.h"
#include "net_link.h"
#include "net_messages.h"
#include <cstdlib>
#include "dialog_box_text.h"

using namespace hb::shared::net;
namespace NetworkMessageHandlers {

void HandleWeatherChange(CGame* game, char* data, uint32_t msg_size)
{
	const auto* pkt = hb::net::PacketCast<hb::net::PacketNotifyWhetherChange>(data, msg_size);
	if (!pkt) return;
	char weather_status = static_cast<char>(pkt->status);
	weather_manager::get().set_weather_status(weather_status);

	if (weather_status != 0)
	{
		weather_manager::get().set_weather(true, weather_status);
		if (weather_status >= 4 && weather_status <= 6 && audio_manager::get().is_music_enabled())
			hb::client::start_bgm(game);
	}
	else weather_manager::get().set_weather(false, 0);
}

void HandleTimeChange(CGame* game, char* data, uint32_t msg_size)
{
	const auto* pkt = hb::net::PacketCast<hb::net::PacketNotifyTimeChange>(data, msg_size);
	if (!pkt) return;
	weather_manager::get().set_ambient_light(static_cast<char>(pkt->sprite_alpha));
	switch (weather_manager::get().get_ambient_light()) {
	case 1:	game->on_game()->m_is_xmas = false; audio_manager::get().play_game_sound(sound_type::effect, 32, 0); break;
	case 2: game->on_game()->m_is_xmas = false; audio_manager::get().play_game_sound(sound_type::effect, 31, 0); break;
	case 3: // Snoopy Special night with chrismas bulbs
		if (weather_manager::get().is_snowing()) game->on_game()->m_is_xmas = true;
		else game->on_game()->m_is_xmas = false;
		audio_manager::get().play_game_sound(sound_type::effect, 31, 0);
		weather_manager::get().set_ambient_light(2); break;
	}
	weather_manager::get().set_xmas(game->on_game()->m_is_xmas);
}

namespace notice_wire = hb::net::notice_wire;

struct pending_notice_queue
{
	std::deque<std::string> packets;
	std::size_t bytes = 0;
};

/// <summary>The current game session's queued notices, used on the main thread.</summary>
static pending_notice_queue& pending_notices()
{
	static pending_notice_queue notices;
	return notices;
}

/// <summary>Keeps valid notice packets in receive order until Localization is complete.</summary>
/// <remarks>The first arrivals keep their place if the wait fills either queue limit.</remarks>
static void queue_notice(std::string_view packet)
{
	constexpr std::size_t max_pending_notices = 32;
	constexpr std::size_t max_pending_notice_bytes = 32 * 1024;
	auto& notices = pending_notices();
	if (notices.packets.size() >= max_pending_notices || notices.bytes + packet.size() > max_pending_notice_bytes)
	{
		return;
	}
	notices.packets.emplace_back(packet);
	notices.bytes += packet.size();
}

void clear_pending_notices()
{
	auto& notices = pending_notices();
	notices.packets.clear();
	notices.bytes = 0;
}

/// <summary>Checks whether every page of the current Localization set has been applied.</summary>
static bool notice_cache_ready(CGame* game)
{
	return game->m_config_progress.of(ConfigCacheType::Localization).complete;
}

struct notice_arguments
{
	std::array<hb::client::localization::value_pair, notice_wire::max_arguments> values{};
	std::array<std::string, notice_wire::max_arguments> numbers{};
	std::optional<std::int64_t> count;
	std::size_t size = 0;
};

/// <summary>Reads all notice values before rendering, keeping any converted integers alive through formatting.</summary>
static bool read_notice_arguments(std::string_view payload, std::uint8_t argument_count, bool counted,
	notice_arguments& arguments)
{
	for (std::size_t i = 0; i < argument_count; ++i)
	{
		const auto* header = hb::net::PacketCast<hb::net::PacketNoticeArgument>(payload.data(), payload.size());
		if (header == nullptr) return false;
		payload.remove_prefix(sizeof(*header));

		const std::size_t name_size = header->name_size;
		const std::size_t value_size = header->value_size;
		if (payload.size() < name_size + value_size) return false;
		const std::string_view name = payload.substr(0, name_size);
		const std::string_view value = payload.substr(name_size, value_size);
		payload.remove_prefix(name_size + value_size);

		if (!notice_wire::valid_name(name)) return false;

		std::string_view replacement = value;
		if (header->type == notice_wire::value_type::integer)
		{
			std::int64_t number{};
			if (value_size != sizeof(number)) return false;
			std::memcpy(&number, value.data(), sizeof(number));

			if (name == notice_wire::count_name)
			{
				if (!counted || arguments.count) return false;
				arguments.count = number;
				continue;
			}

			arguments.numbers[arguments.size] = std::to_string(number);
			replacement = arguments.numbers[arguments.size];
		}
		else if (header->type != notice_wire::value_type::text || name == notice_wire::count_name
			|| value_size > notice_wire::max_text_size || value.find('\0') != std::string_view::npos)
		{
			return false;
		}

		const auto end = arguments.values.begin() + arguments.size;
		if (std::any_of(arguments.values.begin(), end, [name](const auto& entry) { return entry.first == name; }))
		{
			return false;
		}
		arguments.values[arguments.size++] = { name, replacement };
	}
	return payload.empty() && counted == arguments.count.has_value();
}

/// <summary>Validates a server notice and displays it once its localization is available.</summary>
void HandleNoticeMsg(CGame* game, char* data, uint32_t msg_size)
{
	namespace server_text = hb::client::server_text;
	const auto* header = hb::net::PacketCast<hb::net::PacketNotifyNoticeMsg>(data, msg_size);
	if (header == nullptr || msg_size > notice_wire::max_packet_size
		|| header->argument_count > notice_wire::max_arguments || header->flags > notice_wire::counted)
	{
		return;
	}

	const std::string_view payload(data + sizeof(*header), msg_size - sizeof(*header));
	if (payload.size() < header->key_size) return;
	const std::string_view key = payload.substr(0, header->key_size);
	if (!notice_wire::valid_key(key)) return;

	notice_arguments arguments;
	if (!read_notice_arguments(payload.substr(header->key_size), header->argument_count,
			header->flags == notice_wire::counted, arguments))
	{
		return;
	}

	if (!notice_cache_ready(game))
	{
		queue_notice(std::string_view(data, msg_size));
		return;
	}

	const std::span<const hb::client::localization::value_pair> values(arguments.values.data(), arguments.size);
	if (arguments.count)
	{
		const std::string plural_key = hb::client::count_key(key, *arguments.count);
		event_list_manager::get().add_event(hb::client::expand_count(server_text::text(plural_key),
			*arguments.count, values), 10);
	}
	else
	{
		event_list_manager::get().add_event(hb::client::expand_placeholders(server_text::text(key), values), 10);
	}
}

void flush_pending_notices(CGame* game)
{
	if (!notice_cache_ready(game)) return;

	for (std::string& packet : pending_notices().packets)
	{
		HandleNoticeMsg(game, packet.data(), static_cast<std::uint32_t>(packet.size()));
	}
	clear_pending_notices();
}

void HandleForceDisconn(CGame* game, char* data, uint32_t msg_size)
{
	const auto* pkt = hb::net::PacketCast<hb::net::PacketNotifyForceDisconn>(data, msg_size);
	if (!pkt) return;
	const auto wpCount = pkt->seconds;
	game->m_force_disconn = true;
	if (game->on_game()->m_logout_count < 0 || game->on_game()->m_logout_count > 5)
	{
		game->on_game()->m_logout_count = 5;
		game->on_game()->m_logout_count_time = GameClock::get_time_ms();
	}
	event_list_manager::get().add_event(hb::client::tr("notice.logout.forced"), 10);
}

void HandleSettingSuccess(CGame* game, char* data, uint32_t msg_size)
{
	const auto* pkt = hb::net::PacketCast<hb::net::PacketNotifyStatSnapshot>(data, msg_size);
	if (!pkt) return;
	apply_stat_snapshot(game, *pkt);
	event_list_manager::get().add_event("Your stat has been changed.", 10);
}

void HandleServerChange(CGame* game, char* data, uint32_t msg_size)
{
	if (game->m_is_server_changing) return;

	int world_server_port;

	const auto* pkt = hb::net::PacketCast<hb::net::PacketNotifyServerChange>(data, msg_size);
	if (!pkt) return;

	game->m_is_server_changing = true;


	game->m_map_name = hb::client::read_fixed_text(pkt->map_name);
	world_server_port = pkt->log_server_port;
	game->game_link().close();
	game->login_link().open(game->m_log_server_addr, world_server_port);

	game->m_player->m_is_poisoned = false;

	game->m_enter_game_type = EnterGameMsg::NewToWlsButMls;

	// A server change re-enters from the player's own just-closed session, and no prompt can run mid-transfer.
	queue_enter_game_request(game, true, world_server_port);

	hb::client::change_game_mode(game, GameMode::Connecting);
}

void HandleChangePlayMode(CGame* game, char* data, uint32_t msg_size)
{
	const auto* pkt = hb::net::PacketCast<hb::net::PacketNotifyChangePlayMode>(data, msg_size);
	if (!pkt) return;
	game->m_location = hb::client::read_fixed_text(pkt->location);

	if (game->m_location.starts_with("aresden"))
	{
		game->m_player->m_aresden = true;
		game->m_player->m_citizen = true;
		game->m_player->m_hunter = false;
	}
	else if (game->m_location.starts_with("arehunter"))
	{
		game->m_player->m_aresden = true;
		game->m_player->m_citizen = true;
		game->m_player->m_hunter = true;
	}
	else if (game->m_location.starts_with("elvine"))
	{
		game->m_player->m_aresden = false;
		game->m_player->m_citizen = true;
		game->m_player->m_hunter = false;
	}
	else if (game->m_location.starts_with("elvhunter"))
	{
		game->m_player->m_aresden = false;
		game->m_player->m_citizen = true;
		game->m_player->m_hunter = true;
	}
	else
	{
		game->m_player->m_aresden = true;
		game->m_player->m_citizen = false;
		game->m_player->m_hunter = true;
	}
	event_list_manager::get().add_event(hb::client::tr("notice.system.play_mode_changed"), 10);
}

void HandleForceRecallTime(CGame* game, char* data, uint32_t msg_size)
{
	short v1;
	std::string txt;
	const auto* pkt = hb::net::PacketCast<hb::net::PacketNotifyForceRecallTime>(data, msg_size);
	if (!pkt) return;
	v1 = static_cast<short>(pkt->seconds_left);
	if (static_cast<int>(v1 / 20) > 0)
		txt = std::format(NOTIFY_MSG_FORCERECALLTIME1, static_cast<int>(v1 / 20));
	else
		txt = NOTIFY_MSG_FORCERECALLTIME2;
	event_list_manager::get().add_event(txt.c_str(), 10);
}

void HandleNoRecall(CGame* game, char* data, uint32_t msg_size)
{
	event_list_manager::get().add_event(hb::client::tr("notice.system.recall_restricted"), 10);
}

/// <summary>Handles a refused teleport auth: ends the pending teleport and tells the player why.</summary>
/// <tags>teleport, rejected, recall, protocol 5</tags>
/// <remarks>Protocol 5 carries the refusal as its own message, so a NoticeMsg no longer counts as one.</remarks>
void HandleTeleportRejected(CGame* game, char* data, uint32_t msg_size)
{
	const auto* pkt = hb::net::PacketCast<hb::net::PacketNotifyTeleportRejected>(data, msg_size);
	if (!pkt) return;
	if (teleport_manager::get().get_state() == teleport_state::awaiting_auth)
		teleport_manager::get().on_auth_rejected();
	if (pkt->reason == teleport_reject_reason::recall_forbidden)
		event_list_manager::get().add_event(hb::client::tr("notice.system.recall_restricted"), 10);
	else
		event_list_manager::get().add_event(hb::client::tr("notice.teleport.unavailable"), 10);
}

void HandleNotFlagSpot(CGame* game, char* data, uint32_t msg_size)
{
	event_list_manager::get().add_event(hb::client::tr("notice.system.flag_placement_denied"), 10);
}

void HandleNpcTalk(CGame* game, char* data, uint32_t msg_size)
{
	npc_talk_handler(game, data, msg_size);
}

void HandleTravelerLimitedLevel(CGame* game, char* data, uint32_t msg_size)
{
	event_list_manager::get().add_event(hb::client::tr("notice.level_up.traveler_limit"), 10);
}

void HandleToBeRecalled(CGame* game, char* data, uint32_t msg_size)
{
	event_list_manager::get().add_event(hb::client::tr("notice.recall.time_expired"), 10);
}

void connection_establish_handler(CGame* game, char where)
{
	hb::client::change_game_mode(game, GameMode::WaitingResponse);

	switch (where) {
	case static_cast<int>(ServerType::Game):
	{
		game->m_server_clock.reset();
		hb::net::PacketRequestPlayerBind req{};
		req.header.msg_id = MsgId::RequestInitPlayer;
		req.header.msg_type = 0;
		hb::client::write_fixed_text(req.player, game->m_selected_char_name);
		hb::client::write_fixed_text(req.account, game->m_account_name);
		hb::client::write_fixed_text(req.password, game->m_account_password);
		game->send_game_packet(req);
		break;
	}

	case static_cast<int>(ServerType::Log):
		if (!game->m_pending_login_packet.empty()) {
			char key = static_cast<char>(rand() % 255) + 1;
			game->login_link().send(game->m_pending_login_packet.data(), game->m_pending_login_packet.size(), key);
#ifdef DEF_CLAUDE_TESTING
			hb::client::journal_note_packet("packet_out", "login", game->m_pending_login_packet.data(), game->m_pending_login_packet.size()); // id and size only
#endif
			game->m_pending_login_packet.clear();
		}
		break;
	}
}

void noticement_handler(CGame* game, char* data, uint32_t msg_size)
{
	const auto* header = hb::net::PacketCast<hb::net::PacketHeader>(data, msg_size);
	if (!header) return;
	switch (header->msg_type) {
	case MsgType::Confirm:
	case MsgType::Reject:
		const auto* pkt = hb::net::PacketCast<hb::net::PacketResponseNoticementText>(data, msg_size);
		if (!pkt) return;
		auto* dialog = game->get_dialog_box_manager().get_dialog_as<DialogBox_Text>(DialogBoxId::Text);
		dialog->set_news(hb::client::read_fixed_text({ pkt->text, msg_size - offsetof(hb::net::PacketResponseNoticementText, text) }));
		dialog->m_x = 20;
		dialog->m_y = 65;
		game->get_dialog_box_manager().enable_dialog_box(DialogBoxId::Text, 1000, 0, 0);
		break;
	}
	event_list_manager::get().add_event("Press F1 for news and help.", 10);
	game->get_dialog_box_manager().enable_dialog_box(DialogBoxId::Help, 0, 0, 0);
}

void check_connection_handler(CGame* game, char* data, uint32_t msg_size)
{
	const auto* pkt = hb::net::PacketCast<hb::net::PacketCommandCheckConnection>(data, msg_size);
	if (!pkt) return;
	uint32_t recv_time = game->m_last_net_recv_time;   // this packet's arrival, stamped on the network thread
	if (recv_time == 0) recv_time = GameClock::get_time_ms();
	if (recv_time >= pkt->time_ms)
	{
		game->m_latency_ms = static_cast<int>(recv_time - pkt->time_ms);
	}
}

void server_time_handler(CGame* game, char* data, uint32_t msg_size)
{
	const auto* pkt = hb::net::PacketCast<hb::net::PacketResponseServerTime>(data, msg_size);
	if (!pkt) return;
	uint32_t recv_time = game->m_last_net_recv_time;   // the same receive stamp the ping uses
	if (recv_time == 0) recv_time = GameClock::get_time_ms();
	const uint32_t sent_time = pkt->token;
	const uint64_t server_unix_ms = pkt->server_unix_ms;
	game->m_server_clock.on_sample(server_unix_ms, sent_time, recv_time);
}

void send_connection_check(CGame* game, uint32_t time)
{
	if ((time - game->m_check_connection_time) > 1000)
	{
		game->m_check_connection_time = time;
		if (game->game_link().is_connected())
		{
			hb::net::PacketCommandCheckConnection pkt{};
			pkt.header.msg_id = MsgId::CommandCheckConnection;
			pkt.time_ms = GameClock::get_time_ms();
			static_assert(hb::shared::version::client_release.major <= 255
				&& hb::shared::version::client_release.minor <= 255
				&& hb::shared::version::client_release.patch <= 255,
				"the CheckConnection packet carries the client release as three u8 fields");
			pkt.client_major = static_cast<uint8_t>(hb::shared::version::client_release.major);
			pkt.client_minor = static_cast<uint8_t>(hb::shared::version::client_release.minor);
			pkt.client_patch = static_cast<uint8_t>(hb::shared::version::client_release.patch);
			pkt.build_id_high = hb::shared::version::build_id_high();
			pkt.build_id_low = hb::shared::version::build_id_low();
			game->send_game_packet(pkt);
		}
	}
}

void request_server_time(CGame* game, uint32_t time)
{
	if (game->game_link().is_connected() && game->m_server_clock.request_due(time))
	{
		hb::net::PacketRequestServerTime pkt{};
		pkt.header.msg_id = MsgId::RequestServerTime;
		pkt.token = time;   // our send time, echoed back, gives the round trip without keeping state
		game->m_server_clock.note_request(time);
		game->send_game_packet(pkt);
	}
}

} // namespace NetworkMessageHandlers
