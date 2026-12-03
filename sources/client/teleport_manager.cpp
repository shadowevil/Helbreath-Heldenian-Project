#include "teleport_manager.h"
#include "fixed_text.h"
#include "game.h"
#include "event_list_manager.h"
#include "game_mode_manager.h"
#include "cursor_target.h"
#include "game/action/action_def.h"
#include "player.h"
#include "packet/packet_response.h"
#include "packet/packet_helpers.h"
#include "lan_eng.h"
#include "localization.h"
#include "packet/shared_packets.h"
#include <algorithm>
#include <cstddef>

using namespace hb::shared::net;
using namespace hb::shared::action;

teleport_manager::teleport_manager() = default;
teleport_manager::~teleport_manager() = default;

teleport_manager& teleport_manager::get()
{
	static teleport_manager instance;
	return instance;
}

void teleport_manager::set_game(CGame* game)
{
	m_game = game;
}

void teleport_manager::reset()
{
	m_is_requested = false;
	m_map_count = 0;
	m_list = {};
	m_loc_x = -1;
	m_loc_y = -1;
	m_state = teleport_state::idle;
	m_fade_alpha = 0.0f;
	m_fade_start_time = 0;
	m_rejected_x = -1;
	m_rejected_y = -1;
}

void teleport_manager::request_auth(short player_x, short player_y)
{
	if (m_is_requested || is_active()) return;
	if (is_rejected_tile(player_x, player_y)) return;

	m_rejected_x = player_x;
	m_rejected_y = player_y;
	{
		hb::net::PacketRequestHeaderOnly req{};
		req.header.msg_id = MsgId::RequestTeleportAuth;
		req.header.msg_type = 0;
		m_game->send_game_packet(req);
	}
	m_is_requested = true;
	m_state = teleport_state::awaiting_auth;
	m_fade_alpha = 0.0f;
	m_fade_start_time = GameClock::get_time_ms();
}

void teleport_manager::on_auth_approved()
{
	if (m_state != teleport_state::awaiting_auth) return;

	m_rejected_x = -1;
	m_rejected_y = -1;
	m_state = teleport_state::fading_out;
	m_fade_start_time = GameClock::get_time_ms();
	m_fade_alpha = 0.0f;
}

void teleport_manager::on_auth_rejected()
{
	m_state = teleport_state::idle;
	m_fade_alpha = 0.0f;
	m_is_requested = false;
}

void teleport_manager::on_map_loaded()
{
	// Init data in the middle of the fade-out: the server answered this teleport (or moved the player) before the
	// RequestTeleport was sent, so the teleport ends here and none is requested (HH-0506)
	if (m_state == teleport_state::fading_out)
	{
		m_state = teleport_state::idle;
		m_fade_alpha = 0.0f;
		m_is_requested = false;
		return;
	}
	if (m_state != teleport_state::awaiting_data) return;
	m_state = teleport_state::transitioning;

	// Screen is already black — skip GameModeManager's FadeOut, use fast FadeIn
	GameModeManager::set_transition_config({0.0f, FADE_DURATION_MS / 1000.0f});
}

void teleport_manager::update()
{
	if (m_state == teleport_state::idle) return;

	uint32_t now = GameClock::get_time_ms();

	switch (m_state) {
	case teleport_state::awaiting_auth:
	{
		uint32_t elapsed = now - m_fade_start_time;
		if (elapsed > AUTH_TIMEOUT_MS) {
			on_auth_rejected();
		}
		break;
	}

	case teleport_state::fading_out:
	{
		float elapsed = static_cast<float>(now - m_fade_start_time);
		m_fade_alpha = elapsed / FADE_DURATION_MS;
		if (m_fade_alpha >= 1.0f) {
			m_fade_alpha = 1.0f;
			// Screen is fully black — send the actual teleport request
			{
		hb::net::PacketRequestHeaderOnly req{};
		req.header.msg_id = MsgId::RequestTeleport;
		req.header.msg_type = MsgType::Confirm;
		m_game->send_game_packet(req, false);
	}
	teleport_manager::get().set_requested(true);
			hb::client::change_game_mode(m_game, GameMode::WaitingInitData);
			m_state = teleport_state::awaiting_data;
		}
		break;
	}

	case teleport_state::awaiting_data:
		m_fade_alpha = 1.0f;
		break;

	case teleport_state::transitioning:
	{
		auto ts = GameModeManager::get_transition_state();
		if (ts == TransitionState::FadeIn || ts == TransitionState::None) {
			m_fade_alpha = 0.0f;
			m_state = teleport_state::idle;
			m_is_requested = false;
			// Restore default transition config for non-teleport screen changes
			GameModeManager::set_transition_config({GameModeManager::DEFAULT_FADE_DURATION, GameModeManager::DEFAULT_FADE_DURATION});
		}
		break;
	}

	default:
		break;
	}
}

void teleport_manager::handle_teleport_list(char* data, uint32_t msg_size)
{
	int i;
#ifdef _DEBUG
	event_list_manager::get().add_event(hb::client::tr("notice.teleport.debug_destination_list"), 10);
#endif
	const auto* header = hb::net::PacketCast<hb::net::PacketResponseTeleportListHeader>(data, msg_size);
	if (!header) return;
	const auto* entries = reinterpret_cast<const hb::net::PacketResponseTeleportListEntry*>(
		data + sizeof(hb::net::PacketResponseTeleportListHeader));
	// The entries the list holds follow the header: a message too short for them is ignored (HH-0211).
	const int count = std::clamp(static_cast<int>(header->count), 0, static_cast<int>(m_list.size()));
	if (msg_size < sizeof(hb::net::PacketResponseTeleportListHeader)
		+ static_cast<std::size_t>(count) * sizeof(hb::net::PacketResponseTeleportListEntry)) return;
	m_map_count = count;
	for (i = 0; i < m_map_count; i++)
	{
		m_list[i].index = entries[i].index;
		m_list[i].mapname = hb::client::read_fixed_text(entries[i].map_name).substr(0, 10);
		m_list[i].x = entries[i].x;
		m_list[i].y = entries[i].y;
		m_list[i].cost = entries[i].cost;
	}
}

void teleport_manager::handle_charged_teleport(char* data, uint32_t msg_size)
{
	short reject_reason = 0;
	const auto* pkt = hb::net::PacketCast<hb::net::PacketResponseChargedTeleport>(data, msg_size);
	if (!pkt) return;
	reject_reason = pkt->reason;

#ifdef _DEBUG
	event_list_manager::get().add_event(hb::client::tr("notice.teleport.debug_charge_result"), 10);
#endif

	switch (reject_reason) {
	case 1:
		event_list_manager::get().add_event(hb::client::tr("notice.teleport.level_too_low"), 10);
		break;
	case 2:
		event_list_manager::get().add_event(hb::client::tr("notice.teleport.civilian_ineligible"), 10);
		break;
	case 3:
		event_list_manager::get().add_event(hb::client::tr("notice.teleport.traveler_ineligible"), 10);
		break;
	case 4:
		event_list_manager::get().add_event(hb::client::tr("notice.teleport.criminal_ineligible"), 10);
		break;
	case 5:
		event_list_manager::get().add_event(hb::client::tr("notice.teleport.same_town"), 10);
		break;
	case 6:
		event_list_manager::get().add_event(hb::client::tr("notice.teleport.insufficient_gold"), 10);
		break;
	default:
		event_list_manager::get().add_event(hb::client::tr("notice.teleport.unavailable_placeholder"), 10);
	}
}

void teleport_manager::handle_heldenian_teleport_list(char* data, uint32_t msg_size)
{
	// The same layout as the teleport list
	handle_teleport_list(data, msg_size);
}

void teleport_manager::request_teleport_and_wait_data()
{
	if (teleport_manager::get().is_requested()) return;
	if (teleport_manager::get().is_active()) return;

	m_game->m_player->m_Controller.set_command(Type::stop);
	m_game->m_player->m_Controller.action().clear_in_flight();
	if (CursorTarget::GetCursorStatus() != CursorStatus::AwaitRelease)
		CursorTarget::set_cursor_status(CursorStatus::Null);

	teleport_manager::get().request_auth(m_game->m_player->m_player_x, m_game->m_player->m_player_y);
}
