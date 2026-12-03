#pragma once

#include <concepts>
#include <cstdint>
#include <initializer_list>
#include <optional>
#include <string_view>
#include <variant>

#include "packet/packet_notify.h"

class CGame;
class CItem;

namespace hb::server::notify_sender
{

/// <summary>References a display name in the recipient's server localization cache.</summary>
struct localized_name_key
{
	std::string_view key;
};

/// <summary>A named value for a cached server template.</summary>
struct notice_value
{
	std::string_view name;
	std::variant<std::string_view, std::int64_t, std::uint64_t, hb::net::PacketNoticeItemName, localized_name_key> value;

	notice_value(std::string_view name, std::string_view text) : name(name), value(text) {}
	notice_value(std::string_view name, hb::net::PacketNoticeItemName item) : name(name), value(item) {}
	notice_value(std::string_view name, localized_name_key display_name) : name(name), value(display_name) {}

	template <std::signed_integral Number>
	notice_value(std::string_view name, Number number) : name(name), value(static_cast<std::int64_t>(number)) {}

	template <std::unsigned_integral Number>
	notice_value(std::string_view name, Number number) : name(name), value(static_cast<std::uint64_t>(number)) {}
};

/// <summary>Snapshots the instance fields that affect a displayed item name.</summary>
/// <remarks>Pass an explicit count when the reference describes a portion of the item stack.</remarks>
hb::net::PacketNoticeItemName item_name(const CItem& item, std::optional<std::uint64_t> count = std::nullopt);

/// <summary>References the cached base name of an item.</summary>
hb::net::PacketNoticeItemName base_item_name(std::int16_t item_id);

/// <summary>References the cached name with its made-with bonus.</summary>
hb::net::PacketNoticeItemName made_item_name(std::int16_t item_id, int made_plus);

/// <summary>Sends a notice key and its named values to a client that has received its login cache.</summary>
/// <remarks>Text and key values are copied into the packet during the call.</remarks>
void send_notice(CGame& game, int client_h, std::string_view key, std::initializer_list<notice_value> values = {});

/// <summary>Sends a notice whose cached .one or .other template is selected using count.</summary>
/// <remarks>The sender supplies the reserved {count} value separately from the other arguments.</remarks>
void send_counted_notice(CGame& game, int client_h, std::string_view key, std::int64_t count,
	std::initializer_list<notice_value> values = {});
void send_counted_notice(CGame& game, int client_h, std::string_view key, std::uint64_t count,
	std::initializer_list<notice_value> values = {});

/// <summary>Sends operator text to a bound client, including while its login cache is pending.</summary>
void send_server_broadcast(CGame& game, int client_h, std::string_view body);

/// <summary>Sends a shutdown title key, typed timing and opaque operator body to a bound client.</summary>
void send_shutdown_notice(CGame& game, int client_h, std::uint16_t seconds, std::string_view body);

/// <summary>Sends a bound client the lock time and cached title of its locked map.</summary>
void send_map_locked(CGame& game, int client_h);

/// <summary>Sends readiness and its cached caption identity at the current ability timer tick.</summary>
void send_special_ability_ready(CGame& game, int client_h);

/// <summary>Sends the forced recall warning during init data, after the localization cache is enqueued.</summary>
void send_initial_force_recall(CGame& game, int client_h, int ticks_left);

/// <summary>Sends Notify::ItemAttributeChange (PacketNotifyItemAttributes) with the item's attributes and special effect values.</summary>
/// <tags>item attributes, enchantment, item upgrade</tags>
/// <remarks>enchant_before is the enchant bonus before an upgrade attempt: a changed bonus is item_upgrade_result::success, an unchanged one failed (the diff the client once made); -1 is a plain update.</remarks>
void send_item_attribute_change(CGame& game, int client_h, int item_index, CItem* item, int enchant_before = -1);
/// <summary>The same message with the outcome given, for a change the enchant bonus does not show.</summary>
/// <tags>item attributes, item upgrade, purity</tags>
void send_item_attribute_result(CGame& game, int client_h, int item_index, CItem* item, uint8_t upgrade_result);

/// <summary>Sends Notify::GizoneItemChange for one inventory item, in its own packet layout.</summary>
/// <tags>gizon, item upgrade, majestic</tags>
void send_gizon_item_change(CGame& game, int client_h, int item_index, CItem* item);

/// <summary>Sends an exchange notify of the given type to to_h, describing one item and amount from from_h.</summary>
/// <tags>exchange, trade</tags>
/// <remarks>side is exchange_side::mine for the offerer's own window (item_index is its slot), theirs for the partner's (the slot is not sent).</remarks>
void send_exchange_item_notify(CGame& game, int from_h, int to_h, uint16_t msg_type, uint8_t side, int item_index, CItem* item, int amount, uint32_t offer_revision);

/// <summary>Crusade (PacketNotifyCrusadeState): the crusade begins, the player's duty changes, or it ends (active 0).</summary>
/// <tags>crusade, notify</tags>
void send_crusade_state(CGame& game, int to_h, bool active, int duty);

/// <summary>CrusadeResult: the crusade ended; winner_side 0 = no winner.</summary>
/// <tags>crusade, notify</tags>
void send_crusade_result(CGame& game, int to_h, int winner_side);

/// <summary>CrusadeContribution: the player's contribution result screen; 0 when the crusade played in ended with no reward.</summary>
/// <tags>crusade, contribution, notify</tags>
void send_crusade_contribution(CGame& game, int to_h, int contribution);

/// <summary>Sends the death state with an opaque player name or an NPC's spawn-time display key.</summary>
void send_killed(CGame& game, int client_h, std::string_view player_name, std::string_view npc_name_key);

/// <summary>Sends the player-state notifies (hit points, stats, experience, skills, modes) of send_notify_msg: one packet by msg_type, returning the socket result.</summary>
/// <tags>notify, packet</tags>
int send_stats_notify(CGame& game, int from_h, int to_h, uint16_t msg_type, uint32_t v1, uint64_t v2, uint32_t v3, const char* string, uint32_t v4, uint32_t v5, uint32_t v6, uint32_t v7, uint32_t v8, uint32_t v9, const char* string2);

/// <summary>Sends the item, trade, crafting and slate notifies of send_notify_msg: one packet by msg_type, returning the socket result.</summary>
/// <tags>notify, packet</tags>
int send_items_notify(CGame& game, int from_h, int to_h, uint16_t msg_type, uint32_t v1, uint64_t v2, uint32_t v3, const char* string, uint32_t v4, uint32_t v5, uint32_t v6, uint32_t v7, uint32_t v8, uint32_t v9, const char* string2);

/// <summary>Sends the world, war, event and map notifies of send_notify_msg: one packet by msg_type, returning the socket result.</summary>
/// <tags>notify, packet</tags>
int send_world_notify(CGame& game, int from_h, int to_h, uint16_t msg_type, uint32_t v1, uint64_t v2, uint32_t v3, const char* string, uint32_t v4, uint32_t v5, uint32_t v6, uint32_t v7, uint32_t v8, uint32_t v9, const char* string2);

/// <summary>Sends the party, quest, chat and NPC-talk notifies of send_notify_msg: one packet by msg_type, returning the socket result.</summary>
/// <tags>notify, packet</tags>
int send_social_notify(CGame& game, int from_h, int to_h, uint16_t msg_type, uint32_t v1, uint64_t v2, uint32_t v3, const char* string, uint32_t v4, uint32_t v5, uint32_t v6, uint32_t v7, uint32_t v8, uint32_t v9, const char* string2);

} // namespace hb::server::notify_sender
