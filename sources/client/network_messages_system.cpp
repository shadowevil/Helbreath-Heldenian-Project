#include "game.h"
#include "chat_manager.h"
#include "client_npc_config.h"
#include "config_sync.h"
#include "fixed_text.h"
#include "login_version.h"
#include "game_timer.h"
#include "event_list_manager.h"
#include "localization.h"
#include "map_names.h"
#include "item/item_instance_data.h"
#include "item_name_formatter.h"
#include "server_text.h"
#include "floating_text_manager.h"
#include "game_mode_manager.h"
#include "audio_manager.h"
#include "weather_manager.h"
#include "teleport_manager.h"

#include "network_message_manager.h"
#include "packet/shared_packets.h"
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <deque>
#include <initializer_list>
#include <optional>
#include <span>
#include <cstdio>
#include <cmath>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>
#include "screen_on_game.h"
#include "agent_journal.h"
#include "dialog_box_ids.h"
#include "net_link.h"
#include "net_messages.h"
#include <cstdlib>
#include "dialog_box_text.h"
#include "dialog_box_item_upgrade.h"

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

void display_shutdown_notice(CGame* game, std::uint8_t mode, std::uint16_t seconds, std::string_view title_key,
	std::optional<std::int64_t> count, std::string_view default_body_key, std::string_view body);

struct map_lock_notice
{
	std::int64_t seconds = 0;
	std::string destination;
	bool has_map_title = false;
	std::uint32_t received_at = 0;
	std::uint64_t generation = 0;
};

constexpr unsigned char map_lock_banner_seconds = 10;
constexpr std::size_t max_pending_notices = 32;

struct localized_notice_caption
{
	std::string key;
	std::vector<std::pair<std::string_view, std::string>> values;
	std::optional<std::uint32_t> banner_time;
	std::uint64_t banner_generation = 0;
	unsigned char banner_seconds = 0;
};

constexpr unsigned char reward_banner_seconds = 5;

struct death_notice
{
	std::string key;
	std::string attacker;
	bool attacker_is_npc;
};

struct crusade_contribution_caption
{
	std::string key;
	std::int32_t contribution;
	std::uint64_t dialog_generation;
};

struct pending_notice_queue
{
	std::deque<std::variant<std::string, localized_notice_caption, death_notice>> entries;
	std::deque<std::string> broadcasts;
	std::optional<map_lock_notice> map_lock;
	std::optional<localized_notice_caption> top_banner;
	std::optional<crusade_contribution_caption> crusade_contribution;
	std::size_t bytes = 0;
	std::size_t packet_count = 0;
	std::size_t combat_count = 0;
};

/// <summary>The current game session's queued notices, used on the main thread.</summary>
static pending_notice_queue& pending_notices()
{
	static pending_notice_queue notices;
	return notices;
}

/// <summary>Keeps valid notice packets in receive order until their caches are ready.</summary>
/// <remarks>The first arrivals keep their place if the wait fills either queue limit.</remarks>
static void queue_notice(std::string_view packet)
{
	constexpr std::size_t max_pending_notice_bytes = 32 * 1024;
	auto& notices = pending_notices();
	if (notices.packet_count >= max_pending_notices || notices.bytes + packet.size() > max_pending_notice_bytes)
	{
		return;
	}
	notices.entries.emplace_back(std::in_place_type<std::string>, packet);
	++notices.packet_count;
	notices.bytes += packet.size();
}

/// <summary>Displays one accepted caption with its original banner lifetime.</summary>
static void display_localized_notice_caption(CGame* game, const localized_notice_caption& caption)
{
	std::vector<hb::client::localization::value_pair> values;
	values.reserve(caption.values.size());
	for (const auto& [name, value] : caption.values)
		values.emplace_back(name, value);
	const auto text = hb::client::expand_placeholders(hb::client::server_text::text(caption.key), values);
	if (caption.banner_time)
		hb::client::set_top_msg(game, text, caption.banner_seconds, caption.banner_time);
	else
		event_list_manager::get().add_event(text, 10);
}

/// <summary>Shows the newest top caption independently of the feed and retains its original lifetime.</summary>
static void show_notice_banner(CGame* game, localized_notice_caption caption, unsigned char seconds)
{
	const auto* screen = game->on_game();
	if (screen == nullptr) return;

	caption.banner_time = GameClock::get_time_ms();
	caption.banner_seconds = seconds;
	auto& pending = pending_notices().top_banner;
	if (hb::client::server_text::has_published_catalog())
	{
		pending.reset();
		display_localized_notice_caption(game, caption);
		return;
	}

	hb::client::set_top_msg(game, {}, seconds, caption.banner_time);
	caption.banner_generation = screen->m_top_msg_generation;
	pending = std::move(caption);
}

/// <summary>Displays a validated, argument-free server key in the independent top overlay.</summary>
static void show_localized_notice_banner(CGame* game, std::string_view key, unsigned char seconds)
{
	localized_notice_caption caption;
	caption.key = key;
	show_notice_banner(game, std::move(caption), seconds);
}

/// <summary>Presents combat banners independently and keeps combat feed captions in notice order.</summary>
void emit_combat_reward_caption(CGame* game, std::string_view key,
	std::initializer_list<hb::client::localization::value_pair> values, bool top_banner)
{
	localized_notice_caption caption;
	caption.key = key;
	for (const auto& [name, value] : values)
		caption.values.emplace_back(name, value);
	if (top_banner)
	{
		show_notice_banner(game, std::move(caption), reward_banner_seconds);
		return;
	}

	auto& notices = pending_notices();
	if (notices.entries.empty() && hb::client::server_text::has_published_catalog())
	{
		display_localized_notice_caption(game, caption);
		return;
	}

	if (notices.combat_count >= max_pending_notices) return;
	notices.entries.emplace_back(std::move(caption));
	++notices.combat_count;
}

/// <summary>Displays a death headline before the paired local control instructions.</summary>
static void display_death_notice(const death_notice& notice)
{
	auto& events = event_list_manager::get();
	if (!notice.key.empty())
	{
		const auto attacker = notice.attacker_is_npc ? hb::client::get_npc_display_name(notice.attacker) : notice.attacker;
		events.add_event(hb::client::server_text::format(notice.key, {{"attacker", attacker}}), 10);
	}
	events.add_event(hb::client::tr("notice.combat.death.restart_instruction"), 10);
	events.add_event(hb::client::tr("notice.combat.death.exit_instruction"), 10);
}

void emit_death_notice(std::string_view key, std::string_view attacker, bool attacker_is_npc)
{
	death_notice notice{std::string(key), std::string(attacker), attacker_is_npc};
	auto& notices = pending_notices();
	if (notices.entries.empty() && (key.empty() || hb::client::server_text::has_published_catalog()))
	{
		display_death_notice(notice);
		return;
	}
	if (notices.combat_count >= max_pending_notices)
	{
		// Keep the controls available even if the feed has reached its pending capacity.
		display_death_notice({});
		return;
	}
	notices.entries.emplace_back(std::move(notice));
	++notices.combat_count;
}

/// <summary>Hydrates the amount row only if its original dialog is still open.</summary>
static void display_crusade_contribution_caption(CGame* game, const crusade_contribution_caption& caption)
{
	const auto* dialog = game->get_dialog_box_manager().get_dialog_as<DialogBox_Text>(DialogBoxId::Text);
	auto* screen = game->on_game();
	if (screen == nullptr || dialog == nullptr || !dialog->is_enabled()
		|| dialog->content_generation() != caption.dialog_generation)
	{
		return;
	}
	screen->m_msg_text_list[8] = hb::client::server_text::format(caption.key,
		{{"experience", std::to_string(caption.contribution)}});
}

void emit_crusade_contribution_caption(CGame* game, std::string_view key, std::int32_t contribution)
{
	const auto* dialog = game->get_dialog_box_manager().get_dialog_as<DialogBox_Text>(DialogBoxId::Text);
	if (dialog == nullptr || !dialog->is_enabled()) return;

	crusade_contribution_caption caption{std::string(key), contribution, dialog->content_generation()};
	auto& pending = pending_notices().crusade_contribution;
	if (hb::client::server_text::has_published_catalog())
	{
		pending.reset();
		display_crusade_contribution_caption(game, caption);
		return;
	}
	pending = std::move(caption);
}

void clear_pending_notices()
{
	clear_pending_ability_captions();
	pending_notices() = {};
}

struct localized_name_key
{
	std::string_view key;
};

using notice_value = std::variant<std::string_view, std::int64_t, std::uint64_t, hb::net::PacketNoticeItemName, localized_name_key>;

struct notice_argument
{
	std::string_view name;
	notice_value value;
};

struct notice_arguments
{
	std::array<notice_argument, notice_wire::max_arguments> entries{};
	bool requires_items = false;
};

/// <summary>Reads a fixed-width value from its length-delimited field.</summary>
template <typename Value>
static bool read_notice_scalar(std::string_view bytes, notice_value& result)
{
	if (bytes.size() != sizeof(Value)) return false;
	Value value{};
	std::memcpy(&value, bytes.data(), sizeof(value));
	result = value;
	return true;
}

/// <summary>Decodes one argument according to its declared wire type.</summary>
static bool read_notice_value(notice_wire::value_type type, std::string_view bytes, notice_value& value)
{
	switch (type)
	{
	case notice_wire::value_type::text:
		if (bytes.size() > notice_wire::max_text_size || bytes.find('\0') != std::string_view::npos) return false;
		value = bytes;
		return true;
	case notice_wire::value_type::integer:
		return read_notice_scalar<std::int64_t>(bytes, value);
	case notice_wire::value_type::unsigned_integer:
		return read_notice_scalar<std::uint64_t>(bytes, value);
	case notice_wire::value_type::item_name:
		return read_notice_scalar<hb::net::PacketNoticeItemName>(bytes, value);
	case notice_wire::value_type::localized_name_key:
		if (!notice_wire::valid_localized_name_key(bytes)) return false;
		value = localized_name_key{bytes};
		return true;
	}
	return false;
}

/// <summary>Reads the exact argument payload and validates names and the reserved count.</summary>
static bool read_notice_arguments(std::string_view payload, std::uint8_t argument_count, bool counted,
	notice_arguments& arguments)
{
	bool has_count = false;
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
		const auto end = arguments.entries.begin() + i;
		if (std::any_of(arguments.entries.begin(), end, [name](const auto& entry) { return entry.name == name; }))
		{
			return false;
		}

		if (name == notice_wire::count_name)
		{
			if (!counted || (header->type != notice_wire::value_type::integer
				&& header->type != notice_wire::value_type::unsigned_integer))
			{
				return false;
			}
			has_count = true;
		}

		if (!read_notice_value(header->type, value, arguments.entries[i].value)) return false;
		arguments.entries[i].name = name;
		arguments.requires_items |= header->type == notice_wire::value_type::item_name;
	}
	return payload.empty() && counted == has_count;
}

/// <summary>Resolves a notice value, using caller-owned storage for numbers and names.</summary>
static std::string_view resolve_notice_value(const notice_value& value, std::string& storage)
{
	if (const auto* text = std::get_if<std::string_view>(&value)) return *text;
	if (const auto* localized = std::get_if<localized_name_key>(&value))
	{
		if (localized->key.starts_with("npc."))
			storage = hb::client::get_npc_display_name(localized->key);
		else
			storage = hb::client::server_text::text(localized->key);
	}
	else if (const auto* signed_number = std::get_if<std::int64_t>(&value))
	{
		storage = std::to_string(*signed_number);
	}
	else if (const auto* unsigned_number = std::get_if<std::uint64_t>(&value))
	{
		storage = std::to_string(*unsigned_number);
	}
	else
	{
		const auto& item = std::get<hb::net::PacketNoticeItemName>(value);
		hb::shared::item::item_instance_data data{};
		data.count = item.count;
		data.custom_made = item.custom_made;
		data.prefix_type = item.prefix_type;
		data.enchant_bonus = item.enchant_bonus;
		storage = item_name_formatter::get().format(item.item_id, data).name;
	}
	return storage;
}

/// <summary>Expands a cached notice template with its resolved arguments.</summary>
static void display_notice(CGame* game, std::string_view key, std::span<const notice_argument> arguments)
{
	namespace server_text = hb::client::server_text;
	std::array<hb::client::localization::value_pair, notice_wire::max_arguments> values{};
	std::array<std::string, notice_wire::max_arguments> storage{};
	const bool scan_npc = key == "notice.magic.scan.npc";
	const bool scan_chat = scan_npc || key == "notice.magic.scan.player";
	std::string plural_key;
	for (std::size_t i = 0; i < arguments.size(); ++i)
	{
		const auto& argument = arguments[i];
		if (scan_npc && argument.name == "npc")
		{
			const auto* npc_id = std::get_if<std::int64_t>(&argument.value);
			if (npc_id == nullptr || *npc_id < 0 || *npc_id >= hb::shared::limits::MaxNpcConfigs) return;
			storage[i] = hb::client::get_npc_config_name_by_id(game, static_cast<short>(*npc_id));
			values[i] = { argument.name, storage[i] };
			continue;
		}
		const std::string_view text = resolve_notice_value(argument.value, storage[i]);
		values[i] = { argument.name, text };
		if (argument.name == notice_wire::count_name)
		{
			plural_key = hb::client::count_key(key, text == "1" ? 1 : 0);
			key = plural_key;
		}
	}

	auto text = hb::client::expand_placeholders(server_text::text(key), std::span(values).first(arguments.size()));
	if (scan_chat)
	{
		// Scan used a 50-byte chat body. Keep the limit without splitting a UTF-8 character.
		constexpr std::size_t scan_body_limit = 50;
		if (text.size() > scan_body_limit)
		{
			std::size_t end = scan_body_limit;
			while (end > 0 && (static_cast<unsigned char>(text[end]) & 0xc0) == 0x80) --end;
			text.resize(end);
		}
		constexpr char server_chat_type = 10;
		hb::client::receive_chat_line(game, 0, server_chat_type, server_text::text("chat.server.scan_sender"), text);
		return;
	}
	event_list_manager::get().add_event(text, 10);
}

/// <summary>Displays operator text through the normal system chat path.</summary>
static void display_broadcast(CGame* game, std::string_view body)
{
	namespace server_text = hb::client::server_text;
	constexpr char server_chat_type = 10;
	const auto text = server_text::format("notice.server.broadcast", {{"text", body}});
	hb::client::receive_chat_line(game, 0, server_chat_type, server_text::text("chat.server.broadcast_sender"), text);
}

/// <summary>Delivers a broadcast as soon as a catalog is published, independently of other notices.</summary>
static void receive_broadcast(CGame* game, std::span<const notice_argument> arguments)
{
	if (arguments.size() != 1 || arguments.front().name != "text") return;
	const auto* body = std::get_if<std::string_view>(&arguments.front().value);
	if (body == nullptr) return;

	if (hb::client::server_text::has_published_catalog())
	{
		display_broadcast(game, *body);
	}
	else
	{
		auto& broadcasts = pending_notices().broadcasts;
		if (broadcasts.size() < max_pending_notices)
			broadcasts.emplace_back(*body);
	}
}

/// <summary>Displays the cached map lock text using the original receipt time.</summary>
static void display_map_lock(CGame* game, const map_lock_notice& notice)
{
	const std::string seconds = std::to_string(notice.seconds);
	const std::string destination = notice.has_map_title
		? hb::client::map_names::get_display_title(notice.destination) : notice.destination;
	const std::string text = hb::client::server_text::format("notice.teleport.map_locked",
		{{"seconds", seconds}, {"destination", destination}});
	hb::client::set_top_msg(game, text, map_lock_banner_seconds, notice.received_at);
}

/// <summary>Updates the map lock banner independently of pending chat and gameplay notices.</summary>
static void receive_map_lock(CGame* game, std::span<const notice_argument> arguments)
{
	auto* screen = game->on_game();
	if (screen == nullptr || arguments.size() != 2) return;
	const auto seconds_arg = std::ranges::find(arguments, std::string_view{"seconds"}, &notice_argument::name);
	const auto dest_arg = std::ranges::find(arguments, std::string_view{"destination"}, &notice_argument::name);
	if (seconds_arg == arguments.end() || dest_arg == arguments.end()) return;

	const auto* seconds = std::get_if<std::int64_t>(&seconds_arg->value);
	if (seconds == nullptr || !std::in_range<std::int16_t>(*seconds)) return;
	map_lock_notice notice;
	notice.seconds = *seconds;
	constexpr std::string_view map_prefix = "map.";
	constexpr std::string_view map_suffix = ".name";
	if (const auto* title = std::get_if<localized_name_key>(&dest_arg->value))
	{
		constexpr std::size_t key_overhead = map_prefix.size() + map_suffix.size();
		if (title->key.size() <= key_overhead || !title->key.starts_with(map_prefix) || !title->key.ends_with(map_suffix)) return;
		const auto map_id = title->key.substr(map_prefix.size(), title->key.size() - key_overhead);
		notice.destination = map_id;
		notice.has_map_title = true;
	}
	else if (const auto* fallback = std::get_if<std::string_view>(&dest_arg->value))
	{
		notice.destination = *fallback;
	}
	else
	{
		return;
	}

	notice.received_at = GameClock::get_time_ms();
	auto& pending = pending_notices().map_lock;
	if (hb::client::server_text::has_published_catalog())
	{
		pending.reset();
		display_map_lock(game, notice);
	}
	else
	{
		hb::client::set_top_msg(game, {}, map_lock_banner_seconds, notice.received_at);
		notice.generation = screen->m_top_msg_generation;
		pending = std::move(notice);
	}

	audio_manager::get().play_game_sound(sound_type::effect, 25, 0, 0);
}

/// <summary>Opens the shutdown dialog immediately, using cache keys and opaque operator text.</summary>
static void receive_shutdown(CGame* game, std::string_view key, std::span<const notice_argument> arguments)
{
	const bool immediate = key == "notice.server.shutdown.now";
	if (arguments.size() != (immediate ? 4u : 5u)) return;

	const auto find = [arguments]<typename Value>(std::string_view name) -> const Value*
	{
		const auto arg = std::ranges::find(arguments, name, &notice_argument::name);
		return arg != arguments.end() ? std::get_if<Value>(&arg->value) : nullptr;
	};
	const auto* mode = find.operator()<std::uint64_t>("mode");
	const auto* seconds = find.operator()<std::uint64_t>("seconds");
	const auto* default_body = find.operator()<std::string_view>("default_body_key");
	const auto* body = find.operator()<std::string_view>("body");
	if (mode == nullptr || *mode != 1 || seconds == nullptr || !std::in_range<std::uint16_t>(*seconds)
		|| default_body == nullptr || *default_body != "notice.server.shutdown.default_body" || body == nullptr)
	{
		return;
	}

	std::optional<std::int64_t> count;
	if (immediate)
	{
		if (*seconds != 0) return;
	}
	else
	{
		const auto* received_count = find.operator()<std::uint64_t>(notice_wire::count_name);
		const bool minutes = key == "notice.server.shutdown.minutes";
		if (received_count == nullptr || *seconds == 0 || minutes != (*seconds >= 120)
			|| *received_count != (minutes ? *seconds / 60 : *seconds))
		{
			return;
		}
		count = static_cast<std::int64_t>(*received_count);
	}

	display_shutdown_notice(game, static_cast<std::uint8_t>(*mode), static_cast<std::uint16_t>(*seconds),
		key, count, *default_body, *body);
}

/// <summary>Validates a notice and returns false if it must wait before display.</summary>
static bool try_display_notice(CGame* game, std::string_view packet, bool is_next)
{
	const auto* header = hb::net::PacketCast<hb::net::PacketNotifyNoticeMsg>(packet.data(), packet.size());
	if (header == nullptr || packet.size() > notice_wire::max_packet_size
		|| header->header.msg_id != MsgId::Notify || header->header.msg_type != Notify::NoticeMsg
		|| header->argument_count > notice_wire::max_arguments || header->flags > notice_wire::counted)
	{
		return true;
	}

	const std::string_view payload = packet.substr(sizeof(*header));
	if (payload.size() < header->key_size) return true;
	const std::string_view key = payload.substr(0, header->key_size);
	if (!notice_wire::valid_key(key)) return true;

	notice_arguments arguments;
	if (!read_notice_arguments(payload.substr(header->key_size), header->argument_count,
		header->flags == notice_wire::counted, arguments))
	{
		return true;
	}

	if (key == "notice.apocalypse.portal_opened" || key == "notice.apocalypse.portal_closed")
	{
		if (header->flags == 0 && header->argument_count == 0)
			show_localized_notice_banner(game, key, 10);
		return true;
	}

	if (key == "notice.server.broadcast")
	{
		if (header->flags == 0)
			receive_broadcast(game, std::span(arguments.entries).first(header->argument_count));
		return true;
	}

	if (key == "notice.server.shutdown.now" || key == "notice.server.shutdown.minutes"
		|| key == "notice.server.shutdown.seconds")
	{
		receive_shutdown(game, key, std::span(arguments.entries).first(header->argument_count));
		return true;
	}

	if (key == "notice.teleport.map_locked")
	{
		if (header->flags == 0)
			receive_map_lock(game, std::span(arguments.entries).first(header->argument_count));
		return true;
	}

	if (key.starts_with("notice.item_upgrade.outcome."))
	{
		using mode = DialogBox_ItemUpgrade::mode;
		static constexpr std::pair<std::string_view, mode> outcomes[] = {
			{"notice.item_upgrade.outcome.failed", mode::failed},
			{"notice.item_upgrade.outcome.ineligible", mode::cannot_upgrade},
			{"notice.item_upgrade.outcome.maximum", mode::max_upgrade},
			{"notice.item_upgrade.outcome.no_points", mode::no_points},
			{"notice.item_upgrade.outcome.success", mode::success},
		};
		if (header->flags != 0) return true;

		auto* dialog = game->get_dialog_box_manager().get_dialog_as<DialogBox_ItemUpgrade>(DialogBoxId::ItemUpgrade);
		if (dialog == nullptr || !dialog->is_enabled()) return true;
		if (key == "notice.item_upgrade.outcome.item_lost")
		{
			if (header->argument_count != 1 || arguments.entries.front().name != "slot") return true;
			const auto* slot = std::get_if<std::int64_t>(&arguments.entries.front().value);
			if (slot != nullptr && *slot >= 0 && *slot == dialog->m_selected_item_index
				&& (dialog->m_mode == mode::failed || dialog->m_mode == mode::item_lost))
			{
				dialog->set_outcome_caption(mode::item_lost, "notice.item_upgrade.outcome.item_lost");
			}
			return true;
		}

		if (header->argument_count != 0) return true;
		for (const auto& [caption_key, caption_mode] : outcomes)
		{
			if (key == caption_key && dialog->m_mode == caption_mode)
			{
				dialog->set_outcome_caption(caption_mode, caption_key);
				break;
			}
		}
		return true;
	}
	if (key == "notice.item_upgrade.available")
	{
		if (header->flags != 0 || header->argument_count != 0) return true;
		if (!hb::client::server_text::has_published_catalog()) return false;
		display_notice(game, key, {});
		return true;
	}

	if (key == "notice.heldenian.battle_started" || key == "notice.heldenian.ended"
		|| key == "notice.heldenian.forced_recall")
	{
		if (header->flags == 0 && header->argument_count == 0)
			show_localized_notice_banner(game, key, 10);
		return true;
	}

	// Keep the level-up headline ahead of the snapshot's following EXP feedback.
	const bool level_up = key == "notice.progression.level_up";
	if (level_up && (header->flags != 0 || header->argument_count != 1 || arguments.entries.front().name != "level"
		|| !std::holds_alternative<std::int64_t>(arguments.entries.front().value)))
	{
		return true;
	}
	const bool show_level_up_now = level_up && hb::client::server_text::has_published_catalog();
	if (!show_level_up_now && (!is_next || !game->m_config_progress.of(ConfigCacheType::Localization).complete
		|| (arguments.requires_items && !game->m_config_progress.of(ConfigCacheType::Items).complete)
		|| (key == "notice.magic.scan.npc" && !game->m_config_progress.of(ConfigCacheType::Npcs).complete)))
	{
		return false;
	}

	display_notice(game, key, std::span(arguments.entries).first(header->argument_count));
	return true;
}

/// <summary>Displays or queues a validated notice in receive order.</summary>
void HandleNoticeMsg(CGame* game, char* data, uint32_t msg_size)
{
	if (data == nullptr) return;
	const std::string_view packet(data, msg_size);
	if (!try_display_notice(game, packet, pending_notices().entries.empty()))
	{
		queue_notice(packet);
	}
}

void flush_pending_notices(CGame* game)
{
	flush_pending_ability_captions();
	auto& notices = pending_notices();
	if (hb::client::server_text::has_published_catalog())
	{
		for (const auto& body : notices.broadcasts)
			display_broadcast(game, body);
		notices.broadcasts.clear();
		if (notices.crusade_contribution)
		{
			display_crusade_contribution_caption(game, *notices.crusade_contribution);
			notices.crusade_contribution.reset();
		}
	}

	if (notices.map_lock && hb::client::server_text::has_published_catalog())
	{
		const auto* screen = game->on_game();
		const auto& notice = *notices.map_lock;
		if (screen != nullptr && screen->m_top_msg_generation == notice.generation
			&& GameClock::get_time_ms() - notice.received_at <= map_lock_banner_seconds * 1000u)
		{
			display_map_lock(game, notice);
		}
		notices.map_lock.reset();
	}

	if (notices.top_banner && hb::client::server_text::has_published_catalog())
	{
		const auto* screen = game->on_game();
		const auto& caption = *notices.top_banner;
		if (screen != nullptr && screen->m_top_msg_generation == caption.banner_generation
			&& GameClock::get_time_ms() - *caption.banner_time <= caption.banner_seconds * 1000u)
		{
			display_localized_notice_caption(game, caption);
		}
		notices.top_banner.reset();
	}

	while (!notices.entries.empty())
	{
		const auto& entry = notices.entries.front();
		if (const auto* packet = std::get_if<std::string>(&entry))
		{
			if (!try_display_notice(game, *packet, true)) break;
			notices.bytes -= packet->size();
			--notices.packet_count;
		}
		else if (const auto* caption = std::get_if<localized_notice_caption>(&entry))
		{
			if (!hb::client::server_text::has_published_catalog()) break;
			display_localized_notice_caption(game, *caption);
			--notices.combat_count;
		}
		else
		{
			const auto& death = std::get<death_notice>(entry);
			if (!death.key.empty() && !hb::client::server_text::has_published_catalog()) break;
			display_death_notice(death);
			--notices.combat_count;
		}
		notices.entries.pop_front();
	}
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
	event_list_manager::get().add_event(hb::client::tr("ui.news.help_shortcut"), 10);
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
