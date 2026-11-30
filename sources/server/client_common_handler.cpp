#include "client_common_handler.h"

#include <chrono>
#include <string_view>
#include "client.h"
#include "action/action_state.h"
#include "refusal_log.h"
#include "log.h"
#include "server_log_channels.h"
#include "time_utils.h"
#include "build_flags.h"
#include "game.h"
#include "common_types.h"
#include "wire_text.h"
#include "crafting_manager.h"
#include "quest_manager.h"
#include "item_manager.h"
#include "loot_manager.h"
#include "magic_manager.h"
#include "skill_manager.h"
#include "war_manager.h"
#include "fishing_manager.h"
#include "party_manager.h"
#include "player_modes.h"
#include "special_event.h"
#include "packet_guard.h"
#include "player_stats.h"
#include "server_command.h"
#include "notify_sender.h"
#include "action/health.h"
#include "packet/shared_packets.h"
#include <algorithm>
#include <cctype>
#include <cstring>
#include <memory>
#include <string>

using hb::log_channel;

namespace hb::server::client_common_handler
{

bool claim_spell_release(CClient* client, short magic_type)
{
	if (client == nullptr)
	{
		return false;
	}
	using claim = hb::server::action::action_state::release_claim;
	const claim verdict = client->m_action_state.take_precast(magic_type, GameClock::GetTimeMS(), client->m_map_index,
		client->m_x, client->m_y);
	if (verdict == claim::taken)
	{
		return true;
	}
	client->m_magic_pause_time = false; // no cast in progress for damage to interrupt (player_magic_admit's reset)

	std::string_view reason;
	switch (verdict)
	{
	case claim::none_pending: reason = "no_precast"; break;
	case claim::wrong_spell:  reason = "wrong_spell"; break;
	case claim::moved:        reason = "moved_since_precast"; break;
	case claim::too_early:    reason = "before_cast_time"; break;
	case claim::taken:        break;
	}
	const hb::server::refusal_log_limiter::verdict logged =
		client->m_action_state.refusal_log().note(std::chrono::steady_clock::now());
	if (logged.suppressed > 0)
	{
		hb::logger::warn<log_channel::security>("{} further spell release refusal(s) not logged for player={}",
			logged.suppressed, client->m_char_name);
	}
	if (logged.log && verdict == claim::too_early)
	{
		hb::logger::log("Spell release refused ({}): IP={} player={} magic={}",
			reason, client->m_ip_address, client->m_char_name, magic_type);
	}
	else if (logged.log)
	{
		hb::logger::warn<log_channel::security>("Spell release refused ({}): IP={} player={} magic={}",
			reason, client->m_ip_address, client->m_char_name, magic_type);
	}
	return false;
}

using namespace hb::shared::net;
using namespace hb::server::net;
using namespace hb::server::msg;
namespace health = hb::server::action::health;
namespace hp_cause = hb::server::action::hp_cause;

/// <summary>ReqStudyMagic: the spell by its id; a bad id is refused and logged.</summary>
static void request_study_magic(CGame& game, int client_h, char* data, std::size_t msg_size)
{
	// The spell by its id; the handler still takes the name it shares with the manuscript path.
	const auto* req = game.packet_or_refuse<hb::net::PacketRequestStudyMagic>(client_h, data, msg_size);
	if (req == nullptr) return;
	if ((req->magic_id >= hb::shared::limits::MaxMagicType) || (game.m_magic_config_list[req->magic_id] == nullptr))
	{
		hb::server::packet_guard::log_target_refusal(game, client_h, "Study magic", "no such spell", req->magic_id);
		return;
	}
	game.m_magic_manager->request_study_magic_handler(client_h, game.m_magic_config_list[req->magic_id]->m_name);
}

/// <summary>RequestAcceptJoinParty: 0 = no, 1 = yes; anything else is dropped.</summary>
static void request_accept_join_party(CGame& game, int client_h, char* data, std::size_t msg_size)
{
	const auto* req = game.packet_or_refuse<hb::net::PacketRequestAnswer>(client_h, data, msg_size);
	if (req == nullptr) return;
	if (req->accept > 1) return; // 0 = no, 1 = yes; the withdraw is RequestPartyLeave
	game.m_party_manager->request_accept_join_party_handler(client_h, req->accept);
}

/// <summary>Magic: the spell release; it must follow its precast (claim_spell_release).</summary>
static void request_cast_magic(CGame& game, int client_h, char* data, std::size_t msg_size)
{
	// The spell release: its own layout, read whole (a short one is refused and may delete the client)
	const auto* cast = game.packet_or_refuse<hb::net::PacketRequestCastMagic>(client_h, data, msg_size);
	if (cast == nullptr) return;
	if (!hb::server::client_common_handler::claim_spell_release(game.m_client_list[client_h], cast->magic_type)) return;
	game.m_magic_manager->player_magic_handler(client_h, cast->target_x, cast->target_y, cast->magic_type, false, 0,
		cast->target_object_id);
}

#ifdef TESTER_ONLY
/// <summary>Tester menu: reset stats.</summary>
static void tester_reset_stats(CGame& game, int client_h)
{
	auto* p = game.m_client_list[client_h];

	p->m_str = game.m_base_stat_value;
	p->m_int = game.m_base_stat_value;
	p->m_vit = game.m_base_stat_value;
	p->m_dex = game.m_base_stat_value;
	p->m_mag = game.m_base_stat_value;
	p->m_charisma = game.m_base_stat_value;
	p->m_levelup_pool = (p->m_level - 1) * game.m_levelup_stat_gain
		- (game.m_base_stat_value * 6 - game.m_base_stat_total);
	if (p->m_levelup_pool < 0) p->m_levelup_pool = 0;

	game.send_notify_msg(0, client_h, Notify::NoticeMsg, 0, 0, 0,
		"Stats have been reset. Some spells may require higher Intelligence to cast.");
	game.send_notify_msg(0, client_h, Notify::ForceMasteryRefresh, 0, 0, 0, 0);
	hb::server::player_stats::calc_total_weight(game, client_h);

	game.m_item_manager->validate_equipped_items(client_h);
	health::set(game, health::player(client_h), hb::server::player_stats::get_max_hp(game, client_h), hp_cause::restore);
	p->m_mp = hb::server::player_stats::get_max_mp(game, client_h);
	p->m_sp = hb::server::player_stats::get_max_sp(game, client_h);
	game.send_notify_msg(0, client_h, Notify::Sp, 0, 0, 0, 0);
	game.send_notify_msg(0, client_h, Notify::LevelUp, 0, 0, 0, 0);
	game.send_notify_msg(0, client_h, Notify::Exp, 0, 0, 0, 0);
	game.send_notify_msg(0, client_h, Notify::LevelUpPoints, 0, 0, 0, 0);
	hb::logger::log<log_channel::commands>("[TesterMenu] '{}' reset stats (lu_pool={})",
		p->m_char_name, p->m_levelup_pool);
}

/// <summary>Tester menu: add 100 contribution.</summary>
static void tester_add_contribution(CGame& game, int client_h)
{
	game.m_client_list[client_h]->m_contribution += 100;
	game.send_notify_msg(0, client_h, Notify::Contribution,
		game.m_client_list[client_h]->m_contribution, 0, 0, 0);
	hb::logger::log<log_channel::commands>("[TesterMenu] '{}' added 100 contribution (now {})",
		game.m_client_list[client_h]->m_char_name, game.m_client_list[client_h]->m_contribution);
}

/// <summary>Tester menu: add 100 majestics.</summary>
static void tester_add_majestics(CGame& game, int client_h)
{
	if (game.m_client_list[client_h]->m_level < game.m_max_level) {
		game.send_notify_msg(0, client_h, Notify::NoticeMsg, 0, 0, 0,
			"Majestic points need the maximum level.");
		return;
	}
	game.m_client_list[client_h]->m_gizon_item_upgrade_left += 100;
	game.send_notify_msg(0, client_h, Notify::GizonItemUpgradeLeft,
		game.m_client_list[client_h]->m_gizon_item_upgrade_left, 0, 0, 0);
	hb::logger::log<log_channel::commands>("[TesterMenu] '{}' added 100 majestics (now {})",
		game.m_client_list[client_h]->m_char_name, game.m_client_list[client_h]->m_gizon_item_upgrade_left);
}

/// <summary>Tester menu: add 100 eks.</summary>
static void tester_add_eks(CGame& game, int client_h)
{
	game.m_client_list[client_h]->m_enemy_kill_count += 100;
	game.send_notify_msg(0, client_h, Notify::EnemyKills,
		game.m_client_list[client_h]->m_enemy_kill_count, 0, 0, 0);
	hb::logger::log<log_channel::commands>("[TesterMenu] '{}' added 100 eks (now {})",
		game.m_client_list[client_h]->m_char_name, game.m_client_list[client_h]->m_enemy_kill_count);
}

/// <summary>Tester menu: add 1m gold.</summary>
static void tester_add_gold(CGame& game, int client_h)
{
	// Add as much of 1m gold as the weight limit allows (HH-0292)
	auto gold_item = std::make_unique<CItem>();
	int added = 0;
	if (game.m_item_manager->init_item_attr(gold_item.get(), hb::shared::item::ItemId::Gold))
	{
		const int free_load = hb::server::player_stats::calc_max_load(game, client_h) - game.m_client_list[client_h]->m_cur_weight_load;
		int low = 0;
		int high = 1000000;
		while (low < high)
		{
			const int mid = low + (high - low + 1) / 2;
			if (game.m_item_manager->get_item_weight(gold_item.get(), mid) <= free_load)
			{
				low = mid;
			}
			else
			{
				high = mid - 1;
			}
		}
		if (low > 0)
		{
			gold_item->m_instance.count = static_cast<uint64_t>(low);
			int erase_req = 0;
			if (game.m_item_manager->add_client_item_list(client_h, gold_item.get(), &erase_req))
			{
				added = low;
				game.m_item_manager->send_item_notify_msg(client_h, Notify::ItemObtained, gold_item.get(), 0);
				if (erase_req == 0)
				{
					gold_item.release(); // now owned by the item list
				}
			}
		}
	}
	if (added == 0)
	{
		game.m_item_manager->send_item_notify_msg(client_h, Notify::CannotCarryMoreItem, 0, 0);
	}
	hb::logger::log<log_channel::commands>("[TesterMenu] '{}' added {} gold",
		game.m_client_list[client_h]->m_char_name, added);
}

/// <summary>Tester menu: add 100 crits.</summary>
static void tester_add_crits(CGame& game, int client_h)
{
	game.m_client_list[client_h]->m_super_attack_left += 100;
	game.send_notify_msg(0, client_h, Notify::SuperAttackLeft, 0, 0, 0, 0);
	hb::logger::log<log_channel::commands>("[TesterMenu] '{}' added 100 crits (now {})",
		game.m_client_list[client_h]->m_char_name, game.m_client_list[client_h]->m_super_attack_left);
}

/// <summary>Tester menu: max all skills (only valid skill slots).</summary>
static void tester_max_skills(CGame& game, int client_h)
{
	for (int i = 0; i < hb::shared::limits::MaxSkillType; i++)
	{
		if (game.m_skill_config_list[i] != 0)
			game.m_client_list[client_h]->m_skill_mastery[i] = 100;
		else
			game.m_client_list[client_h]->m_skill_mastery[i] = 0;
		game.send_notify_msg(0, client_h, Notify::Skill, i, game.m_client_list[client_h]->m_skill_mastery[i], 0, 0);
	}
	hb::logger::log<log_channel::commands>("[TesterMenu] '{}' maxed all skills",
		game.m_client_list[client_h]->m_char_name);
}

/// <summary>Tester menu: set level.</summary>
static void tester_set_level(CGame& game, int client_h, int v2)
{
	int target_level = std::clamp(static_cast<int>(v2), 1, game.m_max_level);

	// Traveller anti-hack kicks players at level >= 20 if not in a faction city.
	// Teleport them to their faction city first, or clamp if no faction.
	if (target_level >= 20)
	{
		bool is_traveller =
			(strcmp(game.m_client_list[client_h]->m_location, "elvine") != 0) &&
			(strcmp(game.m_client_list[client_h]->m_location, "elvhunter") != 0) &&
			(strcmp(game.m_client_list[client_h]->m_location, "arehunter") != 0) &&
			(strcmp(game.m_client_list[client_h]->m_location, "aresden") != 0);

		if (is_traveller)
		{
			if (game.m_client_list[client_h]->m_side == 1)
				hb::server::admin::gm_teleport_to(game, client_h, "aresden", -1, -1);
			else if (game.m_client_list[client_h]->m_side == 2)
				hb::server::admin::gm_teleport_to(game, client_h, "elvine", -1, -1);
			else
			{
				target_level = 19;
				game.send_notify_msg(0, client_h, Notify::NoticeMsg, 0, 0, 0, "A traveller cannot go above level 19; join a town first.");
			}
			if (game.m_client_list[client_h] == nullptr) return;
		}
	}

	const bool level_changed = (game.m_client_list[client_h]->m_level != target_level);
	game.m_client_list[client_h]->m_level = target_level;
	game.m_client_list[client_h]->m_exp = game.m_level_exp_table[target_level];
	game.m_client_list[client_h]->m_next_level_exp = game.m_level_exp_table[target_level + 1];

	// Recalculate levelup pool: (level-1)*3 total points, minus points already spent
	int total_stats = game.m_client_list[client_h]->m_str + game.m_client_list[client_h]->m_int
		+ game.m_client_list[client_h]->m_vit + game.m_client_list[client_h]->m_dex
		+ game.m_client_list[client_h]->m_mag + game.m_client_list[client_h]->m_charisma;
	game.m_client_list[client_h]->m_levelup_pool = (target_level - 1) * game.m_levelup_stat_gain - (total_stats - game.m_base_stat_total);
	if (game.m_client_list[client_h]->m_levelup_pool < 0)
		game.m_client_list[client_h]->m_levelup_pool = 0;

	// Clamp HP/MP/SP — check_character_data() kicks if HP > max
	health::limit_to(game, health::player(client_h), hb::server::player_stats::get_max_hp(game, client_h));
	game.m_client_list[client_h]->m_mp = std::min(game.m_client_list[client_h]->m_mp, hb::server::player_stats::get_max_mp(game, client_h));
	game.m_client_list[client_h]->m_sp = std::min(game.m_client_list[client_h]->m_sp, hb::server::player_stats::get_max_sp(game, client_h));
	game.send_notify_msg(0, client_h, Notify::Sp, 0, 0, 0, 0);

	// Match natural level-up notification order (check_level_up)
	game.send_notify_msg(0, client_h, Notify::SuperAttackLeft, 0, 0, 0, 0);
	if (level_changed)
	{
		game.send_notify_msg(0, client_h, Notify::LevelUp, 0, 0, 0, 0);
	}
	game.send_notify_msg(0, client_h, Notify::Exp, 0, 0, 0, 0);
	game.send_notify_msg(0, client_h, Notify::LevelUpPoints, 0, 0, 0, 0);
	hb::logger::log<log_channel::commands>("[TesterMenu] '{}' set level to {} (lu_pool={})",
		game.m_client_list[client_h]->m_char_name, target_level, game.m_client_list[client_h]->m_levelup_pool);
}

/// <summary>Tester menu: teleport to map.</summary>
static void tester_teleport_to_map(CGame& game, int client_h, const char* string)
{
	if (string == nullptr || string[0] == '\0') return;

	if (!hb::server::admin::gm_teleport_to(game, client_h, string, -1, -1))
	{
		game.send_notify_msg(0, client_h, Notify::NoticeMsg, 0, 0, 0, "Teleport failed — map not found.");
	}
	else
	{
		hb::logger::log<log_channel::commands>("[TesterMenu] '{}' teleported to '{}'",
			game.m_client_list[client_h]->m_char_name, string);
	}
}

/// <summary>Tester menu: runs the action the request names (no permission check, the menu is open to all players).</summary>
static void tester_action(CGame& game, int client_h, char* data, std::size_t msg_size)
{
	const auto* req = game.packet_or_refuse<hb::net::PacketRequestTesterCommand>(client_h, data, msg_size);
	if (req == nullptr) return;
	const int v2 = req->v2;
	const std::string text(hb::server::wire_text(req->text));
	const char* string = text.c_str();

	int action_id = req->v1;
	switch (action_id)
	{
	case 0: // Reset stats
		tester_reset_stats(game, client_h);
		break;
	case 1: // Add 100 contribution
		tester_add_contribution(game, client_h);
		break;
	case 2: // Add 100 majestics
		tester_add_majestics(game, client_h);
		break;
	case 3: // Add 100 eks
		tester_add_eks(game, client_h);
		break;
	case 4: // Add 1m gold
		tester_add_gold(game, client_h);
		break;
	case 5: // Add 100 crits
		tester_add_crits(game, client_h);
		break;
	case 6: // Max all skills (only valid skill slots)
		tester_max_skills(game, client_h);
		break;
	case 7: // Set level
		tester_set_level(game, client_h, v2);
		break;
	case 9: // Teleport to map
		tester_teleport_to_map(game, client_h, string);
		break;
	default:
		break;
	}
}

/// <summary>Tester menu: map list.</summary>
static void tester_map_list(CGame& game, int client_h)
{
	if (game.m_client_list[client_h] == nullptr) return;

	hb::net::PacketNotifyTesterMapListResult result{};
	result.header.msg_id = MsgId::Notify;
	result.header.msg_type = Notify::TesterMapListResult;
	result.count = 0;

	for (int i = 0; i < hb::server::config::MaxMaps && result.count < 100; i++)
	{
		if (game.m_map_list[i] == nullptr) continue;
		auto& entry = result.entries[result.count];
		std::memset(entry.name, 0, sizeof(entry.name));
		std::memcpy(entry.name, game.m_map_list[i]->m_name, 10);
		result.count++;
	}

	game.m_client_list[client_h]->m_socket->send_msg(
		reinterpret_cast<char*>(&result), sizeof(result));
	hb::logger::log<log_channel::commands>("[TesterMenu] '{}' requested map list ({} maps)",
		game.m_client_list[client_h]->m_char_name, static_cast<int>(result.count));
}

/// <summary>Tester menu: item search.</summary>
static void tester_item_search(CGame& game, int client_h, char* data, std::size_t msg_size)
{
	if (game.m_client_list[client_h] == nullptr) return;
	const auto* req = game.packet_or_refuse<hb::net::PacketRequestTesterCommand>(client_h, data, msg_size);
	if (req == nullptr) return;
	const std::string text(hb::server::wire_text(req->text));
	const char* string = text.c_str();

	// Empty search = return first 50 items; otherwise filter by substring
	bool has_filter = (string != nullptr && string[0] != '\0');
	char search_lower[64]{};
	if (has_filter)
	{
		std::snprintf(search_lower, sizeof(search_lower), "%s", string);
		for (int i = 0; search_lower[i]; i++)
			search_lower[i] = static_cast<char>(std::tolower(static_cast<unsigned char>(search_lower[i])));
	}

	hb::net::PacketNotifyTesterItemSearchResult result{};
	result.header.msg_id = MsgId::Notify;
	result.header.msg_type = Notify::TesterItemSearchResult;
	result.count = 0;

	for (int i = 0; i < hb::server::config::MaxItemTypes && result.count < 50; i++)
	{
		if (game.m_item_config_list[i] == nullptr) continue;

		if (has_filter)
		{
			char name_lower[64]{};
			std::snprintf(name_lower, sizeof(name_lower), "%s", game.m_item_config_list[i]->m_name);
			for (int j = 0; name_lower[j]; j++)
				name_lower[j] = static_cast<char>(std::tolower(static_cast<unsigned char>(name_lower[j])));

			if (std::strstr(name_lower, search_lower) == nullptr)
				continue;
		}

		auto& entry = result.entries[result.count];
		entry.item_id = static_cast<int16_t>(i);
		entry.effect_type = game.m_item_config_list[i]->m_item_effect_type;
		std::memset(entry.name, 0, sizeof(entry.name));
		std::snprintf(entry.name, sizeof(entry.name), "%s", game.m_item_config_list[i]->m_name);
		result.count++;
	}

	game.m_client_list[client_h]->m_socket->send_msg(
		reinterpret_cast<char*>(&result), sizeof(result));
	hb::logger::log<log_channel::commands>("[TesterMenu] '{}' searched items '{}' ({} results)",
		game.m_client_list[client_h]->m_char_name, has_filter ? string : "(all)", static_cast<int>(result.count));
}

/// <summary>Tester menu: create item.</summary>
static void tester_create_item(CGame& game, int client_h, char* data, std::size_t msg_size)
{
	if (game.m_client_list[client_h] == nullptr) return;
	const auto* req = game.packet_or_refuse<hb::net::PacketRequestTesterCommand>(client_h, data, msg_size);
	if (req == nullptr) return;

	int item_id = static_cast<int>(req->v1);
	uint32_t attribute = static_cast<uint32_t>(req->v2);
	int count = std::clamp(static_cast<int>(req->v3), 1, 10);

	if (item_id < 0 || item_id >= hb::server::config::MaxItemTypes
		|| game.m_item_config_list[item_id] == nullptr)
	{
		game.send_notify_msg(0, client_h, Notify::NoticeMsg, 0, 0, 0, "Invalid item ID.");
		return;
	}

	// Unpack legacy bitmask from tester command into individual fields
	auto prefix_type = static_cast<hb::shared::item::AttributePrefixType>((attribute >> 20) & 0x0F);
	uint8_t prefix_value = static_cast<uint8_t>((attribute >> 16) & 0x0F);
	auto secondary_type = static_cast<hb::shared::item::SecondaryEffectType>((attribute >> 12) & 0x0F);
	uint8_t secondary_value = static_cast<uint8_t>((attribute >> 8) & 0x0F);
	uint8_t enchant_bonus = static_cast<uint8_t>((attribute >> 28) & 0x0F);
	bool custom_made = (attribute & 0x00000001) != 0;

	int created = 0;
	for (int i = 0; i < count; i++)
	{
		CItem* item = new CItem();
		if (!game.m_item_manager->init_item_attr(item, item_id))
		{
			delete item;
			continue;
		}

		item->m_instance.custom_made = custom_made ? 1 : 0;
		item->m_instance.prefix_type = static_cast<uint8_t>(prefix_type);
		item->m_instance.prefix_value = prefix_value;
		item->m_instance.secondary_type = static_cast<uint8_t>(secondary_type);
		item->m_instance.secondary_value = secondary_value;
		item->m_instance.enchant_bonus = enchant_bonus;
		game.m_item_manager->adjust_rare_item_value(item);

		// Set item color based on prefix type — unified palette weapon indices (16-21)
		switch (static_cast<hb::shared::item::AttributePrefixType>(item->m_instance.prefix_type))
		{
		case hb::shared::item::AttributePrefixType::Agile:      item->m_instance.item_color = 16; break;
		case hb::shared::item::AttributePrefixType::Light:       item->m_instance.item_color = 16; break;
		case hb::shared::item::AttributePrefixType::Strong:      item->m_instance.item_color = 16; break;
		case hb::shared::item::AttributePrefixType::Poisoning:   item->m_instance.item_color = 17; break;
		case hb::shared::item::AttributePrefixType::Critical:    item->m_instance.item_color = 18; break;
		case hb::shared::item::AttributePrefixType::Special:     item->m_instance.item_color = 18; break;
		case hb::shared::item::AttributePrefixType::Sharp:       item->m_instance.item_color = 19; break;
		case hb::shared::item::AttributePrefixType::Righteous:   item->m_instance.item_color = 20; break;
		case hb::shared::item::AttributePrefixType::Ancient:     item->m_instance.item_color = 21; break;
		default: break;
		}

		int erase_req = 0;
		if (game.m_item_manager->add_client_item_list(client_h, item, &erase_req))
		{
			game.m_item_manager->send_item_notify_msg(client_h, Notify::ItemObtained, item, 0);
			if (erase_req == 1) delete item;
			created++;
		}
		else
		{
			delete item;
			game.m_item_manager->send_item_notify_msg(client_h, Notify::CannotCarryMoreItem, 0, 0);
			break;
		}
	}

	if (created > 0)
	{
		char buf[128];
		std::snprintf(buf, sizeof(buf), "Created %dx %s (ID: %d)", created, game.m_item_config_list[item_id]->m_name, item_id);
		game.send_notify_msg(0, client_h, Notify::NoticeMsg, 0, 0, 0, buf);
	}
	else
	{
		game.send_notify_msg(0, client_h, Notify::NoticeMsg, 0, 0, 0, "Failed to create item.");
	}

	hb::logger::log<log_channel::commands>("[TesterMenu] '{}' created {}x item ID {} attr=0x{:08X}",
		game.m_client_list[client_h]->m_char_name, created, item_id, attribute);
}

#endif // TESTER_ONLY

/// <summary>Dispatches a CommandCommon request by its msg_type: each sub-type that carries data is read whole as its own protocol 5 struct.</summary>
/// <tags>packet, command common, protocol</tags>
/// <remarks>The envelope is the bare PacketHeader, so the player's tile and direction are the server's own. A struct shorter than its sub-type's is refused (refuse_short_packet, which may delete the client). The case returns at once on a refusal.</remarks>
void dispatch(CGame& game, int client_h, char* data, std::size_t msg_size)
{
	if (game.m_client_list[client_h] == 0) return;
	if (game.m_client_list[client_h]->m_is_init_complete == false) return;
	if (game.m_client_list[client_h]->m_is_killed) return;

	const auto* header = game.packet_or_refuse<hb::net::PacketHeader>(client_h, data, msg_size);
	if (header == nullptr) return;
	const uint16_t command = header->msg_type;

	switch (command) {

	case CommonType::ReqRepairAll:
		game.m_item_manager->request_repair_all_items_handler(client_h);
		break;
	case CommonType::ReqRepairAllConfirm:
		game.m_item_manager->request_repair_all_items_confirm_handler(client_h);
		break;

	case CommonType::CraftItem:
		game.m_crafting_manager->req_create_crafting_handler(client_h, data, msg_size);
		break;

	case CommonType::ReqCreateSlate:
		game.m_item_manager->req_create_slate_handler(client_h, data, msg_size);
		break;

	case CommonType::RequestHuntMode:
		hb::server::player_modes::request_change_play_mode(game, client_h);
		break;

	case CommonType::SummonWarUnit:
	{
		const auto* req = game.packet_or_refuse<hb::net::PacketRequestSummonWarUnit>(client_h, data, msg_size);
		if (req == nullptr) return;
		game.m_war_manager->request_summon_war_unit_handler(client_h, req->unit_type, static_cast<char>(req->guard_mode));
		break;
	}

	case CommonType::RequestMapStatus:
	{
		const auto* req = game.packet_or_refuse<hb::net::PacketRequestCrusadeMap>(client_h, data, msg_size);
		if (req == nullptr) return;
		game.m_war_manager->map_status_handler(client_h, std::string(hb::server::wire_text(req->map_name)).c_str());
		break;
	}

	case CommonType::RequestSelectCrusadeDuty:
	{
		const auto* req = game.packet_or_refuse<hb::net::PacketRequestCrusadeDuty>(client_h, data, msg_size);
		if (req == nullptr) return;
		game.m_war_manager->select_crusade_duty_handler(client_h, req->duty);
		break;
	}

	case CommonType::RequestCancelQuest:
		game.m_quest_manager->cancel_quest_handler(client_h);
		break;

	case CommonType::RequestActivateSpecAbility:
		hb::server::special_event::activate_special_ability_handler(game, client_h);
		break;

	case CommonType::RequestPartyInvite:
	{
		const auto* req = game.packet_or_refuse<hb::net::PacketRequestPartyInvite>(client_h, data, msg_size);
		if (req == nullptr) return;
		game.m_party_manager->join_party_handler(client_h, 1, std::string(hb::server::wire_text(req->name)).c_str());
		break;
	}

	case CommonType::RequestPartyLeave:
		game.m_party_manager->join_party_handler(client_h, 0, nullptr);
		break;

	case CommonType::RequestPartyMembers:
		game.m_party_manager->join_party_handler(client_h, 2, nullptr);
		break;

	case CommonType::GetMagicAbility:
		game.m_magic_manager->get_magic_ability_handler(client_h);
		break;

	case CommonType::BuildItem:
		game.m_item_manager->build_item_handler(client_h, data, msg_size);
		break;

	case CommonType::QuestAccepted:
		game.m_quest_manager->quest_accepted_handler(client_h);
		break;

	case CommonType::cancel_exchange_item:
		game.m_item_manager->cancel_exchange_item(client_h);
		break;

	case CommonType::confirm_exchange_item:
		game.m_item_manager->confirm_exchange_item(client_h);
		break;

	case CommonType::set_exchange_item:
	{
		const auto* req = game.packet_or_refuse<hb::net::PacketRequestItemAmount>(client_h, data, msg_size);
		if (req == nullptr) return;
		game.m_item_manager->set_exchange_item(client_h, req->item_index, req->amount);
		break;
	}

	case CommonType::ReqGetHeroMantle:
	{
		const auto* req = game.packet_or_refuse<hb::net::PacketRequestHeroMantle>(client_h, data, msg_size);
		if (req == nullptr) return;
		game.m_item_manager->get_hero_mantle_handler(client_h, req->item_id);
		break;
	}

	case CommonType::ReqGetOccupyFlag:
		game.m_war_manager->get_occupy_flag_handler(client_h);
		break;

	case CommonType::ReqSetDownSkillIndex:
	{
		const auto* req = game.packet_or_refuse<hb::net::PacketRequestSkillIndex>(client_h, data, msg_size);
		if (req == nullptr) return;
		game.m_skill_manager->set_down_skill_index_handler(client_h, req->skill_index);
		break;
	}

	case CommonType::TalkToNpc:
	{
		const auto* req = game.packet_or_refuse<hb::net::PacketRequestTalkToNpc>(client_h, data, msg_size);
		if (req == nullptr) return;
		game.m_quest_manager->npc_talk_handler(client_h, req->npc_object_id);
		break;
	}

	case CommonType::ReqCreatePortion:
		game.m_crafting_manager->req_create_portion_handler(client_h, data, msg_size);
		break;

	case CommonType::ReqGetFishThisTime:
		game.m_fishing_manager->req_get_fish_this_time_handler(client_h);
		break;

	case CommonType::ReqRepairItemConfirm:
	{
		const auto* req = game.packet_or_refuse<hb::net::PacketRequestItemIndex>(client_h, data, msg_size);
		if (req == nullptr) return;
		game.m_item_manager->req_repair_item_cofirm_handler(client_h, static_cast<char>(req->item_index));
		break;
	}

	case CommonType::ReqRepairItem:
	{
		const auto* req = game.packet_or_refuse<hb::net::PacketRequestRepairQuote>(client_h, data, msg_size);
		if (req == nullptr) return;
		game.m_item_manager->req_repair_item_handler(client_h, static_cast<char>(req->item_index), req->npc_object_id);
		break;
	}

	case CommonType::ReqSellItemConfirm:
	{
		const auto* req = game.packet_or_refuse<hb::net::PacketRequestItemAmount>(client_h, data, msg_size);
		if (req == nullptr) return;
		game.m_item_manager->req_sell_item_confirm_handler(client_h, static_cast<char>(req->item_index), req->amount);
		break;
	}

	case CommonType::ReqSellItem:
	{
		const auto* req = game.packet_or_refuse<hb::net::PacketRequestSellQuote>(client_h, data, msg_size);
		if (req == nullptr) return;
		game.m_item_manager->req_sell_item_handler(client_h, static_cast<char>(req->item_index), req->amount,
			req->npc_object_id);
		break;
	}

	case CommonType::ReqUseSkill:
	{
		const auto* req = game.packet_or_refuse<hb::net::PacketRequestSkillIndex>(client_h, data, msg_size);
		if (req == nullptr) return;
		game.m_skill_manager->use_skill_handler(client_h, req->skill_index);
		break;
	}

	case CommonType::ReqUseItem:
	{
		const auto* req = game.packet_or_refuse<hb::net::PacketRequestUseItem>(client_h, data, msg_size);
		if (req == nullptr) return;
		game.m_item_manager->use_item_handler(client_h, req->item_index, req->target_x, req->target_y, req->dest_item_index);
		break;
	}

	case CommonType::ReqGetRewardMoney:
		game.m_loot_manager->get_reward_money_handler(client_h);
		break;

	case CommonType::ItemDrop:
	{
		const auto* req = game.packet_or_refuse<hb::net::PacketRequestItemAmount>(client_h, data, msg_size);
		if (req == nullptr) return;
		game.m_item_manager->drop_item_handler(client_h, req->item_index, req->amount, nullptr, true);
		break;
	}

	case CommonType::equip_item:
	{
		const auto* req = game.packet_or_refuse<hb::net::PacketRequestItemIndex>(client_h, data, msg_size);
		if (req == nullptr) return;
		game.m_item_manager->equip_item_handler(client_h, req->item_index);
		break;
	}

	case CommonType::ReqPurchaseItem:
	{
		const auto* req = game.packet_or_refuse<hb::net::PacketRequestPurchaseItem>(client_h, data, msg_size);
		if (req == nullptr) return;
		game.m_item_manager->request_purchase_item_handler(client_h, req->quantity, req->item_id, req->npc_object_id);
		break;
	}

	case CommonType::ReqStudyMagic:
		request_study_magic(game, client_h, data, msg_size);
		break;

	case CommonType::GiveItemToChar:
	{
		const auto* req = game.packet_or_refuse<hb::net::PacketRequestGiveItem>(client_h, data, msg_size);
		if (req == nullptr) return;
		game.m_item_manager->give_item_handler(client_h, req->item_index, req->amount, req->target_object_id);
		break;
	}

	case CommonType::ExchangeItemToChar:
	{
		const auto* req = game.packet_or_refuse<hb::net::PacketRequestGiveItem>(client_h, data, msg_size);
		if (req == nullptr) return;
		game.m_item_manager->exchange_item_handler(client_h, req->item_index, req->amount, req->target_object_id);
		break;
	}

	case CommonType::ReleaseItem:
	{
		const auto* req = game.packet_or_refuse<hb::net::PacketRequestItemIndex>(client_h, data, msg_size);
		if (req == nullptr) return;
		game.m_item_manager->release_item_handler(client_h, req->item_index, true);
		break;
	}

	case CommonType::ToggleCombatMode:
		hb::server::player_modes::toggle_combat_mode_handler(game, client_h);
		break;

	case CommonType::Magic:
		request_cast_magic(game, client_h, data, msg_size);
		break;

	case CommonType::ToggleSafeAttackMode:
		hb::server::player_modes::toggle_safe_attack_mode_handler(game, client_h);
		break;

	case CommonType::UpgradeItem:
	{
		const auto* req = game.packet_or_refuse<hb::net::PacketRequestItemIndex>(client_h, data, msg_size);
		if (req == nullptr) return;
		game.m_item_manager->request_item_upgrade_handler(client_h, req->item_index);
		break;
	}

	case CommonType::RequestAcceptJoinParty:
		request_accept_join_party(game, client_h, data, msg_size);
		break;

#ifdef TESTER_ONLY
	// TESTER MENU — all tester handlers
	case CommonType::TesterAction:
		tester_action(game, client_h, data, msg_size);
		break;

	case CommonType::TesterMapList:
		tester_map_list(game, client_h);
		break;

	case CommonType::TesterItemSearch:
		tester_item_search(game, client_h, data, msg_size);
		break;

	case CommonType::TesterCreateItem:
		tester_create_item(game, client_h, data, msg_size);
		break;
#endif // TESTER_ONLY

	default:
		hb::logger::log("Unknown message: 0x{:X}", command);
		break;
	}
}

} // namespace hb::server::client_common_handler
