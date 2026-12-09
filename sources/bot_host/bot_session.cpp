// bot_session.cpp: one bot's login, stay and logout through the player protocol. Design notes: bot_session.h.

#include "bot_session.h"
#include "bot_clock.h"
#include "bot_exploit.h"
#include "bot_game_data.h"
#include "bot_handshake.h"
#include "bot_log_channels.h"
#include "bot_planner.h"
#include "bot_thoughts.h"
#include "bot_wire.h"
#include "entity/action_id.h"
#include "entity/character_class.h"
#include "entity/character_look.h"
#include "item/item_enums.h"
#include "log.h"
#include "net_constants.h"
#include "net_messages.h"
#include "packet/shared_packets.h"
#include "version.h"
#include <algorithm>
#include <cstring>
#include <format>
#include <numeric>
#include <optional>
#include <string_view>
#include <utility>

namespace hb::bot_host
{

namespace net = hb::shared::net;
namespace version = hb::shared::version;

constexpr std::string_view world_name = "WS1";                  // the only world the login server answers (login_server.cpp WORLDNAMELS)
constexpr int max_login_steps = 12;                             // login-server requests one login may take, name retries aside
constexpr int max_name_attempts = 32;                           // taken names tried before giving up (not login steps)
constexpr bot_time keepalive_interval_ms = 1000;           // as the client (send_connection_check)
constexpr bot_time login_request_timeout_ms = 60000;       // an enter-game request may be held while a body leaves
constexpr bot_time init_timeout_ms = 30000;
constexpr int min_logout_idle_seconds = 11;                     // the client's logout count (screen_on_game_hotkeys.cpp)
constexpr bot_time restart_delay_ms = 3000;                // a player reads the death notice before pressing Restart
constexpr bot_time restart_retry_ms = 10000;               // RequestRestart again when no init data answered it

/// <summary>Fills the version gate of a login or enter-game request, after its msg_id is set (the proof signs it).</summary>
/// <tags>protocol, build token, login</tags>
/// <remarks>The same as client/login_version.h fill_login_version, which the bot host cannot include.</remarks>
template <typename request_type>
static void fill_version(request_type& request, std::int32_t window_offset)
{
	request.protocol_version = version::protocol_version;
	request.reserved[0] = 0;
	request.reserved[1] = 0;
	const auto token = version::make_build_token(static_cast<std::uint32_t>(request.header.msg_id), window_offset);
	request.build_id = token.build_id;
	request.build_window = token.window;
	std::memcpy(request.build_proof, token.proof.data(), sizeof(request.build_proof));
}

/// <summary>A closed event in words, for the session log.</summary>
static std::string describe_close(const net_event& event)
{
	switch (event.code)
	{
	case close_code::handshake_failed: return std::format("handshake refused: {}", event.reason);
	case close_code::handshake_timeout: return "no handshake challenge from the server";
	case close_code::connect_failed: return std::format("could not connect (os error {})", event.os_error);
	case net::socket::Event::SocketClosed: return "the server closed the connection";
	default: return std::format("socket error {} (os error {})", event.code, event.os_error);
	}
}

/// <summary>The reason byte of a refused login reply, when the reply carries one.</summary>
static int refusal_reason(const char* data, std::size_t size)
{
	const auto* result = hb::net::PacketCast<hb::net::PacketLogResult>(data, size);
	return result ? static_cast<int>(result->reason) : -1;
}

/// <summary>The name of a login_fail_reason byte, as the enum spells it.</summary>
static std::string_view refusal_reason_name(int reason)
{
	namespace reasons = net::login_fail_reason;
	switch (reason)
	{
	case reasons::none: return "none";
	case reasons::name_taken: return "name_taken";
	case reasons::invalid_name: return "invalid_name";
	case reasons::invalid_stats: return "invalid_stats";
	case reasons::invalid_class: return "invalid_class";
	case reasons::wrong_password: return "wrong_password";
	case reasons::passwords_differ: return "passwords_differ";
	case reasons::server_error: return "server_error";
	case reasons::invalid_password: return "invalid_password";
	case reasons::too_many_attempts: return "too_many_attempts";
	case reasons::no_such_character: return "no_such_character";
	case reasons::wrong_world: return "wrong_world";
	default: return "unknown";
	}
}

/// <summary>The step through the names on name_taken: per account, in 1..count-1, and coprime with count so a full cycle visits every name once.</summary>
/// <tags>bot names, name collision</tags>
/// <remarks>1 for a list of fewer than two names, which is never retried (on_create_character_reply).</remarks>
static std::size_t name_stride(int number, std::size_t count)
{
	if (count < 2) return 1;
	std::size_t stride = 1 + (static_cast<std::size_t>(number) * 7919u) % (count - 1);
	while (std::gcd(stride, count) != 1)
	{
		stride = stride % (count - 1) + 1;   // stays in 1..count-1; 1 is coprime with every count, so this ends
	}
	return stride;
}

/// <summary>The navigator's settings from bots.json's movement section (range-checked on load).</summary>
static navigator_settings navigator_settings_from(const bot_config& config)
{
	const movement_settings& movement = config.movement;
	navigator_settings settings;
	settings.detour_min_tiles = config.wander.leg_min_tiles;   // a wrong turn goes a wander leg's worth off the way (HH-0688)
	settings.detour_max_tiles = config.wander.leg_max_tiles;
	settings.detour_slip_mild = config.wander.wrong_turn_slip_mild;
	settings.detour_slip_gross = config.wander.wrong_turn_slip_gross;
	settings.detour = {static_cast<double>(config.wander.detour_min_degrees), static_cast<double>(config.wander.detour_max_degrees),
		config.wander.detour_left_chance, config.wander.detour_tries};
	settings.step_interval_ms = movement.step_interval_ms;
	settings.run_step_interval_ms = movement.run_step_interval_ms;
	settings.task_timeout_ms = static_cast<bot_time>(movement.task_timeout_seconds) * 1000;
	settings.failed_goal_memory_ms = static_cast<bot_time>(movement.failed_goal_memory_seconds) * 1000;
	settings.hazard_refusal_ms = config.hazard.through_zone_refusal_ms;
	settings.max_door_waits = config.hazard.max_door_waits;
	settings.plan_expansions = static_cast<std::size_t>(movement.plan_expansions);
	settings.retry_plan_expansions = static_cast<std::size_t>(movement.retry_plan_expansions);
	settings.no_path_tries = movement.no_path_tries;
	return settings;
}

/// <summary>The account's gait chooser: its running habits from its number, brain.seed and caution (the same personality its brain
/// draws), and a per-walk random stream of its own.</summary>
static gait_chooser gait_chooser_for(const bot_config& config, int number)
{
	const double caution = personality::from_seed(number, config.brain).caution;
	const gait_profile profile = gait_profile::from_seed(number, config.brain.seed, caution, config.movement);
	// fixed: a seed mixer (Knuth's multiplicative hash), not a behaviour
	const auto seed = static_cast<std::uint32_t>(number) * 2654435761u + static_cast<std::uint32_t>(config.brain.seed);
	return gait_chooser(config.movement, profile, seed);
}

/// <summary>The account's wits for its navigator (HH-0688): the intelligence its brain draws, on brain.intelligence's curve.</summary>
static wits wits_for(const bot_config& config, int number)
{
	return {personality::from_seed(number, config.brain).intelligence, config.brain.intelligence};
}

/// <summary>The seed of the navigator's wrong-turn stream: apart from the gait's and the session's streams of the same account.</summary>
static std::uint32_t mistake_seed_for(const bot_config& config, int number)
{
	// fixed: a seed mixer (the 32-bit golden ratio), not a behaviour
	return static_cast<std::uint32_t>(number) * 2654435769u + static_cast<std::uint32_t>(config.brain.seed) * 40503u;
}

/// <summary>What a spell shown on the bot's map came to (HH-0703): a monster's cast that starts hitting it is a thought; one that landed on
/// it with no caster found, or no sure one, a debug line (the "threat 0 while hit" question).</summary>
static void note_cast(std::string_view account, const world_view& view, const game_data& data, const cast_attribution& seen)
{
	const cast_event& cast = seen.cast;
	switch (seen.kind)
	{
	case cast_seen::attributed:
		if (!seen.fresh) return;
		if (const seen_entity* caster = view.find(seen.caster_id))
		{
			const npc_info* info = data.npc(caster->config_id);
			think(thought_kind::fight, account, std::format("a spell from {} ({}) at ({},{}) lands on it: counts it as an attacker",
				info ? info->name : std::format("npc config {}", caster->config_id), seen.caster_id, cast.caster.x, cast.caster.y));
		}
		return;
	case cast_seen::no_caster:
	case cast_seen::ambiguous:
		hb::logger::debug<hb::log_channel::brain>("{}: a spell (effect {}) from ({},{}) landed at ({},{}); {} of owner type {} there", account,
			cast.effect_type, cast.caster.x, cast.caster.y, cast.target.x, cast.target.y,
			seen.kind == cast_seen::no_caster ? "no NPC" : "no one sure NPC", cast.caster_type);
		return;
	default:
		return;
	}
}

bot_session::bot_session(const session_context& context, int number, build_kind build)
	: m_context(context)
	, m_account(bot_account_name(context.config.accounts, number))
	, m_password(bot_password(*context.secret, m_account))
	, m_build(build)
	, m_name_index(static_cast<std::size_t>(number) % context.names.size())
	, m_name_stride(name_stride(number, context.names.size()))
	, m_random(static_cast<std::mt19937::result_type>(number))
	, m_nav(context.world, navigator_settings_from(context.config), gait_chooser_for(context.config, number), m_account,
		[this](const void* data, std::size_t size) { send_game(data, size); },
		[this] { return gait_body{m_stats.sp, m_stats.max_sp, m_stats.invisible, m_stats.frozen}; }, wits_for(context.config, number),
		mistake_seed_for(context.config, number))
	, m_parser(m_stats, context.data, m_account)
{
}

void bot_session::start()
{
	// Account first: a login to a missing account would spend 127.0.0.1's failed-login allowance (10 per 30 s), which
	// every bot shares; creation on the bot channel has no rate limit and answers name_taken when it exists (HH-0651)
	hb::logger::log<hb::log_channel::sessions>("{}: logging in to {}:{}", m_account, m_context.config.server.host,
		m_context.config.server.port);
	send_login_request(login_request::create_account);
}

void bot_session::update()
{
	pump_login_link();
	pump_game_link();
	pump_second_entry();
	if (m_second && finished()) close_second_entry();

	const bot_time now = now_ms();
	if (m_game && m_game->is_connected() && now - m_last_keepalive_ms >= keepalive_interval_ms)
	{
		send_keepalive();
	}

	const bot_time in_state = now - m_state_since_ms;
	switch (m_state)
	{
	case state::logging_in:
		if (in_state > login_request_timeout_ms) fail("no reply from the login server");
		break;
	case state::awaiting_init_player:
	case state::awaiting_init_data:
		if (in_state > init_timeout_ms) fail(std::format("no reply from the game server while {}", state_name()));
		break;
	case state::in_game:
		m_nav.update(now);
		update_death(now);
		break;
	case state::logging_out:
		update_death(now);   // a bot asked to log out while dead stands up first
		update_logout(now);
		break;
	default:
		break;
	}
}

void bot_session::request_logout()
{
	switch (m_state)
	{
	case state::in_game:
	{
		const int idle_seconds = std::clamp(m_context.config.logout.idle_seconds, min_logout_idle_seconds, 3600);
		m_logout_idle_ms = static_cast<bot_time>(idle_seconds) * 1000;
		m_logout_hurt = false;
		m_nav.cancel();
		hb::logger::log<hb::log_channel::sessions>("{}: logging out, standing until {} s untouched", m_account, idle_seconds);
		enter_state(state::logging_out);
		break;
	}
	case state::logging_out:
	case state::done:
	case state::failed:
		break;
	default:
		hb::logger::log<hb::log_channel::sessions>("{}: login abandoned while {}", m_account, state_name());
		if (m_login) m_login->close();
		if (m_game) m_game->close();
		enter_state(state::done);
		break;
	}
}

bool bot_session::logout_hurt_pending(bot_time now, bot_time window_ms)
{
	if (m_logout_hurt && now - m_logout_hurt_ms > window_ms) m_logout_hurt = false;
	return m_logout_hurt;
}

void bot_session::resume_after_hurt()
{
	if (m_state != state::logging_out) return;
	hb::logger::log<hb::log_channel::sessions>("{}: logout put off: its task answers the hit first", m_account);
	m_logout_hurt = false;
	enter_state(state::in_game);
}

void bot_session::abandon(const std::string& why)
{
	fail(why);
}

bool bot_session::set_combat_mode(bool on)
{
	const bot_time now = now_ms();
	if (m_stats.combat_mode == on)
	{
		m_combat_requested.reset();
		return false;
	}
	if (m_state != state::in_game || m_dead) return false;
	if (m_last_toggle_ms && !reached(now, *m_last_toggle_ms + toggle_spacing_ms)) return false;
	hb::net::PacketRequestHeaderOnly request{};
	request.header.msg_id = net::MsgId::CommandCommon;
	request.header.msg_type = net::CommonType::ToggleCombatMode;
	send_game(&request, sizeof(request));
	m_last_toggle_ms = now;
	hb::logger::log<hb::log_channel::sessions>("{}: combat mode {} requested{}", m_account, on ? "on" : "off",
		m_combat_requested == on ? " again (no echo)" : "");
	m_combat_requested = on;
	return true;
}

bool bot_session::equip_item(int slot)
{
	if (m_state != state::in_game || m_dead || slot < 0 || slot >= static_cast<int>(m_stats.bag.size()) || m_stats.bag[slot].empty()) return false;
	hb::net::PacketRequestItemIndex request{};
	request.header.msg_id = net::MsgId::CommandCommon;
	request.header.msg_type = net::CommonType::equip_item;
	request.item_index = static_cast<std::uint8_t>(slot);
	send_game(&request, sizeof(request));
	// As the client: what it displaces comes off at once, the server says nothing of it
	using hb::shared::item::EquipPos;
	const item_info* info = m_context.data.item(m_stats.bag[slot].item_id);
	const auto position = info ? static_cast<EquipPos>(info->equip_pos) : EquipPos::None;
	for (std::size_t i = 0; i < m_stats.bag.size(); ++i)
	{
		item_slot& worn = m_stats.bag[i];
		if (static_cast<int>(i) == slot || worn.empty() || !worn.equipped) continue;
		const item_info* worn_info = m_context.data.item(worn.item_id);
		if (worn_info && equip_displaces(static_cast<int>(position), worn_info->equip_pos)) worn.equipped = false;
	}
	m_stats.bag[slot].equipped = true;
	// The server confirms nothing and most refusals are silent: for a weapon its wear decides (note_landed_hit)
	if (position == EquipPos::RightHand || position == EquipPos::TwoHand) m_equip_watch = equip_watch{slot, m_stats.bag[slot].durability, 0};
	hb::logger::log<hb::log_channel::sessions>("{}: equips bag slot {} (item {} {}{}, durability {})", m_account, slot, m_stats.bag[slot].item_id,
		info ? info->name : "?", attribute_note(m_stats.bag[slot]), m_stats.bag[slot].durability);
	return true;
}

std::vector<int> bot_session::refused_equips() const
{
	return refused_slots(m_stats, m_refused_equips);
}

bool bot_session::request_shop_contents(int npc_config_id)
{
	if (m_state != state::in_game || m_dead) return false;
	hb::net::PacketShopRequest request{};
	request.header.msg_id = MSGID_REQUEST_SHOP_CONTENTS;
	request.header.msg_type = net::MsgType::Confirm;
	request.npcConfigId = static_cast<std::int16_t>(npc_config_id);
	send_game(&request, sizeof(request));
	return true;
}

bool bot_session::purchase_item(int item_id, int quantity, int made_plus, std::uint16_t npc_object_id)
{
	if (m_state != state::in_game || m_dead || quantity < 1) return false;
	hb::net::PacketRequestPurchaseItem request{};
	request.header.msg_id = net::MsgId::CommandCommon;
	request.header.msg_type = net::CommonType::ReqPurchaseItem;
	request.item_id = static_cast<std::int16_t>(item_id);
	request.quantity = quantity;
	request.made_plus = static_cast<std::uint8_t>(made_plus);
	request.npc_object_id = npc_object_id;
	send_game(&request, sizeof(request));
	return true;
}

bool bot_session::sell_items(const std::vector<std::pair<int, int>>& slots_and_amounts)
{
	if (m_state != state::in_game || m_dead || slots_and_amounts.empty()) return false;
	hb::net::PacketRequestSellItemList request{};
	request.header.msg_id = net::MsgId::RequestSellItemList;
	request.header.msg_type = 0;   // as the sell list's button
	constexpr std::size_t entries = sizeof(request.entries) / sizeof(request.entries[0]);
	for (std::size_t i = 0; i < entries; ++i)
	{
		const bool used = i < slots_and_amounts.size();
		request.entries[i].index = used ? static_cast<std::uint8_t>(slots_and_amounts[i].first) : std::uint8_t{0xFF};
		request.entries[i].amount = used ? slots_and_amounts[i].second : 0;
	}
	send_game(&request, sizeof(request));
	return true;
}

bool bot_session::repair_quote(int slot, std::uint16_t npc_object_id)
{
	if (m_state != state::in_game || m_dead || slot < 0 || slot >= static_cast<int>(m_stats.bag.size())) return false;
	hb::net::PacketRequestRepairQuote request{};
	request.header.msg_id = net::MsgId::CommandCommon;
	request.header.msg_type = net::CommonType::ReqRepairItem;
	request.item_index = static_cast<std::uint8_t>(slot);
	request.npc_object_id = npc_object_id;
	send_game(&request, sizeof(request));
	return true;
}

bool bot_session::repair_confirm(int slot)
{
	if (m_state != state::in_game || m_dead || slot < 0 || slot >= static_cast<int>(m_stats.bag.size())) return false;
	hb::net::PacketRequestItemIndex request{};
	request.header.msg_id = net::MsgId::CommandCommon;
	request.header.msg_type = net::CommonType::ReqRepairItemConfirm;
	request.item_index = static_cast<std::uint8_t>(slot);
	send_game(&request, sizeof(request));
	return true;
}

bool bot_session::give_item(int slot, int amount, std::uint16_t target_object_id)
{
	if (m_state != state::in_game || m_dead || slot < 0 || slot >= static_cast<int>(m_stats.bag.size()) || m_stats.bag[slot].empty() || amount < 1)
	{
		return false;
	}
	hb::net::PacketRequestGiveItem request{};
	request.header.msg_id = net::MsgId::CommandCommon;
	request.header.msg_type = net::CommonType::GiveItemToChar;
	request.item_index = static_cast<std::uint8_t>(slot);
	request.amount = amount;
	request.target_object_id = target_object_id;
	send_game(&request, sizeof(request));
	return true;
}

bool bot_session::send_chat(std::string_view text)
{
	if (m_state != state::in_game || m_dead || text.empty()) return false;
	hb::net::PacketRequestHeaderOnly request{};
	request.header.msg_id = net::MsgId::CommandChatMsg;
	request.header.msg_type = 0;
	std::vector<char> message = packet_bytes(request);
	const std::string_view line = text.substr(0, max_chat_bytes);
	message.insert(message.end(), line.begin(), line.end());
	message.push_back('\0');
	send_game(message.data(), message.size());
	return true;
}

bool bot_session::request_party(std::string_view name)
{
	if (m_state != state::in_game || m_dead || name.empty()) return false;
	hb::net::PacketRequestPartyInvite request{};
	request.header.msg_id = net::MsgId::CommandCommon;
	request.header.msg_type = net::CommonType::RequestPartyInvite;
	write_fixed(request.name, name);
	send_game(&request, sizeof(request));
	return true;
}

bool bot_session::answer_party(bool accept)
{
	if (m_state != state::in_game || m_dead) return false;
	hb::net::PacketRequestAnswer request{};
	request.header.msg_id = net::MsgId::CommandCommon;
	request.header.msg_type = net::CommonType::RequestAcceptJoinParty;
	request.accept = accept ? 1 : 0;
	send_game(&request, sizeof(request));
	return true;
}

/// <summary>A header-only CommandCommon request of the given type.</summary>
static hb::net::PacketRequestHeaderOnly common_request(std::uint16_t type)
{
	hb::net::PacketRequestHeaderOnly request{};
	request.header.msg_id = net::MsgId::CommandCommon;
	request.header.msg_type = type;
	return request;
}

bool bot_session::leave_party()
{
	if (m_state != state::in_game) return false;
	const auto request = common_request(net::CommonType::RequestPartyLeave);
	send_game(&request, sizeof(request));
	return true;
}

bool bot_session::offer_exchange_item(int slot, int amount)
{
	if (m_state != state::in_game || m_dead || slot < 0 || slot >= static_cast<int>(m_stats.bag.size()) || amount < 1) return false;
	const item_slot& item = m_stats.bag[static_cast<std::size_t>(slot)];
	if (item.empty() || item.equipped || item.count < static_cast<std::uint64_t>(amount)) return false;
	hb::net::PacketRequestItemAmount request{};
	request.header.msg_id = net::MsgId::CommandCommon;
	request.header.msg_type = net::CommonType::set_exchange_item;
	request.item_index = static_cast<std::uint8_t>(slot);
	request.amount = amount;
	send_game(&request, sizeof(request));
	return true;
}

bool bot_session::drop_item(int slot)
{
	if (m_state != state::in_game || m_dead || slot < 0 || slot >= static_cast<int>(m_stats.bag.size())) return false;
	const item_slot& item = m_stats.bag[static_cast<std::size_t>(slot)];
	if (item.empty() || item.equipped) return false;
	hb::net::PacketRequestItemAmount request{};
	request.header.msg_id = net::MsgId::CommandCommon;
	request.header.msg_type = net::CommonType::ItemDrop;
	request.item_index = static_cast<std::uint8_t>(slot);
	request.amount = static_cast<int>(std::max<std::uint64_t>(item.count, 1));
	send_game(&request, sizeof(request));
	return true;
}

void bot_session::note_refused_drop(const item_slot& item)
{
	if (remembered(m_stats.undroppable, item)) return;
	m_stats.undroppable.push_back(item);
	hb::logger::warn<hb::log_channel::sessions>("{}: the server did not drop item {}{}; not dropped again this session", m_account, item.item_id,
		attribute_note(item));
}

bool bot_session::confirm_exchange(std::uint32_t offer_revision)
{
	if (m_state != state::in_game || m_dead || offer_revision == 0) return false;
	hb::net::PacketRequestConfirmExchange request{};
	request.header.msg_id = net::MsgId::CommandCommon;
	request.header.msg_type = net::CommonType::confirm_exchange_item;
	request.offer_revision = offer_revision;
	send_game(&request, sizeof(request));
	return true;
}

bool bot_session::cancel_exchange()
{
	if (m_state != state::in_game) return false;
	const auto request = common_request(net::CommonType::cancel_exchange_item);
	send_game(&request, sizeof(request));
	return true;
}

bool bot_session::retrieve_item(int bank_slot)
{
	if (m_state != state::in_game || m_dead || bank_slot < 0 || bank_slot >= hb::shared::limits::MaxBankItems) return false;
	hb::net::PacketRequestRetrieveItem request{};
	request.header.msg_id = net::MsgId::RequestRetrieveItem;
	request.header.msg_type = net::MsgType::Confirm;
	request.item_slot = static_cast<std::uint16_t>(bank_slot);
	send_game(&request, sizeof(request));
	return true;
}

bool bot_session::use_item(int slot)
{
	if (m_state != state::in_game || m_dead || slot < 0 || slot >= static_cast<int>(m_stats.bag.size()) || m_stats.bag[slot].empty()) return false;
	hb::net::PacketRequestUseItem request{};
	request.header.msg_id = net::MsgId::CommandCommon;
	request.header.msg_type = net::CommonType::ReqUseItem;
	request.item_index = static_cast<std::uint8_t>(slot);
	request.target_x = 0;
	request.target_y = 0;
	request.dest_item_index = -1;
	send_game(&request, sizeof(request));
	return true;
}

bool bot_session::release_item(int slot)
{
	if (m_state != state::in_game || m_dead || slot < 0 || slot >= static_cast<int>(m_stats.bag.size()) || m_stats.bag[slot].empty()) return false;
	hb::net::PacketRequestItemIndex request{};
	request.header.msg_id = net::MsgId::CommandCommon;
	request.header.msg_type = net::CommonType::ReleaseItem;
	request.item_index = static_cast<std::uint8_t>(slot);
	send_game(&request, sizeof(request));
	if (m_equip_watch && m_equip_watch->slot == slot) m_equip_watch.reset();   // taken off before any wear: nothing to confirm
	hb::logger::log<hb::log_channel::sessions>("{}: releases bag slot {} (item {})", m_account, slot, m_stats.bag[slot].item_id);
	return true;
}

void bot_session::drop_equip_mark(int slot)
{
	if (slot < 0 || slot >= static_cast<int>(m_stats.bag.size())) return;
	m_stats.bag[slot].equipped = false;
}

bool bot_session::cast_magic(tile_pos target, int magic_id, std::uint16_t target_object_id)
{
	if (m_state != state::in_game || m_dead || magic_id < 0 || magic_id >= hb::shared::limits::MaxMagicType) return false;
	hb::net::PacketRequestCastMagic request{};
	request.header.msg_id = net::MsgId::CommandCommon;
	request.header.msg_type = net::CommonType::Magic;
	request.target_x = static_cast<std::int16_t>(target.x);
	request.target_y = static_cast<std::int16_t>(target.y);
	request.magic_type = static_cast<std::int16_t>(magic_id);
	request.target_object_id = target_object_id;
	send_game(&request, sizeof(request));
	return true;
}

bool bot_session::study_magic(int magic_id)
{
	if (m_state != state::in_game || m_dead || magic_id < 0 || magic_id >= hb::shared::limits::MaxMagicType) return false;
	hb::net::PacketRequestStudyMagic request{};
	request.header.msg_id = net::MsgId::CommandCommon;
	request.header.msg_type = net::CommonType::ReqStudyMagic;
	request.magic_id = static_cast<std::uint8_t>(magic_id);
	send_game(&request, sizeof(request));
	return true;
}

bool bot_session::send_level_up_settings(const stat_block& added)
{
	if (m_state != state::in_game || m_dead || added.total() <= 0) return false;
	hb::net::PacketRequestLevelUpSettings request{};
	request.header.msg_id = net::MsgId::LevelUpSettings;
	request.header.msg_type = 0;   // as the client's stat window (dialog_box_level_up_setting.cpp)
	request.str = static_cast<std::int16_t>(added.str);
	request.vit = static_cast<std::int16_t>(added.vit);
	request.dex = static_cast<std::int16_t>(added.dex);
	request.intel = static_cast<std::int16_t>(added.intel);
	request.mag = static_cast<std::int16_t>(added.mag);
	request.chr = static_cast<std::int16_t>(added.chr);
	send_game(&request, sizeof(request));
	return true;
}

bool bot_session::request_civil_right()
{
	if (m_state != state::in_game || m_dead) return false;
	hb::net::PacketRequestHeaderOnly request{};
	request.header.msg_id = net::MsgId::RequestCivilRight;
	request.header.msg_type = net::MsgType::Confirm;   // as the city hall menu (dialog_box_city_hall_menu.cpp)
	send_game(&request, sizeof(request));
	return true;
}

bool bot_session::request_teleport_list(std::string_view npc_name)
{
	if (m_state != state::in_game || m_dead) return false;
	hb::net::PacketRequestName20 request{};
	request.header.msg_id = net::MsgId::RequestTeleportList;
	request.header.msg_type = 0;   // as the city hall menu's teleport link (dialog_box_city_hall_menu.cpp)
	write_fixed(request.name, npc_name);
	send_game(&request, sizeof(request));
	return true;
}

bool bot_session::request_charged_teleport(int teleport_id)
{
	if (m_state != state::in_game || m_dead) return false;
	hb::net::PacketRequestTeleportId request{};
	request.header.msg_id = net::MsgId::RequestChargedTeleport;
	request.header.msg_type = 0;   // as the menu's destination click (dialog_box_city_hall_menu.cpp on_click_mode10)
	request.teleport_id = teleport_id;
	send_game(&request, sizeof(request));
	return true;
}

void bot_session::note_landed_hit()
{
	if (!m_equip_watch) return;
	item_slot& item = m_stats.bag[static_cast<std::size_t>(m_equip_watch->slot)];
	// It wears (or wore out on this very hit, which unequipped it: HH-0664 review 2): the server equipped it
	if (equip_worn_in(item.equipped, item.durability, m_equip_watch->durability))
	{
		m_equip_watch.reset();
		return;
	}
	if (item.equipped && ++m_equip_watch->landed < equip_confirm_hits) return;
	// Taken off (ItemReleased), or no wear after equip_confirm_hits hits: the server refused it
	item.equipped = false;
	m_refused_equips.emplace_back(m_equip_watch->slot, item.item_id);
	if (!remembered(m_stats.unequippable, item)) m_stats.unequippable.push_back(item);   // HH-0770: never taken out of the bank to wear again
	hb::logger::warn<hb::log_channel::sessions>("{}: the server did not equip bag slot {} (item {}); not tried again this session", m_account,
		m_equip_watch->slot, item.item_id);
	m_equip_watch.reset();
}

void bot_session::distrust_combat_mode()
{
	m_stats.combat_mode.reset();
	m_combat_requested.reset();
}

void bot_session::on_own_war_mode(bool on)
{
	m_stats.combat_mode = on;
	if (m_combat_requested != on) return;
	m_combat_requested.reset();
	hb::logger::log<hb::log_channel::sessions>("{}: combat mode {}", m_account, on ? "on" : "off");
}

void bot_session::send_login_request(login_request request)
{
	// A retry with the next name is bounded by max_name_attempts instead
	const bool name_retry = request == login_request::create_character && m_name_attempts > 0;
	if (!name_retry && ++m_login_steps > max_login_steps)
	{
		fail("too many login-server requests for one login");
		return;
	}
	m_request = request;
	m_pending_request = build_login_request(request);
	if (m_pending_request.empty()) return;   // build_login_request failed the session

	if (!m_login) m_login = m_context.net.create_link();
	m_login->open(m_context.config.server.host, m_context.config.server.port,
		std::make_unique<bot_handshake_client>(bot_role::login, m_context.secret));
	enter_state(state::logging_in);
}

std::vector<char> bot_session::build_login_request(login_request request)
{
	switch (request)
	{
	case login_request::login:
	{
		hb::net::LoginRequest packet{};
		packet.header.msg_id = net::MsgId::request_login;
		write_fixed(packet.account_name, m_account);
		write_fixed(packet.password, m_password);
		write_fixed(packet.world_name, world_name);
		fill_version(packet, m_window_offset);
		return packet_bytes(packet);
	}

	case login_request::create_account:
	{
		hb::net::CreateAccountRequest packet{};
		packet.header.msg_id = net::MsgId::RequestCreateNewAccount;
		write_fixed(packet.account_name, m_account);
		write_fixed(packet.password, m_password);
		write_fixed(packet.email, m_account + "@bots.local");
		return packet_bytes(packet);
	}

	case login_request::create_character:
	{
		// The creation points go by the bot's build (HH-0663: stats cannot be reset), so the total is what the server
		// expects (base * 6 + points, login_server.cpp response_character)
		if (!m_have_stat_rules || m_creation_points < 0 || m_creation_points > 6 * m_max_creation_stat)
		{
			fail("the login server sent no usable character creation rules");
			return {};
		}
		const stat_block stats = creation_stats(m_build, m_base_stat, m_max_creation_stat, m_creation_points);
		hb::logger::log<hb::log_channel::sessions>("{}: creating a {}: str {} vit {} dex {} int {} mag {} chr {}", m_account, build_name(m_build),
			stats.str, stats.vit, stats.dex, stats.intel, stats.mag, stats.chr);

		const auto pick = [this](int low, int high)
		{
			return static_cast<std::uint8_t>(std::uniform_int_distribution<int>(low, high)(m_random));
		};
		namespace look = hb::shared::character_look;
		hb::net::CreateCharacterRequest packet{};
		packet.header.msg_id = net::MsgId::RequestCreateNewCharacter;
		write_fixed(packet.character_name, m_character);
		write_fixed(packet.account_name, m_account);
		write_fixed(packet.password, m_password);
		write_fixed(packet.world_name, world_name);
		packet.gender = pick(look::first_gender, look::last_gender);
		packet.skin = pick(look::first_skin, look::last_skin);
		packet.hairstyle = pick(look::first_hair_style, look::last_hair_style);
		packet.haircolor = pick(look::first_hair_color, look::last_hair_color);
		packet.underware = pick(look::first_underwear, look::last_underwear);
		packet.str = static_cast<std::uint8_t>(stats.str);
		packet.vit = static_cast<std::uint8_t>(stats.vit);
		packet.dex = static_cast<std::uint8_t>(stats.dex);
		packet.intl = static_cast<std::uint8_t>(stats.intel);
		packet.mag = static_cast<std::uint8_t>(stats.mag);
		packet.chr = static_cast<std::uint8_t>(stats.chr);
		// The class picks the starting items (login_server.cpp m_creation_items): a mage starts with a mage's
		packet.class_type = static_cast<std::uint8_t>(m_build == build_kind::mage ? hb::shared::character_class::mage
			: hb::shared::character_class::warrior);
		return packet_bytes(packet);
	}

	case login_request::enter_game:
	{
		hb::net::PacketRequestEnterGame packet{};
		packet.header.msg_id = net::MsgId::request_enter_game;
		write_fixed(packet.character_name, m_character);
		write_fixed(packet.account_name, m_account);
		write_fixed(packet.password, m_password);
		write_fixed(packet.world_name, world_name);
		packet.force_login = m_force_login ? 1 : 0;
		fill_version(packet, m_window_offset);
		return packet_bytes(packet);
	}
	}
	return {};
}

void bot_session::pump_login_link()
{
	net_event event;
	while (m_login && m_login->pop(event))
	{
		switch (event.type)
		{
		case net_event::kind::connected:
			if (!m_pending_request.empty())
			{
				m_login->send(m_pending_request.data(), m_pending_request.size(), random_key());
				m_pending_request.clear();
			}
			break;

		case net_event::kind::packet:
			on_login_packet(reinterpret_cast<const char*>(event.packet.data.data()), event.packet.size());
			break;

		case net_event::kind::closed:
			if (m_state == state::logging_in) fail(std::format("login connection: {}", describe_close(event)));
			break;
		}
	}
}

void bot_session::on_login_packet(const char* data, std::size_t size)
{
	const auto* header = hb::net::PacketCast<hb::net::PacketHeader>(data, size);
	if (!header) return;

	// The config messages come before the reply on a successful login; only the creation rules matter to a bot
	switch (header->msg_id)
	{
	case net::MsgId::ServerConfigUpdate:
		if (const auto* rules = hb::net::PacketCast<hb::net::PacketServerConfigUpdate>(data, size))
		{
			m_base_stat = rules->base_stat_value;
			m_max_creation_stat = rules->max_creation_stat_value;
			m_creation_points = rules->creation_stat_points;
			m_have_stat_rules = true;
		}
		return;
	case net::MsgId::BalanceConfigContents:
	case net::MsgId::ColorPaletteConfigContents:
	case net::MsgId::AttributeTypeConfigContents:
		return;
	default:
		break;
	}

	// The reply ends the login connection (the server closes it after one message)
	m_login->close();
	const std::uint16_t code = header->msg_type;

	if (code == net::LogResMsg::ClockSkew)
	{
		const auto* skew = hb::net::PacketCast<hb::net::PacketLogClockSkew>(data, size);
		const auto offset = skew ? version::learn_window_offset(skew->server_window) : std::optional<std::int32_t>{};
		if (m_clock_skew_retried || !offset)
		{
			fail("the login server refused our clock window twice (clock skew)");
			return;
		}
		m_clock_skew_retried = true;
		m_window_offset = *offset;
		hb::logger::warn<hb::log_channel::sessions>("{}: clock skew, retrying with window offset {}", m_account, m_window_offset);
		send_login_request(m_request);
		return;
	}
	m_clock_skew_retried = false;

	if (code == net::LogResMsg::VersionMismatch)
	{
		fail("the login server refused our version (protocol or build)");
		return;
	}

	switch (m_request)
	{
	case login_request::login:            on_login_reply(code, data, size); break;
	case login_request::create_account:   on_account_reply(code, data, size); break;
	case login_request::create_character: on_create_character_reply(code, data, size); break;
	case login_request::enter_game:       on_enter_game_reply(code, data, size); break;
	}
}

void bot_session::on_login_reply(std::uint16_t code, const char* data, std::size_t size)
{
	switch (code)
	{
	case net::LogResMsg::Confirm:
	{
		const auto* list = hb::net::PacketCast<hb::net::PacketLogCharacterListHeader>(data, size);
		if (!list)
		{
			fail("short character list");
			return;
		}
		const std::size_t entries_size = size - sizeof(hb::net::PacketLogCharacterListHeader);
		if (list->total_chars <= 0 || entries_size < sizeof(hb::net::PacketLogCharacterEntry))
		{
			m_character = m_context.names[m_name_index];
			hb::logger::log<hb::log_channel::sessions>("{}: no character, creating '{}'", m_account, m_character);
			send_login_request(login_request::create_character);
			return;
		}
		hb::net::PacketLogCharacterEntry first{};
		std::memcpy(&first, data + sizeof(hb::net::PacketLogCharacterListHeader), sizeof(first));
		m_character = read_fixed(first.name);
		send_login_request(login_request::enter_game);
		return;
	}

	case net::LogResMsg::NotExistingAccount:
		fail("the account was created but the login server does not find it");
		return;

	case net::LogResMsg::PasswordMismatch:
		// Never retried: every bot shares 127.0.0.1's failed-login allowance
		fail(std::format("login refused: password mismatch, reason {} (was the secret replaced?)", refusal_reason(data, size)));
		return;

	default:
		fail(std::format("login refused: reply 0x{:X}", code));
		return;
	}
}

void bot_session::on_account_reply(std::uint16_t code, const char* data, std::size_t size)
{
	const int reason = refusal_reason(data, size);
	if (code == net::LogResMsg::NewAccountCreated
		|| (code == net::LogResMsg::NewAccountFailed && reason == net::login_fail_reason::name_taken))
	{
		if (code == net::LogResMsg::NewAccountCreated)
		{
			hb::logger::log<hb::log_channel::sessions>("{}: account created", m_account);
		}
		send_login_request(login_request::login);
		return;
	}
	fail(std::format("account creation refused: reply 0x{:X}, reason {}", code, reason));
}

void bot_session::on_create_character_reply(std::uint16_t code, const char* data, std::size_t size)
{
	if (code == net::LogResMsg::NewCharacterCreated)
	{
		const auto* created = hb::net::PacketCast<hb::net::PacketLogNewCharacterCreatedHeader>(data, size);
		if (created) m_character = read_fixed(created->character_name);
		m_created_character = true;
		hb::logger::log<hb::log_channel::sessions>("{}: character '{}' created", m_account, m_character);
		send_login_request(login_request::enter_game);
		return;
	}

	// The stride is coprime with the name count, so no name repeats before every one was tried; a list of one name
	// has nothing to retry with
	const int name_limit = static_cast<int>(std::min<std::size_t>(max_name_attempts, m_context.names.size()));
	const int reason = refusal_reason(data, size);
	if (code == net::LogResMsg::NewCharacterFailed && reason == net::login_fail_reason::name_taken
		&& ++m_name_attempts < name_limit)
	{
		// A per-account stride, so bots whose names are taken do not all queue for the same next name
		m_name_index = (m_name_index + m_name_stride) % m_context.names.size();
		hb::logger::log<hb::log_channel::sessions>("{}: name '{}' is taken, trying '{}'", m_account, m_character,
			m_context.names[m_name_index]);
		m_character = m_context.names[m_name_index];
		send_login_request(login_request::create_character);
		return;
	}
	fail(std::format("character creation refused: reply 0x{:X}, reason {}", code, reason));
}

void bot_session::on_enter_game_reply(std::uint16_t code, const char* data, std::size_t size)
{
	switch (code)
	{
	case net::EnterGameRes::Confirm:
	{
		if (size < sizeof(hb::net::PacketHeader) + sizeof(hb::net::EnterGameResponseData))
		{
			fail("short enter-game reply");
			return;
		}
		hb::net::EnterGameResponseData reply{};
		std::memcpy(&reply, data + sizeof(hb::net::PacketHeader), sizeof(reply));
		// As the client (connect_to_game_server): the login host with the reply's port, which on the bot channel is the
		// bot port (HH-0651). The reply's address may be a bind-all 0.0.0.0, and the bot socket listens on 127.0.0.1 only.
		const std::string& address = m_context.config.server.host;
		const int port = reply.server_port;   // a copy: std::format cannot bind a packed field
		hb::logger::log<hb::log_channel::sessions>("{}: entering the game as '{}' at {}:{}", m_account, m_character, address, port);

		if (!m_game) m_game = m_context.net.create_link();
		m_game_port = port;
		m_game->open(address, port, std::make_unique<bot_handshake_client>(bot_role::game, m_context.secret));
		enter_state(state::awaiting_init_player);
		return;
	}

	case net::EnterGameRes::AccountInUse:
		if (!m_force_login)
		{
			// A session of this account is still in the game (an earlier run that did not log out): take it over
			hb::logger::warn<hb::log_channel::sessions>("{}: account in use, retrying with force login", m_account);
			m_force_login = true;
			send_login_request(login_request::enter_game);
			return;
		}
		fail("enter game refused: account in use even with force login");
		return;

	default:
	{
		namespace reasons = net::login_fail_reason;
		const int reason = refusal_reason(data, size);
		const std::string_view name = refusal_reason_name(reason);
		// server_error: the character is locked (its old session still stands after a forced logout) or the database faulted;
		// too_many_attempts: the address has no allowance for now. Both clear, so the host's back-off retries them.
		if (reason == reasons::server_error)
		{
			fail(std::format("enter game refused: reply 0x{:X}, reason {} ({}: character locked or database fault; retries after backoff)",
				code, reason, name), true);
		}
		else if (reason == reasons::too_many_attempts)
		{
			fail(std::format("enter game refused: reply 0x{:X}, reason {} ({}: the address has no allowance for now; retries after backoff)",
				code, reason, name), true);
		}
		else
		{
			fail(std::format("enter game refused: reply 0x{:X}, reason {} ({})", code, reason, name));
		}
		return;
	}
	}
}

void bot_session::pump_game_link()
{
	net_event event;
	while (m_game && m_game->pop(event))
	{
		switch (event.type)
		{
		case net_event::kind::connected:
		{
			const std::vector<char> bind = bind_request();
			send_game(bind.data(), bind.size());
			send_keepalive();
			break;
		}

		case net_event::kind::packet:
			on_game_packet(reinterpret_cast<const char*>(event.packet.data.data()), event.packet.size());
			break;

		case net_event::kind::closed:
			if (m_state != state::done && m_state != state::failed)
			{
				fail(std::format("game connection lost while {}: {}", state_name(), describe_close(event)));
			}
			break;
		}
	}
}

std::vector<char> bot_session::bind_request() const
{
	hb::net::PacketRequestPlayerBind bind{};
	bind.header.msg_id = net::MsgId::RequestInitPlayer;
	write_fixed(bind.player, m_character);
	write_fixed(bind.account, m_account);
	write_fixed(bind.password, m_password);
	return packet_bytes(bind);
}

void bot_session::pump_second_entry()
{
	net_event event;
	while (m_second && m_second->pop(event))
	{
		switch (event.type)
		{
		case net_event::kind::connected:
		{
			const std::vector<char> bind = bind_request();
			if (m_second->send(bind.data(), bind.size(), random_key()) < 0) m_second_state = second_entry::closed;
			break;
		}
		case net_event::kind::packet:
		{
			const auto* header = hb::net::PacketCast<hb::net::PacketHeader>(reinterpret_cast<const char*>(event.packet.data.data()),
				event.packet.size());
			if (!header || header->msg_id != net::MsgId::ResponseInitPlayer || m_second_state != second_entry::connecting) break;
			m_second_state = header->msg_type == net::MsgType::Confirm ? second_entry::admitted : second_entry::refused;
			hb::logger::log<hb::log_channel::sessions>("{}: the second game connection's bind was {}", m_account,
				m_second_state == second_entry::admitted ? "admitted" : "refused");
			break;
		}
		case net_event::kind::closed:
			if (m_second_state == second_entry::connecting || m_second_state == second_entry::admitted) m_second_state = second_entry::closed;
			hb::logger::log<hb::log_channel::sessions>("{}: the server closed the second game connection: {}", m_account, describe_close(event));
			break;
		}
	}
}

bool bot_session::open_second_entry()
{
	if (!probes_allowed() || m_second || m_game_port <= 0) return false;
	m_second = m_context.net.create_link();
	m_second_state = second_entry::connecting;
	m_second->open(m_context.config.server.host, m_game_port, std::make_unique<bot_handshake_client>(bot_role::game, m_context.secret));
	hb::logger::log<hb::log_channel::sessions>("{}: opening a second game connection for '{}' (login.double_enter)", m_account, m_character);
	return true;
}

void bot_session::close_second_entry()
{
	if (m_second) m_second->close();
	m_second.reset();
	m_second_state = second_entry::none;
}

bool bot_session::close_at_once(std::string_view why)
{
	if (m_state != state::in_game || !m_game) return false;
	m_game->close();
	close_second_entry();
	m_logout_map = m_nav.map_name();
	m_logout_stood_ms = 0;
	m_closed_at_once = true;
	const tile_pos pos = m_nav.position();
	hb::logger::log<hb::log_channel::sessions>("{}: closed the game connection at once on {} ({},{}): {}", m_account, m_logout_map, pos.x, pos.y, why);
	enter_state(state::done);
	return true;
}

void bot_session::on_game_packet(const char* data, std::size_t size)
{
	const auto* header = hb::net::PacketCast<hb::net::PacketHeader>(data, size);
	if (!header) return;

	m_parser.apply(data, size);   // the character model first, then what the session itself does with the message
	if (m_probe_tap) m_probe_tap(std::span<const char>(data, size));
	switch (header->msg_id)
	{
	case net::MsgId::ResponseInitPlayer:  on_init_player(header->msg_type); return;
	case net::MsgId::ResponseInitData:    on_init_data(data, size); return;
	case net::MsgId::PlayerCharacterContents: on_character_contents(data, size); return;
	case net::MsgId::ResponseMotion:      on_motion_reply(header->msg_type, data, size); return;
	case net::MsgId::EntityUpdates:
		m_nav.view().apply_entity_updates(data, size);
		if (const auto war_mode = m_nav.view().take_own_war_mode()) on_own_war_mode(*war_mode);
		return;
	case net::MsgId::DynamicObject:       m_nav.view().apply_dynamic_object(data, size); return;
	case net::MsgId::EventCommon:
		note_cast(m_account, m_nav.view(), m_context.data, m_nav.view().apply_common_event(data, size, m_context.data,
			m_context.config.escape.cast_hit_radius_tiles, m_context.config.hunt.unbeatable_hit_window_ms));   // one thought an episode
		return;
	case net::MsgId::Notify:              on_notify(header->msg_type, data, size); return;
	case net::MsgId::CommandChatMsg:      m_social.on_chat(data, size, m_nav.view().own_id()); return;
	default:                              return;   // the rest of the world as a player sees it; bots need none of it yet
	}
}

void bot_session::on_init_player(std::uint16_t code)
{
	if (m_state != state::awaiting_init_player) return;
	if (code != net::MsgType::Confirm)
	{
		fail("the game server refused the character (init player)");
		return;
	}
	send_init_data_request();
	enter_state(state::awaiting_init_data);
}

void bot_session::on_init_data(const char* data, std::size_t size)
{
	if (m_state != state::awaiting_init_data && m_state != state::in_game && m_state != state::logging_out) return;
	const auto* init = hb::net::PacketCast<hb::net::PacketResponseInitDataHeader>(data, size);
	if (!init)
	{
		if (m_state == state::awaiting_init_data) fail("short init data");
		return;
	}
	m_nav.on_init_data(data, size);
	set_hp(init->hp, true);
	if (m_state != state::awaiting_init_data) ++m_placements;
	if (m_dead)
	{
		m_dead = false;   // the restart's teleport
		m_hp_drops = {};  // the fall that killed it is no burst of the new life (HH-0702)
		hb::logger::log<hb::log_channel::sessions>("{}: restarted after death {}", m_account, m_deaths);
	}
	const tile_pos pos = m_nav.position();
	if (m_state == state::awaiting_init_data)
	{
		hb::logger::log<hb::log_channel::sessions>("{}: '{}' is in the game on {} at ({},{})", m_account, m_character,
			m_nav.map_name(), pos.x, pos.y);
		if (!m_nav.on_map()) hb::logger::warn<hb::log_channel::sessions>("{}: no tile map for {}; it cannot walk here", m_account, m_nav.map_name());
		enter_state(state::in_game);
		return;
	}
	hb::logger::log<hb::log_channel::sessions>("{}: now on {} at ({},{})", m_account, m_nav.map_name(), pos.x, pos.y);
}

void bot_session::on_notify(std::uint16_t code, const char* data, std::size_t size)
{
	if (m_social.on_notify(code, data, size, m_character)) return;   // chat, party and trade (HH-0670)
	switch (code)
	{
	case net::Notify::TeleportApproved:
		m_nav.on_teleport_approved();
		break;
	case net::Notify::TeleportRejected:
	{
		const auto* rejected = hb::net::PacketCast<hb::net::PacketNotifyTeleportRejected>(data, size);
		m_nav.on_teleport_rejected(rejected ? rejected->reason : -1);
		break;
	}
	case net::Notify::Hp:
		on_hp_notify(data, size);
		break;
	case net::Notify::Killed:
		on_killed(data, size);
		break;
	default:
		break;
	}
}

void bot_session::on_character_contents(const char* data, std::size_t size)
{
	const auto* contents = hb::net::PacketCast<hb::net::PacketResponsePlayerCharacterContents>(data, size);
	if (contents) set_hp(contents->hp, true);
}

void bot_session::on_motion_reply(std::uint16_t code, const char* data, std::size_t size)
{
	if (code == hb::shared::action::Confirm::MoveConfirm)
	{
		if (const auto* moved = hb::net::PacketCast<hb::net::PacketResponseMotionMoveConfirm>(data, size)) set_hp(moved->hp, false);
	}
	m_nav.on_motion_reply(data, size);
}

void bot_session::on_hp_notify(const char* data, std::size_t size)
{
	if (const auto* notify = hb::net::PacketCast<hb::net::PacketNotifyHP>(data, size)) set_hp(static_cast<int>(notify->hp), false);
}

void bot_session::on_killed(const char* data, std::size_t size)
{
	if (m_dead) return;
	m_dead = true;
	++m_deaths;
	const int hp_before = m_stats.hp;
	set_hp(0, false);
	m_restart_at_ms = now_ms() + restart_delay_ms;
	m_nav.cancel();   // a killed player's motion requests get no reply (packet_motion.h)

	// The killer: an NPC's localization key, else a player's name (client network_messages_combat.cpp)
	std::string killer = "unknown";
	bool by_player = false;
	if (const auto* killed = hb::net::PacketCast<hb::net::PacketNotifyKilled>(data, size))
	{
		if (killed->npc_name_key_size > 0 && killed->npc_name_key_size <= sizeof(killed->npc_name_key))
		{
			killer = std::string(killed->npc_name_key, killed->npc_name_key_size);
		}
		else if (killed->npc_name_key_size == 0)
		{
			killer = read_fixed(killed->player_name);
			by_player = !killer.empty();
		}
	}
	const tile_pos pos = m_nav.position();
	if (killer.empty()) killer = "unknown";
	m_last_death = death_note{killer, m_nav.map_name(), pos, m_stats.level, by_player};
	hb::logger::warn<hb::log_channel::sessions>("{}: killed by {} on {} ({},{}) (death {}, hp was {})", m_account, killer, m_nav.map_name(), pos.x,
		pos.y, m_deaths, hp_before);
	if (m_state == state::logging_out)
	{
		// Closing while dead would save the character on its respawn map: stand up first, then the caller logs out again
		hb::logger::warn<hb::log_channel::sessions>("{}: logout cancelled by the death", m_account);
		enter_state(state::in_game);
	}
}

void bot_session::set_hp(int hp, bool baseline)
{
	if (m_have_hp && !baseline && hp < m_stats.hp)
	{
		m_last_hp_drop_ms = now_ms();
		m_hp_drops.add(*m_last_hp_drop_ms, m_stats.hp - hp);
		if (m_state == state::logging_out)
		{
			hb::logger::log<hb::log_channel::sessions>("{}: hurt ({} -> {} hp) while logging out; the wait starts again", m_account, m_stats.hp, hp);
			m_logout_hurt = true;
			m_logout_hurt_ms = *m_last_hp_drop_ms;
		}
	}
	m_stats.hp = hp;
	m_have_hp = true;
}

void bot_session::update_death(bot_time now)
{
	if (!m_dead || !reached(now, m_restart_at_ms)) return;
	hb::net::PacketRequestHeaderOnly request{};
	request.header.msg_id = net::MsgId::RequestRestart;
	request.header.msg_type = 0;
	send_game(&request, sizeof(request));
	m_restart_at_ms = now + restart_retry_ms;
	hb::logger::log<hb::log_channel::sessions>("{}: asking to restart", m_account);
}

void bot_session::update_logout(bot_time now)
{
	m_nav.update(now);   // times out a step still in flight
	const bot_time last_action = m_nav.last_action_ms();
	const bot_time quiet_since = std::max(last_action, m_last_hp_drop_ms.value_or(last_action));
	if (m_dead || m_nav.busy() || !reached(now, quiet_since + m_logout_idle_ms)) return;

	m_game->close();
	const tile_pos pos = m_nav.position();
	const motion_stats& moves = m_nav.total_stats();
	m_logout_map = m_nav.map_name();
	m_logout_stood_ms = now - quiet_since;
	hb::logger::log<hb::log_channel::sessions>("{}: logged out of {} ({},{}) after standing {:.1f} s untouched; session steps sent {}, "
		"confirmed {}, refused {} ({}), teleports {}, deaths {}", m_account, m_logout_map, pos.x, pos.y, m_logout_stood_ms / 1000.0,
		moves.steps_sent, moves.steps_confirmed, moves.rejected_total(), moves.rejected_text(), moves.teleports, m_deaths);
	enter_state(state::done);
}

void bot_session::send_init_data_request()
{
	// Empty hashes ask for every config set, as a client with no cache does
	hb::net::PacketRequestInitDataHashes request{};
	request.header.msg_id = net::MsgId::RequestInitData;
	request.localization_language = hb::shared::localization_language::english;
	send_game(&request, sizeof(request));
}

void bot_session::send_keepalive()
{
	static_assert(version::client_release.major <= 255 && version::client_release.minor <= 255
		&& version::client_release.patch <= 255, "the CheckConnection packet carries the client release as three u8 fields");

	m_last_keepalive_ms = now_ms();
	hb::net::PacketCommandCheckConnection packet{};
	packet.header.msg_id = net::MsgId::CommandCheckConnection;
	packet.time_ms = wire_ms(m_last_keepalive_ms);   // stamped at send time on the steady clock, so never ahead of the server
	packet.client_major = static_cast<std::uint8_t>(version::client_release.major);
	packet.client_minor = static_cast<std::uint8_t>(version::client_release.minor);
	packet.client_patch = static_cast<std::uint8_t>(version::client_release.patch);
	packet.build_id_high = version::build_id_high();
	packet.build_id_low = version::build_id_low();
	send_game(&packet, sizeof(packet));
}

void bot_session::send_game(const void* data, std::size_t size)
{
	if (!m_game) return;
	const int result = m_game->send(static_cast<const char*>(data), size, random_key());
	if (result < 0) fail(std::format("game send failed: {}", result));
}

bool bot_session::probes_allowed() const
{
	return m_state == state::in_game && probe_send_allowed(m_context.config.exploit.enabled, m_probe_role, server_allows_probes());
}

bool bot_session::send_probe(std::span<const char> message)
{
	if (!probes_allowed() || message.empty() || message.size() > static_cast<std::size_t>(hb::shared::limits::MsgBufferSize)) return false;
	send_game(message.data(), message.size());
	return true;
}

void bot_session::fail(const std::string& why, bool transient)
{
	if (finished()) return;
	m_failure = why;
	if (transient) hb::logger::warn<hb::log_channel::sessions>("{}: {}", m_account, why);
	else hb::logger::error<hb::log_channel::sessions>("{}: {}", m_account, why);
	if (m_login) m_login->close();
	if (m_game) m_game->close();
	enter_state(state::failed);
}

void bot_session::enter_state(state next)
{
	m_state = next;
	m_state_since_ms = now_ms();
}

std::string bot_session::state_name() const
{
	switch (m_state)
	{
	case state::idle: return "idle";
	case state::logging_in: return "logging in";
	case state::awaiting_init_player: return "waiting for init player";
	case state::awaiting_init_data: return "waiting for init data";
	case state::in_game: return "in game";
	case state::logging_out: return "logging out";
	case state::done: return "done";
	case state::failed: return "failed";
	}
	return "unknown";
}

char bot_session::random_key()
{
	return static_cast<char>(std::uniform_int_distribution<int>(1, 255)(m_random));
}

} // namespace hb::bot_host
