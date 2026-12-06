// bot_brain_check.cpp: --brain-check. Notes: bot_brain_check.h.

#include "bot_brain_check.h"
#include "bot_character.h"
#include "bot_game_data.h"
#include "bot_knowledge.h"
#include "bot_planner.h"
#include "bot_wire.h"
#include "item/item_enums.h"
#include "log.h"
#include "net_messages.h"
#include "packet/shared_packets.h"
#include <algorithm>
#include <cstdlib>
#include <format>
#include <optional>
#include <random>
#include <string>
#include <string_view>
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
	}
	check_personalities(checks, config.brain);
	check_creation(checks);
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
