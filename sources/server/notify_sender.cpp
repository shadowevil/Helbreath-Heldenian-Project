#include "notify_sender.h"

#include <cstring>
#include "game.h"
#include "item.h"
#include "item/item_instance_data.h"
#include "item_manager.h"
#include "entity/owner_type.h"
#include "packet/shared_packets.h"
#include "time_utils.h"
#include "wire_text.h"
#include "db/text_copy.h"
#include <algorithm>
#include <array>
#include <limits>
#include <optional>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <utility>

using namespace hb::shared::net;
using namespace hb::server::net;
using namespace hb::server::config;

namespace hb::server::notify_sender
{

using hb::server::db::copy_text;
namespace notice_wire = hb::net::notice_wire;

hb::net::PacketNoticeItemName item_name(const CItem& item, std::optional<std::uint64_t> count)
{
	const auto& data = item.to_instance_data();
	return { item.m_id_num, count.value_or(data.count), data.custom_made, data.prefix_type, data.enchant_bonus };
}

hb::net::PacketNoticeItemName base_item_name(std::int16_t item_id)
{
	return { item_id, 1, 0, 0, 0 };
}

hb::net::PacketNoticeItemName made_item_name(std::int16_t item_id, int made_plus)
{
	hb::shared::item::item_instance_data data;
	data.set_made_plus(made_plus);
	auto name = base_item_name(item_id);
	name.enchant_bonus = data.enchant_bonus;
	return name;
}

/// <summary>Appends one length-delimited notice argument within the shared wire limits.</summary>
static bool append_notice_argument(hb::net::PacketWriter& writer, const notice_value& argument)
{
	if (!notice_wire::valid_name(argument.name)) return false;

	hb::net::PacketNoticeArgument header{};
	header.name_size = static_cast<std::uint8_t>(argument.name.size());
	const void* value_data;
	if (const auto* text = std::get_if<std::string_view>(&argument.value))
	{
		if (text->size() > notice_wire::max_text_size || text->find('\0') != std::string_view::npos) return false;
		header.type = notice_wire::value_type::text;
		header.value_size = static_cast<std::uint16_t>(text->size());
		value_data = text->data();
	}
	else if (const auto* signed_number = std::get_if<std::int64_t>(&argument.value))
	{
		header.type = notice_wire::value_type::integer;
		header.value_size = sizeof(*signed_number);
		value_data = signed_number;
	}
	else if (const auto* unsigned_number = std::get_if<std::uint64_t>(&argument.value))
	{
		header.type = notice_wire::value_type::unsigned_integer;
		header.value_size = sizeof(*unsigned_number);
		value_data = unsigned_number;
	}
	else if (const auto* display_name = std::get_if<localized_name_key>(&argument.value))
	{
		if (!notice_wire::valid_localized_name_key(display_name->key)) return false;
		header.type = notice_wire::value_type::localized_name_key;
		header.value_size = static_cast<std::uint16_t>(display_name->key.size());
		value_data = display_name->key.data();
	}
	else
	{
		const auto& item = std::get<hb::net::PacketNoticeItemName>(argument.value);
		header.type = notice_wire::value_type::item_name;
		header.value_size = sizeof(item);
		value_data = &item;
	}

	if (writer.size() + sizeof(header) + header.name_size + header.value_size > notice_wire::max_packet_size)
	{
		return false;
	}

	writer.AppendBytes(&header, sizeof(header));
	writer.AppendBytes(argument.name.data(), argument.name.size());
	writer.AppendBytes(value_data, header.value_size);
	return true;
}

/// <summary>Encodes and sends a notice after the recipient's localization cache has been enqueued.</summary>
static int send_notice_packet(CGame& game, int client_h, std::string_view key,
	std::initializer_list<notice_value> values, std::optional<notice_value> count, bool requires_init_data_sent = true)
{
	if (client_h < 0 || client_h >= MaxClients) return 0;
	const CClient* client = game.m_client_list[client_h];
	if (client == nullptr || client->m_socket == nullptr
		|| (requires_init_data_sent && !client->m_is_init_data_sent)) return 0;

	const std::size_t argument_count = values.size() + (count.has_value() ? 1 : 0);
	if (!notice_wire::valid_key(key) || argument_count > notice_wire::max_arguments) return 0;

	hb::net::PacketNotifyNoticeMsg header{};
	header.header.msg_id = MsgId::Notify;
	header.header.msg_type = Notify::NoticeMsg;
	header.key_size = static_cast<std::uint16_t>(key.size());
	header.argument_count = static_cast<std::uint8_t>(argument_count);
	header.flags = count.has_value() ? notice_wire::counted : 0;

	hb::net::PacketWriter writer;
	writer.AppendBytes(&header, sizeof(header));
	writer.AppendBytes(key.data(), key.size());
	if (count && !append_notice_argument(writer, *count)) return 0;
	for (auto argument = values.begin(); argument != values.end(); ++argument)
	{
		const bool duplicate = std::any_of(values.begin(), argument,
			[argument](const notice_value& earlier) { return earlier.name == argument->name; });
		if (duplicate || argument->name == notice_wire::count_name || !append_notice_argument(writer, *argument))
		{
			return 0;
		}
	}

	return client->m_socket->send_msg(writer.Data(), writer.size());
}

void send_notice(CGame& game, int client_h, std::string_view key, std::initializer_list<notice_value> values)
{
	send_notice_packet(game, client_h, key, values, std::nullopt);
}

void send_counted_notice(CGame& game, int client_h, std::string_view key, std::int64_t count,
	std::initializer_list<notice_value> values)
{
	send_notice_packet(game, client_h, key, values, notice_value{ notice_wire::count_name, count });
}

void send_counted_notice(CGame& game, int client_h, std::string_view key, std::uint64_t count,
	std::initializer_list<notice_value> values)
{
	send_notice_packet(game, client_h, key, values, notice_value{ notice_wire::count_name, count });
}

/// <summary>Returns the client after its character bind has completed.</summary>
static const CClient* bound_notice_client(const CGame& game, int client_h)
{
	if (client_h < 1 || client_h >= MaxClients) return nullptr;
	const CClient* client = game.m_client_list[client_h];
	return client != nullptr && client->m_is_init_complete ? client : nullptr;
}

void send_server_broadcast(CGame& game, int client_h, std::string_view body)
{
	if (bound_notice_client(game, client_h) == nullptr) return;
	constexpr bool requires_init_data_sent = false;
	send_notice_packet(game, client_h, "notice.server.broadcast", {{"text", body}}, std::nullopt, requires_init_data_sent);
}

void send_shutdown_notice(CGame& game, int client_h, std::uint16_t seconds, std::string_view body)
{
	if (bound_notice_client(game, client_h) == nullptr) return;

	constexpr std::uint64_t shutdown_mode = 1;
	constexpr std::string_view default_body_key = "notice.server.shutdown.default_body";
	const std::initializer_list<notice_value> values{
		{"mode", shutdown_mode}, {"seconds", static_cast<std::uint64_t>(seconds)},
		{"default_body_key", default_body_key}, {"body", body}
	};
	constexpr bool requires_init_data_sent = false;
	if (seconds == 0)
	{
		send_notice_packet(game, client_h, "notice.server.shutdown.now", values, std::nullopt, requires_init_data_sent);
	}
	else if (seconds >= 120)
	{
		send_notice_packet(game, client_h, "notice.server.shutdown.minutes", values,
			notice_value{notice_wire::count_name, static_cast<std::uint64_t>(seconds / 60)}, requires_init_data_sent);
	}
	else
	{
		send_notice_packet(game, client_h, "notice.server.shutdown.seconds", values,
			notice_value{notice_wire::count_name, static_cast<std::uint64_t>(seconds)}, requires_init_data_sent);
	}
}

void send_map_locked(CGame& game, int client_h)
{
	const CClient* client = bound_notice_client(game, client_h);
	if (client == nullptr) return;

	const auto seconds = static_cast<std::int16_t>(client->m_locked_map_time);
	const std::string_view map_id = wire_text(client->m_locked_map_name).substr(0, hb::shared::limits::MapNameLen - 1);
	std::string title_key;
	if (!map_id.empty())
	{
		title_key = "map.";
		for (const char character : map_id)
			title_key += character >= 'A' && character <= 'Z' ? static_cast<char>(character + ('a' - 'A')) : character;
		title_key += ".name";
	}

	const notice_value destination = notice_wire::valid_localized_name_key(title_key)
		? notice_value{"destination", localized_name_key{title_key}}
		: notice_value{"destination", std::string_view{title_key}};

	// A server-driven move can reach this path after bind but before the initial cache is sent.
	constexpr bool requires_init_data_sent = false;
	send_notice_packet(game, client_h, "notice.teleport.map_locked", {{"seconds", seconds}, destination},
		std::nullopt, requires_init_data_sent);
}

struct ability_caption_keys
{
	std::string_view primary;
	std::string_view detail;
	std::int16_t display_amount = 0;
};

struct ability_status_caption_keys
{
	std::string_view use;
	std::string_view equipped;
	std::string_view expired_minutes;
	std::string_view released;
	std::string_view ready;
	std::string_view expired_seconds;
	std::string_view incantation_minutes;
	std::string_view incantation_seconds;
	std::string_view no_details;
};

constexpr ability_status_caption_keys ability_status_keys
{
	"notice.ability.use",
	"notice.ability.ready",
	"notice.ability.expired_minutes",
	"notice.ability.released",
	"notice.ability.cooldown_finished",
	"notice.ability.expired_seconds",
	"notice.ability.activation.incantation_minutes",
	"notice.ability.activation.incantation_seconds",
	"notice.ability.activation.no_details"
};

struct ability_detail_keys
{
	std::int16_t ability;
	std::string_view activation;
	std::string_view equip_minutes;
	std::string_view equip_seconds;
};

constexpr std::array<ability_detail_keys, 8> ability_type_keys = {{
	{1, "notice.ability.activation.halve_enemy_hp", "notice.ability.equip.halve_enemy_hp.cooldown_minutes", "notice.ability.equip.halve_enemy_hp.cooldown_seconds"},
	{2, "notice.ability.activation.freeze_enemy", "notice.ability.equip.freeze_enemy.cooldown_minutes", "notice.ability.equip.freeze_enemy.cooldown_seconds"},
	{3, "notice.ability.activation.paralyze_enemy", "notice.ability.equip.paralyze_enemy.cooldown_minutes", "notice.ability.equip.paralyze_enemy.cooldown_seconds"},
	{4, "notice.ability.activation.instant_kill", "notice.ability.equip.instant_kill.cooldown_minutes", "notice.ability.equip.instant_kill.cooldown_seconds"},
	{5, "notice.ability.activation.steal_enemy_hp", "notice.ability.equip.steal_enemy_hp.cooldown_minutes", "notice.ability.equip.steal_enemy_hp.cooldown_seconds"},
	{50, "notice.ability.activation.exhaust_enemy_weapon", "notice.ability.equip.exhaust_enemy_weapon.cooldown_minutes", "notice.ability.equip.exhaust_enemy_weapon.cooldown_seconds"},
	{51, "notice.ability.activation.block_physical_attacks", "notice.ability.equip.block_physical_attacks.cooldown_minutes", "notice.ability.equip.block_physical_attacks.cooldown_seconds"},
	{52, "notice.ability.activation.untouchable", "notice.ability.equip.untouchable.cooldown_minutes", "notice.ability.equip.untouchable.cooldown_seconds"}
}};

/// <summary>Selects the exact server captions and duration for an ability update.</summary>
static ability_caption_keys select_ability_captions(hb::net::special_ability_status::type status,
	std::int16_t ability, std::int16_t seconds)
{
	namespace ability_status = hb::net::special_ability_status;
	const auto entry = std::ranges::find(ability_type_keys, ability, &ability_detail_keys::ability);
	const bool known_ability = entry != std::ranges::end(ability_type_keys);
	const auto minutes = static_cast<std::int16_t>(seconds / 60);
	switch (status)
	{
	case ability_status::activated:
		if (known_ability)
			return {ability_status_keys.use, entry->activation, seconds};
		if (ability == 55)
			return seconds > 90 ? ability_caption_keys{ability_status_keys.use, ability_status_keys.incantation_minutes, minutes}
				: ability_caption_keys{ability_status_keys.use, ability_status_keys.incantation_seconds, seconds};
		return {ability_status_keys.use, ability_status_keys.no_details};
	case ability_status::equipped:
		if (!known_ability) return {ability_status_keys.equipped, {}};
		return seconds >= 60 ? ability_caption_keys{ability_status_keys.equipped, entry->equip_minutes, minutes}
			: ability_caption_keys{ability_status_keys.equipped, entry->equip_seconds, seconds};
	case ability_status::expired:
		return seconds > 90 ? ability_caption_keys{ability_status_keys.expired_minutes, {}, minutes}
			: ability_caption_keys{ability_status_keys.expired_seconds, {}, seconds};
	case ability_status::released:
		return {ability_status_keys.released, {}};
	case ability_status::angel:
		return {};
	case ability_status::ready:
		return {ability_status_keys.ready, {}};
	}
	return {};
}

/// <summary>Sends ability state and cached caption identities to a bound character in one packet.</summary>
static int send_ability_status(CGame& game, int client_h, hb::net::special_ability_status::type status,
	std::int16_t ability, std::int16_t seconds)
{
	namespace ability_status = hb::net::special_ability_status;
	const CClient* client = bound_notice_client(game, client_h);
	if (client == nullptr || client->m_socket == nullptr) return 0;
	if (status < ability_status::activated || status > ability_status::ready) return 0;
	if (status == ability_status::expired && seconds == 0)
		seconds = SpecialAbilityTimeSec;

	const auto captions = select_ability_captions(status, ability, seconds);
	if ((!captions.primary.empty() && !notice_wire::valid_key(captions.primary))
		|| (!captions.detail.empty() && !notice_wire::valid_key(captions.detail))) return 0;

	hb::net::PacketNotifySpecialAbilityStatus packet{};
	packet.header.msg_id = MsgId::Notify;
	packet.header.msg_type = Notify::SpecialAbilityStatus;
	packet.status_type = status;
	packet.ability_type = ability;
	packet.seconds_left = seconds;
	packet.display_amount = captions.display_amount;
	packet.primary_key_size = static_cast<std::uint8_t>(captions.primary.size());
	packet.detail_key_size = static_cast<std::uint8_t>(captions.detail.size());

	hb::net::PacketWriter writer;
	writer.AppendBytes(&packet, sizeof(packet));
	writer.AppendBytes(captions.primary.data(), captions.primary.size());
	writer.AppendBytes(captions.detail.data(), captions.detail.size());
	return client->m_socket->send_msg(writer.Data(), writer.size());
}

constexpr std::array<std::string_view, 4> enemy_reward_keys{{
	"notice.combat.enemy_killed",
	"notice.combat.enemy_kill_count_decreased",
	"notice.combat.enemy_kill_count_increased",
	"notice.combat.enemy_war_contribution",
}};

constexpr std::array<std::string_view, 3> criminal_capture_keys{{
	"notice.combat.criminal_captured",
	"notice.combat.capture_exp_gained",
	"notice.combat.capture_prize_gold",
}};

constexpr std::array<std::string_view, 2> pk_penalty_keys{{
	"notice.combat.pk_penalty",
	"notice.combat.pk_exp_lost",
}};

/// <summary>Sends the gameplay snapshot with its bounded presentation keys on the same wire frame.</summary>
template <typename Packet, std::size_t N>
static int send_reward_snapshot(CClient& client, Packet& packet, const std::array<std::string_view, N>& keys)
{
	static_assert(N == sizeof(packet.caption_key_sizes));
	for (std::size_t i = 0; i < keys.size(); ++i)
	{
		if (!notice_wire::valid_key(keys[i])) return 0;
		packet.caption_key_sizes[i] = static_cast<std::uint8_t>(keys[i].size());
	}
	hb::net::PacketWriter writer;
	writer.AppendBytes(&packet, sizeof(packet));
	for (const auto key : keys)
		writer.AppendBytes(key.data(), key.size());
	return client.m_socket->send_msg(writer.Data(), writer.size());
}

void send_special_ability_ready(CGame& game, int client_h)
{
	send_ability_status(game, client_h, hb::net::special_ability_status::ready, 0, 0);
}


void send_initial_force_recall(CGame& game, int client_h, int ticks_left)
{
	constexpr int ticks_per_minute = 20;
	// Preserve the signed timer value the old countdown packet displayed.
	const int minutes_left = static_cast<std::int16_t>(ticks_left) / ticks_per_minute;
	constexpr bool requires_init_data_sent = false;
	if (minutes_left > 0)
	{
		send_notice_packet(game, client_h, "notice.recall.countdown", {},
			notice_value{notice_wire::count_name, minutes_left}, requires_init_data_sent);
	}
	else
	{
		send_notice_packet(game, client_h, "notice.recall.imminent", {}, std::nullopt, requires_init_data_sent);
	}
}

constexpr std::array<std::pair<int, std::string_view>, 25> npc_talk_keys{{
	{ 1, "quest.talk.monster_hunt" },
	{ 7, "quest.talk.scout" },
	{ hb::shared::owner::Slime, "quest.talk.rear_invasion" },
	{ 101, "quest.talk.unfinished" },
	{ 102, "quest.talk.foreign_citizen" },
	{ 103, "quest.talk.criminal" },
	{ 104, "quest.talk.none_available" },

	{ 131, "npc.guildhall_officer.talk" },
	{ 132, "npc.shop_keeper.talk" },
	{ 133, "npc.blacksmith.talk" },
	{ 134, "npc.cityhall_officer.talk" },
	{ 135, "npc.warehouse_keeper.talk" },
	{ 136, "npc.sorcerer.talk" },
	{ 130 + hb::shared::owner::Guard, "npc.guard.talk" },
	{ 130 + hb::shared::owner::Unicorn, "npc.unicorn.talk" },
	{ 130 + hb::shared::owner::McGaffin, "npc.mcgaffin.talk" },
	{ 130 + hb::shared::owner::Perry, "npc.perry.talk" },
	{ 130 + hb::shared::owner::Devlin, "npc.devlin.talk" },
	{ 200, "npc.guard.talk_aresden_to_citizen" },
	{ 201, "npc.guard.talk_elvine_to_aresden" },
	{ 202, "npc.guard.talk_aresden_to_elvine" },
	{ 203, "npc.guard.talk_elvine_to_citizen" },
	{ 204, "npc.guard.talk_aresden_to_traveller" },
	{ 205, "npc.guard.talk_elvine_to_traveller" },
	{ 206, "npc.guard.talk_default_to_traveller" },
}};

/// <summary>Selects the cached text for an NPC greeting or quest response.</summary>
static std::string npc_talk_key(int talk_code)
{
	const auto found = std::ranges::find(npc_talk_keys, talk_code, &std::pair<int, std::string_view>::first);
	if (found != npc_talk_keys.end())
		return std::string(found->second);
	return "npc_talk." + std::to_string(talk_code);
}

/// <summary>Writes a notify's text argument into a packet field: the text up to its terminator, always terminated, the rest zero; nullptr writes an empty field.</summary>
/// <tags>notify, text, wire field, security</tags>
/// <remarks>The argument is a terminated string in a buffer of any size, often narrower than the field. The bytes are read one by one, so nothing past its terminator is read or sent (HH-0439).</remarks>
template <std::size_t N>
static void write_notify_text(char (&field)[N], const char* text)
{
	std::size_t size = 0;
	if (text != nullptr)
	{
		while ((size < N - 1) && (text[size] != '\0'))
			++size;
	}
	copy_text(field, std::string_view(text, size));
}

void send_item_attribute_change(CGame& game, int client_h, int item_index, CItem* item, int enchant_before)
{
	uint8_t upgrade_result = item_upgrade_result::none;
	if (enchant_before >= 0) {
		upgrade_result = (item->m_instance.stone_level() != enchant_before) ? item_upgrade_result::success
			: item_upgrade_result::failed;
	}
	send_item_attribute_result(game, client_h, item_index, item, upgrade_result);
}

void send_item_attribute_result(CGame& game, int client_h, int item_index, CItem* item, uint8_t upgrade_result)
{
	if (game.m_client_list[client_h] == nullptr) return;

	hb::net::PacketNotifyItemAttributes pkt{};
	pkt.header.msg_id = MsgId::Notify;
	pkt.header.msg_type = Notify::ItemAttributeChange;
	pkt.item_index = static_cast<int16_t>(item_index);
	pkt.upgrade_result = upgrade_result;
	item->copy_attributes_to(pkt);
	pkt.special_effect_value1 = item->m_instance.special_effect_value1;
	pkt.special_effect_value2 = item->m_instance.special_effect_value2;
	game.m_client_list[client_h]->m_socket->send_msg(reinterpret_cast<char*>(&pkt), sizeof(pkt));
	if (upgrade_result == item_upgrade_result::success)
		send_notice(game, client_h, "notice.item_upgrade.outcome.success", {});
	else if (upgrade_result == item_upgrade_result::failed)
		send_notice(game, client_h, "notice.item_upgrade.outcome.failed", {});
}

void send_gizon_item_change(CGame& game, int client_h, int item_index, CItem* item)
{
	if (game.m_client_list[client_h] == nullptr) return;

	hb::net::PacketNotifyGizonItemChange pkt{};
	pkt.header.msg_id = MsgId::Notify;
	pkt.header.msg_type = Notify::GizoneItemChange;
	pkt.item_index = static_cast<int16_t>(item_index);
	pkt.item_type = item->m_item_type;
	pkt.cur_durability = item->m_instance.cur_durability;
	pkt.item_color = item->m_instance.item_color;
	pkt.spec_value2 = static_cast<uint8_t>(item->m_instance.special_effect_value2);
	item->copy_attributes_to(pkt);
	pkt.item_id = item->m_id_num;
	game.m_client_list[client_h]->m_socket->send_msg(reinterpret_cast<char*>(&pkt), sizeof(pkt));
	send_notice(game, client_h, "notice.item_upgrade.outcome.success", {});
}

void send_exchange_item_notify(CGame& game, int from_h, int to_h, uint16_t msg_type, uint8_t side, int item_index, CItem* item, int amount, uint32_t offer_revision)
{
	if (game.m_client_list[to_h] == nullptr) return;

	hb::net::PacketNotifyExchangeOffer pkt{};
	pkt.header.msg_id = MsgId::Notify;
	pkt.header.msg_type = msg_type;
	pkt.side = side;
	pkt.item_index = (side == exchange_side::mine) ? static_cast<uint8_t>(item_index) : 0xFF;
	pkt.amount = static_cast<int32_t>(amount);
	copy_text(pkt.owner_name, wire_text(game.m_client_list[from_h]->m_char_name));
	pkt.item = ItemManager::item_instance_of(*item);
	pkt.offer_revision = offer_revision;
	game.m_client_list[to_h]->m_socket->send_msg(reinterpret_cast<char*>(&pkt), sizeof(pkt));
}

void send_crusade_state(CGame& game, int to_h, bool active, int duty)
{
	if (game.m_client_list[to_h] == nullptr) return;
	hb::net::PacketNotifyCrusadeState pkt{};
	pkt.header.msg_id = MsgId::Notify;
	pkt.header.msg_type = Notify::Crusade;
	pkt.active = active ? 1 : 0;
	pkt.duty = static_cast<uint8_t>(duty);
	game.m_client_list[to_h]->m_socket->send_msg(reinterpret_cast<char*>(&pkt), sizeof(pkt));
}

void send_crusade_result(CGame& game, int to_h, int winner_side)
{
	if (game.m_client_list[to_h] == nullptr) return;
	hb::net::PacketNotifyCrusadeResult pkt{};
	pkt.header.msg_id = MsgId::Notify;
	pkt.header.msg_type = Notify::CrusadeResult;
	pkt.winner_side = static_cast<uint8_t>(winner_side);
	game.m_client_list[to_h]->m_socket->send_msg(reinterpret_cast<char*>(&pkt), sizeof(pkt));
}

/// <summary>Sends a gameplay snapshot with a bounded optional localization key in the same frame.</summary>
template <typename Packet>
static void send_optional_caption_snapshot(const CClient& client, Packet& packet, std::string_view caption_key)
{
	if (!caption_key.empty() && !notice_wire::valid_key(caption_key)) return;
	packet.caption_key_size = static_cast<std::uint8_t>(caption_key.size());
	hb::net::PacketWriter writer;
	writer.AppendBytes(&packet, sizeof(packet));
	writer.AppendBytes(caption_key.data(), caption_key.size());
	client.m_socket->send_msg(writer.Data(), writer.size());
}

void send_crusade_contribution(CGame& game, int to_h, int contribution)
{
	const CClient* client = game.m_client_list[to_h];
	if (client == nullptr) return;
	hb::net::PacketNotifyCrusadeContribution pkt{};
	pkt.header.msg_id = MsgId::Notify;
	pkt.header.msg_type = Notify::CrusadeContribution;
	pkt.contribution = static_cast<std::int32_t>(contribution);
	const std::string_view caption_key = contribution > 0 ? "crusade.contribution_result.experience_amount" : "";
	send_optional_caption_snapshot(*client, pkt, caption_key);
}

void send_killed(CGame& game, int client_h, std::string_view player_name, std::string_view npc_name_key)
{
	const CClient* client = game.m_client_list[client_h];
	if (client == nullptr) return;

	hb::net::PacketNotifyKilled pkt{};
	pkt.header.msg_id = MsgId::Notify;
	pkt.header.msg_type = Notify::Killed;
	if (npc_name_key.starts_with("npc.") && notice_wire::valid_localized_name_key(npc_name_key))
	{
		pkt.npc_name_key_size = static_cast<std::uint8_t>(npc_name_key.size());
		std::copy(npc_name_key.begin(), npc_name_key.end(), pkt.npc_name_key);
	}
	else
	{
		copy_text(pkt.player_name, player_name);
	}
	const bool has_attacker = pkt.npc_name_key_size != 0 || pkt.player_name[0] != '\0';
	const std::string_view caption_key = has_attacker ? "notice.combat.death.by_attacker" : "";
	send_optional_caption_snapshot(*client, pkt, caption_key);
}

using namespace hb::shared::action;
using namespace hb::shared::direction;
using namespace hb::shared::item;

int send_stats_notify(CGame& game, int from_h, int to_h, uint16_t msg_type, uint32_t v1, uint64_t v2, uint32_t v3, const char* string, uint32_t v4, uint32_t v5, uint32_t v6, uint32_t v7, uint32_t v8, uint32_t v9, const char* string2)
{
	int ret = 0;

	switch (msg_type) {
	case Notify::LevelUpPoints:
	{
		hb::net::PacketNotifyLevelUpPoints pkt{};
		pkt.header.msg_id = MsgId::Notify;
		pkt.header.msg_type = msg_type;
		pkt.lu_point = static_cast<uint16_t>(game.m_client_list[to_h]->m_levelup_pool);
		ret = game.m_client_list[to_h]->m_socket->send_msg(reinterpret_cast<char*>(&pkt), sizeof(pkt));
	}
	break;

	case Notify::SpellInterrupted:
	{
		hb::net::PacketNotifyEmpty pkt{};
		pkt.header.msg_id = MsgId::Notify;
		pkt.header.msg_type = msg_type;
		ret = game.m_client_list[to_h]->m_socket->send_msg(reinterpret_cast<char*>(&pkt), sizeof(pkt));
		break;
	}
	case Notify::EnemyKills:
	{
		hb::net::PacketNotifyEnemyKills pkt{};
		pkt.header.msg_id = MsgId::Notify;
		pkt.header.msg_type = msg_type;
		pkt.count = static_cast<int32_t>(v1);
		ret = game.m_client_list[to_h]->m_socket->send_msg(reinterpret_cast<char*>(&pkt), sizeof(pkt));
	}
	break;

	case Notify::Contribution:
	{
		hb::net::PacketNotifySimpleInt pkt{};
		pkt.header.msg_id = MsgId::Notify;
		pkt.header.msg_type = msg_type;
		pkt.value = static_cast<int32_t>(v1);
		ret = game.m_client_list[to_h]->m_socket->send_msg(reinterpret_cast<char*>(&pkt), sizeof(pkt));
	}
	break;

	case Notify::SpecialAbilityStatus:
		ret = send_ability_status(game, to_h, static_cast<hb::net::special_ability_status::type>(v1),
			static_cast<std::int16_t>(v2), static_cast<std::int16_t>(v3));
		break;

	case Notify::DamageMove:
	{
		// Every knockback goes through here: it lets the client claim one DamageMove step.
		game.m_client_list[to_h]->m_action_state.expect_knockback(static_cast<direction>(v1),
			game.m_client_list[to_h]->m_magic_effect_status[hb::shared::magic::Confuse] == hb::server::action::illusion_movement,
			GameClock::GetTimeMS());
		hb::net::PacketNotifyDamageMove pkt{};
		pkt.header.msg_id = MsgId::Notify;
		pkt.header.msg_type = msg_type;
		pkt.dir = static_cast<uint8_t>(v1);
		pkt.amount = static_cast<int32_t>(v2);
		pkt.weapon = static_cast<uint8_t>(v3);
		ret = game.m_client_list[to_h]->m_socket->send_msg(reinterpret_cast<char*>(&pkt), sizeof(pkt));
	}
	break;

	case Notify::DownSkillIndexSet:
	{
		hb::net::PacketNotifyDownSkillIndexSet pkt{};
		pkt.header.msg_id = MsgId::Notify;
		pkt.header.msg_type = msg_type;
		pkt.skill_index = static_cast<uint16_t>(v1);
		ret = game.m_client_list[to_h]->m_socket->send_msg(reinterpret_cast<char*>(&pkt), sizeof(pkt));
		break;
	}

	case Notify::SuperAttackLeft:
	{
		hb::net::PacketNotifySuperAttackLeft pkt{};
		pkt.header.msg_id = MsgId::Notify;
		pkt.header.msg_type = msg_type;
		pkt.left = static_cast<int16_t>(game.m_client_list[to_h]->m_super_attack_left);
		ret = game.m_client_list[to_h]->m_socket->send_msg(reinterpret_cast<char*>(&pkt), sizeof(pkt));
	}
	break;

	case Notify::SafeAttackMode:
	{
		hb::net::PacketNotifySafeAttackMode pkt{};
		pkt.header.msg_id = MsgId::Notify;
		pkt.header.msg_type = msg_type;
		pkt.enabled = game.m_client_list[to_h]->m_is_safe_attack_mode ? 1 : 0;
		ret = game.m_client_list[to_h]->m_socket->send_msg(reinterpret_cast<char*>(&pkt), sizeof(pkt));
	}
	break;

	case Notify::RewardGold:
	{
		hb::net::PacketNotifyRewardGold pkt{};
		pkt.header.msg_id = MsgId::Notify;
		pkt.header.msg_type = msg_type;
		pkt.gold = static_cast<uint32_t>(game.m_client_list[to_h]->m_reward_gold);
		ret = game.m_client_list[to_h]->m_socket->send_msg(reinterpret_cast<char*>(&pkt), sizeof(pkt));
	}
	break;

	case Notify::Hunger:
	{
		hb::net::PacketNotifyHunger pkt{};
		pkt.header.msg_id = MsgId::Notify;
		pkt.header.msg_type = msg_type;
		pkt.hunger = static_cast<uint8_t>(v1);
		ret = game.m_client_list[to_h]->m_socket->send_msg(reinterpret_cast<char*>(&pkt), sizeof(pkt));
		break;
	}

	case Notify::SkillUsingEnd:
	{
		hb::net::PacketNotifySkillUsingEnd pkt{};
		pkt.header.msg_id = MsgId::Notify;
		pkt.header.msg_type = msg_type;
		pkt.result = static_cast<uint16_t>(v1);
		ret = game.m_client_list[to_h]->m_socket->send_msg(reinterpret_cast<char*>(&pkt), sizeof(pkt));
		break;
	}

	case Notify::MagicEffectOff:
	case Notify::MagicEffectOn:
	{
		hb::net::PacketNotifyMagicEffect pkt{};
		pkt.header.msg_id = MsgId::Notify;
		pkt.header.msg_type = msg_type;
		pkt.magic_type = static_cast<uint16_t>(v1);
		pkt.effect = static_cast<uint32_t>(v2);
		pkt.owner = static_cast<uint32_t>(v3);
		ret = game.m_client_list[to_h]->m_socket->send_msg(reinterpret_cast<char*>(&pkt), sizeof(pkt));
	}
	break;

	case Notify::Skill:
	{
		hb::net::PacketNotifySkill pkt{};
		pkt.header.msg_id = MsgId::Notify;
		pkt.header.msg_type = msg_type;
		pkt.skill_index = static_cast<uint16_t>(v1);
		pkt.skill_value = static_cast<uint16_t>(v2);
		ret = game.m_client_list[to_h]->m_socket->send_msg(reinterpret_cast<char*>(&pkt), sizeof(pkt));
		break;
	}

	case Notify::EnemyKillReward:
	{
		hb::net::PacketNotifyEnemyKillReward pkt{};
		pkt.header.msg_id = MsgId::Notify;
		pkt.header.msg_type = msg_type;
		pkt.exp = static_cast<uint32_t>(game.m_client_list[to_h]->m_exp);
		pkt.kill_count = static_cast<uint32_t>(game.m_client_list[to_h]->m_enemy_kill_count);
		copy_text(pkt.killer_name, wire_text(game.m_client_list[v1]->m_char_name));
		pkt.war_contribution = static_cast<int16_t>(game.m_client_list[to_h]->m_war_contribution);
		ret = send_reward_snapshot(*game.m_client_list[to_h], pkt, enemy_reward_keys);
	}
	break;

	case Notify::PkCaptured:
	{
		hb::net::PacketNotifyPKcaptured pkt{};
		pkt.header.msg_id = MsgId::Notify;
		pkt.header.msg_type = msg_type;
		pkt.pk_count = static_cast<uint16_t>(v1);
		pkt.victim_pk_count = static_cast<uint16_t>(v2);
		write_notify_text(pkt.victim_name, string);
		pkt.reward_gold = static_cast<uint32_t>(game.m_client_list[to_h]->m_reward_gold);
		pkt.exp = static_cast<uint32_t>(game.m_client_list[to_h]->m_exp);
		ret = send_reward_snapshot(*game.m_client_list[to_h], pkt, criminal_capture_keys);
	}
	break;

	case Notify::PkPenalty:
	{
		hb::net::PacketNotifyPKpenalty pkt{};
		pkt.header.msg_id = MsgId::Notify;
		pkt.header.msg_type = msg_type;
		pkt.exp = static_cast<uint32_t>(game.m_client_list[to_h]->m_exp);
		pkt.str = static_cast<uint32_t>(game.m_client_list[to_h]->m_str);
		pkt.vit = static_cast<uint32_t>(game.m_client_list[to_h]->m_vit);
		pkt.dex = static_cast<uint32_t>(game.m_client_list[to_h]->m_dex);
		pkt.intel = static_cast<uint32_t>(game.m_client_list[to_h]->m_int);
		pkt.mag = static_cast<uint32_t>(game.m_client_list[to_h]->m_mag);
		pkt.chr = static_cast<uint32_t>(game.m_client_list[to_h]->m_charisma);
		pkt.pk_count = static_cast<uint32_t>(game.m_client_list[to_h]->m_player_kill_count);
		ret = send_reward_snapshot(*game.m_client_list[to_h], pkt, pk_penalty_keys);
	}
	break;

	case Notify::TravelerLimitedLevel:
	{
		hb::net::PacketNotifySimpleInt pkt{};
		pkt.header.msg_id = MsgId::Notify;
		pkt.header.msg_type = msg_type;
		pkt.value = static_cast<int32_t>(game.m_client_list[to_h]->m_exp);
		ret = game.m_client_list[to_h]->m_socket->send_msg(reinterpret_cast<char*>(&pkt), sizeof(pkt));
		break;
	}

	case Notify::Exp:
	{
		hb::net::PacketNotifyExp pkt{};
		pkt.header.msg_id = MsgId::Notify;
		pkt.header.msg_type = msg_type;
		pkt.exp = static_cast<uint32_t>(game.m_client_list[to_h]->m_exp);
		pkt.rating = static_cast<int32_t>(game.m_client_list[to_h]->m_rating);
		ret = game.m_client_list[to_h]->m_socket->send_msg(reinterpret_cast<char*>(&pkt), sizeof(pkt));
		break;
	}

	case Notify::Hp:
	{
		hb::net::PacketNotifyHP pkt{};
		pkt.header.msg_id = MsgId::Notify;
		pkt.header.msg_type = msg_type;
		pkt.hp = static_cast<uint32_t>(game.m_client_list[to_h]->m_hp);
		ret = game.m_client_list[to_h]->m_socket->send_msg(reinterpret_cast<char*>(&pkt), sizeof(pkt));
		break;
	}

	case Notify::Mp:
	{
		hb::net::PacketNotifyMP pkt{};
		pkt.header.msg_id = MsgId::Notify;
		pkt.header.msg_type = msg_type;
		pkt.mp = static_cast<uint32_t>(game.m_client_list[to_h]->m_mp);
		ret = game.m_client_list[to_h]->m_socket->send_msg(reinterpret_cast<char*>(&pkt), sizeof(pkt));
		break;
	}

	case Notify::Sp:
	{
		hb::net::PacketNotifySP pkt{};
		pkt.header.msg_id = MsgId::Notify;
		pkt.header.msg_type = msg_type;
		pkt.sp = static_cast<uint32_t>(game.m_client_list[to_h]->m_sp);
		ret = game.m_client_list[to_h]->m_socket->send_msg(reinterpret_cast<char*>(&pkt), sizeof(pkt));
		break;
	}

	case Notify::StateChangeFailed:
	case Notify::SettingFailed:
	{
		hb::net::PacketNotifyEmpty pkt{};
		pkt.header.msg_id = MsgId::Notify;
		pkt.header.msg_type = msg_type;
		ret = game.m_client_list[to_h]->m_socket->send_msg(reinterpret_cast<char*>(&pkt), sizeof(pkt));
		if (ret >= 0)
		{
			constexpr bool requires_init_data_sent = false;
			send_notice_packet(game, to_h, "notice.stats.change_failed", {}, std::nullopt, requires_init_data_sent);
		}
	}
	break;

	case Notify::ForceMasteryRefresh:
	{
		hb::net::PacketNotifyMasterySnapshot pkt{};
		pkt.header.msg_id = MsgId::Notify;
		pkt.header.msg_type = msg_type;

		for(int i = 0; i < hb::shared::limits::MaxMagicType; i++) {
			pkt.magic_mastery[i] = static_cast<uint8_t>(game.m_client_list[to_h]->m_magic_mastery[i]);
		}

		for(int i = 0; i < hb::shared::limits::MaxSkillType; i++) {
			pkt.skill_mastery[i] = static_cast<uint8_t>(game.m_client_list[to_h]->m_skill_mastery[i]);
		}

		ret = game.m_client_list[to_h]->m_socket->send_msg(reinterpret_cast<char*>(&pkt), sizeof(pkt));
	}
	break;

	// The server's stats, level-up points and majestic points: the client applies no pending change of its own.
	case Notify::StateChangeSuccess:
	case Notify::ForceStatRefresh:
	case Notify::SettingSuccess:
	case Notify::LevelUp:
	{
		hb::net::PacketNotifyStatSnapshot pkt{};
		pkt.header.msg_id = MsgId::Notify;
		pkt.header.msg_type = msg_type;
		pkt.level = game.m_client_list[to_h]->m_level;
		pkt.str = game.m_client_list[to_h]->m_str;
		pkt.vit = game.m_client_list[to_h]->m_vit;
		pkt.dex = game.m_client_list[to_h]->m_dex;
		pkt.intel = game.m_client_list[to_h]->m_int;
		pkt.mag = game.m_client_list[to_h]->m_mag;
		pkt.chr = game.m_client_list[to_h]->m_charisma;
		pkt.attack_delay = game.m_client_list[to_h]->m_status.attack_delay;
		pkt.levelup_points = static_cast<uint16_t>(std::max(game.m_client_list[to_h]->m_levelup_pool, 0));
		pkt.majestic_points = static_cast<int32_t>(game.m_client_list[to_h]->m_gizon_item_upgrade_left);
		ret = game.m_client_list[to_h]->m_socket->send_msg(reinterpret_cast<char*>(&pkt), sizeof(pkt));
		if ((msg_type == Notify::SettingSuccess || msg_type == Notify::StateChangeSuccess) && ret >= 0)
		{
			constexpr bool requires_init_data_sent = false;
			send_notice_packet(game, to_h, "notice.stats.change_succeeded", {}, std::nullopt, requires_init_data_sent);
		}
		else if (msg_type == Notify::LevelUp && ret >= 0 && bound_notice_client(game, to_h) != nullptr)
		{
			constexpr bool requires_init_data_sent = false;
			send_notice_packet(game, to_h, "notice.progression.level_up", {{"level", pkt.level}},
				std::nullopt, requires_init_data_sent);
		}
		break;
	}

	}

	return ret;
}

/// <summary>Finds the still-live slot when the original item result packet was accepted.</summary>
static const CItem* item_after_accepted_result(const CGame& game, int client_h, uint64_t item_index, int result)
{
	if (result < 0 && result != hb::shared::net::socket::Event::Block) return nullptr;
	if (item_index >= hb::shared::limits::MaxItems) return nullptr;

	const CClient* client = game.m_client_list[client_h];
	return client != nullptr ? client->m_item_list[item_index] : nullptr;
}

/// <summary>Sends a named item notice while the slot still contains the original instance.</summary>
static void send_item_result_notice(CGame& game, int client_h, uint64_t item_index, int result, std::string_view key)
{
	const CItem* item = item_after_accepted_result(game, client_h, item_index, result);
	if (item != nullptr) send_notice(game, client_h, key, {{"item", item_name(*item)}});
}

/// <summary>Reports a depleted stack or the result of consuming a single-use item.</summary>
static void send_item_depletion_notice(CGame& game, int client_h, uint64_t item_index, int result, bool used)
{
	using namespace hb::shared::item;

	const CItem* item = item_after_accepted_result(game, client_h, item_index, result);
	if (item == nullptr || item->m_id_num <= 0 || item->m_id_num >= MaxItemTypes) return;
	const CItem* config = game.m_item_config_list[item->m_id_num];
	if (config == nullptr) return;

	std::string_view key;
	if (config->is_stackable()) key = "notice.item.exhausted";
	else if (!used) return;
	else if (is_consumable_effect_type(config->get_item_effect_type())) key = "notice.item.eaten";
	else if (config->get_item_type() == item_type::consumable || config->get_item_sub_type() == item_sub_type::target)
		key = "notice.item.used";
	else key = "notice.item.broken";

	send_notice(game, client_h, key, {{"item", item_name(*item)}});
}

/// <summary>Reports the shop's refusal after its state packet releases the slot.</summary>
static void send_item_refusal_notice(CGame& game, int client_h, uint64_t item_index, int result, uint16_t type, uint16_t reason)
{
	const CItem* item = item_after_accepted_result(game, client_h, item_index, result);
	if (item == nullptr) return;

	if (type == Notify::CannotRepairItem)
	{
		if (reason == 1)
			send_notice(game, client_h, "notice.item.repair.unnecessary", {{"item", item_name(*item)}});
		else if (reason == 2)
			send_notice(game, client_h, "notice.item.repair.unavailable_here", {{"item", item_name(*item)}});
		return;
	}

	switch (reason)
	{
	case 1:
		send_notice(game, client_h, "notice.item.sell.unavailable_here", {{"item", item_name(*item)}});
		break;
	case 2:
		send_notice(game, client_h, "notice.item.sell.exhausted", {{"item", item_name(*item)}});
		break;
	case 3:
		send_notice(game, client_h, "notice.item.sell.unavailable", {{"item", item_name(*item)}});
		send_notice(game, client_h, "notice.item.sell.citizenship_required");
		break;
	case 4:
		send_notice(game, client_h, "notice.item.sell.bag_full");
		send_notice(game, client_h, "notice.item.sell.reduce_bag_weight");
		break;
	}
}

int send_items_notify(CGame& game, int from_h, int to_h, uint16_t msg_type, uint32_t v1, uint64_t v2, uint32_t v3, const char* string, uint32_t v4, uint32_t v5, uint32_t v6, uint32_t v7, uint32_t v8, uint32_t v9, const char* string2)
{
	int ret = 0;

	switch (msg_type) {
	case Notify::CurDurability:
	{
		hb::net::PacketNotifyCurDurability pkt{};
		pkt.header.msg_id = MsgId::Notify;
		pkt.header.msg_type = msg_type;
		pkt.item_index = static_cast<int32_t>(v1);
		pkt.cur_durability = static_cast<int32_t>(v2);
		ret = game.m_client_list[to_h]->m_socket->send_msg(reinterpret_cast<char*>(&pkt), sizeof(pkt));
		break;
	}
	case Notify::SlateStatus:
	{
		hb::net::PacketNotifySimpleShort pkt{};
		pkt.header.msg_id = MsgId::Notify;
		pkt.header.msg_type = msg_type;
		pkt.value = static_cast<int16_t>(v1);
		ret = game.m_client_list[to_h]->m_socket->send_msg(reinterpret_cast<char*>(&pkt), sizeof(pkt));
		break;
	}

	case Notify::SlateCreateFail:
	{
		hb::net::PacketNotifyEmpty pkt{};
		pkt.header.msg_id = MsgId::Notify;
		pkt.header.msg_type = msg_type;
		ret = game.m_client_list[to_h]->m_socket->send_msg(reinterpret_cast<char*>(&pkt), sizeof(pkt));
	}
	break;

	case Notify::SlateCreateSuccess:
	{
		hb::net::PacketNotifySimpleInt pkt{};
		pkt.header.msg_id = MsgId::Notify;
		pkt.header.msg_type = msg_type;
		pkt.value = static_cast<int32_t>(v1);
		ret = game.m_client_list[to_h]->m_socket->send_msg(reinterpret_cast<char*>(&pkt), sizeof(pkt));
	}
	break;

	// Upgrade Notify Msg's
	case Notify::ItemUpgradeFail:
	{
		hb::net::PacketNotifyItemUpgradeFail pkt{};
		pkt.header.msg_id = MsgId::Notify;
		pkt.header.msg_type = msg_type;
		pkt.reason = static_cast<int16_t>(v1);
		ret = game.m_client_list[to_h]->m_socket->send_msg(reinterpret_cast<char*>(&pkt), sizeof(pkt));
		switch (v1)
		{
		case 1: send_notice(game, to_h, "notice.item_upgrade.outcome.maximum", {}); break;
		case 2: send_notice(game, to_h, "notice.item_upgrade.outcome.ineligible", {}); break;
		case 3: send_notice(game, to_h, "notice.item_upgrade.outcome.no_points", {}); break;
		}
	}
	break;

	// v1 the majestic points left, v2 the reason (1: a point was just earned; the client shows "Item upgrade is
	// possible."). Matches the client's HandleGizonItemUpgradeLeft (network_messages_items.cpp); before HH-0277 it
	// was sent in the ItemAttributeChange layout, which put zeros where the reason is read.
	case Notify::GizonItemUpgradeLeft:
	{
		hb::net::PacketNotifyGizonItemUpgradeLeft pkt{};
		pkt.header.msg_id = MsgId::Notify;
		pkt.header.msg_type = msg_type;
		pkt.left = static_cast<int16_t>(v1);
		pkt.reason = static_cast<int32_t>(v2);
		ret = game.m_client_list[to_h]->m_socket->send_msg(reinterpret_cast<char*>(&pkt), sizeof(pkt));
		if (v2 == 1) send_notice(game, to_h, "notice.item_upgrade.available", {});
	}
	break;

	case Notify::BuildItemSuccess:
	case Notify::BuildItemFail:
	{
		hb::net::PacketNotifyBuildItemResult pkt{};
		pkt.header.msg_id = MsgId::Notify;
		pkt.header.msg_type = msg_type;
		if (v1 >= 0) {
			pkt.item_id = static_cast<int16_t>(v1);
		}
		else {
			pkt.item_id = static_cast<int16_t>(v1 + 10000);
		}
		pkt.item_count = static_cast<int16_t>(v2);
		ret = game.m_client_list[to_h]->m_socket->send_msg(reinterpret_cast<char*>(&pkt), sizeof(pkt));
	}
	break;

	case Notify::ItemColorChange:
	{
		hb::net::PacketNotifyItemColorChange pkt{};
		pkt.header.msg_id = MsgId::Notify;
		pkt.header.msg_type = msg_type;
		pkt.item_index = static_cast<int16_t>(v1);
		pkt.item_color = static_cast<int16_t>(v2);
		ret = game.m_client_list[to_h]->m_socket->send_msg(reinterpret_cast<char*>(&pkt), sizeof(pkt));
		send_item_result_notice(game, to_h, pkt.item_index, ret,
			pkt.item_color == -1 ? "notice.item.dye_failed" : "notice.item.dyed");
		break;
	}

	case Notify::NoMoreCrusadeStructure:
	case Notify::ExchangeItemComplete:
	case Notify::cancel_exchange_item:
	{
		hb::net::PacketNotifyEmpty pkt{};
		pkt.header.msg_id = MsgId::Notify;
		pkt.header.msg_type = msg_type;
		ret = game.m_client_list[to_h]->m_socket->send_msg(reinterpret_cast<char*>(&pkt), sizeof(pkt));
	}
	break;


	case Notify::ItemPosList:
	{
		hb::net::PacketNotifyItemPosList pkt{};
		pkt.header.msg_id = MsgId::Notify;
		pkt.header.msg_type = msg_type;
		for(int i = 0; i < hb::shared::limits::MaxItems; i++) {
			pkt.positions[i * 2] = static_cast<int16_t>(game.m_client_list[to_h]->m_item_pos_list[i].x);
			pkt.positions[i * 2 + 1] = static_cast<int16_t>(game.m_client_list[to_h]->m_item_pos_list[i].y);
		}
		ret = game.m_client_list[to_h]->m_socket->send_msg(reinterpret_cast<char*>(&pkt), sizeof(pkt));
	}
	break;

	case Notify::CraftingFail:		//reversed by Snoopy: 0x0BF1:
	{
		hb::net::PacketNotifyCraftingFail pkt{};
		pkt.header.msg_id = MsgId::Notify;
		pkt.header.msg_type = msg_type;
		pkt.reason = static_cast<int32_t>(v1);
		ret = game.m_client_list[to_h]->m_socket->send_msg(reinterpret_cast<char*>(&pkt), sizeof(pkt));
		break;
	}

	case Notify::CraftingSuccess:		//reversed by Snoopy: 0x0BF0
	case Notify::PortionSuccess:
	case Notify::LowPortionSkill:
	case Notify::PortionFail:
	case Notify::NoMatchingPortion:
	{
		hb::net::PacketNotifyEmpty pkt{};
		pkt.header.msg_id = MsgId::Notify;
		pkt.header.msg_type = msg_type;
		ret = game.m_client_list[to_h]->m_socket->send_msg(reinterpret_cast<char*>(&pkt), sizeof(pkt));
	}
	break;

	case Notify::ItemSold:
	{
		hb::net::PacketNotifyEmpty pkt{};
		pkt.header.msg_id = MsgId::Notify;
		pkt.header.msg_type = msg_type;
		ret = game.m_client_list[to_h]->m_socket->send_msg(reinterpret_cast<char*>(&pkt), sizeof(pkt));
		break;
	}

	case Notify::ItemRepaired:
	{
		hb::net::PacketNotifyItemRepaired pkt{};
		pkt.header.msg_id = MsgId::Notify;
		pkt.header.msg_type = msg_type;
		pkt.item_id = static_cast<uint32_t>(v1);
		pkt.life = static_cast<uint32_t>(v2);
		ret = game.m_client_list[to_h]->m_socket->send_msg(reinterpret_cast<char*>(&pkt), sizeof(pkt));
		send_item_result_notice(game, to_h, pkt.item_id, ret, "notice.item.repaired");
		break;
	}

	case Notify::RepairItemPrice:
	case Notify::SellItemPrice:
	{
		// v1 the slot, v2 its durability, v3 the price, v4 the amount (sell only); the item name is not sent.
		if (msg_type == Notify::RepairItemPrice) {
			hb::net::PacketNotifyRepairQuote pkt{};
			pkt.header.msg_id = MsgId::Notify;
			pkt.header.msg_type = msg_type;
			pkt.item_index = static_cast<uint8_t>(v1);
			pkt.cur_durability = static_cast<uint16_t>(v2);
			pkt.price = static_cast<uint32_t>(v3);
			ret = game.m_client_list[to_h]->m_socket->send_msg(reinterpret_cast<char*>(&pkt), sizeof(pkt));
		}
		else {
			hb::net::PacketNotifySellQuote pkt{};
			pkt.header.msg_id = MsgId::Notify;
			pkt.header.msg_type = msg_type;
			pkt.item_index = static_cast<uint8_t>(v1);
			pkt.cur_durability = static_cast<uint16_t>(v2);
			pkt.price = static_cast<uint32_t>(v3);
			pkt.amount = static_cast<uint32_t>(v4);
			ret = game.m_client_list[to_h]->m_socket->send_msg(reinterpret_cast<char*>(&pkt), sizeof(pkt));
		}
		break;
	}

	case Notify::CannotRepairItem:
	case Notify::CannotSellItem:
	{
		hb::net::PacketNotifyItemRefused pkt{};
		pkt.header.msg_id = MsgId::Notify;
		pkt.header.msg_type = msg_type;
		pkt.item_index = static_cast<uint16_t>(v1);
		pkt.reason = static_cast<uint16_t>(v2);
		ret = game.m_client_list[to_h]->m_socket->send_msg(reinterpret_cast<char*>(&pkt), sizeof(pkt));
		send_item_refusal_notice(game, to_h, pkt.item_index, ret, msg_type, pkt.reason);
		break;
	}

	case Notify::set_item_count:
	{
		hb::net::PacketNotifySetItemCount pkt{};
		pkt.header.msg_id = MsgId::Notify;
		pkt.header.msg_type = msg_type;
		pkt.item_index = static_cast<uint16_t>(v1);
		pkt.count = v2;
		pkt.notify = static_cast<uint8_t>(v3);
		ret = game.m_client_list[to_h]->m_socket->send_msg(reinterpret_cast<char*>(&pkt), sizeof(pkt));
	}
	break;

	case Notify::ItemDepletedEraseItem:
	{
		hb::net::PacketNotifyItemDepletedEraseItem pkt{};
		pkt.header.msg_id = MsgId::Notify;
		pkt.header.msg_type = msg_type;
		pkt.item_index = static_cast<uint16_t>(v1);
		pkt.use_result = static_cast<uint16_t>(v2);
		ret = game.m_client_list[to_h]->m_socket->send_msg(reinterpret_cast<char*>(&pkt), sizeof(pkt));
		send_item_depletion_notice(game, to_h, pkt.item_index, ret, pkt.use_result != 0);
		break;
	}

	case Notify::DropItemFinEraseItem:
	{
		hb::net::PacketNotifyDropItemFinEraseItem pkt{};
		pkt.header.msg_id = MsgId::Notify;
		pkt.header.msg_type = msg_type;
		pkt.item_index = static_cast<uint16_t>(v1);
		pkt.amount = static_cast<int32_t>(v2);
		ret = game.m_client_list[to_h]->m_socket->send_msg(reinterpret_cast<char*>(&pkt), sizeof(pkt));
		break;
	}

	case Notify::CannotGiveItem:
	{
		hb::net::PacketNotifyGiveRefused pkt{};
		pkt.header.msg_id = MsgId::Notify;
		pkt.header.msg_type = msg_type;
		pkt.item_index = static_cast<uint16_t>(v1);
		write_notify_text(pkt.name, string);
		ret = game.m_client_list[to_h]->m_socket->send_msg(reinterpret_cast<char*>(&pkt), sizeof(pkt));
		break;
	}

	case Notify::GiveItemFinEraseItem:
	{
		hb::net::PacketNotifyGiveItemFinEraseItem pkt{};
		pkt.header.msg_id = MsgId::Notify;
		pkt.header.msg_type = msg_type;
		pkt.item_index = static_cast<uint16_t>(v1);
		pkt.amount = static_cast<int32_t>(v2);
		write_notify_text(pkt.name, string);
		ret = game.m_client_list[to_h]->m_socket->send_msg(reinterpret_cast<char*>(&pkt), sizeof(pkt));
		break;
	}

	case Notify::RepairAllPrices:
	{
		hb::net::PacketNotifyRepairAllPricesHeader header{};
		header.header.msg_id = MsgId::Notify;
		header.header.msg_type = msg_type;
		int total = game.m_client_list[to_h]->total_item_repair;
		if (total < 0) total = 0;
		header.total = static_cast<int16_t>(total);

		hb::net::PacketWriter writer;
		writer.Reserve(sizeof(hb::net::PacketNotifyRepairAllPricesHeader) +
			(total * sizeof(hb::net::PacketNotifyRepairAllPricesEntry)));
		writer.AppendBytes(&header, sizeof(header));

		for(int i = 0; i < total; i++) {
			hb::net::PacketNotifyRepairAllPricesEntry entry{};
			entry.index = static_cast<uint8_t>(game.m_client_list[to_h]->m_repair_all[i].index);
			entry.price = static_cast<int16_t>(game.m_client_list[to_h]->m_repair_all[i].price);
			writer.AppendBytes(&entry, sizeof(entry));
		}

		ret = game.m_client_list[to_h]->m_socket->send_msg(writer.Data(), static_cast<int>(writer.size()));
	}
	break;

	// v1 the equip position (no longer sent), v2 the slot.
	case Notify::ItemReleased:
	case Notify::ItemDurabilityEnd:
	{
		hb::net::PacketNotifyItemSlot pkt{};
		pkt.header.msg_id = MsgId::Notify;
		pkt.header.msg_type = msg_type;
		pkt.item_index = static_cast<uint16_t>(v2);
		ret = game.m_client_list[to_h]->m_socket->send_msg(reinterpret_cast<char*>(&pkt), sizeof(pkt));
		send_item_result_notice(game, to_h, pkt.item_index, ret,
			msg_type == Notify::ItemReleased ? "notice.item.equipment_released" : "notice.item.durability_ended");
		break;
	}

	// The angel refusal: client network_messages_angels.cpp HandleAngelFailed (1 failed, 2 too few majestic points,
	// 3 level too low).
	case Notify::AngelFailed:
	{
		hb::net::PacketNotifyAngelFailed pkt{};
		pkt.header.msg_id = MsgId::Notify;
		pkt.header.msg_type = msg_type;
		pkt.reason = static_cast<int32_t>(v1);
		ret = game.m_client_list[to_h]->m_socket->send_msg(reinterpret_cast<char*>(&pkt), sizeof(pkt));
		break;
	}

	}

	return ret;
}

int send_world_notify(CGame& game, int from_h, int to_h, uint16_t msg_type, uint32_t v1, uint64_t v2, uint32_t v3, const char* string, uint32_t v4, uint32_t v5, uint32_t v6, uint32_t v7, uint32_t v8, uint32_t v9, const char* string2)
{
	int ret = 0;

	switch (msg_type) {
	case Notify::HeldenianCount:
	{
		hb::net::PacketNotifyHeldenianCount pkt{};
		pkt.header.msg_id = MsgId::Notify;
		pkt.header.msg_type = msg_type;
		pkt.aresden_tower_left = static_cast<int16_t>(v1);
		pkt.elvine_tower_left = static_cast<int16_t>(v2);
		pkt.aresden_flags = static_cast<int16_t>(v3);
		pkt.elvine_flags = static_cast<int16_t>(v4);
		ret = game.m_client_list[to_h]->m_socket->send_msg(reinterpret_cast<char*>(&pkt), sizeof(pkt));
		break;
	}

	case Notify::NoMoreAgriculture:
	case Notify::AgricultureSkillLimit:
	case Notify::AgricultureNoArea:
	{
		hb::net::PacketNotifyEmpty pkt{};
		pkt.header.msg_id = MsgId::Notify;
		pkt.header.msg_type = msg_type;
		ret = game.m_client_list[to_h]->m_socket->send_msg(reinterpret_cast<char*>(&pkt), sizeof(pkt));
	}
	break;

	case Notify::SpawnEvent:
	{
		hb::net::PacketNotifySpawnEvent pkt{};
		pkt.header.msg_id = MsgId::Notify;
		pkt.header.msg_type = msg_type;
		pkt.monster_id = static_cast<uint8_t>(v3);
		pkt.x = static_cast<int16_t>(v1);
		pkt.y = static_cast<int16_t>(v2);
		ret = game.m_client_list[to_h]->m_socket->send_msg(reinterpret_cast<char*>(&pkt), sizeof(pkt));
		break;
	}

	case Notify::ApocGateOpen:
	{
		hb::net::PacketNotifyApocGateOpen pkt{};
		pkt.header.msg_id = MsgId::Notify;
		pkt.header.msg_type = msg_type;
		pkt.gate_x = static_cast<int32_t>(v1);
		pkt.gate_y = static_cast<int32_t>(v2);
		write_notify_text(pkt.map_name, string);
		ret = game.m_client_list[to_h]->m_socket->send_msg(reinterpret_cast<char*>(&pkt), sizeof(pkt));
		break;
	}

	case Notify::AbaddonKilled:
	{
		constexpr bool requires_init_data_sent = false;
		const auto killer = wire_text(game.m_client_list[from_h]->m_char_name).substr(0, hb::shared::limits::CharNameLen - 1);
		ret = send_notice_packet(game, to_h, "notice.apocalypse.abaddon_destroyed", {{"killer", killer}},
			std::nullopt, requires_init_data_sent);
		break;
	}

	case Notify::ApocGateStartMsg:
	case Notify::ApocGateEndMsg:
	{
		constexpr bool requires_init_data_sent = false;
		const auto key = msg_type == Notify::ApocGateStartMsg
			? "notice.apocalypse.portal_opened" : "notice.apocalypse.portal_closed";
		ret = send_notice_packet(game, to_h, key, {}, std::nullopt, requires_init_data_sent);
	}
	break;

	case Notify::NoRecall:
	{
		constexpr bool requires_init_data_sent = false;
		ret = send_notice_packet(game, to_h, "notice.recall.restricted", {}, std::nullopt, requires_init_data_sent);
	}
	break;

	case Notify::ApocForceRecallPlayers:
	case Notify::TeleportApproved:
	{
		hb::net::PacketNotifyEmpty pkt{};
		pkt.header.msg_id = MsgId::Notify;
		pkt.header.msg_type = msg_type;
		ret = game.m_client_list[to_h]->m_socket->send_msg(reinterpret_cast<char*>(&pkt), sizeof(pkt));
	}
	break;

	// v1 the teleport_reject_reason: the teleport auth was refused.
	case Notify::TeleportRejected:
	{
		hb::net::PacketNotifyTeleportRejected pkt{};
		pkt.header.msg_id = MsgId::Notify;
		pkt.header.msg_type = msg_type;
		pkt.reason = static_cast<uint8_t>(v1);
		ret = game.m_client_list[to_h]->m_socket->send_msg(reinterpret_cast<char*>(&pkt), sizeof(pkt));
		break;
	}

	case Notify::HeldenianTeleport:
	case Notify::ResurrectPlayer:
	case Notify::SlateExp:
	case Notify::SlateMana:
	case Notify::SlateInvincible:
	{
		hb::net::PacketNotifyEmpty pkt{};
		pkt.header.msg_id = MsgId::Notify;
		pkt.header.msg_type = msg_type;
		ret = game.m_client_list[to_h]->m_socket->send_msg(reinterpret_cast<char*>(&pkt), sizeof(pkt));
	}
	break;

	case Notify::ChangePlayMode:
	{
		hb::net::PacketNotifyChangePlayMode pkt{};
		pkt.header.msg_id = MsgId::Notify;
		pkt.header.msg_type = msg_type;
		write_notify_text(pkt.location, string);
		ret = game.m_client_list[to_h]->m_socket->send_msg(reinterpret_cast<char*>(&pkt), sizeof(pkt));
		break;
	}

	case Notify::cannot_construct:
	{
		hb::net::PacketNotifyCannotConstruct pkt{};
		pkt.header.msg_id = MsgId::Notify;
		pkt.header.msg_type = msg_type;
		pkt.reason = static_cast<int16_t>(v1);
		ret = game.m_client_list[to_h]->m_socket->send_msg(reinterpret_cast<char*>(&pkt), sizeof(pkt));
		break;
	}
	case Notify::meteor_strike_coming:
	{
		hb::net::PacketNotifyMeteorStrikeComing pkt{};
		pkt.header.msg_id = MsgId::Notify;
		pkt.header.msg_type = msg_type;
		pkt.phase = static_cast<int16_t>(v1);
		ret = game.m_client_list[to_h]->m_socket->send_msg(reinterpret_cast<char*>(&pkt), sizeof(pkt));
		break;
	}
	case Notify::MeteorStrikeHit:
	case Notify::ForceDisconn:
	case Notify::QuestCompleted:
	case Notify::QuestAborted:
		if (msg_type == Notify::ForceDisconn) {
			hb::net::PacketNotifyForceDisconn pkt{};
			pkt.header.msg_id = MsgId::Notify;
			pkt.header.msg_type = msg_type;
			pkt.seconds = static_cast<uint16_t>(v1);
			ret = game.m_client_list[to_h]->m_socket->send_msg(reinterpret_cast<char*>(&pkt), sizeof(pkt));
		}
		else {
			// every sender passed 0, so the value is gone
			hb::net::PacketNotifyEmpty pkt{};
			pkt.header.msg_id = MsgId::Notify;
			pkt.header.msg_type = msg_type;
			ret = game.m_client_list[to_h]->m_socket->send_msg(reinterpret_cast<char*>(&pkt), sizeof(pkt));
		}
		break;

	case Notify::EnergySphereCreated:
	{
		constexpr bool requires_init_data_sent = false;
		const auto x = static_cast<std::int64_t>(static_cast<std::int16_t>(v1));
		const auto y = static_cast<std::int64_t>(static_cast<std::int16_t>(v2));
		ret = send_notice_packet(game, to_h, "notice.crusade.sphere.spawned", {{"x", x}, {"y", y}}, std::nullopt, requires_init_data_sent);
		if (ret >= 0)
			ret = send_notice_packet(game, to_h, "notice.crusade.sphere.reward_instructions", {}, std::nullopt, requires_init_data_sent);
	}
	break;
	case Notify::NotFlagSpot:
	{
		hb::net::PacketNotifyEmpty pkt{};
		pkt.header.msg_id = MsgId::Notify;
		pkt.header.msg_type = msg_type;
		ret = game.m_client_list[to_h]->m_socket->send_msg(reinterpret_cast<char*>(&pkt), sizeof(pkt));
	}
	break;

	case Notify::ConstructionPoint:
	{
		hb::net::PacketNotifyConstructionPoint pkt{};
		pkt.header.msg_id = MsgId::Notify;
		pkt.header.msg_type = msg_type;
		pkt.construction_point = static_cast<int16_t>(v1);
		pkt.war_contribution = static_cast<int16_t>(v2);
		pkt.notify_type = static_cast<int16_t>(v3);
		ret = game.m_client_list[to_h]->m_socket->send_msg(reinterpret_cast<char*>(&pkt), sizeof(pkt));
	}
	break;

	case Notify::HeldenianStart:
		ret = send_notice_packet(game, to_h, "notice.heldenian.battle_started",
			{}, std::nullopt, false);
		break;

	case Notify::HeldenianEnd:
		ret = send_notice_packet(game, to_h, "notice.heldenian.ended",
			{}, std::nullopt, false);
		break;

	case Notify::Unknown0BE8:
		ret = send_notice_packet(game, to_h, "notice.heldenian.forced_recall",
			{}, std::nullopt, false);
		break;

	case Notify::WhetherChange:
	{
		hb::net::PacketNotifyWhetherChange pkt{};
		pkt.header.msg_id = MsgId::Notify;
		pkt.header.msg_type = msg_type;
		pkt.status = static_cast<uint8_t>(v1);
		ret = game.m_client_list[to_h]->m_socket->send_msg(reinterpret_cast<char*>(&pkt), sizeof(pkt));
		break;
	}

	case Notify::EnergySphereGoalIn:
	{
		// v4 the carrier's resulting contribution, which the client sets
		hb::net::PacketNotifyEnergySphereGoal pkt{};
		pkt.header.msg_id = MsgId::Notify;
		pkt.header.msg_type = msg_type;
		pkt.result = static_cast<int16_t>(v1);
		pkt.side = static_cast<int16_t>(v2);
		pkt.goal = static_cast<int16_t>(v3);
		write_notify_text(pkt.name, string);
		pkt.contribution = static_cast<int32_t>(v4);
		const CClient& recipient = *game.m_client_list[to_h];
		ret = recipient.m_socket->send_msg(reinterpret_cast<char*>(&pkt), sizeof(pkt));
		if (ret < 0) break;

		constexpr bool requires_init_data_sent = false;
		const auto name = wire_text(pkt.name);
		const bool is_penalty = pkt.side == pkt.goal;
		if (name == wire_text(recipient.m_char_name))
		{
			if (is_penalty)
				send_notice_packet(game, to_h, "notice.crusade.sphere.enemy_portal_penalty", {}, std::nullopt, requires_init_data_sent);
			else
				send_notice_packet(game, to_h, "notice.crusade.sphere.portal_reward", {}, std::nullopt, requires_init_data_sent);
		}
		else if (is_penalty)
		{
			// The old caption uses the recipient's faction, including the neutral client's Aresden default.
			const auto location = wire_text(recipient.m_location);
			if (location.starts_with("elvine") || location.starts_with("elvhunter"))
				send_notice_packet(game, to_h, "notice.crusade.sphere.enemy_portal_elvine", {{"player", name}}, std::nullopt, requires_init_data_sent);
			else
				send_notice_packet(game, to_h, "notice.crusade.sphere.enemy_portal_aresden", {{"player", name}}, std::nullopt, requires_init_data_sent);
		}
		else if (pkt.goal == 1)
			send_notice_packet(game, to_h, "notice.crusade.sphere.goal_elvine", {{"player", name}}, std::nullopt, requires_init_data_sent);
		else if (pkt.goal == 2)
			send_notice_packet(game, to_h, "notice.crusade.sphere.goal_aresden", {{"player", name}}, std::nullopt, requires_init_data_sent);
	}
	break;

	case Notify::TimeChange:
	{
		hb::net::PacketNotifyTimeChange pkt{};
		pkt.header.msg_id = MsgId::Notify;
		pkt.header.msg_type = msg_type;
		pkt.sprite_alpha = static_cast<uint8_t>(v1);
		ret = game.m_client_list[to_h]->m_socket->send_msg(reinterpret_cast<char*>(&pkt), sizeof(pkt));
		break;
	}

	case Notify::ToBeRecalled:
	{
		constexpr bool requires_init_data_sent = false;
		ret = send_notice_packet(game, to_h, "notice.recall.time_expired", {}, std::nullopt, requires_init_data_sent);
	}
	break;

	case Notify::ShowMap:
	{
		hb::net::PacketNotifyShowMap pkt{};
		pkt.header.msg_id = MsgId::Notify;
		pkt.header.msg_type = msg_type;
		pkt.map_id = static_cast<uint16_t>(v1);
		pkt.map_type = static_cast<uint16_t>(v2);
		ret = game.m_client_list[to_h]->m_socket->send_msg(reinterpret_cast<char*>(&pkt), sizeof(pkt));
	}
	break;

	case Notify::ServerChange:
	{
		hb::net::PacketNotifyServerChange pkt{};
		pkt.header.msg_id = MsgId::Notify;
		pkt.header.msg_type = msg_type;
		copy_text(pkt.map_name, wire_text(game.m_client_list[to_h]->m_map_name));
		memcpy(pkt.log_server_addr, game.m_login_listen_ip, sizeof(pkt.log_server_addr));
		pkt.log_server_port = game.m_login_listen_port;
		ret = game.m_client_list[to_h]->m_socket->send_msg(reinterpret_cast<char*>(&pkt), sizeof(pkt));
	}
	break;

	}

	return ret;
}

int send_social_notify(CGame& game, int from_h, int to_h, uint16_t msg_type, uint32_t v1, uint64_t v2, uint32_t v3, const char* string, uint32_t v4, uint32_t v5, uint32_t v6, uint32_t v7, uint32_t v8, uint32_t v9, const char* string2)
{
	int ret = 0;

	switch (msg_type) {
	case Notify::QuestCounter:
	{
		hb::net::PacketNotifyQuestCounter pkt{};
		pkt.header.msg_id = MsgId::Notify;
		pkt.header.msg_type = msg_type;
		pkt.current_count = static_cast<int32_t>(v1);
		ret = game.m_client_list[to_h]->m_socket->send_msg(reinterpret_cast<char*>(&pkt), sizeof(pkt));
		break;
	}

	// Party: v1 the party_event, v2 its result. A member joining or leaving goes as PartyMember with the name, the
	// member list (event 5, v3 names of CharNameLen bytes in string) as PartyMembers, the rest as Party.
	case Notify::Party:
		switch (v1) {
		case party_event::member_joined:
		case party_event::member_left:
		{
			hb::net::PacketNotifyPartyMember pkt{};
			pkt.header.msg_id = MsgId::Notify;
			pkt.header.msg_type = Notify::PartyMember;
			pkt.event = static_cast<uint8_t>(v1);
			pkt.result = static_cast<uint8_t>(v2);
			write_notify_text(pkt.name, string);
			ret = game.m_client_list[to_h]->m_socket->send_msg(reinterpret_cast<char*>(&pkt), sizeof(pkt));
			break;
		}
		case 5:
		{
			constexpr std::size_t name_size = hb::shared::limits::CharNameLen;
			const uint8_t count = static_cast<uint8_t>(std::min<uint32_t>(v3, std::numeric_limits<uint8_t>::max()));
			hb::net::PacketWriter writer;
			writer.Reserve(sizeof(hb::net::PacketNotifyPartyMembers) + (count * name_size));

			hb::net::PacketNotifyPartyMembers head{};
			head.header.msg_id = MsgId::Notify;
			head.header.msg_type = Notify::PartyMembers;
			head.count = (string != 0) ? count : 0;
			writer.AppendBytes(&head, sizeof(head));
			if (head.count > 0) {
				writer.AppendBytes(string, head.count * name_size);
			}

			ret = game.m_client_list[to_h]->m_socket->send_msg(writer.Data(), static_cast<int>(writer.size()));
			break;
		}
		default:
		{
			hb::net::PacketNotifyPartyResult pkt{};
			pkt.header.msg_id = MsgId::Notify;
			pkt.header.msg_type = msg_type;
			pkt.event = static_cast<uint8_t>(v1);
			pkt.result = static_cast<uint8_t>(v2);
			ret = game.m_client_list[to_h]->m_socket->send_msg(reinterpret_cast<char*>(&pkt), sizeof(pkt));
			break;
		}
		}
		break;

	case Notify::QuestContents:
	{
		hb::net::PacketNotifyQuestContents pkt{};
		pkt.header.msg_id = MsgId::Notify;
		pkt.header.msg_type = msg_type;
		pkt.who = static_cast<int16_t>(v1);
		pkt.quest_type = static_cast<int16_t>(v2);
		pkt.contribution = static_cast<int16_t>(v3);
		pkt.target_config_id = static_cast<int16_t>(v4);
		pkt.target_count = static_cast<int16_t>(v5);
		pkt.x = static_cast<int16_t>(v6);
		pkt.y = static_cast<int16_t>(v7);
		pkt.range = static_cast<int16_t>(v8);
		pkt.is_completed = static_cast<int16_t>(v9);
		write_notify_text(pkt.target_name, string2);
		ret = game.m_client_list[to_h]->m_socket->send_msg(reinterpret_cast<char*>(&pkt), sizeof(pkt));
		break;
	}

	case Notify::NpcTalk:
	{
		hb::net::PacketNotifyNpcTalk pkt{};
		pkt.header.msg_id = MsgId::Notify;
		pkt.header.msg_type = msg_type;
		pkt.type = static_cast<int16_t>(v1);
		pkt.response = static_cast<int16_t>(v2);
		pkt.amount = static_cast<int16_t>(v3);
		pkt.contribution = static_cast<int16_t>(v4);
		pkt.target_config_id = static_cast<int16_t>(v5);
		pkt.target_count = static_cast<int16_t>(v6);
		pkt.x = static_cast<int16_t>(v7);
		pkt.y = static_cast<int16_t>(v8);
		pkt.range = static_cast<int16_t>(v9);
		write_notify_text(pkt.target_name, string2);
		copy_text(pkt.text_key, npc_talk_key(pkt.type));
		ret = game.m_client_list[to_h]->m_socket->send_msg(reinterpret_cast<char*>(&pkt), sizeof(pkt));
	}
	break;

	case Notify::QueryJoinParty:
	{
		hb::net::PacketWriter writer;
		writer.Reserve(sizeof(hb::net::PacketHeader) + 11);

		auto* pkt = writer.Append<hb::net::PacketHeader>();
		pkt->msg_id = MsgId::Notify;
		pkt->msg_type = msg_type;

		std::size_t name_len = 0;
		if (string != 0) {
			name_len = std::strlen(string);
			if (name_len > 10) {
				name_len = 10;
			}
			writer.AppendBytes(string, name_len);
		}
		writer.AppendBytes("", 1);
		ret = game.m_client_list[to_h]->m_socket->send_msg(writer.Data(), static_cast<int>(writer.size()));
		break;
	}

	case Notify::WhisperModeOn:
	{
		hb::net::PacketNotifyPlayerNotOnGame pkt{};
		pkt.header.msg_id = MsgId::Notify;
		pkt.header.msg_type = msg_type;
		write_notify_text(pkt.name, string);
		std::memset(pkt.filler, ' ', sizeof(pkt.filler));
		ret = game.m_client_list[to_h]->m_socket->send_msg(reinterpret_cast<char*>(&pkt), sizeof(pkt));
	}
	break;

	}

	return ret;
}

} // namespace hb::server::notify_sender
