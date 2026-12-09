// bot_character.cpp: the character model and its message parser. Notes: bot_character.h.

#include "bot_character.h"
#include "bot_game_data.h"
#include "bot_log_channels.h"
#include "bot_planner.h"
#include "bot_reports.h"
#include "bot_wire.h"
#include "game/magic_types.h"
#include "item/item_enums.h"
#include "bot_thoughts.h"
#include "log.h"
#include "net_messages.h"
#include "packet/shared_packets.h"
#include <algorithm>
#include <array>
#include <cstring>
#include <format>
#include <set>
#include <utility>

namespace hb::bot_host
{

namespace net = hb::shared::net;
namespace limits = hb::shared::limits;

/// <summary>A slot index from the wire, or -1 when it is outside the bag.</summary>
static int bag_index(int index)
{
	return index >= 0 && index < limits::MaxItems ? index : -1;
}

item_slot item_slot::from_wire(const hb::net::PacketItemInstance& item)
{
	item_slot slot;
	slot.item_id = item.item_id;
	slot.count = item.count;
	slot.durability = item.cur_durability;
	slot.color = item.item_color;
	slot.special_value1 = item.special_effect_value1;
	slot.special_value2 = item.special_effect_value2;
	slot.custom_made = item.custom_made;
	slot.prefix_type = item.prefix_type;
	slot.prefix_value = item.prefix_value;
	slot.secondary_type = item.secondary_type;
	slot.secondary_value = item.secondary_value;
	slot.enchant_bonus = item.enchant_bonus;
	return slot;
}

std::string attribute_note(const item_slot& slot)
{
	// attribute_prefix_types and attribute_secondary_types, by id
	static constexpr std::array<std::string_view, 13> prefixes{"", "Critical", "Poisoning", "Righteous", "Reserved", "Agile", "Light", "Sharp",
		"Strong", "Ancient", "Special", "ManaConverting", "CritChance"};
	static constexpr std::array<std::string_view, 13> secondaries{"", "PoisonResistance", "HittingProb", "DefenseRatio", "HPRecovery", "SPRecovery",
		"MPRecovery", "MagicResistance", "PhysicalAbsorb", "MagicAbsorb", "ConsecutiveAttack", "ExperienceBonus", "GoldBonus"};
	const auto name = [](const std::array<std::string_view, 13>& table, int type)
	{
		return type > 0 && type < static_cast<int>(table.size()) ? std::string(table[static_cast<std::size_t>(type)]) : std::format("type {}", type);
	};
	std::string note;
	if (slot.prefix_type != 0) note = std::format("{} {}", name(prefixes, slot.prefix_type), slot.prefix_value);
	if (slot.secondary_type != 0) note += std::format("{}{} {}", note.empty() ? "" : ", ", name(secondaries, slot.secondary_type), slot.secondary_value);
	return note.empty() ? note : std::format(" [{}]", note);
}

bool same_item(const item_slot& a, const item_slot& b)
{
	return a.item_id == b.item_id && a.prefix_type == b.prefix_type && a.prefix_value == b.prefix_value && a.secondary_type == b.secondary_type
		&& a.secondary_value == b.secondary_value;
}

bool remembered(const std::vector<item_slot>& items, const item_slot& slot)
{
	return std::any_of(items.begin(), items.end(), [&slot](const item_slot& item) { return same_item(item, slot); });
}

std::uint64_t bot_character::gold() const
{
	std::uint64_t total = 0;
	for (const item_slot& slot : bag)
	{
		if (slot.item_id == hb::shared::item::ItemId::Gold) total += slot.count;
	}
	return total;
}

int bot_character::bag_used() const
{
	return static_cast<int>(std::count_if(bag.begin(), bag.end(), [](const item_slot& slot) { return !slot.empty(); }));
}

int bot_character::bank_used() const
{
	return static_cast<int>(std::count_if(bank.begin(), bank.end(), [](const item_slot& slot) { return !slot.empty(); }));
}

std::vector<int> bot_character::equipped_slots() const
{
	std::vector<int> slots;
	for (std::size_t i = 0; i < bag.size(); ++i)
	{
		if (!bag[i].empty() && bag[i].equipped) slots.push_back(static_cast<int>(i));
	}
	return slots;
}

int bot_character::known_spells() const
{
	return static_cast<int>(std::count_if(magic_mastery.begin(), magic_mastery.end(), [](std::uint8_t known) { return known != 0; }));
}

std::string bot_character::side() const
{
	if (location.starts_with("are")) return "aresden";
	if (location.starts_with("elv")) return "elvine";
	return "none";
}

std::string bot_character::summary() const
{
	std::string items;
	for (std::size_t i = 0; i < bag.size(); ++i)
	{
		const item_slot& slot = bag[i];
		if (slot.empty()) continue;
		items += std::format("{}{}:{}x{}{}", items.empty() ? "" : " ", i, slot.item_id, slot.count, slot.equipped ? "*" : "");
	}
	int skills = 0;
	for (std::uint8_t value : skill_mastery) skills += value != 0 ? 1 : 0;
	return std::format("level {} exp {} pool {} str {} vit {} dex {} int {} mag {} chr {} hp {}/{} mp {}/{} sp {}/{} hunger {} gold {} location {} "
		"combat {} bag {} [{}] bank {} spells {} skills {}", level, exp, stat_points, stats.str, stats.vit, stats.dex, stats.intel, stats.mag,
		stats.chr, hp, max_hp, mp, max_mp, sp, max_sp, hunger, gold(), location.empty() ? "?" : location, combat_mode_text(), bag_used(),
		items, bank_used(), known_spells(), skills);
}

character_parser::character_parser(bot_character& character, const game_data& data, std::string account)
	: m_character(character)
	, m_data(data)
	, m_account(std::move(account))
{
}

void character_parser::apply(const char* data, std::size_t size)
{
	const auto* header = hb::net::PacketCast<hb::net::PacketHeader>(data, size);
	if (!header) return;
	const std::uint16_t code = header->msg_type;
	switch (header->msg_id)
	{
	case net::MsgId::PlayerCharacterContents: on_character_contents(data, size); return;
	case net::MsgId::PlayerItemListContents:  on_item_list(data, size); return;
	case net::MsgId::ResponseInitData:        on_init_data(data, size); return;
	case net::MsgId::ResponseCivilRight:      on_civil_right(code, data, size); return;
	case net::MsgId::ResponseRetrieveItem:    on_retrieve_item(code, data, size); return;
	case net::MsgId::ResponseTeleportList:    on_teleport_list(code, data, size); return;
	case net::MsgId::ResponseChargedTeleport: on_charged_teleport(code, data, size); return;
	case net::MsgId::Notify:                  on_notify(code, data, size); return;
	case MSGID_RESPONSE_SHOP_CONTENTS:        on_shop_contents(data, size); return;
	default:                                  return;
	}
}

void character_parser::on_notify(std::uint16_t code, const char* data, std::size_t size)
{
	switch (code)
	{
	case net::Notify::Mp:                     on_mp(data, size); return;
	case net::Notify::Sp:                     on_sp(data, size); return;
	case net::Notify::Exp:                    on_exp(data, size); return;
	case net::Notify::LevelUp:
	case net::Notify::SettingSuccess:
	case net::Notify::StateChangeSuccess:
	case net::Notify::ForceStatRefresh:       on_stat_snapshot(code, data, size); return;
	case net::Notify::LevelUpPoints:          on_level_up_points(data, size); return;
	case net::Notify::ForceMasteryRefresh:    on_mastery_snapshot(data, size); return;
	case net::Notify::Skill:                  on_skill(data, size); return;
	case net::Notify::SuperAttackLeft:        on_super_attack_left(data, size); return;
	case net::Notify::Hunger:                 on_hunger(data, size); return;
	case net::Notify::MagicStudySuccess:      on_magic_learned(data, size); return;
	case net::Notify::ItemObtained:           on_item_gained(data, size); return;
	case net::Notify::ItemObtainedBulk:       on_items_gained(data, size); return;
	case net::Notify::ItemPurchased:          on_item_bought(data, size); return;
	case net::Notify::set_item_count:         on_item_count(data, size); return;
	case net::Notify::ItemDepletedEraseItem:  on_item_depleted(data, size); return;
	case net::Notify::DropItemFinEraseItem:   on_item_dropped(data, size); return;
	case net::Notify::GiveItemFinEraseItem:   on_item_given(data, size); return;
	case net::Notify::ItemReleased:           on_item_released(data, size); return;
	case net::Notify::CurDurability:          on_durability(data, size); return;
	case net::Notify::ItemDurabilityEnd:      on_item_broken(data, size); return;
	case net::Notify::ItemToBank:             on_item_banked(data, size); return;
	case net::Notify::ItemPosList:            on_item_positions(data, size); return;
	case net::Notify::SettingFailed:          on_counted(m_character.settings_failed, data, size, code); return;
	case net::Notify::MagicStudyFail:         on_counted(m_character.study_failed, data, size, code); return;
	case net::Notify::SpellInterrupted:       on_counted(m_character.spells_interrupted, data, size, code); return;
	case net::Notify::CannotCarryMoreItem:    on_refused(m_character.cannot_carry, data, size, code, "cannot_carry"); return;
	case net::Notify::NotEnoughGold:          on_refused(m_character.not_enough_gold, data, size, code, "not_enough_gold"); return;
	case net::Notify::ItemSold:               on_counted(m_character.items_sold, data, size, code); return;
	case net::Notify::CannotSellItem:         on_refused(m_character.cannot_sell, data, size, code, "cannot_sell"); return;
	case net::Notify::CannotRepairItem:       on_counted(m_character.cannot_repair, data, size, code); return;
	case net::Notify::RepairItemPrice:        on_repair_quote(data, size); return;
	case net::Notify::ItemRepaired:           on_item_repaired(data, size); return;
	case net::Notify::SkillTrainSuccess:      on_skill_trained(data, size); return;
	case net::Notify::TravelerLimitedLevel:   m_character.traveller_capped = true; return;
	case net::Notify::MagicEffectOn:
	case net::Notify::MagicEffectOff:         on_magic_effect(code, data, size); return;
	case net::Notify::NoticeMsg:              on_notice(data, size); return;
	case net::Notify::Killed:                 on_killed(); return;
	case net::Notify::PkPenalty:              on_pk_penalty(data, size); return;
	default:                                  return;
	}
}

void character_parser::on_pk_penalty(const char* data, std::size_t size)
{
	const auto* penalty = hb::net::PacketCast<hb::net::PacketNotifyPKpenalty>(data, size);
	if (!penalty) return malformed(net::MsgId::Notify, net::Notify::PkPenalty, size);
	m_character.pk_count = static_cast<int>(penalty->pk_count);
}

void character_parser::on_character_contents(const char* data, std::size_t size)
{
	const auto* contents = hb::net::PacketCast<hb::net::PacketResponsePlayerCharacterContents>(data, size);
	if (!contents) return malformed(net::MsgId::PlayerCharacterContents, 0, size);
	m_character.level = contents->level;
	m_character.stats = {contents->str, contents->vit, contents->dex, contents->intel, contents->mag, contents->chr};
	m_character.stat_points = contents->lu_point;
	m_character.exp = contents->exp;
	m_character.mp = contents->mp;
	m_character.sp = contents->sp;
	m_character.location = read_fixed(contents->location);
	m_character.pk_count = contents->pk_count;
	m_character.max_stat_value = contents->max_stats;
	m_character.max_level = contents->max_level;
	m_character.max_bank_items = contents->max_bank_items;
	m_character.super_attack_left = contents->super_attack_left;
	m_character.have_contents = true;
	update_maxima();
}

void character_parser::on_item_list(const char* data, std::size_t size)
{
	// The message is the item list header, the bag entries, the bank header, the bank entries, then the mastery (packet_response.h);
	// each offset is checked before it is read, as the client's init_item_list does
	const auto* header = hb::net::PacketCast<hb::net::PacketResponseItemListHeader>(data, size);
	if (!header || header->item_count > limits::MaxItems) return malformed(net::MsgId::PlayerItemListContents, 0, size);
	const std::size_t bag_count = header->item_count;
	const std::size_t bank_offset = sizeof(hb::net::PacketResponseItemListHeader) + bag_count * sizeof(hb::net::PacketItemListEntry);
	const auto* bank_header = size >= bank_offset
		? hb::net::PacketCast<hb::net::PacketResponseBankItemListHeader>(data + bank_offset, size - bank_offset) : nullptr;
	if (!bank_header || bank_header->bank_item_count > limits::MaxBankItems) return malformed(net::MsgId::PlayerItemListContents, 0, size);
	const std::size_t bank_count = bank_header->bank_item_count;
	const std::size_t mastery_offset = bank_offset + sizeof(hb::net::PacketResponseBankItemListHeader)
		+ bank_count * sizeof(hb::net::PacketBankListEntry);
	if (size < mastery_offset + sizeof(hb::net::PacketResponseMasteryData)) return malformed(net::MsgId::PlayerItemListContents, 0, size);

	// Resent on every map change: the lists are replaced whole
	m_character.bag.fill({});
	const auto* entries = reinterpret_cast<const hb::net::PacketItemListEntry*>(data + sizeof(hb::net::PacketResponseItemListHeader));
	for (std::size_t i = 0; i < bag_count; ++i)
	{
		m_character.bag[i] = item_slot::from_wire(entries[i].item);
		m_character.bag[i].equipped = entries[i].is_equipped != 0;
	}
	m_character.bank.clear();
	const auto* bank_entries = reinterpret_cast<const hb::net::PacketBankListEntry*>(data + bank_offset
		+ sizeof(hb::net::PacketResponseBankItemListHeader));
	for (std::size_t i = 0; i < bank_count; ++i) m_character.bank.push_back(item_slot::from_wire(bank_entries[i].item));

	const auto* mastery = reinterpret_cast<const hb::net::PacketResponseMasteryData*>(data + mastery_offset);
	for (std::size_t i = 0; i < m_character.magic_mastery.size(); ++i) m_character.magic_mastery[i] = static_cast<std::uint8_t>(mastery->magic_mastery[i]);
	for (std::size_t i = 0; i < m_character.skill_mastery.size(); ++i) m_character.skill_mastery[i] = mastery->skill_mastery[i];
	m_character.have_items = true;
}

void character_parser::on_init_data(const char* data, std::size_t size)
{
	const auto* init = hb::net::PacketCast<hb::net::PacketResponseInitDataHeader>(data, size);
	if (!init) return malformed(net::MsgId::ResponseInitData, 0, size);
	// cur_location is the map's town, not the character's citizenship: location stays as contents and civil right say
	m_character.combat_mode = init->appearance.is_walking;
	// Player types 1-3 are male, 4-6 female (item_manager.cpp equip_item_handler's gender check)
	const int type = init->player_type;
	m_character.gender = type >= 1 && type <= 3 ? 1 : type >= 4 && type <= 6 ? 2 : 0;
}

void character_parser::on_civil_right(std::uint16_t code, const char* data, std::size_t size)
{
	// 1 joined, 0 refused (client network_messages_player.cpp); either way the body is the character's location as the server holds it
	// (player_progression.cpp request_civil_right_handler), so a refusal corrects a stale view too
	const auto* civil = hb::net::PacketCast<hb::net::PacketResponseCivilRight>(data, size);
	if (!civil) return malformed(net::MsgId::ResponseCivilRight, code, size);
	m_character.location = read_fixed(civil->location);
	if (code == 1)
	{
		hb::logger::log<hb::log_channel::brain>("{}: joined {}", m_account, m_character.location);
		return;
	}
	++m_character.civil_refused;
	hb::logger::warn<hb::log_channel::brain>("{}: citizenship refused (level {}, location {})", m_account, m_character.level, m_character.location);
}

void character_parser::on_teleport_list(std::uint16_t code, const char* data, std::size_t size)
{
	const auto* header = hb::net::PacketCast<hb::net::PacketResponseTeleportListHeader>(data, size);
	if (!header || header->count < 0) return malformed(net::MsgId::ResponseTeleportList, code, size);
	const std::size_t count = static_cast<std::size_t>(header->count);
	if (size < sizeof(*header) + count * sizeof(hb::net::PacketResponseTeleportListEntry))
	{
		return malformed(net::MsgId::ResponseTeleportList, code, size);
	}
	m_character.teleport_offers.clear();
	for (std::size_t i = 0; i < count; ++i)
	{
		hb::net::PacketResponseTeleportListEntry entry{};
		std::memcpy(&entry, data + sizeof(*header) + i * sizeof(entry), sizeof(entry));
		m_character.teleport_offers.push_back(entry.index);
	}
	++m_character.teleport_lists;
}

void character_parser::on_charged_teleport(std::uint16_t code, const char* data, std::size_t size)
{
	const auto* reply = hb::net::PacketCast<hb::net::PacketResponseChargedTeleport>(data, size);
	if (!reply) return malformed(net::MsgId::ResponseChargedTeleport, code, size);
	if (code != net::MsgType::Reject) return;
	++m_character.charged_refused;
	m_character.charged_refusal = reply->reason;
	// Reasons 1-7 are documented rules the bot should have checked first (level, hunter, neutral, criminal, side, gold, heldenian): its
	// own fault. Any other reason is one the server should not send
	const int reason = reply->reason;
	note_refusal(m_account, reason >= 1 && reason <= 7 ? report_kind::bot_bug : report_kind::game_bug, std::format("charged_teleport_{}", reason),
		std::format("asked for a charged teleport at level {} with {} gold", m_character.level, m_character.gold()),
		std::format("ResponseChargedTeleport Reject, reason {}", reason));
}

void character_parser::on_retrieve_item(std::uint16_t code, const char* data, std::size_t size)
{
	if (code == net::MsgType::Reject)
	{
		++m_character.retrieves_refused;
		note_refusal(m_account, report_kind::game_bug, "retrieve", "asked the warehouse for an item", "ResponseRetrieveItem Reject");
		return;
	}
	const auto* retrieved = hb::net::PacketCast<hb::net::PacketResponseRetrieveItem>(data, size);
	if (!retrieved) return malformed(net::MsgId::ResponseRetrieveItem, code, size);
	++m_character.retrieves;
	const std::size_t bank_slot = retrieved->bank_index;
	const int slot = bag_index(retrieved->item_index);
	if (slot < 0 || bank_slot >= m_character.bank.size() || m_character.bank[bank_slot].empty()) return;

	// As the client (retrieve_item_handler): a stackable joins the bag slot the server named; anything else moves into it.
	// An item with no config row counts as stackable, as there.
	const item_info* info = m_data.item(m_character.bank[bank_slot].item_id);
	const bool stackable = !info || info->stackable;
	item_slot& target = m_character.bag[static_cast<std::size_t>(slot)];
	if (!stackable || target.empty())
	{
		if (!target.empty()) return;   // the lists agree again at the next item list
		target = m_character.bank[bank_slot];
		target.equipped = false;
	}
	m_character.bank.erase(m_character.bank.begin() + static_cast<std::ptrdiff_t>(bank_slot));
}

void character_parser::on_mp(const char* data, std::size_t size)
{
	const auto* notify = hb::net::PacketCast<hb::net::PacketNotifyMP>(data, size);
	if (!notify) return malformed(net::MsgId::Notify, net::Notify::Mp, size);
	const int mp = static_cast<int>(notify->mp);
	if (mp < m_character.mp) ++m_character.mp_falls;   // a cast paid (player_magic_finish sends Mp after it takes the mana)
	m_character.mp = mp;
}

void character_parser::on_sp(const char* data, std::size_t size)
{
	const auto* notify = hb::net::PacketCast<hb::net::PacketNotifySP>(data, size);
	if (!notify) return malformed(net::MsgId::Notify, net::Notify::Sp, size);
	m_character.sp = static_cast<int>(notify->sp);
}

void character_parser::on_exp(const char* data, std::size_t size)
{
	const auto* notify = hb::net::PacketCast<hb::net::PacketNotifyExp>(data, size);
	if (!notify) return malformed(net::MsgId::Notify, net::Notify::Exp, size);
	m_character.exp = notify->exp;
}

void character_parser::on_stat_snapshot(std::uint16_t code, const char* data, std::size_t size)
{
	const auto* snapshot = hb::net::PacketCast<hb::net::PacketNotifyStatSnapshot>(data, size);
	if (!snapshot) return malformed(net::MsgId::Notify, code, size);
	const int level_before = m_character.level;
	m_character.level = snapshot->level;
	m_character.stats = {snapshot->str, snapshot->vit, snapshot->dex, snapshot->intel, snapshot->mag, snapshot->chr};
	m_character.stat_points = snapshot->levelup_points;
	m_character.attack_delay = snapshot->attack_delay;
	m_character.attack_delay_weapon = equipped_weapon(m_data, m_character);
	if (code == net::Notify::LevelUp)
	{
		m_character.exp = 0;   // the Exp notify that follows carries the remainder (client HandleLevelUp)
		m_last_level_up_ms = now_ms();
		// Gold as it stands now: the level-up gold (HH-0659) comes as its own ItemObtained, so the next line's gold shows it
		hb::logger::log<hb::log_channel::brain>("{}: level {} -> {}, {} points to spend, gold {}", m_account, level_before, m_character.level,
			m_character.stat_points, m_character.gold());
	}
	update_maxima();
}

void character_parser::on_level_up_points(const char* data, std::size_t size)
{
	const auto* notify = hb::net::PacketCast<hb::net::PacketNotifyLevelUpPoints>(data, size);
	if (!notify) return malformed(net::MsgId::Notify, net::Notify::LevelUpPoints, size);
	m_character.stat_points = notify->lu_point;
}

void character_parser::on_mastery_snapshot(const char* data, std::size_t size)
{
	const auto* snapshot = hb::net::PacketCast<hb::net::PacketNotifyMasterySnapshot>(data, size);
	if (!snapshot) return malformed(net::MsgId::Notify, net::Notify::ForceMasteryRefresh, size);
	std::copy(std::begin(snapshot->magic_mastery), std::end(snapshot->magic_mastery), m_character.magic_mastery.begin());
	std::copy(std::begin(snapshot->skill_mastery), std::end(snapshot->skill_mastery), m_character.skill_mastery.begin());
}

void character_parser::on_skill(const char* data, std::size_t size)
{
	const auto* notify = hb::net::PacketCast<hb::net::PacketNotifySkill>(data, size);
	if (!notify || notify->skill_index >= m_character.skill_mastery.size()) return malformed(net::MsgId::Notify, net::Notify::Skill, size);
	m_character.skill_mastery[notify->skill_index] = static_cast<std::uint8_t>(std::min<int>(notify->skill_value, 255));
}

void character_parser::on_super_attack_left(const char* data, std::size_t size)
{
	const auto* notify = hb::net::PacketCast<hb::net::PacketNotifySuperAttackLeft>(data, size);
	if (!notify) return malformed(net::MsgId::Notify, net::Notify::SuperAttackLeft, size);
	m_character.super_attack_left = std::max<int>(notify->left, 0);
}

void character_parser::on_hunger(const char* data, std::size_t size)
{
	const auto* notify = hb::net::PacketCast<hb::net::PacketNotifyHunger>(data, size);
	if (!notify) return malformed(net::MsgId::Notify, net::Notify::Hunger, size);
	m_character.hunger = notify->hunger;
}

void character_parser::on_magic_learned(const char* data, std::size_t size)
{
	const auto* notify = hb::net::PacketCast<hb::net::PacketNotifyMagicStudySuccess>(data, size);
	if (!notify || notify->magic_id >= m_character.magic_mastery.size()) return malformed(net::MsgId::Notify, net::Notify::MagicStudySuccess, size);
	m_character.magic_mastery[notify->magic_id] = 1;
	const magic_info* magic = m_data.magic(notify->magic_id);
	hb::logger::log<hb::log_channel::brain>("{}: learned {}", m_account, magic ? magic->name : std::format("magic {}", notify->magic_id));
}

void character_parser::on_item_gained(const char* data, std::size_t size)
{
	const auto* notify = hb::net::PacketCast<hb::net::PacketNotifyItemGained>(data, size);
	if (!notify) return malformed(net::MsgId::Notify, net::Notify::ItemObtained, size);
	const item_slot gained = item_slot::from_wire(notify->item);
	place(gained, true);
	++m_character.items_obtained;
	// HH-0770: the "picks up" line is written before the item exists; its attributes come here
	if (gained.prefix_type != 0 || gained.secondary_type != 0)
	{
		const item_info* info = m_data.item(gained.item_id);
		hb::logger::log<hb::log_channel::brain>("{}: obtains {}{}", m_account, info ? info->name : std::format("item {}", gained.item_id), attribute_note(gained));
	}
	// The level-up gold (HH-0659, give_level_up_gold) follows its LevelUp at once, as an ItemObtained of gold
	if (notify->item.item_id == hb::shared::item::ItemId::Gold && m_last_level_up_ms && now_ms() - *m_last_level_up_ms <= level_up_gold_window_ms)
	{
		const std::uint64_t count = notify->item.count;   // a copy: std::format cannot bind a packed field
		hb::logger::log<hb::log_channel::brain>("{}: level-up gold +{} at level {} (gold now {})", m_account, count, m_character.level,
			m_character.gold());
		m_last_level_up_ms.reset();
	}
}

void character_parser::on_items_gained(const char* data, std::size_t size)
{
	const auto* notify = hb::net::PacketCast<hb::net::PacketNotifyItemsGained>(data, size);
	if (!notify) return malformed(net::MsgId::Notify, net::Notify::ItemObtainedBulk, size);
	// Each copy takes its own slot, no stack merge, until the bag is full (client HandleItemObtainedBulk)
	const item_slot item = item_slot::from_wire(notify->item);
	const int copies = std::min<int>(notify->item_count, limits::MaxItems);
	for (int n = 0; n < copies; ++n)
	{
		if (place(item, false) < 0) break;
	}
}

void character_parser::on_item_bought(const char* data, std::size_t size)
{
	const auto* notify = hb::net::PacketCast<hb::net::PacketNotifyItemBought>(data, size);
	if (!notify) return malformed(net::MsgId::Notify, net::Notify::ItemPurchased, size);
	place(item_slot::from_wire(notify->item), true);
	++m_character.items_bought;
}

void character_parser::on_item_count(const char* data, std::size_t size)
{
	const auto* notify = hb::net::PacketCast<hb::net::PacketNotifySetItemCount>(data, size);
	const int slot = notify ? bag_index(notify->item_index) : -1;
	if (slot < 0) return malformed(net::MsgId::Notify, net::Notify::set_item_count, size);
	item_slot& item = m_character.bag[static_cast<std::size_t>(slot)];
	if (!item.empty()) item.count = notify->count;
	if (notify->notify == hb::net::item_count_reply::use_refused)
	{
		++m_character.uses_refused;
		note_refusal(m_account, report_kind::bot_bug, "use_refused", std::format("used the item in bag slot {} ({} HP, {} MP)", slot,
			m_character.hp, m_character.mp), "set_item_count use_refused: the use would do nothing, the item stays (d-131)");
	}
}

void character_parser::on_item_depleted(const char* data, std::size_t size)
{
	const auto* notify = hb::net::PacketCast<hb::net::PacketNotifyItemDepletedEraseItem>(data, size);
	if (!notify) return malformed(net::MsgId::Notify, net::Notify::ItemDepletedEraseItem, size);
	erase_slot(notify->item_index);
	if (notify->use_result != 0) ++m_character.items_used;   // 1 when a use spent it (item_manager.cpp item_deplete_handler)
}

void character_parser::on_item_dropped(const char* data, std::size_t size)
{
	const auto* notify = hb::net::PacketCast<hb::net::PacketNotifyDropItemFinEraseItem>(data, size);
	if (!notify) return malformed(net::MsgId::Notify, net::Notify::DropItemFinEraseItem, size);
	erase_slot(notify->item_index);
}

void character_parser::on_item_given(const char* data, std::size_t size)
{
	const auto* notify = hb::net::PacketCast<hb::net::PacketNotifyGiveItemFinEraseItem>(data, size);
	if (!notify) return malformed(net::MsgId::Notify, net::Notify::GiveItemFinEraseItem, size);
	erase_slot(notify->item_index);
}

void character_parser::on_item_released(const char* data, std::size_t size)
{
	const auto* notify = hb::net::PacketCast<hb::net::PacketNotifyItemSlot>(data, size);
	const int slot = notify ? bag_index(notify->item_index) : -1;
	if (slot < 0) return malformed(net::MsgId::Notify, net::Notify::ItemReleased, size);
	m_character.bag[static_cast<std::size_t>(slot)].equipped = false;
}

void character_parser::on_durability(const char* data, std::size_t size)
{
	const auto* notify = hb::net::PacketCast<hb::net::PacketNotifyCurDurability>(data, size);
	const int slot = notify ? bag_index(notify->item_index) : -1;
	if (slot < 0) return malformed(net::MsgId::Notify, net::Notify::CurDurability, size);
	m_character.bag[static_cast<std::size_t>(slot)].durability = notify->cur_durability;
}

void character_parser::on_item_broken(const char* data, std::size_t size)
{
	const auto* notify = hb::net::PacketCast<hb::net::PacketNotifyItemSlot>(data, size);
	const int slot = notify ? bag_index(notify->item_index) : -1;
	if (slot < 0) return malformed(net::MsgId::Notify, net::Notify::ItemDurabilityEnd, size);
	item_slot& item = m_character.bag[static_cast<std::size_t>(slot)];
	item.equipped = false;
	item.durability = 0;
	hb::logger::log<hb::log_channel::brain>("{}: item {} in bag slot {} broke", m_account, item.item_id, slot);
}

void character_parser::on_item_banked(const char* data, std::size_t size)
{
	const auto* notify = hb::net::PacketCast<hb::net::PacketNotifyItemBanked>(data, size);
	if (!notify || notify->bank_index >= limits::MaxBankItems) return malformed(net::MsgId::Notify, net::Notify::ItemToBank, size);
	const std::size_t index = notify->bank_index;
	if (index >= m_character.bank.size()) m_character.bank.resize(index + 1);
	item_slot& slot = m_character.bank[index];
	// As the client (HandleItemToBank): an empty slot takes it; an occupied one is refreshed only when is_new is 0
	if (slot.empty() || notify->is_new == 0) slot = item_slot::from_wire(notify->item);
	if (notify->is_new != 0) ++m_character.items_banked;
}

void character_parser::on_shop_contents(const char* data, std::size_t size)
{
	const auto* header = hb::net::PacketCast<hb::net::PacketShopResponseHeader>(data, size);
	if (!header || size < sizeof(*header) + std::size_t{header->itemCount} * sizeof(hb::net::PacketShopItem))
	{
		return malformed(MSGID_RESPONSE_SHOP_CONTENTS, 0, size);
	}
	const auto* sold = reinterpret_cast<const hb::net::PacketShopItem*>(data + sizeof(*header));
	m_character.shop_items.clear();
	for (std::size_t i = 0; i < header->itemCount; ++i) m_character.shop_items.emplace_back(sold[i].item_id, sold[i].made_plus);
	m_character.shop_npc = header->npcConfigId;
	++m_character.shop_replies;
}

void character_parser::on_repair_quote(const char* data, std::size_t size)
{
	const auto* quote = hb::net::PacketCast<hb::net::PacketNotifyRepairQuote>(data, size);
	if (!quote) return malformed(net::MsgId::Notify, net::Notify::RepairItemPrice, size);
	m_character.repair_quote_slot = quote->item_index;
	m_character.repair_quote_price = static_cast<int>(quote->price);
	++m_character.repair_quotes;
}

void character_parser::on_item_repaired(const char* data, std::size_t size)
{
	const auto* notify = hb::net::PacketCast<hb::net::PacketNotifyItemRepaired>(data, size);
	const int slot = notify ? bag_index(static_cast<int>(notify->item_id)) : -1;
	if (slot < 0) return malformed(net::MsgId::Notify, net::Notify::ItemRepaired, size);
	m_character.bag[static_cast<std::size_t>(slot)].durability = static_cast<int>(notify->life);
	++m_character.items_repaired;
}

void character_parser::on_skill_trained(const char* data, std::size_t size)
{
	const auto* notify = hb::net::PacketCast<hb::net::PacketNotifySkillTrainSuccess>(data, size);
	if (!notify || notify->skill_num >= m_character.skill_mastery.size()) return malformed(net::MsgId::Notify, net::Notify::SkillTrainSuccess, size);
	m_character.skill_mastery[notify->skill_num] = notify->skill_level;
	++m_character.skills_trained;
	const skill_info* skill = m_data.skill(notify->skill_num);
	const int level = notify->skill_level;   // a copy: std::format cannot bind a packed field
	hb::logger::log<hb::log_channel::brain>("{}: learned {} at {}", m_account, skill ? skill->name : std::format("skill {}", static_cast<int>(notify->skill_num)), level);
}

void character_parser::on_magic_effect(std::uint16_t code, const char* data, std::size_t size)
{
	const auto* notify = hb::net::PacketCast<hb::net::PacketNotifyMagicEffect>(data, size);
	if (!notify) return malformed(net::MsgId::Notify, code, size);
	const bool on = code == net::Notify::MagicEffectOn;
	if (notify->magic_type == hb::shared::magic::Ice)
	{
		m_character.frozen = on;
		return;
	}
	if (notify->magic_type == hb::shared::magic::Invisibility)
	{
		m_character.invisible = on;
		return;
	}
	if (notify->magic_type == hb::shared::magic::Protect)
	{
		// The kind is the spell's value4 (magic_manager.cpp player_magic_protect): 1 arrows, 2 and 5 magic, 3 and 4 the defence shield
		m_character.protect_kind = on ? static_cast<int>(notify->effect) : 0;
		return;
	}
	if (notify->magic_type != hb::shared::magic::Poison || on == m_character.poisoned) return;
	m_character.poisoned = on;
	hb::logger::log<hb::log_channel::brain>("{}: {} at {} HP", m_account, on ? "poisoned" : "poison cured", m_character.hp);
}

void character_parser::on_killed()
{
	// A death clears poison (combat_manager.cpp), the ice and the invisibility
	m_character.poisoned = false;
	m_character.frozen = false;
	m_character.invisible = false;
	m_character.protect_kind = 0;
	// Every death takes one off a criminal's count (loot_manager.cpp apply_combat_killed_penalty); a fight zone's death does not, which
	// the next login's contents put right
	if (m_character.pk_count > 0) --m_character.pk_count;
}

void character_parser::on_notice(const char* data, std::size_t size)
{
	const auto* notice = hb::net::PacketCast<hb::net::PacketNotifyNoticeMsg>(data, size);
	if (!notice || size < sizeof(*notice) + notice->key_size) return malformed(net::MsgId::Notify, net::Notify::NoticeMsg, size);
	const std::string_view key(data + sizeof(*notice), notice->key_size);
	// The server's keys (combat_manager.cpp poison_effect, item_manager.cpp, notify_sender.cpp NoRecall)
	if (key == "notice.combat.poison_damage")
	{
		if (!m_character.poisoned) hb::logger::log<hb::log_channel::brain>("{}: poisoned (a poison tick) at {} HP", m_account, m_character.hp);
		m_character.poisoned = true;
	}
	else if (key == "notice.combat.poison_cured")
	{
		m_character.poisoned = false;
	}
	else if (key == "notice.recall.restricted")
	{
		++m_character.recalls_refused;
		note_refusal(m_account, report_kind::game_bug, "recall_restricted", "read a recall scroll", key);   // ignored by default
	}
	else if (key == "notice.magic_study.insufficient_gold_or_intelligence" || key == "notice.magic_study.failed")
	{
		++m_character.study_failed;   // the server sends no MagicStudyFail, only these (magic_manager.cpp request_study_magic_handler)
		note_refusal(m_account, report_kind::game_bug, "study_failed", "asked the tower to teach a spell", key);   // ignored by default
	}
}

void character_parser::on_item_positions(const char* data, std::size_t size)
{
	// Where the items are drawn in the client's bag; a bot has no window, so only the size is checked
	if (!hb::net::PacketCast<hb::net::PacketNotifyItemPosList>(data, size)) malformed(net::MsgId::Notify, net::Notify::ItemPosList, size);
}

void character_parser::on_counted(int& counter, const char* data, std::size_t size, std::uint16_t code)
{
	if (!hb::net::PacketCast<hb::net::PacketHeader>(data, size)) return malformed(net::MsgId::Notify, code, size);
	++counter;
}

void character_parser::on_refused(int& counter, const char* data, std::size_t size, std::uint16_t code, std::string_view reason)
{
	const int before = counter;
	on_counted(counter, data, size, code);
	if (counter == before) return;
	note_refusal(m_account, report_kind::bot_bug, reason, std::format("a request at level {} with {} gold", m_character.level,
		m_character.gold()), std::format("notify 0x{:04X} ({})", code, reason));
}

int character_parser::place(const item_slot& item, bool may_merge)
{
	auto& bag = m_character.bag;
	const item_info* info = m_data.item(item.item_id);
	if (!info)
	{
		ask(m_account, "unknown_item", [&]
		{
			return std::format("Gained item {} (count {}) that world.db does not know, so it cannot use, value or stack it - is world.db behind "
				"the server?", item.item_id, item.count);
		});
	}
	if (may_merge && info && info->stackable)
	{
		const auto stack = std::find_if(bag.begin(), bag.end(), [&item](const item_slot& slot) { return slot.item_id == item.item_id; });
		if (stack != bag.end())
		{
			stack->count += item.count;
			return static_cast<int>(stack - bag.begin());
		}
	}
	const auto free = std::find_if(bag.begin(), bag.end(), [](const item_slot& slot) { return slot.empty(); });
	if (free == bag.end())
	{
		hb::logger::warn<hb::log_channel::brain>("{}: item {} gained with a full bag; the bag view may differ until the next item list", m_account,
			item.item_id);
		return -1;
	}
	*free = item;
	free->equipped = false;
	return static_cast<int>(free - bag.begin());
}

void character_parser::erase_slot(int index)
{
	const int slot = bag_index(index);
	if (slot >= 0) m_character.bag[static_cast<std::size_t>(slot)] = {};
}

void character_parser::update_maxima()
{
	const stat_block& stats = m_character.stats;
	const int level = m_character.level;
	m_character.max_hp = m_data.max_hp(level, stats.str, stats.vit);
	m_character.max_mp = m_data.max_mp(level, stats.intel, stats.mag);
	m_character.max_sp = m_data.max_sp(level, stats.str);
	m_character.max_load = m_data.max_load(level, stats.str);
}

void character_parser::malformed(std::uint32_t msg_id, std::uint16_t code, std::size_t size)
{
	// Main thread only: one line per message type for the whole run, however many bots receive it
	static std::set<std::pair<std::uint32_t, std::uint16_t>> logged;
	if (!logged.insert({msg_id, code}).second) return;
	report_candidate(m_account, "unread_message", std::format("message 0x{:08X}/0x{:04X} of {} bytes cannot be read; ignored (logged once)", msg_id,
		code, size), "has the server's message changed shape (protocol)");
}

} // namespace hb::bot_host
