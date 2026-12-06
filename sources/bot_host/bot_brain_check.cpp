// bot_brain_check.cpp: --brain-check. Notes: bot_brain_check.h.

#include "bot_brain_check.h"
#include "bot_character.h"
#include "bot_game_data.h"
#include "bot_knowledge.h"
#include "bot_planner.h"
#include "bot_routes.h"
#include "bot_stat_plan.h"
#include "bot_survival.h"
#include "bot_wire.h"
#include "game/magic_types.h"
#include "item/item_enums.h"
#include "log.h"
#include "net_messages.h"
#include "packet/shared_packets.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <format>
#include <optional>
#include <random>
#include <string>
#include <string_view>
#include <system_error>
#include <tuple>
#include <utility>
#include <vector>

namespace hb::bot_host
{

namespace net = hb::shared::net;

/// <summary>Counts the checks and logs each: PASS at info, FAIL at error.</summary>
class check_list
{
public:
	void expect(bool passed, std::string_view what, const std::string& detail = {})
	{
		++m_checks;
		if (passed)
		{
			hb::logger::log("brain-check PASS {}{}{}", what, detail.empty() ? "" : ": ", detail);
			return;
		}
		++m_failures;
		hb::logger::error("brain-check FAIL {}{}{}", what, detail.empty() ? "" : ": ", detail);
	}

	int checks() const { return m_checks; }
	int failures() const { return m_failures; }

private:
	int m_checks = 0;
	int m_failures = 0;
};

/// <summary>A wire struct's bytes appended to a message being built.</summary>
template <typename packet_type>
static void append(std::vector<char>& message, const packet_type& packet)
{
	const char* bytes = reinterpret_cast<const char*>(&packet);
	message.insert(message.end(), bytes, bytes + sizeof(packet));
}

static hb::net::PacketItemInstance wire_item(int item_id, std::uint64_t count)
{
	hb::net::PacketItemInstance item{};
	item.item_id = static_cast<std::int16_t>(item_id);
	item.count = count;
	item.cur_durability = 100;
	return item;
}

/// <summary>A notify message: header with Notify and the code, then the packet's own fields.</summary>
template <typename packet_type>
static packet_type notify(std::uint16_t code)
{
	packet_type packet{};
	packet.header.msg_id = net::MsgId::Notify;
	packet.header.msg_type = code;
	return packet;
}

/// <summary>PlayerItemListContents with bag entries (item, count, equipped) and bank entries (item, count); item_count can be forced.</summary>
static std::vector<char> item_list(const std::vector<std::tuple<int, std::uint64_t, bool>>& bag, const std::vector<std::pair<int, std::uint64_t>>& bank,
	int forced_count = -1)
{
	std::vector<char> message;
	hb::net::PacketResponseItemListHeader header{};
	header.header.msg_id = net::MsgId::PlayerItemListContents;
	header.item_count = static_cast<std::uint8_t>(forced_count >= 0 ? forced_count : static_cast<int>(bag.size()));
	append(message, header);
	for (const auto& [id, count, equipped] : bag)
	{
		hb::net::PacketItemListEntry entry{};
		entry.item = wire_item(id, count);
		entry.is_equipped = equipped ? 1 : 0;
		append(message, entry);
	}
	hb::net::PacketResponseBankItemListHeader bank_header{};
	bank_header.bank_item_count = static_cast<std::uint16_t>(bank.size());
	append(message, bank_header);
	for (const auto& [id, count] : bank)
	{
		hb::net::PacketBankListEntry entry{};
		entry.item = wire_item(id, count);
		append(message, entry);
	}
	hb::net::PacketResponseMasteryData mastery{};
	mastery.magic_mastery[0] = 1;
	mastery.skill_mastery[5] = 20;
	append(message, mastery);
	return message;
}

static void check_game_data(check_list& checks, const game_data& data)
{
	const world_data& world = data.world();
	checks.expect(world.map_count() > 0 && world.teleport_count() > 0, "world.db maps and teleports",
		std::format("{} maps, {} teleport rows", world.map_count(), world.teleport_count()));
	checks.expect(!data.items().empty() && !data.npcs().empty() && !data.magics().empty() && !data.skills().empty(), "content tables",
		std::format("{} items, {} npc configs, {} spells, {} skills, {} potions, {} spawn spots, {} map npcs, {} paid teleports", data.items().size(),
			data.npcs().size(), data.magics().size(), data.skills().size(), data.potions().size(), data.spot_generators().size(),
			data.map_npcs().size(), data.paid_teleports().size()));
	const item_info* gold = data.item(hb::shared::item::ItemId::Gold);
	checks.expect(gold && gold->stackable, "gold (item 90) exists and stacks");
	checks.expect(!data.shop_of_npc(56).empty() && !data.shop_of_npc(62).empty(), "the shopkeeper (56) and blacksmith (62) have stock",
		std::format("{} and {} items", data.shop_of_npc(56).size(), data.shop_of_npc(62).size()));
	bool stock_known = true;
	for (const auto& [shop, stock] : data.shops())
	{
		for (const shop_entry& entry : stock) stock_known = stock_known && data.item(entry.item_id) != nullptr;
	}
	checks.expect(stock_known, "every shop item is an items row");

	bool rising = data.exp_to_next(1) > 0;
	for (int level = 2; level < data.max_level(); ++level) rising = rising && data.exp_to_next(level) > data.exp_to_next(level - 1);
	checks.expect(rising, "the level exp table rises from 1 to the cap", std::format("level 2 costs {}, level 5 {} (total {}), level 180 {} (total {})",
		data.exp_to_next(1), data.exp_to_next(4), data.total_exp(5, 0), data.exp_to_next(179), data.total_exp(180, 0)));
	const int hp = data.max_hp(1, 10, 10);
	checks.expect(hp > 0 && data.max_mp(1, 10, 10) > 0 && data.max_sp(1, 10) > 0 && data.max_load(1, 10) > 0, "the maxima formulas",
		std::format("level 1 with 10s: hp {} mp {} sp {} load {}", hp, data.max_mp(1, 10, 10), data.max_sp(1, 10), data.max_load(1, 10)));
}

static void check_personalities(check_list& checks, const brain_settings& settings)
{
	std::vector<personality> dealt;
	bool repeatable = true;
	for (int account = 1; account <= 3; ++account)
	{
		const personality first = personality::from_seed(account, settings);
		repeatable = repeatable && first == personality::from_seed(account, settings);
		hb::logger::log("brain-check personality of account {}: {}", account, first.describe());
		dealt.push_back(first);
	}
	checks.expect(repeatable, "a personality is the same every time it is dealt");
	checks.expect(!(dealt[0] == dealt[1]) && !(dealt[1] == dealt[2]), "accounts get different personalities");
	brain_settings other = settings;
	other.seed = settings.seed + 1;
	checks.expect(!(personality::from_seed(1, other) == dealt[0]), "another brain.seed deals another personality");
}

static void check_creation(check_list& checks)
{
	for (const build_kind build : {build_kind::warrior, build_kind::mage})
	{
		for (const int points : {0, 10, 24})
		{
			const stat_block stats = creation_stats(build, 10, 4, points);
			const int top = std::max({stats.str, stats.vit, stats.dex, stats.intel, stats.mag, stats.chr});
			// With 0 points nothing is spent, and with 24 every stat is full: neither can show a build
			const bool infers = points == 0 || points == 24 || infer_build(stats) == build;
			checks.expect(stats.total() == 60 + points && top <= 14 && infers, std::format("{} creation with {} points", build_name(build), points),
				std::format("str {} vit {} dex {} int {} mag {} chr {}", stats.str, stats.vit, stats.dex, stats.intel, stats.mag, stats.chr));
		}
	}
	const stat_block warrior = creation_stats(build_kind::warrior, 10, 4, 10);
	checks.expect(warrior == stat_block{14, 13, 13, 10, 10, 10}, "warrior spends 4:3:3 on STR, VIT, DEX");
	const stat_block mage = creation_stats(build_kind::mage, 10, 4, 10);
	checks.expect(mage == stat_block{10, 12, 10, 14, 14, 10}, "mage spends 4:4:2 on INT, MAG, VIT");
}

static void check_parser(check_list& checks, const game_data& data)
{
	bot_character character;
	const std::string account = "brain-check";
	character_parser parser(character, data, account);
	const auto feed = [&parser](const std::vector<char>& message) { parser.apply(message.data(), message.size()); };

	hb::net::PacketResponsePlayerCharacterContents contents{};
	contents.header.msg_id = net::MsgId::PlayerCharacterContents;
	contents.level = 7;
	contents.str = 20;
	contents.vit = 15;
	contents.dex = 18;
	contents.intel = 10;
	contents.mag = 10;
	contents.chr = 10;
	contents.lu_point = 3;
	contents.exp = 120;
	contents.mp = 30;
	contents.sp = 25;
	std::copy_n("aresden", 7, contents.location);
	feed(packet_bytes(contents));
	checks.expect(character.level == 7 && character.stats == stat_block{20, 15, 18, 10, 10, 10} && character.stat_points == 3 && character.exp == 120
		&& character.side() == "aresden", "parser: character contents", character.summary());
	checks.expect(character.max_hp == data.max_hp(7, 20, 15) && character.max_hp > 0, "parser: maxima from the formulas",
		std::format("max hp {} mp {} sp {}", character.max_hp, character.max_mp, character.max_sp));

	contents.level = 99;
	auto short_contents = packet_bytes(contents);
	short_contents.pop_back();
	feed(short_contents);
	checks.expect(character.level == 7, "parser: a truncated message is ignored");

	feed(item_list({{hb::shared::item::ItemId::Gold, 1234, false}, {8, 1, true}, {91, 1, false}}, {{92, 1}}));
	checks.expect(character.have_items && character.gold() == 1234 && character.bag_used() == 3 && character.equipped_slots() == std::vector<int>{1}
		&& character.bank.size() == 1 && character.known_spells() == 1 && character.skill_mastery[5] == 20, "parser: item list", character.summary());

	feed(item_list({{91, 1, false}}, {}, hb::shared::limits::MaxItems + 1));
	checks.expect(character.bag_used() == 3, "parser: an item list claiming 51 bag items is ignored");

	auto gained = notify<hb::net::PacketNotifyItemGained>(net::Notify::ItemObtained);
	gained.item = wire_item(hb::shared::item::ItemId::Gold, 66);
	feed(packet_bytes(gained));
	checks.expect(character.gold() == 1300 && character.bag_used() == 3, "parser: gold joins its stack", std::format("gold {}", character.gold()));

	gained.item = wire_item(91, 1);
	feed(packet_bytes(gained));
	const bool unstacked = !(data.item(91) && data.item(91)->stackable);
	checks.expect(!unstacked || (character.bag_used() == 4 && character.bag[3].item_id == 91), "parser: an unstackable item takes the first empty slot");

	auto count = notify<hb::net::PacketNotifySetItemCount>(net::Notify::set_item_count);
	count.item_index = 0;
	count.count = 999;
	feed(packet_bytes(count));
	checks.expect(character.gold() == 999, "parser: set_item_count");

	auto depleted = notify<hb::net::PacketNotifyItemDepletedEraseItem>(net::Notify::ItemDepletedEraseItem);
	depleted.item_index = 2;
	feed(packet_bytes(depleted));
	checks.expect(character.bag[2].empty(), "parser: a depleted item leaves its slot");

	hb::net::PacketResponseRetrieveItem retrieved{};
	retrieved.header.msg_id = net::MsgId::ResponseRetrieveItem;
	retrieved.header.msg_type = net::MsgType::Confirm;
	retrieved.bank_index = 0;
	retrieved.item_index = 2;
	feed(packet_bytes(retrieved));
	checks.expect(character.bag[2].item_id == 92 && character.bank.empty(), "parser: a retrieved item moves from the bank into the named slot");

	auto bulk = notify<hb::net::PacketNotifyItemsGained>(net::Notify::ItemObtainedBulk);
	bulk.item_count = hb::shared::limits::MaxItems + 1;
	bulk.item = wire_item(91, 1);
	feed(packet_bytes(bulk));
	checks.expect(character.bag_used() == hb::shared::limits::MaxItems, "parser: a bulk gain fills the bag and stops", std::format("{} slots",
		character.bag_used()));

	auto level_up = notify<hb::net::PacketNotifyStatSnapshot>(net::Notify::LevelUp);
	level_up.level = 8;
	level_up.str = 20;
	level_up.vit = 15;
	level_up.dex = 18;
	level_up.intel = 10;
	level_up.mag = 10;
	level_up.chr = 10;
	level_up.levelup_points = 6;
	feed(packet_bytes(level_up));
	const bool reset = character.level == 8 && character.exp == 0 && character.stat_points == 6;
	auto exp = notify<hb::net::PacketNotifyExp>(net::Notify::Exp);
	exp.exp = 55;
	feed(packet_bytes(exp));
	checks.expect(reset && character.exp == 55, "parser: level up, then the exp remainder");

	auto hunger = notify<hb::net::PacketNotifyHunger>(net::Notify::Hunger);
	hunger.hunger = 80;
	feed(packet_bytes(hunger));
	auto learned = notify<hb::net::PacketNotifyMagicStudySuccess>(net::Notify::MagicStudySuccess);
	learned.magic_id = 10;
	feed(packet_bytes(learned));
	checks.expect(character.hunger == 80 && character.known_spells() == 2, "parser: hunger and a learned spell");
	hb::logger::log("brain-check character after the messages: {}", character.summary());
}

/// <summary>A fresh level-1 warrior (STR 14, VIT 13) at full HP, its bag empty: the character the planner checks start from.</summary>
static bot_character level_one(const game_data& data)
{
	bot_character character;
	character.level = 1;
	character.stats = stat_block{14, 13, 13, 10, 10, 10};
	character.max_hp = data.max_hp(1, 14, 13);
	character.hp = character.max_hp;
	character.max_load = data.max_load(1, 14);
	return character;
}

static void check_targets(check_list& checks, const game_data& data)
{
	bot_character character = level_one(data);
	const weapon_arm fists = weapon_of(data, character);
	character.bag[0] = item_slot{.item_id = 1, .count = 1};   // dagger: 1d5, swing speed 0
	character.bag[0].equipped = true;
	const weapon_arm dagger = weapon_of(data, character);
	checks.expect(fists.item_id == 0 && dagger.item_id == 1 && dagger.swing_ms == 624 && dagger.damage == 3.0, "planner: weapon arm of fists and a dagger",
		std::format("fists {} ms x {:.1f}, dagger {} ms x {:.1f}", fists.swing_ms, fists.damage, dagger.swing_ms, dagger.damage));

	const fighter me{1, character.hp, character.max_hp, dagger.damage, dagger.swing_ms, 0.5};
	const auto score = [&](int config_id) { const npc_info* npc = data.npc(config_id); return npc ? score_target(*npc, nullptr, me, 3) : target_score{}; };
	const target_score slime = score(0);
	const target_score rabbit = score(1);
	checks.expect(slime.eligible && slime.value > 0.0 && rabbit.eligible, "planner: slime (0) and rabbit (1) are prey for a level-1 dagger",
		std::format("slime value {:.2f} risk {:.2f}, rabbit value {:.2f} risk {:.2f} (max hp {})", slime.value, slime.risk, rabbit.value, rabbit.risk,
			character.max_hp));
	const target_score golem = score(13);
	const target_score dragon = score(34);
	checks.expect(!golem.eligible && !dragon.eligible && dragon.why_not == "not prey", "planner: stone golem (13) too strong, dragon (34) a boss",
		std::format("golem: {}, dragon: {}", golem.why_not, dragon.why_not));
	const target_score guard = score(61);
	const target_score shopkeeper = score(56);
	checks.expect(!guard.eligible && !shopkeeper.eligible, "planner: the guard (61) and the shopkeeper (56) are no prey");

	fighter hurt = me;
	hurt.hp = 3;
	const npc_info* slime_row = data.npc(0);
	checks.expect(slime_row && !score_target(*slime_row, nullptr, hurt, 1).eligible, "planner: a slime is no target for a bot on 3 HP");
	monster_stats learned{.config_id = 0, .damage_per_hit = 1.0, .swings_to_kill = 2.0, .samples = 5};
	const target_score known = slime_row ? score_target(*slime_row, &learned, me, 3) : target_score{};
	checks.expect(known.eligible && known.value > slime.value, "planner: learnt monster stats replace the priors",
		std::format("value {:.2f} against {:.2f}", known.value, slime.value));
}

static void check_courtesy(check_list& checks)
{
	constexpr bot_time now = 100000;
	checks.expect(!player_engaged({}, now), "courtesy: an untouched monster is free");
	checks.expect(player_engaged({.player_since_ms = now - 2000, .player_last_ms = now - 2000}, now)
		&& !player_engaged({.player_since_ms = now - 6000, .player_last_ms = now - 6000}, now), "courtesy: before striking, a player's sign holds it for 5 s");
	checks.expect(player_engaged({.player_adjacent = true}, now), "courtesy: before striking, a player standing next to it has it");
	checks.expect(player_engaged({.damaged_ms = now - 1000}, now), "courtesy: before striking, any damage on it (a spell, an arrow) means a player has it");

	// First strike: the bot (id 20) first swung 3 s ago
	const auto fighting = [&](std::optional<bot_time> since, std::optional<bot_time> last, std::uint16_t player)
	{
		return engagement{.player_since_ms = since, .player_last_ms = last, .player_id = player, .damaged_ms = now - 500,
			.own_first_swing_ms = now - 3000, .player_adjacent = true, .own_id = 20};
	};
	checks.expect(!player_engaged(fighting(std::nullopt, std::nullopt, 0), now), "first strike: its own damage and a player walking by do not stop it");
	// The live finding (593 leaves within 50 ms of its own swing): swing 1's damage, still the last, came before swing 2
	checks.expect(!player_engaged({.damaged_ms = now - 720, .own_first_swing_ms = now - 750, .own_id = 20}, now + 31),
		"first strike: the damage of its previous swing, older than its latest, is still its own");
	checks.expect(!player_engaged(fighting(now - 1000, now - 200, 30), now), "first strike: a player who joined after its first swing does not stop it");
	checks.expect(player_engaged(fighting(now - 6000, now - 200, 30), now), "first strike: a player who struck clearly first keeps it");
	checks.expect(!player_engaged(fighting(now - 6000, now - 5500, 30), now), "first strike: a player who struck first and stopped 5 s ago left it");
	checks.expect(player_engaged(fighting(now - 3500, now - 200, 7), now) && !player_engaged(fighting(now - 3500, now - 200, 30), now),
		"first strike: a tie within 1.3 s goes to the lower object id (both bots judge alike)");
	// Two bots on one monster: bot 7 swung at 1000, bot 9 at 1400; each sees the other's first swing as a player sign
	const engagement bot7{.player_since_ms = 1400, .player_last_ms = 2800, .player_id = 9, .own_first_swing_ms = 1000, .own_id = 7};
	const engagement bot9{.player_since_ms = 1000, .player_last_ms = 2700, .player_id = 7, .own_first_swing_ms = 1400, .own_id = 9};
	checks.expect(!player_engaged(bot7, 3000) && player_engaged(bot9, 3000), "first strike: of two bots on one monster exactly one yields");
	// Damage beyond its own swings names no player (review fix 1): it stops the bot only when it began clearly before its first swing
	checks.expect(player_engaged(fighting(now - 5000, now - 300, 0), now) && !player_engaged(fighting(now - 3200, now - 300, 0), now),
		"first strike: unexplained damage stops it only when it began clearly first, and never wins a tie");

	// Review N1: two bots that swung up to 2.5 s apart, each seeing the other's first swing 1.1 s late, never both fight on (with a
	// 1.0 s margin, a lead under 0.1 s let both judge "it joined later")
	bool one_yields = true;
	for (bot_time lead = 0; lead <= 2500; lead += 100)
	{
		constexpr bot_time lag = 1100;
		const bot_time first_a = 10000;
		const bot_time first_b = first_a + lead;
		const engagement a{.player_since_ms = first_b + lag, .player_last_ms = 13000, .player_id = 9, .own_first_swing_ms = first_a, .own_id = 7};
		const engagement b{.player_since_ms = first_a + lag, .player_last_ms = 13000, .player_id = 7, .own_first_swing_ms = first_b, .own_id = 9};
		one_yields = one_yields && (player_engaged(a, 13500) || player_engaged(b, 13500));
	}
	checks.expect(one_yields, "first strike: with 1.1 s of lag either way, of two bots at most one fights on (tie margin 1.3 s)");

	const std::vector<own_kill> kills{{.npc_id = 500, .config_id = 0, .tile = {10, 10}, .at_ms = now - 5000}};
	checks.expect(own_drop(500, true, now - 5000, kills, now) && own_drop(500, true, now - 6500, kills, now), "courtesy: the drop of its own kill is its own");
	checks.expect(!own_drop(500, false, now - 5000, kills, now) && !own_drop(0, true, now - 5000, kills, now),
		"courtesy: an item from a map block or of no known source is not");
	checks.expect(!own_drop(501, true, now - 5000, kills, now), "courtesy: another monster's drop (a player's kill) is not");
	checks.expect(!own_drop(500, true, now - 5000, kills, now + loot_window_ms), "courtesy: its own drop past the loot window is not");
	checks.expect(!own_drop(500, true, now - 100, kills, now), "courtesy: a drop of a later monster with the reused id 500 is not (review fix 2)");
}

static void check_retreat(check_list& checks)
{
	checks.expect(!should_retreat(48, 48, 0.5, 4) && !should_retreat(20, 48, 0.5, 4), "retreat: a healthy bot fights on");
	checks.expect(should_retreat(12, 48, 0.5, 4) && should_retreat(6, 48, 0.0, 4), "retreat: below its caution share of HP it walks away",
		"27.5% at caution 0.5, 15% at 0");
	checks.expect(!should_retreat(12, 48, 0.0, 4) && should_retreat(12, 48, 1.0, 4), "retreat: caution raises the share (15% to 40%)");
	checks.expect(should_retreat(30, 48, 0.0, 16), "retreat: below two of the monster's best hits, whatever the share");
}

static void check_fight_overrun(check_list& checks)
{
	// The HH-0664 live run: slime 11436, 2.2 s expected, 2540 swings over 33 min; rabbit 12600, 4.0 s expected, killed in 14.1 s
	checks.expect(fight_overrun(33 * 60000, 2.2), "overrun: a slime not dead after 33 minutes is left");
	checks.expect(!fight_overrun(14100, 4.0), "overrun: a slow rabbit kill (14.1 s of 4.0 s expected) is no overrun");
	checks.expect(!fight_overrun(25000, 2.2) && fight_overrun(31000, 2.2), "overrun: a quick target still gets the 30 s floor");
	checks.expect(!fight_overrun(39000, 4.0) && fight_overrun(41000, 4.0), "overrun: past the floor, ten times the expected time");
}

static void check_give_ups(check_list& checks)
{
	// HH-0664 review 3: an attacker undid the dry-swing give-up on every hit, and fight_overrun restarted with each pick
	checks.expect(attacker_overrides(give_up::lost) && attacker_overrides(give_up::retreat) && attacker_overrides(give_up::ending),
		"give-up: one left for place or HP is fought again when it hits the bot");
	checks.expect(!attacker_overrides(give_up::dry_swings) && !attacker_overrides(give_up::too_fast) &&
		!attacker_overrides(give_up::overrun) && !attacker_overrides(give_up::courtesy), "give-up: dry swings, timing, overrun and courtesy hold");
	// The slime kind its bare hands could not hurt (abs damage, special ability 3) falls behind one it has killed
	checks.expect(damage_record_factor(0, 0) == 1.0 && damage_record_factor(3, 0) == 1.0, "damage record: untried or hurt keeps its score");
	checks.expect(damage_record_factor(0, 1) == 0.5 && damage_record_factor(0, 3) < damage_record_factor(2, 3),
		"damage record: a kind that absorbs its hits scores lower");
}

static void check_walk_away(check_list& checks)
{
	// A 10 x 7 slime spot round the bot at (20,20), attacked from (21,20): no tile in it is 6 from the attacker
	const auto in_spot = [](tile_pos tile) { return tile.x >= 16 && tile.x < 26 && tile.y >= 17 && tile.y < 24; };
	const auto anywhere = [](tile_pos) { return true; };
	const tile_pos from{20, 20};
	const tile_pos attacker{21, 20};
	const auto distance = [](tile_pos a, tile_pos b) { return std::max(std::abs(a.x - b.x), std::abs(a.y - b.y)); };
	const auto spot_only = walk_away_tiles(from, attacker, 6, 9, in_spot);
	checks.expect(!spot_only.empty() && std::all_of(spot_only.begin(), spot_only.end(), [&](tile_pos t) { return distance(t, attacker) == 5; }),
		"walk away: confined to a small spot it steps the distance down (5 here) rather than stand", std::format("{} tiles", spot_only.size()));
	const auto open = walk_away_tiles(from, attacker, 6, 9, anywhere);
	checks.expect(!open.empty() && std::all_of(open.begin(), open.end(), [&](tile_pos t) { return distance(t, attacker) >= 6 && distance(t, from) >= 2; }),
		"walk away: off the spot it finds tiles 6 from the attacker");
	checks.expect(walk_away_tiles(from, attacker, 6, 9, [](tile_pos) { return false; }).empty(), "walk away: nothing usable, nothing found");
}

static void check_weapon(check_list& checks, const game_data& data)
{
	if (!data.item(1))
	{
		checks.expect(false, "weapon: the dagger (item 1) is in the game data");
		return;
	}
	bot_character character;
	character.level = 11;
	character.stats.str = 12;
	character.bag[0].item_id = 1;
	character.bag[0].count = 1;
	character.bag[0].durability = 0;   // the live bots' dagger: worn to 0 and taken off (300 landed hits)
	checks.expect(equipped_weapon(data, character) == 0 && usable_weapon_slot(data, character) < 0, "weapon: a broken dagger is no usable weapon");
	character.bag[0].durability = 120;
	checks.expect(usable_weapon_slot(data, character) == 0, "weapon: an unequipped dagger with durability left is equipped");
	checks.expect(usable_weapon_slot(data, character, {0}) < 0, "weapon: a slot the server refused this session is not tried again");
	// The dagger's effect values 4-6 (1d4) are its dice against large monsters, not a STR need: STR 3 carries its weight (2)
	character.stats.str = 3;
	checks.expect(usable_weapon_slot(data, character) == 0, "weapon: large-monster dice are no stat need (STR 3 wields a dagger)");
	character.stats.str = 12;
	character.bag[0].equipped = true;
	checks.expect(equipped_weapon(data, character) == 1 && usable_weapon_slot(data, character) < 0, "weapon: an equipped one is left as it is");
	checks.expect(fist_damage(12) == 1.0 && fist_damage(24) == 1.5 && fist_damage(5) == 1.0, "weapon: bare hands roll dice(1, STR / 12), at least 1");
	// Learned with the dagger (1.5 swings a slime), fighting bare-handed: the expected time follows the hands (live: 2.2 s logged)
	if (const npc_info* slime = data.npc(0))
	{
		monster_stats learned;
		learned.samples = 10;
		learned.swings_to_kill = 1.5;
		learned.damage_per_hit = 1.0;
		fighter fists;
		fists.level = 11;
		fists.hp = fists.max_hp = 61;
		fists.damage_per_swing = 1.0;
		fists.swing_ms = 700;
		const double hp_mid = (slime->hp_min + slime->hp_max) / 2.0;
		const double seconds = score_target(*slime, &learned, fists, 1).seconds_to_kill;
		checks.expect(seconds >= hp_mid * 0.7 - 1e-9, "weapon: learned swings from a better weapon do not shorten a bare-hand fight",
			std::format("{:.1f} s", seconds));
	}
}

static void check_resting(check_list& checks, const game_data& data)
{
	const npc_info* slime = data.npc(0);
	const npc_info* dragon = data.npc(34);
	if (!slime || !dragon)
	{
		checks.expect(false, "resting: slime (0) and dragon (34) rows exist");
		return;
	}
	const fighter healthy{1, 48, 48, 3.0, 624, 0.5};
	fighter hurt = healthy;
	hurt.hp = 10;
	const prey_check fresh = check_prey(*slime, nullptr, healthy, 3, 0);
	const prey_check tired = check_prey(*slime, nullptr, hurt, 3, 0);
	checks.expect(fresh.score.eligible && !fresh.held_back_by_hp, "resting: a healthy bot may take a slime");
	checks.expect(!tired.score.eligible && tired.held_back_by_hp, "resting: a hurt bot is held back by HP (it rests: no 'no prey' end, review S3)");
	checks.expect(!check_prey(*dragon, nullptr, hurt, 3, 0).held_back_by_hp, "resting: a monster that is no prey never counts as resting");
	checks.expect(check_prey(*slime, nullptr, healthy, 3, 30).held_back_by_hp, "resting: other monsters next to it count against its HP (review S2)");
}

static void check_judge_item(check_list& checks, const game_data& data)
{
	bot_character character = level_one(data);
	const auto judged = [&](int item_id, int count, double greed) { return judge_item(data, character, item_id, count, greed); };
	const auto kept = [&](int item_id, int count, double greed) { return judged(item_id, count, greed).verdict == keep_verdict::keep; };
	checks.expect(kept(hb::shared::item::ItemId::Gold, 40, 0.0), "judge item: gold is always kept");
	checks.expect(judged(30000, 1, 1.0).reason == "unknown item", "judge item: an unknown item is left");
	checks.expect(judged(843, 1, 1.0).reason == "too heavy", "judge item: a barbarian hammer (200 stones) is too heavy at level 1",
		std::format("carry limit {} stones", character.max_load));
	checks.expect(kept(91, 1, 0.0), "judge item: a health potion (consumable) is kept");
	checks.expect(kept(1, 1, 0.5) && !kept(1, 1, 0.0), "judge item: a dagger (12.5 gold a stone) by greed",
		std::format("greed 0.5: {}, greed 0: {}", judged(1, 1, 0.5).reason, judged(1, 1, 0.0).reason));

	for (int slot = 0; slot < 10; ++slot) character.bag[slot] = item_slot{.item_id = 91, .count = 1};
	checks.expect(!kept(91, 1, 0.0), "judge item: ten potions are enough", std::string(judged(91, 1, 0.0).reason));
	for (std::size_t slot = 10; slot + 3 < character.bag.size(); ++slot) character.bag[slot] = item_slot{.item_id = 77, .count = 1};
	checks.expect(judged(1, 1, 0.5).reason == "keeping bag room" && kept(hb::shared::item::ItemId::Gold, 5, 0.0),
		"judge item: three free slots keep their room for anything but gold", std::format("{} slots used", character.bag_used()));
}

static void check_spots(check_list& checks, const game_data& data)
{
	const bot_character character = level_one(data);
	const std::vector<danger_zone> zones = danger_zones(data, starter_maps(), 1, character.max_hp);
	const bool golem_zone = std::any_of(zones.begin(), zones.end(), [](const danger_zone& zone) { return zone.map == "arefarm" && zone.npc_config_id == 13; });
	checks.expect(golem_zone, "spots: the arefarm stone golems are a danger zone at level 1", std::format("{} zones", zones.size()));

	const std::vector<hunting_spot> spots = hunting_spots(data, starter_maps(), 1, character.max_hp);
	bool clear = true;
	bool on_default = false;
	for (const hunting_spot& spot : spots)
	{
		on_default = on_default || spot.map == "default";
		for (const danger_zone& zone : zones) clear = clear && !zone.overlaps(spot.map, spot.x, spot.y, spot.width, spot.height);
	}
	checks.expect(!spots.empty() && on_default && clear, "spots: level-1 hunting spots, some on default, none in a danger zone",
		std::format("{} spots", spots.size()));

	const std::vector<std::optional<int>> doors = spot_doors(data.world(), "default", spots, 1);
	std::mt19937 random(7);
	const auto choice = choose_spot(spots, doors, "default", home_farm_of("aresden"), 0.5, random);
	checks.expect(choice.has_value(), "spots: a bot on default finds a reachable spot", choice ? std::format("{} {},{} npc {}", spots[*choice].map,
		spots[*choice].x, spots[*choice].y, spots[*choice].npc_config_id) : std::string("none"));
	const std::vector<std::optional<int>> unreachable(spots.size());
	checks.expect(!choose_spot(spots, unreachable, "default", "", 0.5, random), "spots: nothing chosen when no spot is reachable");
}

static void check_survival_thresholds(check_list& checks)
{
	const survival_thresholds bold = survival_thresholds_for(0.0);
	const survival_thresholds mid = survival_thresholds_for(0.5);
	const survival_thresholds careful = survival_thresholds_for(1.0);
	const survival_thresholds over = survival_thresholds_for(2.0);
	const auto close_to = [](double a, double b) { return std::abs(a - b) < 1e-9; };
	checks.expect(close_to(bold.potion_hp, 0.4) && close_to(careful.potion_hp, 0.6) && close_to(bold.flee_hp, 0.25) && close_to(careful.flee_hp, 0.35),
		"survival: a potion at 40-60% HP, flight at 25-35% by caution", std::format("mid: potion {:.2f} flee {:.2f}", mid.potion_hp, mid.flee_hp));
	bool ordered = true;
	for (const survival_thresholds& t : {bold, mid, careful})
	{
		ordered = ordered && t.flee_hp < t.potion_hp && t.potion_hp < t.rest_below_hp && t.rest_below_hp < t.rest_until_hp && t.rest_until_hp <= 1.0;
	}
	checks.expect(ordered, "survival: flee < potion < rest start < rest goal at every caution");
	checks.expect(bold.potion_hp < mid.potion_hp && mid.potion_hp < careful.potion_hp && bold.rest_below_hp < careful.rest_below_hp
		&& bold.logout_hp < careful.logout_hp && bold.eat_hunger < careful.eat_hunger, "survival: a cautious bot drinks, rests and eats sooner");
	checks.expect(over.potion_hp == careful.potion_hp && over.eat_hunger == careful.eat_hunger, "survival: caution is clamped to 0..1");
}

static void check_survival_choices(check_list& checks)
{
	const survival_thresholds limits = survival_thresholds_for(0.5);   // potion 50%, flee 30%
	survival_view view;
	view.max_hp = 48;
	view.hp = 48;
	view.max_mp = 30;
	view.mp = 30;
	view.max_sp = 30;
	view.sp = 30;
	view.hunger = 80;
	view.health_items = 1;
	checks.expect(!next_item_use(view, limits), "survival: nothing to use at full health");
	view.hp = 20;
	checks.expect(next_item_use(view, limits) == item_use::health, "survival: a health potion below the potion share");
	view.hp = 30;
	view.fighting = true;
	view.threat = 15;
	checks.expect(next_item_use(view, limits) == item_use::health, "survival: in a fight, below 2.5 of the threat's best hits (30 < 37.5)");
	view.smallest_health = 23.0;   // a health potion (91)
	view.hp = 44;
	view.threat = 20;
	checks.expect(!next_item_use(view, limits), "survival: in a fight, no potion for a 4 HP scratch (under half a 23 HP potion)");
	view.hp = 30;
	checks.expect(next_item_use(view, limits) == item_use::health, "survival: in a fight, an 18 HP wound under the threat rule takes the potion");
	view.fighting = false;
	view.threat = 0;
	view.hp = 20;
	view.poisoned = true;
	view.stamina_items = 1;
	checks.expect(next_item_use(view, limits, use_bit(item_use::health)) == item_use::cure,
		"survival: a health potion blocked after a refusal is passed over (the cure comes next)");
	checks.expect(!next_item_use(view, limits, use_bit(item_use::health) | use_bit(item_use::cure)), "survival: every wanted kind blocked: nothing");
	survival_guard guard;
	guard.block(item_use::health, 10000);
	checks.expect(guard.blocked(9999) == use_bit(item_use::health) && guard.blocked(10000) == 0, "survival: a refusal's block lasts until its time");
	checks.expect(survival_guard::refusal_backoff_min_s >= 10 && survival_guard::refusal_backoff_max_s <= 30
		&& survival_guard::refusal_backoff_min_s < survival_guard::refusal_backoff_max_s, "survival: the refusal back-off is 10-30 s");
	checks.expect(may_escape_again(false, false, std::nullopt, std::nullopt, 0) && !may_escape_again(false, false, std::nullopt, 1000, 5000)
		&& may_escape_again(false, false, std::nullopt, 1000, 1000 + escape_cooldown_ms), "survival: a new escape waits out the cooldown after the last");
	checks.expect(!may_escape_again(true, false, 100000, 1000, 200000), "survival: a cornered escape (no leg, no recall) is never replaced: it defends");
	checks.expect(!may_escape_again(true, true, std::nullopt, 1000, 200000) && !may_escape_again(true, true, 195000, 1000, 200000)
		&& may_escape_again(true, true, 190000, 1000, 200000), "survival: an escape that got away is replaced only after resting 10 s");
	view.stamina_items = 0;
	view.hp = 40;
	checks.expect(!next_item_use(view, limits), "survival: poisoned without a revitalizing potion: nothing to use");
	view.stamina_items = 1;
	checks.expect(next_item_use(view, limits) == item_use::cure, "survival: poisoned with a revitalizing potion: the cure");
	view.poisoned = false;
	view.mp = 3;
	checks.expect(!next_item_use(view, limits), "survival: a warrior never drinks mana");
	view.mage = true;
	view.mana_items = 1;
	checks.expect(next_item_use(view, limits) == item_use::mana, "survival: a mage drinks mana below 30%");
	view.mage = false;
	view.hunger = 20;
	view.food_items = 1;
	checks.expect(next_item_use(view, limits) == item_use::food, "survival: food at hunger 20 (eats at 33 or less, caution 0.5)");
	view.fighting = true;
	checks.expect(!next_item_use(view, limits), "survival: no eating in a fight");
	view.fighting = false;
	view.hunger = -1;
	checks.expect(!next_item_use(view, limits), "survival: hunger not yet known: no eating");

	survival_view hurt;
	hurt.max_hp = 48;
	hurt.hp = 10;   // 21%, under the 30% flight share
	hurt.hunger = 80;
	checks.expect(should_escape(hurt, limits, true), "survival: attacked at 21% HP without a potion: it runs");
	checks.expect(!should_escape(hurt, limits, false), "survival: not attacked: no flight (it rests)");
	hurt.health_items = 2;
	checks.expect(!should_escape(hurt, limits, true), "survival: at 21% with potions it drinks rather than run");
	hurt.hp = 6;   // 12.5%, under half the flight share
	checks.expect(should_escape(hurt, limits, true), "survival: under half the flight share it runs whatever it holds");

	hurt.hp = 20;
	checks.expect(wants_rest(hurt, limits), "survival: 42% HP out of a fight: a rest");
	hurt.hunger = 0;
	checks.expect(!wants_rest(hurt, limits), "survival: no rest at hunger 0 (nothing regenerates)");
	hurt.hunger = 80;
	hurt.fighting = true;
	checks.expect(!wants_rest(hurt, limits), "survival: no rest in a fight");
	hurt.fighting = false;
	hurt.hp = 46;
	checks.expect(!hurt_for_logout(hurt, limits), "survival: a healthy bot logs out at once");
	hurt.poisoned = true;
	checks.expect(hurt_for_logout(hurt, limits), "survival: a poisoned bot waits before its logout");
}

static void check_survival_items(check_list& checks, const game_data& data)
{
	const auto row = [&data](int id) { return data.item(id); };
	const item_info* health = row(91);
	const item_info* big_health = row(92);
	const item_info* super_health = row(840);
	const item_info* dilution = row(97);
	const item_info* revitalizing = row(95);
	const item_info* recall = row(114);
	const item_info* baguette = row(98);
	if (!health || !big_health || !super_health || !dilution || !revitalizing || !recall || !baguette)
	{
		checks.expect(false, "survival items: rows 91, 92, 840, 95, 97, 98 and 114 exist");
		return;
	}
	checks.expect(serves(*health, item_use::health) && serves(*big_health, item_use::health) && !serves(*health, item_use::mana),
		"survival items: health potions serve health", std::format("91 averages {:.1f}, 92 {:.1f}, 840 {:.1f}", average_effect(*health),
		average_effect(*big_health), average_effect(*super_health)));
	checks.expect(average_effect(*health) == 23.0, "survival items: a health potion averages 2d12+10 = 23");
	checks.expect(!serves(*dilution, item_use::cure) && !serves(*dilution, item_use::stamina), "survival items: the dilution potion (97) is no cure");
	checks.expect(serves(*revitalizing, item_use::cure) && serves(*revitalizing, item_use::stamina), "survival items: a revitalizing potion cures poison");
	checks.expect(serves(*recall, item_use::recall) && serves(*baguette, item_use::food), "survival items: the recall scroll and a baguette");

	bot_character character = level_one(data);
	character.bag[0] = item_slot{.item_id = 840, .count = 1};
	character.bag[1] = item_slot{.item_id = 91, .count = 1};
	character.bag[2] = item_slot{.item_id = 92, .count = 1};
	character.bag[3] = item_slot{.item_id = 114, .count = 1};
	character.bag[4] = item_slot{.item_id = 97, .count = 1};
	checks.expect(pick_item(data, character, item_use::health, 20) == 1, "survival items: a small wound takes the small potion");
	checks.expect(pick_item(data, character, item_use::health, 60) == 2, "survival items: a 60 HP wound takes the big potion");
	checks.expect(pick_item(data, character, item_use::health, 200) == 0, "survival items: a 200 HP wound takes the super potion");
	checks.expect(pick_item(data, character, item_use::recall, 0) == 3, "survival items: the recall scroll is found");
	checks.expect(pick_item(data, character, item_use::cure, 0) == -1 && count_for(data, character, item_use::health) == 3,
		"survival items: no cure in a bag with only a dilution potion; three health potions counted");
	const survival_view view = survival_view_of(data, character, false, false, 0);
	checks.expect(view.health_items == 3 && view.recall_items == 1 && view.stamina_items == 0 && view.smallest_health == 23.0,
		"survival items: the view counts the bag in one pass, the smallest health potion 23", std::format("health {}, recall {}, smallest {:.1f}",
		view.health_items, view.recall_items, view.smallest_health));
}

static void check_death_memory(check_list& checks, const game_data& data)
{
	const death_record death{"default", 100, 100, "npc.giant_ant.name", 2, 0.0, 3, 0};
	const std::vector<death_record> deaths{death};
	const double fresh = area_danger(deaths, "default", 95, 95, 10, 10, 0.0);
	const double later = area_danger(deaths, "default", 95, 95, 10, 10, death_memory_seconds);
	checks.expect(fresh == 1.0 && std::abs(later - 0.3679) < 0.001, "death memory: a fresh death weighs 1, after 3 h of play 1/e",
		std::format("{:.4f}, {:.4f}", fresh, later));
	checks.expect(area_danger(deaths, "arefarm", 95, 95, 10, 10, 0.0) == 0.0 && area_danger(deaths, "default", 150, 150, 10, 10, 0.0) == 0.0,
		"death memory: another map or a spot far from it is untouched");
	checks.expect(kind_danger(deaths, 3, 0.0) == killer_kind_share && kind_danger(deaths, 0, 0.0) == 0.0,
		"death memory: its killer's kind counts half against that kind only");
	checks.expect(danger_factor(1.0, 0.5) < 1.0 / 5.6 && danger_factor(0.0, 0.5) == 1.0, "death memory: a fresh death outweighs choose_spot's spread",
		std::format("factor {:.4f}", danger_factor(1.0, 0.5)));
	checks.expect(killer_config(data, "npc.giant_ant.name") == 3 && killer_config(data, "SomePlayer") == -1 && killer_config(data, "npc..name") == -1,
		"death memory: the killer key names npc config 3 (giant ant); a player's name none");

	std::vector<death_record> kept{death, death};
	kept[1].play_seconds = 50000.0;
	forget_old_deaths(kept, 50000.0);
	checks.expect(kept.size() == 1 && kept[0].play_seconds == 50000.0, "death memory: a death about 14 h of play old is forgotten");
	std::vector<death_record> many(max_deaths_kept + 5, death);
	for (std::size_t i = 0; i < many.size(); ++i) many[i].play_seconds = static_cast<double>(i);
	forget_old_deaths(many, static_cast<double>(many.size()));
	checks.expect(many.size() == max_deaths_kept && many.front().play_seconds == 5.0, "death memory: at most 40 kept, the oldest dropped");

	// choose_spot: the spot a steady bot picks, then a death in it
	const bot_character character = level_one(data);
	const std::vector<hunting_spot> spots = hunting_spots(data, starter_maps(), 1, character.max_hp);
	const std::vector<std::optional<int>> doors = spot_doors(data.world(), "default", spots, 1);
	std::mt19937 random(11);
	const auto usual = choose_spot(spots, doors, "default", home_farm_of("aresden"), 0.0, random);
	if (!usual)
	{
		checks.expect(false, "death memory: a spot to die in");
		return;
	}
	const hunting_spot& spot = spots[*usual];
	const std::vector<death_record> there{{spot.map, spot.x + spot.width / 2, spot.y + spot.height / 2, "npc.slime.name", 1, 0.0, spot.npc_config_id, 0}};
	const std::vector<double> factors = spot_death_factors(spots, there, 0.0, 0.5);
	int returns = 0;
	for (std::uint32_t seed = 1; seed <= 40; ++seed)
	{
		std::mt19937 draw(seed);
		const auto chosen = choose_spot(spots, doors, "default", home_farm_of("aresden"), 1.0, draw, factors);
		if (!chosen || chosen == usual) ++returns;
	}
	checks.expect(returns == 0, "death memory: after a death there, 40 draws never pick that spot", std::format("{} {},{} npc {}; factor {:.4f}",
		spot.map, spot.x, spot.y, spot.npc_config_id, factors[*usual]));
	const std::vector<double> faded = spot_death_factors(spots, there, death_memory_seconds * 5.0, 0.5);
	checks.expect(faded[*usual] > 0.6, "death memory: 15 h of play later the spot is mostly forgiven", std::format("factor {:.3f}", faded[*usual]));

	const std::vector<danger_zone> young = danger_zones(data, starter_maps(), 1, character.max_hp);
	const std::vector<danger_zone> older = danger_zones(data, starter_maps(), 5, data.max_hp(5, 14, 17));
	const auto has_ants = [](const std::vector<danger_zone>& zones)
	{
		return std::any_of(zones.begin(), zones.end(), [](const danger_zone& zone) { return zone.npc_config_id == 3; });
	};
	checks.expect(has_ants(young) && !has_ants(older), "death memory: giant ants are a danger zone at level 1, not at level 5");
}

static void check_survival_parser(check_list& checks, const game_data& data)
{
	bot_character character;
	character_parser parser(character, data, "brain-check");
	const auto feed = [&parser](const std::vector<char>& message) { parser.apply(message.data(), message.size()); };
	auto effect = notify<hb::net::PacketNotifyMagicEffect>(net::Notify::MagicEffectOn);
	effect.magic_type = hb::shared::magic::Poison;
	feed(packet_bytes(effect));
	const bool on = character.poisoned;
	effect.header.msg_type = net::Notify::MagicEffectOff;
	feed(packet_bytes(effect));
	checks.expect(on && !character.poisoned, "survival parser: poison on and off by MagicEffectOn/Off");

	const auto notice = [](std::string_view key)
	{
		auto packet = notify<hb::net::PacketNotifyNoticeMsg>(net::Notify::NoticeMsg);
		packet.key_size = static_cast<std::uint16_t>(key.size());
		std::vector<char> message = packet_bytes(packet);
		message.insert(message.end(), key.begin(), key.end());
		return message;
	};
	feed(notice("notice.combat.poison_damage"));
	const bool ticked = character.poisoned;
	feed(notice("notice.combat.poison_cured"));
	feed(notice("notice.recall.restricted"));
	checks.expect(ticked && !character.poisoned && character.recalls_refused == 1, "survival parser: a poison tick, its cure and a refused recall");

	character.bag[0] = item_slot{.item_id = 91, .count = 1};
	auto count = notify<hb::net::PacketNotifySetItemCount>(net::Notify::set_item_count);
	count.item_index = 0;
	count.count = 1;
	count.notify = hb::net::item_count_reply::use_refused;
	feed(packet_bytes(count));
	auto depleted = notify<hb::net::PacketNotifyItemDepletedEraseItem>(net::Notify::ItemDepletedEraseItem);
	depleted.item_index = 0;
	depleted.use_result = 1;
	feed(packet_bytes(depleted));
	checks.expect(character.uses_refused == 1 && character.items_used == 1 && character.bag[0].empty(),
		"survival parser: a refused use, then a spent potion");
}

/// <summary>Whether a request is within the server's rules (level_up_settings_handler): no negative, sum within the pool, no stat past cap.</summary>
static bool request_valid(const stat_block& stats, const stat_block& added, int pool, int cap)
{
	if (added.total() > pool) return false;
	for (int i = 0; i < stat_block::count; ++i)
	{
		if (added.value(i) < 0 || (added.value(i) > 0 && stats.value(i) + added.value(i) > cap)) return false;
	}
	return true;
}

/// <summary>Spends a pool by a plan in batches, as the brain does: the requests made, and whether each was valid and as large as its batch.</summary>
static std::pair<int, bool> spend_pool(const stat_plan& plan, stat_block& stats, int& pool, std::mt19937& random, int cap = 200)
{
	int requests = 0;
	bool valid = true;
	while (pool > 0)
	{
		const int batch = batch_points(pool, std::uniform_real_distribution<double>(0.0, 1.0)(random));
		const stat_block added = allocate_points(plan, stats, batch, 10, cap);
		valid = valid && request_valid(stats, added, pool, cap) && added.total() == batch;
		if (added.total() == 0) break;
		stats = stats + added;
		pool -= added.total();
		++requests;
	}
	return {requests, valid};
}

/// <summary>Levels a character from its creation stats to 180 by a plan, 3 points a level, spent in batches: every request valid, the
/// total right, the build unchanged; returns the first level each milestone was reached at (0 never).</summary>
static std::vector<int> simulate_plan(check_list& checks, const stat_plan& plan, std::string_view label)
{
	constexpr int base = 10;
	constexpr int cap = 200;
	stat_block stats = creation_stats(plan.build, base, 4, 10);
	int pool = 0;
	bool valid = true;
	bool totals = true;
	bool build_kept = true;
	std::vector<int> reached_at(plan.goals.size(), 0);
	std::mt19937 random(11);
	for (int level = 1; level <= 180; ++level)
	{
		if (level > 1) pool += 3;
		valid = spend_pool(plan, stats, pool, random, cap).second && valid;
		totals = totals && stats.total() + pool == 70 + 3 * (level - 1);
		build_kept = build_kept && infer_build(stats) == plan.build;
		for (std::size_t g = 0; g < plan.goals.size(); ++g)
		{
			if (reached_at[g] == 0 && stats.value(plan.goals[g].stat) >= plan.goals[g].value) reached_at[g] = level;
		}
	}
	std::string reached_text;
	for (std::size_t g = 0; g < plan.goals.size(); ++g)
	{
		reached_text += std::format("{}{} {} at {}", reached_text.empty() ? "" : ", ", stat_name(plan.goals[g].stat), plan.goals[g].value, reached_at[g]);
	}
	checks.expect(valid && totals && build_kept, std::format("stat plan: {} from level 1 to 180", label),
		std::format("{}; at 180 {}; milestones {}", plan.describe(), stats.describe(), reached_text));
	return reached_at;
}

static void check_stat_plans(check_list& checks, const brain_settings& settings)
{
	// Personality variation: a spread of plans over 60 accounts, the same every time, CHR rare
	int warriors = 0;
	int mages = 0;
	int with_charisma = 0;
	bool repeatable = true;
	bool shapes = true;
	std::vector<stat_block> distinct;
	for (int account = 1; account <= 60; ++account)
	{
		const personality traits = personality::from_seed(account, settings);
		const stat_plan plan = make_stat_plan(traits.build, account, settings.seed, traits);
		repeatable = repeatable && plan == make_stat_plan(traits.build, account, settings.seed, traits);
		const stat_block& w = plan.weights;
		if (plan.build == build_kind::mage)
		{
			++mages;
			shapes = shapes && w.intel > 0 && w.mag > 0 && w.vit > 0 && w.str == 0 && w.dex == 0;
		}
		else
		{
			++warriors;
			shapes = shapes && w.str > 0 && w.vit > 0 && w.dex > 0 && w.intel == 0 && w.mag == 0;
		}
		with_charisma += w.chr > 0 ? 1 : 0;
		if (std::find(distinct.begin(), distinct.end(), w) == distinct.end()) distinct.push_back(w);
	}
	checks.expect(repeatable, "stat plan: an account gets the same plan every time");
	checks.expect(shapes && warriors > 0 && mages > 0, "stat plan: warriors spend STR, DEX, VIT; mages INT, MAG, VIT",
		std::format("{} warriors, {} mages of 60", warriors, mages));
	checks.expect(distinct.size() >= 4 && with_charisma < 15, "stat plan: personalities vary the shares; CHR is rare",
		std::format("{} different weight sets, {} of 60 with CHR", distinct.size(), with_charisma));

	personality steady;
	steady.caution = 0.5;
	const stat_plan warrior = make_stat_plan(build_kind::warrior, 1, settings.seed, steady);
	const stat_plan mage = make_stat_plan(build_kind::mage, 1, settings.seed, steady);
	const std::vector<int> warrior_at = simulate_plan(checks, warrior, "warrior");
	const std::vector<int> mage_at = simulate_plan(checks, mage, "mage");
	// Warrior milestones STR 14, 28, 40, 52; mage INT 18, 20, STR 15, INT 24, 26, 34, 47, 67, 123
	checks.expect(warrior_at.size() == 4 && warrior_at[1] > 0 && warrior_at[1] <= 15 && warrior_at[3] > 0 && warrior_at[3] <= 35,
		"stat plan: a warrior reaches STR 28 by level 15 and STR 52 by level 35");
	checks.expect(mage_at.size() == 9 && mage_at[0] > 0 && mage_at[0] <= 5 && mage_at[5] > 0 && mage_at[5] <= 20 && mage_at[6] > 0 && mage_at[6] <= 30,
		"stat plan: a mage reaches INT 18 by level 5, INT 34 by 20, INT 47 by 30");

	// The live bots: level 16, random creation stats, 45 points waiting
	const stat_block old_stats{14, 12, 11, 10, 11, 12};
	stat_block stats = old_stats;
	int pool = 45;
	std::mt19937 random(5);
	const auto [requests, valid] = spend_pool(warrior, stats, pool, random);
	checks.expect(valid && pool == 0 && stats.total() == old_stats.total() + 45 && infer_build(stats) == build_kind::warrior && requests <= 4,
		"stat plan: a level 16 bot with 45 points catches up in a few valid requests", std::format("{} requests: {}", requests, stats.describe()));

	const stat_block near_cap{199, 200, 200, 10, 10, 10};
	const stat_block capped = allocate_points(warrior, near_cap, 6, 10, 200);
	checks.expect(capped.total() == 6 && capped.str == 1 && capped.vit == 0 && capped.dex == 0 && request_valid(near_cap, capped, 6, 200),
		"stat plan: a stat at cap takes no point; with the plan's stats full the rest go to the others", capped.describe());
	const stat_block full{200, 200, 200, 200, 200, 200};
	checks.expect(allocate_points(warrior, full, 3, 10, 200).total() == 0 && allocate_points(warrior, old_stats, 0, 10, 200).total() == 0,
		"stat plan: nothing is spent with every stat at cap, or with no points");
	checks.expect(batch_points(3, 0.0) == 3 && batch_points(9, 0.0) == 9 && batch_points(45, 0.0) == 18 && batch_points(45, 1.0) == 45
		&& batch_points(0, 0.5) == 0, "stat plan: a batch is the whole pool up to 9, else 40% to all of it");
}

static void check_citizenship(check_list& checks, const game_data& data)
{
	const world_data& world = data.world();
	const map_info* hall1 = world.find_map("cityhall_1");
	const map_info* hall2 = world.find_map("cityhall_2");
	checks.expect(hall1 && hall1->location == "aresden" && hall2 && hall2->location == "elvine" && cityhall_of("aresden") == "cityhall_1"
		&& cityhall_of("elvine") == "cityhall_2", "citizenship: the city halls' maps rows are of their towns");
	checks.expect(citizenship_refusal(5, "NONE", "cityhall_1", hall1, "aresden").empty() && citizenship_refusal(12, "NONE", "cityhall_2", hall2,
		"elvine").empty(), "citizenship: a level 5+ traveller in its home city hall may ask");
	checks.expect(!citizenship_refusal(4, "NONE", "cityhall_1", hall1, "aresden").empty(), "citizenship: not below level 5 (d-161)");
	checks.expect(!citizenship_refusal(9, "NONE", "default", world.find_map("default"), "aresden").empty(), "citizenship: never on default");
	checks.expect(!citizenship_refusal(9, "NONE", "aresden", world.find_map("aresden"), "aresden").empty()
		&& !citizenship_refusal(9, "NONE", "arefarm", world.find_map("arefarm"), "aresden").empty(), "citizenship: only in the city hall, not the town or farm");
	checks.expect(!citizenship_refusal(9, "NONE", "cityhall_2", hall2, "aresden").empty(), "citizenship: never in the other town's city hall");
	checks.expect(!citizenship_refusal(9, "aresden", "cityhall_1", hall1, "aresden").empty() && !citizenship_refusal(9, "default", "cityhall_1", hall1,
		"aresden").empty(), "citizenship: not when already a citizen, nor with location default");
	checks.expect(!citizenship_refusal(9, "NONE", "cityhall_1", nullptr, "aresden").empty(), "citizenship: not when the map has no maps row");
	checks.expect(wants_citizenship(5, "NONE") && !wants_citizenship(4, "NONE") && !wants_citizenship(9, "elvine") && !wants_citizenship(9, ""),
		"citizenship: wanted from level 5 by a traveller only");

	// The walk to the city hall at level 5: from where a traveller is (default, the farms, the town, the buildings bots log out in)
	bool routes = true;
	std::string missing;
	for (const auto& [from, town] : std::vector<std::pair<std::string, std::string>>{{"default", "aresden"}, {"default", "elvine"},
		{"arefarm", "aresden"}, {"elvfarm", "elvine"}, {"aresden", "aresden"}, {"elvine", "elvine"}, {"bsmith_1f", "aresden"},
		{"wrhus_2f", "elvine"}, {"gshop_2", "elvine"}, {"cityhall_1", "aresden"}})
	{
		if (find_map_route(world, from, cityhall_of(town), citizenship_level)) continue;
		routes = false;
		missing += std::format(" {}->{}", from, cityhall_of(town));
	}
	checks.expect(routes, "citizenship: a level 5 traveller can walk to its city hall from default, the farms, the towns and their buildings",
		missing.empty() ? std::string() : "no route:" + missing);

	const auto for_aresden = maps_for_side(world, starter_maps(), "aresden");
	const auto for_elvine = maps_for_side(world, starter_maps(), "elvhunter");
	const auto for_traveller = maps_for_side(world, starter_maps(), "NONE");
	const auto has = [](const std::vector<std::string>& maps, std::string_view map) { return std::find(maps.begin(), maps.end(), map) != maps.end(); };
	checks.expect(!has(for_aresden, "elvfarm") && has(for_aresden, "arefarm") && has(for_aresden, "default") && !has(for_elvine, "arefarm")
		&& has(for_elvine, "elvfarm") && for_traveller.size() == starter_maps().size(), "citizenship: a citizen hunts off the other town's farm");

	// The parser takes the location from either answer
	bot_character character;
	character.location = "NONE";
	const std::string account = "brain-check";
	character_parser parser(character, data, account);
	hb::net::PacketResponseCivilRight civil{};
	civil.header.msg_id = net::MsgId::ResponseCivilRight;
	civil.header.msg_type = 0;
	std::copy_n("NONE", 4, civil.location);
	auto bytes = packet_bytes(civil);
	parser.apply(bytes.data(), bytes.size());
	const bool refused = character.civil_refused == 1 && character.location == "NONE";
	civil.header.msg_type = 1;
	std::fill(std::begin(civil.location), std::end(civil.location), '\0');
	std::copy_n("aresden", 7, civil.location);
	bytes = packet_bytes(civil);
	parser.apply(bytes.data(), bytes.size());
	checks.expect(refused && character.location == "aresden" && character.side() == "aresden" && character.civil_refused == 1,
		"citizenship: the parser counts a refusal and takes the joined town");
}

static void check_knowledge_file(check_list& checks, const bot_config& config, const std::filesystem::path& config_dir)
{
	// A round trip through a brain file of its own in a scratch folder of the config folder (never the live brains), removed afterwards
	const std::filesystem::path dir = config_dir / "brain-check-scratch";
	bot_knowledge written("brain-check-000000", 1, config.brain);
	written.set_build(build_kind::mage);
	written.set_plan(make_stat_plan(build_kind::mage, 1, config.brain.seed, written.traits()));
	written.progress() = {stat_block{1, 2, 0, 9, 8, 0}, 4, 1};
	written.citizenship() = {"elvine", 5, 1765000000, 0, 0};
	written.deaths().push_back({"arefarm", 120, 85, "npc.giant_ant.name", 2, 3600.5, 3, 1765000100});
	const bool saved = written.save(dir);
	bot_knowledge read("brain-check-000000", 1, config.brain);
	const bool loaded = read.load(dir);
	checks.expect(saved && loaded && read.plan() == written.plan() && read.progress() == written.progress()
		&& read.citizenship() == written.citizenship() && read.build() == build_kind::mage, "brain file: the stat plan, its progress and the "
		"citizenship survive a save and a load", written.plan() ? written.plan()->describe() : std::string("no plan"));
	checks.expect(loaded && read.deaths() == written.deaths(), "brain file: a death (map, tile, killer and its config, level, play and unix "
		"time) survives a save and a load");
	std::error_code ec;
	std::filesystem::remove(dir / "brain-check-000000.json", ec);
	std::filesystem::remove(dir, ec);
}

int run_brain_check(const bot_config& config, const std::filesystem::path& config_dir)
{
	hb::logger::log("brain-check: loading the game data");
	const auto data = game_data::load(resolve_config_path(config_dir, config.world.world_db), resolve_config_path(config_dir, config.world.formulas_dir));
	check_list checks;
	checks.expect(data.has_value(), "game data loads (world.db and formulas)");
	if (data)
	{
		check_game_data(checks, *data);
		check_parser(checks, *data);
		check_targets(checks, *data);
		check_judge_item(checks, *data);
		check_spots(checks, *data);
		check_resting(checks, *data);
		check_weapon(checks, *data);
		check_citizenship(checks, *data);
		check_survival_items(checks, *data);
		check_death_memory(checks, *data);
		check_survival_parser(checks, *data);
	}
	check_survival_thresholds(checks);
	check_survival_choices(checks);
	check_personalities(checks, config.brain);
	check_creation(checks);
	check_stat_plans(checks, config.brain);
	check_knowledge_file(checks, config, config_dir);
	check_courtesy(checks);
	check_retreat(checks);
	check_fight_overrun(checks);
	check_give_ups(checks);
	check_walk_away(checks);
	hb::logger::log("brain-check {}: {} of {} checks passed", checks.failures() == 0 ? "passed" : "FAILED", checks.checks() - checks.failures(),
		checks.checks());
	return checks.failures() == 0 ? 0 : 1;
}

} // namespace hb::bot_host
