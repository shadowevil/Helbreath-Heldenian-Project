// bot_brain_check.cpp: --brain-check. Notes: bot_brain_check.h.

#include "bot_brain_check.h"
#include "bot_brain.h"
#include "bot_character.h"
#include "bot_config.h"
#include "bot_errands.h"
#include "bot_exploit.h"
#include "bot_exploit_pairing.h"
#include "bot_exploit_probes_balance.h"
#include "bot_exploit_probes_faction.h"
#include "bot_exploit_probes_speed.h"
#include "bot_exploit_probes_zone.h"
#include "bot_gait.h"
#include "bot_game_data.h"
#include "bot_intelligence.h"
#include "bot_knowledge.h"
#include "bot_magic.h"
#include "bot_map.h"
#include "bot_navigator.h"
#include "bot_pack.h"
#include "bot_pit.h"
#include "bot_planner.h"
#include "bot_pvp.h"
#include "bot_reports.h"
#include "bot_routes.h"
#include "bot_spots.h"
#include "bot_stat_plan.h"
#include "bot_survival.h"
#include "bot_tasks_hunt.h"
#include "bot_tasks_survival.h"
#include "bot_wire.h"
#include "bot_world_view.h"
#include "entity/action_id.h"
#include "game/action/action_result.h"
#include "game/action/action_timing.h"
#include "game/action/attack_reach.h"
#include "game/balance_constants.h"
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
#include <fstream>
#include <functional>
#include <iterator>
#include <limits>
#include <memory>
#include <optional>
#include <random>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <tuple>
#include <utility>
#include <vector>

namespace hb::bot_host
{

namespace net = hb::shared::net;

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

	// HH-0768: free gold, by the defaults (detour 8, player radius 5, grace 60 s)
	const loot_settings gold_rules;
	const tile_pos self{100, 100};
	const bot_time fresh = now - 5000;
	const bot_time lain = now - static_cast<bot_time>(gold_rules.free_gold_grace_seconds) * 1000;
	const std::vector<tile_pos> nobody;
	const std::vector<tile_pos> looter{{106, 100}};   // an active player beside the gold at (104,100)
	checks.expect(pick_free_gold({{{104, 100}, fresh}}, self, nobody, now, gold_rules) == tile_pos{104, 100},
		"free gold: gold in view 4 tiles off with no active player near it is taken");
	checks.expect(!pick_free_gold({{{104, 100}, fresh}}, self, looter, now, gold_rules),
		"free gold: gold beside an active player (2 tiles from it), seen 5 s ago, is left (d-159)");
	checks.expect(pick_free_gold({{{104, 100}, lain}}, self, looter, now, gold_rules) == tile_pos{104, 100},
		"free gold: the same gold once seen lying the grace time is taken");
	checks.expect(!pick_free_gold({{{109, 100}, fresh}}, self, nobody, now, gold_rules) && pick_free_gold({{{108, 100}, fresh}}, self, nobody, now, gold_rules),
		"free gold: a detour of 9 tiles (past free_gold_detour_tiles 8) is skipped, 8 is taken");
	checks.expect(pick_free_gold({{{106, 100}, fresh}, {{102, 101}, fresh}, {{104, 100}, fresh}}, self, {{98, 101}}, now, gold_rules) == tile_pos{104, 100},
		"free gold: of the free piles the nearest is taken; one by an active player is passed over");
	loot_settings no_gold = gold_rules;
	no_gold.free_gold_detour_tiles = 0;
	checks.expect(!pick_free_gold({{{100, 100}, lain}}, self, nobody, now, no_gold), "free gold: a detour of 0 takes none, not even underfoot");
	// A pile it could not reach is passed over for free_gold_retry_seconds (600), whatever left_memory_seconds says (0 here)
	loot_settings forgetful = gold_rules;
	forgetful.left_memory_seconds = 0;
	std::vector<left_drop> failed;
	const int gold_id = hb::shared::item::ItemId::Gold;
	remember_failed_gold(failed, {104, 100}, gold_id, now, forgetful);
	const bot_time retry_ms = static_cast<bot_time>(gold_rules.free_gold_retry_seconds) * 1000;
	const bool held_scan = recently_left(failed, {104, 100}, gold_id, now + 500) && recently_left(failed, {104, 100}, gold_id, now + retry_ms - 1);
	const bool freed = !recently_left(failed, {104, 100}, gold_id, now + retry_ms);
	loot_settings too_short = gold_rules;
	too_short.free_gold_retry_seconds = 0;   // below the key's range: the floor of 30 s still holds
	std::vector<left_drop> floored;
	remember_failed_gold(floored, {104, 100}, gold_id, now, too_short);
	checks.expect(held_scan && freed && recently_left(floored, {104, 100}, gold_id, now + 29000),
		"free gold: an unreachable pile is passed over for free_gold_retry_seconds (600 s) with left_memory_seconds 0, then tried again; never under 30 s");
}

static void check_retreat(check_list& checks)
{
	checks.expect(!should_retreat(48, 48, 0.5, 4) && !should_retreat(20, 48, 0.5, 4), "retreat: a healthy bot fights on");
	checks.expect(should_retreat(12, 48, 0.5, 4) && should_retreat(6, 48, 0.0, 4), "retreat: below its caution share of HP it walks away",
		"27.5% at caution 0.5, 15% at 0");
	checks.expect(!should_retreat(12, 48, 0.0, 4) && should_retreat(12, 48, 1.0, 4), "retreat: caution raises the share (15% to 40%)");
	checks.expect(should_retreat(30, 48, 0.0, 16), "retreat: below two of the monster's best hits, whatever the share");
}

static void check_leave_hold(check_list& checks)
{
	// HH-0736: bot-000019, boxed in by an attack_dummy it had left on fight_overrun, re-picked it every 30 ms (437 report candidates in 3 min)
	checks.expect(leave_entry_hold(true, false, false) == leave_hold::soft && leave_entry_hold(true, true, true) == leave_hold::soft,
		"leave hold: boxed in, a monster it left is a candidate of last resort, never an ordinary one (no re-pick loop)");
	checks.expect(leave_entry_hold(false, false, false) == leave_hold::hard && leave_entry_hold(false, false, true) == leave_hold::hard,
		"leave hold: not boxed, an entry that gives way to no attacker holds");
	checks.expect(leave_entry_hold(false, true, false) == leave_hold::none,
		"leave hold: past the cooldown a monster that hits it overrides an entry that allows it, as before");
	checks.expect(leave_entry_hold(false, true, true) == leave_hold::soft,
		"leave hold: within the cooldown a hitter is taken only when nothing else passes the filters");
	// The scan's pick: a fresh candidate beats a held one; the held one is taken only when every fresh one was filtered out
	const std::vector<double> boxed_values{0.4, 0.9};
	checks.expect(pick_with_holds(boxed_values, {true, false}, {true, true}) == std::pair<std::size_t, bool>{1, false}
		&& pick_with_holds(boxed_values, {false, true}, {true, true}) == std::pair<std::size_t, bool>{0, false},
		"leave hold: boxed in with a fresh neighbour that passes the filters, that one is taken, whichever is the stronger");
	const std::vector<double> only_held{0.4};
	checks.expect(pick_with_holds(only_held, {true}, {true}) == std::pair<std::size_t, bool>{0, true},
		"leave hold: boxed in and the only fresh neighbour filtered out (a player has it, a danger zone), the held one is taken");
	checks.expect(pick_with_holds({-1.0, 0.5}, {false, false}, {true, true}) == std::pair<std::size_t, bool>{1, false}
		&& !pick_with_holds({}, {}, {}) && !pick_with_holds({-1.0}, {true}, {true}),
		"leave hold: closed values (below 0) are never taken, held or not, and nothing to pick is none");
	// A held hitter at its side is not passed over for a candidate several tiles off, which the bot would walk to under its hits
	checks.expect(pick_with_holds({0.4, 0.9}, {true, false}, {true, false}) == std::pair<std::size_t, bool>{0, true}
		&& pick_with_holds({0.4, 0.9}, {true, false}, {true, true}) == std::pair<std::size_t, bool>{1, false}
		&& pick_with_holds({-1.0, 0.9}, {true, false}, {true, false}) == std::pair<std::size_t, bool>{1, false},
		"leave hold: a held hitter next to it beats a fresh candidate not next to it, loses to one next to it, and a closed one holds nothing");
	// The weakest-first repick: a monster it left is not the weakest while another is next to it, and is when it is all there is
	const std::vector<double> dummy_scores{50.0, 0.2};   // the left dummy has the best 1/hp_left score
	const auto fresh_pick = break_out_target(break_out_without_left(dummy_scores, {true, false}));
	const auto lone_pick = break_out_target(break_out_without_left({50.0, -1.0}, {true, false}));
	checks.expect(fresh_pick == std::size_t{1} && lone_pick == std::size_t{0}
		&& break_out_target(break_out_without_left(dummy_scores, {false, false})) == std::size_t{0},
		"leave hold: the weakest-first repick passes over a monster it left for a fresh neighbour, and takes it when nothing else is next to it");
	// The break-out pick starts the fight clock afresh: the stored time of an overrun leave ends the next tick, a fresh one does not
	constexpr double slow_kill_s = 11.4;
	const bot_time stored_ms = 200000;
	checks.expect(fight_overrun(stored_ms, slow_kill_s) && !fight_overrun(0, slow_kill_s) && !fight_overrun(5000, slow_kill_s),
		"leave hold: a break-out pick with its fight clock reset is no overrun at once (200 s stored, 0 s fresh)");
	// The call the scan makes at a pick: boxed with a left monster, its stored fight time goes; otherwise it stays
	const std::map<std::uint16_t, int> left_alone{{7, 1}};
	std::map<std::uint16_t, int> fought{{7, 114000}, {8, 5000}};
	restart_fight_clock(false, left_alone, fought, std::uint16_t{7});
	checks.expect(fought.contains(7), "leave hold: a pick that is not boxed in keeps the stored fight time of a monster it left");
	restart_fight_clock(true, left_alone, fought, std::uint16_t{8});
	checks.expect(fought.contains(8), "leave hold: a boxed pick of a monster it never left keeps its fight time");
	restart_fight_clock(true, left_alone, fought, std::uint16_t{7});
	checks.expect(!fought.contains(7) && fought.contains(8),
		"leave hold: a boxed break-out pick of a monster it left erases its stored fight time, and only its");
	const pack_settings pack;
	checks.expect(pack.leave_cooldown_pack_ms > pack.leave_cooldown_ms && pack.boxed_recall_seconds > 0,
		"leave hold: the cooldown after a pack leave is longer, and the boxed recall is on by default");
}

/// <summary>The churn found live at 200 bots (2026-12-08, HH-0740 and HH-0736), driven at planner level: the hunt task has no driver here,
/// so the scan's reading of a leave entry and the box-in's tick order are modelled on the planner functions they call.</summary>
static void check_live_churn(check_list& checks)
{
	// HH-0740: 95% of 0-swing "a player has it" leaves were races another bot won, its pick 5 tiles off at the median and the bot's own 8 tiles off
	const hunt_settings hunt;
	const std::vector<player_spot> rival{{30, {105, 100}}};
	checks.expect(contested_by_player(rival, {100, 100}, {92, 100}, 40, hunt.contest_tiles) && !contested_by_player(rival, {100, 100}, {92, 100}, 40, 2),
		"live churn: a monster another bot stands 5 tiles from, the bot 8, is not picked at the default contest radius (the old 2 picked it and "
		"left it at 0 swings when the other bot came next to it)");
	checks.expect(player_engaged({.player_adjacent = true}, 0) && !contested_by_player(rival, {100, 100}, {103, 100}, 40, hunt.contest_tiles),
		"live churn: a monster a player stands next to is not picked, as the leave reads it; one the bot is nearer to than any player is its own");

	// A leave entry as the scan reads it: gone once until_ms is reached, else held as leave_entry_hold says (drop_target sets until_ms to the
	// longer of the leave's ignore time, 15 s at the shortest, and its cooldown)
	const pack_settings pack;
	const auto pickable = [](bot_time now, bot_time until_ms, bot_time cooldown_until_ms, give_up::type kind, bool hits_bot)
	{
		return reached(now, until_ms) || leave_entry_hold(false, hits_bot && attacker_overrides(kind), !reached(now, cooldown_until_ms)) != leave_hold::hard;
	};
	constexpr bot_time shortest_ignore_ms = 15000;
	constexpr bot_time tick_ms = 20;
	bool held_through = true;
	bool free_after = true;
	for (const give_up::type kind : {give_up::lost, give_up::retreat, give_up::ending, give_up::courtesy, give_up::dry_swings, give_up::too_fast,
		give_up::overrun, give_up::pack, give_up::no_cast_tile, give_up::outpaced})
	{
		const bot_time cooldown_ms = kind == give_up::pack ? pack.leave_cooldown_pack_ms : pack.leave_cooldown_ms;
		const bot_time until_ms = std::max(shortest_ignore_ms, cooldown_ms);
		for (bot_time t = 0; t < until_ms; t += tick_ms) held_through = held_through && !pickable(t, until_ms, cooldown_ms, kind, false);
		free_after = free_after && pickable(until_ms, until_ms, cooldown_ms, kind, false);
	}
	checks.expect(held_through && free_after, "live churn: a monster left for any reason, the ring (a pack leave) included, is not picked again "
		"while its entry lasts unless it hits the bot, and is pickable once the entry ends");

	// A ring-left monster that hits the bot: its entry gives way (attacker_overrides), so the walk-out's hold is what keeps it from a re-pick
	const bot_time hold_ms = pack.ring_walk_hold_ms;
	bool walk_holds = true;
	for (bot_time t = 0; t < hold_ms; t += tick_ms) walk_holds = walk_holds && ring_walk_holds(hold_ms, true, false, false, t);
	checks.expect(walk_holds && !ring_walk_holds(hold_ms, true, false, false, hold_ms) && !ring_walk_holds(hold_ms, false, false, false, tick_ms)
		&& !ring_walk_holds(hold_ms, true, true, false, tick_ms) && !ring_walk_holds(std::nullopt, true, false, false, tick_ms)
		&& !ring_walk_holds(hold_ms, true, false, true, tick_ms) && pickable(tick_ms, hold_ms, pack.leave_cooldown_pack_ms, give_up::pack, true),
		"live churn: a ring-left monster that hits the bot is not picked while the walk-out runs within ring_walk_hold_ms; the hold ends with "
		"the walk, the time or a release, gives way with no side free (the break-out pick), and none is set without a walk-out");
	// A walk-out that goes nowhere does not hold off self-defence for ring_walk_hold_ms (HH-0736 review)
	const bot_time stall_ms = pack.ring_walk_stall_ms;
	checks.expect(!ring_walk_released(stall_ms - tick_ms, 0, stall_ms, false) && ring_walk_released(stall_ms, 0, stall_ms, false)
		&& !ring_walk_released(hold_ms - tick_ms, 1, stall_ms, false) && ring_walk_released(0, 0, stall_ms, true) && stall_ms < hold_ms,
		"live churn: the walk-out's hold is released when no step is confirmed ring_walk_stall_ms after its start, or at once at the retreat "
		"line; a walk-out that steps keeps it");
	checks.expect(ring_leave_allowed(true, false) && ring_leave_allowed(false, true) && !ring_leave_allowed(true, true),
		"live churn: after a walk-out that went nowhere the box-in does not leave the target again (it fights where it stands); with no target it "
		"walks again");

	// HH-0736 (bot-000112, giant_ant 14146: 147 leaves in a minute): a ring that stays round the bot (2 sides free, ants next to it); each tick
	// the box-in runs before the scan (hunt_task::update). It leaves its target and starts a walk-out every leg_retry_ms while it stands
	// (at_ground); the scan takes the ant back unless the walk-out holds it, and a pick stops the walk-out
	// A stalled walk-out confirms no step; one that walks confirms its first about 0.5 s in (live: 4 steps in 2.2 s). The result: the leaves in
	// the minute, and the longest stretch with no target while the ring stood (self-defence held off)
	struct ring_minute
	{
		int leaves = 0;
		bot_time longest_unanswered_ms = 0;
	};
	const auto ring_in_a_minute = [&](std::optional<bot_time> hold, bot_time walk_ms, bool steps)
	{
		constexpr bot_time leg_retry_ms = 250;
		constexpr bot_time first_step_ms = 500;
		bool target = true;
		bool walk_running = false;
		bool walk_current = false;   // the walk-out is still the navigator's last task
		bool stalled = false;
		bot_time walk_started_ms = 0;
		std::optional<bot_time> hold_until_ms;
		bot_time box_retry_ms = 0;
		bot_time unanswered_since_ms = 0;
		ring_minute result;
		for (bot_time t = 0; t < 60000; t += tick_ms)
		{
			if (walk_running && t - walk_started_ms >= walk_ms) walk_running = false;
			const int confirmed = steps && t - walk_started_ms >= first_step_ms ? 1 : 0;
			const bool at_ground = target || !walk_running;
			if (at_ground && walk_current) stalled = ring_walk_released(t - walk_started_ms, confirmed, stall_ms, false);
			if (at_ground && reached(t, box_retry_ms) && ring_leave_allowed(target, stalled))
			{
				box_retry_ms = t + leg_retry_ms;
				result.leaves += target ? 1 : 0;
				if (target) unanswered_since_ms = t;
				target = false;
				walk_running = walk_current = true;
				stalled = false;
				walk_started_ms = t;
				hold_until_ms = hold ? std::optional<bot_time>(t + *hold) : std::nullopt;
			}
			const bool released = ring_walk_released(t - walk_started_ms, confirmed, stall_ms, false);
			if (!target && !ring_walk_holds(hold_until_ms, walk_running, false, released, t))
			{
				target = true;   // the ring-left ant, the one candidate (a soft hold); the fight takes over from the walk
				walk_running = false;
				result.longest_unanswered_ms = std::max(result.longest_unanswered_ms, t - unanswered_since_ms);
			}
		}
		return result;
	};
	const ring_minute before = ring_in_a_minute(std::nullopt, 4300, true);
	const ring_minute walked = ring_in_a_minute(hold_ms, 4300, true);
	const ring_minute stalled = ring_in_a_minute(hold_ms, 120000, false);
	checks.expect(before.leaves >= 100 && walked.leaves == 1 && stalled.leaves == 1 && stalled.longest_unanswered_ms <= stall_ms + tick_ms,
		"live churn: a standing ring no longer flip-flops between a walk-out and a re-pick: one leave while the walk-out walks, and one when it "
		"stalls, which answers the ant again within ring_walk_stall_ms and then fights where it stands", std::format("leaves a minute: {} without "
		"the hold (the live loop), {} with it at a 4.3 s walk-out (the live median), {} stalled with {} ms unanswered at most", before.leaves,
		walked.leaves, stalled.leaves, stalled.longest_unanswered_ms));

	// The stop: the fight and the step-back read it alike, so a hitter is not left by the one and taken back for the other
	checks.expect(ending_leaves_target(true, true, false) && !ending_leaves_target(true, true, true) && !ending_leaves_target(true, false, false)
		&& !ending_leaves_target(false, true, false), "live churn: past the stop's grace a target is left only with a side free and not hitting the bot");
}

static void check_fight_overrun(check_list& checks)
{
	// The HH-0664 live run: slime 11436, 2.2 s expected, 2540 swings over 33 min; rabbit 12600, 4.0 s expected, killed in 14.1 s
	checks.expect(fight_overrun(33 * 60000, 2.2), "overrun: a slime not dead after 33 minutes is left");
	checks.expect(!fight_overrun(14100, 4.0), "overrun: a slow rabbit kill (14.1 s of 4.0 s expected) is no overrun");
	checks.expect(!fight_overrun(25000, 2.2) && fight_overrun(31000, 2.2), "overrun: a quick target still gets the 30 s floor");
	checks.expect(!fight_overrun(39000, 4.0) && fight_overrun(41000, 4.0), "overrun: past the floor, ten times the expected time");

	// HH-0755: bot-000086's rabbit, 8 magic missiles in 30 s, mode on; the tail names the mode, the casts' outcomes and the damage seen
	bot_character armed;
	armed.combat_mode = true;
	bot_character unknown;
	unknown.combat_mode.reset();
	checks.expect(armed.combat_mode_text() == "on" && unknown.combat_mode_text() == "?", "overrun: the mode reads on, or ? before an echo");
	overrun_fight spell;
	spell.combat_mode = armed.combat_mode_text();
	spell.by_spell = true;
	spell.swings = 8;
	spell.casts = 8;
	spell.landed = 7;
	spell.interrupted = 1;
	spell.dry = 8;
	spell.dry_limit = 40;
	spell.step_backs = 4;
	checks.expect(overrun_fight_text(spell) == "; fight since the pick: mode on, by spell, 8 swings, 8 casts (7 landed, 0 fizzled, 1 cut off, "
		"0 unanswered), 0 hits for 0 damage, 8 dry of 40, 4 steps back, 0 no-attack exits, 0 motions refused",
		"overrun: the unkillable report names the mode and what the casts did");
	overrun_fight bare;
	bare.combat_mode = "on";
	bare.fists = true;
	bare.swings = 31;
	bare.hits = 29;
	bare.damage = 3;
	bare.dry_limit = hunt_task::max_dry_swings;
	overrun_fight bare_later = bare;
	bare_later.swings = 40;
	bare_later.damage = 12;
	checks.expect(overrun_fight_text(bare).find("mode on, bare-handed, 31 swings") != std::string::npos
		&& normalize_report_fact(overrun_fight_text(bare)) == normalize_report_fact(overrun_fight_text(bare_later)),
		"overrun: a bare-handed fight reads so; only numbers differ between two such reports, so they are one finding");

	// HH-0755: an overrun is an unkillable finding only past the damage the monster could outlive (its most HP and the most it heals)
	npc_info orc;
	orc.hp_min = 8;
	orc.hp_max = 20;
	npc_info scorpion;
	scorpion.hp_min = 31;
	scorpion.hp_max = 36;
	npc_info dummy;
	dummy.hp_min = 51;
	dummy.hp_max = 60;
	checks.expect(unkillable_damage(orc, 30000, 1.0) == 20 + 3 * 11 && unkillable_damage(orc, 14999, 1.0) == 20 + 11
		&& unkillable_damage(orc, 15000, 1.0) == 20 + 2 * 11 && unkillable_damage(scorpion, 30000, 1.0) == 36 + 3 * 7,
		"unkillable: the bound is the most HP plus one most heal a 15 s roll, one more for the roll under way");
	checks.expect(17 < unkillable_damage(orc, 30000, 1.0) && 46 < unkillable_damage(scorpion, 30000, 1.0),
		"unkillable: bot-000132's orc (17 damage in 30 s) and bot-000170's scorpion (46) were slow fights, not findings");
	npc_info rabbit;
	rabbit.hp_min = 8;
	rabbit.hp_max = 20;
	checks.expect(31 < unkillable_damage(rabbit, 111000, 1.0), "unkillable: bot-000180's bare-handed rabbit (31 damage in 111 s) was a slow fight");
	checks.expect(150 >= unkillable_damage(dummy, 50000, 1.0) && 60 < unkillable_damage(dummy, 50000, 1.0),
		"unkillable: a dummy that took 150 damage in 50 s outlived what it could (60 HP, 4 heals of 9 at most) and is reported");
	checks.expect(unkillable_damage(orc, 30000, 0.0) == 0 && unkillable_damage(orc, 30000, 2.0) == 2 * (20 + 3 * 11)
		&& unkillable_damage(orc, -5, 1.0) == 20 + 11, "unkillable: share 0 reports every overrun, the share scales the bound, a clock "
		"behind the pick counts one roll");
	// The old check's rabbit (7 landed casts, 0 damage) still reports: a monster that takes no damage is the other unkillable
	overrun_fight slow_orc;
	slow_orc.by_spell = true;
	slow_orc.swings = 7;
	slow_orc.casts = 7;
	slow_orc.landed = 5;
	slow_orc.damage = 17;
	const int orc_needed = unkillable_damage(orc, 30000, 1.0);
	checks.expect(unkillable_finding(spell, orc_needed, 5) && !unkillable_finding(spell, orc_needed, 0) && !unkillable_finding(spell, orc_needed, 8),
		"unkillable: 7 landed casts that did no damage report (5 or more needed); off at 0, or short of the count");
	checks.expect(!unkillable_finding(slow_orc, orc_needed, 5) && unkillable_finding(slow_orc, 17, 5),
		"unkillable: bot-000132's orc (5 landed, 17 damage) is no finding, unless that damage met the bound");
	checks.expect(unkillable_finding(bare, 1000, 5) == false && unkillable_finding(bare_later, 12, 0),
		"unkillable: bare hands that do some damage are short of the bound; the bound alone decides with the zero rule off");
}

static void check_bad_fights(check_list& checks, const game_data& data)
{
	// HH-0763: a rabbit (8..20 HP) heals a roll of 1..11 each 15 s, 0.4 HP/s at the mean; a scorpion (31..36) 1..7, 0.27 HP/s
	npc_info rabbit;
	rabbit.hp_min = 8;
	rabbit.hp_max = 20;
	npc_info scorpion;
	scorpion.hp_min = 31;
	scorpion.hp_max = 36;
	checks.expect(std::abs(npc_regen_per_second(rabbit) - 0.4) < 1e-9 && std::abs(npc_regen_per_second(scorpion) - 4.0 / 15.0) < 1e-9,
		"regen: the mean roll of unkillable_damage's dice over the 15 s interval");
	// The side run's bare-handed fights: about 0.3 damage/s against about 0.4 HP/s cannot be won; 1.5 times the regen is the bar
	checks.expect(!outpaces_regen(0.3, rabbit, 1.5) && !outpaces_regen(0.59, rabbit, 1.5) && outpaces_regen(0.65, rabbit, 1.5)
		&& outpaces_regen(0.0, rabbit, 0.0) && outpaces_regen(0.3, scorpion, 1.0),
		"regen: 0.3 and 0.59 damage/s do not outpace a rabbit at 1.5x (0.6 HP/s), 0.65 does; margin 0 is off; 0.3 beats a scorpion's 0.27 at 1x");
	// The leave: not in a defence, not boxed in, not while it hits the bot (HH-0701: fought to the end)
	checks.expect(outpaced_leave_allowed(false, true, false) && !outpaced_leave_allowed(false, true, true) && !outpaced_leave_allowed(true, true, false)
		&& !outpaced_leave_allowed(false, false, false),
		"regen: an outpaced fight is left only off a defence, with a free side, and with the target not hitting the bot");
	fighter slow;
	slow.damage_per_swing = 1.0;
	slow.swing_ms = 2000;
	checks.expect(std::abs(fighter_damage_per_second(slow) - 0.3) < 1e-9, "regen: a fighter's damage a second is its swing at the prior hit chance over its swing time");
	// The fight under way: measured only after the check time and twice the expected time, then against the regen
	checks.expect(!fight_outpaced(3, 9999, 2.0, rabbit, 1.5, 10) && fight_outpaced(3, 10000, 2.0, rabbit, 1.5, 10)
		&& !fight_outpaced(7, 10000, 2.0, rabbit, 1.5, 10) && !fight_outpaced(3, 15000, 8.0, rabbit, 1.5, 10)
		&& fight_outpaced(3, 16000, 8.0, rabbit, 1.5, 10) && !fight_outpaced(0, 60000, 2.0, rabbit, 0.0, 10)
		&& !fight_outpaced(0, 60000, 2.0, rabbit, 1.5, 10) && !fight_outpaced(-4, 10000, 2.0, rabbit, 1.5, 10) && !fight_outpaced(3, 0, 0.0, rabbit, 1.5, 1),
		"regen: 3 damage in 10 s is outpaced by a rabbit (0.6 HP/s bar), 7 is not; an 8 s estimate waits 16 s; margin 0 never leaves; no "
		"damage (or a restarted count) is the zero-damage rules', not this one; no fighting time is no verdict");
	// bot-000180's bare-handed rabbit: 31 damage in 111 s (0.28/s) would have been left at the first check
	checks.expect(fight_outpaced(3, 10000, 4.0, rabbit, 1.5, 10) && fight_outpaced(31, 111000, 4.0, rabbit, 1.5, 10),
		"regen: bot-000180's bare-handed rabbit (31 damage in 111 s) is outpaced");
	// The pick: prey its hands hurt slower than 1.5x its regen is refused; the gate is off at 0
	if (const npc_info* rabbit_row = data.npc(1))
	{
		fighter weak{1, 300, 300, 1.0, 2000, 0.5};
		weak.min_damage_over_regen = 1.5;
		fighter armed = weak;
		armed.damage_per_swing = 3.0;
		armed.swing_ms = 624;
		fighter ungated = weak;
		ungated.min_damage_over_regen = 0.0;
		const target_score refused = score_target(*rabbit_row, nullptr, weak, 3);
		checks.expect(!refused.eligible && refused.why_not == "slower than its regen" && score_target(*rabbit_row, nullptr, armed, 3).eligible
			&& score_target(*rabbit_row, nullptr, ungated, 3).eligible,
			"regen: a rabbit is no prey for hands at 0.3 damage/s, is for a dagger, and the gate at 0 takes it", std::string(refused.why_not));
	}
	else checks.expect(false, "regen: the rabbit row (1) is in the data");
	// Casting into cut-offs: only with the steps back spent and that many cut off in a row; 0 never
	checks.expect(casting_cut_off(4, 4, 2, 2) && casting_cut_off(5, 4, 3, 2) && !casting_cut_off(3, 4, 5, 2) && !casting_cut_off(4, 4, 1, 2)
		&& !casting_cut_off(4, 4, 9, 0) && casting_cut_off(0, 0, 2, 2),
		"cut off: with 4 of 4 steps back spent, 2 cut off in a row stop the casts; not before the steps are spent, not after 1, never at 0; "
		"a step-back budget of 0 is spent from the start");
	checks.expect(!attacker_overrides(give_up::outpaced) && leave_entry_hold(false, attacker_overrides(give_up::outpaced), true) == leave_hold::hard,
		"give-up: a target its regen outpaces is not undone by the monster hitting the bot");
	// arm_of: the arm of an item in the bag, equipped or not, as weapon_of reads the equipped one
	bot_character character = level_one(data);
	character.bag[0] = item_slot{.item_id = 1, .count = 1};   // dagger, not equipped
	const weapon_arm bagged = arm_of(data, character, 1);
	const weapon_arm hands = weapon_of(data, character);
	checks.expect(bagged.item_id == 1 && bagged.damage == 3.0 && bagged.swing_ms == 624 && hands.item_id == 0 && arm_of(data, character, 0).damage == hands.damage,
		"arm_of: a dagger in the bag reads as the equipped one would (3.0 a swing, 624 ms); item 0 is the fists");
	// The real fists arm at the prior hit chance (0.6) clears a rabbit's 0.6 HP/s bar, though bare hands measured about 0.3 damage/s: the
	// pick gate and the weapon switch pass them, and only the measured fight (fight_outpaced) leaves such a fight, and only while the
	// target does not hit the bot. A known limit
	fighter fists;
	fists.damage_per_swing = hands.damage;
	fists.swing_ms = hands.swing_ms;
	const double fists_rate = fighter_damage_per_second(fists);
	checks.expect(fists_rate > 0.3 && outpaces_regen(fists_rate, rabbit, 1.5),
		"regen: the prior reads a level-1 bot's fists above the rabbit's bar; the measured rate is what leaves", std::format("{:.2f} damage/s, "
		"{} ms x {:.1f}", fists_rate, hands.swing_ms, hands.damage));
}

static void check_give_ups(check_list& checks)
{
	// HH-0664 review 3: an attacker undid the dry-swing give-up on every hit, and fight_overrun restarted with each pick
	checks.expect(attacker_overrides(give_up::lost) && attacker_overrides(give_up::retreat) && attacker_overrides(give_up::ending),
		"give-up: one left for place or HP is fought again when it hits the bot");
	checks.expect(!attacker_overrides(give_up::dry_swings) && !attacker_overrides(give_up::too_fast) &&
		!attacker_overrides(give_up::overrun) && !attacker_overrides(give_up::courtesy), "give-up: dry swings, timing, overrun and courtesy hold");
	// A target left for no cast tile outside a no-attack area holds hard even while it hits the bot (HH-0760)
	checks.expect(!attacker_overrides(give_up::no_cast_tile), "give-up: no cast tile is not undone by the monster hitting the bot");
	checks.expect(leave_entry_hold(false, attacker_overrides(give_up::no_cast_tile), false) == leave_hold::hard
		&& leave_entry_hold(false, attacker_overrides(give_up::no_cast_tile), true) == leave_hold::hard,
		"give-up: a target left for no cast tile stays out of the pick for its whole ignore window, hitting or not");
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

static const npc_info* weakest_prey(const game_data& data);

static void check_escape_threat(check_list& checks, const game_data& data)
{
	// HH-0693 replay: bot-000008 on elvine (147,127), shot from 3 tiles by a YW-Aresden (config 93: no exp, attack range 3), read threat 0
	// and fled 0 legs
	const npc_info* war_unit = data.npc(93);
	const npc_info* monster = weakest_prey(data);
	if (!war_unit || !monster)
	{
		checks.expect(false, "escape threat: npc config 93 and a prey kind are in the data");
		return;
	}
	constexpr bot_time memory = 3000;
	const tile_pos self{147, 127};

	// On the wire: an NPC's attack entry names its target tile relative to itself (entity_stream.cpp make_entry); the ranged swing of
	// try_ranged_attack shows the target's tile, so a shot from 3 tiles names the bot's own tile
	const auto entry = [](hb::net::entity_op::type op, std::uint16_t id, tile_pos at, int dx, int dy)
	{
		hb::net::entity_entry e;
		e.op = op;
		e.kind = hb::shared::entity_kind::creature;
		e.object_id = id;
		e.pos = {static_cast<std::int16_t>(at.x), static_cast<std::int16_t>(at.y)};
		e.attack.target_dx = static_cast<std::int8_t>(dx);
		e.attack.target_dy = static_cast<std::int8_t>(dy);
		return e;
	};
	const auto frame = [](const std::vector<hb::net::entity_entry>& entries)
	{
		std::vector<char> message;
		hb::net::PacketHeader header{};
		header.msg_id = hb::shared::net::MsgId::EntityUpdates;
		header.msg_type = static_cast<std::uint16_t>(entries.size());
		append(message, header);
		for (const auto& e : entries)
		{
			hb::net::entity_entry_bytes bytes{};
			const std::size_t used = hb::net::encode_entity_entry(e, bytes);
			message.insert(message.end(), bytes.begin(), bytes.begin() + used);
		}
		return message;
	};
	constexpr std::uint16_t own_id = 7;
	constexpr std::uint16_t shooter_id = 10005;
	constexpr std::uint16_t other_id = 10006;
	world_view view;
	view.reset(own_id, self);
	const auto wire = frame({entry(hb::net::entity_op::stop, shooter_id, {150, 127}, 0, 0), entry(hb::net::entity_op::stop, other_id, {148, 131}, 0, 0),
		entry(hb::net::entity_op::attack, shooter_id, {150, 127}, -3, 0), entry(hb::net::entity_op::attack, other_id, {148, 131}, 0, 1)});
	view.apply_entity_updates(wire.data(), wire.size());
	const seen_entity* shot_from_range = view.find(shooter_id);
	const seen_entity* swung_elsewhere = view.find(other_id);
	checks.expect(shot_from_range && shot_from_range->hit_me_ms && swung_elsewhere && swung_elsewhere->swung_ms && !swung_elsewhere->hit_me_ms,
		"escape threat: an attack entry from 3 tiles at its own tile stamps the NPC as hitting it; a swing at another tile does not");

	// HH-0694: npc_hits_me is the test logout_task::answers_hit applies (with its max_hit_answers cap, not driven here: the task needs a
	// live session), within the memory only
	if (shot_from_range && shot_from_range->hit_me_ms)
	{
		const bot_time stamp = *shot_from_range->hit_me_ms;
		checks.expect(npc_hits_me(view, self, stamp + 1000, memory) && !npc_hits_me(view, self, stamp + memory + 1, memory),
			"logout hit (npc_hits_me): a hit from 3 tiles counts within the memory; an old one does not");
		world_view quiet;
		quiet.reset(own_id, self);
		const auto idle = frame({entry(hb::net::entity_op::stop, shooter_id, {150, 127}, 0, 0)});
		quiet.apply_entity_updates(idle.data(), idle.size());
		checks.expect(!npc_hits_me(quiet, self, stamp + 1000, memory), "logout hit (npc_hits_me): an NPC in view that never hit it is no hit");
	}

	seen_entity shooter;
	shooter.tile = {150, 127};
	shooter.hit_me_ms = 10000;
	checks.expect(!is_prey(*war_unit) && hit_me_lately(shooter, 12000, memory) && !hit_me_lately(shooter, 13001, memory),
		"escape threat: a swing at its tile from 3 tiles marks the NPC for escape.attacker_memory_ms, then lapses");
	const threat_source shot = threat_source_of(shooter, *war_unit, 12000, memory);
	checks.expect(threat_of({shot}, self) == war_unit->max_damage, "escape threat: a war unit (no prey) that hit it from 3 tiles counts its best hit",
		std::format("threat {}", threat_of({shot}, self)));
	checks.expect(threat_of({threat_source_of(shooter, *war_unit, 20000, memory)}, self) == 0,
		"escape threat: the same unit, its hit forgotten, counts nothing (a guard that never swings at it is no threat)");
	const threat_source beside{{148, 127}, monster->max_damage, true, false};
	const threat_source away{{150, 127}, monster->max_damage, true, false};
	checks.expect(threat_of({beside, away, shot}, self) == monster->max_damage + war_unit->max_damage,
		"escape threat: a monster next to it counts without a swing, one 3 tiles off does not");
	checks.expect(threat_share(shot, self) == war_unit->max_damage && threat_share(away, self) == 0,
		"escape threat: a target's own share comes off the threat only when it is counted in it");

	// The flight always has something to run from while hits come, so a leg can start and it never stands
	const tile_pos monster_tile{149, 128};
	checks.expect(flee_from(self, shooter.tile, monster_tile, true) == std::optional<tile_pos>(shooter.tile),
		"escape flight: it runs from the attacker first, wherever it stands");
	checks.expect(flee_from(self, std::nullopt, monster_tile, true) == std::optional<tile_pos>(monster_tile),
		"escape flight: no attacker seen, from the nearest monster");
	checks.expect(flee_from(self, std::nullopt, std::nullopt, true) == std::optional<tile_pos>(self),
		"escape flight: hit by something unseen with nothing near, any way off (from its own tile)");
	checks.expect(!flee_from(self, std::nullopt, std::nullopt, false), "escape flight: not hit and nothing near, no leg is needed");
	const auto anywhere = [](tile_pos) { return true; };
	const auto any_way = walk_away_tiles(self, self, survival_task::flee_distance, survival_task::flee_distance + 3, anywhere);
	checks.expect(!any_way.empty(), "escape flight: from its own tile in the open there is a full leg to walk",
		std::format("{} tiles", any_way.size()));
	checks.expect(runs_again(true, false) && !runs_again(false, false) && !runs_again(true, true),
		"escape recall wait: a hit while it waits out the recall lock starts another leg; untouched it waits; never over a running defence");

	// HH-0704: the rest after an escape never walks back toward what it ran from (live: fled (236,326) to (226,316), then a settle leg
	// to (232,326) walked onto a stone golem)
	const tile_pos fled_to{226, 316};
	const tile_pos escape_start{236, 326};
	const tile_pos golem{235, 325};
	checks.expect(escape_threat(golem, escape_start) == std::optional<tile_pos>(golem) && escape_threat(std::nullopt, escape_start)
		== std::optional<tile_pos>(escape_start) && !escape_threat(std::nullopt, std::nullopt),
		"escape rest: it keeps its distance from the attacker it fled, else the escape's start; a plain rest from nothing");
	checks.expect(!keeps_distance(fled_to, {232, 326}, escape_start) && keeps_distance(fled_to, {220, 310}, escape_start)
		&& keeps_distance(fled_to, {232, 326}, std::nullopt), "escape rest: the live run's leg back toward the escape's start is refused");
	const tile_pos monster_near{229, 313};
	checks.expect(settle_away_from(std::nullopt, fled_to) == fled_to && settle_away_from(monster_near, fled_to) == monster_near,
		"escape rest: a settle leg measures from the nearest monster, else its own tile (never the threat: it could end 2 steps off)");
	// As settle walks it (survival_task::walk_away: rest_clearance + 2, looking flee_slack 3 past it), out of a zone with no monster in sight
	const int settle_min = survival_task::rest_clearance + 2;
	const tile_pos zone_from = settle_away_from(std::nullopt, fled_to);
	const auto keeps = [&](tile_pos tile) { return keeps_distance(fled_to, tile, golem); };
	const auto legs = walk_away_tiles(fled_to, zone_from, settle_min, settle_min + 3, keeps);
	const bool all_keep = !legs.empty() && std::all_of(legs.begin(), legs.end(), [&](tile_pos tile)
	{
		return chebyshev(tile, golem) >= chebyshev(fled_to, golem) && chebyshev(tile, fled_to) >= settle_min;
	});
	checks.expect(all_keep, "escape rest: every settle leg out of a zone is a full leg and keeps its distance from the attacker",
		std::format("{} tiles", legs.size()));
	// A walled pocket (5 steps round it) with the attacker 3 tiles off: no full leg, so the search relaxes, and still keeps its distance
	const tile_pos close_attacker{229, 319};
	const auto pocket = [&](tile_pos tile) { return keeps_distance(fled_to, tile, close_attacker) && chebyshev(tile, fled_to) <= 5; };
	const auto relaxed = walk_away_tiles(fled_to, zone_from, settle_min, settle_min + 3, pocket);
	const bool relaxed_keep = !relaxed.empty() && std::all_of(relaxed.begin(), relaxed.end(), [&](tile_pos tile)
	{
		return chebyshev(tile, fled_to) < settle_min && chebyshev(tile, close_attacker) >= chebyshev(fled_to, close_attacker);
	});
	checks.expect(relaxed_keep, "escape rest: a relaxed settle leg (shorter than a full one) keeps its distance from an attacker 3 tiles off",
		std::format("{} tiles", relaxed.size()));
	// Walls all round but a corridor toward the attacker (only tiles south-east of it are walkable)
	const auto corridor = [&](tile_pos tile) { return keeps(tile) && tile.x > fled_to.x && tile.y > fled_to.y; };
	checks.expect(walk_away_tiles(fled_to, zone_from, settle_min, settle_min + 3, corridor).empty(),
		"escape rest: with only tiles toward the attacker open no leg is found");
}

static void check_escape_legs(check_list& checks, const game_data& data)
{
	// HH-0712 replay: bot-000011 escaped a troll from 2ndmiddle (126,108); leg 1 ran to (137,107), leg 2 to (125,117), 11 then 9 tiles from
	// the start, into a helhound's spells, and it died
	const tile_pos start{126, 108};
	const tile_pos leg1_end{137, 107};
	const tile_pos leg2_live{125, 117};
	const leg_bounds first = flight_leg_bounds(0, start, start);
	checks.expect(!first.any() && first.keeps(start, {115, 108}), "escape legs: the first flight leg runs any way off");
	const leg_bounds unknown = flight_leg_bounds(1, escape_threat(std::nullopt, start), start);
	const tile_pos troll_chasing{136, 107};
	const leg_bounds chased = flight_leg_bounds(1, escape_threat(troll_chasing, start), start);
	checks.expect(!unknown.keeps(leg1_end, leg2_live) && !chased.keeps(leg1_end, leg2_live) && keeps_distance(leg1_end, leg2_live, troll_chasing),
		"escape legs: the live leg 2 back toward the escape's start is refused, the attacker unknown or chasing next to it (the attacker alone "
		"would pass it)", std::format("{} -> {} tiles from the start", chebyshev(leg1_end, start), chebyshev(leg2_live, start)));
	// As flee_leg searches (flee_distance, looking flee_slack 3 past it) away from the chasing troll: every tile keeps both distances
	const int leg = survival_task::flee_distance;
	const auto open_ground = [](tile_pos) { return true; };
	const auto unbounded = walk_away_tiles(leg1_end, troll_chasing, leg, leg + 3, open_ground);
	const auto legs = walk_away_tiles(leg1_end, troll_chasing, leg, leg + 3, [&](tile_pos tile) { return chased.keeps(leg1_end, tile); });
	const auto has = [](const std::vector<tile_pos>& tiles, tile_pos tile) { return std::find(tiles.begin(), tiles.end(), tile) != tiles.end(); };
	checks.expect(has(unbounded, leg2_live) && !has(legs, leg2_live) && !legs.empty() && legs.size() < unbounded.size(),
		"escape legs: the search away from the chasing troll offers the live leg 2 tile unbounded, the bounded search drops it and still "
		"finds legs", std::format("{} of {} tiles", legs.size(), unbounded.size()));
	// Only a corridor back west toward the start open (a dead end): no leg, so the escape answers what hits it instead (the defence)
	const auto dead_end = walk_away_tiles(leg1_end, troll_chasing, leg, leg + 3, [&](tile_pos tile)
	{
		return chased.keeps(leg1_end, tile) && tile.x < leg1_end.x && std::abs(tile.y - leg1_end.y) <= 3;
	});
	checks.expect(dead_end.empty(), "escape legs: with only tiles back toward the escape's start open no later leg is found");
	const leg_bounds settle{start, std::nullopt};
	checks.expect(settle.keeps(leg1_end, {147, 107}) && !settle.keeps(leg1_end, leg2_live), "escape legs: a settle leg keeps HH-0704's bound");

	// HH-0712 replay: bot-000004, a level 30 mage (136 HP) resting on middleland (243,120), refused an orc next to it for standing in a
	// danger zone, asked an escape that found no tile and stood under 12 hits
	checks.expect(danger_zone_refuses(true, false, false) && danger_zone_refuses(true, false, true) && danger_zone_refuses(true, true, false)
		&& !danger_zone_refuses(true, true, true) && !danger_zone_refuses(false, false, false), "escape legs: a danger zone passes over prey "
		"in it and a hitter further off (the approach keeps out of the zone), but not a hitter next to the bot");
	// No leg to take: above the too-hurt line the defence answers (no break-out); below it the break-out fights; legs spent as HH-0697
	checks.expect(!breaks_out(true, false, false, true, false) && breaks_out(true, false, false, true, true) && breaks_out(true, false, true, false, false)
		&& !breaks_out(true, true, false, true, true) && !breaks_out(false, false, true, true, true) && !breaks_out(true, false, false, false, true),
		"escape legs: with no leg to take a bot too hurt for a defence breaks out, one above the line is left to the defence; never over a "
		"running defence or unhit");
	const std::vector<danger_zone> zones = danger_zones(data, {"middleland"}, 30, 136);
	const tile_pos rested{243, 120};
	const bool deep = in_danger(zones, "middleland", rested);
	const auto out = walk_away_tiles(rested, rested, 10, 13, [&](tile_pos tile) { return !in_danger(zones, "middleland", tile); });
	checks.expect(deep && out.empty(), "escape legs: the live rest tile lies in a middleland danger zone with no tile 10-13 steps off outside every "
		"zone (\"nowhere to walk away to\")", std::format("{} zones on middleland, in one: {}, tiles out: {}", zones.size(), deep, out.size()));
	const npc_info* orc = nullptr;
	for (const auto& [id, info] : data.npcs())
	{
		if (info.name == "orc") orc = &info;
	}
	const bool orc_zoned = in_danger(zones, "middleland", {244, 120});
	checks.expect(orc && !is_dangerous(*orc, 30, 136) && orc_zoned && danger_zone_refuses(orc_zoned, false, true)
		&& !danger_zone_refuses(orc_zoned, true, true), "escape legs: the orc next to it stands in the zone and is no danger kind for a level "
		"30 mage; the scan passed it over before and now judges it as a hitter",
		orc ? std::format("orc max damage {}", orc->max_damage) : std::string("no orc in the data"));

	// HH-0712 part 2 replay: bot-000004, a level 36 mage (157 HP, 190 MP) on middleland (89,66), judged the ogre hitting it too risky,
	// then in a danger zone (read 3 tiles off), then itself too hurt; no flight leg, and it stood 15 s under 12 hits, casting nothing
	const std::vector<danger_zone> zones36 = danger_zones(data, {"middleland"}, 36, 157);
	const tile_pos stood{89, 66};
	const auto zone_free = walk_away_tiles(stood, stood, leg, leg + 3, [&](tile_pos tile) { return !in_danger(zones36, "middleland", tile); });
	checks.expect(in_danger(zones36, "middleland", stood) && zone_free.empty(), "escape legs: the live tile lies in a middleland danger zone "
		"with no flight tile outside every zone (walk_away's first passes find none there)",
		std::format("in a zone: {}, tiles out: {}", in_danger(zones36, "middleland", stood), zone_free.size()));
	// The scan's verdict on that ogre, from the real npc row: too risky for the mage at 119/157 HP, standing in the zone 3 tiles off
	const npc_info* ogre = nullptr;
	for (const auto& [id, info] : data.npcs())
	{
		if (info.name == "ogre") ogre = &info;
	}
	fighter mage;
	mage.level = 36;
	mage.hp = 119;
	mage.max_hp = 157;
	mage.damage_per_swing = 4.0;
	mage.swing_ms = 900;
	const target_score judged = ogre ? score_target(*ogre, nullptr, mage, 3) : target_score{};
	const bool ogre_zoned = in_danger(zones36, "middleland", stood);
	// No leg, hit lately, the escape's time not up: the defence is cornered and takes the ogre past both refusals
	const bool cornered = escape_cornered(true, true, false);
	const bool taken = cornered_takes(cornered, true);
	checks.expect(ogre && !judged.eligible && cornered && scan_takes(judged.eligible, false, taken) && !scan_zone_refuses(taken, ogre_zoned, true, false),
		"escape legs: with no leg and hit lately the defence is cornered and takes the live ogre past the scan's too-risky and danger-zone "
		"refusals", std::format("ogre judged: {} (risk {:.2f})", judged.why_not, judged.risk));
	// With a leg (or unhit, or the escape's time up) the defence is an ordinary one and refuses the ogre as before
	const bool with_leg = escape_cornered(false, true, false);
	const bool unhit = escape_cornered(true, false, false);
	const bool time_up = escape_cornered(true, true, true);
	checks.expect(!with_leg && !unhit && !time_up && !scan_takes(judged.eligible, false, cornered_takes(with_leg, true))
		&& scan_zone_refuses(cornered_takes(with_leg, true), ogre_zoned, true, false) && !cornered_takes(cornered, false),
		"escape legs: with a leg, unhit or past the escape's time the defence is not cornered and refuses the ogre as before; a cornered one "
		"never takes a monster that does not hit it");
}

static void check_leg_shun(check_list& checks)
{
	// HH-0738: in 26 of 53 escapes that died after 5 s (2026-12-08, 14:30-16:26) a caster more than 14 tiles from the escape's start hit it
	const tile_pos from{100, 100};
	const tile_pos east{110, 100};
	checks.expect(leg_clear(from, east, {}) && !leg_clear(from, east, {{{105, 103}, 3}}) && leg_clear(from, east, {{{105, 104}, 3}}),
		"leg shun: a leg whose straight line passes within a monster's radius is refused, one a tile further off passes, none to shun passes");
	checks.expect(!leg_clear(from, east, {{{114, 100}, 4}}) && leg_clear(from, east, {{{115, 100}, 4}}) && !leg_clear(from, {108, 108}, {{{104, 105}, 2}}),
		"leg shun: the leg's end inside a radius is refused, just outside passes; a diagonal line is followed step by step");

	// The pass order (review must-fix): in a crowd only short legs keep clear of the shunned; the shun pass never lowers the distance, so
	// it is left out and the full-distance search (walk_away_tiles) comes first; with a clear full leg the shun pass comes first
	const tile_pos attacker{100, 101};
	const int leg = survival_task::flee_distance;
	const auto open_ground = [](tile_pos) { return true; };
	const std::vector<leg_shun> crowd{{{100, 112}, 7}, {{100, 88}, 7}, {{112, 100}, 7}, {{88, 100}, 7}, {{109, 109}, 7}, {{91, 91}, 7},
		{{109, 91}, 7}, {{91, 109}, 7}};
	const auto crowded = flight_leg_passes(from, attacker, leg, leg + 3, open_ground, crowd);
	const auto at_full = [&](const std::vector<tile_pos>& tiles)
	{
		return std::all_of(tiles.begin(), tiles.end(), [&](tile_pos tile) { return chebyshev(attacker, tile) >= leg; });
	};
	checks.expect(crowded.size() == 1 && at_full(crowded[0]), "leg shun: in a crowd with no clear full leg the shun pass is left out and "
		"the search's full legs come first, never a short clear one", std::format("{} passes, {} tiles", crowded.size(),
		crowded.empty() ? 0 : crowded[0].size()));
	const std::vector<leg_shun> one_side{{{90, 112}, 4}};
	const auto sided = flight_leg_passes(from, attacker, leg, leg + 3, open_ground, one_side);
	const bool shun_first = sided.size() == 2 && at_full(sided[0]) && std::all_of(sided[0].begin(), sided[0].end(),
		[&](tile_pos tile) { return leg_clear(from, tile, one_side); }) && sided[0].size() < sided[1].size();
	checks.expect(shun_first && flight_leg_passes(from, attacker, leg, leg + 3, open_ground, {}).size() == 1, "leg shun: with a clear full leg "
		"the shun pass (all full length, all clear) comes before the plain search; with nothing shunned only the plain search runs");
	int asked = 0;
	flight_leg_passes(from, attacker, leg, leg + 3, [&](tile_pos) { ++asked; return false; }, one_side);
	checks.expect(asked <= (2 * (leg + 3) + 1) * (2 * (leg + 3) + 1), "leg shun: each tile's usability is asked once across the passes",
		std::format("{} asks", asked));
}

static void check_hazards(check_list& checks, const game_data& data, const bot_config& config, map_cache& maps)
{
	// HH-0695: who would attack the bot on sight (entity_manager.cpp target_search), from the real npc_configs rows
	const npc_info* yw_aresden = data.npc(93);
	const npc_info* yw_elvine = data.npc(94);
	const npc_info* guard_elvine = data.npc(60);
	const npc_info* guard_neutral = data.npc(61);
	const npc_info* gate = data.npc(51);
	const npc_info* monster = weakest_prey(data);
	if (!yw_aresden || !yw_elvine || !guard_elvine || !guard_neutral || !gate || !monster)
	{
		checks.expect(false, "hazard: npc configs 93, 94, 60, 61, 51 and a prey kind are in the data");
		return;
	}
	constexpr int aresden = 1;
	constexpr int elvine = 2;
	constexpr int traveller = 0;
	checks.expect(side_number("aresden") == aresden && side_number("elvine") == elvine && side_number("none") == traveller,
		"hazard: sides number as the server's (aresden 1, elvine 2, a traveller 0)");
	checks.expect(hostile_unit(*yw_aresden, elvine, false) && !hostile_unit(*yw_aresden, aresden, false) && !hostile_unit(*yw_elvine, elvine, false)
		&& hostile_unit(*guard_elvine, aresden, false), "hazard: a war unit or guard of the other town is hostile; one of its own is not");
	checks.expect(!hostile_unit(*yw_aresden, traveller, false) && hostile_unit(*yw_aresden, traveller, true) && hostile_unit(*yw_aresden, aresden, true),
		"hazard: a traveller is safe unless a criminal; a criminal citizen is a target of its own town's units too");
	checks.expect(!hostile_unit(*guard_neutral, elvine, false) && !hostile_unit(*guard_neutral, elvine, true) && hostile_unit(*guard_neutral, traveller, true),
		"hazard: a neutral guard (side 0) never targets a citizen, only a criminal traveller");
	checks.expect(!hostile_unit(*monster, elvine, true) && !hostile_unit(*gate, aresden, false), "hazard: a monster (prey) and a gate (no damage) are no hazard");

	// The zone: the notice range (7 for a war unit, 8 for a guard) and the margin, or the attack range alone
	const hazard_settings rules;
	const int war_reach = hazard_reach(*yw_aresden, rules.margin_tiles, rules.keep_out_of_notice);
	checks.expect(yw_aresden->target_search_range == 7 && yw_aresden->attack_range == 3 && war_reach == 7 + rules.margin_tiles
		&& hazard_reach(*yw_aresden, 1, false) == 4 && hazard_reach(*guard_elvine, 0, true) == 8,
		"hazard: a zone runs to the unit's notice range plus the margin (its attack range alone without keep_out_of_notice)",
		std::format("war unit {} tiles", war_reach));

	// HH-0695 replay: the YW-Aresden at (150,127) on elvine, the Elvine bot at (147,127), shot from 3 tiles
	const tile_pos unit{150, 127};
	const tile_pos self{147, 127};
	const std::vector<hazard_zone> zones{{10005, 93, unit, war_reach, false}};
	const tile_pos outside{unit.x + war_reach + 1, unit.y};
	checks.expect(in_hazard(zones, self) && in_hazard(zones, {151, 128}, 1) && !in_hazard(zones, outside) && in_hazard(zones, outside, 1),
		"hazard replay: the bot 3 tiles off stands in the zone; a prey next to the unit is in it; the first tile past the edge is out");
	const hazard_zone* pressing = pressing_hazard(zones, self, rules.closing_buffer_tiles);
	checks.expect(pressing && pressing->id == 10005, "hazard replay: a bot in the zone walks away (it presses)");
	std::vector<hazard_zone> idle{{1, 93, unit, war_reach, false}};
	std::vector<hazard_zone> walking = idle;
	walking[0].closing = true;
	const tile_pos near_edge{unit.x + war_reach + rules.closing_buffer_tiles, unit.y};
	const tile_pos past_buffer{near_edge.x + 1, unit.y};
	checks.expect(!pressing_hazard(idle, near_edge, rules.closing_buffer_tiles) && pressing_hazard(walking, near_edge, rules.closing_buffer_tiles)
		&& !pressing_hazard(walking, past_buffer, rules.closing_buffer_tiles),
		"hazard closing: a unit walking at it presses from closing_buffer_tiles outside its zone; an idle one only once it is inside");
	const std::vector<hazard_zone> two{{1, 93, {100, 100}, 8, false}, {2, 93, {106, 100}, 3, false}};
	const hazard_zone* nearest = pressing_hazard(two, {104, 100}, 0);
	checks.expect(nearest && nearest->id == 1, "hazard closing: of two zones it stands in, the one it stands deepest in presses");

	// The walk out ends past the closing band, so a unit still walking at it no longer presses it there (no flight after flight)
	const auto on_spot_flight = plan_hazard_flight(walking, near_edge, rules.flee_slack_tiles, rules.closing_buffer_tiles, true);
	const int flight_end = war_reach + rules.closing_buffer_tiles + 1;
	checks.expect(on_spot_flight && on_spot_flight->min_from == flight_end && on_spot_flight->counts
		&& !plan_hazard_flight(walking, {unit.x + flight_end, unit.y}, rules.flee_slack_tiles, rules.closing_buffer_tiles, true)
		&& !plan_hazard_flight(idle, near_edge, rules.flee_slack_tiles, rules.closing_buffer_tiles, true),
		"hazard flight: the walk out ends past the closing band (radius + closing_buffer + 1), where the closing unit presses no more",
		std::format("ends {} tiles off, zone {}", on_spot_flight ? on_spot_flight->min_from : -1, war_reach));
	// A hunt still travelling to its spot walks out of a closing unit's way too, and that is no break-off from the spot
	const auto travel_flight = plan_hazard_flight(walking, near_edge, rules.flee_slack_tiles, rules.closing_buffer_tiles, false);
	checks.expect(travel_flight && travel_flight->zone.id == 1 && !travel_flight->counts && travel_flight->min_from == flight_end,
		"hazard flight: a travelling hunt (or a defence) walks away from a unit closing on it before it is inside, and it counts no break-off");

	// An errand's or a route's goal in a zone is refused: the doorway tiles inside drop, and with all inside none is left (the walk fails)
	std::vector<tile_pos> doorway{self, {self.x, self.y + 1}, outside};
	std::vector<tile_pos> held_door{self, {self.x, self.y + 1}};
	drop_hazard_goals(doorway, zones);
	drop_hazard_goals(held_door, zones);
	checks.expect(doorway.size() == 1 && doorway.front() == outside && held_door.empty(),
		"hazard goals: a door's tiles inside a zone are dropped; a door the unit holds whole is refused, not walked into and stepped aside from");
	// A step aside refuses a walk's goals only when its way ahead was planned through a zone: a unit closing near a walk whose path and goal
	// lie outside every zone refuses nothing (its distant shop tile or doorway stays open)
	const std::vector<tile_pos> clear_ahead{{near_edge.x + 1, unit.y + 1}, {near_edge.x + 2, unit.y + 2}, {near_edge.x + 3, unit.y + 3}};
	const std::vector<tile_pos> through_ahead{{outside.x, unit.y}, {unit.x + 1, unit.y}, self};
	const tile_pos start_out{near_edge.x + 1, unit.y};
	checks.expect(!refuses_after_step_aside(walking, start_out, clear_ahead, true) && !refuses_after_step_aside(walking, start_out, clear_ahead, false)
		&& !refuses_after_step_aside(walking, start_out, through_ahead, true) && refuses_after_step_aside(walking, start_out, through_ahead, false)
		&& !refuses_after_step_aside(walking, start_out, {}, false),
		"hazard refusal: a unit closing near a walk clear of the zones refuses no goal; only a way planned through a zone (no way round) does");
	// From inside a zone the first steps walk out: a goal reached round the zone once out is not refused; one that goes back in is
	const std::vector<tile_pos> out_then_clear{{unit.x + 2, unit.y}, {outside.x, unit.y}, {outside.x + 1, unit.y + 1}};
	const std::vector<tile_pos> out_then_back{{unit.x + 2, unit.y}, {outside.x, unit.y}, {unit.x + 2, unit.y + 1}};
	checks.expect(!refuses_after_step_aside(walking, self, out_then_clear, false) && refuses_after_step_aside(walking, self, out_then_back, false),
		"hazard refusal: a walk starting inside a zone is not refused for its way out; only for a zone it enters again once out");

	// Only an NPC that searches for targets is a unit: a shopkeeper (side 0, no search range) is none even to a criminal traveller
	// Side-0 monsters that search (rabbit 1, cat 2, unicorn 37) are prey, so the hunt judges them, not the zones
	const npc_info* keeper = data.npc(56);
	const npc_info* rabbit = data.npc(1);
	const npc_info* unicorn = data.npc(37);
	checks.expect(keeper && rabbit && unicorn && keeper->target_search_range == 0 && !hostile_unit(*keeper, traveller, true)
		&& !hostile_unit(*rabbit, traveller, true) && !hostile_unit(*unicorn, traveller, true) && hostile_unit(*guard_neutral, traveller, true),
		"hazard: a shopkeeper or a side-0 monster (rabbit, unicorn) is no hazard to a criminal traveller; the neutral guard still is");

	// Paths: round the zones from outside; the plain way from inside one (its way out) or when every goal is inside
	const std::vector<tile_pos> to_outside{outside};
	const std::vector<tile_pos> to_inside{self};
	const std::vector<tile_pos> to_either{self, {outside.x + 5, outside.y}};
	checks.expect(!shuns_hazards(zones, self, to_outside) && shuns_hazards(zones, outside, to_either) && !shuns_hazards(zones, outside, to_inside)
		&& !shuns_hazards({}, outside, to_inside), "hazard path: a walk plans round the zones only from outside them and towards a goal outside");
	const map_grid* grid = maps.get("elvine");
	checks.expect(grid != nullptr, "hazard path: the elvine map loads");
	if (grid)
	{
		path_finder finder;
		const tile_filter none;
		const tile_filter shun = [&zones](int x, int y) { return in_hazard(zones, {x, y}); };
		const auto walkable_near = [grid](tile_pos at) -> std::optional<tile_pos>
		{
			for (int r = 0; r < 4; ++r)
			{
				for (int dy = -r; dy <= r; ++dy)
				{
					for (int dx = -r; dx <= r; ++dx)
					{
						if (grid->walkable(at.x + dx, at.y + dy)) return tile_pos{at.x + dx, at.y + dy};
					}
				}
			}
			return std::nullopt;
		};
		// A start and a goal on opposite sides of the unit whose plain path crosses the zone
		const int across = war_reach + 4;
		bool tested = false;
		bool round_ok = true;
		std::string detail = "no pair whose plain path crosses the zone";
		for (const tile_pos side : {tile_pos{1, 0}, tile_pos{0, 1}, tile_pos{1, 1}, tile_pos{1, -1}})
		{
			const auto start = walkable_near({unit.x - side.x * across, unit.y - side.y * across});
			const auto goal = walkable_near({unit.x + side.x * across, unit.y + side.y * across});
			if (!start || !goal || in_hazard(zones, *start) || in_hazard(zones, *goal) || !grid->statically_reachable(*start, *goal)) continue;
			const std::array<tile_pos, 1> goals{*goal};
			const auto plain = finder.find(*grid, *start, goals, none);
			if (!plain || std::none_of(plain->begin(), plain->end(), [&zones](tile_pos tile) { return in_hazard(zones, tile); })) continue;
			const auto detour = finder.find(*grid, *start, goals, shun);
			tested = true;
			round_ok = detour && !detour->empty() && detour->back() == *goal
				&& std::none_of(detour->begin(), detour->end(), [&zones](tile_pos tile) { return in_hazard(zones, tile); });
			detail = std::format("({},{}) to ({},{}): plain {} steps, round {} steps", start->x, start->y, goal->x, goal->y, plain->size(),
				detour ? static_cast<int>(detour->size()) : -1);
			break;
		}
		checks.expect(tested && round_ok, "hazard path: on elvine a walk past the war unit goes round its zone, every step outside it", detail);
	}

	// The slip: at intelligence 1 the zone is read whole and nothing is drawn; a new player reads some short, never inside the unit's reach
	const int reach_floor = yw_aresden->attack_range + 1;
	std::mt19937 bright_random(5);
	const std::mt19937 bright_before = bright_random;
	const bool bright_ok = judged_radius(war_reach, reach_floor, wits{1.0, config.brain.intelligence}, bright_random, config.hazard.reach_slip_mild) == war_reach
		&& bright_random == bright_before;
	std::mt19937 newbie_random(9);
	const wits newbie{0.0, config.brain.intelligence};
	int shortest = war_reach;
	int short_reads = 0;
	for (int trial = 0; trial < 400; ++trial)
	{
		const int judged = judged_radius(war_reach, reach_floor, newbie, newbie_random, config.hazard.reach_slip_mild);
		shortest = std::min(shortest, judged);
		short_reads += judged < war_reach ? 1 : 0;
	}
	checks.expect(bright_ok && short_reads > 0 && shortest == reach_floor, "hazard slip: intelligence 1 reads the zone whole and draws nothing; a new "
		"player reads some short, down to the unit's attack range + 1 and never inside its reach",
		std::format("{} of 400 short, shortest {} (floor {})", short_reads, shortest, reach_floor));
}

static void check_hazard_config(check_list& checks, const std::filesystem::path& config_dir)
{
	// d-167 (HH-0695): the hazard keys are written with their defaults on a first run, read when tuned and range-checked
	const std::filesystem::path dir = config_dir / "brain-check-hazard";
	std::error_code ec;
	std::filesystem::remove(dir / "bots.json", ec);
	std::filesystem::create_directories(dir, ec);
	const auto created = load_or_create_config(dir);
	std::string written;
	{
		std::ifstream in(dir / "bots.json", std::ios::binary);
		written.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
	}
	const auto load = [&dir](std::string_view text)
	{
		{
			std::ofstream out(dir / "bots.json", std::ios::binary | std::ios::trunc);
			out << text << '\n';
		}
		return load_or_create_config(dir);
	};
	const auto tuned = load("{\"hazard\": {\"margin_tiles\": 3, \"keep_out_of_notice\": false, \"closing_buffer_tiles\": 5, \"flee_slack_tiles\": 4, "
		"\"step_aside_cooldown_ms\": 20000, \"through_zone_refusal_ms\": 45000, \"max_door_waits\": 12}}");
	const auto bad_waits = load("{\"hazard\": {\"max_door_waits\": 0}}");
	const auto bad_margin = load("{\"hazard\": {\"margin_tiles\": 11}}");
	const auto bad_buffer = load("{\"hazard\": {\"closing_buffer_tiles\": -1}}");
	const auto bad_cooldown = load("{\"hazard\": {\"step_aside_cooldown_ms\": 500}}");
	const auto bad_refusal = load("{\"hazard\": {\"through_zone_refusal_ms\": 999}}");
	const hazard_settings defaults;
	const bool created_ok = created && created->hazard.margin_tiles == defaults.margin_tiles && created->hazard.keep_out_of_notice == defaults.keep_out_of_notice
		&& created->hazard.closing_buffer_tiles == defaults.closing_buffer_tiles && created->hazard.flee_slack_tiles == defaults.flee_slack_tiles
		&& created->hazard.step_aside_cooldown_ms == defaults.step_aside_cooldown_ms && written.find("\"hazard\"") != std::string::npos
		&& written.find("\"keep_out_of_notice\"") != std::string::npos && written.find("\"step_aside_cooldown_ms\"") != std::string::npos
		&& created->hazard.through_zone_refusal_ms == defaults.through_zone_refusal_ms && written.find("\"through_zone_refusal_ms\"") != std::string::npos
		&& created->hazard.max_door_waits == defaults.max_door_waits && written.find("\"max_door_waits\"") != std::string::npos;
	const bool tuned_ok = tuned && tuned->hazard.margin_tiles == 3 && !tuned->hazard.keep_out_of_notice && tuned->hazard.closing_buffer_tiles == 5
		&& tuned->hazard.flee_slack_tiles == 4 && tuned->hazard.step_aside_cooldown_ms == 20000 && tuned->hazard.through_zone_refusal_ms == 45000
		&& tuned->hazard.max_door_waits == 12;
	checks.expect(created_ok && tuned_ok && !bad_margin && !bad_buffer && !bad_cooldown && !bad_refusal && !bad_waits, "hazard config: a first run "
		"writes the hazard keys with their defaults, tuned keys are read; a margin over 10, a negative closing buffer, a step-aside cooldown or a "
		"through-zone refusal under 1000 ms, or 0 door waits fails the load");
	std::filesystem::remove(dir / "bots.json", ec);
	std::filesystem::remove(dir, ec);
}

static void check_escape_config(check_list& checks, const std::filesystem::path& config_dir)
{
	// d-167 (HH-0693): the escape keys are written with their defaults on a first run, read when tuned and range-checked
	const std::filesystem::path dir = config_dir / "brain-check-escape";
	std::error_code ec;
	std::filesystem::remove(dir / "bots.json", ec);
	std::filesystem::create_directories(dir, ec);
	const auto created = load_or_create_config(dir);
	std::string written;
	{
		std::ifstream in(dir / "bots.json", std::ios::binary);
		written.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
	}
	const auto load = [&dir](std::string_view text)
	{
		{
			std::ofstream out(dir / "bots.json", std::ios::binary | std::ios::trunc);
			out << text << '\n';
		}
		return load_or_create_config(dir);
	};
	const auto tuned = load("{\"escape\": {\"attacker_memory_ms\": 5000, \"leg_retry_ms\": 400}}");
	const auto short_memory = load("{\"escape\": {\"attacker_memory_ms\": 100}}");
	const auto long_memory = load("{\"escape\": {\"attacker_memory_ms\": 20000}}");
	const auto bad_retry = load("{\"escape\": {\"leg_retry_ms\": 0}}");
	const escape_settings defaults;
	const bool created_ok = created && created->escape.attacker_memory_ms == defaults.attacker_memory_ms
		&& created->escape.leg_retry_ms == defaults.leg_retry_ms && written.find("\"escape\"") != std::string::npos
		&& written.find("\"attacker_memory_ms\"") != std::string::npos && written.find("\"leg_retry_ms\"") != std::string::npos;
	const bool tuned_ok = tuned && tuned->escape.attacker_memory_ms == 5000 && tuned->escape.leg_retry_ms == 400;
	checks.expect(created_ok && tuned_ok && !short_memory && !long_memory && !bad_retry, "escape config: a first run writes "
		"escape.attacker_memory_ms and leg_retry_ms with their defaults, tuned keys are read; a memory under 500 or over 15000 ms or a retry "
		"of 0 fails the load");
	const auto doors_tuned = load("{\"escape\": {\"door_flight_max_tiles\": 0, \"door_flight_seconds\": 5, \"door_flight_stall_ms\": 3000}}");
	checks.expect(created && created->escape.door_flight_max_tiles == 12 && created->escape.door_flight_seconds == 8
		&& created->escape.door_flight_stall_ms == 2000 && doors_tuned && doors_tuned->escape.door_flight_max_tiles == 0
		&& doors_tuned->escape.door_flight_seconds == 5 && doors_tuned->escape.door_flight_stall_ms == 3000
		&& !load("{\"escape\": {\"door_flight_max_tiles\": 41}}") && !load("{\"escape\": {\"door_flight_seconds\": 1}}")
		&& !load("{\"escape\": {\"door_flight_stall_ms\": 499}}"),
		"escape config (HH-0773): door_flight_max_tiles defaults to 12, door_flight_seconds to 8 and door_flight_stall_ms to 2000; 0, 5 and "
		"3000 are read; 41 tiles, 1 s or 499 ms fail the load");
	const auto burst_tuned = load("{\"escape\": {\"burst_lookahead_rounds\": 0, \"burst_min_hits\": 5, \"burst_threat_weight\": 0.3}}");
	const auto bad_lookahead = load("{\"escape\": {\"burst_lookahead_rounds\": 6}}");
	const auto bad_share = load("{\"escape\": {\"burst_min_share\": 0}}");
	const bool burst_written = written.find("\"burst_lookahead_rounds\"") != std::string::npos && written.find("\"burst_round_ms\"") != std::string::npos
		&& written.find("\"burst_window_ms\"") != std::string::npos && written.find("\"burst_min_share\"") != std::string::npos
		&& written.find("\"burst_min_hits\"") != std::string::npos && written.find("\"burst_threat_weight\"") != std::string::npos
		&& written.find("\"burst_closing_weight\"") != std::string::npos;
	const bool burst_defaults = created && created->escape.burst_lookahead_rounds == defaults.burst_lookahead_rounds
		&& created->escape.burst_min_share == defaults.burst_min_share && created->escape.burst_min_hits == defaults.burst_min_hits;
	checks.expect(burst_written && burst_defaults && burst_tuned && burst_tuned->escape.burst_lookahead_rounds == 0.0
		&& burst_tuned->escape.burst_min_hits == 5 && burst_tuned->escape.burst_threat_weight == 0.3 && !bad_lookahead && !bad_share,
		"escape config (HH-0702): a first run writes the seven burst keys with their defaults, tuned ones are read (a look-ahead of 0 turns it "
		"off); a look-ahead over 5 or a min share of 0 fails the load");
	const auto radius_tuned = load("{\"escape\": {\"cast_hit_radius_tiles\": 0}}");
	const auto bad_radius = load("{\"escape\": {\"cast_hit_radius_tiles\": 4}}");
	checks.expect(written.find("\"cast_hit_radius_tiles\"") != std::string::npos && created && created->escape.cast_hit_radius_tiles == 1
		&& radius_tuned && radius_tuned->escape.cast_hit_radius_tiles == 0 && !bad_radius, "escape config (HH-0703): a first run writes "
		"cast_hit_radius_tiles 1, a tuned 0 is read, 4 fails the load");
	std::filesystem::remove(dir / "bots.json", ec);
	std::filesystem::remove(dir, ec);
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
	checks.expect(usable_weapon_slot(data, character) < 0, "weapon: a dagger whose skill (short sword) is at 0 is not wielded (HH-0667)");
	character.skill_mastery[7] = 7;   // short sword, as seeded at character creation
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
	// The HH-0655 rule these checks were written for: the bar alone, no light-load carry and no gear upgrades (HH-0734 adds both below)
	loot_settings classic;
	classic.light_load_share = 0.0;
	classic.equip_upgrades = false;
	const auto judged = [&](int item_id, int count, double greed) { return judge_item(data, character, item_id, count, greed, false, {}, classic); };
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

/// <summary>The loot rules of HH-0734 on a level 20 warrior: sell value against the load, gear that beats what it wears, quest items, a
/// full bag, a heavy load, and the memory of a drop it left.</summary>
static void check_loot(check_list& checks, const game_data& data)
{
	constexpr int dagger = 1;
	constexpr int short_sword = 8;
	constexpr int wood_shield = 79;
	constexpr int stone_piece = 868;
	constexpr int barbarian_hammer = 843;
	bot_character warrior = level_one(data);
	warrior.level = 20;
	warrior.stats = stat_block{30, 20, 20, 10, 10, 10};
	warrior.max_load = data.max_load(20, 30);
	const item_info* sword = data.item(short_sword);
	if (!sword || !data.item(dagger) || !data.item(wood_shield) || !data.item(stone_piece) || !data.item(barbarian_hammer))
	{
		checks.expect(false, "loot: the dagger, short sword, wood shield, stone piece and hammer are in the game data");
		return;
	}
	warrior.skill_mastery.fill(30);
	const loot_settings rules;
	const double no_greed = 0.0;
	const auto judged = [&](const bot_character& who, int item_id, const loot_settings& with, bool caster = false)
	{
		return judge_item(data, who, item_id, 1, no_greed, caster, {}, with);
	};

	// Sell value: the short sword sells at 6 gold a stone, under the bar of 20 a greedless bot asks, so only a light load carries it
	const long long limit = static_cast<long long>(warrior.max_load) * hb::shared::balance::weight_units_per_stone;
	loot_settings sale_only = rules;
	sale_only.equip_upgrades = false;   // a bare-handed warrior would put the sword on: this is the sale rule alone
	const item_judgement light = judged(warrior, short_sword, sale_only);
	checks.expect(light.verdict == keep_verdict::keep && light.reason == "light load, sells",
		"loot: a short sword (6 gold a stone) is carried to the shop while the load is light", std::format("{} of {} stones, {}", sword->weight / 1000,
		warrior.max_load, light.reason));
	loot_settings never_light = sale_only;
	never_light.light_load_share = 0.0;
	checks.expect(judged(warrior, short_sword, never_light).reason == "not worth its weight",
		"loot: with no light load the short sword is under the bar and left");
	loot_settings cheap_bar = never_light;
	cheap_bar.sell_bar_per_stone = 5.0;
	checks.expect(judged(warrior, short_sword, cheap_bar).reason == "worth selling", "loot: the bar is a bots.json key (5 gold a stone keeps the sword)");
	loot_settings wide_light = never_light;
	wide_light.light_load_share = 0.9;
	checks.expect(judged(warrior, short_sword, wide_light).verdict == keep_verdict::keep, "loot: the light-load share is a key too");
	loot_settings dear = sale_only;
	dear.min_sale_gold = 1000;
	checks.expect(judged(warrior, short_sword, dear).reason == "not worth its weight", "loot: a light load still wants min_sale_gold from the shop");
	bot_character loaded = warrior;
	loaded.bag[0] = item_slot{.item_id = barbarian_hammer, .count = 1};
	const bool past_light = carried_weight(data, loaded) + sword->weight > static_cast<long long>(rules.light_load_share * static_cast<double>(limit));
	const bool fits = carried_weight(data, loaded) + sword->weight <= limit;
	if (past_light && fits)
	{
		checks.expect(judged(loaded, short_sword, sale_only).reason == "not worth its weight" && judged(warrior, short_sword, sale_only).reason == "light load, sells"
			&& judged(loaded, short_sword, wide_light).reason == "light load, sells",
			"loot: a hammer's load (past 0.5 of the limit, under 0.9) leaves the short sword that a light load carries, until the share is widened");
	}
	else
	{
		checks.expect(false, "loot: a hammer puts the load past light and under the limit", std::format("past light {}, fits {}", past_light, fits));
	}

	// Gear: the short sword beats a dagger, the same dagger beats nothing, the shield fills the bare left hand
	bot_character armed = warrior;
	armed.bag[0] = item_slot{.item_id = dagger, .count = 1, .durability = 300};
	armed.bag[0].equipped = true;
	const double sword_rate = weapon_rate(sword, 30);
	const double dagger_rate = weapon_rate(data.item(dagger), 30);
	checks.expect(std::lround(sword_rate * 100) == 561 && std::lround(dagger_rate * 100) == 481
		&& !is_gear_upgrade(data, armed, *sword, {}, rules, false),
		"loot: at STR 30 the short sword makes 5.61 damage a second against the dagger's 4.81: 1.17 times, under the 1.2 margin",
		std::format("sword {:.2f}, dagger {:.2f}", sword_rate, dagger_rate));
	checks.expect(!is_gear_upgrade(data, armed, *data.item(dagger), {}, rules, false), "loot: the dagger it wields is no upgrade for itself");
	checks.expect(is_gear_upgrade(data, armed, *data.item(wood_shield), {}, rules, false) && !is_gear_upgrade(data, armed, *data.item(wood_shield), {}, rules, true),
		"loot: a wood shield fills a bare left hand, but a caster takes no shield");
	bot_character shielded = armed;
	shielded.bag[1] = item_slot{.item_id = wood_shield, .count = 1, .durability = 300};
	shielded.bag[1].equipped = true;
	checks.expect(!is_gear_upgrade(data, shielded, *data.item(wood_shield), {}, rules, false), "loot: a second wood shield is no upgrade on the one it wears");
	loot_settings off = rules;
	off.equip_upgrades = false;
	checks.expect(!is_gear_upgrade(data, armed, *data.item(wood_shield), {}, off, false), "loot: equip_upgrades off keeps no gear for wearing");
	bot_character two_handed = armed;
	const item_info* big = nullptr;
	for (const auto& [id, info] : data.items())
	{
		if (info.equip_pos == static_cast<int>(hb::shared::item::EquipPos::TwoHand) && info.effect_type == static_cast<int>(hb::shared::item::ItemEffectType::Attack)
			&& info.weapon_class != hb::shared::item::weapon_class::bow && can_wear(info, warrior) && knows_weapon_skill(warrior, info))
		{
			big = &info;
			break;
		}
	}
	if (big)
	{
		two_handed.bag[0] = item_slot{.item_id = big->id, .count = 1, .durability = 300};
		two_handed.bag[0].equipped = true;
		checks.expect(!is_gear_upgrade(data, two_handed, *data.item(wood_shield), {}, rules, false), "loot: no shield goes on under a two-hander",
			std::string(big->name));
	}
	// A piece it carries gets put on: found by gear_upgrade_slot, skipped once the server refused its slot
	bot_character carrying = armed;
	carrying.bag[2] = item_slot{.item_id = wood_shield, .count = 1, .durability = 300};
	checks.expect(gear_upgrade_slot(data, carrying, {}, rules, false) == 2 && gear_upgrade_slot(data, carrying, {2}, rules, false) == -1
		&& gear_upgrade_slot(data, carrying, {}, rules, true) == -1, "loot: a carried shield is put on, unless the server refused its slot or it is a caster");
	// Attributed gear (HH-0764): worth its base times (1 + weight x real effect); exp bonus 2 x 10 = +20% at 0.03 a percent is +0.6
	item_slot exp_shield{.item_id = wood_shield, .count = 1, .durability = 300, .secondary_type = 11, .secondary_value = 2};
	item_slot dull_shield{.item_id = wood_shield, .count = 1, .durability = 300, .secondary_type = 3, .secondary_value = 1};
	item_slot sharp_dagger{.item_id = dagger, .count = 1, .durability = 300, .prefix_type = 7, .prefix_value = 13};
	item_slot sharp_sword{.item_id = sword->id, .count = 1, .durability = 300, .prefix_type = 7, .prefix_value = 5};
	const item_info* shield_info = data.item(wood_shield);
	const item_info* dagger_info = data.item(dagger);
	checks.expect(std::abs(attribute_bonus(exp_shield, rules, false, shield_info) - 0.6) < 1e-9 && std::abs(attribute_bonus(exp_shield, rules, true, shield_info) - 0.6) < 1e-9
		&& attribute_bonus(item_slot{.item_id = dagger}, rules, false, dagger_info) == 0.0,
		"attributes: an experience bonus of 2 is +20% and worth 0.6 to a warrior and a caster; a plain item nothing",
		std::format("{:.3f}", attribute_bonus(exp_shield, rules, false, shield_info)));
	checks.expect(attribute_bonus(sharp_dagger, rules, false, dagger_info) > 0.3 && attribute_bonus(sharp_dagger, rules, true, dagger_info) == 0.0
		&& attribute_bonus(item_slot{.item_id = dagger, .prefix_type = 5}, rules, true, dagger_info) == 0.0
		&& attribute_bonus(item_slot{.item_id = dagger, .prefix_type = 5}, rules, false, dagger_info) > 0.0,
		"attributes: a caster counts no melee prefix (sharp, agile); a warrior does");
	// HH-0770: Sharp adds value x 1 flat damage (item_manager.cpp), so it counts as value / the weapon's average damage: +13 on a 1d5 dagger
	// (3 average) is 13 / 3; with no item to measure it counts nothing
	checks.expect(dagger_info && std::abs(attribute_bonus(sharp_dagger, rules, false, dagger_info) - 13.0 / average_effect(*dagger_info)) < 1e-9
		&& attribute_bonus(sharp_dagger, rules, false, nullptr) == 0.0,
		"attributes (HH-0770): +13 Sharp on a dagger is worth 13 / its average damage, not 0.03 a point; unmeasured it counts 0",
		dagger_info ? std::format("{:.3f}, dagger average {:.1f}", attribute_bonus(sharp_dagger, rules, false, dagger_info), average_effect(*dagger_info)) : "no dagger");
	// Ancient (9) adds the same flat damage as Sharp (item_manager.cpp:3130-3138), weighted by ancient_weight; a caster counts neither
	const item_slot ancient_dagger{.item_id = dagger, .count = 1, .durability = 300, .prefix_type = 9, .prefix_value = 6};
	loot_settings ancient_heavy = rules;
	ancient_heavy.ancient_weight = 2.0;
	checks.expect(dagger_info && std::abs(attribute_bonus(ancient_dagger, rules, false, dagger_info) - 6.0 / average_effect(*dagger_info)) < 1e-9
		&& std::abs(attribute_bonus(ancient_dagger, ancient_heavy, false, dagger_info) - 12.0 / average_effect(*dagger_info)) < 1e-9
		&& attribute_bonus(ancient_dagger, rules, true, dagger_info) == 0.0 && attribute_bonus(ancient_dagger, rules, false, nullptr) == 0.0,
		"attributes (HH-0770): +6 Ancient is 6 / the weapon's average damage, doubled at ancient_weight 2; a caster and an unmeasured item count 0",
		dagger_info ? std::format("{:.3f}", attribute_bonus(ancient_dagger, rules, false, dagger_info)) : "no dagger");
	bot_character shield_exp = shielded;
	shield_exp.bag[1].secondary_type = 11;
	shield_exp.bag[1].secondary_value = 2;
	checks.expect(is_gear_upgrade(data, shielded, *data.item(wood_shield), {}, rules, false, &exp_shield)
		&& !is_gear_upgrade(data, shielded, *data.item(wood_shield), {}, rules, false, &dull_shield)
		&& !is_gear_upgrade(data, shielded, *data.item(wood_shield), {}, rules, false),
		"attributes: an exp-bonus shield is worn over the plain one it matches; a plain one and a dull attributed one are not upgrades");
	checks.expect(!is_gear_upgrade(data, shield_exp, *data.item(wood_shield), {}, rules, false, &dull_shield)
		&& !is_gear_upgrade(data, shield_exp, *data.item(wood_shield), {}, rules, false, &exp_shield),
		"attributes: the exp-bonus shield it wears is not replaced by a dull or an equal one");
	checks.expect(is_gear_upgrade(data, armed, *sword, {}, rules, false, &sharp_sword) && !is_gear_upgrade(data, armed, *sword, {}, rules, false),
		"attributes: a +5 sharp short sword (1.17 x (1 + 5 / 3.5)) beats the dagger where the plain one is under the margin");
	loot_settings no_exp = rules;
	no_exp.exp_bonus_weight = 0.0;
	checks.expect(!is_gear_upgrade(data, shielded, *data.item(wood_shield), {}, no_exp, false, &exp_shield), "attributes: exp_bonus_weight is a key (0 values it nothing)");
	{
		errand_settings es;
		es.loot = rules;
		bot_character carried = shielded;
		carried.bag[2] = exp_shield;
		carried.bag[3] = dull_shield;
		const auto verdicts_of = judge_bag(es, data, carried, supply_targets{}, {}, false);
		const auto find_verdict = [&](int slot)
		{
			const auto it = std::find_if(verdicts_of.begin(), verdicts_of.end(), [slot](const bag_entry& e) { return e.slot == slot; });
			return it == verdicts_of.end() ? std::optional<bag_verdict>{} : std::optional<bag_verdict>{it->verdict};
		};
		checks.expect(gear_upgrade_slot(data, carried, {}, rules, false) == 2 && find_verdict(2) == bag_verdict::keep && find_verdict(3) == bag_verdict::sell,
			"attributes: the exp-bonus shield is found to wear and kept; the dull attributed one (100 gold, an early one: d-202) is sold, not banked");
	}
	checks.expect(judged(armed, wood_shield, rules).reason == "gear that beats what it wears", "loot: a bare place's armour is kept as an upgrade",
		std::string(judged(armed, wood_shield, rules).reason));
	const item_info* better = nullptr;
	for (const auto& [id, info] : data.items())
	{
		if (info.equip_pos == static_cast<int>(hb::shared::item::EquipPos::RightHand) && info.related_skill != data.item(dagger)->related_skill
			&& is_gear_upgrade(data, armed, info, {}, rules, false))
		{
			better = &info;
			break;
		}
	}
	checks.expect(better != nullptr && judged(armed, better->id, rules).reason == "gear that beats what it wears",
		"loot: a level 20 warrior with a dagger finds a one-handed weapon that beats it", better ? better->name : std::string("none"));
	if (better)
	{
		bot_character found = armed;
		found.bag[3] = item_slot{.item_id = better->id, .count = 1, .durability = 500};
		checks.expect(gear_upgrade_slot(data, found, {}, rules, false) == 3 && gear_upgrade_slot(data, found, {}, rules, true) == -1,
			"loot: a carried weapon that beats the wielded one is put on, but never by a caster");
		const auto kept_entries = judge_bag(errand_settings{}, data, found, supply_targets{}, {});
		const auto entry = std::find_if(kept_entries.begin(), kept_entries.end(), [](const bag_entry& e) { return e.slot == 3; });
		checks.expect(entry != kept_entries.end() && entry->verdict == bag_verdict::keep, "loot: the errand keeps a weapon that beats the wielded one");
		// A second copy it already carries is no upgrade: not picked up (judge_item), and sold with the loot (judge_bag)
		bot_character twice = found;
		twice.bag[4] = item_slot{.item_id = better->id, .count = 1, .durability = 500};
		const auto twice_entries = judge_bag(errand_settings{}, data, twice, supply_targets{}, {});
		const auto first = std::find_if(twice_entries.begin(), twice_entries.end(), [](const bag_entry& e) { return e.slot == 3; });
		const auto second = std::find_if(twice_entries.begin(), twice_entries.end(), [](const bag_entry& e) { return e.slot == 4; });
		checks.expect(judged(armed, better->id, rules).reason == "gear that beats what it wears" && judged(found, better->id, rules).reason != "gear that beats what it wears"
			&& first != twice_entries.end() && second != twice_entries.end() && first->verdict == bag_verdict::keep && second->verdict == bag_verdict::sell,
			"loot: a second copy of an upgrade it carries is neither picked up nor kept", std::string(judged(found, better->id, rules).reason));
		// The server refused it (refused_equips: its slot): not an upgrade, on the ground or in the bag
		checks.expect(is_gear_upgrade(data, found, *better, {}, rules, false) && !is_gear_upgrade(data, found, *better, {3}, rules, false)
			&& gear_upgrade_slot(data, found, {3}, rules, false) == -1 && judge_item(data, found, better->id, 1, no_greed, false, {3}, sale_only).reason != "gear that beats what it wears",
			"loot: a weapon the server refused (slot 3) is never an upgrade again, whether carried or found");
		// Skill: a skill-1 weapon never replaces one it wields at skill 70 (a share of upgrade_min_skill_share of it is enough)
		bot_character skilled = armed;
		skilled.skill_mastery[static_cast<std::size_t>(data.item(dagger)->related_skill)] = 70;
		skilled.skill_mastery[static_cast<std::size_t>(better->related_skill)] = 1;
		const bool skill_one = is_gear_upgrade(data, skilled, *better, {}, rules, false);
		skilled.skill_mastery[static_cast<std::size_t>(better->related_skill)] = 34;
		const bool skill_34 = is_gear_upgrade(data, skilled, *better, {}, rules, false);
		skilled.skill_mastery[static_cast<std::size_t>(better->related_skill)] = 35;
		const bool skill_35 = is_gear_upgrade(data, skilled, *better, {}, rules, false);
		loot_settings no_share = rules;
		no_share.upgrade_min_skill_share = 0.0;
		skilled.skill_mastery[static_cast<std::size_t>(better->related_skill)] = 1;
		checks.expect(!skill_one && !skill_34 && skill_35 && is_gear_upgrade(data, skilled, *better, {}, no_share, false),
			"loot: a weapon at skill 1 or 34 does not replace one at skill 70, at 35 (half) it does, and the share is a key",
			std::format("skill 1: {}, 34: {}, 35: {}", skill_one, skill_34, skill_35));
	}
	// Full bag and a quest item over it
	bot_character stuffed = armed;
	for (std::size_t slot = 1; slot < stuffed.bag.size(); ++slot) stuffed.bag[slot] = item_slot{.item_id = 77, .count = 1};
	checks.expect(judged(stuffed, wood_shield, rules).reason == "bag full" && judged(stuffed, stone_piece, rules).reason == "bag full",
		"loot: with no free slot an upgrade and a quest item are both left", std::string(judged(stuffed, wood_shield, rules).reason));
	// With the reserve spent (two slots free) an upgrade and a quest item are still taken, a sellable is not
	bot_character nearly = armed;
	for (std::size_t slot = 1; slot + 2 < nearly.bag.size(); ++slot) nearly.bag[slot] = item_slot{.item_id = 77, .count = 1};
	checks.expect(judged(nearly, wood_shield, rules).verdict == keep_verdict::keep && judged(nearly, stone_piece, rules).reason == "special item"
		&& judged(nearly, short_sword, never_light).reason == "keeping bag room", "loot: an upgrade and a quest item use the room a sellable may not");

	// Quest items: kept at any price up to the cap, then left; the errand banks them rather than sells them
	checks.expect(judged(warrior, stone_piece, never_light).reason == "special item" && judged(warrior, stone_piece, never_light).verdict == keep_verdict::keep,
		"loot: an ancient stone piece (1 gold) is kept as a quest item");
	bot_character stones = warrior;
	for (int slot = 0; slot < rules.special_max_carried; ++slot) stones.bag[static_cast<std::size_t>(slot)] = item_slot{.item_id = stone_piece, .count = 1};
	checks.expect(judged(stones, stone_piece, rules).reason == "enough of it", "loot: a quest item is carried up to special_max_carried");
	bot_character mixed = warrior;
	for (int slot = 0; slot < rules.special_max_carried; ++slot) mixed.bag[static_cast<std::size_t>(slot)] = item_slot{.item_id = slot % 2 == 0 ? 868 : 869, .count = 1};
	checks.expect(judged(mixed, 870, rules).reason == "enough of it" && judged(mixed, 868, rules).reason == "enough of it" && judged(warrior, 870, rules).reason == "special item",
		"loot: special_max_carried counts every kind of quest item together (eight pieces of two kinds fill it)");
	const supply_targets none{};
	const errand_settings errands;
	const auto verdicts = judge_bag(errands, data, stones, none, {});
	checks.expect(!verdicts.empty() && std::all_of(verdicts.begin(), verdicts.end(), [](const bag_entry& e) { return e.verdict == bag_verdict::bank && e.reason == "special item"; }),
		"loot: the errand banks quest items, never sells them", std::format("{} entries", verdicts.size()));

	// Too heavy beats everything but the weight check itself
	loot_settings hammer_special = rules;
	hammer_special.special_items.push_back(data.item(barbarian_hammer)->name);
	checks.expect(judge_item(data, warrior, barbarian_hammer, 2, no_greed, false, {}, hammer_special).reason == "too heavy", "loot: a quest item too heavy to carry is left");

	// The memory of a drop it left
	std::vector<left_drop> memory;
	const tile_pos here{10, 20};
	remember_left(memory, here, short_sword, 1000, 120000);
	checks.expect(recently_left(memory, here, short_sword, 5000) && !recently_left(memory, here, dagger, 5000) && !recently_left(memory, {11, 20}, short_sword, 5000),
		"loot memory: the same item on the same tile is remembered; another item or tile is judged afresh");
	remember_left(memory, here, short_sword, 100000, 120000);
	checks.expect(recently_left(memory, here, short_sword, 200000) && !recently_left(memory, here, short_sword, 221000) && memory.empty(),
		"loot memory: a renewal extends it, and an expired entry is forgotten");
	std::vector<left_drop> none_kept;
	remember_left(none_kept, here, short_sword, 1000, 0);
	checks.expect(none_kept.empty() && !recently_left(none_kept, here, short_sword, 1000), "loot memory: 0 seconds remembers nothing");
}

static void check_loot_config(check_list& checks, const std::filesystem::path& config_dir)
{
	// d-167 (HH-0734): the loot keys are written with their defaults on a first run, read when tuned and range-checked
	const std::filesystem::path dir = config_dir / "brain-check-loot";
	std::error_code ec;
	std::filesystem::remove(dir / "bots.json", ec);
	std::filesystem::create_directories(dir, ec);
	const auto created = load_or_create_config(dir);
	std::string written;
	{
		std::ifstream in(dir / "bots.json", std::ios::binary);
		written.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
	}
	const auto load = [&dir](std::string_view text)
	{
		{
			std::ofstream out(dir / "bots.json", std::ios::binary | std::ios::trunc);
			out << text << '\n';
		}
		return load_or_create_config(dir);
	};
	const auto tuned = load("{\"errands\": {\"loot\": {\"sell_bar_per_stone\": 7.5, \"reserve_base\": 6, \"left_memory_seconds\": 30, \"equip_upgrades\": false, "
		"\"special_items\": [\"slime_jelly\"]}}}");
	const auto bad_memory = load("{\"errands\": {\"loot\": {\"left_memory_seconds\": 4000}}}");
	const auto bad_light = load("{\"errands\": {\"loot\": {\"light_load_share\": 0.95}}}");
	const auto bad_margin = load("{\"errands\": {\"loot\": {\"weapon_margin\": 0.5}}}");
	const auto gold_tuned = load("{\"errands\": {\"loot\": {\"free_gold_detour_tiles\": 4, \"free_gold_player_radius\": 2, \"free_gold_grace_seconds\": 30}}}");
	const auto bad_detour = load("{\"errands\": {\"loot\": {\"free_gold_detour_tiles\": 13}}}");
	const auto bad_radius = load("{\"errands\": {\"loot\": {\"free_gold_player_radius\": -1}}}");
	const auto bad_grace = load("{\"errands\": {\"loot\": {\"free_gold_grace_seconds\": 3601}}}");
	const auto retry_tuned = load("{\"errands\": {\"loot\": {\"free_gold_retry_seconds\": 45}}}");
	const auto bad_retry_low = load("{\"errands\": {\"loot\": {\"free_gold_retry_seconds\": 29}}}");
	const auto bad_retry_high = load("{\"errands\": {\"loot\": {\"free_gold_retry_seconds\": 3601}}}");
	checks.expect(created && created->errands.loot.free_gold_retry_seconds == 600 && retry_tuned && retry_tuned->errands.loot.free_gold_retry_seconds == 45
		&& !bad_retry_low && !bad_retry_high, "loot config (HH-0768): free_gold_retry_seconds loads 600 by default, a tuned 45 is read; 29 or 3601 fails the load");
	// HH-0770: the rare floors, the flat-damage and Special weights
	const auto rare_tuned = load("{\"errands\": {\"loot\": {\"keep_rare_min_price\": 700, \"keep_rare_armour_min_price\": 4500, \"sharp_weight\": 0.5, "
		"\"ancient_weight\": 2.0, \"special_weight\": 0.25}}}");
	const auto bad_floor = load("{\"errands\": {\"loot\": {\"keep_rare_min_price\": -1}}}");
	const auto bad_armour_floor = load("{\"errands\": {\"loot\": {\"keep_rare_armour_min_price\": 1000001}}}");
	const auto bad_sharp = load("{\"errands\": {\"loot\": {\"sharp_weight\": 3.5}}}");
	const auto bad_special = load("{\"errands\": {\"loot\": {\"special_weight\": 11}}}");
	checks.expect(created && created->errands.loot.keep_rare_min_price == 500 && created->errands.loot.keep_rare_armour_min_price == 1000
		&& created->errands.loot.sharp_weight == 1.0 && created->errands.loot.ancient_weight == 1.0 && created->errands.loot.special_weight == 1.0
		&& rare_tuned && rare_tuned->errands.loot.keep_rare_min_price == 700 && rare_tuned->errands.loot.keep_rare_armour_min_price == 4500
		&& rare_tuned->errands.loot.sharp_weight == 0.5 && rare_tuned->errands.loot.ancient_weight == 2.0 && rare_tuned->errands.loot.special_weight == 0.25
		&& !bad_floor && !bad_armour_floor && !bad_sharp && !bad_special,
		"loot config (HH-0770): the floors load 500 and 1000 and the Sharp, Ancient and Special weights 1.0 by default, tuned ones are read; a floor "
		"under 0 or over 1000000, a Sharp weight over 3 or a Special weight over 10 fails the load");
	const loot_settings defaults;
	checks.expect(created && created->errands.loot.free_gold_detour_tiles == 8 && created->errands.loot.free_gold_player_radius == 5
		&& created->errands.loot.free_gold_grace_seconds == 60 && gold_tuned && gold_tuned->errands.loot.free_gold_detour_tiles == 4
		&& gold_tuned->errands.loot.free_gold_player_radius == 2 && gold_tuned->errands.loot.free_gold_grace_seconds == 30 && !bad_detour && !bad_radius
		&& !bad_grace, "loot config (HH-0768): free gold loads detour 8, radius 5, grace 60 s by default, tuned keys are read; a detour over 12, a "
		"negative radius or a grace over 3600 s fails the load");
	const bool keys_written = [&]
	{
		for (const char* key : {"sell_bar_per_stone", "reserve_base", "reserve_span", "light_load_share", "min_sale_gold", "equip_upgrades", "weapon_margin",
			"armour_margin", "special_max_carried", "left_memory_seconds", "special_items", "free_gold_detour_tiles", "free_gold_player_radius",
			"free_gold_grace_seconds", "free_gold_retry_seconds", "sharp_weight", "ancient_weight", "special_weight", "keep_rare_min_price",
			"keep_rare_armour_min_price"})
		{
			if (written.find(std::format("\"{}\"", key)) == std::string::npos) return false;
		}
		return written.find("\"an_ancient_piece_of_stone_ul\"") != std::string::npos;
	}();
	const bool created_ok = created && created->errands.loot.sell_bar_per_stone == defaults.sell_bar_per_stone && created->errands.loot.reserve_base == 8
		&& created->errands.loot.reserve_span == 6 && created->errands.loot.left_memory_seconds == defaults.left_memory_seconds
		&& created->errands.loot.special_items == defaults.special_items;
	const bool tuned_ok = tuned && tuned->errands.loot.sell_bar_per_stone == 7.5 && tuned->errands.loot.reserve_base == 6
		&& tuned->errands.loot.left_memory_seconds == 30 && !tuned->errands.loot.equip_upgrades && tuned->errands.loot.special_items.size() == 1;
	checks.expect(keys_written && created_ok && tuned_ok && !bad_memory && !bad_light && !bad_margin, "loot config (HH-0734): a first run writes errands.loot with "
		"its defaults (the bar of 20, the reserve of 8 less 6, the stone list), tuned keys are read; a memory over 3600 s, a light share not below "
		"errands.bag_full_weight_share or a weapon margin under 1 fails the load");
	std::filesystem::remove(dir / "bots.json", ec);
	std::filesystem::remove(dir, ec);
}

static void check_spots(check_list& checks, const game_data& data)
{
	const bot_character character = level_one(data);
	const std::vector<danger_zone> zones = danger_zones(data, {"default", "arefarm", "elvfarm"}, 1, character.max_hp);
	const bool golem_zone = std::any_of(zones.begin(), zones.end(), [](const danger_zone& zone) { return zone.map == "arefarm" && zone.npc_config_id == 13; });
	checks.expect(golem_zone, "spots: the arefarm stone golems are a danger zone at level 1", std::format("{} zones", zones.size()));
}

static void check_survival_thresholds(check_list& checks)
{
	const survival_thresholds bold = survival_thresholds_for(0.0);
	const survival_thresholds mid = survival_thresholds_for(0.5);
	const survival_thresholds careful = survival_thresholds_for(1.0);
	const survival_thresholds over = survival_thresholds_for(2.0);
	escape_settings tall_lines;
	tall_lines.logout_hp_base = 0.9;
	tall_lines.logout_hp_per_caution = 0.5;
	tall_lines.potion_hp_base = 1.0;
	tall_lines.potion_hp_per_caution = 1.0;
	const survival_thresholds tall = survival_thresholds_for(1.0, tall_lines);
	checks.expect(tall.logout_hp == 1.0 && tall.potion_hp == 1.0 && survival_thresholds_for(0.0, tall_lines).logout_hp == 0.9,
		"survival: an HP line tuned past 1 is held at 1 (a logout line above it would never finish)");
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

/// <summary>The burst rule (HH-0702) on the live run's cases: a burst moves the escape and the potion up, small hits in a winning fight
/// move nothing, and a look-ahead of 0 is the old rule exactly.</summary>
static void check_survival_burst(check_list& checks)
{
	const escape_settings rules;   // look-ahead 2 rounds of 1000 ms, window 2000 ms, min share 0.2, min hits 3, weights 0.5 and 0.25
	const survival_thresholds limits = survival_thresholds_for(0.5);   // potion 50%, flee 30%
	const auto view_of = [](int hp, int max_hp, int threat, int health_items, int burst)
	{
		survival_view view;
		view.hp = hp;
		view.max_hp = max_hp;
		view.hunger = 80;
		view.fighting = true;
		view.threat = threat;
		view.health_items = health_items;
		view.smallest_health = health_items > 0 ? 23.0 : 0.0;
		view.burst_damage = burst;
		return view;
	};

	damage_ring ring;
	ring.add(1000, 40);
	ring.add(1500, 0);
	ring.add(2500, 30);
	checks.expect(ring.damage_since(1000) == 70 && ring.hits_since(1000) == 2 && ring.hits_since(2000) == 1 && ring.hits_since(3000) == 0,
		"burst: the bot's own damage ring sums and counts the hits within a window (a 0 entry is no hit)");

	// bot-000010 (HH-0697 live run): 109/267 HP, threat 80, a 60 HP hit just in, 2 health potions; it died 0.6 s later at 20 HP
	const burst_read warrior{60, 1, 80, 0, 267};
	const int warrior_burst = burst_damage(warrior, rules);
	checks.expect(burst_armed(warrior, rules) && warrior_burst == 80, "burst: one 60 HP hit on 267 HP arms it; the threat prior (0.5 x 80 a round) "
		"beats the measured rate (30 a round): 80 over 2 rounds", std::format("{} foreseen", warrior_burst));
	checks.expect(should_escape(view_of(109, 267, 80, 2, warrior_burst), limits, true) && !should_escape(view_of(109, 267, 80, 2, 0), limits, true),
		"burst: at 109/267 with 2 potions it runs now (109 - 80 = 29, under half the flight line); the HP line alone waited until it was dead");

	// A level 41 warrior against a YW war unit: 151 -> 79 in one hit, then 6
	const burst_read war_unit{72, 1, 80, 0, 151};
	const int war_unit_burst = burst_damage(war_unit, rules);
	checks.expect(should_escape(view_of(79, 151, 80, 3, war_unit_burst), limits, true) && !should_escape(view_of(79, 151, 80, 3, 0), limits, true),
		"burst: 79/151 after a 72 HP war unit hit runs with potions held (it foresees under 0); the HP line alone would not",
		std::format("{} foreseen", war_unit_burst));

	// A mage of 130 HP and a helhound (best hit 35): one hit takes it to 95
	const burst_read one_hound{35, 1, 35, 0, 130};
	const int hound_burst = burst_damage(one_hound, rules);
	checks.expect(hound_burst == 35 && !should_escape(view_of(95, 130, 35, 0, hound_burst), limits, true),
		"burst: one 35 HP helhound hit at 95/130 foresees 35 (95 - 35 = 60, over the flight line 39): it fights on",
		std::format("{} foreseen", hound_burst));
	checks.expect(next_item_use(view_of(95, 130, 35, 3, hound_burst), limits) == item_use::health
		&& !next_item_use(view_of(95, 130, 35, 3, 0), limits), "burst: ... and with potions it drinks now (60 under its potion line 65), "
		"where the HP rules waited");
	const burst_read two_hits{70, 2, 35, 0, 130};
	const int two_burst = burst_damage(two_hits, rules);
	checks.expect(two_burst == 70 && should_escape(view_of(60, 130, 35, 0, two_burst), limits, true),
		"burst: a second hit within 2 s (70 lost, 35 a round measured) at 60/130 with no potion: it runs before the next two",
		std::format("{} foreseen", two_burst));
	checks.expect(should_escape(view_of(60, 130, 35, 5, two_burst), limits, true) && !should_escape(view_of(60, 130, 35, 5, 0), limits, true),
		"burst: ... and holding 5 potions it runs too (60 - 70 is under half the flight line: 23 HP potions do not keep up with 35 a round)");

	// The attacker died: a fall with nothing left to deal more is no burst (it does not run from an empty field)
	const burst_read killed{60, 1, 0, 0, 267};
	burst_read still_hit = killed;
	still_hit.attacked = true;
	checks.expect(!burst_armed(killed, rules) && !should_escape(view_of(109, 267, 0, 0, burst_damage(killed, rules)), limits, true)
		&& burst_armed(still_hit, rules), "burst: 109/267 after a 60 HP hit from a monster it then killed (no threat, nothing closing, no "
		"attacker) arms nothing and it stays; an attacker still hitting it arms it");

	// A fight it is winning: small hits never arm the rule
	const burst_read scratch{12, 1, 15, 0, 130};
	checks.expect(!burst_armed(scratch, rules) && burst_damage(scratch, rules) == 0, "burst: a 12 HP hit on 130 HP (under the 20% share) "
		"arms nothing: no line moves");
	const burst_read chip{27, 3, 15, 0, 130};
	const int chip_burst = burst_damage(chip, rules);
	checks.expect(chip_burst == 27 && !should_escape(view_of(80, 130, 15, 0, chip_burst), limits, true),
		"burst: three 9 HP hits within 2 s at 80/130 foresee 27 (measured, 3 hits): 53 left, over the flight line; no flight",
		std::format("{} foreseen", chip_burst));

	// The measured rate replaces the threat prior once min_hits hits measure it (best hits overstate)
	const burst_read misses{30, 3, 70, 0, 130};
	checks.expect(burst_damage(misses, rules) == 30, "burst: two helhounds (threat 70) landing 30 in 3 hits foresee the measured 30, not the "
		"prior's 70");
	// Monsters closing in count in the prior
	const burst_read closing{30, 1, 0, 80, 130};
	checks.expect(burst_damage(closing, rules) == 40, "burst: a 30 HP hit with 80 of best hits closing foresees 2 x max(15, 0.25 x 80) = 40");
	// The window reads as at least one round
	escape_settings short_window = rules;
	short_window.burst_window_ms = 500;
	checks.expect(burst_damage(misses, short_window) == 60, "burst: a window shorter than a round reads as one round (30 a round)");
	// A look-ahead of 0 is the old rule exactly
	escape_settings off = rules;
	off.burst_lookahead_rounds = 0.0;
	checks.expect(!burst_armed(warrior, off) && burst_damage(warrior, off) == 0 && burst_damage(war_unit, off) == 0,
		"burst: a look-ahead of 0 turns the rule off");
	// One round of a burst that could kill it brings a held or late potion back to the unslipped reaction (use_due's lethal test)
	const use_timing late{3000, 1000, 70};
	const int warrior_round = burst_round_damage(warrior_burst, rules);
	checks.expect(warrior_round == 40 && burst_round_damage(warrior_burst, off) == 0 && use_due(item_use::health, 1000, late, 35, std::max(10, warrior_round))
		&& !use_due(item_use::health, 1000, late, 60, std::max(10, warrior_round)) && !use_due(item_use::health, 1000, late, 35, 10),
		"burst: one round of a foreseen 80 over 2 rounds is 40 (0 with the rule off): at 35 HP it is lethal (the slip's lateness and hold "
		"drop), at 60 HP not; a threat of 10 alone keeps them");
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
	const escape_settings escape_defaults;
	checks.expect(escape_defaults.refusal_backoff_min_s >= 10 && escape_defaults.refusal_backoff_max_s <= 30
		&& escape_defaults.refusal_backoff_min_s < escape_defaults.refusal_backoff_max_s, "survival: the refusal back-off is 10-30 s");
	// The server's recall lock (HH-0732): no scroll within it after a hit, one after it, a refusal pushes the next try past it
	{
		const escape_settings lock_keys;
		survival_guard locked;
		checks.expect(lock_keys.recall_lock_ms == 10000 && !locked.recall_locked(0), "recall lock: defaults to the server's 10000 ms, down at the start");
		checks.expect(hit_locks_recall(100, 90, false, false) && hit_locks_recall(100, 90, true, true) && !hit_locks_recall(100, 90, true, false)
			&& !hit_locks_recall(100, 100, false, true) && !hit_locks_recall(100, 110, false, true) && !hit_locks_recall(-1, 90, false, true),
			"recall lock: an HP fall by a hit restarts it; a poison tick alone, no fall, a rise or no earlier reading does not");
		locked.note_recall_lock(5000, lock_keys.recall_lock_ms);
		checks.expect(locked.recall_locked(5000) && locked.recall_locked(14999) && !locked.recall_locked(15000),
			"recall lock: no recall chosen within the lock window after a hit, allowed after it");
		locked.note_recall_lock(9000, lock_keys.recall_lock_ms);   // a refusal at 9000 (or another hit)
		checks.expect(locked.recall_locked(15000) && locked.recall_locked(18999) && !locked.recall_locked(19000),
			"recall lock: a refusal pushes the next try past the window from the refusal");
		locked.note_recall_lock(9500, 100);
		checks.expect(locked.recall_locked(18999) && !locked.recall_locked(19000), "recall lock: a shorter lock never cuts one running");
		checks.expect(use_was_refused(1, 0, 0, 0) && use_was_refused(0, 0, 1, 0) && !use_was_refused(2, 2, 3, 3),
			"recall lock: a refusal is the use_refused count or the recall notice rising, so the hunt's reads note the lock too");
		checks.expect(lock_keys.recall_lock_wait_max_ms == 4000 && locked.recall_lock_left(9000) == 10000 && locked.recall_lock_left(19000) == 0
			&& locked.recall_lock_left(25000) == 0, "recall lock: the time left runs down to 0");
		checks.expect(leaving_recall_step(0, 4000) == leaving_recall::read && leaving_recall_step(4000, 4000) == leaving_recall::wait
			&& leaving_recall_step(1, 4000) == leaving_recall::wait && leaving_recall_step(4001, 4000) == leaving_recall::skip
			&& leaving_recall_step(1, 0) == leaving_recall::skip, "recall lock: the leaving recall reads when it is down, waits when little is left, else ends without it");
		checks.expect(lock_keys.recall_try_max_ms == 3000 && !recall_try_expired(1000, 3999, 3000) && recall_try_expired(1000, 4000, 3000),
			"recall lock: a leaving recall that cannot send gives up after recall_try_max_ms");
		locked.reset();
		checks.expect(!locked.recall_locked(0), "recall lock: a login clears it");
	}
	checks.expect(may_escape_again(false, false, std::nullopt, std::nullopt, 0) && !may_escape_again(false, false, std::nullopt, 1000, 5000)
		&& may_escape_again(false, false, std::nullopt, 1000, 1000 + escape_settings{}.escape_cooldown_ms), "survival: a new escape waits out the cooldown after the last");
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
	hurt.smallest_health = 23.0;
	checks.expect(!should_escape(hurt, limits, true), "survival: at 21% with potions it drinks rather than run");
	hurt.burst_damage = 60;
	checks.expect(should_escape(hurt, limits, true), "survival: a burst of 60 at 10/48 with 2 potions (10 + 46 capped at 48, less 60) still kills: it runs");
	hurt.burst_damage = 0;
	hurt.smallest_health = 0.0;
	hurt.health_items = 0;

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

/// <summary>HH-0727 (d-192): a poisoned bot cures and drinks first, runs only when drinking will not save it, resumes the hunt over the
/// fight line, heals by potion or at a shop rather than wait to regenerate, and restocks.</summary>
static void check_poison_and_potions(check_list& checks)
{
	const escape_settings rules;
	const survival_thresholds limits = survival_thresholds_for(0.5, rules);   // potion 50%, flee 30%, rest below 67.5%
	survival_view view;
	view.max_hp = 104;
	view.hp = 42;
	view.hunger = 80;
	view.poisoned = true;
	view.health_items = 3;
	view.smallest_health = 23.0;
	view.stamina_items = 1;
	// bot-000025 (live, 2026-12-07): 42/104 poisoned, a burst of 40 foreseen, 3 health potions: it ran
	view.burst_damage = 40;
	checks.expect(!should_escape(view, limits, true) && next_item_use(view, limits) == item_use::health,
		"poison: 42/104 with a burst of 40 foreseen and 3 potions drinks first (42 + 46 - 40 = 48 over the flee line 31) instead of running");
	view.burst_damage = 120;
	checks.expect(should_escape(view, limits, true), "poison: a burst that still kills after the potions (42 + 46 - 120) runs");
	view.burst_damage = 40;
	view.health_items = 0;
	checks.expect(should_escape(view, limits, true), "poison: with no potion the same burst runs");
	survival_thresholds old_rule = limits;
	old_rule.drink_potions = 0;
	view.health_items = 3;
	checks.expect(should_escape(view, old_rule, true), "poison: drink_potions 0 is the old rule (the foreseen 2 alone runs)");

	// The floor: nearly dead under a hit that outweighs the HP, it runs whatever it holds
	survival_view dying = view;
	dying.hp = 6;   // under 25% of the flee line 31
	dying.burst_damage = 0;
	dying.threat = 20;
	checks.expect(should_escape(dying, limits, true), "poison: at 6/104 with 3 potions and a hit of 20 at hand it runs (a drink comes too late)");
	dying.threat = 4;
	checks.expect(!should_escape(dying, limits, true), "poison: ... but under a hit of 4 it drinks");

	// The cure: poisoned with a revitalizing potion and a healthy HP drinks it, with the quick reaction
	view.burst_damage = 0;
	view.hp = 90;
	checks.expect(next_item_use(view, limits) == item_use::cure && limits.cure_quick, "poison: poisoned at 90/104 with a revitalizing potion: the cure now");
	view.poisoned = false;

	// Heal by drinking, shop or rest
	view.hp = 40;
	checks.expect(!wants_rest(view, limits) && next_item_use(view, limits) == item_use::health && heal_way_for(view, limits, 1, 3, true) == heal_way::drink,
		"heal: hurt out of a fight with potions held: it drinks (no rest to regenerate), whatever shop is near");
	view.health_items = 0;
	checks.expect(wants_rest(view, limits) && heal_way_for(view, limits, 2, 3, true) == heal_way::shop,
		"heal: no potion, a shop 2 doors away (within 3) and gold: it goes to buy one");
	checks.expect(heal_way_for(view, limits, 5, 3, true) == heal_way::rest && heal_way_for(view, limits, std::nullopt, 3, true) == heal_way::rest,
		"heal: no potion and the shop too far (5 doors) or no route: the rest is allowed");
	checks.expect(heal_way_for(view, limits, 1, 3, false) == heal_way::rest, "heal: no potion, a shop near but nothing to pay with: it rests");
	survival_thresholds no_drink = limits;
	no_drink.drink_to_rest = false;
	view.health_items = 3;
	checks.expect(wants_rest(view, no_drink) && heal_way_for(view, no_drink, 1, 3, true) == heal_way::shop,
		"heal: drink_to_rest off is the old rest (a shop still beats it with no potions)");

	// Resume the hunt over the fight line
	view.health_items = 2;
	const double with_potions = resume_share(view, limits);
	view.health_items = 0;
	const double without = resume_share(view, limits);
	checks.expect(with_potions == limits.rest_below_hp && without == limits.rest_below_hp + limits.resume_margin && without < limits.rest_until_hp,
		"resume: an escape's rest ends at the rest line with potions (it drinks up to it), 5% over it without, never a full rest");

	// The rest site (HH-0738, d-193)
	const escape_settings escape_keys;
	checks.expect(escape_keys.rest_safe_tiles == 14 && escape_keys.rest_haven_seconds == 120 && escape_keys.rest_defend_min_share == 0.4,
		"haven: defaults (a rest site safe at 14 tiles, a haven walk of 120 s, no defence under 40% of the maximum HP)");
	checks.expect(rest_site_safe(std::nullopt, 14) && rest_site_safe(15, 14) && !rest_site_safe(14, 14) && !rest_site_safe(3, 14),
		"haven: no monster in view, or one past the safe distance, is a safe site; one within it is not");
	checks.expect(wants_haven(true, false, false, false, false), "haven: an escape with no recall, a monster near the site, walks toward its town");
	checks.expect(!wants_haven(true, true, false, false, false) && !wants_haven(true, false, true, false, false) && !wants_haven(true, false, false, true, false)
		&& !wants_haven(true, false, false, false, true) && !wants_haven(false, false, false, false, false),
		"haven: not after a recall, from a safe site, a second time, in its own town, or for a plain rest");
	checks.expect(rest_may_defend(50, 100, 0.4) && rest_may_defend(40, 100, 0.4) && !rest_may_defend(39, 100, 0.4) && !rest_may_defend(21, 124, 0.4),
		"haven: resting at 21/124 HP it never stands and defends; at 40% and over it may");
	checks.expect(escape_keys.rest_reflee_max == 3, "haven: defaults to 3 runs again from a rest in one escape");

	// No waiting to regenerate (HH-0728, d-193)
	const idle_settings idle_keys;
	const magic_settings magic_keys;
	checks.expect(escape_keys.rest_max_seconds == 45 && escape_keys.rest_pause_seconds == 90 && escape_keys.rest_shop_tiles == 100
		&& idle_keys.log_seconds == 20 && magic_keys.mana_wait_max_seconds == 30,
		"idle: defaults (a rest capped at 45 s, then a 90 s pause; a shop near within 100 tiles; an idle line from 20 s; a mana wait of 30 s)");
	checks.expect(!rest_capped(1000, 1000 + 44999, 45) && rest_capped(1000, 1000 + 45000, 45) && rest_capped(1000, 1000 + 400000, 45),
		"idle: a rest is capped at escape.rest_max_seconds, not before");
	const std::vector<tile_pos> doors = {{100, 100}, {101, 100}};
	checks.expect(shop_door_within(doors, {150, 190}, 100) && !shop_door_within(doors, {150, 201}, 100) && shop_door_within({}, {0, 0}, 100)
		&& !shop_door_within(doors, {300, 100}, 100),
		"idle: with no potion a shop whose door is within 100 tiles is a trip (an errand, not a rest); farther, the rest is allowed; no door known counts as near");
	checks.expect(pause_blocks_rest(true, true) && !pause_blocks_rest(true, false) && !pause_blocks_rest(false, true),
		"idle: the pause after a rest cap blocks a rest only when a payable shop makes a trip possible; with none the rest is allowed");
	checks.expect(rest_cap_applies(false, false) && !rest_cap_applies(true, false) && !rest_cap_applies(false, true),
		"idle: the rest cap never ends a logout's rest or a poisoned one (its own rules do)");
	checks.expect(!idle_long_enough(5000, 5000 + 19999, 20) && idle_long_enough(5000, 5000 + 20000, 20) && !idle_long_enough(9000, 5000, 20),
		"idle: a stretch logs and counts from idle.log_seconds, a shorter one never");
	checks.expect(rest_hit_wants_run(true, 21, 124, 0.4, 0, 3, false, false) && rest_hit_wants_run(true, 21, 124, 0.4, 2, 3, false, false),
		"loop bound: hit under the share with runs left, it runs");
	checks.expect(!rest_hit_wants_run(true, 21, 124, 0.4, 3, 3, false, false) && !rest_hit_wants_run(true, 21, 124, 0.4, 0, 0, false, false),
		"loop bound: the third run spent (or none allowed), it no longer runs");
	checks.expect(!rest_hit_wants_run(true, 21, 124, 0.4, 0, 3, true, false) && !rest_hit_wants_run(true, 21, 124, 0.4, 0, 3, false, true),
		"loop bound: past the escape limit or the rest limit it does not run again");
	checks.expect(!rest_hit_wants_run(false, 21, 124, 0.4, 0, 3, false, false) && !rest_hit_wants_run(true, 80, 124, 0.4, 0, 3, false, false),
		"loop bound: no hit, or HP over the share, no run");
	checks.expect(rest_hit_defends(true, false) && rest_hit_defends(false, false) && rest_hit_defends(false, true) && !rest_hit_defends(true, true),
		"no leg: it wanted to run and no leg started, the defence answers; a leg that started is the answer");
	survival_view stalled = view;
	stalled.hunger = 75;
	stalled.poisoned = false;
	checks.expect(rest_stall_cause(stalled).find("regeneration stops") == std::string::npos && rest_stall_cause(stalled).find("hunger 75") != std::string::npos,
		"question: HP not coming back at hunger 75 does not blame hunger");
	stalled.hunger = 0;
	checks.expect(rest_stall_cause(stalled).find("regeneration stops") != std::string::npos, "question: at hunger 0 it does name it");
	stalled.hunger = 60;
	stalled.poisoned = true;
	stalled.stamina_items = 0;
	checks.expect(rest_stall_cause(stalled).find("poison") != std::string::npos && rest_stall_cause(stalled).find("no cure potion") != std::string::npos,
		"question: poisoned with no cure potion names the poison and the missing cure");
	survival_view died = stalled;
	died.hp = 3;
	died.max_hp = 124;
	died.health_items = 0;
	died.recall_items = 0;
	const std::string death = escape_death_cause(died, true);
	checks.expect(death.find("poisoned") != std::string::npos && death.find("no health potion") != std::string::npos
		&& death.find("no recall scroll") != std::string::npos && death.find("attacker") != std::string::npos && death.find("hunger 60") != std::string::npos
		&& death.find("nothing regenerates") == std::string::npos, "question: a death names poison, no potion, no recall, the attacker, and hunger only as a number at 60");
	died.hunger = 0;
	died.poisoned = false;
	died.recall_items = 1;
	checks.expect(escape_death_cause(died, false).find("hunger 0 (nothing regenerates)") != std::string::npos
		&& escape_death_cause(died, false).find("no recall scroll") == std::string::npos, "question: hunger 0 is named only when it is 0; a held scroll is not blamed");

	// Restock
	errand_settings errands;
	checks.expect(errands.restock_health_below == 2 && errands.restock_cure_below == 1 && errands.revitalizing_base == 2 && errands.heal_shop_max_doors == 3,
		"restock: defaults (health under 2, cure under 1, 2 cures carried at caution 0, a shop within 3 doors)");
	checks.expect(supply_targets_for(errands, build_kind::warrior, 0.0, 1).revitalizing == 2, "restock: a bold bot carries 2 revitalizing potions");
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
	const double later = area_danger(deaths, "default", 95, 95, 10, 10, travel_settings{}.death_memory_seconds);
	checks.expect(fresh == 1.0 && std::abs(later - 0.3679) < 0.001, "death memory: a fresh death weighs 1, after 3 h of play 1/e",
		std::format("{:.4f}, {:.4f}", fresh, later));
	checks.expect(area_danger(deaths, "arefarm", 95, 95, 10, 10, 0.0) == 0.0 && area_danger(deaths, "default", 150, 150, 10, 10, 0.0) == 0.0,
		"death memory: another map or a spot far from it is untouched");
	checks.expect(kind_danger(deaths, 3, 0.0) == travel_settings{}.killer_kind_share && kind_danger(deaths, 0, 0.0) == 0.0,
		"death memory: its killer's kind counts half against that kind only");
	checks.expect(std::abs(danger_factor(1.0, 0.0) - 1.0 / 21.0) < 1e-9 && std::abs(danger_factor(1.0, 0.5) - 1.0 / 31.0) < 1e-9
		&& danger_factor(0.0, 0.5) == 1.0, "death memory: a fresh death divides a spot's score by 21 (caution 0) to 41 (caution 1); none leaves it",
		std::format("factor {:.4f} at caution 0.5", danger_factor(1.0, 0.5)));
	checks.expect(killer_config(data, "npc.giant_ant.name") == 3 && killer_config(data, "SomePlayer") == -1 && killer_config(data, "npc..name") == -1,
		"death memory: the killer key names npc config 3 (giant ant); a player's name none");

	std::vector<death_record> kept{death, death};
	kept[1].play_seconds = 50000.0;
	forget_old_deaths(kept, 50000.0);
	checks.expect(kept.size() == 1 && kept[0].play_seconds == 50000.0, "death memory: a death about 14 h of play old is forgotten");
	const std::size_t max_deaths_kept = static_cast<std::size_t>(travel_settings{}.max_deaths_kept);
	std::vector<death_record> many(max_deaths_kept + 5, death);
	for (std::size_t i = 0; i < many.size(); ++i) many[i].play_seconds = static_cast<double>(i);
	forget_old_deaths(many, static_cast<double>(many.size()));
	checks.expect(many.size() == max_deaths_kept && many.front().play_seconds == 5.0, "death memory: at most 40 kept, the oldest dropped");

	const bot_character character = level_one(data);
	const std::vector<std::string> farms{"default", "arefarm", "elvfarm"};
	const std::vector<danger_zone> young = danger_zones(data, farms, 1, character.max_hp);
	const std::vector<danger_zone> older = danger_zones(data, farms, 5, data.max_hp(5, 14, 17));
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

	// Points are spent within the grace (HH-0733)
	checks.expect(!stat_spend_due(1000, 5000, 0, 30, false) && stat_spend_due(5000, 5000, 0, 30, false),
		"stat grace: a quiet bot spends when its pacing time comes, not before");
	checks.expect(!stat_spend_due(10000, 5000, 0, 30, true) && stat_spend_due(30000, 5000, 0, 30, true),
		"stat grace: a bot fighting holds its points only until stats.spend_grace_seconds, then spends in the fight");
	checks.expect(stat_spend_due(30000, 400000, 0, 30, false) && !stat_spend_due(29999, 400000, 0, 30, false),
		"stat grace: the grace beats a long pacing time (a slow-pausing bot)");
	checks.expect(stat_spend_due(100, 100, 100, 0, true) && !stat_spend_due(99, 150, 100, 3600, true)
		&& !stat_spend_due(100 + 360000, 150, 100, 3600, true) && stat_spend_due(100 + 3600000, 150, 100, 3600, true),
		"stat grace: a grace of 0 spends at once; a long grace is the only bound on a busy bot");
	// After a refusal the grace and the pacing restart from the retry time, so the retry is not early
	constexpr bot_time retry_at = 20000;
	checks.expect(!stat_spend_due(19999, retry_at, retry_at, 30, true) && stat_spend_due(retry_at, retry_at, retry_at, 30, false)
		&& stat_spend_due(retry_at + 30000, retry_at, retry_at, 30, true),
		"stat grace: a refused request is asked again at the retry time, and within the grace after it even when busy");
	checks.expect(stat_can_send(false, true) && !stat_can_send(true, true) && !stat_can_send(false, false) && !stat_can_send(true, false),
		"stat grace: a dead bot or one out of the game plans and sends nothing, however long the points have waited");
	const stats_settings retry_keys;
	checks.expect(stat_retry_delay_ms(1, retry_keys) == 20000 && stat_retry_delay_ms(3, retry_keys) == 20000
		&& stat_retry_delay_ms(4, retry_keys) == 300000 && stat_retry_delay_ms(50, retry_keys) == 300000,
		"stat refusals: asked again after 20 s, and every 300 s once more than 3 refusals have happened in the session");
	// A capped plan stat is redistributed, a leftover below the batch size is spent whole
	const stat_block warrior_capped{200, 30, 30, 10, 10, 10};
	const stat_block redistributed = allocate_points(warrior, warrior_capped, 3, 10, 200);
	checks.expect(redistributed.total() == 3 && redistributed.str == 0 && request_valid(warrior_capped, redistributed, 3, 200),
		"stat grace: a plan stat at cap gives its points to the next plan stat, a valid request of the whole pool");
	const stat_block only_two_free{200, 200, 199, 200, 200, 199};
	const stat_block leftover = allocate_points(warrior, only_two_free, 3, 10, 200);
	checks.expect(leftover.total() == 2 && request_valid(only_two_free, leftover, 3, 200) && batch_points(1, 0.9) == 1 && batch_points(2, 0.1) == 2,
		"stat grace: points below the batch size are spent whole, and only up to what the stats can take");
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
		if (find_map_route(world, travel_settings{}, from, cityhall_of(town), citizenship_level)) continue;
		routes = false;
		missing += std::format(" {}->{}", from, cityhall_of(town));
	}
	checks.expect(routes, "citizenship: a level 5 traveller can walk to its city hall from default, the farms, the towns and their buildings",
		missing.empty() ? std::string() : "no route:" + missing);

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
	written.errands() = {3, 450, 320, 1200, 1765000200};
	const bool saved = written.save(dir);
	bot_knowledge read("brain-check-000000", 1, config.brain);
	const bool loaded = read.load(dir);
	checks.expect(saved && loaded && read.plan() == written.plan() && read.progress() == written.progress()
		&& read.citizenship() == written.citizenship() && read.build() == build_kind::mage, "brain file: the stat plan, its progress and the "
		"citizenship survive a save and a load", written.plan() ? written.plan()->describe() : std::string("no plan"));
	checks.expect(loaded && read.deaths() == written.deaths(), "brain file: a death (map, tile, killer and its config, level, play and unix "
		"time) survives a save and a load");
	checks.expect(loaded && read.errands() == written.errands(), "brain file: the errand totals survive a save and a load");
	std::error_code ec;
	std::filesystem::remove(dir / "brain-check-000000.json", ec);
	std::filesystem::remove(dir, ec);
}

/// <summary>A bag slot holding one item at durability (its items row's full durability when -1).</summary>
static item_slot bag_item(const game_data& data, int item_id, int durability = -1, bool equipped = false)
{
	const item_info* info = data.item(item_id);
	return item_slot{.item_id = item_id, .count = 1, .durability = durability >= 0 ? durability : (info ? info->durability : 0), .equipped = equipped};
}

static void check_errand_prices(check_list& checks, const game_data& data)
{
	const item_info* dagger = data.item(1);
	const item_info* potion = data.item(91);
	if (!dagger || !potion)
	{
		checks.expect(false, "errand prices: the dagger (1) and the health potion (91) are in the game data");
		return;
	}
	// item_manager.cpp: discount (CHR - 10) / 4 percent, never half; CHR 10 pays full, CHR 30 5%
	checks.expect(buy_price(10, 10) == 10 && buy_price(180, 10) == 180 && buy_price(180, 30) == 171 && buy_price(180, 9) == 180,
		"errand prices: purchase price with the charisma discount", std::format("{} {}", buy_price(180, 30), buy_price(180, 9)));
	checks.expect(buy_price(3, 200) == 3 && buy_price(100, 250) == 51, "errand prices: the discount never reaches half the price",
		std::format("{} {}", buy_price(3, 200), buy_price(100, 250)));
	// Sale: half the price times the wear left, halved for a traveller; broken and gold sell for nothing
	const item_slot full = bag_item(data, 1);
	item_slot half = full;
	half.durability = dagger->durability / 2;
	checks.expect(sale_price(*dagger, full, false) == dagger->sell_price / 2 && sale_price(*dagger, half, false) == dagger->sell_price / 4
		&& sale_price(*dagger, full, true) == dagger->sell_price / 4, "errand prices: sale price by wear and for a traveller",
		std::format("{} {} {}", sale_price(*dagger, full, false), sale_price(*dagger, half, false), sale_price(*dagger, full, true)));
	checks.expect(sale_price(*dagger, bag_item(data, 1, 0), false) == 0 && sale_price(*potion, bag_item(data, 91), false) == potion->sell_price / 2,
		"errand prices: a broken item cannot be sold; a potion sells for half");
	if (const item_info* gold = data.item(hb::shared::item::ItemId::Gold))
	{
		checks.expect(sale_price(*gold, bag_item(data, hb::shared::item::ItemId::Gold), false) == 0, "errand prices: gold is never sold");
	}
	// Repair: half the price when broken, the worn share of half otherwise, nothing for an item that does not wear
	checks.expect(repair_price(*dagger, 0) == dagger->sell_price / 2 && repair_price(*dagger, dagger->durability) == 0
		&& repair_price(*dagger, dagger->durability / 2) == static_cast<int>(dagger->sell_price / 2 - 0.25 * dagger->sell_price)
		&& (!data.item(386) || repair_price(*data.item(386), 0) == -1), "errand prices: repair price (a manual does not wear)", std::format("broken {} half {}", repair_price(*dagger, 0),
		repair_price(*dagger, dagger->durability / 2)));
	checks.expect(errand_buildings("aresden", "gshop") == std::vector<std::string>{"gshop_1", "gshop_1f"}
		&& errand_buildings("elvine", "wrhus") == std::vector<std::string>{"wrhus_2", "wrhus_2f"} && errand_buildings("default", "gshop").empty(),
		"errand buildings: the town's and its farm's");
	const auto stock = data.shop_of_npc(errand_keeper::shop);
	const bool potions = std::any_of(stock.begin(), stock.end(), [](const shop_entry& e) { return e.item_id == 91; });
	const auto smith = data.shop_of_npc(errand_keeper::blacksmith);
	const bool daggers = std::any_of(smith.begin(), smith.end(), [](const shop_entry& e) { return e.item_id == 1; });
	checks.expect(potions && daggers, "errand keepers: the shopkeeper sells health potions, the blacksmith daggers (world.db)");
}

static void check_errand_choices(check_list& checks, const game_data& data, const errand_settings& settings)
{
	bot_character character = level_one(data);
	character.gender = 1;
	character.skill_mastery[7] = 7;   // short sword, as seeded
	character.bag[0] = item_slot{.item_id = hb::shared::item::ItemId::Gold, .count = 1000};
	character.bag[1] = bag_item(data, 1, -1, true);   // the starter dagger, wielded

	// Supplies: a cautious bot carries more; a mage carries mana
	const supply_targets bold = supply_targets_for(settings, build_kind::warrior, 0.0, 1);
	const supply_targets careful = supply_targets_for(settings, build_kind::warrior, 1.0, 1);
	const supply_targets mage = supply_targets_for(settings, build_kind::mage, 0.5, 1);
	checks.expect(careful.health > bold.health && bold.mana == 0 && mage.mana > 0 && bold.recall == 0 && careful.recall == settings.recall_count,
		"errand supplies: caution raises the targets, mages carry mana, the cautious a recall scroll",
		std::format("health {}..{}, mana {}", bold.health, careful.health, mage.mana));
	checks.expect(supply_targets_for(settings, build_kind::warrior, 0.0, settings.recall_min_level).recall == settings.recall_count
		&& supply_targets_for(settings, build_kind::warrior, 0.0, settings.recall_min_level - 1).recall == 0,
		"errand supplies: a bold bot carries a recall scroll from recall_min_level (HH-0737)");

	// HH-0711: scrolls by the danger of the hunt
	{
		constexpr int helhound_config = 14;   // casts (magic_level 5)
		constexpr int slime_config = 0;
		const npc_info* caster = data.npc(helhound_config);
		const npc_info* calm = data.npc(slime_config);
		hunting_spot caster_spot;
		caster_spot.mix = {{helhound_config, 1.0, false}};
		hunting_spot calm_spot;
		calm_spot.mix = {{slime_config, 1.0, false}};
		hunting_spot mixed_spot;
		mixed_spot.mix = {{helhound_config, 1.0, false}, {slime_config, 3.0, false}};
		const double caster_danger = hunt_recall_danger(settings, data, caster_spot, 0.0, 1.0, 1.0);
		const double calm_danger = hunt_recall_danger(settings, data, calm_spot, 0.0, 1.0, 1.0);
		const double mixed_danger = hunt_recall_danger(settings, data, mixed_spot, 0.0, 1.0, 1.0);
		const double death_danger = hunt_recall_danger(settings, data, calm_spot, 0.0, 0.25, 0.8);
		checks.expect(caster && calm && caster->magic_level > 0 && calm->magic_level == 0 && caster_danger == 1.0 && calm_danger < settings.recall_danger_min
			&& std::abs(mixed_danger - 0.25) < 1e-9 && std::abs(death_danger - 0.8) < 1e-9 && hunt_recall_danger(settings, data, calm_spot, 0.6, 1.0, 1.0) == 0.6,
			"recall danger: a spot of casters is as dangerous as can be, a calm one is under the line, a quarter casters is 0.25; the too-strong share and "
			"the deaths and hazards the ranking read (death factor x pooled danger) count when larger",
			std::format("casters {:.2f}, calm {:.2f}, mixed {:.2f}, deaths {:.2f}", caster_danger, calm_danger, mixed_danger, death_danger));

		const supply_targets safe = supply_targets_for(settings, build_kind::warrior, 0.0, 1, false, calm_danger);
		const supply_targets risky = supply_targets_for(settings, build_kind::warrior, 0.0, 1, false, caster_danger);
		checks.expect(safe.recall == 0 && !safe.recall_by_danger && risky.recall >= settings.recall_danger_base && risky.recall <= settings.recall_danger_max
			&& risky.recall_by_danger,
			"recall danger: a bold level 1 bot on a calm map carries none; on a map of casters it carries scrolls though its caution is 0",
			std::format("calm {}, casters {}", safe.recall, risky.recall));

		const supply_targets young = supply_targets_for(settings, build_kind::warrior, 0.0, 1, false, 0.5);
		const supply_targets old = supply_targets_for(settings, build_kind::warrior, 0.0, settings.recall_level_step * 2, false, 0.5);
		checks.expect(old.recall > young.recall && young.recall >= settings.recall_danger_base && old.recall <= settings.recall_danger_max,
			"recall danger: the same danger takes more scrolls from a higher level (one more a recall_level_step), never past recall_danger_max",
			std::format("level 1: {}, level {}: {}", young.recall, settings.recall_level_step * 2, old.recall));

		const supply_targets bold_one = supply_targets_for(settings, build_kind::warrior, 0.0, 1, false, 0.5);
		const supply_targets careful_one = supply_targets_for(settings, build_kind::warrior, 1.0, 1, false, 0.5);
		checks.expect(careful_one.recall > bold_one.recall && careful_one.recall_by_danger,
			"recall danger: personality still varies the count (a careful bot carries more than a bold one on the same hunt)",
			std::format("bold {}, careful {}", bold_one.recall, careful_one.recall));

		// The gold cap: the scrolls danger adds cost at most recall_gold_share of the gold it holds
		const int price = cheapest_price(data, character, item_use::recall);
		bot_character poor = character;
		poor.bag[0].count = static_cast<int>(price * 2);
		bot_character modest = character;
		modest.bag[0].count = static_cast<int>(price * 8);
		bot_character rich = character;
		rich.bag[0].count = static_cast<int>(price * 1000);
		const int none_paid = errand_targets(settings, data, poor, build_kind::warrior, 0.0, false, 1.0).recall;
		const int one_paid = errand_targets(settings, data, modest, build_kind::warrior, 0.0, false, 1.0).recall;
		const int most_paid = errand_targets(settings, data, rich, build_kind::warrior, 0.0, false, 1.0).recall;
		checks.expect(price > 0 && none_paid == static_cast<int>(settings.recall_gold_share * 2.0)
			&& one_paid == std::min(static_cast<int>(settings.recall_gold_share * 8.0), risky.recall) && most_paid == risky.recall && most_paid > one_paid,
			"recall danger: the gold cap holds (scrolls past recall_gold_share of the gold are not wanted), a rich bot wants them all",
			std::format("price {}: 2x gold -> {}, 8x -> {}, rich -> {}", price, none_paid, one_paid, most_paid));

		// A slip forgets the scrolls on the plan (HH-0688 forget_supplies); intelligence 1.0 draws nothing at all
		std::vector<int> stock;
		for (const shop_entry& entry : data.shop_of_npc(errand_keeper::shop)) stock.push_back(entry.item_id);
		bot_character flush = character;
		flush.bag[0].count = static_cast<int>(price * 1000);
		const supply_targets wanted = errand_targets(settings, data, flush, build_kind::warrior, 0.0, false, 1.0);
		const std::vector<purchase> bought = plan_supplies(data, flush, wanted, stock, {price * 1000, 40, 0, 0});
		const auto scrolls_of = [](const std::vector<purchase>& lines)
		{
			int sum = 0;
			for (const purchase& line : lines) sum += line.use == item_use::recall ? line.quantity : 0;
			return sum;
		};
		const intelligence_settings curve;
		const wits genius{1.0, curve};
		const wits newbie{0.0, curve};
		std::mt19937 dice(11);
		const std::mt19937 untouched = dice;
		bool genius_ok = true;
		for (int trial = 0; trial < 200; ++trial) genius_ok = genius_ok && !genius.slips(dice);
		genius_ok = genius_ok && dice == untouched;
		int forgot_scrolls = 0;
		bool kept_others = true;
		for (int trial = 0; trial < 200; ++trial)
		{
			std::vector<purchase> copy = bought;
			if (!newbie.slips(dice)) continue;
			forget_supplies(copy, newbie, dice);
			if (scrolls_of(copy) == 0) ++forgot_scrolls;
			kept_others = kept_others && std::any_of(copy.begin(), copy.end(), [](const purchase& line) { return line.use == item_use::health; });
		}
		checks.expect(scrolls_of(bought) == wanted.recall && wanted.recall_by_danger && genius_ok && forgot_scrolls > 0 && kept_others,
			"recall danger: the scrolls danger asks for are bought, a new player's slip forgets them at times (never the health potions), and intelligence "
			"1.0 never slips and draws nothing", std::format("{} scrolls planned, forgotten in {} of 200 errands", scrolls_of(bought), forgot_scrolls));

		// What it holds within the uncapped target is kept, whatever its gold: a drop in gold shrinks what it buys, never what it keeps (and
		// chat and trade, which read the same targets, never offer it)
		const auto scroll_line = std::find_if(bought.begin(), bought.end(), [](const purchase& line) { return line.use == item_use::recall; });
		bool keeps_ok = scroll_line != bought.end() && flush.bag.size() > 3;
		int sold = -1;
		std::optional<trade_ad> offered;
		if (keeps_ok)
		{
			bot_character holder = poor;
			holder.bag[3] = item_slot{.item_id = scroll_line->item_id, .count = static_cast<std::uint64_t>(wanted.recall_keep)};
			const supply_targets squeezed = errand_targets(settings, data, holder, build_kind::warrior, 0.0, false, 1.0);
			const auto verdict_of = [&](const supply_targets& targets)
			{
				for (const bag_entry& entry : judge_bag(settings, data, holder, targets, {}, false))
				{
					if (entry.slot == 3) return entry.verdict;
				}
				return bag_verdict::sell;
			};
			sold = verdict_of(squeezed) == bag_verdict::keep ? 0 : 1;
			keeps_ok = squeezed.recall < squeezed.recall_keep && squeezed.recall_keep == wanted.recall_keep && sold == 0
				&& verdict_of(supply_targets_for(settings, build_kind::warrior, 0.0, 1)) != bag_verdict::keep;   // the old, danger-blind target sold them
			bot_config chat_config;
			chat_config.errands = settings;
			offered = pick_sale(chat_config, data, holder, build_kind::warrior, squeezed, {});
			keeps_ok = keeps_ok && (!offered || offered->item_id != scroll_line->item_id);
		}
		checks.expect(keeps_ok, "recall danger: scrolls held within the uncapped target are kept when its gold drops (what it buys shrinks, what it keeps "
			"does not), where a danger-blind target would sell them, and pick_sale never offers them", std::format("holds {}", wanted.recall_keep));
	}

	std::vector<int> shop_ids;
	for (const shop_entry& entry : data.shop_of_npc(errand_keeper::shop)) shop_ids.push_back(entry.item_id);
	const auto plan = plan_supplies(data, character, careful, shop_ids, {1000, 40, 0, 0});
	const auto health = std::find_if(plan.begin(), plan.end(), [](const purchase& p) { return p.use == item_use::health; });
	checks.expect(health != plan.end() && health->item_id == 91 && health->quantity == careful.health,
		"errand supplies: the cheapest health potion, as many as the target");
	const auto tight = plan_supplies(data, character, careful, shop_ids, {1000, 2, 0, 0});
	int bought = 0;
	for (const purchase& p : tight) bought += p.quantity;
	const auto bought_for = [](const std::vector<purchase>& plan, item_use::type use)
	{
		return std::any_of(plan.begin(), plan.end(), [use](const purchase& p) { return p.use == use; });
	};
	checks.expect(bought == 2 && bought_for(tight, item_use::health) && bought_for(tight, item_use::food),
		"errand supplies: short of slots, one of each kind first, never past the slots");
	const auto big = plan_supplies(data, character, careful, shop_ids, {1000, 6, 0, 0});
	checks.expect(std::any_of(big.begin(), big.end(), [](const purchase& p) { return p.item_id == 92; }),
		"errand supplies: short of slots for the target it takes the big potion");
	const auto poor = plan_supplies(data, character, careful, shop_ids, {25, 40, 0, 0});
	std::int64_t spent = 0;
	for (const purchase& p : poor) spent += static_cast<std::int64_t>(p.quantity) * p.unit_price;
	checks.expect(spent <= 25 && bought_for(poor, item_use::food), "errand supplies: never past the budget, and a poor bot still buys food",
		std::format("{} gold", spent));
	// The keeps bind the top-up only: with nothing past them it still buys one of each kind it lacks
	const auto kept = plan_supplies(data, character, careful, shop_ids, {1000, 3, 8, 1000});
	int kept_count = 0;
	for (const purchase& p : kept) kept_count += p.quantity;
	checks.expect(kept_count == 3 && bought_for(kept, item_use::health) && bought_for(kept, item_use::food),
		"errand supplies: past the gold and slot keeps, one of each kind and no more", std::format("{} bought", kept_count));
	const auto floor = plan_supplies(data, character, bold, shop_ids, {200, 40, 0, 150});
	std::int64_t floor_spent = 0;
	for (const purchase& p : floor) floor_spent += static_cast<std::int64_t>(p.quantity) * p.unit_price;
	checks.expect(floor_spent > 0 && floor_spent <= 50 && bought_for(floor, item_use::food),
		"errand supplies: the top-up never spends into the kept gold", std::format("{} of 200 gold spent, 150 kept", floor_spent));
	// Hunger: food enough to eat back up to food_hunger_target on top of the target
	character.hunger = 0;
	const supply_targets hungry = errand_targets(settings, data, character, build_kind::warrior, 1.0);
	character.hunger = -1;
	const supply_targets unknown = errand_targets(settings, data, character, build_kind::warrior, 1.0);
	checks.expect(hungry.food > careful.food && unknown.food == careful.food && hungry.health == careful.health,
		"errand supplies: a hungry bot buys the food it will eat too; an unknown hunger adds none",
		std::format("food {} hungry, {} at the target", hungry.food, careful.food));
	checks.expect(supply_estimate(data, character, careful, {1000, 40, 0, 0}) > 0 && weapon_budget(settings, 1000, 200, 0.5) ==
		static_cast<std::int64_t>((800 - settings.supply_keep_gold) * std::max(0.0, settings.weapon_budget_share - settings.weapon_budget_greed_cut * 0.5)),
		"errand budgets: the supplies' estimate, and the weapon budget of the gold past them and supply_keep_gold (HH-0769)");

	// Bag verdicts: worn kept, supplies kept up to the factor, loot sold, attributed banked, a better weapon kept
	character.bag[2] = bag_item(data, 91);
	character.bag[3] = bag_item(data, 15);   // a gradius: 30% more damage a second than the dagger, same skill
	character.bag[4] = bag_item(data, 79);   // a wood shield: nothing on the left hand
	character.bag[5] = bag_item(data, 315);  // a gold necklace: loot
	character.bag[6] = bag_item(data, 23);   // a sabre: long-sword skill at 0, no manual
	character.bag[7] = bag_item(data, 338);
	character.bag[7].prefix_type = 3;       // an attributed ring of 1000 gold: a rare (d-202, past keep_rare_min_price)
	const auto verdicts = judge_bag(settings, data, character, careful, {});
	const auto verdict_of = [&](int slot)
	{
		const auto it = std::find_if(verdicts.begin(), verdicts.end(), [slot](const bag_entry& e) { return e.slot == slot; });
		return it == verdicts.end() ? std::optional<bag_verdict>{} : std::optional<bag_verdict>{it->verdict};
	};
	checks.expect(!verdict_of(0) && verdict_of(1) == bag_verdict::keep && verdict_of(2) == bag_verdict::keep && verdict_of(3) == bag_verdict::keep
		&& verdict_of(5) == bag_verdict::sell && verdict_of(6) == bag_verdict::sell && verdict_of(7) == bag_verdict::bank,
		"errand bag: gold aside; worn, supplies and a better weapon kept; loot and an unusable weapon sold; attributed banked");
	// The bank verdicts count only while the bank can take them (review: an unbankable item sent full bags to town)
	const int emptiable = emptiable_slots(settings, character, verdicts);
	character.max_bank_items = 1;
	character.bank = {item_slot{.item_id = 91, .count = 1}};
	const int bank_full = emptiable_slots(settings, character, verdicts);
	character.bank.clear();
	errand_settings no_banking = settings;
	no_banking.max_bank_items = 0;
	const int banking_off = emptiable_slots(no_banking, character, verdicts);
	character.max_bank_items = 0;
	checks.expect(bank_full == emptiable - 1 && banking_off == emptiable - 1 && can_bank(settings, character) && !can_bank(no_banking, character),
		"errand bag: an attributed item counts only while the bank has room and max_bank_items is above 0",
		std::format("{} emptiable, {} with the bank full, {} with banking off", emptiable, bank_full, banking_off));
	const bool shield_wearable = data.item(79) && can_wear(*data.item(79), character);
	checks.expect(!shield_wearable || verdict_of(4) == bag_verdict::keep, "errand bag: armour for an empty place is kept to wear");
	for (int i = 0; i < 12; ++i) character.bag[static_cast<std::size_t>(10 + i)] = bag_item(data, 91);
	const auto stocked = judge_bag(settings, data, character, bold, {});
	const int surplus = static_cast<int>(std::count_if(stocked.begin(), stocked.end(), [](const bag_entry& e) { return e.reason == "surplus supplies"; }));
	checks.expect(surplus == 13 - std::max(1, static_cast<int>(std::lround(bold.health * settings.keep_supplies_factor))),
		"errand bag: supplies past the factor are sold", std::format("{} surplus", surplus));
	for (int i = 2; i < 22; ++i) character.bag[static_cast<std::size_t>(i)] = {};

	// Weapons: an upgrade beats the current by the margin; a skill at 0 needs its manual from the same stock
	const auto smith = world_stock(data, errand_keeper::blacksmith);
	const double dagger_rate = current_weapon_rate(data, character, {});
	const auto offer = choose_weapon(settings, data, character, smith, 1000, dagger_rate);
	checks.expect(offer && offer->rate >= dagger_rate * settings.upgrade_margin && offer->total() <= 1000
		&& data.item(offer->item_id) && can_wear(*data.item(offer->item_id), character), "errand weapon: an affordable upgrade it can wield",
		offer ? std::format("{} {} gold (manual {}), {:.2f} vs {:.2f}", data.item(offer->item_id)->name, offer->total(), offer->manual_id, offer->rate,
		dagger_rate) : std::string("none"));
	const double fists = weapon_rate(nullptr, character.stats.str);
	const auto needs_manual = choose_weapon(settings, data, character, {{23, 0}, {109, 0}}, 1000, fists);
	const auto no_manual = choose_weapon(settings, data, character, {{23, 0}}, 1000, fists);
	checks.expect(needs_manual && needs_manual->manual_id == 109 && needs_manual->total() == buy_price(150, 10) + buy_price(100, 10) && !no_manual,
		"errand weapon: a long sword skill at 0 buys the long sword manual with the sabre, or not at all");
	checks.expect(!choose_weapon(settings, data, character, smith, 20, dagger_rate), "errand weapon: nothing past the budget");
	checks.expect(!choose_weapon(settings, data, character, {{8, 0}}, 1000, weapon_rate(data.item(8), character.stats.str)),
		"errand weapon: the same weapon is no upgrade");
	errand_settings even = settings;
	even.upgrade_margin = 1.0;
	checks.expect(!choose_weapon(even, data, character, {{1, 0}}, 1000, dagger_rate), "errand weapon: at a margin of 1 the dagger it wields is no upgrade");
	character.bag[3] = bag_item(data, 15, 0);   // a broken gradius: better than the wielded dagger
	character.bag[4] = bag_item(data, 1, 0);    // a broken dagger: no better
	checks.expect(spare_repair_target(data, character, {}) == 3 && spare_repair_target(data, character, {3}) == -1,
		"errand repair: a broken spare better than the wielded weapon is repaired; a worse one is not");
	character.bag[3] = {};
	character.bag[4] = {};
	character.stats.str = 10;
	const auto weak = choose_weapon(settings, data, character, {{17, 0}, {109, 0}}, 1000, fists);
	character.stats.str = 14;
	const auto strong = choose_weapon(settings, data, character, {{17, 0}, {109, 0}}, 1000, fists);
	checks.expect(!weak && strong, "errand weapon: a long sword wants STR 14");
	const int armour = choose_armour(data, character, smith, 200, false);
	checks.expect(armour != 0 && data.item(armour) && can_wear(*data.item(armour), character) && buy_price(data.item(armour)->sell_price, 10) <= 200,
		"errand armour: one piece it can wear within the budget", armour ? data.item(armour)->name : std::string("none"));
	character.gender = 0;
	const int ungendered = choose_armour(data, character, smith, 2000, false);
	checks.expect(ungendered == 0 || (data.item(ungendered) && data.item(ungendered)->gender_requirement == 0),
		"errand armour: an unknown gender buys nothing gendered");
	character.gender = 1;

	// Gold: the pocket stays, the surplus is banked; the bank slot that covers a shortfall is the smallest that does
	checks.expect(pocket_gold(settings, 10) == settings.pocket_gold_base + 10 * settings.pocket_gold_per_level, "errand gold: pocket by level");
	const std::int64_t pocket = pocket_gold(settings, 1);
	checks.expect(deposit_amount(settings, pocket + 50, 1, 0.5) == 0 && deposit_amount(settings, pocket + 2000, 1, 0.5) == 2000
		&& deposit_amount(settings, pocket + settings.deposit_min_base + 10, 1, 1.0) > 0 && deposit_amount(settings, pocket + settings.deposit_min_base + 10, 1, 0.0) == 0,
		"errand gold: banks the surplus past the minimum; a thrifty (greedy) bot banks smaller sums");
	character.bank = {item_slot{.item_id = hb::shared::item::ItemId::Gold, .count = 500}, item_slot{.item_id = 91, .count = 1},
		item_slot{.item_id = hb::shared::item::ItemId::Gold, .count = 80}, item_slot{.item_id = hb::shared::item::ItemId::Gold, .count = 200}};
	checks.expect(bank_gold(character) == 780 && bank_gold_slot(character, 150) == 3 && bank_gold_slot(character, 600) == 0 && bank_gold_slot(character, 50) == 2,
		"errand gold: bank gold and the slot to take back");
	character.bank.clear();
}

/// <summary>HH-0770, d-202: rares by the sell price floor, Sharp by real damage, Special wands for casters, the bank read back.</summary>
static void check_rare_tier(check_list& checks, const game_data& data, const errand_settings& settings)
{
	constexpr int long_sword = 17;      // 1d9: 5 average, 180 gold
	constexpr int bastad_sword = 42;    // 2d8: 9 average, two hands, 300 gold
	constexpr int great_sword = 50;     // 2d10, 500 gold: the d-202 floor
	constexpr int war_axe = 71;         // 700 gold
	constexpr int flameberge = 54;      // 2d11, 700 gold
	constexpr int pick_axe = 231;       // 500 gold, mining skill: a tool
	constexpr int chain_mail = 476;     // 1200 gold
	constexpr int leather_armour = 475; // 500 gold
	constexpr int tower_shield = 87;    // 1800 gold
	constexpr int wood_shield = 79;     // 100 gold
	constexpr int wand = 258;           // magic_wand_ms0: level 30, no mana save
	for (const int id : {long_sword, bastad_sword, great_sword, war_axe, flameberge, pick_axe, chain_mail, leather_armour, tower_shield, wood_shield, wand})
	{
		if (!data.item(id))
		{
			checks.expect(false, "rare tier: the d-202 items are in the game data", std::format("item {} missing", id));
			return;
		}
	}
	const loot_settings& rules = settings.loot;
	checks.expect(keeps_rare(rules, *data.item(great_sword)) && keeps_rare(rules, *data.item(war_axe)) && keeps_rare(rules, *data.item(flameberge))
		&& !keeps_rare(rules, *data.item(long_sword)) && !keeps_rare(rules, *data.item(bastad_sword)) && !keeps_rare(rules, *data.item(pick_axe)),
		"rare tier (d-202): great sword, war axe and flameberge reach keep_rare_min_price; long sword, bastad sword and the pick axe (a tool) do not");
	checks.expect(keeps_rare(rules, *data.item(chain_mail)) && keeps_rare(rules, *data.item(tower_shield)) && !keeps_rare(rules, *data.item(leather_armour))
		&& !keeps_rare(rules, *data.item(wood_shield)), "rare tier (HH-0770): armour has its own floor of 1000: chain mail and a tower shield keep, leather armour (500) and a wood shield do not");

	// A level 50 warrior with a bastad sword in both hands, long-sword skill 50
	bot_character warrior = level_one(data);
	warrior.level = 50;
	warrior.gender = 1;
	warrior.stats = stat_block{60, 40, 40, 10, 10, 10};
	warrior.max_load = data.max_load(50, 60);
	warrior.skill_mastery.fill(50);
	warrior.bag[0] = item_slot{.item_id = hb::shared::item::ItemId::Gold, .count = 1000};
	warrior.bag[1] = bag_item(data, bastad_sword, -1, true);
	const double held = weapon_rate(data.item(bastad_sword), warrior.stats.str);
	const double plain = weapon_rate(data.item(long_sword), warrior.stats.str);
	item_slot sharp_seven = bag_item(data, long_sword);
	sharp_seven.prefix_type = 7;
	sharp_seven.prefix_value = 7;
	item_slot sharp_one = sharp_seven;
	sharp_one.prefix_value = 1;
	bot_character carrying = warrior;
	carrying.bag[2] = sharp_seven;
	carrying.bag[3] = sharp_one;
	const auto verdicts = judge_bag(settings, data, carrying, supply_targets{}, {}, false);
	const auto verdict_of = [](const std::vector<bag_entry>& list, int slot)
	{
		const auto it = std::find_if(list.begin(), list.end(), [slot](const bag_entry& e) { return e.slot == slot; });
		return it == list.end() ? std::optional<bag_verdict>{} : std::optional<bag_verdict>{it->verdict};
	};
	const double seven_worth = plain * (1.0 + 7.0 / 5.0);
	const double one_worth = plain * (1.0 + 1.0 / 5.0);
	checks.expect(seven_worth > held * rules.weapon_margin && one_worth <= held * rules.weapon_margin && verdict_of(verdicts, 2) == bag_verdict::keep
		&& verdict_of(verdicts, 3) == bag_verdict::sell && gear_upgrade_slot(data, carrying, {}, rules, false) == 2,
		"rare tier (HH-0770): a +7 Sharp long sword (12 a hit against the bastad's 9) is worn; a +1 Sharp one under the margin is sold, not banked",
		std::format("bastad {:.2f}/s x {:.1f}, long sword {:.2f}/s: +7 worth {:.2f}, +1 worth {:.2f}", held, rules.weapon_margin, plain, seven_worth, one_worth));

	// A great sword over the floor that is no upgrade on its flameberge is banked; with the bank full it is sold
	bot_character flamed = warrior;
	flamed.bag[1] = bag_item(data, flameberge, -1, true);
	flamed.bag[2] = bag_item(data, great_sword);
	flamed.bag[2].prefix_type = 8;   // Strong
	flamed.bag[2].prefix_value = 3;
	flamed.bag[3] = bag_item(data, pick_axe);
	flamed.bag[3].prefix_type = 8;
	flamed.bag[3].prefix_value = 3;
	const auto banked = judge_bag(settings, data, flamed, supply_targets{}, {}, false);
	checks.expect(verdict_of(banked, 2) == bag_verdict::bank && verdict_of(banked, 3) == bag_verdict::sell,
		"rare tier (d-202): a Strong great sword it does not need is banked; a Strong pick axe (a tool, 500 gold) is sold");

	// A caster: a Special MS0 beats the plain MS0 it holds (cast chance, special_weight), and is kept to hold
	bot_character mage = warrior;
	mage.level = 40;
	mage.bag[1] = bag_item(data, wand, -1, true);
	mage.bag[2] = bag_item(data, wand);
	mage.bag[2].prefix_type = 10;
	mage.bag[2].prefix_value = 5;
	const auto mage_verdicts = judge_bag(settings, data, mage, supply_targets{}, {}, true);
	checks.expect(best_cast_gear(data, mage, {}, &rules) == 2 && best_cast_gear(data, mage, {}) == 1
		&& std::abs(cast_gear_worth(*data.item(wand), mage.bag[2], rules) - (casting_value(*data.item(wand)) + rules.special_weight * 15.0)) < 1e-9
		&& verdict_of(mage_verdicts, 2) == bag_verdict::keep && current_casting_value(data, mage, {}, &rules) > current_casting_value(data, mage, {}),
		"rare tier (HH-0770): a +5 Special wand (15% cast chance) beats the plain one a caster holds and is kept to hold");

	// The bank full: the rare great sword is sold, not left in the bag (a quest item still banks)
	bot_character full_bank = flamed;
	full_bank.max_bank_items = 1;
	full_bank.bank = {item_slot{.item_id = 91, .count = 1}};
	const auto full_verdicts = judge_bag(settings, data, full_bank, supply_targets{}, {}, false);
	checks.expect(!can_bank(settings, full_bank) && verdict_of(full_verdicts, 2) == bag_verdict::sell,
		"rare tier (HH-0770): with the bank full, the rare it would bank is sold rather than kept in the bag");

	// The bank read back: a +7 Sharp long sword in the bank is taken out to wear, a +1 one to sell, a Strong tower shield (a rare, and
	// no use under its two-hander) stays; each, once in the bag, gets a verdict other than bank (no withdraw and deposit ping-pong)
	item_slot strong_shield = bag_item(data, tower_shield);
	strong_shield.prefix_type = 8;
	strong_shield.prefix_value = 3;
	bot_character banker = warrior;
	banker.bank = {item_slot{.item_id = hb::shared::item::ItemId::Gold, .count = 500}, sharp_one, strong_shield, sharp_seven};
	const auto from_bank = judge_bank(settings, data, banker, {}, false);
	const bool bank_order = from_bank.size() == 2 && from_bank[0].slot == 3 && from_bank[0].verdict == bank_verdict::wear && from_bank[1].slot == 1
		&& from_bank[1].verdict == bank_verdict::sell;
	bool no_ping_pong = !from_bank.empty();
	for (const bank_entry& entry : from_bank)
	{
		bot_character after = banker;
		after.bag[5] = after.bank[static_cast<std::size_t>(entry.slot)];
		after.bank.erase(after.bank.begin() + entry.slot);
		const auto bag_verdict_now = verdict_of(judge_bag(settings, data, after, supply_targets{}, {}, false), 5);
		const bool consistent = entry.verdict == bank_verdict::wear ? bag_verdict_now == bag_verdict::keep : bag_verdict_now == bag_verdict::sell;
		no_ping_pong = no_ping_pong && consistent;
	}
	checks.expect(bank_order && no_ping_pong,
		"bank read-back (HH-0770): judge_bank takes out the +7 Sharp long sword to wear, then the +1 one to sell, and leaves gold and the rare tower shield; "
		"in the bag each is kept or sold, never banked again", std::format("{} entries", from_bank.size()));
	// A caster takes a Special wand out of the bank when it beats the wand it holds
	bot_character mage_banker = mage;
	mage_banker.bag[2] = {};
	mage_banker.bank = {mage.bag[2]};
	const auto mage_bank = judge_bank(settings, data, mage_banker, {}, true);
	checks.expect(mage_bank.size() == 1 && mage_bank[0].verdict == bank_verdict::wear && judge_bank(settings, data, mage_banker, {}, false).empty(),
		"bank read-back (HH-0770): a caster takes out a Special wand that beats the one it holds; a warrior leaves it (a rare at 1000 gold)");

	// Broken items: armour worse than the worn piece is dropped, not stuck in the bag; armour for a bare place is kept for the blacksmith
	int mail = 0;
	int scale = 0;
	for (const auto& [chain_id, scale_id] : {std::pair{456, 457}, std::pair{476, 477}})
	{
		if (data.item(chain_id) && data.item(scale_id) && can_wear(*data.item(chain_id), warrior) && can_wear(*data.item(scale_id), warrior))
		{
			mail = chain_id;
			scale = scale_id;
			break;
		}
	}
	if (mail == 0)
	{
		checks.expect(false, "broken items (HH-0770): a chain mail and a scale mail the warrior can wear");
		return;
	}
	bot_character worn_mail = warrior;
	worn_mail.bag[2] = bag_item(data, mail, -1, true);
	worn_mail.bag[3] = bag_item(data, scale, 0);   // broken
	worn_mail.bag[4] = bag_item(data, long_sword, 0);   // broken, worse than the bastad sword
	const auto worn_verdicts = judge_bag(settings, data, worn_mail, supply_targets{}, {}, false);
	bot_character bare = warrior;
	bare.bag[3] = bag_item(data, mail, 0);   // a broken chain mail and nothing on its body
	const auto bare_verdicts = judge_bag(settings, data, bare, supply_targets{}, {}, false);
	checks.expect(verdict_of(worn_verdicts, 3) == bag_verdict::drop && verdict_of(worn_verdicts, 4) == bag_verdict::drop
		&& emptiable_slots(settings, worn_mail, worn_verdicts) == 2 && gear_repair_target(settings, data, worn_mail, {}, false, {}) == -1
		&& verdict_of(bare_verdicts, 3) == bag_verdict::keep && gear_repair_target(settings, data, bare, {}, false, {}) == 3
		&& gear_repair_target(settings, data, bare, {}, false, {3}) == -1,
		"broken items (HH-0770): a broken scale mail under a worn chain mail and a broken weaker sword are dropped (an errand empties them); a broken "
		"chain mail with nothing on the body is kept for the blacksmith to repair");
	item_slot broken_rare = flamed.bag[2];
	broken_rare.durability = 0;
	bot_character rare_broken = flamed;
	rare_broken.bag[2] = broken_rare;
	checks.expect(verdict_of(judge_bag(settings, data, rare_broken, supply_targets{}, {}, false), 2) == bag_verdict::keep
		&& gear_repair_target(settings, data, rare_broken, {}, false, {}) == 2,
		"broken items (HH-0770): a broken rare great sword is repaired (then banked), not dropped");
	checks.expect(attribute_note(sharp_seven) == " [Sharp 7]" && attribute_note(item_slot{.item_id = 1, .prefix_type = 8, .prefix_value = 3, .secondary_type = 2,
		.secondary_value = 5}) == " [Strong 3, HittingProb 5]" && attribute_note(bag_item(data, 1)).empty(),
		"logs (HH-0770): an item's attributes are named with their values; a plain item adds nothing");

	// Review fixes (HH-0770). A quest item banks even with the bank full (the rare beside it is sold)
	constexpr int stone_piece = 868;
	if (const item_info* stone = data.item(stone_piece))
	{
		errand_settings quest_rules = settings;
		if (!is_special_item(quest_rules.loot, *stone)) quest_rules.loot.special_items.push_back(stone->name);
		bot_character quest_full = full_bank;
		quest_full.bag[4] = item_slot{.item_id = stone_piece, .count = 1};
		const auto quest_verdicts = judge_bag(quest_rules, data, quest_full, supply_targets{}, {}, false);
		checks.expect(!can_bank(quest_rules, quest_full) && verdict_of(quest_verdicts, 4) == bag_verdict::bank && verdict_of(quest_verdicts, 2) == bag_verdict::sell,
			"review (HH-0770): with the bank full a quest item is still banked, never sold or dropped; the rare beside it is sold");
		bot_character quest_broken = warrior;
		quest_broken.bag[4] = item_slot{.item_id = stone_piece, .count = 1, .durability = 0};
		checks.expect(verdict_of(judge_bag(quest_rules, data, quest_broken, supply_targets{}, {}, false), 4) == bag_verdict::bank,
			"review (HH-0770): a quest item at durability 0 is banked, not dropped as broken");
	}
	else checks.expect(false, "review (HH-0770): the ancient stone piece is in the game data");

	// The withdrawal caps act_withdraw applies (withdraw_room): max_withdraw_items less the asked, and the bag's room past withdraw_free_slots
	const int bag_free = static_cast<int>(warrior.bag.size()) - warrior.bag_used();
	bot_character tight = warrior;
	for (std::size_t i = 2; static_cast<int>(tight.bag.size()) - tight.bag_used() > settings.withdraw_free_slots + 1 && i < tight.bag.size(); ++i)
	{
		tight.bag[i] = bag_item(data, wood_shield);
	}
	bot_character full_room = tight;
	for (std::size_t i = 2; i < full_room.bag.size(); ++i)
	{
		if (full_room.bag[i].empty())
		{
			full_room.bag[i] = bag_item(data, wood_shield);
			break;
		}
	}
	errand_settings no_withdraw = settings;
	no_withdraw.max_withdraw_items = 0;
	const int cap = settings.max_withdraw_items;
	checks.expect(withdraw_room(settings, warrior, 0) == std::min(cap, bag_free - settings.withdraw_free_slots) && withdraw_room(settings, warrior, cap) == 0
		&& withdraw_room(settings, warrior, cap + 5) == 0 && (cap < 1 || withdraw_room(settings, warrior, cap - 1) == 1)
		&& withdraw_room(settings, tight, 0) == std::min(cap, 1) && withdraw_room(settings, full_room, 0) == 0 && withdraw_room(no_withdraw, warrior, 0) == 0,
		"withdraw caps (HH-0770): at most max_withdraw_items an errand, and only while the bag keeps withdraw_free_slots free; 0 turns it off",
		std::format("room {} of {} free, tight {}, full {}", withdraw_room(settings, warrior, 0), bag_free, withdraw_room(settings, tight, 0),
			withdraw_room(settings, full_room, 0)));

	// An equip the server refused is remembered by item and attributes: judge_bank never takes it out to wear again
	bot_character refused_banker = banker;
	refused_banker.unequippable = {sharp_seven};
	const auto refused_bank = judge_bank(settings, data, refused_banker, {}, false);
	bot_character refused_mage = mage_banker;
	refused_mage.unequippable = {mage.bag[2]};
	item_slot sharp_six = sharp_seven;
	sharp_six.prefix_value = 6;
	checks.expect(std::none_of(refused_bank.begin(), refused_bank.end(), [](const bank_entry& e) { return e.verdict == bank_verdict::wear; })
		&& judge_bank(settings, data, refused_mage, {}, true).empty() && same_item(sharp_seven, banker.bank[3]) && !same_item(sharp_seven, sharp_six)
		&& !remembered(refused_banker.unequippable, sharp_six),
		"review (HH-0770): an item the server refused to equip is not taken out of the bank to wear (warrior or caster); the memory matches item and attributes",
		std::format("{} entries", refused_bank.size()));

	// A drop the server refused is remembered: judge_bag keeps it and the errand no longer counts it as room
	bot_character undroppable = worn_mail;
	undroppable.undroppable = {worn_mail.bag[3]};
	const auto kept_verdicts = judge_bag(settings, data, undroppable, supply_targets{}, {}, false);
	bot_character after_drops = worn_mail;
	after_drops.bag[4] = {};   // the server erased the sword and kept the scale mail
	const auto refused_drops = drops_refused(after_drops, {{3, worn_mail.bag[3]}, {4, worn_mail.bag[4]}, {5, sharp_seven}});
	checks.expect(verdict_of(kept_verdicts, 3) == bag_verdict::keep && verdict_of(kept_verdicts, 4) == bag_verdict::drop
		&& emptiable_slots(settings, undroppable, kept_verdicts) == 1 && refused_drops.size() == 1 && same_item(refused_drops[0], worn_mail.bag[3]),
		"review (HH-0770): a drop the server refused is kept (not dropped again, not counted as room); a slot still holding it after the stop is the refusal",
		std::format("{} refused", refused_drops.size()));

	// Trade never offers an item judge_bag drops
	bot_config trade_config;
	trade_config.errands = settings;
	checks.expect(!pick_sale(trade_config, data, worn_mail, build_kind::warrior, supply_targets{}, {})
		&& !still_for_sale(trade_config, data, worn_mail, build_kind::warrior, supply_targets{}, {}, 3)
		&& !still_for_sale(trade_config, data, worn_mail, build_kind::warrior, supply_targets{}, {}, 4),
		"review (HH-0770): a broken item judge_bag drops is never offered for trade");

	// The plan's withdrawal covers the gear's repairs
	const item_info* mail_info = data.item(mail);
	checks.expect(mail_info && gear_repair_cost(settings, data, bare, {}, false) == std::max(0, repair_price(*mail_info, 0)) && gear_repair_cost(settings, data, warrior, {}, false) == 0,
		"review (HH-0770): gear_repair_cost is the repair of the broken chain mail it would wear, 0 with nothing to repair",
		std::format("{} gold", gear_repair_cost(settings, data, bare, {}, false)));
}

static void check_errand_trigger(check_list& checks, const game_data& data, const errand_settings& settings)
{
	errand_state state;
	state.free_slots = 30;
	state.gold = 500;
	state.supply_price = 10;
	checks.expect(errand_due(settings, state).score == 0.0, "errand trigger: nothing due with room, supplies and a whole weapon");
	state.free_slots = settings.bag_full_free_slots;
	state.sellable = settings.min_sellable_full;
	const errand_call full = errand_due(settings, state);
	checks.expect(full.urgent && full.score == settings.score_bag_full && full.reason == "bag full", "errand trigger: a full bag with loot is urgent");
	state.sellable = settings.min_sellable_full - 1;
	checks.expect(!errand_due(settings, state).urgent, "errand trigger: a full bag with nothing to sell is no errand (it could not fix it)");
	state = {};
	state.free_slots = 30;
	state.weapon_broken = true;
	state.fix_price = 12;
	state.gold = 5;
	checks.expect(errand_due(settings, state).score == 0.0, "errand trigger: a broken weapon it cannot pay to fix is no errand");
	state.gold = 50;
	checks.expect(errand_due(settings, state).urgent && errand_due(settings, state).reason == "weapon broken", "errand trigger: a broken weapon, no spare, is urgent");
	state.spare_weapon = true;
	checks.expect(!errand_due(settings, state).urgent, "errand trigger: a spare weapon makes a broken one no hurry");
	state = {};
	state.free_slots = 30;
	state.out_of_supplies = true;
	state.supply_price = 10;
	state.gold = 50;
	const errand_call supplies = errand_due(settings, state);
	checks.expect(!supplies.urgent && supplies.score == settings.score_out_of_supplies, "errand trigger: out of potions or food, not urgent");
	state.no_potions = true;
	state.health_price = 10;
	const errand_call bare = errand_due(settings, state);
	checks.expect(bare.urgent && bare.score == settings.score_no_potions && bare.reason == "no health potions" && bare.score > settings.score_out_of_supplies,
		"errand trigger: no health potion at all with gold for one is urgent and outranks the routine restock (HH-0737)");
	state.gold = 5;
	checks.expect(!errand_due(settings, state).urgent, "errand trigger: no health potion and no gold for one is no urgent errand");
	state.gold = 50;
	state.no_potions = false;
	state.health_price = 0;
	state.weapon_wear = (settings.repair_below_share + settings.repair_urgent_share) / 2;
	checks.expect(errand_due(settings, state).reason == "out of supplies", "errand trigger: the strongest reason wins");
	state.out_of_supplies = false;
	const errand_call worn = errand_due(settings, state);
	checks.expect(worn.reason == "weapon worn" && !worn.urgent, "errand trigger: a weapon below the repair share is a repair visit, not urgent (HH-0731)");
	state.weapon_wear = settings.repair_below_share;
	checks.expect(errand_due(settings, state).score == 0.0, "errand trigger: a weapon at the repair share is not yet due (HH-0731)");
	state.weapon_wear = settings.repair_urgent_share / 2;
	const errand_call nearly = errand_due(settings, state);
	checks.expect(nearly.reason == "weapon worn" && nearly.urgent, "errand trigger: a weapon below the urgent share is urgent (HH-0731)");
	state.fix_price = 80;
	checks.expect(errand_due(settings, state).score == 0.0, "errand trigger: a worn weapon it cannot pay to repair is no errand (HH-0731)");
	// 100 gold, a repair of 80 and supplies of 60: the counter would decline a merely worn weapon, so the trigger plans no trip; a nearly broken one is paid from all
	state.gold = 100;
	state.fix_price = 80;
	state.supplies = 60;
	state.weapon_wear = (settings.repair_below_share + settings.repair_urgent_share) / 2;
	const errand_call declined = errand_due(settings, state);
	state.weapon_wear = settings.repair_urgent_share / 2;
	const errand_call paid = errand_due(settings, state);
	state.supplies = 10;
	state.weapon_wear = (settings.repair_below_share + settings.repair_urgent_share) / 2;
	checks.expect(declined.score == 0.0 && paid.urgent && paid.reason == "weapon worn" && errand_due(settings, state).reason == "weapon worn"
		&& can_afford_repair(100, 80, 60, false) && !can_afford_repair(100, 80, 60, true) && can_afford_repair(140, 80, 60, true),
		"errand trigger: a worn weapon is no trip when its repair would eat the supplies' gold, the one affordability rule the counter shares (HH-0731)");
	state = {};
	state.free_slots = 30;
	state.out_of_supplies = true;
	state.starving = true;
	state.supply_price = 5;
	state.food_price = 5;
	state.gold = 4;
	checks.expect(errand_due(settings, state).score == 0.0, "errand trigger: starving with no gold for food is no errand");
	state.gold = 5;
	const errand_call starving = errand_due(settings, state);
	checks.expect(starving.urgent && starving.reason == "starving" && starving.score == settings.score_starving,
		"errand trigger: starving with no food is urgent (the hunt stops for it)");
	state.food_run_failed = true;
	const errand_call held = errand_due(settings, state);
	checks.expect(held.reason == "starving" && !held.urgent
		&& !errand_may_start(settings, held, 100 * 60000, 100 * 60000 - (settings.urgent_spacing_minutes + 1) * 60000, std::nullopt, 0)
		&& errand_may_start(settings, held, 100 * 60000, 100 * 60000 - (settings.spacing_minutes + 1) * 60000, std::nullopt, 0),
		"errand trigger: after a trip that bought no food, starving waits the normal spacing, not the urgent one");

	// Back-off: a non-urgent errand waits the spacing, any errand the failure back-off
	const bot_time minute = 60000;
	const bot_time now = 100 * minute;
	checks.expect(errand_may_start(settings, supplies, now, std::nullopt, std::nullopt, 0)
		&& !errand_may_start(settings, supplies, now, now - minute, std::nullopt, 0)
		&& errand_may_start(settings, supplies, now, now - (settings.spacing_minutes + 1) * minute, std::nullopt, 0)
		&& errand_may_start(settings, full, now, now - (settings.urgent_spacing_minutes + 1) * minute, std::nullopt, 0)
		&& (settings.urgent_spacing_minutes == 0 || !errand_may_start(settings, full, now, now - 10, std::nullopt, 0))
		&& !errand_may_start(settings, full, now, std::nullopt, now - minute, 0)
		&& !errand_may_start(settings, errand_call{settings.min_score / 2, false, "x"}, now, std::nullopt, std::nullopt, 0),
		"errand trigger: spacing for the non-urgent, back-off after a failure, the minimum score");

	// HH-0769 (Corwyn, 2026-12-08): a full restock at 18:34:44, the one recall scroll read at 18:35:58, the next plan at 18:38:34 (230 s
	// on) held the errand for the whole 15 min spacing. Out of supplies has its own spacing, until errands in a row end still short
	const bot_time corwyn_end = now - 230000;
	checks.expect(supplies.supplies && !full.supplies && settings.supplies_spacing_minutes < settings.spacing_minutes
		&& errand_may_start(settings, supplies, now, corwyn_end, std::nullopt, 0)
		&& !errand_may_start(settings, supplies, now, now - 10, std::nullopt, 0)
		&& !errand_may_start(settings, supplies, now, corwyn_end, std::nullopt, settings.supplies_short_limit)
		&& errand_may_start(settings, supplies, now, now - (settings.spacing_minutes + 1) * minute, std::nullopt, settings.supplies_short_limit)
		&& !errand_may_start(settings, supplies, now, corwyn_end, now - minute, 0),
		"errand trigger (HH-0769): out of supplies 230 s after a full errand may start (supplies_spacing_minutes), not 10 ms after one; after "
		"supplies_short_limit errands in a row that ended still short it waits spacing_minutes, and a failure's back-off still holds it");
	errand_settings no_soon = settings;
	no_soon.supplies_short_limit = 0;
	checks.expect(!errand_may_start(no_soon, supplies, now, corwyn_end, std::nullopt, 0), "errand trigger (HH-0769): a short limit of 0 always waits spacing_minutes");

	// HH-0769: the supplies are budgeted first. Corwyn's plan: supplies ~95, 1693 carried + 12370 banked, greed 0.6, magic_wand_ms10 2500
	const std::int64_t reserve = supply_reserve(settings, 95);
	const std::int64_t wand_budget = weapon_budget(settings, 1693 + 12370, 95, 0.6);
	const std::int64_t planned = reserve + 2500;
	const std::int64_t after_withdrawal = 1693 + 1417;   // the bank slot it took for the shortfall of planned - 1693
	const std::int64_t at_smith = smith_budget(settings, wand_budget, after_withdrawal, 95, 0);
	checks.expect(reserve == 95 + settings.supply_keep_gold && supply_reserve(settings, 0) == 0 && wand_budget >= 2500 && planned - 1693 <= 1417
		&& at_smith >= 2500 && after_withdrawal - 2500 >= reserve,
		"errand budget (HH-0769): the reserve is the supplies and supply_keep_gold; the withdrawal covers it and the wand, and the smith leaves it for the shop",
		std::format("reserve {}, weapon budget {}, planned {}, smith {}", reserve, wand_budget, planned, at_smith));
	checks.expect(smith_budget(settings, wand_budget, 1693, 95, 0) == 1693 - reserve && smith_budget(settings, wand_budget, 1693, 95, 0) < 2500
		&& smith_budget(settings, wand_budget, 100, 95, 0) == 0 && smith_budget(settings, 300, 5000, 95, 0) == 300,
		"errand budget (HH-0769): with no withdrawal the smith may spend only what the reserve leaves (the 2500 wand is skipped), nothing when the "
		"reserve takes it all, and never past the plan's weapon budget");

	// From a character: a starter with a broken dagger and gold
	bot_character character = level_one(data);
	character.skill_mastery[7] = 7;
	character.bag[0] = item_slot{.item_id = hb::shared::item::ItemId::Gold, .count = 100};
	character.bag[1] = bag_item(data, 1, 0);
	const supply_targets targets = supply_targets_for(settings, build_kind::warrior, 0.5, 1);
	const errand_state seen = errand_state_of(settings, data, character, targets, {}, false);
	checks.expect(seen.weapon_broken && !seen.spare_weapon && seen.out_of_supplies && seen.fix_price == repair_price(*data.item(1), 0)
		&& errand_due(settings, seen).urgent, "errand trigger: a broken starter dagger sends it to town",
		std::format("fix {} gold, supplies from {}", seen.fix_price, seen.supply_price));
	checks.expect(repair_target(data, character, settings.repair_below_share) == 1, "errand repair: the broken weapon is the one to repair");
	{
		item_slot dagger = character.bag[1];
		const item_info* info = data.item(dagger.item_id);
		const int whole = info ? info->durability : 1;
		const int edge = static_cast<int>(whole * settings.repair_urgent_share);
		dagger.durability = std::clamp(edge + 1, 1, whole);
		const bool above = past_urgent_wear(data, dagger, settings);
		dagger.durability = std::clamp(edge - 1, 1, whole);
		const bool below = past_urgent_wear(data, dagger, settings);
		checks.expect(past_urgent_wear(data, character.bag[1], settings) && below && !above,
			"errand repair: a broken or nearly broken weapon spends all the gold, a merely worn one only what is past the supplies (HH-0731)");
	}
	// A bold bot well stocked in all but a recall scroll is out of supplies for it alone (HH-0737); with the scroll it is not
	supply_targets recall_only{};
	recall_only.recall = 1;
	const errand_state scrollless = errand_state_of(settings, data, character, recall_only, {}, false);
	checks.expect(scrollless.out_of_supplies && !scrollless.no_potions, "errand trigger: a missing recall scroll counts as out of supplies",
		std::format("supplies from {} gold", scrollless.supply_price));
	const bool bare_bag = errand_left_without_potions(data, character);
	character.bag[20] = bag_item(data, 91);
	const bool stocked_bag = errand_left_without_potions(data, character);
	character.bag[20] = {};
	checks.expect(bare_bag && !stocked_bag, "errand backoff: an errand that ends with no health potion counts as a failure, one with a potion does not (HH-0737)");
	const errand_state potionless = errand_state_of(settings, data, character, targets, {}, false);
	checks.expect(potionless.no_potions && potionless.health_price > 0 && potionless.health_price == cheapest_price(data, character, item_use::health),
		"errand trigger: no health potion in the bag sets no_potions and the potion's price");
	character.hunger = settings.starving_hunger;
	const errand_state hungry = errand_state_of(settings, data, character, targets, {}, false);
	character.hunger = settings.starving_hunger + 1;
	const errand_state fed = errand_state_of(settings, data, character, targets, {}, false);
	checks.expect(hungry.starving && hungry.food_price > 0 && !fed.starving && hungry.supply_price > 0 && hungry.supply_price <= hungry.food_price,
		"errand trigger: no food at starving_hunger is starving; the supply price is the cheaper of what it lacks",
		std::format("food {} gold, supplies from {}", hungry.food_price, hungry.supply_price));
}

static void check_errand_parser(check_list& checks, const game_data& data)
{
	bot_character character;
	character_parser parser(character, data, "brain-check");
	const auto feed = [&parser](const std::vector<char>& message) { parser.apply(message.data(), message.size()); };
	std::vector<char> shop;
	hb::net::PacketShopResponseHeader header{};
	header.header.msg_id = MSGID_RESPONSE_SHOP_CONTENTS;
	header.npcConfigId = errand_keeper::blacksmith;
	header.shopId = 2;
	header.itemCount = 2;
	append(shop, header);
	append(shop, hb::net::PacketShopItem{1, 0});
	append(shop, hb::net::PacketShopItem{23, 1});
	feed(shop);
	checks.expect(character.shop_npc == errand_keeper::blacksmith && character.shop_items == std::vector<std::pair<int, int>>{{1, 0}, {23, 1}}
		&& character.shop_replies == 1, "errand parser: the shop list");
	shop.pop_back();
	feed(shop);
	checks.expect(character.shop_replies == 1, "errand parser: a short shop list is ignored");

	character.bag[3] = bag_item(data, 1, 0);
	auto quote = notify<hb::net::PacketNotifyRepairQuote>(net::Notify::RepairItemPrice);
	quote.item_index = 3;
	quote.price = 12;
	feed(packet_bytes(quote));
	auto repaired = notify<hb::net::PacketNotifyItemRepaired>(net::Notify::ItemRepaired);
	repaired.item_id = 3;
	repaired.life = 300;
	feed(packet_bytes(repaired));
	checks.expect(character.repair_quote_slot == 3 && character.repair_quote_price == 12 && character.repair_quotes == 1
		&& character.bag[3].durability == 300 && character.items_repaired == 1 && !character.bag[3].equipped,
		"errand parser: a repair quote, then the repair (the weapon stays off)");
	auto trained = notify<hb::net::PacketNotifySkillTrainSuccess>(net::Notify::SkillTrainSuccess);
	trained.skill_num = 8;
	trained.skill_level = 20;
	feed(packet_bytes(trained));
	checks.expect(character.skill_mastery[8] == 20 && character.skills_trained == 1, "errand parser: a manual sets its skill");
}

static void check_carried_reviews(check_list& checks)
{
	// HH-0664 review 1: a rise in the target's hits is its own only when it swung since the last and nobody else hits it
	checks.expect(own_landed_hit(5, 4, false) && !own_landed_hit(5, 5, false) && !own_landed_hit(6, 4, true),
		"own landed hit: swung since the last rise, nobody else hitting");
	// HH-0664 review 2: a weapon that wore out on its first counted hit was worn, not refused
	checks.expect(equip_worn_in(true, 299, 300) && equip_worn_in(false, 0, 1) && !equip_worn_in(true, 300, 300) && !equip_worn_in(false, 120, 300),
		"equip watch: wear confirms, a break on the hit confirms, no wear or a release does not");
	// HH-0664 review 3: refusals are kept by (slot, item id); a refilled slot may be tried
	bot_character character;
	character.bag[2].item_id = 1;
	character.bag[4].item_id = 8;
	checks.expect(refused_slots(character, {{2, 1}, {4, 1}, {60, 1}}) == std::vector<int>{2}, "refused equips: only slots still holding the refused item");
	using hb::shared::item::EquipPos;
	const auto displaces = [](EquipPos a, EquipPos b) { return equip_displaces(static_cast<int>(a), static_cast<int>(b)); };
	checks.expect(displaces(EquipPos::RightHand, EquipPos::RightHand) && displaces(EquipPos::TwoHand, EquipPos::LeftHand)
		&& displaces(EquipPos::RightHand, EquipPos::TwoHand) && displaces(EquipPos::FullBody, EquipPos::Leggings)
		&& displaces(EquipPos::Body, EquipPos::FullBody) && !displaces(EquipPos::RightHand, EquipPos::LeftHand) && !displaces(EquipPos::Head, EquipPos::Boots),
		"equip displaces: same place, two hands and hands, a robe and armour pieces");
}

static void check_errand_config(check_list& checks, const std::filesystem::path& config_dir)
{
	// d-167: a bad errand key fails the load, naming the key; a scratch folder of the config folder, removed afterwards
	const std::filesystem::path dir = config_dir / "brain-check-config";
	std::error_code ec;
	std::filesystem::create_directories(dir, ec);
	{
		std::ofstream out(dir / "bots.json", std::ios::binary | std::ios::trunc);
		out << "{\"errands\": {\"upgrade_margin\": 0.5, \"min_score\": 2.0, \"browse_min_ms\": 9000, \"browse_max_ms\": 1000}}\n";
	}
	const auto bad = load_or_create_config(dir);
	{
		std::ofstream out(dir / "bots.json", std::ios::binary | std::ios::trunc);
		out << "{\"errands\": {\"upgrade_margin\": 1.5, \"health_base\": 6}}\n";
	}
	const auto good = load_or_create_config(dir);
	{
		std::ofstream out(dir / "bots.json", std::ios::binary | std::ios::trunc);
		out << "{\"errands\": {\"repair_urgent_share\": 0.6, \"repair_below_share\": 0.5}}\n";
	}
	const auto crossed = load_or_create_config(dir);
	{
		std::ofstream out(dir / "bots.json", std::ios::binary | std::ios::trunc);
		out << "{\"errands\": {\"repair_below_share\": 0.4, \"repair_opportunistic_share\": 0.3}}\n";
	}
	const auto backwards = load_or_create_config(dir);
	{
		std::ofstream out(dir / "bots.json", std::ios::binary | std::ios::trunc);
		out << "{\"errands\": {\"repair_below_share\": 0.2, \"repair_opportunistic_share\": 0.6, \"repair_urgent_share\": 0.05}}\n";
	}
	const auto repair_keys = load_or_create_config(dir);
	const auto load_text = [&dir](std::string_view text)
	{
		{
			std::ofstream out(dir / "bots.json", std::ios::binary | std::ios::trunc);
			out << text << '\n';
		}
		return load_or_create_config(dir);
	};
	const auto supply_keys = load_text("{\"errands\": {\"supplies_spacing_minutes\": 5, \"supplies_short_limit\": 3}}");
	const auto bad_supply_spacing = load_text("{\"errands\": {\"supplies_spacing_minutes\": -1}}");
	const auto bad_short_limit = load_text("{\"errands\": {\"supplies_short_limit\": 11}}");
	checks.expect(supply_keys && supply_keys->errands.supplies_spacing_minutes == 5 && supply_keys->errands.supplies_short_limit == 3 && !bad_supply_spacing
		&& !bad_short_limit && good && good->errands.supplies_spacing_minutes == 2 && good->errands.supplies_short_limit == 1,
		"errand config (HH-0769): supplies_spacing_minutes (default 2) and supplies_short_limit (default 1) are read; -1 minutes or a limit over 10 fails the load");
	// The good file predates the hunger keys: a bots.json without them loads with their defaults (an existing file is never rewritten)
	const errand_settings defaults;
	checks.expect(!backwards && repair_keys && repair_keys->errands.repair_opportunistic_share == 0.6 && repair_keys->errands.repair_below_share == 0.2,
		"errand config: an opportunistic repair share below the trip share fails the load; the repair keys are read (HH-0731)");
	checks.expect(!bad && !crossed && good && good->errands.upgrade_margin == 1.5 && good->errands.health_base == 6
		&& good->errands.min_score == defaults.min_score && good->errands.supply_keep_gold == defaults.supply_keep_gold
		&& good->errands.starving_hunger == defaults.starving_hunger,
		"errand config: a key out of range or a worn share above the repair share fails the load; good keys are read, missing ones keep their defaults");
	// HH-0770: the bank read-back's keys, written on a first run with their defaults
	const auto withdraw_keys = load_text("{\"errands\": {\"max_withdraw_items\": 6, \"withdraw_free_slots\": 4}}");
	const auto bad_withdraw = load_text("{\"errands\": {\"max_withdraw_items\": 21}}");
	const auto bad_withdraw_room = load_text("{\"errands\": {\"withdraw_free_slots\": -1}}");
	std::filesystem::remove(dir / "bots.json", ec);
	const auto first_run = load_or_create_config(dir);
	std::string written;
	{
		std::ifstream in(dir / "bots.json", std::ios::binary);
		written.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
	}
	checks.expect(first_run && first_run->errands.max_withdraw_items == 3 && first_run->errands.withdraw_free_slots == 2
		&& written.find("\"max_withdraw_items\": 3") != std::string::npos && written.find("\"withdraw_free_slots\": 2") != std::string::npos
		&& withdraw_keys && withdraw_keys->errands.max_withdraw_items == 6 && withdraw_keys->errands.withdraw_free_slots == 4 && !bad_withdraw && !bad_withdraw_room,
		"errand config (HH-0770): a first run writes max_withdraw_items 3 and withdraw_free_slots 2, tuned ones are read; 21 items or -1 slots fails the load");
	std::filesystem::remove(dir / "bots.json", ec);
	std::filesystem::remove(dir, ec);
}

static void check_gait(check_list& checks)
{
	// HH-0675 (d-171): run by default, walk only where a player would
	movement_settings settings;
	settings.arrive_walk_steps = {2, 2};
	settings.approach_walk_tiles = {1, 1};
	gait_profile profile;
	profile.stop_sp_share = 0.2;
	profile.resume_sp_share = 0.5;
	profile.stroll_walk_chance = 1.0;
	const gait_body rested{.sp = 80, .max_sp = 100};

	gait_chooser chooser(settings, profile, 1);
	chooser.start_task(travel_pace::travel);
	const gait travel = chooser.choose(rested, 10);
	gait_body hidden = rested;
	hidden.invisible = true;
	const gait invisible = chooser.choose(hidden, 10);
	chooser.start_task(travel_pace::sneak);
	const gait sneak = chooser.choose(rested, 10);
	checks.expect(travel == gait::run && invisible == gait::walk && sneak == gait::walk, "gait: a bot runs by default, walks while invisible or sneaking",
		std::format("travel {}, invisible {}, sneak {}", gait_name(travel), gait_name(invisible), gait_name(sneak)));

	// Hysteresis: runs down to the stop share, walks until the resume share, then runs again
	chooser.start_task(travel_pace::travel);
	std::string trail;
	for (const int sp : {30, 19, 40, 49, 50, 25})
	{
		trail += std::format("{}{}:{}", trail.empty() ? "" : " ", sp, gait_name(chooser.choose({.sp = sp, .max_sp = 100}, 10)));
	}
	checks.expect(trail == "30:run 19:walk 40:walk 49:walk 50:run 25:run", "gait: SP hysteresis stops below the stop share and starts from the resume share", trail);

	// A flight runs into the reserve and while invisible, never at 0 SP (the server would walk it)
	chooser.start_task(travel_pace::travel);
	const gait tired = chooser.choose({.sp = 10, .max_sp = 100}, 10);
	chooser.start_task(travel_pace::flee);
	const gait flee_tired = chooser.choose({.sp = 10, .max_sp = 100}, 10);
	const gait flee_hidden = chooser.choose({.sp = 10, .max_sp = 100, .invisible = true}, 10);
	const gait flee_empty = chooser.choose({.sp = 0, .max_sp = 100}, 10);
	checks.expect(tired == gait::walk && flee_tired == gait::run && flee_hidden == gait::run && flee_empty == gait::walk,
		"gait: a flight runs on the reserve and while invisible, walks at 0 SP");

	// The last steps of an arrival or an approach, and a walked stroll
	chooser.start_task(travel_pace::arrive);
	const bool arrive = chooser.choose(rested, 3) == gait::run && chooser.choose(rested, 2) == gait::walk && chooser.choose(rested, 1) == gait::walk;
	chooser.start_task(travel_pace::approach);
	const bool approach = chooser.choose(rested, 2) == gait::run && chooser.choose(rested, 1) == gait::walk;
	chooser.start_task(travel_pace::stroll);   // stroll_walk_max_tiles 8: a long walked stroll runs, then walks its end
	const bool stroll_walked = chooser.choose(rested, 9) == gait::run && chooser.choose(rested, 8) == gait::walk;
	profile.stroll_walk_chance = 0.0;
	gait_chooser runner(settings, profile, 1);
	runner.start_task(travel_pace::stroll);
	const bool stroll_run = runner.choose(rested, 10) == gait::run;
	const bool unknown_max = runner.choose({.sp = 5, .max_sp = 0}, 10) == gait::run && runner.choose({.sp = 0, .max_sp = 0}, 10) == gait::walk;
	checks.expect(arrive && approach && stroll_walked && stroll_run && unknown_max,
		"gait: the last steps into a door or up to a target are walked, a stroll's end by its chance; an unknown maximum runs while SP lasts");

	// The habits: inside the ranges, the same every run, a cautious bot keeping more back
	movement_settings defaults;
	defaults.run_stop_sp_share = {0.10, 0.25};   // a keep-back range: the defaults keep none (HH-0718, below)
	defaults.run_resume_sp_share = {0.35, 0.60};
	const gait_profile bold = gait_profile::from_seed(7, 1, 0.0, defaults);
	const gait_profile careful = gait_profile::from_seed(7, 1, 1.0, defaults);
	const gait_profile again = gait_profile::from_seed(7, 1, 1.0, defaults);
	const auto inside = [](const gait_profile& p, const movement_settings& s)
	{
		return p.stop_sp_share >= s.run_stop_sp_share.min && p.stop_sp_share <= s.run_stop_sp_share.max && p.resume_sp_share >= s.run_resume_sp_share.min
			&& p.resume_sp_share <= s.run_resume_sp_share.max && p.stroll_walk_chance >= s.stroll_walk_chance.min && p.stroll_walk_chance <= s.stroll_walk_chance.max;
	};
	checks.expect(inside(bold, defaults) && inside(careful, defaults) && careful.stop_sp_share > bold.stop_sp_share
		&& careful.stop_sp_share == again.stop_sp_share && careful.resume_sp_share == again.resume_sp_share,
		"gait: habits fall in the bots.json ranges, repeat for an account, and caution keeps more SP back", careful.describe());

	// HH-0718 (d-190): the defaults run until the SP is gone, with no tired pause and no walked last steps
	const movement_settings plain;
	const gait_profile runner_habits = gait_profile::from_seed(7, 1, 1.0, plain);
	gait_chooser plain_chooser(plain, runner_habits, 1);
	plain_chooser.start_task(travel_pace::travel);
	const bool last_sp = plain_chooser.choose({.sp = 1, .max_sp = 100}, 10) == gait::run && plain_chooser.choose({.sp = 0, .max_sp = 100}, 10) == gait::walk
		&& plain_chooser.choose({.sp = 1, .max_sp = 100}, 10) == gait::run && !plain_chooser.tired();
	plain_chooser.start_task(travel_pace::arrive);
	const bool arrive_runs = plain_chooser.choose(rested, 1) == gait::run;
	plain_chooser.start_task(travel_pace::approach);
	const bool approach_runs = plain_chooser.choose(rested, 1) == gait::run;
	checks.expect(plain.run_stop_sp_share.max == 0.0 && runner_habits.stop_sp_share == 0.0 && last_sp && arrive_runs && approach_runs,
		"gait: by default a bot runs down to its last SP, walks only at 0 SP and runs again at 1, and runs to the door and the target (HH-0718)", runner_habits.describe());
}

static void check_failed_goals(check_list& checks)
{
	failed_goals goals(5000);
	goals.remember("arefarm", {190, 23}, 1000);
	const bool held = goals.contains("arefarm", {190, 23}, 5999);
	const bool expired = !goals.contains("arefarm", {190, 23}, 6000);
	const bool other = !goals.contains("arefarm", {190, 22}, 2000) && !goals.contains("aresden", {190, 23}, 2000);
	goals.remember("arefarm", {190, 23}, 4000);   // again: the time starts over
	const bool renewed = goals.contains("arefarm", {190, 23}, 8000) && goals.size() == 1;
	for (int x = 0; x < 100; ++x) goals.remember("arefarm", {x, 0}, 9000 + x);
	failed_goals off(0);
	off.remember("arefarm", {190, 23}, 1000);
	checks.expect(held && expired && other && renewed && goals.size() == failed_goals::max_entries && goals.contains("arefarm", {99, 0}, 9100)
		&& !off.contains("arefarm", {190, 23}, 1000),
		"failed goals: a goal no path reached is refused for the memory time on its map only, renewed on a repeat, bounded, off at 0");
}

static void check_gait_parser(check_list& checks, const game_data& data)
{
	bot_character character;
	character_parser parser(character, data, "brain-check");
	const auto feed = [&parser](const std::vector<char>& message) { parser.apply(message.data(), message.size()); };
	auto effect = notify<hb::net::PacketNotifyMagicEffect>(net::Notify::MagicEffectOn);
	effect.magic_type = hb::shared::magic::Ice;
	feed(packet_bytes(effect));
	effect.magic_type = hb::shared::magic::Invisibility;
	feed(packet_bytes(effect));
	const bool on = character.frozen && character.invisible && !character.poisoned;
	effect.header.msg_type = net::Notify::MagicEffectOff;
	feed(packet_bytes(effect));
	const bool visible = character.frozen && !character.invisible;
	feed(packet_bytes(notify<hb::net::PacketNotifyKilled>(net::Notify::Killed)));
	checks.expect(on && visible && !character.frozen, "gait parser: Ice and Invisibility on and off by MagicEffectOn/Off, a death clears them");
}

static void check_movement_config(check_list& checks, const std::filesystem::path& config_dir)
{
	// d-167: the movement keys are range-checked; a bots.json without the HH-0675 keys loads their defaults
	const std::filesystem::path dir = config_dir / "brain-check-config";
	std::error_code ec;
	std::filesystem::create_directories(dir, ec);
	const auto load = [&dir](std::string_view text)
	{
		{
			std::ofstream out(dir / "bots.json", std::ios::binary | std::ios::trunc);
			out << text << '\n';
		}
		return load_or_create_config(dir);
	};
	const auto old = load("{\"movement\": {\"step_interval_ms\": 600, \"task_timeout_seconds\": 200}}");
	const auto tuned = load("{\"movement\": {\"run_step_interval_ms\": 330, \"run_stop_sp_share\": [0.05, 0.1], \"run_resume_sp_share\": [0.3, 0.5], \"arrive_walk_steps\": [1, 3]}}");
	const auto crossed = load("{\"movement\": {\"run_stop_sp_share\": [0.2, 0.5], \"run_resume_sp_share\": [0.4, 0.6]}}");
	const auto out_of_range = load("{\"movement\": {\"retry_plan_expansions\": 10, \"approach_walk_tiles\": [0, 9], \"run_stop_caution_weight\": 2.0}}");
	const auto backwards = load("{\"movement\": {\"stroll_walk_chance\": [0.6, 0.2]}}");
	const movement_settings defaults;
	const bool old_ok = old && old->movement.step_interval_ms == 600 && old->movement.task_timeout_seconds == 200
		&& old->movement.run_step_interval_ms == defaults.run_step_interval_ms && old->movement.run_stop_sp_share.max == defaults.run_stop_sp_share.max
		&& old->movement.failed_goal_memory_seconds == defaults.failed_goal_memory_seconds && old->movement.arrive_walk_steps.max == defaults.arrive_walk_steps.max;
	const bool tuned_ok = tuned && tuned->movement.run_step_interval_ms == 330 && tuned->movement.run_stop_sp_share.min == 0.05
		&& tuned->movement.arrive_walk_steps.min == 1 && tuned->movement.arrive_walk_steps.max == 3;
	checks.expect(old_ok && tuned_ok && !crossed && !out_of_range && !backwards,
		"movement config: missing keys keep their defaults, tuned keys are read; overlapping SP shares, a key out of range or a backwards range fail the load");
	std::filesystem::remove(dir / "bots.json", ec);
	std::filesystem::remove(dir, ec);
}

/// <summary>A mage of a level and INT with the Magic skill at its seed (20) and the given spells known.</summary>
static bot_character mage(int level, int intel, const std::vector<int>& known, std::string_view location = "aresden")
{
	bot_character character;
	character.level = level;
	character.stats.intel = intel;
	character.stats.mag = 10;
	character.skill_mastery[4] = 20;
	character.location = std::string(location);
	character.max_hp = 100;
	character.max_mp = 100;
	character.mp = 100;
	for (const int id : known) character.magic_mastery[static_cast<std::size_t>(id)] = 1;
	return character;
}

/// <summary>HH-0718 (d-190): the stamina spell cast, the road potion, the extra supplies, the trait's share and the new keys.</summary>
static void check_stamina_habits(check_list& checks, const game_data& data, const std::filesystem::path& config_dir)
{
	// A mage that knows Staminar Recovery (23) and Great Staminar Recovery (28) casts on itself below the SP share, calm, with the MP floor kept
	magic_settings rules;
	rules.min_cast_chance = 0.0;   // the cast chance is the formulas' check; this is the decision
	rules.stamina_cast_sp_share = 0.2;
	rules.stamina_cast_mana_floor = 0.3;
	const magic_info* staminar = data.magic(23);
	const magic_info* great = data.magic(28);
	checks.expect(staminar && great && role_of(*staminar) == spell_role::stamina && role_of(*great) == spell_role::stamina,
		"stamina spells: Staminar Recovery and Great Staminar Recovery have the stamina role");
	if (!staminar || !great) return;
	bot_character caster = mage(40, 60, {23});
	caster.max_sp = 100;
	caster.sp = 15;
	const bool casts = stamina_to_cast(rules, data, caster, false) == 23;
	const bool calm_only = !stamina_to_cast(rules, data, caster, true);
	caster.sp = 20;
	const bool above_share = !stamina_to_cast(rules, data, caster, false);
	caster.sp = 15;
	caster.mp = staminar->mana_cost + 29;   // would leave 29 of 100: under the floor
	const bool floor_kept = !stamina_to_cast(rules, data, caster, false);
	caster.mp = staminar->mana_cost + 30;
	const bool floor_met = stamina_to_cast(rules, data, caster, false) == 23;
	const bot_character unlearned = mage(40, 60, {0});
	const bool unknown_none = !stamina_to_cast(rules, data, unlearned, false);
	bot_character both = mage(40, 60, {23, 28});
	both.max_sp = 100;
	both.sp = 5;
	const bool great_first = stamina_to_cast(rules, data, both, false) == 28;
	both.mp = great->mana_cost + 29;   // the great one would leave 29 of 100, under the floor; the plain one leaves more
	const bool plain_when_poor = both.mp - great->mana_cost < 30 && stamina_to_cast(rules, data, both, false) == 23;
	checks.expect(casts && calm_only && above_share && floor_kept && floor_met && unknown_none && great_first && plain_when_poor,
		"stamina cast: a mage that knows it casts on itself below the SP share when nothing threatens it and the MP floor is kept, the great spell first",
		std::format("casts {} calm {} share {} floor {} met {} unknown {} great {} poor {}", casts, calm_only, above_share, floor_kept, floor_met, unknown_none,
			great_first, plain_when_poor));

	// The road potion: only a road drinker, on a walk with more than the tiles left, with SP under the share
	const travel_settings road;
	const bool drinks = road_potion_due(road, true, true, road.road_potion_min_tiles + 1, 9, 100, 3);
	const bool not_low = !road_potion_due(road, true, true, road.road_potion_min_tiles + 1, 10, 100, 3);
	const bool short_trip = !road_potion_due(road, true, true, road.road_potion_min_tiles, 9, 100, 3);
	const bool no_trait = !road_potion_due(road, false, true, 500, 0, 100, 3);
	const bool standing = !road_potion_due(road, true, false, 500, 0, 100, 3) && !road_potion_due(road, true, true, 500, 0, 0, 3);
	const bool keeps_cure = !road_potion_due(road, true, true, 500, 0, 100, road.road_potion_keep)
		&& road_potion_due(road, true, true, 500, 0, 100, road.road_potion_keep + 1);   // the last road_potion_keep stay for the cure
	survival_view view;
	view.max_hp = 100;
	view.hp = 100;
	view.max_sp = 100;
	view.sp = 5;
	view.hunger = 80;
	view.stamina_items = 2;
	const survival_thresholds limits = survival_thresholds_for(0.5);
	const bool idle_keeps = !next_item_use(view, limits);   // a bot without the habit never drinks on the road
	view.road_potion = true;
	const bool takes = next_item_use(view, limits) == item_use::stamina;
	view.stamina_items = 0;
	const bool none_held = !next_item_use(view, limits);
	checks.expect(drinks && not_low && short_trip && no_trait && standing && keeps_cure && idle_keeps && takes && none_held,
		"road potion: a road drinker with SP under the share on a walk of more than the tiles takes a revitalizing potion, keeping road_potion_keep for the cure; nobody else does",
		std::format("drinks {} low {} short {} trait {} standing {} keep {} idle {} takes {} held {}", drinks, not_low, short_trip, no_trait, standing, keeps_cure,
			idle_keeps, takes, none_held));

	// The trait is a share of bots; the road drinker carries extra revitalizing potions
	brain_settings dealt;
	int drinkers = 0;
	for (int account = 1; account <= 400; ++account) drinkers += personality::from_seed(account, dealt).road_stamina_potions ? 1 : 0;
	dealt.personality.road_stamina_potions = 0.0;
	const bool none = !personality::from_seed(3, dealt).road_stamina_potions && !personality::from_seed(4, dealt).road_stamina_potions;
	dealt.personality.road_stamina_potions = 1.0;
	const bool all = personality::from_seed(3, dealt).road_stamina_potions && personality::from_seed(4, dealt).road_stamina_potions;
	const errand_settings errands;
	const supply_targets plain_targets = supply_targets_for(errands, build_kind::warrior, 0.5, 1);
	const supply_targets road_targets = supply_targets_for(errands, build_kind::warrior, 0.5, 1, true);
	checks.expect(drinkers > 80 && drinkers < 160 && none && all && road_targets.revitalizing == plain_targets.revitalizing + errands.road_potion_extra
		&& road_targets.health == plain_targets.health && road_targets.recall == plain_targets.recall,
		"road potion trait: the share of bots that drink (default 0.3), and they carry road_potion_extra more revitalizing potions, nothing else changed",
		std::format("{} of 400 drink, extra {}", drinkers, road_targets.revitalizing - plain_targets.revitalizing));

	// The keys: defaults, tuned, and out of range
	const std::filesystem::path dir = config_dir / "brain-check-config";
	std::error_code ec;
	std::filesystem::create_directories(dir, ec);
	const auto load = [&dir](std::string_view text)
	{
		{
			std::ofstream out(dir / "bots.json", std::ios::binary | std::ios::trunc);
			out << text << '\n';
		}
		return load_or_create_config(dir);
	};
	const auto fresh = load("{}");
	const auto tuned = load("{\"magic\": {\"stamina_cast_sp_share\": 0.4, \"stamina_cast_mana_floor\": 0.5, \"stamina_retry_seconds\": 9}, \"travel\": {\"road_potion_sp_share\": 0.2, "
		"\"road_potion_min_tiles\": 60, \"road_potion_keep\": 4}, \"errands\": {\"road_potion_extra\": 5}, \"brain\": {\"personality\": {\"road_stamina_potions\": 0.7}}}");
	const auto bad_share = load("{\"magic\": {\"stamina_cast_sp_share\": 1.5}}");
	const auto bad_tiles = load("{\"travel\": {\"road_potion_min_tiles\": 2000}}");
	const auto bad_extra = load("{\"errands\": {\"road_potion_extra\": 21}}");
	const auto bad_trait = load("{\"brain\": {\"personality\": {\"road_stamina_potions\": 1.5}}}");
	const bool defaults_ok = fresh && fresh->magic.stamina_cast_sp_share == 0.2 && fresh->magic.stamina_cast_mana_floor == 0.3
		&& fresh->travel.road_potion_sp_share == 0.1 && fresh->travel.road_potion_min_tiles == 30 && fresh->errands.road_potion_extra == 3
		&& fresh->brain.personality.road_stamina_potions == 0.3 && fresh->movement.run_stop_sp_share.max == 0.0
		&& fresh->movement.arrive_walk_steps.max == 0 && fresh->movement.approach_walk_tiles.max == 0
		&& fresh->travel.road_potion_keep == 2 && fresh->magic.stamina_retry_seconds == 2
		&& fresh->magic.learn_order == std::vector<int>{0, 1, 12, 10, 23, 20, 13, 21, 28, 37, 30, 43, 47, 60, 74, 81, 91}
			&& fresh->magic.thrift_below_cover == 1.5;
	const bool tuned_ok = tuned && tuned->magic.stamina_cast_sp_share == 0.4 && tuned->magic.stamina_cast_mana_floor == 0.5
		&& tuned->travel.road_potion_sp_share == 0.2 && tuned->travel.road_potion_min_tiles == 60 && tuned->errands.road_potion_extra == 5
		&& tuned->brain.personality.road_stamina_potions == 0.7 && tuned->travel.road_potion_keep == 4 && tuned->magic.stamina_retry_seconds == 9;
	checks.expect(defaults_ok && tuned_ok && !bad_share && !bad_tiles && !bad_extra && !bad_trait,
		"stamina config (HH-0718): defaults, tuned keys read; a share past 1, a trip past 1000 tiles, an extra past 20 or a trait share past 1 fail the load");
	std::filesystem::remove(dir / "bots.json", ec);
	std::filesystem::remove(dir, ec);
}

static void check_magic_formulas(check_list& checks, const game_data& data, const magic_settings& settings)
{
	const magic_info* missile = data.magic(0);
	const magic_info* bolt = data.magic(10);
	const magic_info* heal = data.magic(1);
	const magic_info* recall = data.magic(spell_id::recall);
	const magic_info* shield = data.magic(13);
	const magic_info* fire_ball = data.magic(20);
	checks.expect(missile && bolt && heal && recall && shield && fire_ball, "magic: magic_configs holds missile, energy bolt, heal, recall, shield, fire ball");
	if (!missile || !bolt || !heal || !recall || !shield || !fire_ball) return;
	checks.expect(tower_of("aresden") == "wzdtwr_1" && tower_of("elvine") == "wzdtwr_2" && tower_of("NONE").empty(), "magic: the wizard tower of each town");
	checks.expect(role_of(*missile) == spell_role::attack && role_of(*heal) == spell_role::heal && role_of(*recall) == spell_role::recall
		&& role_of(*shield) == spell_role::shield && role_of(*fire_ball) == spell_role::attack && area_reach(*missile) == 0 && area_reach(*fire_ball) > 0,
		"magic: spell roles and area reach from magic_configs", std::format("fire ball reach {}", area_reach(*fire_ball)));
	// Missile: 1d8 at MAG 10 is 4.5 x (1 + 10 / 330)
	checks.expect(std::abs(spell_damage(*missile, 10) - 4.5 * (1.0 + 10.0 / 330.0)) < 1e-9 && spell_damage(*heal, 10) == 0.0,
		"magic: spell damage is the dice average raised by MAG / 3.3 percent", std::format("missile {:.3f}", spell_damage(*missile, 10)));

	// The server's cast chance (player_magic_cast_chance), worked by hand: skill 20 of circle 1's 300 is 60, less 5 a circle above level 0
	const bot_character novice = mage(1, 18, {0});
	const bot_character veteran = mage(30, 18, {0});
	const double c1 = cast_chance(novice, *missile);
	const double c2 = cast_chance(novice, *bolt);
	const double c30 = cast_chance(veteran, *missile);
	checks.expect(std::abs(c1 - 0.55) < 1e-9 && std::abs(c2 - 0.40) < 1e-9 && std::abs(c30 - 0.70) < 1e-9,
		"magic: cast chance by the server's formula (circle base, INT, level penalty)", std::format("level 1: {:.2f} {:.2f}, level 30: {:.2f}", c1, c2, c30));
	npc_info stone;
	stone.resist_magic = 1;
	npc_info wall;
	wall.resist_magic = 100000;
	checks.expect(spell_hit_chance(settings, novice, *missile, stone) == settings.server_max_hit_ratio / 100.0
		&& spell_hit_chance(settings, novice, *missile, wall) == settings.server_min_hit_ratio / 100.0,
		"magic: the hit chance is held within the server's min and max hit ratios");
	magic_settings gaps = settings;
	gaps.release_gap_ms = 1100;
	gaps.release_jitter_min_ms = 60;
	gaps.release_jitter_max_ms = 300;
	checks.expect(release_gap(gaps) == 1100 && cast_cycle_ms(gaps, 1408) == 1408 + 180 && cast_cycle_ms(gaps, 500) == 1100,
		"magic: the release gap and the cast cycle (frames plus the jitter average, never below the gap)");
	gaps.release_gap_ms = 1000;   // under the config floor: release_gap still keeps the margin past the server's gate
	checks.expect(release_gap(gaps) == 1100, "magic: the release gap never under the server's 1000 ms gate plus its margin",
		std::format("{} ms", release_gap(gaps)));
	magic_settings dry = settings;
	dry.dry_cast_hits = 7;
	const int sure = dry_cast_limit(dry, 1.0);
	const int even = dry_cast_limit(dry, 0.5);
	const int novice_missile = dry_cast_limit(dry, c1 * settings.server_max_hit_ratio / 100.0);
	const int hopeless = dry_cast_limit(dry, 0.0);
	checks.expect(sure == 7 && even == 14 && novice_missile == 13 && hopeless == 140,
		"magic: the dry-cast give-up allows the fizzles and resists its chances expect (dry_cast_hits / landing chance, floor 0.05)",
		std::format("sure {}, even {}, novice missile {}, hopeless {}", sure, even, novice_missile, hopeless));

	// HH-0739: a precast waits for a clear field; the no-attack tile test; the estimate counts the casts a hit cuts off
	magic_settings safe = settings;
	safe.closing_tiles_per_second = 1.5;
	safe.interrupt_back_off_share = 0.3;
	safe.interrupt_back_off_tiles = 2;
	safe.interrupt_prior_share = 0.2;
	safe.interrupt_prior_casts = 4;
	safe.min_landed_share = 0.3;
	const tile_pos self{50, 50};
	const auto npc_at = [](int x, int y, bool attacking, bool closing)
	{
		pack_npc npc;
		npc.tile = {x, y};
		npc.attacking = attacking;
		npc.closing = closing;
		return npc;
	};
	const bot_time precast = 1408;   // 2 tiles of walking at 1.5 tiles a second
	checks.expect(!precast_threat(safe, {}, self, 0.0, precast) && !precast_threat(safe, {npc_at(52, 50, false, false)}, self, 0.0, precast),
		"precast: an empty field and an idle monster 2 tiles off do not stop a cast");
	const auto adjacent = precast_threat(safe, {npc_at(51, 50, false, false)}, self, 0.0, precast);
	checks.expect(adjacent && adjacent->x == 51, "precast: an adjacent monster, even an idle one, stops the cast");
	checks.expect(precast_threat(safe, {npc_at(53, 50, false, true)}, self, 0.0, precast).has_value()
		&& !precast_threat(safe, {npc_at(54, 50, false, true)}, self, 0.0, precast),
		"precast: a monster closing in stops it when it arrives within the precast (3 tiles off yes, 4 tiles off no)");
	checks.expect(precast_threat(safe, {npc_at(53, 50, true, false)}, self, 0.0, precast).has_value(), "precast: an attacker within the precast stops it");
	const auto nearest = precast_threat(safe, {npc_at(53, 50, false, true), npc_at(51, 51, false, false)}, self, 0.0, precast);
	checks.expect(nearest && nearest->x == 51 && nearest->y == 51, "precast: the nearest monster that would cut it off is named");
	checks.expect(!precast_threat(safe, {npc_at(53, 50, false, false)}, self, 0.1, precast)
		&& precast_threat(safe, {npc_at(53, 50, false, false)}, self, 0.5, precast).has_value(),
		"precast: a mage cut off often keeps 2 more tiles from any monster (idle one 3 tiles off: cast at 10 %, wait at 50 %)");

	// Own target (HH-0739 review): a closing target at its cast distance is not fled from; nearer than that, or any other monster, it is
	std::vector<pack_npc> own_and_other{npc_at(53, 50, false, true), npc_at(50, 54, false, true)};
	own_and_other[0].id = 7;
	own_and_other[1].id = 8;
	const auto kept = pack_without_own_target(own_and_other, 7, self, 3);
	checks.expect(kept.size() == 1 && kept[0].id == 8 && !precast_threat(safe, pack_without_own_target({own_and_other[0]}, 7, self, 3), self, 0.5, precast),
		"precast: the target at its cast distance is no threat, even at a high interrupt share");
	checks.expect(pack_without_own_target(own_and_other, 7, self, 4).size() == 2 && pack_without_own_target(own_and_other, 9, self, 3).size() == 2,
		"precast: the target nearer than its cast distance, and any other monster, stay in the pack");

	checks.expect(interrupt_share(safe, 0, 0) == 0.2 && interrupt_share(safe, 8, 8) > 0.7 && interrupt_share(safe, 0, 100) < 0.01,
		"interrupt share: the prior with no casts, then what the casts say",
		std::format("{:.2f} {:.2f} {:.2f}", interrupt_share(safe, 0, 0), interrupt_share(safe, 8, 8), interrupt_share(safe, 0, 100)));
	const bot_time cycle = 1588;
	checks.expect(landed_cast_cycle_ms(safe, cycle, 0.0) == cycle && landed_cast_cycle_ms(safe, cycle, 0.5) == cycle * 2
		&& landed_cast_cycle_ms(safe, cycle, 0.99) == static_cast<bot_time>(std::llround(cycle / 0.3)),
		"estimate: the cast cycle is counted over the casts a hit leaves uncut, never past min_landed_share",
		std::format("{} {} {}", landed_cast_cycle_ms(safe, cycle, 0.0), landed_cast_cycle_ms(safe, cycle, 0.5), landed_cast_cycle_ms(safe, cycle, 0.99)));

	map_info area_map;
	area_map.no_attack.push_back({166, 142, 8, 6});   // aresden's area 4: x 166-174, y 142-148
	checks.expect(attack_spell_refused_at(&area_map, {172, 144}) && attack_spell_refused_at(&area_map, {174, 148})
		&& !attack_spell_refused_at(&area_map, {175, 144}) && !attack_spell_refused_at(&area_map, {172, 149}) && !attack_spell_refused_at(nullptr, {172, 144}),
		"no-attack tile: inside a rect (edges inclusive) refused, outside or with no map row allowed");
	const map_info* aresden = data.world().find_map("aresden");
	checks.expect(aresden && attack_spell_refused_at(aresden, {172, 144}), "no-attack tile: aresden (172,144) from world.db is refused");
}

static void check_magic_learning(check_list& checks, const game_data& data, const magic_settings& settings)
{
	// Missile at INT 18; heal and recall need INT 20; a warrior learns nothing (a weapon in hand refuses every cast)
	const auto next = [&](const bot_character& character, build_kind build) { return next_spell_to_learn(settings, data, character, build).value_or(-1); };
	const int first = next(mage(1, 18, {}), build_kind::mage);
	const int stuck = next(mage(1, 18, {0}), build_kind::mage);
	const int heal = next(mage(1, 20, {0}), build_kind::mage);
	const int warrior = next(mage(1, 40, {}), build_kind::warrior);
	checks.expect(first == 0 && stuck == -1 && heal == 1 && warrior == -1, "magic learning: the first of learn_order its INT and cast chance allow; none for a warrior",
		std::format("first {}, at INT 18 knowing missile {}, at INT 20 {}, warrior {}", first, stuck, heal, warrior));
	// The shield only for a citizen: the server takes a traveller's mana and puts up no shield
	const std::vector<int> known{0, 1, 12, 10, 23, 20};
	const int citizen = next(mage(40, 26, known), build_kind::mage);
	const int traveller = next(mage(40, 26, known, "NONE"), build_kind::mage);
	// A circle far above its level falls under min_cast_chance: fire ball (circle 3) at level 1 is not learned
	const int low_level = next(mage(1, 26, {0, 1, 12, 10}), build_kind::mage);
	checks.expect(citizen == 13 && traveller == -1 && low_level == 13, "magic learning: the shield for a citizen only; a spell its level cannot cast is skipped",
		std::format("citizen {}, traveller {}, level 1 {}", citizen, traveller, low_level));
	const magic_info* missile = data.magic(0);
	checks.expect(missile && can_afford_spell(settings, *missile, missile->gold_cost + settings.learn_gold_reserve)
		&& !can_afford_spell(settings, *missile, missile->gold_cost + settings.learn_gold_reserve - 1), "magic learning: the price and the gold reserve");
}

/// <summary>The weakest prey monster of the data with some HP (20 or more), by the same rules the hunt uses; nullptr when none.</summary>
static const npc_info* weakest_prey(const game_data& data)
{
	const npc_info* prey = nullptr;
	for (const auto& [id, npc] : data.npcs())
	{
		if (is_prey(npc) && npc.hp_max >= 20 && (!prey || npc.hp_max < prey->hp_max)) prey = &npc;
	}
	return prey;
}

static void check_magic_choices(check_list& checks, const game_data& data, const bot_config& config)
{
	const magic_settings& settings = config.magic;
	const npc_info* prey = weakest_prey(data);
	checks.expect(prey != nullptr, "magic choice: a prey monster in the data");
	if (!prey) return;
	bot_character caster = mage(20, 24, {0, 10, 20});
	const auto choice = choose_attack_spell(settings, data, caster, *prey, false);
	const bool no_area = choice && choice->magic_id != 20 && choice->casts > 0 && choice->damage > 0.0;
	caster.mp = 10;   // energy bolt costs 15: only the missile
	const auto poor = choose_attack_spell(settings, data, caster, *prey, false);
	caster.mp = 0;
	const auto empty = choose_attack_spell(settings, data, caster, *prey, true);
	checks.expect(no_area && poor && poor->magic_id == 0 && !empty, "magic choice: no area spell unless allowed, only what its MP pays for, none at 0 MP",
		std::format("mage on {}: {} ({:.1f} a cast, {} casts); at 10 MP {}", prey->name, choice ? choice->magic_id : -1, choice ? choice->damage : 0.0,
			choice ? choice->casts : 0, poor ? poor->magic_id : -1));
	checks.expect(cheapest_attack_mana(settings, data, mage(20, 24, {0, 10})) == data.magic(0)->mana_cost && cheapest_attack_mana(settings, data, mage(20, 24, {1})) == 0,
		"magic choice: the cheapest attack spell's mana; 0 with none");
	checks.expect(is_caster(data, mage(1, 18, {0}), build_kind::mage) && !is_caster(data, mage(1, 18, {1}), build_kind::mage)
		&& !is_caster(data, mage(1, 18, {0}), build_kind::warrior), "magic choice: a caster is a mage build that knows an attack spell");

	// HH-0748: Lightning Arrow is a single-target attack, learnable in order, and wins a damage tie while the MP covers thrift_below_cover
	const magic_info* arrow = data.magic(37);
	const magic_info* triple = data.magic(47);
	checks.expect(arrow && triple && role_of(*arrow) == spell_role::attack && area_reach(*arrow) == 0 && role_of(*triple) == spell_role::attack,
		"magic choice: Lightning Arrow (37) is a single-target attack spell, Triple Energy Bolt (47) an attack spell");
	if (arrow && triple)
	{
		const auto skilled = [](int level, int intel, const std::vector<int>& known)
		{
			bot_character character = mage(level, intel, known);
			character.skill_mastery[4] = 100;   // a trained mage: the cast chance is then the level's and INT's
			return character;
		};
		const std::vector<int> before_arrow{0, 1, 12, 10, 23, 20, 13, 21, 28};
		const std::vector<int> before_triple{0, 1, 12, 10, 23, 20, 13, 21, 28, 37, 30, 43};
		const magic_settings defaults;   // the code's learn_order: a saved bots.json keeps the one it was written with
		int arrow_level = 0;
		int triple_level = 0;
		for (int level = 1; level <= 200 && (!arrow_level || !triple_level); ++level)
		{
			if (!arrow_level && next_spell_to_learn(defaults, data, skilled(level, 60, before_arrow), build_kind::mage) == 37) arrow_level = level;
			if (!triple_level && next_spell_to_learn(defaults, data, skilled(level, 60, before_triple), build_kind::mage) == 47) triple_level = level;
		}
		checks.expect(arrow_level > 0 && triple_level > 0
			&& next_spell_to_learn(defaults, data, skilled(arrow_level, arrow->int_limit - 1, before_arrow), build_kind::mage) != 37,
			"magic learning: Lightning Arrow and Triple Energy Bolt are learnable from a level at INT 60, Lightning Arrow not under its INT limit",
			std::format("37 from level {} (INT {}, gold {}), 47 from level {} (INT {})", arrow_level, arrow->int_limit, arrow->gold_cost, triple_level,
				triple->int_limit));
		npc_info frail;
		frail.hp_min = 1;
		frail.hp_max = 1;
		frail.resist_magic = 1;
		bot_character archer = skilled(std::max(arrow_level, 40), 60, {0, 37});
		archer.max_mp = 1000;
		archer.mp = arrow->mana_cost * 2;   // two casts of the arrow: cover 2
		const auto rich = choose_attack_spell(settings, data, archer, frail, false);
		archer.mp = static_cast<int>(arrow->mana_cost * settings.thrift_below_cover) - 1;   // just under the line, enough for the arrow
		const auto thin = choose_attack_spell(settings, data, archer, frail, false);
		archer.mp = static_cast<int>(std::ceil(arrow->mana_cost * settings.thrift_below_cover));   // on the line
		const auto edge = choose_attack_spell(settings, data, archer, frail, false);
		checks.expect(rich && thin && edge && rich->casts == 1 && thin->casts == 1 && rich->magic_id == 37 && edge->magic_id == 37 && thin->magic_id == 0,
			"tie rule: with equal casts the harder spell at cover of thrift_below_cover or more, the cheaper under it",
			std::format("rich {} thin {} edge {}", rich ? rich->magic_id : -1, thin ? thin->magic_id : -1, edge ? edge->magic_id : -1));
		magic_settings thrifty = settings;
		thrifty.thrift_below_cover = 100.0;
		archer.mp = arrow->mana_cost * 2;
		const auto saved = choose_attack_spell(thrifty, data, archer, frail, false);
		npc_info tough;
		tough.hp_min = 400;
		tough.hp_max = 400;
		tough.resist_magic = 1;
		archer.mp = 1000;
		const auto kill = choose_attack_spell(settings, data, archer, tough, false);
		checks.expect(saved && saved->magic_id == 0 && kill && kill->magic_id == 37,
			"tie rule: thrift_below_cover high keeps the cheaper spell; the arrow still wins on fewer casts against a tough target");
	}

	// The planner: a target needing more MP than it has (with its potions) falls down the list
	magic_settings weighted = settings;
	weighted.mana_weight = 1.0;
	checks.expect(spell_target_factor(weighted, 100, 50, 0) == 0.5 && spell_target_factor(weighted, 100, 50, 50) == 1.0 && spell_target_factor(weighted, 0, 0, 0) == 1.0,
		"magic planner: the mana factor of a target");

	// MP management: hysteresis between casting and the weapon
	magic_settings modes = settings;
	modes.melee_below_casts = 1;
	modes.resume_casting_mp_share = 0.35;
	std::string trail;
	bool casting = true;
	for (const int mp : {10, 7, 20, 34, 35, 8})
	{
		casting = casting_mode(modes, casting, mp, 100, 8, 0);
		trail += std::format("{}{}:{}", trail.empty() ? "" : " ", mp, casting ? "cast" : "weapon");
	}
	checks.expect(trail == "10:cast 7:weapon 20:weapon 34:weapon 35:cast 8:cast" && casting_mode(modes, false, 0, 100, 8, 2) && !casting_mode(modes, true, 50, 100, 0, 0),
		"magic MP: casts down to its cheapest spell, then the weapon until the resume share; a mana potion keeps it casting; no spell, no casting", trail);

	// Heal and shield
	magic_settings rules = settings;
	rules.heal_below_hp_share = 0.6;
	rules.heal_mp_reserve_casts = 2;
	rules.protect_mp_reserve_casts = 3;
	rules.shield_threat_share = 0.15;
	rules.shield_min_fight_seconds = 8;
	checks.expect(wants_heal_spell(rules, 50, 100, 31, 15, 8) && !wants_heal_spell(rules, 50, 100, 30, 15, 8) && !wants_heal_spell(rules, 60, 100, 99, 15, 8),
		"magic heal: below the HP share, with MP left for its reserve casts");
	// The shield by threat (HH-0748 step 4): damage, max HP, fight seconds, one-cast kill, pit pull
	const shield_threat hitters{30.0, 200, 10.0, false, false};   // 30 of 200 HP: exactly the 0.15 share
	const shield_threat under_share{29.0, 200, 10.0, false, false};
	const shield_threat harmless{0.0, 200, 10.0, false, false};
	const shield_threat one_cast{30.0, 200, 10.0, true, false};
	const shield_threat short_fight{30.0, 200, 7.0, false, false};
	const shield_threat edge_fight{30.0, 200, 8.0, false, false};
	const shield_threat pit_pull{5.0, 200, 1.0, false, true};
	const shield_threat harmless_pit{0.0, 200, 1.0, false, true};
	checks.expect(wants_shield(rules, false, 0, 43, 19, 8, hitters) && !wants_shield(rules, false, 0, 43, 19, 8, under_share) && wants_shield(rules, false, 0, 43, 19, 8, edge_fight)
		&& !wants_shield(rules, false, 0, 43, 19, 8, harmless) && !wants_shield(rules, false, 0, 43, 19, 8, one_cast) && !wants_shield(rules, false, 0, 43, 19, 8, short_fight),
		"magic shield: hitters at the threat share in a fight of the minimum length; none just under the share, against a 0-damage target, a one-cast kill or a short fight");
	checks.expect(wants_shield(rules, false, 0, 43, 19, 8, pit_pull) && !wants_shield(rules, false, 0, 43, 19, 8, harmless_pit),
		"magic shield: a pit pull with hitters shields whatever the share and the length; one without hitters does not");
	checks.expect(!wants_shield(rules, false, 0, 42, 19, 8, hitters) && !wants_shield(rules, false, 0, 42, 19, 8, pit_pull) && !wants_shield(rules, true, 0, 99, 19, 8, hitters)
		&& !wants_shield(rules, false, 3, 99, 19, 8, hitters) && !wants_shield(rules, false, 1, 99, 19, 8, hitters),
		"magic shield: MP for the shield and its reserve casts; a traveller or a character already protected casts none (a lapsed shield is cast again under the same test)");
	magic_settings exact_rules = rules;
	exact_rules.shield_threat_share = 0.25;   // 0.25 x 200 is exact in binary: 50 shields, 49 does not
	const shield_threat exact_line{50.0, 200, 10.0, false, false};
	const shield_threat exact_under{49.0, 200, 10.0, false, false};
	const shield_threat one_failed{30.0, 200, 10.0, false, false, 1};
	const shield_threat retries_spent{30.0, 200, 10.0, false, false, 2};
	checks.expect(wants_shield(exact_rules, false, 0, 43, 19, 8, exact_line) && !wants_shield(exact_rules, false, 0, 43, 19, 8, exact_under)
		&& wants_shield(rules, false, 0, 43, 19, 8, one_failed) && !wants_shield(rules, false, 0, 43, 19, 8, retries_spent) && magic_settings{}.shield_retry_max == 2,
		"magic shield: the threat line is exact; a shield no mana fall confirmed is tried again up to shield_retry_max (2) times on a target, then not");
	magic_settings shield_keys = rules;
	shield_keys.shield_threat_share = 0.5;
	checks.expect(!wants_shield(shield_keys, false, 0, 43, 19, 8, hitters) && magic_settings{}.shield_threat_share == 0.15 && magic_settings{}.shield_min_fight_seconds == 8,
		"magic shield: the share is a key (default 0.15, minimum fight 8 seconds)");
	checks.expect(area_clear({10, 10}, 1, 1, {14, 10}, {}) && !area_clear({10, 10}, 1, 1, {11, 10}, {}) && !area_clear({10, 10}, 1, 1, {14, 10}, {{12, 12}})
		&& area_clear({10, 10}, 1, 1, {14, 10}, {{13, 10}}), "magic area: clear of the caster and of anyone within reach plus clearance");
	// HH-0748 step 3: the monster half of the area veto is a count; players and contested monsters veto
	const std::vector<tile_pos> no_players;
	const std::vector<area_neighbour> pack3{{{10, 11}, false, 50, 5}, {{11, 10}, false, 50, 5}, {{14, 10}, false, 50, 5}};   // two inside reach 1, one past it
	const area_square counted = scan_area({10, 10}, 1, 1, no_players, pack3, 100.0);
	const area_square player_veto = scan_area({10, 10}, 1, 1, {{12, 10}}, pack3, 100.0);
	const area_square player_far = scan_area({10, 10}, 1, 1, {{13, 10}}, pack3, 100.0);
	const area_square contested = scan_area({10, 10}, 1, 1, no_players, {{{12, 10}, true, 50, 5}}, 100.0);
	const area_square contested_far = scan_area({10, 10}, 1, 1, no_players, {{{13, 10}, true, 50, 5}}, 100.0);
	const area_square pulls_pack = scan_area({10, 10}, 1, 1, no_players, pack3, 10.0);
	const area_square lone_empty = scan_area({10, 10}, 1, 1, no_players, {{{14, 10}, false, 50, 99}}, 1.0);
	const area_square just_under = scan_area({10, 10}, 1, 1, no_players, pack3, 10.5);   // the two inside hit for 10 together
	const area_square guard_inside = scan_area({10, 10}, 1, 1, no_players, {{{11, 10}, false, 50, 0, false}}, 100.0);   // a guard, a summon, an unknown kind
	const area_square guard_ring = scan_area({10, 10}, 1, 1, no_players, {{{12, 10}, false, 50, 0, false}}, 100.0);
	const area_square guard_far = scan_area({10, 10}, 1, 1, no_players, {{{13, 10}, false, 50, 0, false}}, 100.0);
	checks.expect(!counted.vetoed && counted.hp_left.size() == 2 && player_veto.vetoed && !player_far.vetoed && contested.vetoed && !contested_far.vetoed
		&& pulls_pack.vetoed && !just_under.vetoed && !lone_empty.vetoed && lone_empty.hp_left.empty(),
		"magic area count: monsters within the reach are counted, not vetoes; a player or a contested monster within reach + clearance vetoes; a splashed pack "
		"whose best hits reach the threat budget vetoes, one just under it does not; monsters past the reach are untouched");
	checks.expect(guard_inside.vetoed && guard_ring.vetoed && !guard_far.vetoed && guard_far.hp_left.empty(),
		"magic area prey: a monster that is no prey (a guard, a boss, a summon, a kind the data lacks) within reach + clearance vetoes the cast, never counts as a target");
	{
		bot_character group_caster = mage(20, 24, {0, 10, 20});
		group_caster.mp = 200;
		group_caster.max_mp = 200;
		npc_info grunt;
		grunt.hp_min = 60;
		grunt.hp_max = 60;
		grunt.resist_magic = 1;
		const auto splash_of = [](std::size_t others) { return [others](int) -> std::optional<std::vector<int>> { return std::vector<int>(others, 60); }; };
		const auto vetoed_splash = [](int) -> std::optional<std::vector<int>> { return std::nullopt; };
		const auto pack_group = choose_group_spell(settings, data, group_caster, grunt, 60, splash_of(3));
		const auto none_inside = choose_group_spell(settings, data, group_caster, grunt, 60, splash_of(0));
		const auto vetoed_group = choose_group_spell(settings, data, group_caster, grunt, 60, vetoed_splash);
		magic_settings no_area_rules = settings;
		no_area_rules.area_spells = false;
		const auto switched_off = choose_group_spell(no_area_rules, data, group_caster, grunt, 60, splash_of(3));
		magic_settings strict_rules = settings;
		strict_rules.area_min_gain = 10.0;
		strict_rules.area_min_targets = 5;
		const auto too_few = choose_group_spell(strict_rules, data, group_caster, grunt, 60, splash_of(2));
		const magic_info* picked = pack_group ? data.magic(pack_group->choice.magic_id) : nullptr;
		checks.expect(pack_group && picked && area_reach(*picked) > 0 && pack_group->targets == 4 && !none_inside && !vetoed_group && !switched_off && !too_few,
			"magic area group: an area spell over a group of monsters, the target counted; none with nobody else inside, with the square vetoed, with area_spells off "
			"or under area_min_gain and area_min_targets");
		// Each rule alone: the gain with the target count out of reach, the count with the gain out of reach, and the count exactly on the line
		magic_settings gain_only = settings;
		gain_only.area_min_gain = 1.0;
		gain_only.area_min_targets = 50;
		magic_settings count_only = settings;
		count_only.area_min_gain = 10.0;
		count_only.area_min_targets = 3;
		const auto by_gain = choose_group_spell(gain_only, data, group_caster, grunt, 60, splash_of(1));
		const auto by_count = choose_group_spell(count_only, data, group_caster, grunt, 60, splash_of(2));   // the target and two: exactly 3
		const auto one_short = choose_group_spell(count_only, data, group_caster, grunt, 60, splash_of(1));   // 2 targets
		checks.expect(by_gain && by_count && by_count->targets == 3 && !one_short,
			"magic area group: the gain alone wins, the target count alone wins, and area_min_targets counts the target (3 targets win at 3, 2 do not)");
		// The cap: a monster with less HP left than the ring deals adds only its HP; the target's own HP caps the spot damage too
		checks.expect(group_damage(20.0, 8.0, 60.0, {60, 60}) == 36.0 && group_damage(20.0, 8.0, 60.0, {3, 60}) == 31.0 && group_damage(20.0, 8.0, 5.0, {1}) == 6.0,
			"magic area group: each monster is scored at most its HP left, the target too");
		// HH-0766: the pick's estimate takes the spell the fight casts: the area spell only when its square holds and the caster is outside its reach
		const auto best_area = choose_attack_spell(settings, data, group_caster, grunt, true);
		const magic_info* best_area_spell = best_area ? data.magic(best_area->magic_id) : nullptr;
		const int best_reach = best_area_spell ? area_reach(*best_area_spell) : 0;
		const auto open_square = [](int) { return area_square{}; };
		const auto crowded_square = [](int) { area_square square; square.vetoed = true; return square; };
		const int far_enough = area_cast_distance(settings, std::max(best_reach, 1));
		checks.expect(best_reach > 0 && area_castable_at(settings, data, group_caster, grunt, far_enough, open_square)
			&& area_castable_at(settings, data, group_caster, grunt, best_reach + 1 < far_enough ? best_reach + 1 : far_enough, open_square)
			&& !area_castable_at(settings, data, group_caster, grunt, best_reach, open_square)
			&& !area_castable_at(settings, data, group_caster, grunt, 1, open_square)
			&& !area_castable_at(settings, data, group_caster, grunt, far_enough, crowded_square),
			"magic area pick (HH-0766): the estimate casts the area spell from far enough or spared, but the single-target spell when the target is inside its reach "
			"or its square is vetoed by a crowd");
		magic_settings no_area_pick = settings;
		no_area_pick.area_spells = false;
		checks.expect(area_castable_at(no_area_pick, data, group_caster, grunt, 1, crowded_square),
			"magic area pick (HH-0766): with area spells off the choice is no area spell, so there is nothing to veto");
	}
	// HH-0748 step 2: the area cast distance and the offset aim
	magic_settings area_rules = settings;
	area_rules.area_cast_distance_min = 3;
	const auto offset = area_offset_tile({10, 10}, 1, 1, {11, 10}, {});
	const auto blocked_offset = area_offset_tile({10, 10}, 1, 1, {11, 10}, {{8, 10}});
	const auto centre_offset = area_offset_tile({10, 10}, 1, 1, {10, 10}, {});
	checks.expect(area_aim_safe({9, 10}, 1, 1, {11, 10}, {}) && !area_aim_safe({9, 10}, 1, 1, {10, 10}, {}) && !area_aim_safe({9, 10}, 1, 1, {11, 10}, {{10, 11}}),
		"magic area offset: a stale aim that now covers the caster (it moved) or a player is not released there");
	const bool distance_set = area_cast_distance(area_rules, 1) == 3 && area_cast_distance(area_rules, 3) == 4;
	magic_settings far_rules = settings;
	far_rules.area_cast_distance_min = 8;
	checks.expect(area_cast_distance(far_rules, 1) == 8 && area_cast_distance(far_rules, 9) == 8,
		"magic area distance: capped at the server's cast range rows down");
	checks.expect(area_stance_at(5, 1, 3) == area_stance::far_enough && area_stance_at(3, 1, 3) == area_stance::far_enough
		&& area_stance_at(2, 1, 3) == area_stance::spared && area_stance_at(1, 1, 3) == area_stance::inside && area_stance_at(0, 1, 3) == area_stance::inside,
		"magic area stance: only a caster inside the reach aims off; one past the reach but short of the area distance casts at the target when it cannot step back");
	area_rules.area_cast_distance_min = 2;
	checks.expect(distance_set && area_cast_distance(area_rules, 1) == 2 && magic_settings{}.area_cast_distance_min == 3,
		"magic area distance: the configured minimum (default 3), never inside the spell's own reach");
	checks.expect(offset && chebyshev(*offset, {10, 10}) <= 1 && chebyshev(*offset, {11, 10}) >= 2 && offset->x == 9 && !blocked_offset && !centre_offset,
		"magic area offset: a tile whose area holds the target but not the caster, the one farthest from the caster; none when others block it or the caster stands on the target");
	checks.expect(area_others_clear({10, 10}, 1, 1, {{13, 10}}) && !area_others_clear({10, 10}, 1, 1, {{12, 10}}) && !area_clear({10, 10}, 1, 1, {11, 10}, {})
		&& area_clear({10, 10}, 1, 1, {13, 10}, {}), "magic area reach: the caster inside the area's reach is not clear, the others' half stands alone");

	// The hands: a weapon that is no wand, or anything in the left hand, stops a cast
	using hb::shared::item::EquipPos;
	int sword = 0;
	int buckler = 0;
	int potion = 0;
	for (const auto& [id, info] : data.items())
	{
		const auto pos = static_cast<EquipPos>(info.equip_pos);
		if (!sword && pos == EquipPos::RightHand && info.weapon_class != hb::shared::item::weapon_class::wand) sword = id;
		if (!buckler && pos == EquipPos::LeftHand) buckler = id;
		if (!potion && serves(info, item_use::mana) && average_effect(info) > 0.0) potion = id;
	}
	bot_character armed = mage(1, 18, {0});
	armed.bag[2] = bag_item(data, sword, -1, true);
	armed.bag[5] = bag_item(data, buckler, -1, true);
	armed.bag[7] = bag_item(data, sword);
	const std::vector<int> blocking = slots_blocking_cast(data, armed);
	checks.expect(sword && buckler && blocking == std::vector<int>{2, 5} && hands_free_for_casting(data, mage(1, 18, {0})),
		"magic hands: a worn weapon and shield block a cast, one in the bag does not");
	bot_character stocked = mage(1, 18, {0});
	stocked.bag[3] = item_slot{.item_id = potion, .count = 3};
	const item_info* potion_info = data.item(potion);
	checks.expect(potion_info && mana_in_potions(data, stocked) == static_cast<int>(average_effect(*potion_info) * 3.0), "magic MP: the MP its mana potions hold",
		std::format("{} MP", mana_in_potions(data, stocked)));

	// A kill by spell teaches the hits it took, never the swing record
	bot_knowledge knowledge("brain-check-000000", 1, config.brain);
	knowledge.learn_kill(prey->id, 6, 4.0, true);
	knowledge.learn_kill(prey->id, 0, 8.0, true, true);
	const monster_stats* record = knowledge.monster(prey->id);
	checks.expect(record && record->samples == 1 && record->swings_to_kill == 6.0 && record->damage_per_hit > 4.0,
		"magic knowledge: a kill by spell leaves the swings and their samples, and folds in the hits taken");
}

/// <summary>A mage of a level with stats that wear the shop's wands (10 STR for their weight) and a short sword skill for its dagger.</summary>
static bot_character armed_mage(int level, int dagger_skill)
{
	bot_character character = mage(level, 52, {0, 10});
	character.stats.str = 15;
	character.stats.chr = 12;
	character.stats.mag = 31;
	character.skill_mastery[4] = 40;
	if (dagger_skill >= 0 && static_cast<std::size_t>(dagger_skill) < character.skill_mastery.size()) character.skill_mastery[static_cast<std::size_t>(dagger_skill)] = 20;
	return character;
}

/// <summary>HH-0748 step 5: the pit tactic's pure decisions (bot_pit.h): the group, the kinds, the pack, the gap, the entry, the aim and every
/// transition of the state machine.</summary>
static void check_pit(check_list& checks, const game_data& data, const bot_config& config)
{
	const magic_settings& settings = config.magic;
	magic_settings rules;   // the code defaults, whatever bots.json says
	// The gap: 1408 ms of frames and 300 ms of jitter at 1.7 tiles a second is 2.9 tiles walked: next to it after 3, so 4 is the least
	checks.expect(pit_gap(rules, 1408) == 4 && rules.pit_gap_tiles == 4 && rules.pit_closing_tiles_per_second == 1.7,
		"pit gap: the default 4 tiles hold against the fastest monster (1.7 tiles a second) over the cast's 1408 ms frames and 300 ms jitter");
	magic_settings fast = rules;
	fast.pit_closing_tiles_per_second = 3.0;
	magic_settings wide = rules;
	wide.pit_gap_tiles = 6;
	checks.expect(pit_gap(fast, 1408) == 7 && pit_gap(wide, 1408) == 6 && pit_gap(rules, 1760) == 5,
		"pit gap: raised for a faster monster (3 tiles a second: 7) and a frozen caster's longer frames (1760 ms: 5), never under pit_gap_tiles");
	checks.expect(pit_max_pack(rules, 0.0) == 6 && pit_max_pack(rules, 0.5) == 4 && pit_max_pack(rules, 1.0) == 3,
		"pit pack: 6 for a bold bot, 4 at caution 0.5, 3 for a careful one");
	magic_settings timid = rules;
	timid.pit_max_pack_per_caution = 10.0;
	checks.expect(pit_max_pack(timid, 1.0) == rules.pit_max_pack_min && rules.pit_max_pack_min == 2, "pit pack: never under pit_max_pack_min (2)");

	// The kinds: a caster or a monster that hits from the gap cuts a held cast off whatever the gap
	npc_info melee;
	melee.attack_range = 1;
	npc_info archer = melee;
	archer.attack_range = 4;
	npc_info caster_kind = melee;
	caster_kind.magic_level = 3;
	const auto kind_named = [&](std::string_view name) -> const npc_info*
	{
		for (const auto& [id, npc] : data.npcs())
		{
			if (npc.name == name) return &npc;
		}
		return nullptr;
	};
	const npc_info* skeleton = kind_named("skeleton");
	const npc_info* orc_mage = kind_named("orc_mage");
	const npc_info* beholder = kind_named("beholder");
	checks.expect(pit_kind_ok(melee, 4) && !pit_kind_ok(archer, 4) && pit_kind_ok(archer, 5) && !pit_kind_ok(caster_kind, 10)
		&& skeleton && pit_kind_ok(*skeleton, 4) && orc_mage && !pit_kind_ok(*orc_mage, 4) && beholder && !pit_kind_ok(*beholder, 4),
		"pit kinds: no caster (orc mage) and nothing hitting from the gap (beholder, range 4); skeletons (range 2) pit");

	// The group: the most tiles within pit_group_radius_tiles of one of them
	const pit_group group = find_pit_group(rules, {{10, 10}, {11, 10}, {14, 11}, {30, 30}});
	const pit_group lone = find_pit_group(rules, {{10, 10}, {30, 30}});
	checks.expect(group.count == 3 && group.centre == tile_pos{10, 10} && lone.count == 1 && find_pit_group(rules, {}).count == 0,
		"pit group: three within 4 tiles of (10,10) and the straggler out; lone monsters make groups of one");

	// The entry hook (HH-0748 step 6, d-197): a pit exactly on every line starts; one step past any line alone keeps it off, for that reason
	pit_entry entry;
	entry.group = 3;
	entry.hp = 60;
	entry.max_hp = 100;
	entry.health_potions = 2;
	entry.mp = 60;
	entry.area_mana = 15;      // 4 casts: 60 MP
	entry.area_damage = 10.0;  // half the kind's 20 HP
	entry.kind_hp = 20.0;
	entry.group_threat = 59.0; // under 0.6 x 100
	const auto refusal = [&](auto change)
	{
		pit_entry changed = entry;
		change(changed);
		return pit_refusal_of(rules, changed);
	};
	magic_settings no_pits = rules;
	no_pits.pit_tactic = false;
	magic_settings any_spell = rules;
	any_spell.pit_kill_share = 0.0;
	pit_entry weak = entry;
	weak.area_damage = 1.0;
	checks.expect(pit_refusal_of(rules, entry) == pit_refusal::none && pit_refusal_of(no_pits, entry) == pit_refusal::off
		&& refusal([](pit_entry& e) { e.area_mana = 0; }) == pit_refusal::no_area_spell && refusal([](pit_entry& e) { e.group = 2; }) == pit_refusal::small_group
		&& refusal([](pit_entry& e) { e.players_near = 1; }) == pit_refusal::players && refusal([](pit_entry& e) { e.vetoed = true; }) == pit_refusal::vetoed,
		"pit entry: an area spell and 3 prey start one; pit_tactic off, no area spell, 2 prey, a player near (HH-0740) or a veto stop it");
	checks.expect(refusal([](pit_entry& e) { e.hp = 59; }) == pit_refusal::hurt && refusal([](pit_entry& e) { e.health_potions = 1; }) == pit_refusal::potions
		&& refusal([](pit_entry& e) { e.poisoned = true; }) == pit_refusal::poisoned && rules.pit_enter_hp_share == 0.6 && rules.pit_enter_potions == 2,
		"pit entry (d-197 Riskier): 60% HP and 2 health potions start one; 59% HP, 1 potion or poison do not");
	pit_entry vitals_only;   // what try_start_pit asks before any group scan: no group, spell or mana filled in
	vitals_only.hp = 60;
	vitals_only.max_hp = 100;
	vitals_only.health_potions = 2;
	pit_entry vitals_hurt = vitals_only;
	vitals_hurt.hp = 59;
	pit_entry vitals_poisoned = vitals_only;
	vitals_poisoned.poisoned = true;
	pit_entry rested = vitals_only;
	rested.sp = 30;
	rested.max_sp = 60;
	pit_entry winded = rested;
	winded.sp = 29;
	checks.expect(pit_vitals_refusal(rules, rested) == pit_refusal::none && pit_vitals_refusal(rules, winded) == pit_refusal::tired
		&& rules.pit_enter_sp_share == 0.5 && refusal([](pit_entry& e) { e.sp = 29; e.max_sp = 60; }) == pit_refusal::tired,
		"pit entry (step 5b): SP at half of max SP starts a pit, one under refuses it (the live pits ran out of SP for the runs back)");
	checks.expect(pit_vitals_refusal(rules, vitals_only) == pit_refusal::none && pit_vitals_refusal(rules, vitals_hurt) == pit_refusal::hurt
		&& pit_vitals_refusal(rules, vitals_poisoned) == pit_refusal::poisoned,
		"pit entry: the own-state rules alone pass at 60% HP with 2 potions and refuse 59% or poison, before any group is scanned");
	checks.expect(refusal([](pit_entry& e) { e.burst = 30; }) == pit_refusal::none && refusal([](pit_entry& e) { e.burst = 31; }) == pit_refusal::hurt
		&& refusal([](pit_entry& e) { e.adjacent = 2; }) == pit_refusal::none && refusal([](pit_entry& e) { e.adjacent = 3; }) == pit_refusal::ringed
		&& refusal([](pit_entry& e) { e.outside_hitter = true; }) == pit_refusal::under_attack,
		"pit entry: nothing the bail would act on at once - HP less the burst at 30% starts (under it not), 2 attackers next to it start (3 not), "
		"a hitter outside the group stops it");
	checks.expect(refusal([](pit_entry& e) { e.mp = 59; }) == pit_refusal::mana && refusal([](pit_entry& e) { e.mp = 30; e.potion_mp = 30; }) == pit_refusal::none
		&& refusal([](pit_entry& e) { e.area_damage = 9.9; }) == pit_refusal::weak_spell && pit_refusal_of(any_spell, weak) == pit_refusal::none
		&& refusal([](pit_entry& e) { e.group_threat = 60.0; }) == pit_refusal::threat,
		"pit entry: MP and mana potions for pit_min_area_casts (4) casts; a cast doing pit_kill_share (0.5) of the kind's HP (0: off); the group's "
		"hits under pit_max_threat_share (0.6) of max HP, the line itself refused");
	// The bail (HH-0748 step 6): exactly on a line goes on, one step past it bails, for that reason
	pit_bail_view risk;
	risk.hp = 100;
	risk.max_hp = 100;
	risk.mp = 50;
	risk.area_mana = 15;
	risk.health_potions = 1;
	const auto bail = [&](auto change)
	{
		pit_bail_view changed = risk;
		change(changed);
		return pit_bail_of(rules, changed);
	};
	checks.expect(bail([](pit_bail_view&) {}) == pit_bail::none && bail([](pit_bail_view& v) { v.hp = 30; }) == pit_bail::none
		&& bail([](pit_bail_view& v) { v.hp = 29; }) == pit_bail::hp && bail([](pit_bail_view& v) { v.hp = 50; v.burst = 21; }) == pit_bail::hp
		&& bail([](pit_bail_view& v) { v.hp = 50; v.burst = 20; }) == pit_bail::none && rules.pit_bail_hp_share == 0.3,
		"pit bail (d-197): HP less the foreseen burst at 30% goes on, under it bails");
	checks.expect(bail([](pit_bail_view& v) { v.adjacent = 3; }) == pit_bail::surrounded && bail([](pit_bail_view& v) { v.adjacent = 2; }) == pit_bail::none
		&& bail([](pit_bail_view& v) { v.mp = 14; }) == pit_bail::mana && bail([](pit_bail_view& v) { v.mp = 14; v.mana_potions = 1; }) == pit_bail::none
		&& bail([](pit_bail_view& v) { v.mp = 15; }) == pit_bail::none
		&& bail([](pit_bail_view& v) { v.interrupts_in_row = 2; }) == pit_bail::interrupts && bail([](pit_bail_view& v) { v.interrupts_in_row = 1; }) == pit_bail::none,
		"pit bail: 3 attackers next to it (2 not); MP short of one area cast with no mana potion (a potion, or the cast's own MP, goes on); 2 casts "
		"cut off in a row (1 not)");
	checks.expect(bail([](pit_bail_view& v) { v.poisoned = true; }) == pit_bail::poisoned && bail([](pit_bail_view& v) { v.health_potions = 0; }) == pit_bail::potions
		&& bail([](pit_bail_view& v) { v.outside_hitter = true; }) == pit_bail::outside_hitter,
		"pit bail: poisoned, the last health potion gone, or hit by a monster outside the pit (on_hit_idle does not run in phase pit)");
	const npc_info* weakest = weakest_prey(data);
	const auto area_pick = weakest ? best_area_spell(settings, data, mage(20, 24, {0, 10}), *weakest) : std::nullopt;
	checks.expect(weakest && !best_area_spell(settings, data, mage(20, 24, {0}), *weakest) && area_pick && area_pick->magic_id == 10
		&& area_pick->mana == data.magic(10)->mana_cost && area_pick->damage > 0.0,
		"pit entry: magic missile alone is no area spell; energy bolt is, with its mana and a damage above 0");
	bot_character tagger = mage(20, 24, {0, 10, 20});
	const auto tag_spell = cheapest_spot_spell(settings, data, tagger);
	tagger.mp = 0;
	checks.expect(tag_spell == 0 && !cheapest_spot_spell(settings, data, mage(20, 24, {10, 20})) && !cheapest_spot_spell(settings, data, tagger),
		"pit tag: the cheapest spot spell (magic missile), never an area spell, none without the MP");

	// The aim: the most monsters, the caster out of the square, players and non-prey kept clear
	const auto prey_at = [](tile_pos tile) { area_neighbour monster; monster.tile = tile; monster.hp_left = 30; return monster; };
	const std::vector<area_neighbour> three{prey_at({15, 10}), prey_at({16, 10}), prey_at({15, 11})};
	const auto aim = pit_best_aim({10, 10}, 2, 1, {}, three);
	const auto with_player = pit_best_aim({10, 10}, 2, 1, {{20, 10}}, three);
	const auto close = pit_best_aim({14, 10}, 2, 1, {}, three);
	std::vector<area_neighbour> guarded = three;
	area_neighbour guard = prey_at({16, 11});   // next to all three: every square holding one is within reach + clearance of it
	guard.prey = false;
	guarded.push_back(guard);
	checks.expect(aim && aim->count == 3 && aim->tile == tile_pos{17, 9} && with_player && with_player->count == 3 && with_player->tile.x == 16
		&& close && close->count == 3 && chebyshev(close->tile, {14, 10}) > 2 && !pit_best_aim({10, 10}, 2, 1, {}, guarded)
		&& !pit_best_aim({10, 10}, 0, 1, {}, three),
		"pit aim: all three at the farthest tile from the caster; a player shifts it nearer; the caster never in its own square; a non-prey "
		"monster in reach vetoes; a spot spell has no aim",
		aim ? std::format("aim ({},{}) for {}", aim->tile.x, aim->tile.y, aim->count) : std::string("no aim"));

	// The state machine, from a pull whose gap is open with all three in the square
	pit_view base;
	base.members = 3;
	base.coming = 3;
	base.tags = 1;
	base.max_pack = 4;
	base.nearest = 5;
	base.nearest_coming = 5;
	base.gap = 4;
	base.sp = 50;
	base.has_spell = true;
	base.best_count = 3;
	const auto step_of = [&](auto change)
	{
		pit_view view = base;
		change(view);
		return next_pit_step(rules, view);
	};
	const auto action_of = [&](auto change) { return step_of(change).action; };
	const auto ends = [&](auto change, pit_end::type why) { const pit_step step = step_of(change); return step.action == pit_action::end && step.why == why; };
	const auto same = [](pit_view&) {};
	checks.expect(action_of(same) == pit_action::precast && action_of([](pit_view& v) { v.best_count = 0; }) == pit_action::wait
		&& action_of([](pit_view& v) { v.walking = true; }) == pit_action::wait && action_of([](pit_view& v) { v.casting = true; }) == pit_action::wait,
		"pit step: the gap open and monsters in reach precasts; none in reach yet, a walk or another cast under way waits");
	checks.expect(action_of([](pit_view& v) { v.nearest = 3; }) == pit_action::walk_back && ends([](pit_view& v) { v.nearest = v.nearest_coming = 2; v.sp = 7; }, pit_end::stamina)
		&& action_of([](pit_view& v) { v.coming = 0; v.untagged = 2; v.nearest = 2; }) == pit_action::walk_back,
		"pit step: a member inside the gap is walked back from, coming or not (the first tag goes from the gap); with SP under pit_min_sp (8) a "
		"run back ends the pit instead");
	// Step 5b: it walks (no SP) while the gap allows, and runs only for a member coming more than pit_run_inside_tiles (1) inside the gap
	const pit_step one_inside = step_of([](pit_view& v) { v.nearest = v.nearest_coming = 3; });
	const pit_step two_inside = step_of([](pit_view& v) { v.nearest = v.nearest_coming = 2; });
	const pit_step idle_close = step_of([](pit_view& v) { v.coming = 0; v.untagged = 2; v.nearest = 1; });
	const pit_step tired_walk = step_of([](pit_view& v) { v.nearest = v.nearest_coming = 3; v.sp = 0; });
	// Step 5b review: an idle member at 1 tile with the one coming at 6 tiles is walked from (two different monsters)
	const pit_step idle_near_coming_far = step_of([](pit_view& v) { v.coming = 1; v.nearest = 1; v.nearest_coming = 6; });
	magic_settings always_run = rules;
	always_run.pit_run_inside_tiles = 0;
	pit_view edge = base;
	edge.nearest = edge.nearest_coming = 3;
	checks.expect(idle_near_coming_far.action == pit_action::walk_back && !idle_near_coming_far.run,
		"pit step (step 5b review): an idle member 1 tile off with the coming one 6 tiles off is walked from, not run from");
	checks.expect(!one_inside.run && two_inside.action == pit_action::walk_back && two_inside.run && !idle_close.run
		&& tired_walk.action == pit_action::walk_back && !tired_walk.run && next_pit_step(always_run, edge).run && rules.pit_run_inside_tiles == 1,
		"pit step (step 5b): a member coming 1 tile inside the gap is walked from, even at 0 SP (a walk costs none); 2 inside runs; one not coming "
		"is walked from however close; pit_run_inside_tiles 0 always runs");
	// Step 5 review: the held cast's book clears at its release, so the next tag is never taken for a held area cast
	pit_cast_book book;
	book_pit_precast(book, 1000);
	const bool area_counted = note_pit_cast(book, cast_outcome::released, 3000);
	const bool cleared_at_release = !book.area_cast && !book.precast_ms && !book.released && book.casts == 1 && book.last_release_ms == 3000;
	const bool tag_release = !note_pit_cast(book, cast_outcome::released, 5000) && book.casts == 1 && book.last_release_ms == 5000 && !book.area_cast;
	book_pit_precast(book, 6000);
	const bool cut_off = !note_pit_cast(book, cast_outcome::interrupted, 6500) && book.interrupts == 1 && !book.area_cast && !book.precast_ms;
	book_pit_precast(book, 7000);
	clear_pit_cast(book);   // a tag goes out
	const bool tag_clears = !book.area_cast && !book.precast_ms && !note_pit_cast(book, cast_outcome::released, 8000) && book.casts == 1;
	// Step 6: cut-offs in a row feed the bail; an area release starts the row again
	book_pit_precast(book, 9000);
	note_pit_cast(book, cast_outcome::interrupted, 9500);
	const bool two_in_row = book.interrupts_in_row == 2 && book.interrupts == 2;
	book_pit_precast(book, 10000);
	const bool row_reset = note_pit_cast(book, cast_outcome::released, 11000) && book.interrupts_in_row == 0 && book.interrupts == 2;
	checks.expect(two_in_row && row_reset, "pit casts: casts cut off in a row are counted for the bail; an area release starts the row again");
	checks.expect(area_counted && cleared_at_release && tag_release && cut_off && tag_clears,
		"pit casts: an area release counts once and clears the held cast at once; a tag's release only stamps the kill credit; a hit before the "
		"release counts an interrupt; starting a tag clears any held cast");
	// Step 5 review: a held cast with no aim keeps its tile only while that tile is safe and the hold is not lifted
	checks.expect(held_aim_move(true, false, false) == pit_aim_move::follow && held_aim_move(true, true, true) == pit_aim_move::follow
		&& held_aim_move(false, false, true) == pit_aim_move::keep && held_aim_move(false, false, false) == pit_aim_move::abandon
		&& held_aim_move(false, true, true) == pit_aim_move::abandon,
		"pit hold: it follows the best aim; with none it keeps a still-safe held tile, and drops the cast when that tile became unsafe or the "
		"hold was already lifted (never released on a stale tile)");
	checks.expect(!pit_end_early(pit_end::cleared, 0) && !pit_end_early(pit_end::no_spell, 2) && !pit_end_early(pit_end::lost, 1)
		&& pit_end_early(pit_end::no_spell, 0) && pit_end_early(pit_end::lost, 0) && pit_end_early(pit_end::timeout, 3) && pit_end_early(pit_end::stamina, 3),
		"pit end: cleared, or one left or nothing coming after an area cast, is a pull that worked (no retry wait); the rest are early ends");
	checks.expect(action_of([](pit_view& v) { v.coming = 1; v.untagged = 2; }) == pit_action::tag
		&& action_of([](pit_view& v) { v.coming = 1; v.untagged = 2; v.tags = 3; }) == pit_action::precast
		&& action_of([](pit_view& v) { v.coming = 4; v.untagged = 2; }) == pit_action::precast
		&& action_of([](pit_view& v) { v.coming = 0; v.untagged = 0; v.idle_ms = 1000; }) == pit_action::wait
		&& action_of([](pit_view& v) { v.coming = 1; v.untagged = 2; v.nearest = 2; }) == pit_action::walk_back,
		"pit step: fewer coming than the pack tags (pit_tag_casts 3 at most); a full pack, spent tags or nothing to tag casts; a near monster "
		"comes before a tag");
	checks.expect(action_of([](pit_view& v) { v.holding = true; }) == pit_action::release
		&& action_of([](pit_view& v) { v.holding = true; v.best_count = 2; }) == pit_action::hold
		&& action_of([](pit_view& v) { v.holding = true; v.best_count = 2; v.nearest = 2; }) == pit_action::release
		&& action_of([](pit_view& v) { v.holding = true; v.best_count = 1; v.held_ms = 2500; }) == pit_action::release
		&& action_of([](pit_view& v) { v.holding = true; v.best_count = 0; }) == pit_action::hold
		&& action_of([](pit_view& v) { v.holding = true; v.best_count = 0; v.nearest = 2; }) == pit_action::drop_cast
		&& action_of([](pit_view& v) { v.holding = true; v.best_count = 0; v.held_ms = 2500; }) == pit_action::drop_cast
		&& action_of([](pit_view& v) { v.holding = true; v.best_count = 0; v.members = 0; }) == pit_action::drop_cast,
		"pit step: a held cast goes at area_min_targets (3) in its square, when the nearest is within pit_release_tiles (2) or after "
		"pit_hold_max_ms (2500); it holds for more meanwhile, and is dropped when it covers nobody once a monster is close, the hold ran out or nobody is left");
	checks.expect(ends([](pit_view& v) { v.members = 0; }, pit_end::cleared) && ends([](pit_view& v) { v.coming = 0; v.idle_ms = 5000; }, pit_end::lost)
		&& ends([](pit_view& v) { v.has_spell = false; }, pit_end::no_spell) && ends([](pit_view& v) { v.beyond_leash = true; }, pit_end::leash)
		&& ends([](pit_view& v) { v.elapsed_ms = 120000; v.holding = true; }, pit_end::timeout)
		&& action_of([](pit_view& v) { v.coming = 0; v.idle_ms = 4999; }) == pit_action::wait,
		"pit step: it ends cleared, when nothing came for pit_idle_end_ms (5000), with no area spell, past the leash, and at pit_max_seconds (120) even holding");
}

/// <summary>HH-0748 step 8: a pit's intelligence slips - their rates by intelligence, the vetoes and the caster's own reach under every slip,
/// and the late bail's floor.</summary>
static void check_pit_slips(check_list& checks, const bot_config& config)
{
	const magic_settings& rules = config.magic;
	const intelligence_settings& curve = config.brain.intelligence;
	// Rates by band: the share of pits with any slip, and the share skipped, over many rolls
	const auto rates = [&](double intelligence)
	{
		const wits wit{intelligence, curve};
		std::mt19937 random(31);
		int slipped = 0;
		int skipped = 0;
		constexpr int rolls = 4000;
		for (int i = 0; i < rolls; ++i)
		{
			const pit_slips slips = roll_pit_slips(rules, wit, random);
			slipped += slips.any() ? 1 : 0;
			skipped += slips.skip ? 1 : 0;
		}
		return std::pair{static_cast<double>(slipped) / rolls, static_cast<double>(skipped) / rolls};
	};
	const auto dull = rates(0.2);
	const auto middling = rates(0.6);
	const auto bright = rates(0.9);
	const wits perfect{1.0, curve};
	std::mt19937 untouched(31);
	const std::mt19937 before = untouched;
	const pit_slips none = roll_pit_slips(rules, perfect, untouched);
	checks.expect(dull.first > middling.first && middling.first > bright.first && dull.second > bright.second && bright.first < 0.2 && dull.first > 0.4
		&& !none.any() && untouched == before,
		"pit slips (d-182 one slider): bots under 0.4 slip on most pits and skip more of them; over 0.8 rarely; at 1.0 none and nothing drawn",
		std::format("any slip / skipped: 0.2 {:.2f}/{:.2f}, 0.6 {:.2f}/{:.2f}, 0.9 {:.2f}/{:.2f}", dull.first, dull.second, middling.first, middling.second,
			bright.first, bright.second));

	// Every slip a dull bot rolls stays inside its bounds
	const wits dullest{0.0, curve};
	std::mt19937 random(7);
	bool bounded = true;
	const double bail_room = rules.pit_bail_hp_share - rules.pit_bail_floor_share;
	for (int i = 0; i < 2000; ++i)
	{
		const pit_slips slips = roll_pit_slips(rules, dullest, random);
		bounded = bounded && slips.stack_short <= std::min(std::max(rules.area_min_targets - 1, 1), rules.pit_slip_stack_max)
			&& slips.gap_short <= rules.pit_slip_gap_tiles_max && slips.bail_late >= 0.0
			&& slips.bail_late <= bail_room + 1e-9 && pit_slip_gap(rules.pit_gap_tiles, slips) >= 2;
	}
	pit_slips worst;
	worst.gap_short = 10;
	pit_view released;
	released.holding = true;
	released.best_count = 1;
	released.nearest = 10;
	released.stack_short = 10;
	// Step 8 review: the joiner test keeps the unslipped gap (pit_run::kind_gap); a reach-2 kind fits a gap of 4 but not the slipped 2
	npc_info reach_two;
	reach_two.attack_range = 2;
	checks.expect(pit_kind_ok(reach_two, 4) && !pit_kind_ok(reach_two, pit_slip_gap(4, worst)),
		"pit slips: a short-gap slip would refuse a reach-2 joiner that the real gap admits, so joiners are judged at the unslipped gap");
	checks.expect(bounded && pit_slip_gap(4, worst) == 2 && next_pit_step(rules, released).action == pit_action::release,
		"pit slips: fewer stacked never asks under 1 monster, the gap never falls under 2 tiles, the late bail never past its floor");

	// The vetoes under an id-aim slip: the nearest member's own tile is taken only when pit_best_aim's rules allow it
	const tile_pos self{50, 50};
	const int reach = 1;
	const std::vector<area_neighbour> group{{{55, 50}}, {{56, 50}}};
	const bool member_ok = pit_aim_at(self, reach, rules.area_clearance_tiles, {}, group, {55, 50}).has_value();
	const bool player_vetoes = !pit_aim_at(self, reach, rules.area_clearance_tiles, {{56, 51}}, group, {55, 50});
	std::vector<area_neighbour> contested = group;
	contested[1].contested = true;
	std::vector<area_neighbour> guard = group;
	guard[1].prey = false;
	const bool contested_vetoes = !pit_aim_at(self, reach, rules.area_clearance_tiles, {}, contested, {55, 50});
	const bool guard_vetoes = !pit_aim_at(self, reach, rules.area_clearance_tiles, {}, guard, {55, 50});
	const std::vector<area_neighbour> close{{{51, 50}}};
	const bool own_reach = !pit_aim_at(self, reach, rules.area_clearance_tiles, {}, close, {51, 50});
	checks.expect(member_ok && player_vetoes && contested_vetoes && guard_vetoes && own_reach,
		"pit slips: an id-aim slip keeps every veto - a player, a contested or a non-prey monster in the square, or the caster inside its own reach, "
		"refuse the tile (it falls back to the best aim)");

	// The late bail: the line drops by the slip and never under pit_bail_floor_share (0.3 to 0.2)
	pit_bail_view risk;
	risk.max_hp = 100;
	risk.mp = 50;
	risk.area_mana = 15;
	risk.health_potions = 1;
	const auto bails_at = [&](int hp, double late)
	{
		pit_bail_view view = risk;
		view.hp = hp;
		view.late_share = late;
		return pit_bail_of(rules, view) == pit_bail::hp;
	};
	checks.expect(rules.pit_bail_floor_share == 0.2 && !bails_at(25, 0.05) && bails_at(24, 0.05) && !bails_at(20, 0.5) && bails_at(19, 0.5) && bails_at(29, 0.0),
		"pit slips: a late bail at 5% bails under 25% HP, not 30%; however late, never under the 20% floor (pit_bail_floor_share)");
	shield_threat habit;
	habit.pit_pull = true;
	habit.max_hp = 100;
	shield_threat calm = habit;
	habit.habit = true;
	checks.expect(wants_shield(rules, false, protect_kind::none, 100, 10, 5, habit) && !wants_shield(rules, false, protect_kind::none, 100, 10, 5, calm)
		&& !wants_shield(rules, false, protect_kind::none, 20, 10, 5, habit),
		"pit slips: a habit shield goes up on a pull with no hitters, still never without the MP reserve");
}

/// <summary>HH-0748 step 7: a spot of grouped prey ranks at the pit rate for a mage step 6's entry would let pit, and for no one else.</summary>
static void check_pit_spots(check_list& checks, const game_data& data, const bot_config& config)
{
	const npc_info* prey = weakest_prey(data);
	const magic_info* bolt = data.magic(10);
	if (!prey || !bolt)
	{
		checks.expect(false, "pit spots: the weakest prey and energy bolt are in world.db");
		return;
	}
	magic_settings pits = config.magic;
	pits.min_cast_chance = 0.0;   // the cast chance is the formulas' check; this is the ranking
	magic_settings no_pits = pits;
	no_pits.pit_tactic = false;
	const travel_settings& travel = config.travel;
	const bot_time cycle = cast_cycle_ms(pits, 1000);
	bot_character caster = mage(30, 50, {0, 10});
	caster.stats.mag = 30;   // an energy bolt doing half a weak prey's HP (pit_kill_share): MAG 10 falls short on rabbits
	fighter me;
	me.level = caster.level;
	me.hp = caster.max_hp;
	me.max_hp = caster.max_hp;
	me.damage_per_swing = fist_damage(caster.stats.str);
	me.swing_ms = 700;
	me.caution = 0.5;
	// 9 x 9 tiles: a pit's square (radius 4) is the spot, so the weight is the group a pit finds there
	const auto spot_of = [&](double weight) { return hunting_spot{"brain-check", 0, 0, 9, 9, prey->id, 3, false, {mix_entry{prey->id, weight}}}; };
	const hunting_spot grouped = spot_of(3.0);
	const hunting_spot thin = spot_of(2.9);
	const auto prior = [&](const hunting_spot& spot, const magic_settings& magic, const bot_character& who, int potions, bool caster_build)
	{
		return prior_exp_per_hour(travel, data, spot, me, {}, caster_fit(magic, data, who, me, cycle, 1000, potions, caster_build),
			pit_spot_rules_of(magic, 1000));
	};
	const double pitted = prior(grouped, pits, caster, 2, true);
	const double single = prior(grouped, no_pits, caster, 2, true);
	checks.expect(pitted > single && single > 0.0 && prior(thin, pits, caster, 2, true) == prior(thin, no_pits, caster, 2, true),
		"pit spots: 3 prey in a pit's square rank a pit-capable mage's spot at the pit rate; 2.9 on average stay at the one-at-a-time rate",
		std::format("{} on {}: {:.0f}/h pitting, {:.0f}/h one at a time", caster.level, prey->name, pitted, single));
	const bot_character missile_only = mage(30, 50, {0});
	checks.expect(prior(grouped, pits, caster, 2, false) == prior(grouped, no_pits, caster, 2, false)
		&& prior(grouped, pits, missile_only, 2, true) == prior(grouped, no_pits, missile_only, 2, true),
		"pit spots: no pit rate for a warrior, nor for a mage with no area spell");
	// Step 6's entry at its boundaries: MP (no mana potions) for exactly pit_min_area_casts casts, and pit_enter_potions health potions
	bot_character paid = caster;
	paid.max_mp = pits.pit_min_area_casts * bolt->mana_cost;
	paid.mp = paid.max_mp;
	bot_character short_one = paid;
	short_one.max_mp -= 1;
	short_one.mp = short_one.max_mp;
	checks.expect(prior(grouped, pits, paid, 2, true) > prior(grouped, no_pits, paid, 2, true)
		&& prior(grouped, pits, short_one, 2, true) == prior(grouped, no_pits, short_one, 2, true)
		&& prior(grouped, pits, caster, 1, true) == prior(grouped, no_pits, caster, 1, true),
		"pit spots: full MP for 4 area casts and 2 health potions get the pit rate; one MP short or one potion short do not (step 6's entry)");
	// A monster that vetoes a pit (step 7 review): one caster on average in the pit's square takes the pit rate away, under one keeps it
	const npc_info* monster_caster = nullptr;
	for (const auto& [id, npc] : data.npcs())
	{
		if (is_prey(npc) && npc.magic_level > 0) monster_caster = &npc;
	}
	const auto mixed = [&](double casters)
	{
		return hunting_spot{"brain-check", 0, 0, 9, 9, prey->id, 4, false, {mix_entry{prey->id, 3.0}, mix_entry{monster_caster ? monster_caster->id : 0, casters}}};
	};
	const double clean = prior(mixed(0.9), pits, caster, 2, true);
	checks.expect(monster_caster && prior(mixed(1.0), pits, caster, 2, true) == prior(mixed(1.0), no_pits, caster, 2, true)
		&& clean > prior(mixed(0.9), no_pits, caster, 2, true),
		"pit spots: one monster caster on average in a pit's square keeps the one-at-a-time rate (it vetoes a pit); 0.9 does not",
		monster_caster ? monster_caster->name : std::string("no caster prey"));
	const npc_info* dummy = data.npc(6);
	const int gap = pit_gap(pits, 1000);
	checks.expect(dummy && is_training_dummy(*dummy) && !is_training_dummy(*prey) && !pit_prey(*dummy, gap) && pit_prey(*prey, gap)
		&& (!monster_caster || !pit_prey(*monster_caster, gap))
		&& !pit_kill_seconds(pits, data, caster, 0, 2, *dummy, cycle, gap) && pit_kill_seconds(pits, data, caster, 0, 2, *prey, cycle, gap),
		"pit spots: a training dummy (npc_type 34) is no pit prey - no pit candidate in the hunt (pit_prey), no pit rate - nor a monster caster");
}

static travel_input sweep_input(const game_data& data, const bot_config& config, std::string_view town, int level, bool mage);

/// <summary>HH-0707: rank_spots with a pool read: the pooled exp rate lifts a spot under the bot's own record, a death of another bot and a crowd
/// lower it, the bot's own pooled visits change nothing, and no pool is the old ranking.</summary>
static void check_shared_ranking(check_list& checks, const game_data& data, const bot_config& config, spot_catalogue& catalogue)
{
	const std::vector<hunting_spot>& spots = catalogue.spots();
	const auto near_value = [](double a, double b) { return std::abs(a - b) <= 1e-6 * std::max({1.0, std::abs(a), std::abs(b)}); };
	travel_input input = sweep_input(data, config, "aresden", 30, false);
	const std::vector<spot_rank> plain = rank_spots(config.travel, data, spots, input);
	const auto top = std::max_element(plain.begin(), plain.end(), [](const spot_rank& a, const spot_rank& b)
	{
		return (a.eligible ? a.score : -1.0) < (b.eligible ? b.score : -1.0);
	});
	if (top == plain.end() || !top->eligible)
	{
		checks.expect(false, "shared ranking: a spot is open to a level 30 Aresden warrior");
		return;
	}
	const std::size_t index = top->index;
	const hunting_spot& spot = spots[index];
	const std::string key = spot.key();
	const double prior = top->prior;
	const auto rank_at = [&](const std::vector<spot_rank>& ranks) -> const spot_rank& { return ranks[index]; };

	shared_pool pool("aresden", config.shared);
	for (const std::string_view bot : {"bot-000002", "bot-000003", "bot-000004"}) pool.add_visit(key, 30, build_kind::warrior, std::string(bot), {1200.0, prior * 3.0 * 1200.0 / 3600.0, 10.0, 0.0, 0.0});
	shared_reader reader;
	reader.pool = &pool;
	reader.bot = "bot-000001";
	reader.number = 1;
	reader.level = 30;
	reader.curiosity = 0.0;
	reader.caution = 0.5;
	input.shared = &reader;
	const std::vector<spot_rank> lifted = rank_spots(config.travel, data, spots, input);
	const double want = (prior * config.travel.prior_weight_seconds + 3.0 * prior * 1800.0) / (config.travel.prior_weight_seconds + 1800.0);
	checks.expect(rank_at(lifted).eligible && near_value(rank_at(lifted).estimate, want) && rank_at(lifted).shared_effect > 1.5
		&& near_value(rank_at(lifted).own_score, rank_at(plain).score), "shared ranking: three other bots' hour at three times the prior lifts a spot's estimate to the blend "
		"and its score above the pool-free score, which own_score keeps", std::format("estimate {:.0f} (want {:.0f}), effect x{:.2f}", rank_at(lifted).estimate, want,
		rank_at(lifted).shared_effect));

	// HH-0708: a slow door on the way to a spot on another map, learned by the faction, raises its route cost in the ranking
	const std::string_view enemy = enemy_town_of(input.location);
	std::optional<std::size_t> distant;
	std::optional<std::vector<std::string>> way;
	for (std::size_t i = 0; i < plain.size() && !distant; ++i)
	{
		if (!plain[i].eligible || spots[i].map == input.current_map) continue;
		way = find_map_route(data.world(), travel_settings{}, input.current_map, spots[i].map, 30, enemy);
		if (way && !way->empty()) distant = i;
	}
	if (distant)
	{
		shared_pool slow_door("aresden", config.shared);
		for (int i = 0; i < 10; ++i) slow_door.add_leg(lowercase_map_name(input.current_map), way->front(), config.shared.max_leg_seconds);
		reader.pool = &slow_door;
		const std::vector<spot_rank> slowed = rank_spots(config.travel, data, spots, input);
		reader.pool = &pool;
		checks.expect(slowed[*distant].route_cost > plain[*distant].route_cost && lifted[*distant].route_cost == plain[*distant].route_cost,
			"shared ranking: ten slow legs through the first door to a spot raise its route cost, while a pool with no legs leaves it as it was",
			std::format("{} route cost {} slowed, {} otherwise", spots[*distant].key(), slowed[*distant].route_cost, plain[*distant].route_cost));
	}
	else checks.expect(false, "shared ranking: a spot on another map is open to a level 30 Aresden warrior");

	// Its own record outweighs the pool
	std::vector<spot_stats> learned(1);
	learned[0].map = spot.map;
	learned[0].cell_x = spot.x;
	learned[0].cell_y = spot.y;
	learned[0].seconds = 20.0 * 3600.0;
	learned[0].exp = prior * 20.0;
	learned[0].visits = 10;
	input.learned = &learned;
	const std::vector<spot_rank> owned = rank_spots(config.travel, data, spots, input);
	checks.expect(rank_at(owned).eligible && std::abs(rank_at(owned).estimate - prior) < 0.05 * prior,
		"shared ranking: after 20 h of its own record at the prior's rate the pooled triple rate no longer moves the estimate (within 5%)",
		std::format("estimate {:.0f} against prior {:.0f}", rank_at(owned).estimate, prior));
	input.learned = nullptr;

	// Its own visits in the pool count nothing; a death by another bot and a crowd lower the score
	shared_pool mine("aresden", config.shared);
	mine.add_visit(key, 30, build_kind::warrior, "bot-000001", {3600.0, prior * 3.0, 10.0, 0.0, 0.0});
	reader.pool = &mine;
	const std::vector<spot_rank> own_only = rank_spots(config.travel, data, spots, input);
	reader.pool = &pool;
	shared_pool hurt = pool;
	hurt.add_death(spot.map, spot.x + 1, spot.y + 1, -1, 30, "bot-000002");
	for (int bot = 2; bot <= 5; ++bot) hurt.occupy(key, bot);
	reader.pool = &hurt;
	const std::vector<spot_rank> avoided = rank_spots(config.travel, data, spots, input);
	checks.expect(near_value(rank_at(own_only).estimate, rank_at(plain).estimate) && near_value(rank_at(own_only).score, rank_at(plain).score)
		&& rank_at(avoided).pooled.danger < 1.0 && rank_at(avoided).pooled.crowd < 1.0 && rank_at(avoided).score < rank_at(lifted).score
		&& rank_at(avoided).own_score == rank_at(lifted).own_score,
		"shared ranking: a pool of only the bot's own visits changes nothing; another bot's death near the spot and four bots there lower the score "
		"(danger and crowd) and leave own_score alone", std::format("own-only score {:.0f} against {:.0f}; avoided {:.0f} (danger x{:.2f}, crowd x{:.2f}) against {:.0f}",
		rank_at(own_only).score, rank_at(plain).score, rank_at(avoided).score, rank_at(avoided).pooled.danger, rank_at(avoided).pooled.crowd, rank_at(lifted).score));
}

/// <summary>d-197 "Low levels only": past travel.dummy_max_level a barracks dummy spot drops out while a real spot is open.</summary>
static void check_dummy_spots(check_list& checks, const game_data& data, const bot_config& config, spot_catalogue& catalogue)
{
	const std::vector<hunting_spot>& all = catalogue.spots();
	const auto dummy_spot = std::find_if(all.begin(), all.end(), [&](const hunting_spot& spot)
	{
		return std::all_of(spot.mix.begin(), spot.mix.end(), [&](const mix_entry& entry)
		{
			const npc_info* npc = data.npc(entry.npc_config_id);
			return entry.roaming || (npc && is_training_dummy(*npc));
		}) && spot.map.starts_with("arebrk");
	});
	if (dummy_spot == all.end())
	{
		checks.expect(false, "dummy spots: the catalogue has an Aresden barracks dummy spot");
		return;
	}
	const int line = config.travel.dummy_max_level;
	const auto ranked = [&](int level, const std::vector<hunting_spot>& spots)
	{
		travel_input input = sweep_input(data, config, "aresden", level, false);
		input.current_map = dummy_spot->map;
		return rank_spots(config.travel, data, spots, input);
	};
	// A real spot open both at the line and one past it
	const std::vector<spot_rank> at_line = ranked(line, all);
	const std::vector<spot_rank> past_line = ranked(line + 1, all);
	std::optional<hunting_spot> real;
	for (std::size_t i = 0; i < all.size() && i < at_line.size() && i < past_line.size() && !real; ++i)
	{
		const hunting_spot& spot = all[at_line[i].index];
		const bool barracks = spot.map.starts_with("arebrk") || spot.map.starts_with("elvbrk");
		if (!barracks && at_line[i].eligible && past_line[i].eligible) real = spot;
	}
	if (!real)
	{
		checks.expect(false, "dummy spots: a real spot is open past the level line");
		return;
	}
	const std::vector<hunting_spot> pair{*dummy_spot, *real};
	const std::vector<spot_rank> past = ranked(line + 1, pair);
	const std::vector<spot_rank> at = ranked(line, pair);
	const std::vector<spot_rank> only_dummies = ranked(line + 1, {*dummy_spot});
	checks.expect(past.size() == 2 && !past[0].eligible && past[0].why_not == "training dummies are for low levels (d-197)" && past[1].eligible
		&& at.size() == 2 && at[0].eligible && at[1].eligible && at[0].score > at[1].score && !only_dummies.empty() && only_dummies[0].eligible
		&& line == 10,
		"dummy spots (d-197): past dummy_max_level (10) the barracks dummies drop out while a real spot is open, and stay when none is; at the "
		"line they are ranked as any spot and outrank the real one",
		std::format("{} against {} at level {}: score {:.0f} against {:.0f} ({}{})", dummy_spot->key(), real->key(), line, at[0].score, at.size() > 1 ? at[1].score : 0.0,
			at.size() > 1 && at[1].eligible ? "open" : "shut: ", at.size() > 1 ? at[1].why_not : std::string_view{}));
}

/// <summary>HH-0772: a level 50 bot standing in its town, on the town spot it last hunted well, leaves for a 2ndmiddle or middleland spot the
/// pool measured at 3x the town spot's exp/h, where the old rules (whole stay bonuses, unshrunk pooled bad ends) kept it home; a level 5 bot keeps
/// its town or farm; thin pooled bad ends shrink by the time on their map and thick ones do not, and deaths are not shrunk.</summary>
static void check_venture_out(check_list& checks, const game_data& data, const bot_config& config, spot_catalogue& catalogue)
{
	const std::vector<hunting_spot>& all = catalogue.spots();
	// The code defaults, not the loaded bots.json: the thresholds below are for stay_bonus_fade_level 40, stay_bonus_floor_share 0.2 and
	// bad_end_confidence_seconds 7200
	const travel_settings travel;
	const shared_settings shared;
	constexpr int level = 50;
	travel_input input = sweep_input(data, config, "aresden", level, false);
	const std::vector<spot_rank> plain = rank_spots(travel, data, all, input);
	const auto best_on = [&](const auto& wanted) -> std::optional<std::size_t>
	{
		std::optional<std::size_t> best;
		for (std::size_t i = 0; i < plain.size(); ++i)
		{
			if (plain[i].eligible && wanted(all[plain[i].index].map) && (!best || plain[i].score > plain[*best].score)) best = i;
		}
		return best;
	};
	const auto town = best_on([](const std::string& map) { return map == "aresden"; });
	const auto outside = best_on([](const std::string& map) { return map == "2ndmiddle" || map == "middleland"; });
	if (!town || !outside)
	{
		checks.expect(false, "venture out: a level 50 Aresden warrior has an Aresden spot and a 2ndmiddle or middleland spot open");
		return;
	}
	const hunting_spot& home = all[plain[*town].index];
	const hunting_spot& away = all[plain[*outside].index];
	// The live pool's shape (2026-12-08, level 40-59): town 18k exp/h over many hours with few bad ends; 2ndmiddle and middleland 3x that from
	// short visits, 2.4 bad ends in the spot's hour (their maps measured 8-14 an hour), 2 h on the whole map
	constexpr double town_rate = 18000.0;
	const auto pool_of = [&](const shared_settings& settings)
	{
		auto pool = std::make_unique<shared_pool>("aresden", settings);
		for (const std::string_view bot : {"bot-000002", "bot-000003", "bot-000004"})
		{
			const std::string name(bot);
			pool->add_visit(home.key(), level, build_kind::warrior, name, {2400.0, town_rate * 2400.0 / 3600.0, 40.0, 0.0, 0.8 / 3.0});
			pool->add_visit("aresden 1,1", level, build_kind::warrior, name, {16.0 * 3600.0, 0.0, 0.0, 0.0, 0.0});
			pool->add_visit(away.key(), level, build_kind::warrior, name, {1200.0, 3.0 * town_rate * 1200.0 / 3600.0, 40.0, 0.0, 0.8});
			pool->add_visit(away.map + " 1,1", level, build_kind::warrior, name, {1200.0, 0.0, 0.0, 0.0, 0.0});
		}
		return pool;
	};
	const auto reader_of = [](const shared_pool& pool)
	{
		shared_reader reader;
		reader.pool = &pool;
		reader.bot = "bot-000001";
		reader.number = 1;
		reader.level = level;
		reader.curiosity = 0.0;
		reader.caution = 0.5;
		return reader;
	};
	const std::vector<hunting_spot> pair{home, away};
	input.last_spot = home.key();
	std::mt19937 random(7);
	const auto pool = pool_of(shared);
	const shared_reader reader = reader_of(*pool);
	input.shared = &reader;
	const std::vector<spot_rank> now = rank_spots(travel, data, pair, input);
	const auto picked = pick_spot(now, 0.0, random);
	shared_settings unshrunk = shared;
	unshrunk.bad_end_confidence_seconds = 0.0;
	travel_settings whole_bonus = travel;
	whole_bonus.stay_bonus_floor_share = 1.0;
	const auto old_pool = pool_of(unshrunk);
	const shared_reader old_reader = reader_of(*old_pool);
	input.shared = &old_reader;
	const std::vector<spot_rank> before = rank_spots(whole_bonus, data, pair, input);
	const auto picked_before = pick_spot(before, 0.0, random);
	const bool measured = now.size() == 2 && now[0].eligible && now[1].eligible && now[1].pooled.exp_rate > 2.9 * now[0].pooled.exp_rate;
	const double floor_stay = (1.0 + (travel.current_map_bonus - 1.0) * 0.2) * (1.0 + (travel.last_spot_bonus - 1.0) * 0.2);
	checks.expect(measured && picked == 1 && picked_before == 0 && std::abs(now[0].stay - floor_stay) < 1e-9 && before[0].stay > 1.8
		&& now[1].pooled.evidence < 0.6 && now[0].pooled.evidence > 0.95,
		"venture out (HH-0772): a level 50 warrior in Aresden on the town spot it hunted well leaves for a 2ndmiddle or middleland spot the pool "
		"measured at 3x the exp/h (a fifth of each stay bonus at level 50, the 2 h map's bad ends at half weight); the old rules kept it home",
		std::format("{} {:.0f} (exp/h {:.0f}, stay x{:.2f}) against {} {:.0f} (exp/h {:.0f}, pooled bad ends {:.2f}, evidence {:.2f}); before: {:.0f} against {:.0f}",
			home.key(), now.empty() ? 0.0 : now[0].score, now.empty() ? 0.0 : now[0].estimate, now.empty() ? 0.0 : now[0].stay, away.key(),
			now.size() < 2 ? 0.0 : now[1].score, now.size() < 2 ? 0.0 : now[1].estimate, now.size() < 2 ? 0.0 : now[1].pooled.bad_ends,
			now.size() < 2 ? 0.0 : now[1].pooled.evidence, before.empty() ? 0.0 : before[0].score, before.size() < 2 ? 0.0 : before[1].score));

	// Deadly stays deadly: two other bots' deaths at the away spot (not shrunk) keep the same level 50 bot home
	const auto deadly = pool_of(shared);
	for (const std::string_view bot : {"bot-000002", "bot-000003"}) deadly->add_death(away.map, away.x, away.y, -1, level, std::string(bot));
	const shared_reader deadly_reader = reader_of(*deadly);
	input.shared = &deadly_reader;
	const std::vector<spot_rank> deaths_ranked = rank_spots(travel, data, pair, input);
	checks.expect(deaths_ranked.size() == 2 && pick_spot(deaths_ranked, 0.0, random) == 0 && deaths_ranked[1].pooled.deaths >= 2.0,
		"venture out (HH-0772): two other bots' deaths at that spot keep the level 50 warrior home: the retune leaves real danger standing",
		deaths_ranked.size() < 2 ? std::string("no ranks") : std::format("{:.0f} against {:.0f} (pool danger x{:.2f})", deaths_ranked[0].score,
			deaths_ranked[1].score, deaths_ranked[1].pooled.danger));

	// A new bot keeps its town or its farm, with nearly all of each stay bonus
	travel_input young = sweep_input(data, config, "aresden", 5, false);
	young.last_spot = home.key();
	const std::vector<spot_rank> young_ranks = rank_spots(travel, data, all, young);
	const auto young_pick = pick_spot(young_ranks, 0.0, random);
	const std::string young_map = young_pick ? all[young_ranks[*young_pick].index].map : std::string();
	// Either map holds it by a stay bonus: the town spot by its map and last-spot bonuses (x1.79), a farm spot by the home farm's (x1.23)
	checks.expect((young_map == "aresden" || young_map == "arefarm") && young_ranks[*young_pick].stay > 1.2
		&& std::abs(stay_bonus_share(travel, 5) - (0.2 + 0.8 * 35.0 / 39.0)) < 1e-9 && stay_bonus_share(travel, 1) == 1.0
		&& std::abs(stay_bonus_share(travel, 40) - 0.2) < 1e-12 && std::abs(stay_bonus_share(travel, 90) - 0.2) < 1e-12,
		"venture out (HH-0772): a level 5 warrior keeps its town or farm, held there by a stay bonus at 92% of its weight (whole at level 1, "
		"stay_bonus_floor_share 0.2 from stay_bonus_fade_level 40)", young_pick ? std::format("{} (stay x{:.2f})", all[young_ranks[*young_pick].index].key(), young_ranks[*young_pick].stay)
		: std::string("no spot"));

	// Thin pooled bad ends shrink by the time on their map, thick ones keep their weight; a death near the spot is not shrunk
	hunting_spot spot{"huntzone1", 100, 100, 10, 10, 0, 1};
	const auto evidence_pool = [&](const shared_settings& settings, double map_hours)
	{
		auto made = std::make_unique<shared_pool>("aresden", settings);
		for (const std::string_view bot : {"bot-000002", "bot-000003", "bot-000004"})
		{
			made->add_visit(spot.key(), 25, build_kind::warrior, std::string(bot), {1200.0, 10000.0, 10.0, 0.0, 1.0});
			made->add_visit("huntzone1 300,300", 25, build_kind::warrior, std::string(bot), {(map_hours - 1.0) / 3.0 * 3600.0, 0.0, 0.0, 0.0, 0.0});
		}
		made->add_death(spot.map, 102, 102, -1, 25, "bot-000002");
		return made;
	};
	const auto read_of = [&](const shared_pool& made)
	{
		shared_reader by;
		by.pool = &made;
		by.bot = "bot-000001";
		by.number = 1;
		by.level = 25;
		by.curiosity = 0.0;
		by.caution = 0.5;
		return read_shared_spot(by, spot, travel.spot_reach_tiles);
	};
	const shared_spot_read thin = read_of(*evidence_pool(shared, 2.0));
	const shared_spot_read thick = read_of(*evidence_pool(shared, 100.0));
	const shared_spot_read raw = read_of(*evidence_pool(unshrunk, 2.0));
	const double confidence = shared.bad_end_confidence_seconds;
	const auto close_to = [](double a, double b) { return std::abs(a - b) <= 1e-9 * std::max(1.0, std::abs(b)); };
	checks.expect(raw.bad_ends > 0.0 && raw.evidence == 1.0 && close_to(thin.evidence, 7200.0 / (7200.0 + confidence))
		&& close_to(thick.evidence, 360000.0 / (360000.0 + confidence)) && close_to(thin.bad_ends, raw.bad_ends * thin.evidence)
		&& close_to(thick.bad_ends, raw.bad_ends * thick.evidence) && thick.evidence > 0.95 && thin.evidence < 0.6 && thin.danger == raw.danger
		&& thick.danger == raw.danger && raw.danger < 1.0,
		"venture out (HH-0772): 3 pooled bad ends with 2 h on their map count half (bad_end_confidence_seconds 7200), with 100 h 0.98, all with the key "
		"at 0; the death near the spot weighs the same in all three",
		std::format("raw {:.3f}, thin {:.3f} (x{:.2f}), thick {:.3f} (x{:.2f}), danger {:.2f}/{:.2f}/{:.2f}", raw.bad_ends, thin.bad_ends, thin.evidence,
			thick.bad_ends, thick.evidence, raw.danger, thin.danger, thick.danger));

	// The plan's debug line names the closed spots by reason and the chosen spot's score parts
	const std::string why = rank_breakdown(travel, all, plain, *outside, 3);
	checks.expect(why.starts_with("closed: ") && why.find("ranked: chosen " + away.key()) != std::string::npos && why.find(" / route ") != std::string::npos
		&& why.find("outside the map's level band") != std::string::npos, "venture out (HH-0772): the plan's ranking line counts the closed spots by "
		"reason and breaks the chosen and best other spots into their score parts", why.substr(0, 300));
}

/// <summary>HH-0783: a level 15-20 bot keeps off 2ndmiddle, whose helhounds, trolls and golems out-level it, as its destination and on the
/// way to elvfarm, unless a slip widens the limit; a level 40-59 bot's 2ndmiddle spots are the same with the rule on or off (HH-0772 kept);
/// its deaths on a map a route passes weigh on the spots beyond it.</summary>
static void check_map_danger(check_list& checks, const game_data& data, const bot_config& config, spot_catalogue& catalogue)
{
	const std::vector<hunting_spot>& all = catalogue.spots();
	const travel_settings travel;   // the code defaults: map_max_danger_share 0.04, death_route_share 0.5, map_caster_rule off, map_killer_min_danger 0.6
	travel_settings rule_off = travel;
	rule_off.map_max_danger_share = 0.0;
	rule_off.map_refused_below_level = 0;   // the helhound refusal (HH-0773) is part of the map rule
	// HH-0783 as it was (melee hits only): the checks of its own gains run on it, so a later rule does not rewrite them (HH-0773)
	travel_settings melee_only = travel;
	melee_only.map_caster_rule = false;
	melee_only.map_killer_min_danger = 0.0;
	melee_only.map_refused_below_level = 0;   // nor the helhound refusal (HH-0773), which shuts 2ndmiddle under 60
	travel_settings casters_on = travel;   // the caster rule is off by default: its trade is the Coordinator's call
	casters_on.map_caster_rule = true;
	const auto open_on = [&](const std::vector<spot_rank>& ranks, std::string_view map)
	{
		return std::count_if(ranks.begin(), ranks.end(), [&](const spot_rank& rank) { return rank.eligible && all[rank.index].map == map; });
	};
	const auto any_open = [](const std::vector<spot_rank>& ranks)
	{
		return std::any_of(ranks.begin(), ranks.end(), [](const spot_rank& rank) { return rank.eligible; });
	};
	const auto share_on = [&](const travel_input& input, std::string_view map, const travel_settings& settings)
	{
		return map_out_hit_share(settings, data, map, input);
	};
	// A bot at a level and the max HP a live bot had (the sweep's fighter has more)
	struct live_bot
	{
		int level = 0;
		int max_hp = 0;
		bool mage = false;
	};

	// The out-hit shares the sweep's warrior and mage read, levels 10-60 (the limit is 0.04 x (1.5 - caution))
	std::string table;
	for (const bool mage : {false, true})
	{
		for (int level = 10; level <= 60; level += 5)
		{
			const travel_input input = sweep_input(data, config, "aresden", level, mage);
			table += std::format(" {}{} ({} HP):", mage ? "m" : "w", level, input.me.max_hp);
			for (const std::string_view map : {"2ndmiddle", "huntzone2", "middleland", "dglv2", "arefarm", "aresdend1", "areuni"})
			{
				table += std::format(" {:.2f}/{:.2f}", share_on(input, map, melee_only), share_on(input, map, casters_on));
			}
		}
	}
	checks.expect(!data.map_population("2ndmiddle").empty() && data.map_population("nowhere").empty(),
		"map danger (HH-0783): 2ndmiddle's population is its spawn areas and random fill; out-hit share (melee only / with the casters, HH-0773) on 2ndmiddle, huntzone2, middleland, dglv2, arefarm, aresdend1, areuni", table);

	// Level 15-20 at the HP the live dead had (bothost.log 2026-12-08: bot-000389 level 15 101 HP, bot-000370 level 19 99 HP, bot-000274
	// level 17 133 HP) and bot-000389's caution 0.24: no 2ndmiddle spot at slack 0, some spot open; a slip's full slack reopens them
	bool young_closed = true;
	bool young_slip = true;
	std::string young;
	for (const live_bot& bot : {live_bot{15, 101, false}, live_bot{19, 99, false}, live_bot{17, 133, false}, live_bot{15, 116, true}})
	{
		travel_input input = sweep_input(data, config, "aresden", bot.level, bot.mage);
		input.me.max_hp = input.me.hp = bot.max_hp;
		input.me.caution = 0.24;
		input.current_map = "arefarm";
		const std::vector<spot_rank> ranks = rank_spots(travel, data, all, input);
		input.danger_slack = 1.0;
		const std::vector<spot_rank> slipped = rank_spots(travel, data, all, input);
		const auto closed = open_on(ranks, "2ndmiddle");
		young_closed = young_closed && closed == 0 && any_open(ranks);
		young_slip = young_slip && (bot.mage || open_on(slipped, "2ndmiddle") > 0);   // the mage's 2ndmiddle spots stay shut by their own danger share
		young += std::format(" {}{} {} HP: share {:.3f}, {} open, {} with slack 1;", bot.mage ? "m" : "w", bot.level, bot.max_hp, share_on(input, "2ndmiddle", travel),
			closed, open_on(slipped, "2ndmiddle"));
	}
	checks.expect(young_closed, "map danger (HH-0783): a level 15-20 Aresden warrior or mage at arefarm has no 2ndmiddle spot open and somewhere to hunt", young);
	checks.expect(young_slip, "map danger (HH-0783): a slip's slack (d-182, danger_slack 1) reopens 2ndmiddle to the level 15-20 warriors: only a slip walks in", young);

	// Transit: a level 17 traveller at arefarm whose way to elvfarm passes 2ndmiddle has no elvfarm spot open
	const auto passes = find_map_route(data.world(), travel, "arefarm", "elvfarm", 17);
	travel_input traveller = sweep_input(data, config, "aresden", 17, false);
	traveller.me.max_hp = traveller.me.hp = 101;
	traveller.me.caution = 0.24;
	traveller.location = "NONE";
	traveller.current_map = "arefarm";
	const std::vector<spot_rank> transit = rank_spots(travel, data, all, traveller);
	const bool via_2ndmiddle = passes && std::find(passes->begin(), passes->end(), "2ndmiddle") != passes->end();
	const std::vector<spot_rank> transit_off = rank_spots(rule_off, data, all, traveller);
	// Every elvfarm spot the rule off leaves open is closed for the way, not for its own map
	int crossing = 0;
	bool all_for_the_way = true;
	for (std::size_t i = 0; i < transit.size() && i < transit_off.size(); ++i)
	{
		if (all[transit[i].index].map != "elvfarm" || !transit_off[i].eligible) continue;
		++crossing;
		all_for_the_way = all_for_the_way && transit[i].why_not == why_not_way_out_hits;
	}
	checks.expect(via_2ndmiddle && open_on(transit, "elvfarm") == 0 && crossing > 0 && all_for_the_way,
		"map danger (HH-0783): a level 17 traveller at arefarm whose way to elvfarm crosses 2ndmiddle has each elvfarm spot the rule off leaves open closed "
		"for the way (why_not_way_out_hits)", std::format("route {}; {} elvfarm spots open with the rule off", passes ? join_route(*passes) : std::string("none"), crossing));

	// Level 40-59: 2ndmiddle's spots are the same with the melee rule on and off (HH-0773's caster rule closes them on purpose: checked below)
	bool kept = true;
	std::string old;
	for (const bool mage : {false, true})
	{
		for (const int level : {40, 45, 50, 55, 59})
		{
			const travel_input input = sweep_input(data, config, "aresden", level, mage);
			const auto on = open_on(rank_spots(melee_only, data, all, input), "2ndmiddle");
			const auto off = open_on(rank_spots(rule_off, data, all, input), "2ndmiddle");
			kept = kept && on == off && (mage || on > 0);
			old += std::format(" {}{}: {}/{};", mage ? "m" : "w", level, on, off);
		}
	}
	checks.expect(kept, "map danger (HH-0783): a level 40-59 warrior or mage has the same 2ndmiddle spots open with the melee rule on and off (the HH-0772 gain kept)", old);

	// At the HP the live bots had (bothost.log 2026-12-08: level 40-49 warriors 215 min, 257 p25, 270 median; level 30-39 mages 151 median;
	// level 10-29 warriors 129 and 148 median): every map whose open spots the rule changes, open on/off
	std::string changed;
	for (const live_bot& bot : {live_bot{15, 129, false}, live_bot{25, 148, false}, live_bot{35, 151, true}, live_bot{44, 215, false}, live_bot{44, 257, false},
		live_bot{47, 270, false}, live_bot{55, 301, false}})
	{
		travel_input input = sweep_input(data, config, "aresden", bot.level, bot.mage);
		input.me.max_hp = input.me.hp = bot.max_hp;
		const std::vector<spot_rank> on = rank_spots(travel, data, all, input);
		const std::vector<spot_rank> off = rank_spots(rule_off, data, all, input);
		std::map<std::string, std::pair<int, int>> counts;
		for (std::size_t i = 0; i < on.size() && i < off.size(); ++i)
		{
			auto& [open_with, open_without] = counts[all[on[i].index].map];
			open_with += on[i].eligible ? 1 : 0;
			open_without += off[i].eligible ? 1 : 0;
		}
		changed += std::format(" {}{} {} HP:", bot.mage ? "m" : "w", bot.level, bot.max_hp);
		for (const auto& [map, count] : counts)
		{
			if (count.first != count.second) changed += std::format(" {} {}/{}", map, count.first, count.second);
		}
		changed += ";";
	}
	hb::logger::log("brain-check NOTE map danger (HH-0783): maps whose open spots the rule changes at live HP (on/off):{}", changed);

	// Own deaths on a passed map: a level 45 traveller's two deaths on 2ndmiddle weigh on the elvfarm spots beyond it, not on arefarm's
	travel_input veteran = sweep_input(data, config, "aresden", 45, false);
	veteran.location = "NONE";
	veteran.current_map = "arefarm";
	const std::vector<death_record> deaths{{"2ndmiddle", 125, 116, "npc.helhound.name", 45, 100.0, 14, 0}, {"2ndmiddle", 130, 150, "npc.troll.name", 45, 200.0, 17, 0}};
	veteran.deaths = &deaths;
	veteran.play_seconds = 300.0;
	const std::vector<spot_rank> remembered = rank_spots(melee_only, data, all, veteran);   // the route deaths alone (the caster rule shuts 2ndmiddle's way)
	const auto factor_on = [&](std::string_view map)
	{
		double worst = 1.0;
		for (const spot_rank& rank : remembered)
		{
			if (rank.eligible && all[rank.index].map == map) worst = std::min(worst, rank.death_factor);
		}
		return worst;
	};
	const double weight = std::exp(-200.0 / travel.death_memory_seconds) + std::exp(-100.0 / travel.death_memory_seconds);
	const double expected = 1.0 / (1.0 + (travel.danger_factor_base + travel.danger_factor_per_caution * veteran.me.caution) * weight * travel.death_route_share);
	// A spot slip tests the area and kind part alone (spot_death_factor): the route's deaths weigh the score, not the slip
	const bool slip_part_whole = std::all_of(remembered.begin(), remembered.end(), [&](const spot_rank& rank)
	{
		return !rank.eligible || all[rank.index].map != "elvfarm" || rank.spot_death_factor == 1.0;
	});
	checks.expect(open_on(remembered, "elvfarm") > 0 && std::abs(factor_on("elvfarm") - expected) < 1e-9 && factor_on("arefarm") == 1.0 && slip_part_whole,
		"map danger (HH-0783): two deaths on 2ndmiddle weigh death_route_share each on the elvfarm spots a traveller reaches across it, not on arefarm's; "
		"their spot_death_factor, which a slip tests, stays 1",
		std::format("{} elvfarm spots open, x{:.3f} (expected x{:.3f}), arefarm x{:.3f}", open_on(remembered, "elvfarm"), factor_on("elvfarm"), expected,
			factor_on("arefarm")));

	// HH-0773 (live 03:18-03:28: 11 of 13 deaths were helhounds on 2ndmiddle, levels 27-48, 7 crossing the map to a spot and 4 in a flight
	// after hunting): at the live HP the casters count, so 2ndmiddle closes by the map rule itself (not the nowhere-open fallback) and
	// somewhere stays open. The trade (what stays open and its best estimate, rule on) is printed for the Coordinator; off by default, 2ndmiddle
	// stays as it was
	bool casters_close = true;
	bool default_kept = true;
	std::string trade;
	for (const live_bot& bot : {live_bot{36, 151, true}, live_bot{38, 158, true}, live_bot{44, 257, false}, live_bot{46, 288, false}, live_bot{48, 296, false}})
	{
		travel_input input = sweep_input(data, config, "aresden", bot.level, bot.mage);
		input.me.max_hp = input.me.hp = bot.max_hp;
		input.me.caution = 0.5;
		input.current_map = "aresden";
		travel_settings unrefused = travel;   // the defaults bar the helhound refusal (HH-0773), which shuts 2ndmiddle under 60 by design
		unrefused.map_refused_below_level = 0;
		default_kept = default_kept && open_on(rank_spots(unrefused, data, all, input), "2ndmiddle") == open_on(rank_spots(melee_only, data, all, input), "2ndmiddle");
		const std::vector<spot_rank> ranks = rank_spots(casters_on, data, all, input);
		int shut_by_casters = 0;
		std::map<std::string, std::pair<int, double>> open_maps;
		for (const spot_rank& rank : ranks)
		{
			const hunting_spot& spot = all[rank.index];
			if (spot.map == "2ndmiddle" && rank.why_not == why_not_map_out_hits) ++shut_by_casters;
			if (!rank.eligible) continue;
			auto& [count, best] = open_maps[spot.map];
			++count;
			best = std::max(best, rank.estimate);
		}
		casters_close = casters_close && open_on(ranks, "2ndmiddle") == 0 && shut_by_casters > 0 && any_open(ranks);
		trade += std::format(" {}{} {} HP: 2ndmiddle share {:.3f} (melee {:.3f}), {} of its spots shut by the map rule; open:", bot.mage ? "m" : "w", bot.level,
			bot.max_hp, share_on(input, "2ndmiddle", casters_on), share_on(input, "2ndmiddle", melee_only), shut_by_casters);
		for (const auto& [map, open] : open_maps) trade += std::format(" {} {} ({:.0f}/h)", map, open.first, open.second);
		trade += ";";
	}
	checks.expect(casters_close, "map danger (HH-0773): with map_caster_rule on, level 36-48 bots at the live HP count helhounds and cyclopes (casters "
		"they would not fight), so 2ndmiddle's spots close by the map rule itself and some spot stays open", trade);
	checks.expect(!travel.map_caster_rule && default_kept, "map danger (HH-0773): map_caster_rule is off by default and the default rule leaves those "
		"bots' 2ndmiddle spots as the melee rule does (the helhound refusal aside)");

	// A kind that killed it counts on every map while the death weighs travel.map_killer_min_danger: a stone golem death on huntzone1 raises
	// 2ndmiddle's share for a level 45 warrior; long after, it does not
	travel_input golem_victim = sweep_input(data, config, "aresden", 45, false);
	golem_victim.me.max_hp = golem_victim.me.hp = 288;
	const double before_death = share_on(golem_victim, "2ndmiddle", travel);
	const std::vector<death_record> one_golem_death{{"huntzone1", 104, 115, "npc.stone_golem.name", 45, 100.0, 13, 0}};
	golem_victim.deaths = &one_golem_death;
	golem_victim.play_seconds = 200.0;
	const double one_death = share_on(golem_victim, "2ndmiddle", travel);
	const std::vector<death_record> golem_death{{"huntzone1", 104, 115, "npc.stone_golem.name", 45, 100.0, 13, 0},
		{"huntzone1", 110, 120, "npc.stone_golem.name", 45, 150.0, 13, 0}};
	golem_victim.deaths = &golem_death;
	const double fresh = share_on(golem_victim, "2ndmiddle", travel);
	golem_victim.play_seconds = 100.0 + 8.0 * 3600.0;
	const double faded = share_on(golem_victim, "2ndmiddle", travel);
	travel_settings killer_off = travel;
	killer_off.map_killer_min_danger = 0.0;
	golem_victim.play_seconds = 200.0;
	const double off_share = share_on(golem_victim, "2ndmiddle", killer_off);
	checks.expect(travel.map_killer_min_danger == 0.6 && one_death == before_death && fresh > before_death && faded == before_death
		&& off_share == before_death, "map danger (HH-0773): one stone golem death on huntzone1 does not count golems against 2ndmiddle; two "
		"fresh ones do; 8 h of play later, or with map_killer_min_danger 0, they do not",
		std::format("share {:.3f} before, {:.3f} after one death, {:.3f} after two, {:.3f} faded, {:.3f} off", before_death, one_death, fresh, faded, off_share));

	// The killer rule's trade (review): what two recent deaths by a kind close, and what stays open, against the rule off
	const auto open_maps_of = [&](const std::vector<spot_rank>& ranks)
	{
		std::map<std::string, std::pair<int, double>> maps;
		for (const spot_rank& rank : ranks)
		{
			if (!rank.eligible) continue;
			auto& [count, best] = maps[all[rank.index].map];
			++count;
			best = std::max(best, rank.estimate);
		}
		return maps;
	};
	std::string killer_trade;
	struct killer_case
	{
		live_bot bot;
		std::string_view kind;
		int config_id = 0;
		std::string_view map;
	};
	for (const killer_case& each : {killer_case{{46, 288, false}, "helhound", 14, "2ndmiddle"}, killer_case{{38, 158, true}, "helhound", 14, "2ndmiddle"},
		killer_case{{44, 257, false}, "cyclops", 18, "aresdend1"}, killer_case{{30, 207, false}, "orc", 5, "2ndmiddle"}})
	{
		travel_input input = sweep_input(data, config, "aresden", each.bot.level, each.bot.mage);
		input.me.max_hp = input.me.hp = each.bot.max_hp;
		input.me.caution = 0.5;
		input.current_map = "aresden";
		const std::vector<death_record> two_deaths{{std::string(each.map), 120, 100, "x", each.bot.level, 100.0, each.config_id, 0},
			{std::string(each.map), 125, 105, "x", each.bot.level, 150.0, each.config_id, 0}};
		input.deaths = &two_deaths;
		input.play_seconds = 200.0;
		const auto with_rule = open_maps_of(rank_spots(travel, data, all, input));
		const auto without = open_maps_of(rank_spots(killer_off, data, all, input));
		killer_trade += std::format(" {}{} {} HP, 2 {} deaths: closes", each.bot.mage ? "m" : "w", each.bot.level, each.bot.max_hp, each.kind);
		for (const auto& [map, open] : without)
		{
			const auto kept = with_rule.find(map);
			const int left = kept != with_rule.end() ? kept->second.first : 0;
			if (left != open.first) killer_trade += std::format(" {} {}/{}", map, left, open.first);
		}
		killer_trade += "; open:";
		for (const auto& [map, open] : with_rule) killer_trade += std::format(" {} {} ({:.0f}/h)", map, open.first, open.second);
		killer_trade += ";";
	}
	// A town is no map passed on the way (review): a level 30 with two orc deaths, out on middleland, still has arefarm open through
	// aresden, whose outskirts' orcs the killer rule now counts
	{
		travel_input input = sweep_input(data, config, "aresden", 30, false);
		input.me.max_hp = input.me.hp = 207;
		input.me.caution = 0.5;
		input.current_map = "middleland";
		input.position.reset();
		const std::vector<death_record> orc_deaths{{"2ndmiddle", 120, 100, "x", 30, 100.0, 5, 0}, {"2ndmiddle", 125, 105, "x", 30, 150.0, 5, 0}};
		input.deaths = &orc_deaths;
		input.play_seconds = 200.0;
		const std::vector<spot_rank> ranks = rank_spots(travel, data, all, input);
		const int farm_open = open_on(ranks, "arefarm");
		checks.expect(farm_open > 0, "map danger (HH-0773 review): a level 30 warrior with two orc deaths, on middleland, still has arefarm "
			"open through aresden (a town is no map passed on the way for the map and killer rules)",
			std::format("arefarm {} open; aresden's own share {:.3f}", farm_open, share_on(input, "aresden", travel)));
	}

	// How long two deaths by a kind keep it over the bar, by play time since (default memory, level 46)
	const std::vector<death_record> pair_of_deaths{{"huntzone1", 104, 115, "x", 46, 0.0, 13, 0}, {"huntzone1", 110, 120, "x", 46, 0.0, 13, 0}};
	std::string fading;
	for (const double hours : {0.0, 0.5, 1.0, 1.5, 2.0, 3.0, 4.0})
	{
		fading += std::format(" {:.1f} h {:.3f}", hours, kind_danger(pair_of_deaths, 13, hours * 3600.0, death_weighting_for(travel, 46)));
	}
	hb::logger::log("brain-check NOTE map danger (HH-0773): the killer rule's trade (open spots with/without, then what stays open):{} two "
		"deaths' kind danger by play since:{}", killer_trade, fading);
}

/// <summary>HH-0773 trade (live 06:17-06:48: 9 of 12 deaths helhounds on 2ndmiddle, levels 27-45): what each of three ways to keep bots off
/// them closes and leaves open, at live HP. (a) the population's deaths of the band weigh as its own (the map, killer and death rules);
/// (b) 2ndmiddle spots far from a door score lower by recent sightings (closes nothing); (c) the helhound counts in the map rule under
/// travel.map_refused_below_level (60 by default; 40 and 50 shown, and 50, 55, 60 against 40).</summary>
static void check_helhound_trade(check_list& checks, const game_data& data, const bot_config& config, spot_catalogue& catalogue)
{
	const std::vector<hunting_spot>& all = catalogue.spots();
	const travel_settings& travel = config.travel;
	const world_data& world = data.world();
	constexpr int helhound = 14;
	struct live_bot
	{
		std::string_view town;
		int level = 0;
		int max_hp = 0;
		bool mage = false;
	};
	struct by_map
	{
		int open = 0;
		double best = 0.0;
	};
	const auto open_maps = [&](const std::vector<spot_rank>& ranks)
	{
		std::map<std::string, by_map> maps;
		for (const spot_rank& rank : ranks)
		{
			if (!rank.eligible) continue;
			by_map& entry = maps[all[rank.index].map];
			++entry.open;
			entry.best = std::max(entry.best, rank.estimate);
		}
		return maps;
	};
	const auto closes = [](const std::map<std::string, by_map>& before, const std::map<std::string, by_map>& after)
	{
		std::string text;
		for (const auto& [map, entry] : before)
		{
			const auto kept = after.find(map);
			const int left = kept != after.end() ? kept->second.open : 0;
			if (left != entry.open) text += std::format(" {} {}/{}", map, left, entry.open);
		}
		return text.empty() ? std::string(" nothing") : text;
	};
	const auto best_other = [](const std::map<std::string, by_map>& maps)
	{
		std::string text;
		std::vector<std::pair<double, std::string>> ranked;
		for (const auto& [map, entry] : maps) ranked.emplace_back(entry.best, map);
		std::sort(ranked.rbegin(), ranked.rend());
		for (std::size_t i = 0; i < ranked.size() && i < 3; ++i) text += std::format(" {} {:.0f}/h", ranked[i].second, ranked[i].first);
		return text;
	};
	// The pool's deaths in each band, 06:17-06:48 (bothost.log), at their tiles and kinds
	const auto pool_deaths = [](int level) -> std::vector<death_record>
	{
		const auto at = [level](std::string_view map, int x, int y, int kind, double when)
		{
			return death_record{std::string(map), x, y, "x", level, when, kind, 0};
		};
		if (level < 30) return {at("2ndmiddle", 88, 85, 14, 100), at("2ndmiddle", 100, 73, 14, 120), at("2ndmiddle", 170, 37, 14, 140),
			at("huntzone2", 106, 99, 16, 110), at("huntzone2", 99, 107, 16, 130)};
		if (level < 40) return {at("2ndmiddle", 162, 176, 14, 100), at("2ndmiddle", 66, 88, 14, 110), at("2ndmiddle", 127, 79, 14, 120),
			at("2ndmiddle", 181, 144, 14, 130), at("2ndmiddle", 192, 110, 12, 140)};
		if (level < 50) return {at("2ndmiddle", 174, 79, 14, 100), at("2ndmiddle", 90, 156, 14, 110), at("2ndmiddle", 128, 103, 14, 120),
			at("middleland", 419, 308, 36, 130), at("middleland", 74, 391, 18, 135), at("middled1x", 73, 91, 18, 140)};
		return {};
	};
	// (b): 2ndmiddle spots whose centre is more than far_tiles from every door; their score x 1 / (1 + per_sighting x sightings)
	constexpr int far_tiles = 15;
	constexpr double per_sighting = 0.5;
	constexpr int sightings = 3;
	std::vector<tile_pos> doors;
	for (const teleport_row& row : world.teleports_from("2ndmiddle"))
	{
		for (const tile_pos tile : world.door_tiles("2ndmiddle", row.dest_map)) doors.push_back(tile);
	}
	const auto door_tiles_off = [&](const hunting_spot& spot)
	{
		const tile_pos centre{spot.x + spot.width / 2, spot.y + spot.height / 2};
		int nearest = 1 << 20;
		for (const tile_pos door : doors) nearest = std::min(nearest, std::max(std::abs(door.x - centre.x), std::abs(door.y - centre.y)));
		return nearest;
	};
	std::string spots_far;
	int far_count = 0;
	int near_count = 0;
	for (const hunting_spot& spot : all)
	{
		if (spot.map != "2ndmiddle") continue;
		const int off = door_tiles_off(spot);
		(off > far_tiles ? far_count : near_count) += 1;
		spots_far += std::format(" {},{}:{}", spot.x, spot.y, off);
	}

	// The baseline is the refusal off; (c) at 40 (the first gate) and at 50; the default is 60
	travel_settings off = travel;
	off.map_refused_below_level = 0;
	travel_settings at_40 = travel;
	at_40.map_refused_below_level = 40;
	travel_settings at_50 = travel;
	at_50.map_refused_below_level = 50;
	std::string table;
	for (const live_bot& bot : {live_bot{"aresden", 25, 148, false}, live_bot{"elvine", 27, 170, false}, live_bot{"aresden", 30, 207, false},
		live_bot{"aresden", 35, 151, true}, live_bot{"elvine", 38, 158, true}, live_bot{"aresden", 44, 257, false}, live_bot{"aresden", 47, 270, false},
		live_bot{"aresden", 55, 301, false}})
	{
		travel_input input = sweep_input(data, config, bot.town, bot.level, bot.mage);
		input.me.max_hp = input.me.hp = bot.max_hp;
		input.me.caution = 0.5;
		const std::vector<spot_rank> plain = rank_spots(off, data, all, input);
		const auto base = open_maps(plain);
		const auto with_refusal = open_maps(rank_spots(at_40, data, all, input));
		const auto with_refusal_50 = open_maps(rank_spots(at_50, data, all, input));
		// (a)
		const std::vector<death_record> pooled = pool_deaths(bot.level);
		input.deaths = &pooled;
		input.play_seconds = 200.0;
		const auto with_pool = open_maps(rank_spots(off, data, all, input));
		input.deaths = nullptr;
		// (b): the best score with and without the far-spot factor, and where it lies
		double best_plain = 0.0;
		double best_ranked = 0.0;
		std::string pick_plain;
		std::string pick_ranked;
		for (const spot_rank& rank : plain)
		{
			if (!rank.eligible) continue;
			const hunting_spot& spot = all[rank.index];
			const double factor = spot.map == "2ndmiddle" && door_tiles_off(spot) > far_tiles ? 1.0 / (1.0 + per_sighting * sightings) : 1.0;
			if (rank.score > best_plain)
			{
				best_plain = rank.score;
				pick_plain = spot.key();
			}
			if (rank.score * factor > best_ranked)
			{
				best_ranked = rank.score * factor;
				pick_ranked = spot.key();
			}
		}
		const auto middle = base.find("2ndmiddle");
		table += std::format(" {}{} {} ({} HP): 2ndmiddle {} open ({:.0f}/h); best{} | (a) closes{} | (b) top {} -> {} | (c) under 40 closes{}; "
			"under 50 closes{}; then best{};", bot.mage ? "m" : "w", bot.level, bot.town, bot.max_hp, middle != base.end() ? middle->second.open : 0,
			middle != base.end() ? middle->second.best : 0.0, best_other(base), closes(base, with_pool), pick_plain, pick_ranked,
			closes(base, with_refusal), closes(base, with_refusal_50), best_other(with_refusal));
	}

	// The refused share of every map with any (live 08:41-09:38: 2ndmiddle 4.1%, under the map limit of a bot below caution 0.48)
	std::string refused_maps;
	for (const auto& [name, info] : world.maps())
	{
		const double share = map_refused_share(travel, data, name, 1);
		if (share > 0.0) refused_maps += std::format(" {} {:.3f}{}", name, share, map_refused_closes(travel, share, 0.0) ? " shut" : "");
	}
	checks.expect(map_refused_closes(travel, map_refused_share(travel, data, "2ndmiddle", 59), 0.0) && map_refused_share(travel, data, "2ndmiddle", 60) == 0.0
		&& !map_refused_closes(travel, 0.0, 0.0) && !map_refused_closes(travel, 0.5, 1.0),
		"helhound refusal (HH-0773): 2ndmiddle's helhounds shut it at level 59 and count for nothing at 60; no share shuts nothing; a slip's full "
		"slack (d-182) reopens a map half helhounds", std::format("refused share by map (map_refused_min_share {:.3f}):{}", travel.map_refused_min_share,
		refused_maps));

	// The default (c), gate travel.map_refused_below_level (60): for every warrior and mage of either town or none, caution 0, 0.25, 0.4, 0.5
	// and 1, at the sweep's HP and 70% of it, the refusal closes under 40 only the helhound maps (2ndmiddle, and for a level 39 warrior at
	// caution 0.25 its d1 map, which the out-hit share left open to it); at 40 up to the gate only those and the maps whose way in crosses a
	// helhound map (dglv2 and dglv3 through aresdend1 or elvined1, 10.5% helhounds); always leaving somewhere open; at the gate and above
	// (60, 61) nothing changes
	const int gate = travel.map_refused_below_level;
	const std::set<std::string> hound_home_maps{"2ndmiddle", "aresdend1", "elvined1"};
	const std::set<std::string> helhound_route_maps{"2ndmiddle", "dglv2", "dglv3", "aresdend1", "elvined1"};
	bool only_2ndmiddle = true;
	bool only_helhound_maps = true;
	bool at_gate_same = true;
	std::string odd;
	std::string d1_under_40;   // the cases under 40 that lose a d1 map too
	std::map<double, int> kept_open;     // under the gate, by caution: 2ndmiddle open before and still open
	std::map<double, int> open_before;   // under the gate, by caution: 2ndmiddle open with the rule off
	int cases_under_gate = 0;
	std::vector<int> levels;
	for (int level = 20; level <= 59; level += 3) levels.push_back(level);
	levels.insert(levels.end(), {39, 40, 60, 61});
	for (const std::string_view town : {"aresden", "elvine", "traveller"})
	{
		for (const bool mage : {false, true})
		{
			for (const int level : levels)
			{
				for (const auto [hp_share_pct, caution] : {std::pair{0, 0.0}, std::pair{0, 0.25}, std::pair{0, 0.4}, std::pair{0, 0.5}, std::pair{0, 1.0},
					std::pair{70, 0.0}, std::pair{70, 0.25}, std::pair{70, 0.4}, std::pair{70, 0.5}, std::pair{70, 1.0}})
				{
					// A traveller (no citizenship) lives in aresden and may hunt both farms: its ways to them may cross 2ndmiddle
					const bool traveller = town == "traveller";
					travel_input input = sweep_input(data, config, traveller ? "aresden" : town, level, mage);
					if (traveller) input.location = "NONE";
					if (hp_share_pct > 0) input.me.max_hp = input.me.hp = std::max(input.me.max_hp * hp_share_pct / 100, 1);   // a live bot has less
					input.me.caution = caution;
					const auto before = open_maps(rank_spots(off, data, all, input));
					const auto after = open_maps(rank_spots(travel, data, all, input));
					std::vector<std::string> lost;
					for (const auto& [map, entry] : before)
					{
						const auto kept = after.find(map);
						if (kept == after.end() || kept->second.open != entry.open) lost.push_back(map);
					}
					const bool had_middle = before.contains("2ndmiddle");
					const bool middle_open = after.contains("2ndmiddle");
					if (level < gate)
					{
						cases_under_gate += caution == 0.5 ? 1 : 0;
						open_before[caution] += had_middle ? 1 : 0;
						kept_open[caution] += had_middle && middle_open ? 1 : 0;
					}
					// Under 40 only 2ndmiddle, but for the one known case (a full-HP level 39 warrior at caution 0.25) that loses its d1 map too
					const bool d1_case = !mage && level == 39 && hp_share_pct == 0 && caution == 0.25;
					const bool under_40_allowed = std::ranges::all_of(lost, [&](const std::string& map)
					{
						return map == "2ndmiddle" || (d1_case && hound_home_maps.contains(map));
					});
					const bool only_route = std::ranges::all_of(lost, [&](const std::string& map) { return helhound_route_maps.contains(map); });
					const bool right = level >= gate ? lost.empty() : (level < 40 ? under_40_allowed : only_route) && !after.empty();
					(level >= gate ? at_gate_same : level < 40 ? only_2ndmiddle : only_helhound_maps) &= right;
					const auto line = std::format(" {}{} {} {} HP caution {:.2f}:{};", mage ? "m" : "w", level, town, input.me.max_hp, caution, closes(before, after));
					if (!right) odd += line;
					else if (level < 40 && std::ranges::any_of(lost, [](const std::string& map) { return map != "2ndmiddle"; })) d1_under_40 += line;
				}
			}
		}
	}
	// It proves the rule closes 2ndmiddle whatever the caution: open to some caution-0 bots with it off, and to none at any caution with it on
	const bool shut_at_every_caution = std::ranges::all_of(kept_open, [](const auto& entry) { return entry.second == 0; });
	std::string by_caution;
	for (const auto& [caution, open] : open_before) by_caution += std::format(" caution {:.2f} {}/{}", caution, open, kept_open[caution]);
	checks.expect(travel.map_refused_kinds == std::vector<std::string>{"helhound"} && gate == 60 && only_2ndmiddle && only_helhound_maps && at_gate_same
		&& open_before[0.0] > 0 && kept_open.size() == 5 && shut_at_every_caution,
		"helhound refusal (HH-0773): by default a map helhounds are map_refused_min_share of is shut under level 60; for every warrior and mage "
		"of either town or none (full and 70% HP, caution 0, 0.25, 0.4, 0.5 and 1) it closes under 40 only 2ndmiddle (and aresdend1/elvined1 "
		"only for a full-HP level 39 warrior at caution 0.25), at 40-59 only those and the helhound route maps (dglv2, dglv3), with somewhere left open; at every caution it shuts "
		"2ndmiddle for every bot it was open to (some at caution 0); at 60 and 61 nothing changes",
		std::format("{}; under 40 a d1 map closes too for:{}; under the gate, 2ndmiddle open with the rule off / still open with it on:{} (of {} each)",
		odd.empty() ? std::string("as expected") : odd, d1_under_40.empty() ? std::string(" none") : d1_under_40, by_caution, cases_under_gate));
	// A refused kind's name that matches no npc is reported (startup warns of it once); repeats once, real names never
	const std::vector<std::string> unknown = unknown_npc_kinds(data, {"helhound", "no_such_kind", "cyclops", "no_such_kind"});
	checks.expect(unknown == std::vector<std::string>{"no_such_kind"} && unknown_npc_kinds(data, travel.map_refused_kinds).empty(),
		"helhound refusal (HH-0773): a map_refused_kinds name that matches no npc is reported once, the default list matches",
		std::format("{} unknown", unknown.size()));

	// The gate's trade above 40 (live 07:24-08:08: every helhound death at 40-52, half of them on 2ndmiddle): what a gate of 50, 55 or 60
	// closes against 40 for level 40-59 warriors and mages of either town, caution 0.5 and 1, full and 70% HP; per map the cases it closes
	// in, their levels and the best estimate it had there
	std::string gates;
	for (const int trial_gate : {50, 55, 60})
	{
		travel_settings raised = travel;
		raised.map_refused_below_level = trial_gate;
		for (const double caution : {0.5, 1.0})
		{
			struct lost
			{
				int cases = 0;
				int low = 1000;
				int high = 0;
				double best = 0.0;
			};
			std::map<std::string, lost> maps;
			int cases = 0;
			for (const std::string_view town : {"aresden", "elvine"})
			{
				for (const bool mage : {false, true})
				{
					for (const int level : {40, 43, 46, 49, 52, 55, 58})
					{
						for (const int hp_share_pct : {100, 70})
						{
							travel_input input = sweep_input(data, config, town, level, mage);
							input.me.max_hp = input.me.hp = std::max(input.me.max_hp * hp_share_pct / 100, 1);
							input.me.caution = caution;
							++cases;
							const auto before = open_maps(rank_spots(at_40, data, all, input));
							const auto after = open_maps(rank_spots(raised, data, all, input));
							for (const auto& [map, entry] : before)
							{
								const auto kept = after.find(map);
								if (kept != after.end() && kept->second.open == entry.open) continue;
								lost& each = maps[map];
								++each.cases;
								each.low = std::min(each.low, level);
								each.high = std::max(each.high, level);
								each.best = std::max(each.best, entry.best);
							}
						}
					}
				}
			}
			gates += std::format(" gate {} caution {:.1f} ({} cases):", trial_gate, caution, cases);
			for (const auto& [map, each] : maps) gates += std::format(" {} {} (levels {}-{}, best {:.0f}/h)", map, each.cases, each.low, each.high, each.best);
			gates += maps.empty() ? " nothing;" : ";";
		}
	}
	hb::logger::log("brain-check NOTE helhound gate (HH-0773): what a higher map_refused_below_level closes against 40, the maps and the cases "
		"(bot, HP, town) that lose a spot there:{}", gates);
	std::string helhound_maps;
	for (const auto& [name, info] : world.maps())
	{
		double total = 0.0;
		double hounds = 0.0;
		for (const mix_entry& entry : data.map_population(name))
		{
			total += entry.weight;
			if (entry.npc_config_id == helhound) hounds += entry.weight;
		}
		if (hounds > 0.0) helhound_maps += std::format(" {} {:.1f}%", name, 100.0 * hounds / total);
	}
	hb::logger::log("brain-check NOTE helhound trade (HH-0773): maps with helhounds (share of the living):{}; 2ndmiddle spots' tiles to the nearest "
		"door:{} ({} past {}, {} within); per bot (caution 0.5): {}", helhound_maps, spots_far, far_count, far_tiles, near_count, table);
	checks.expect(!doors.empty() && far_count + near_count > 0, "helhound trade (HH-0773): the trade table has 2ndmiddle's doors and spots");
}

/// <summary>HH-0772 (d-167): travel.stay_bonus_fade_level and shared.bad_end_confidence_seconds are written with their defaults, read when
/// tuned, and fail the load out of range.</summary>
static void check_venture_config(check_list& checks, const std::filesystem::path& config_dir)
{
	const std::filesystem::path dir = config_dir / "brain-check-venture";
	std::error_code ec;
	std::filesystem::remove(dir / "bots.json", ec);
	std::filesystem::create_directories(dir, ec);
	const auto created = load_or_create_config(dir);
	std::string written;
	{
		std::ifstream in(dir / "bots.json", std::ios::binary);
		written.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
	}
	const auto load = [&dir](std::string_view text)
	{
		{
			std::ofstream out(dir / "bots.json", std::ios::binary | std::ios::trunc);
			out << text << '\n';
		}
		return load_or_create_config(dir);
	};
	const auto tuned = load("{\"travel\": {\"stay_bonus_fade_level\": 60, \"stay_bonus_floor_share\": 0.5, \"log_plan_ranking\": false}, "
		"\"shared\": {\"bad_end_confidence_seconds\": 3600}}");
	const auto off = load("{\"shared\": {\"bad_end_confidence_seconds\": 0}}");
	const auto low_fade = load("{\"travel\": {\"stay_bonus_fade_level\": 1}}");
	const auto high_fade = load("{\"travel\": {\"stay_bonus_fade_level\": 1001}}");
	const auto low_floor = load("{\"travel\": {\"stay_bonus_floor_share\": -0.1}}");
	const auto high_floor = load("{\"travel\": {\"stay_bonus_floor_share\": 1.1}}");
	const auto negative = load("{\"shared\": {\"bad_end_confidence_seconds\": -1}}");
	const auto huge = load("{\"shared\": {\"bad_end_confidence_seconds\": 360001}}");
	const bool created_ok = created && created->travel.stay_bonus_fade_level == 40 && created->travel.stay_bonus_floor_share == 0.2
		&& created->travel.log_plan_ranking && created->shared.bad_end_confidence_seconds == 7200.0
		&& written.find("\"stay_bonus_fade_level\": 40") != std::string::npos && written.find("\"stay_bonus_floor_share\": 0.2") != std::string::npos
		&& written.find("\"log_plan_ranking\": true") != std::string::npos && written.find("\"bad_end_confidence_seconds\": 7200") != std::string::npos;
	checks.expect(created_ok && tuned && tuned->travel.stay_bonus_fade_level == 60 && tuned->travel.stay_bonus_floor_share == 0.5
		&& !tuned->travel.log_plan_ranking && tuned->shared.bad_end_confidence_seconds == 3600.0 && off && off->shared.bad_end_confidence_seconds == 0.0
		&& !low_fade && !high_fade && !low_floor && !high_floor && !negative && !huge,
		"venture config (HH-0772): a first run writes stay_bonus_fade_level 40, stay_bonus_floor_share 0.2, log_plan_ranking true and "
		"bad_end_confidence_seconds 7200, tuned values are read (0 turns the shrink off); a fade level under 2 or over 1000, a floor share outside "
		"0..1, or a confidence under 0 or over 360000 s, fails the load");
	// HH-0783's keys
	const auto map_tuned = load("{\"travel\": {\"map_max_danger_share\": 0.1, \"death_route_share\": 1.5}}");
	const auto map_off = load("{\"travel\": {\"map_max_danger_share\": 0, \"death_route_share\": 0}}");
	checks.expect(created && created->travel.map_max_danger_share == 0.04 && created->travel.death_route_share == 0.5
		&& written.find("\"map_max_danger_share\": 0.04") != std::string::npos && written.find("\"death_route_share\": 0.5") != std::string::npos
		&& map_tuned && map_tuned->travel.map_max_danger_share == 0.1 && map_tuned->travel.death_route_share == 1.5 && map_off
		&& !load("{\"travel\": {\"map_max_danger_share\": 1.1}}") && !load("{\"travel\": {\"map_max_danger_share\": -0.1}}")
		&& !load("{\"travel\": {\"death_route_share\": 2.1}}") && !load("{\"travel\": {\"death_route_share\": -0.1}}"),
		"map danger config (HH-0783): a first run writes map_max_danger_share 0.04 and death_route_share 0.5, tuned values and 0 (off) are read; "
		"a share outside 0..1 or a route share outside 0..2 fails the load");
	// HH-0773's refusal keys: the kind list, its share and its level
	const auto refusal_tuned = load("{\"travel\": {\"map_refused_kinds\": [\"HelHound\", \"cyclops\"], \"map_refused_below_level\": 50, "
		"\"map_refused_min_share\": 0.05}}");
	const auto refusal_off = load("{\"travel\": {\"map_refused_kinds\": [], \"map_refused_below_level\": 0}}");
	checks.expect(created && created->travel.map_refused_kinds == std::vector<std::string>{"helhound"} && created->travel.map_refused_below_level == 60
		&& created->travel.map_refused_min_share == 0.03 && written.find("\"map_refused_min_share\": 0.03") != std::string::npos
		&& written.find("\"map_refused_kinds\"") != std::string::npos && written.find("\"map_refused_below_level\": 60") != std::string::npos
		&& refusal_tuned && refusal_tuned->travel.map_refused_kinds == std::vector<std::string>{"helhound", "cyclops"}
		&& refusal_tuned->travel.map_refused_below_level == 50 && refusal_tuned->travel.map_refused_min_share == 0.05
		&& refusal_off && refusal_off->travel.map_refused_kinds.empty()
		&& refusal_off->travel.map_refused_below_level == 0 && !load("{\"travel\": {\"map_refused_below_level\": 201}}")
		&& !load("{\"travel\": {\"map_refused_below_level\": -1}}") && !load("{\"travel\": {\"map_refused_min_share\": 1.5}}")
		&& !load("{\"travel\": {\"map_refused_min_share\": -0.1}}"),
		"map refusal config (HH-0773): a first run writes map_refused_kinds [helhound], map_refused_min_share 0.03 and map_refused_below_level "
		"60; a tuned list (HelHound read as helhound), share and level, and an empty list with 0 (off), are read; a level outside 0..200 or a "
		"share outside 0..1 fails the load");
	std::filesystem::remove(dir / "bots.json", ec);
	std::filesystem::remove(dir, ec);
}

static void check_caster_loadout(check_list& checks, const game_data& data, const bot_config& config)
{
	// HH-0687: what a caster holds, buys and ranks spots by
	using hb::shared::item::EquipPos;
	const auto stock = world_stock(data, errand_keeper::blacksmith);
	std::vector<std::pair<double, int>> gear;   // (casting value, id) of the shop's cast gear
	int dagger = 0;
	bool blockers_worthless = true;
	for (const auto& [id, plus] : stock)
	{
		const item_info* info = data.item(id);
		if (!info || plus != 0 || static_cast<EquipPos>(info->equip_pos) == EquipPos::None) continue;
		if (allows_casting(*info)) gear.emplace_back(casting_value(*info), id);
		else blockers_worthless = blockers_worthless && casting_value(*info) == 0.0;
		if (!dagger && info->weapon_class == hb::shared::item::weapon_class::dagger && info->durability > 0) dagger = id;
	}
	std::sort(gear.begin(), gear.end());
	checks.expect(gear.size() >= 3 && dagger != 0 && blockers_worthless && gear.front().first >= 1.0 && gear[0].first < gear[1].first && gear[1].first < gear[2].first,
		"caster gear: only wands allow casting; each worth 1 plus its mana save, a weapon that stops a cast 0",
		std::format("{} wands in the blacksmith's stock", gear.size()));
	if (gear.size() < 3 || dagger == 0) return;
	const int low = gear[0].second;
	const int mid = gear[1].second;
	const item_info* low_info = data.item(low);
	const item_info* mid_info = data.item(mid);
	const item_info* dagger_info = data.item(dagger);
	const int skill = dagger_info->related_skill;

	// Casting: its best wand in hand (the server displaces the dagger), else the dagger put away; each side of the MS0's level
	bot_character holder = armed_mage(std::max(low_info->level_requirement, mid_info->level_requirement), skill);
	holder.bag[2] = bag_item(data, dagger, -1, true);
	holder.bag[4] = bag_item(data, low);
	holder.bag[5] = bag_item(data, mid);
	const hands_step take = caster_hands(data, holder, hands_mode::casting, {});
	holder.bag[2].equipped = false;
	holder.bag[5].equipped = true;
	const hands_step held = caster_hands(data, holder, hands_mode::casting, {});
	const hands_step held_melee = caster_hands(data, holder, hands_mode::melee, {});
	bot_character young = armed_mage(low_info->level_requirement - 1, skill);
	young.bag[2] = bag_item(data, dagger, -1, true);
	young.bag[4] = bag_item(data, low);
	const hands_step bare = caster_hands(data, young, hands_mode::casting, {});
	bot_character ready = armed_mage(low_info->level_requirement, skill);
	ready.bag[4] = bag_item(data, low);
	const hands_step first_wand = caster_hands(data, ready, hands_mode::casting, {});
	const hands_step between_fights = caster_hands(data, young, hands_mode::waiting, {});   // out of mana between fights: the dagger stays
	checks.expect(take.equip == 5 && take.kind == hands_kind::cast_gear && held.done() && held.kind == hands_kind::cast_gear && held_melee.done()
		&& bare.release == 2 && bare.equip < 0 && bare.kind == hands_kind::empty && first_wand.equip == 4 && between_fights.done()
		&& between_fights.kind == hands_kind::melee,
		"caster hands: its best wand in hand while it casts; below the MS0's level the dagger is put away (empty hands) once it casts, kept between "
		"fights until then; out of mana a wand in hand fights on, no swap",
		std::format("take {} held {} bare release {} at level {}, first wand {}", take.equip, held.done(), bare.release, young.level, first_wand.equip));

	// Melee only out of mana and potions: casting_mode decides; the dagger out of the bag then, nothing to release while casting bare-handed
	bot_character empty_handed = armed_mage(low_info->level_requirement - 1, skill);
	empty_handed.bag[2] = bag_item(data, dagger);
	const magic_settings& magic = config.magic;
	const int cheapest = cheapest_attack_mana(magic, data, empty_handed);
	const bool dry = !casting_mode(magic, true, 0, 100, cheapest, 0);
	const bool potions_keep_casting = casting_mode(magic, true, 0, 100, cheapest, 2);
	const hands_step fallback = caster_hands(data, empty_handed, dry ? hands_mode::melee : hands_mode::casting, {});
	const hands_step with_potions = caster_hands(data, empty_handed, potions_keep_casting ? hands_mode::casting : hands_mode::melee, {});
	checks.expect(cheapest > 0 && dry && fallback.equip == 2 && fallback.kind == hands_kind::melee && potions_keep_casting && with_potions.done()
		&& with_potions.kind == hands_kind::empty,
		"caster hands: the melee weapon comes out only at 0 MP with no mana potion; a potion keeps the hands empty");

	// Buying: cast gear by casting value within the budget and level; none for a warrior's reasons; the bag keeps a wand for a caster
	bot_character buyer = armed_mage(mid_info->level_requirement, skill);
	const int mid_price = buy_price(mid_info->sell_price, buyer.stats.chr);
	const int low_price = buy_price(low_info->sell_price, buyer.stats.chr);
	const auto rich = cast_gear_offers(data, buyer, stock, mid_price + low_price, 0.0);
	const auto poor = cast_gear_offers(data, buyer, stock, low_price, 0.0);
	const auto too_young = cast_gear_offers(data, armed_mage(low_info->level_requirement - 1, skill), stock, 1000000, 0.0);
	const auto owned = cast_gear_offers(data, buyer, stock, 1000000, casting_value(*mid_info));
	const bool owned_ok = std::all_of(owned.begin(), owned.end(), [&](const weapon_offer& o) { return o.rate > casting_value(*mid_info); });
	checks.expect(rich.size() >= 2 && rich.front().item_id == mid && rich[1].item_id == low && poor.size() == 1 && poor.front().item_id == low
		&& too_young.empty() && owned_ok,
		"caster gear: the best wand it can wear and afford first, the cheaper below it; none below level 30; never one no better than its own",
		std::format("{} offers rich, {} poor, {} too young, {} past its own", rich.size(), poor.size(), too_young.size(), owned.size()));
	bot_character bag = armed_mage(low_info->level_requirement, skill);
	bag.bag[4] = bag_item(data, low);
	bag.bag[6] = bag_item(data, dagger, 0);
	const auto verdict_of = [](const std::vector<bag_entry>& verdicts, int slot)
	{
		const auto found = std::find_if(verdicts.begin(), verdicts.end(), [slot](const bag_entry& e) { return e.slot == slot; });
		return found != verdicts.end() ? found->verdict : bag_verdict::keep;
	};
	const errand_settings& errands = config.errands;
	const supply_targets none;
	const bool kept = verdict_of(judge_bag(errands, data, bag, none, {}, true), 4) == bag_verdict::keep;
	const bool sold = verdict_of(judge_bag(errands, data, bag, none, {}, false), 4) == bag_verdict::sell;
	const bool caster_calm = !errand_state_of(errands, data, bag, none, {}, false, true).weapon_broken;
	const bool warrior_urgent = errand_state_of(errands, data, bag, none, {}, false, false).weapon_broken;
	checks.expect(kept && sold && caster_calm && warrior_urgent,
		"caster errands: a caster keeps its wand, a warrior sells it; a broken dagger with empty hands is no broken weapon for a caster");

	// Spots: a caster ranked by its spells beats its fists, and a kind whose kill its full MP cannot pay for is no prey
	const npc_info* prey = weakest_prey(data);
	if (!prey) return;
	bot_character caster = armed_mage(25, skill);
	caster.max_hp = 117;
	caster.max_mp = 138;
	caster.mp = 10;   // judged at its full MP, whatever it holds now
	fighter fists;
	fists.level = caster.level;
	fists.hp = caster.max_hp;
	fists.max_hp = caster.max_hp;
	fists.damage_per_swing = fist_damage(caster.stats.str);
	fists.swing_ms = 700;
	fists.caution = 0.5;
	const bot_time cycle = cast_cycle_ms(magic, 1000);
	const hunting_spot spot{"brain-check", 0, 0, 20, 20, prey->id, 8, false, {mix_entry{prey->id, 8.0}}};
	const travel_settings& travel = config.travel;
	const double by_weapon = prior_exp_per_hour(travel, data, spot, fists, {});
	const double by_spell = prior_exp_per_hour(travel, data, spot, fists, {}, caster_fit(magic, data, caster, fists, cycle, 1000, 0, true));
	const bool warrior_same = !caster_fit(magic, data, caster, fists, cycle, 1000, 0, false)
		&& prior_exp_per_hour(travel, data, spot, fists, {}, caster_fit(magic, data, caster, fists, cycle, 1000, 0, false)) == by_weapon;
	// One cast's mana only: a kill needing two casts or more is no prey for it
	bot_character shallow = caster;
	shallow.max_mp = cheapest_attack_mana(magic, data, caster);
	shallow.mp = shallow.max_mp;
	const auto shallow_fight = spell_fighter(magic, data, shallow, *prey, fists, cycle, 0, false);
	const bool needs_more = shallow_fight && shallow_fight->cover < 1.0;
	const double short_prior = prior_exp_per_hour(travel, data, spot, fists, {}, caster_fit(magic, data, shallow, fists, cycle, 1000, 0, true));
	checks.expect(by_spell > by_weapon && warrior_same && (!needs_more || short_prior == 0.0),
		"caster spots: ranked by its spells at full MP, not its fists; a warrior as before; a kind its full MP cannot pay for counts for nothing",
		std::format("{} on {}: {:.0f}/h by spell, {:.0f}/h by fists; one cast of MP: cover {:.2f}, {:.0f}/h", caster.level, prey->name, by_spell, by_weapon,
			shallow_fight ? shallow_fight->cover : 0.0, short_prior));

	// HH-0773 review: the detour shun judges a caster by its spells (as the scan's candidates), so a monster its fists would refuse but its
	// spells take is no shun for it; and a monster never shuns itself
	bot_character full_caster = caster;
	full_caster.mp = full_caster.max_mp;
	const npc_info* spells_take = nullptr;
	for (const auto& [id, npc] : data.npcs())
	{
		if (!is_prey(npc) || !refuses_fight(npc, nullptr, fists)) continue;
		const auto cast_fight = spell_fighter(magic, data, full_caster, npc, fists, cycle, 0, false);
		if (cast_fight && !refuses_fight(npc, nullptr, cast_fight->me))
		{
			spells_take = &npc;
			break;
		}
	}
	const std::vector<shun_mark> marks{{7, {100, 100}}};
	checks.expect(spells_take != nullptr && near_shunned({100, 100}, marks, 9, 0) && !near_shunned({100, 100}, marks, 9, 7)
		&& near_shunned({108, 100}, marks, 9, 0) && !near_shunned({109, 100}, marks, 9, 0) && !near_shunned({100, 100}, marks, 0, 0),
		"detour shun: a level 25 mage's spells take a monster its fists would refuse, so the shun judged by its spells passes it over; a monster "
		"never shuns itself; the reach is strict (8 steps in, 9 out) and 0 is off", spells_take ? spells_take->name : std::string("none found"));

	// Intelligence (HH-0688): 1.0 draws nothing and buys the best wand, keeps no weapon; 0.0 at a peak of 1 always takes the worse wand
	intelligence_settings certain = config.brain.intelligence;
	certain.peak_mistake_chance = 1.0;
	const wits sharp{1.0, certain};
	const wits dull{0.0, certain};
	std::mt19937 random(5);
	const std::mt19937 before = random;
	const auto sharp_pick = pick_cast_gear(rich, sharp, random);
	const bot_time sharp_linger = melee_linger(magic, sharp, random);
	const bool untouched = random == before;
	const auto dull_pick = pick_cast_gear(rich, dull, random);
	const bot_time dull_linger = melee_linger(magic, dull, random);
	std::mt19937 single(5);
	const std::mt19937 single_before = single;
	const auto lone = pick_cast_gear(poor, dull, single);
	checks.expect(sharp_pick == std::size_t{0} && sharp_linger == 0 && untouched && dull_pick && *dull_pick >= 1 && *dull_pick < rich.size()
		&& dull_linger == static_cast<bot_time>(magic.melee_linger_seconds) * 3000 && lone == std::size_t{0} && single == single_before
		&& !pick_cast_gear({}, dull, single),
		"caster intelligence: 1.0 buys the best wand and keeps no melee weapon, drawing nothing; a new player's slip buys a worse wand on offer "
		"or keeps the weapon three times melee_linger_seconds; one wand on offer draws nothing");
}

static void check_magic_parser(check_list& checks, const game_data& data)
{
	bot_character character;
	character_parser parser(character, data, "brain-check");
	const auto feed = [&parser](const std::vector<char>& message) { parser.apply(message.data(), message.size()); };
	auto mp = notify<hb::net::PacketNotifyMP>(net::Notify::Mp);
	for (const std::uint32_t value : {50u, 42u, 60u, 45u})
	{
		mp.mp = value;
		feed(packet_bytes(mp));
	}
	hb::net::PacketHeader interrupted{};
	interrupted.msg_id = net::MsgId::Notify;
	interrupted.msg_type = net::Notify::SpellInterrupted;
	feed(packet_bytes(interrupted));
	checks.expect(character.mp == 45 && character.mp_falls == 2 && character.spells_interrupted == 1,
		"magic parser: a falling MP is a paid cast; SpellInterrupted is counted", std::format("falls {}", character.mp_falls));

	auto effect = notify<hb::net::PacketNotifyMagicEffect>(net::Notify::MagicEffectOn);
	effect.magic_type = hb::shared::magic::Protect;
	effect.effect = protect_kind::defense_shield;
	feed(packet_bytes(effect));
	const bool shielded = character.protect_kind == protect_kind::defense_shield;
	effect.header.msg_type = net::Notify::MagicEffectOff;
	feed(packet_bytes(effect));
	const bool off = character.protect_kind == protect_kind::none;
	effect.header.msg_type = net::Notify::MagicEffectOn;
	feed(packet_bytes(effect));
	feed(packet_bytes(notify<hb::net::PacketNotifyKilled>(net::Notify::Killed)));
	checks.expect(shielded && off && character.protect_kind == protect_kind::none, "magic parser: the defence shield on and off; a death clears it");

	auto learned = notify<hb::net::PacketNotifyMagicStudySuccess>(net::Notify::MagicStudySuccess);
	learned.magic_id = 10;
	feed(packet_bytes(learned));
	auto notice = notify<hb::net::PacketNotifyNoticeMsg>(net::Notify::NoticeMsg);
	const std::string key = "notice.magic_study.insufficient_gold_or_intelligence";
	notice.key_size = static_cast<std::uint16_t>(key.size());
	std::vector<char> message = packet_bytes(notice);
	message.insert(message.end(), key.begin(), key.end());
	feed(message);
	checks.expect(knows_spell(character, 10) && character.study_failed == 1, "magic parser: a spell learned, and the tower's refusal notice counted");
}

static void check_magic_config(check_list& checks, const std::filesystem::path& config_dir)
{
	// d-167: the magic keys are range-checked; a bots.json without them loads the defaults
	const std::filesystem::path dir = config_dir / "brain-check-config";
	std::error_code ec;
	std::filesystem::create_directories(dir, ec);
	const auto load = [&dir](std::string_view text)
	{
		{
			std::ofstream out(dir / "bots.json", std::ios::binary | std::ios::trunc);
			out << text << '\n';
		}
		return load_or_create_config(dir);
	};
	const auto missing = load("{\"errands\": {\"health_base\": 6}}");
	const auto tuned = load("{\"magic\": {\"learn_order\": [0, 12], \"cast_distance_max\": 4, \"release_gap_ms\": 1500, \"area_spells\": false, \"dry_cast_hits\": 9}}");
	const auto crossed = load("{\"magic\": {\"cast_distance_min\": 5, \"cast_distance_max\": 3}}");
	const auto bad_id = load("{\"magic\": {\"learn_order\": [0, 120]}}");
	const auto too_fast = load("{\"magic\": {\"release_gap_ms\": 1000}}");   // the gate itself: no margin
	const auto too_far = load("{\"magic\": {\"cast_distance_max\": 9}}");     // past the server's 8 rows down
	// HH-0687's hands keys
	const auto hands = load("{\"magic\": {\"wait_for_mana\": false, \"melee_linger_seconds\": 5, \"spot_mana_cover\": 0.5}}");
	const auto too_eager = load("{\"magic\": {\"loadout_check_ms\": 100}}");
	const auto over_cover = load("{\"magic\": {\"spot_mana_cover\": 1.5}}");
	const magic_settings defaults;
	const auto area_tuned = load("{\"magic\": {\"area_cast_distance_min\": 4}}");
	const auto area_far = load("{\"magic\": {\"area_cast_distance_min\": 9}}");
	const auto count_tuned = load("{\"magic\": {\"area_min_gain\": 2.0, \"area_min_targets\": 4}}");
	const auto shield_tuned = load("{\"magic\": {\"shield_threat_share\": 0.3, \"shield_min_fight_seconds\": 12}}");
	const auto shield_bad = load("{\"magic\": {\"shield_min_fight_seconds\": -1}}");
	const auto share_bad = load("{\"magic\": {\"shield_threat_share\": 6.0}}");
	const auto retry_bad = load("{\"magic\": {\"shield_retry_max\": 21}}");
	const auto retry_tuned = load("{\"magic\": {\"shield_retry_max\": 5}}");
	checks.expect(shield_tuned && shield_tuned->magic.shield_threat_share == 0.3 && shield_tuned->magic.shield_min_fight_seconds == 12 && !shield_bad && !share_bad
		&& !retry_bad && retry_tuned && retry_tuned->magic.shield_retry_max == 5,
		"magic config (HH-0748): shield_threat_share and shield_min_fight_seconds are read and range-checked");
	const auto weak_gain = load("{\"magic\": {\"area_min_gain\": 0.5}}");
	const auto lone_target = load("{\"magic\": {\"area_min_targets\": 1}}");
	checks.expect(count_tuned && count_tuned->magic.area_min_gain == 2.0 && count_tuned->magic.area_min_targets == 4 && !weak_gain && !lone_target
		&& missing && missing->magic.area_min_gain == defaults.area_min_gain && defaults.area_min_gain == 1.3 && defaults.area_min_targets == 3,
		"magic config (HH-0748): area_min_gain (1.3) and area_min_targets (3) are read, defaulted when missing, and refused under 1.0 and under 2");
	checks.expect(area_tuned && area_tuned->magic.area_cast_distance_min == 4 && !area_far,
		"magic config (HH-0748): area_cast_distance_min is read and refused past the cast range");
	// HH-0748 step 5: the pit keys
	const auto pit_tuned = load("{\"magic\": {\"pit_tactic\": false, \"pit_min_group\": 4, \"pit_gap_tiles\": 5, \"pit_closing_tiles_per_second\": 2.0, "
		"\"pit_hold_max_ms\": 1000, \"pit_min_sp\": 12, \"pit_max_pack_per_caution\": 2.5, \"pit_retry_seconds\": 30}}");
	const auto pit_lone = load("{\"magic\": {\"pit_min_group\": 1}}");
	const auto pit_tight = load("{\"magic\": {\"pit_gap_tiles\": 1}}");
	const auto pit_still = load("{\"magic\": {\"pit_closing_tiles_per_second\": 0.0}}");
	const auto pit_long = load("{\"magic\": {\"pit_max_seconds\": 5}}");
	const auto pit_hold = load("{\"magic\": {\"pit_hold_max_ms\": 20000}}");
	const auto pit_fails = load("{\"magic\": {\"pit_walk_fail_max\": 0}}");
	checks.expect(pit_tuned && !pit_tuned->magic.pit_tactic && pit_tuned->magic.pit_min_group == 4 && pit_tuned->magic.pit_gap_tiles == 5
		&& pit_tuned->magic.pit_closing_tiles_per_second == 2.0 && pit_tuned->magic.pit_hold_max_ms == 1000 && pit_tuned->magic.pit_min_sp == 12
		&& pit_tuned->magic.pit_max_pack_per_caution == 2.5 && pit_tuned->magic.pit_retry_seconds == 30
		&& pit_tuned->magic.pit_idle_end_ms == defaults.pit_idle_end_ms && !pit_lone && !pit_tight && !pit_still && !pit_long && !pit_hold && !pit_fails
		&& missing && missing->magic.pit_walk_fail_max == 2 && missing->magic.pit_tactic && missing->magic.pit_min_group == 3 && missing->magic.pit_gap_tiles == 4
		&& missing->magic.pit_tag_casts == 3 && missing->magic.pit_release_tiles == 2 && missing->magic.pit_max_seconds == 120,
		"magic config (HH-0748 step 5): the pit keys are read, defaulted when missing (on, 3 prey, gap 4, 3 tags, release at 2 tiles, 120 s), "
		"and a group of 1, a gap of 1, a still monster, a pit under 10 s, a hold past 10 s or no walk failures allowed fail the load");
	// HH-0748 step 6: the risk keys (d-197 Riskier)
	const auto risk_tuned = load("{\"magic\": {\"pit_enter_hp_share\": 0.8, \"pit_enter_potions\": 4, \"pit_min_area_casts\": 6, \"pit_kill_share\": 1.0, "
		"\"pit_max_threat_share\": 0.4, \"pit_bail_hp_share\": 0.5, \"pit_bail_adjacent\": 2, \"pit_bail_interrupts\": 3}}");
	const auto risk_enter = load("{\"magic\": {\"pit_enter_hp_share\": 1.5}}");
	const auto risk_bail = load("{\"magic\": {\"pit_bail_hp_share\": -0.1}}");
	const auto risk_ring = load("{\"magic\": {\"pit_bail_adjacent\": 0}}");
	const auto risk_cuts = load("{\"magic\": {\"pit_bail_interrupts\": 0}}");
	const auto risk_potions = load("{\"magic\": {\"pit_enter_potions\": 51}}");
	const auto risk_casts = load("{\"magic\": {\"pit_min_area_casts\": -1}}");
	const auto risk_kill = load("{\"magic\": {\"pit_kill_share\": 2.5}}");
	const auto risk_threat = load("{\"magic\": {\"pit_max_threat_share\": 6.0}}");
	checks.expect(risk_tuned && risk_tuned->magic.pit_enter_hp_share == 0.8 && risk_tuned->magic.pit_enter_potions == 4 && risk_tuned->magic.pit_min_area_casts == 6
		&& risk_tuned->magic.pit_kill_share == 1.0 && risk_tuned->magic.pit_max_threat_share == 0.4 && risk_tuned->magic.pit_bail_hp_share == 0.5
		&& risk_tuned->magic.pit_bail_adjacent == 2 && risk_tuned->magic.pit_bail_interrupts == 3 && !risk_enter && !risk_bail && !risk_ring && !risk_cuts
		&& missing && missing->magic.pit_enter_hp_share == 0.6 && missing->magic.pit_enter_potions == 2 && missing->magic.pit_bail_hp_share == 0.3
		&& missing->magic.pit_min_area_casts == 4 && missing->magic.pit_bail_adjacent == 3 && missing->magic.pit_bail_interrupts == 2
		&& missing->magic.pit_kill_share == 0.5 && missing->magic.pit_max_threat_share == 0.6 && !risk_potions && !risk_casts && !risk_kill && !risk_threat,
		"magic config (HH-0748 step 6): the pit risk keys are read, defaulted when missing (enter at 60% HP with 2 potions, bail at 30%, d-197), "
		"and each refused out of its range");
	const auto kite_tuned = load("{\"magic\": {\"pit_run_inside_tiles\": 0, \"pit_enter_sp_share\": 0.8}}");
	const auto kite_far = load("{\"magic\": {\"pit_run_inside_tiles\": 11}}");
	const auto kite_share = load("{\"magic\": {\"pit_enter_sp_share\": 1.2}}");
	checks.expect(kite_tuned && kite_tuned->magic.pit_run_inside_tiles == 0 && kite_tuned->magic.pit_enter_sp_share == 0.8 && !kite_far && !kite_share
		&& missing && missing->magic.pit_run_inside_tiles == 1 && missing->magic.pit_enter_sp_share == 0.5,
		"magic config (HH-0748 step 5b): pit_run_inside_tiles (1) and pit_enter_sp_share (0.5) are read, defaulted when missing, refused out of range");
	const auto floor_tuned = load("{\"magic\": {\"pit_bail_floor_share\": 0.1}}");
	const auto floor_bad = load("{\"magic\": {\"pit_bail_floor_share\": 1.5}}");
	const auto slip_tuned = load("{\"magic\": {\"pit_slip_stack_max\": 1, \"pit_slip_gap_tiles_max\": 3, \"pit_slip_bail_mild\": 0.1, "
		"\"pit_slip_bail_gross\": 0.5}}");
	const auto slip_stack_bad = load("{\"magic\": {\"pit_slip_stack_max\": 0}}");
	const auto slip_gap_bad = load("{\"magic\": {\"pit_slip_gap_tiles_max\": 6}}");
	const auto slip_mild_bad = load("{\"magic\": {\"pit_slip_bail_mild\": -0.1}}");
	const auto slip_gross_bad = load("{\"magic\": {\"pit_slip_bail_gross\": 1.5}}");
	const auto slip_crossed = load("{\"magic\": {\"pit_slip_bail_mild\": 0.8, \"pit_slip_bail_gross\": 0.5}}");
	checks.expect(floor_tuned && floor_tuned->magic.pit_bail_floor_share == 0.1 && !floor_bad && missing && missing->magic.pit_bail_floor_share == 0.2
		&& missing->magic.pit_slip_stack_max == 2 && missing->magic.pit_slip_gap_tiles_max == 2 && missing->magic.pit_slip_bail_mild == 0.25
		&& missing->magic.pit_slip_bail_gross == 1.0 && slip_tuned && slip_tuned->magic.pit_slip_stack_max == 1 && slip_tuned->magic.pit_slip_gap_tiles_max == 3
		&& slip_tuned->magic.pit_slip_bail_mild == 0.1 && slip_tuned->magic.pit_slip_bail_gross == 0.5 && !slip_stack_bad && !slip_gap_bad && !slip_mild_bad
		&& !slip_gross_bad && !slip_crossed,
		"magic config (HH-0748 step 8): pit_bail_floor_share (0.2) and the slip sizes (stack 2, gap 2 tiles, late bail 0.25..1.0 of the way) are "
		"read, defaulted when missing, and refused out of range or with the mild late bail above the gross");
	// HH-0754: every other slip size is a key (d-167), defaulted to the old literal, read, and refused out of its range
	const auto sizes_tuned = load("{\"wander\": {\"wrong_turn_slip_mild\": 0.5, \"wrong_turn_slip_gross\": 3.0}, \"errands\": {\"restock_slip_mild\": 0.1, "
		"\"restock_slip_gross\": 0.9}, \"magic\": {\"melee_linger_slip_mild\": 2.0, \"melee_linger_slip_gross\": 4.0}, \"pack\": {\"back_off_slip_mild\": 1.0, "
		"\"back_off_slip_gross\": 3.0, \"box_in_slip_mild\": 0.25, \"box_in_slip_gross\": 1.5}, \"hunt\": {\"chaser_slip_mild\": 1.0, \"chaser_slip_gross\": 4.0, "
		"\"dawdle_min_ms\": 500, \"dawdle_max_ms\": 8000, \"dawdle_slip_mild\": 1.0, \"dawdle_slip_gross\": 3.0}, \"escape\": {\"burst_slip_mild\": 0.5, "
		"\"burst_slip_gross\": 0.25, \"late_use_slip_mild\": 2.0, \"late_use_slip_gross\": 5.0}, \"hazard\": {\"reach_slip_mild\": 2.0}}");
	const bool sizes_bad = load("{\"wander\": {\"wrong_turn_slip_gross\": 5.5}}") || load("{\"errands\": {\"restock_slip_gross\": 1.5}}")
		|| load("{\"magic\": {\"melee_linger_slip_mild\": -1.0}}") || load("{\"pack\": {\"back_off_slip_gross\": 6.0}}") || load("{\"pack\": {\"box_in_slip_mild\": -0.5}}")
		|| load("{\"hunt\": {\"chaser_slip_gross\": 5.5}}") || load("{\"hunt\": {\"dawdle_max_ms\": 60001}}") || load("{\"hunt\": {\"dawdle_min_ms\": 6000, \"dawdle_max_ms\": 5000}}")
		|| load("{\"hunt\": {\"dawdle_slip_mild\": -0.1}}") || load("{\"escape\": {\"burst_slip_mild\": 1.5}}") || load("{\"escape\": {\"late_use_slip_gross\": 11.0}}")
		|| load("{\"hazard\": {\"reach_slip_mild\": 10.5}}");
	checks.expect(missing && missing->wander.wrong_turn_slip_mild == 1.0 && missing->wander.wrong_turn_slip_gross == 2.0 && missing->errands.restock_slip_mild == 0.0
		&& missing->errands.restock_slip_gross == 0.5 && missing->magic.melee_linger_slip_mild == 1.0 && missing->magic.melee_linger_slip_gross == 3.0
		&& missing->pack.back_off_slip_mild == 0.5 && missing->pack.back_off_slip_gross == 2.0 && missing->pack.box_in_slip_mild == 0.5
		&& missing->pack.box_in_slip_gross == 2.0 && missing->hunt.chaser_slip_mild == 0.5 && missing->hunt.chaser_slip_gross == 2.0
		&& missing->hunt.dawdle_min_ms == 1000 && missing->hunt.dawdle_max_ms == 5000 && missing->hunt.dawdle_slip_mild == 0.5
		&& missing->hunt.dawdle_slip_gross == 2.0 && missing->escape.burst_slip_mild == 0.75 && missing->escape.burst_slip_gross == 0.0
		&& missing->escape.late_use_slip_mild == 1.0 && missing->escape.late_use_slip_gross == 3.0 && missing->hazard.reach_slip_mild == 1.0
		&& sizes_tuned && sizes_tuned->wander.wrong_turn_slip_gross == 3.0 && sizes_tuned->errands.restock_slip_mild == 0.1
		&& sizes_tuned->magic.melee_linger_slip_gross == 4.0 && sizes_tuned->pack.back_off_slip_mild == 1.0 && sizes_tuned->pack.box_in_slip_gross == 1.5
		&& sizes_tuned->hunt.chaser_slip_gross == 4.0 && sizes_tuned->hunt.dawdle_min_ms == 500 && sizes_tuned->hunt.dawdle_max_ms == 8000
		&& sizes_tuned->escape.burst_slip_mild == 0.5 && sizes_tuned->escape.late_use_slip_gross == 5.0 && sizes_tuned->hazard.reach_slip_mild == 2.0 && !sizes_bad,
		"slip sizes config (HH-0754): the wrong turn, restock, melee linger, back-off, box-in, chaser, dawdle, burst, late use and zone reach sizes "
		"are read, defaulted to their old literals when missing, and refused out of range or with dawdle_min_ms above dawdle_max_ms");
	// HH-0755: the unkillable report's damage share is a key (d-167)
	const auto unkillable_tuned = load("{\"hunt\": {\"unkillable_damage_share\": 0.0, \"unkillable_zero_damage_attacks\": 0}}");
	const bool unkillable_bad = load("{\"hunt\": {\"unkillable_damage_share\": -0.1}}") || load("{\"hunt\": {\"unkillable_damage_share\": 10.5}}")
		|| load("{\"hunt\": {\"unkillable_zero_damage_attacks\": -1}}") || load("{\"hunt\": {\"unkillable_zero_damage_attacks\": 101}}");
	checks.expect(missing && missing->hunt.unkillable_damage_share == 1.0 && missing->hunt.unkillable_zero_damage_attacks == 5 && unkillable_tuned
		&& unkillable_tuned->hunt.unkillable_damage_share == 0.0 && unkillable_tuned->hunt.unkillable_zero_damage_attacks == 0 && !unkillable_bad,
		"hunt config (HH-0755): unkillable_damage_share (1, 0..10) and unkillable_zero_damage_attacks (5, 0..100) default, are read, and are refused out of range");
	// HH-0763: the regen and cut-off keys (d-167)
	const auto regen_tuned = load("{\"hunt\": {\"min_damage_over_regen\": 0.0, \"regen_check_seconds\": 30}, "
		"\"magic\": {\"cut_off_interrupts\": 0, \"cut_off_weapon_seconds\": 60}}");
	const bool regen_bad = load("{\"hunt\": {\"min_damage_over_regen\": -0.5}}") || load("{\"hunt\": {\"min_damage_over_regen\": 10.5}}")
		|| load("{\"hunt\": {\"regen_check_seconds\": 0}}") || load("{\"hunt\": {\"regen_check_seconds\": 121}}")
		|| load("{\"magic\": {\"cut_off_interrupts\": -1}}") || load("{\"magic\": {\"cut_off_interrupts\": 21}}")
		|| load("{\"magic\": {\"cut_off_weapon_seconds\": 0}}") || load("{\"magic\": {\"cut_off_weapon_seconds\": 301}}");
	checks.expect(missing && missing->hunt.min_damage_over_regen == 1.5 && missing->hunt.regen_check_seconds == 10
		&& missing->magic.cut_off_interrupts == 2 && missing->magic.cut_off_weapon_seconds == 20 && regen_tuned
		&& regen_tuned->hunt.min_damage_over_regen == 0.0 && regen_tuned->hunt.regen_check_seconds == 30
		&& regen_tuned->magic.cut_off_interrupts == 0 && regen_tuned->magic.cut_off_weapon_seconds == 60 && !regen_bad,
		"config (HH-0763): min_damage_over_regen (1.5, 0..10), regen_check_seconds (10, 1..120), cut_off_interrupts (2, 0..20) and "
		"cut_off_weapon_seconds (20, 1..300) default, are read, and are refused out of range");
	const bool hands_ok = hands && !hands->magic.wait_for_mana && hands->magic.melee_linger_seconds == 5 && hands->magic.spot_mana_cover == 0.5
		&& hands->magic.loadout_check_ms == defaults.loadout_check_ms && !too_eager && !over_cover;
	checks.expect(hands_ok, "magic config (HH-0687): the hands keys are read, a loadout check under 500 ms or a mana cover past 1 fails the load");
	const bool missing_ok = missing && missing->magic.learn_order == defaults.learn_order && missing->magic.release_gap_ms == defaults.release_gap_ms
		&& missing->magic.cast_answer_ms == defaults.cast_answer_ms && missing->magic.min_cast_chance == defaults.min_cast_chance
		&& missing->magic.wait_for_mana == defaults.wait_for_mana && missing->magic.mana_wait_max_seconds == defaults.mana_wait_max_seconds;
	const bool tuned_ok = tuned && tuned->magic.learn_order == std::vector<int>{0, 12} && tuned->magic.cast_distance_max == 4 && tuned->magic.release_gap_ms == 1500
		&& !tuned->magic.area_spells && tuned->magic.dry_cast_hits == 9 && tuned->magic.kite_tiles == defaults.kite_tiles;
	checks.expect(missing_ok && tuned_ok && !crossed && !bad_id && !too_fast && !too_far,
		"magic config: missing keys keep their defaults, tuned keys are read; crossed distances, a spell id past 99, a release gap under 1100 ms or a cast distance past 8 fail the load");
	// The idle keys (HH-0728): read, defaulted when missing, and refused out of range
	const auto idle_tuned = load("{\"escape\": {\"rest_max_seconds\": 20, \"rest_pause_seconds\": 0, \"rest_shop_tiles\": 60}, \"idle\": {\"log_seconds\": 10}, "
		"\"magic\": {\"mana_wait_max_seconds\": 15}}");
	const auto idle_short_cap = load("{\"escape\": {\"rest_max_seconds\": 1}}");
	const auto idle_zero_log = load("{\"idle\": {\"log_seconds\": 0}}");
	const escape_settings escape_defaults;
	const idle_settings idle_defaults;
	checks.expect(idle_tuned && idle_tuned->escape.rest_max_seconds == 20 && idle_tuned->escape.rest_pause_seconds == 0 && idle_tuned->escape.rest_shop_tiles == 60
		&& idle_tuned->idle.log_seconds == 10 && idle_tuned->magic.mana_wait_max_seconds == 15 && missing && missing->idle.log_seconds == idle_defaults.log_seconds
		&& missing->escape.rest_max_seconds == escape_defaults.rest_max_seconds && !idle_short_cap && !idle_zero_log,
		"idle config: the rest cap, pause, shop tiles, idle log and mana wait keys are read, missing ones default, a rest cap under 5 s or an idle log of 0 fails the load");
	// The stats keys (HH-0733)
	const auto stats_tuned = load("{\"stats\": {\"spend_grace_seconds\": 0, \"refusal_retry_seconds\": 5}}");
	const auto stats_grace_high = load("{\"stats\": {\"spend_grace_seconds\": 3601}}");
	const auto stats_retry_zero = load("{\"stats\": {\"refusal_retry_seconds\": 0}}");
	const auto stats_crossed = load("{\"stats\": {\"spend_after_login_min_ms\": 5000, \"spend_after_login_max_ms\": 1000}}");
	const auto stats_slow_tuned = load("{\"stats\": {\"refusal_slow_after\": 5, \"refusal_slow_seconds\": 60, \"quiet_after_hit_ms\": 3000, "
		"\"stat_answer_timeout_ms\": 5000, \"spend_between_batches_min_ms\": 1, \"spend_between_batches_max_ms\": 2}}");
	const auto stats_timeout_short = load("{\"stats\": {\"stat_answer_timeout_ms\": 100}}");
	const stats_settings stats_defaults;
	checks.expect(stats_tuned && stats_tuned->stats.spend_grace_seconds == 0 && stats_tuned->stats.refusal_retry_seconds == 5 && missing
		&& missing->stats.spend_grace_seconds == 30 && stats_defaults.spend_grace_seconds == 30 && missing->stats.refusal_retry_seconds == stats_defaults.refusal_retry_seconds
		&& !stats_grace_high && !stats_retry_zero && !stats_crossed && !stats_timeout_short,
		"stats config: the grace (default 30 s) and retry keys are read, missing ones default, a grace over 3600, a retry of 0, crossed pacing or a timeout under 1 s fails the load");
	checks.expect(stats_defaults.refusal_slow_after == 3 && stats_defaults.refusal_slow_seconds == 300 && stats_defaults.quiet_after_hit_ms == 8000
		&& stats_defaults.stat_answer_timeout_ms == 10000 && stats_defaults.spend_after_level_up_min_ms == 4000 && stats_defaults.spend_after_level_up_max_ms == 40000
		&& stats_defaults.spend_after_login_min_ms == 15000 && stats_defaults.spend_after_login_max_ms == 90000 && stats_defaults.spend_between_batches_min_ms == 4000
		&& stats_defaults.spend_between_batches_max_ms == 15000 && missing && missing->stats.quiet_after_hit_ms == 8000 && stats_slow_tuned
		&& stats_slow_tuned->stats.refusal_slow_after == 5 && stats_slow_tuned->stats.refusal_slow_seconds == 60 && stats_slow_tuned->stats.quiet_after_hit_ms == 3000
		&& stats_slow_tuned->stats.stat_answer_timeout_ms == 5000 && stats_slow_tuned->stats.spend_between_batches_max_ms == 2,
		"stats config: the slow-retry, pacing, quiet-after-hit and answer-timeout keys default to their old values and are read when tuned");
	const auto lock_tuned = load("{\"escape\": {\"recall_lock_ms\": 12000}}");
	const auto lock_too_short = load("{\"escape\": {\"recall_lock_ms\": 500}}");
	checks.expect(lock_tuned && lock_tuned->escape.recall_lock_ms == 12000 && missing && missing->escape.recall_lock_ms == escape_defaults.recall_lock_ms
		&& !lock_too_short, "recall lock config: the key is read, defaults when missing, and a lock under 1000 ms fails the load");
	const auto shun_tuned = load("{\"escape\": {\"leg_shun_max_tiles\": 4}}");
	const auto shun_too_far = load("{\"escape\": {\"leg_shun_max_tiles\": 16}}");
	checks.expect(shun_tuned && shun_tuned->escape.leg_shun_max_tiles == 4 && missing && missing->escape.leg_shun_max_tiles == escape_defaults.leg_shun_max_tiles
		&& escape_defaults.leg_shun_max_tiles == 7 && !shun_too_far, "leg shun config: the key is read, defaults to 7 when missing, and over 15 fails the load");
	std::filesystem::remove(dir / "bots.json", ec);
	std::filesystem::remove(dir, ec);
}

/// <summary>A sweep's fighter at a level (HH-0669): a warrior puts a point a level into strength and vitality, a mage only into
/// vitality; each wields the best blacksmith weapon it could (choose_weapon, no budget limit), judged as make_hunt judges it
/// (weapon_of: the sweep's mage knows no spell, so its weapon ranks it; check_caster_loadout covers a caster ranked by spell, HH-0687).</summary>
static fighter sweep_fighter(const game_data& data, const errand_settings& errands, int level, bool mage)
{
	bot_character character;
	character.level = level;
	character.stats = stat_block{mage ? 10 : std::min(14 + level - 1, 200), std::min(13 + level - 1, 200), 13, 10, 10, 10};
	character.max_hp = std::max(data.max_hp(level, character.stats.str, character.stats.vit), 1);
	const auto offer = choose_weapon(errands, data, character, world_stock(data, errand_keeper::blacksmith), std::numeric_limits<std::int32_t>::max(),
		weapon_rate(nullptr, character.stats.str));
	if (offer) character.bag[0] = bag_item(data, offer->item_id, -1, true);
	const weapon_arm arm = weapon_of(data, character);
	fighter me;
	me.level = level;
	me.max_hp = character.max_hp;
	me.hp = me.max_hp;
	me.damage_per_swing = arm.damage;
	me.swing_ms = arm.swing_ms;
	me.caution = 0.5;
	return me;
}

/// <summary>The maps B7 sends a levelling bot to off the farms (HH-0669).</summary>
constexpr std::array<std::string_view, 6> deep_maps{"aresdend1", "elvined1", "huntzone1", "huntzone2", "huntzone3", "huntzone4"};

static bool on_deep_map(const hunting_spot& spot)
{
	return std::find(deep_maps.begin(), deep_maps.end(), spot.map) != deep_maps.end();
}

/// <summary>A sweep bot in its town, well supplied (10 potions, a recall scroll, food), choosing without curiosity.</summary>
static travel_input sweep_input(const game_data& data, const bot_config& config, std::string_view town, int level, bool mage)
{
	travel_input input;
	input.me = sweep_fighter(data, config.errands, level, mage);
	apply_prey_gate(input.me, config.travel);   // judged as make_hunt judges it (HH-0729)
	input.location = level >= 5 ? std::string(town) : std::string("NONE");
	input.home_town = std::string(town);
	input.current_map = std::string(town);
	input.curiosity = 0.0;
	input.health_potions = 10;
	input.can_recall = true;
	input.food = 3;
	input.hunger = 80;
	input.logout_timeout_seconds = config.logout.task_timeout_seconds;
	return input;
}

static void check_spot_catalogue(check_list& checks, spot_catalogue& catalogue)
{
	const std::vector<hunting_spot>& spots = catalogue.spots();
	const auto cells_on = [&spots](std::string_view map)
	{
		return std::count_if(spots.begin(), spots.end(), [map](const hunting_spot& spot) { return spot.random_cell && spot.map == map && !spot.mix.empty(); });
	};
	const auto fixed = std::count_if(spots.begin(), spots.end(), [](const hunting_spot& spot) { return !spot.random_cell; });
	bool all = true;
	std::string counts;
	for (const std::string_view map : deep_maps)
	{
		const auto cells = cells_on(map);
		all = all && cells > 0;
		counts += std::format(" {}:{}", map, cells);
	}
	checks.expect(fixed > 0 && all, "travel catalogue: spawn areas, and random cells with a mix on each d1 map and huntzone",
		std::format("{} spots, {} spawn areas;{}", spots.size(), fixed, counts));
	const hunting_spot* found = spots.empty() ? nullptr : catalogue.find(spots.back().key());
	checks.expect(found == &spots.back() && !catalogue.find("nowhere 0,0"), "travel catalogue: a spot is found by its key, a missing key finds nothing");
}

static void check_travel_sweep(check_list& checks, const game_data& data, const bot_config& config, spot_catalogue& catalogue)
{
	// Levels 1-180 from the town, both sides, both builds: a spot in its level band at every level, a d1 map or huntzone open at 20-60,
	// and where the priors alone would send it (HH-0669)
	const travel_settings& travel = config.travel;
	const std::vector<hunting_spot>& spots = catalogue.spots();
	std::mt19937 random(11);
	for (const std::string_view town : {std::string_view("aresden"), std::string_view("elvine")})
	{
		for (const bool mage : {false, true})
		{
			bool always = true;
			std::string gaps;
			std::optional<int> moved;
			bool deep_open = true;
			std::string deep_gaps;
			std::string last_map;
			std::string path;
			for (int level = 1; level <= 180; ++level)
			{
				const std::vector<spot_rank> ranks = rank_spots(travel, data, spots, sweep_input(data, config, town, level, mage));
				const auto choice = pick_spot(ranks, 0.0, random);
				const std::string map = choice ? spots[ranks[*choice].index].map : std::string("none");
				if (!choice || !map_admits_level(data.world(), map, level))
				{
					always = false;
					if (gaps.size() < 200) gaps += std::format(" {}", level);
				}
				if (!moved && choice && on_deep_map(spots[ranks[*choice].index])) moved = level;
				// The best open spot on a d1 map or huntzone, against the choice
				const spot_rank* best_deep = nullptr;
				for (const spot_rank& rank : ranks)
				{
					if (rank.eligible && on_deep_map(spots[rank.index]) && (!best_deep || rank.score > best_deep->score)) best_deep = &rank;
				}
				if (level >= 20 && level <= 60 && !best_deep)
				{
					deep_open = false;
					deep_gaps += std::format(" {}", level);
				}
				if (level % 10 == 0 && level <= 60)
				{
					path += std::format(" [{}: {} {:.0f}/h, best deep {} {:.0f}/h]", level, choice ? spots[ranks[*choice].index].key() : map,
						choice ? ranks[*choice].estimate : 0.0, best_deep ? spots[best_deep->index].key() : "none", best_deep ? best_deep->estimate : 0.0);
				}
				if (map != last_map)
				{
					path += std::format(" {}:{}", level, map);
					last_map = map;
				}
			}
			const std::string who = std::format("{} {}", town, mage ? "mage" : "warrior");
			checks.expect(always, std::format("travel sweep: {}: a reachable spot inside its level band at every level 1-180", who),
				always ? std::format("maps by level:{}", path) : std::format("none at levels{}; maps by level:{}", gaps, path));
			// On priors alone a lone bot may keep to a dense spawn area (the town's scorpions, the farm's golems); the move off them comes
			// from what it measures there (crowding, a slow kill), which check_travel_learning covers. Reported, not required.
			hb::logger::log("brain-check NOTE travel sweep: {}: first on a d1 map or huntzone by prior alone: {}", who,
				moved ? std::format("level {}", *moved) : std::string("never"));
			checks.expect(deep_open, std::format("travel sweep: {}: a d1 map or huntzone of its side is open to it at every level 20-60", who),
				deep_open ? std::string() : std::format("closed at levels{}", deep_gaps));
		}
	}
}

/// <summary>A sweep caster at a level (HH-0687): a mage's points into INT and MAG (4:4:2 with VIT), its Magic skill rising, every spell
/// of learn_order it could learn by then known, its fists in hand (no wand); its MP at the game's formula.</summary>
static bot_character sweep_caster(const game_data& data, const magic_settings& magic, int level)
{
	const int raised = (level - 1) * 3;
	bot_character character;
	character.level = level;
	character.stats = stat_block{10, std::min(10 + raised / 5, 200), 10, std::min(10 + raised * 2 / 5, 200), std::min(10 + raised * 2 / 5, 200), 10};
	character.skill_mastery[4] = std::min(20 + level, 100);
	character.location = level >= 5 ? "aresden" : "NONE";
	character.max_hp = std::max(data.max_hp(level, character.stats.str, character.stats.vit), 1);
	character.max_mp = std::max(data.max_mp(level, character.stats.intel, character.stats.mag), 1);
	character.mp = character.max_mp;
	while (const auto id = next_spell_to_learn(magic, data, character, build_kind::mage)) character.magic_mastery[static_cast<std::size_t>(*id)] = 1;
	return character;
}

/// <summary>dglv2's four large regions as measured from the .amd and map_teleport_locations (HH-0762, a scratch labeller apart from
/// label_regions): named by a tile in each, so the checks hold whatever numbers label_regions gives them.</summary>
struct dglv2_regions
{
	std::uint32_t aresden = 0;   // (464,460): aresdend1's landing, 37,258 tiles
	std::uint32_t elvine = 0;    // (35,38): elvined1's landing, 7,862 tiles
	std::uint32_t closed = 0;    // (214,287): no outside door lands here (HH-0759 "region 4"), 23,222 tiles
	std::uint32_t dglv3 = 0;     // (226,258): dglv3's landing, the door to dglv3, 1,421 tiles

	explicit dglv2_regions(const map_grid& grid)
		: aresden(grid.region_at({464, 460})), elvine(grid.region_at({35, 38})), closed(grid.region_at({214, 287})), dglv3(grid.region_at({226, 258}))
	{
	}
	std::set<std::uint32_t> all() const { return {aresden, elvine, closed, dglv3}; }
};

/// <summary>HH-0759, HH-0762: dglv2's static regions are joined only by doors onto the map itself, which the route walker now takes. On the
/// real grid, from each side's door into dglv2 and from a tile on the map, the ranking keeps exactly the dglv2 spots in the four
/// door-joined regions (refusing those in the pockets no door reaches), and more than a walk alone reaches from the arrival.</summary>
static void check_spot_regions(check_list& checks, const game_data& data, const bot_config& config, spot_catalogue& catalogue, map_cache& maps)
{
	const std::vector<hunting_spot>& spots = catalogue.spots();
	const map_grid* grid = maps.get("dglv2");
	checks.expect(grid != nullptr, "spot regions (HH-0759): dglv2's tile map loads", "");
	if (!grid) return;
	const dglv2_regions named(*grid);
	const std::set<std::uint32_t> joined = named.all();
	struct side
	{
		std::string_view town;
		std::string_view from_map;
		tile_pos arrival;
	};
	const side sides[] = {{"aresden", "aresdend1", {464, 460}}, {"elvine", "elvined1", {35, 38}}, {"elvine", "dglv2", {62, 75}}};
	for (const side& each : sides)
	{
		travel_input input = sweep_input(data, config, each.town, 100, false);
		input.current_map = std::string(each.from_map);
		input.position = each.arrival;   // used only when it stands on dglv2
		input.maps = &maps;
		const std::vector<spot_rank> ranks = rank_spots(config.travel, data, spots, input);
		const bool closure_right = regions_reached(data.world(), *grid, {each.arrival}) == joined;
		int walkable = 0;   // in the arrival's own region (HH-0759's count)
		int in_reach = 0;   // in one of the four door-joined regions
		int pocket = 0;
		int region_refused = 0;
		std::string wrong;
		for (const spot_rank& rank : ranks)
		{
			const hunting_spot& spot = spots[rank.index];
			if (spot.map != "dglv2") continue;
			walkable += spot_reachable(*grid, each.arrival, spot) ? 1 : 0;
			const bool reachable = spot_in_regions(*grid, joined, spot);
			if (reachable) ++in_reach;
			else ++pocket;
			const bool by_region = rank.why_not == why_not_region;
			region_refused += by_region ? 1 : 0;
			if ((!reachable && rank.eligible) || (by_region && reachable)) wrong += std::format(" {}", spot.key());
		}
		checks.expect(closure_right && wrong.empty() && in_reach > walkable && region_refused == pocket,
			std::format("spot regions (HH-0762): {} from {} ({},{}): the doors onto dglv2 open its four joined regions; only pocket spots refused",
				each.town, each.from_map, each.arrival.x, each.arrival.y),
			std::format("regions reached {}; {} spots in reach (walk alone {}), {} in pockets ({} refused for it); wrong:{}",
				closure_right ? "the four" : "WRONG", in_reach, walkable, pocket, region_refused, wrong.empty() ? " none" : wrong));
	}

	// The catalogue has no spot in a pocket, so one is added: 122 tiles round (312,203), no door leads in; the ranking refuses it
	hunting_spot pocket_spot;
	pocket_spot.map = "dglv2";
	pocket_spot.x = 308;
	pocket_spot.y = 199;
	pocket_spot.width = 8;
	pocket_spot.height = 8;
	std::vector<hunting_spot> with_pocket = spots;
	with_pocket.push_back(pocket_spot);
	travel_input pocket_input = sweep_input(data, config, "aresden", 100, false);
	pocket_input.current_map = "aresdend1";
	pocket_input.maps = &maps;
	const std::vector<spot_rank> pocket_ranks = rank_spots(config.travel, data, with_pocket, pocket_input);
	const auto pocket_rank = std::find_if(pocket_ranks.begin(), pocket_ranks.end(),
		[&](const spot_rank& rank) { return rank.index == with_pocket.size() - 1; });
	const bool pocket_walkable = !spot_sample_tiles(*grid, pocket_spot).empty();
	checks.expect(pocket_walkable && pocket_rank != pocket_ranks.end() && pocket_rank->why_not == why_not_region,
		"spot regions (HH-0762): a spot in a dglv2 pocket no door leads to is refused for it", pocket_rank != pocket_ranks.end()
			? std::format("why not: {}", pocket_rank->why_not.empty() ? "kept" : std::string(pocket_rank->why_not)) : std::string("not ranked"));

	// Every other map: the region rule closes no spot off dglv2 from either town, at a spread of levels (a door's landing tile in a
	// pocket would close a whole map with no report line). The sweep leaves its position unset, so the town it starts on is not checked
	// by region: the town counts too
	std::set<std::string> closed_maps;
	for (std::string_view town : {"aresden", "elvine"})
	{
		for (int level = 1; level <= 180; level += 11)
		{
			travel_input input = sweep_input(data, config, town, level, false);
			input.maps = &maps;
			for (const spot_rank& rank : rank_spots(config.travel, data, spots, input))
			{
				const std::string& map = spots[rank.index].map;
				if (rank.why_not == why_not_region && map != "dglv2") closed_maps.insert(map);
			}
		}
	}
	std::string closed;
	for (const std::string& map : closed_maps) closed += " " + map;
	checks.expect(closed_maps.empty(), "spot regions (HH-0759): the region rule closes spots on no map but dglv2, from either town at any level",
		std::format("maps with spots closed by it:{}", closed.empty() ? " none" : closed));
	for (const paid_teleport& row : data.paid_teleports())
	{
		if (row.dest_map != "dglv2") continue;
		const auto walkable = std::count_if(spots.begin(), spots.end(), [&](const hunting_spot& spot)
		{
			return spot.map == "dglv2" && spot_reachable_by_doors(data.world(), *grid, {row.dest_x, row.dest_y}, spot);
		});
		hb::logger::log("brain-check NOTE spot regions: William row {} ({}) lands on dglv2 ({},{}): {} dglv2 spots in reach from there", row.id,
			row.side, row.dest_x, row.dest_y, walkable);
	}

	// William (HH-0759 review, HH-0762): a trip landing on dglv2 where no walk or door reaches the spot (a pocket: 122 tiles round (312,203),
	// no door) is dropped; one landing where a walk reaches it, one where only the map's doors do, one to the initial point (-1,-1, as rows 6-8
	// to 2ndmiddle and btfield) and one to another map are kept
	const tile_pos landing{263, 258};   // William's dglv2 landing, in the dglv3 region
	const auto spot_where = [&](auto&& test) -> const hunting_spot*
	{
		const auto found = std::find_if(spots.begin(), spots.end(), [&](const hunting_spot& spot) { return spot.map == "dglv2" && test(spot); });
		return found != spots.end() ? &*found : nullptr;
	};
	const hunting_spot* near_spot = spot_where([&](const hunting_spot& spot) { return spot_reachable(*grid, landing, spot); });
	const hunting_spot* door_spot = spot_where([&](const hunting_spot& spot)
	{
		return !spot_reachable(*grid, landing, spot) && spot_reachable_by_doors(data.world(), *grid, landing, spot);
	});
	bool william_ok = near_spot && door_spot && !spot_sample_tiles(*grid, pocket_spot).empty();
	if (william_ok)
	{
		const world_data& world = data.world();
		const william_trip there{1, "cityhall_1", "dglv2", 3000, 0, landing};
		william_trip initial = there;
		initial.landing = {-1, -1};
		william_trip elsewhere = there;
		elsewhere.dest_map = "dglv3";
		william_ok = william_lands_in_reach(there, *near_spot, world, maps) && william_lands_in_reach(there, *door_spot, world, maps)
			&& !william_lands_in_reach(there, pocket_spot, world, maps) && william_lands_in_reach(initial, pocket_spot, world, maps)
			&& william_lands_in_reach(elsewhere, pocket_spot, world, maps);
	}
	checks.expect(william_ok, "spot regions (HH-0762): a William trip landing on dglv2 with a pocket spot is dropped; one with a spot a walk or "
		"only the map's doors reach, one to the initial point (-1,-1) and one to another map are kept",
		near_spot && door_spot ? std::format("from ({},{}): walk {}, doors {}, pocket {}", landing.x, landing.y, near_spot->key(), door_spot->key(),
			pocket_spot.key()) : std::string("no dglv2 spot of each kind from the landing"));
}

/// <summary>HH-0762: dglv2's doors onto itself as a region graph, the next door of a region route, and a door onto the same map walked through
/// the navigator and the route walker (the server answers it with init data naming the same map: done when moved into the landing region,
/// failed when left on the tile). The graph was measured apart (scratch labeller over the .amd and map_teleport_locations): seven edges,
/// aresden -> closed and dglv3; elvine -> closed; closed -> elvine and dglv3; dglv3 -> aresden and closed.</summary>
static void check_region_doors(check_list& checks, const game_data& data, const bot_config& config, spot_catalogue& catalogue, map_cache& maps)
{
	const world_data& world = data.world();
	const map_grid* grid = maps.get("dglv2");
	checks.expect(grid != nullptr, "region doors (HH-0762): dglv2's tile map loads", "");
	if (!grid) return;
	const dglv2_regions named(*grid);

	std::set<std::pair<std::uint32_t, std::uint32_t>> edges;
	for (const region_door& door : region_doors(world, *grid)) edges.insert({door.from, door.to});
	const std::set<std::pair<std::uint32_t, std::uint32_t>> measured{{named.aresden, named.closed}, {named.aresden, named.dglv3},
		{named.elvine, named.closed}, {named.closed, named.elvine}, {named.closed, named.dglv3}, {named.dglv3, named.aresden},
		{named.dglv3, named.closed}};
	checks.expect(edges == measured && named.all().size() == 4, "region doors (HH-0762): dglv2's doors onto itself join its four large regions as measured",
		std::format("{} edges (measured {}); regions aresden {}, elvine {}, closed {}, dglv3 {}", edges.size(), measured.size(), named.aresden,
			named.elvine, named.closed, named.dglv3));

	// The next door of a way: aresden -> elvine goes by the closed region, (180,39)-(181,38); elvine -> the door to dglv3 by the closed
	// region too, (210,108)-(211,109); aresden -> the dglv3 region by (271,226)-(273,225); none from a region already a goal; none from a pocket
	const auto leg_is = [&](tile_pos from, std::set<std::uint32_t> goals, std::uint32_t region, std::set<std::pair<int, int>> doorway)
	{
		const auto leg = next_region_leg(world, *grid, from, goals);
		if (!leg) return false;
		std::set<std::pair<int, int>> tiles;
		for (const tile_pos tile : leg->doorway) tiles.insert({tile.x, tile.y});
		return leg->region == region && tiles == doorway;
	};
	std::set<std::uint32_t> dglv3_door;
	for (const tile_pos tile : world.door_tiles("dglv2", "dglv3")) dglv3_door.insert(grid->region_at(tile));
	const bool legs = leg_is({464, 460}, {named.elvine}, named.closed, {{180, 39}, {181, 39}, {181, 38}})
		&& leg_is({35, 38}, dglv3_door, named.closed, {{210, 108}, {211, 108}, {211, 109}})
		&& leg_is({464, 460}, dglv3_door, named.dglv3, {{271, 226}, {271, 225}, {272, 225}, {273, 225}})
		&& !next_region_leg(world, *grid, {464, 460}, {named.aresden}) && !next_region_leg(world, *grid, {312, 203}, {named.aresden});
	checks.expect(legs && dglv3_door == std::set<std::uint32_t>{named.dglv3}, "region doors (HH-0762): the next door of a region route is the "
		"fewest-doors way's (aresden -> elvine and elvine -> dglv3 by the closed region), none when there or from a pocket", "");

	// The navigator and the route walker through a door onto dglv2: the bot stands on the door (180,39) to the closed region
	path_finder finder;
	const navigation_world nav_world{maps, world, finder, catalogue};
	std::vector<std::uint32_t> sent;
	const auto make_nav = [&]()
	{
		return navigator(nav_world, navigator_settings{}, gait_chooser(config.movement, gait_profile{}, 1), "region-check",
			[&sent](const void* bytes, std::size_t size)
			{
				if (size >= sizeof(hb::net::PacketHeader)) sent.push_back(static_cast<const hb::net::PacketHeader*>(bytes)->msg_id);
			},
			[]() { return gait_body{}; });
	};
	const auto place = [](navigator& nav, tile_pos tile)
	{
		hb::net::PacketResponseInitDataHeader init{};
		init.header.msg_id = net::MsgId::ResponseInitData;
		init.pivot_x = static_cast<std::int16_t>(tile.x - hb::shared::view::PlayerPivotOffsetX);
		init.pivot_y = static_cast<std::int16_t>(tile.y - hb::shared::view::PlayerPivotOffsetY);
		const std::string_view name = "dglv2";
		std::copy(name.begin(), name.end(), init.map_name);
		nav.on_init_data(reinterpret_cast<const char*>(&init), sizeof(init));
	};
	// Up to the teleport: on the door tile the auth goes out, the approval brings RequestTeleport after the client's delay
	const auto through = [&](navigator& nav)
	{
		sent.clear();
		nav.update(now_ms());
		nav.on_teleport_approved();
		nav.update(now_ms() + 1000);
		return sent == std::vector<std::uint32_t>{net::MsgId::RequestTeleportAuth, net::MsgId::RequestTeleport};
	};
	const std::vector<tile_pos> doorway{{180, 39}, {181, 39}, {181, 38}};

	navigator moved = make_nav();
	place(moved, {180, 39});
	const bool moved_started = moved.go_through_map_door(doorway, named.closed);
	const bool moved_sent = through(moved);
	place(moved, {213, 470});   // get_empty_position shifted the landing (212,469) by a tile
	const bool moved_done = moved.status() == task_status::done && moved.total_stats().teleports == 1;

	navigator declined = make_nav();
	place(declined, {180, 39});
	declined.go_through_map_door(doorway, named.closed);
	const bool declined_sent = through(declined);
	place(declined, {180, 39});   // a declined request: init data on the same tile
	const bool declined_failed = declined.status() == task_status::failed;

	navigator astray = make_nav();
	place(astray, {180, 39});
	astray.go_through_map_door(doorway, named.closed);
	const bool astray_sent = through(astray);
	place(astray, {464, 460});   // moved, but into the aresden region, not the door's
	const bool astray_failed = astray.status() == task_status::failed && astray.total_stats().teleports == 0;
	checks.expect(moved_started && moved_sent && moved_done && declined_sent && declined_failed && astray_sent && astray_failed,
		"region doors (HH-0762): a door onto dglv2 is done when the server moves the bot into the landing region, failed when it stays on the "
		"tile or lands in another region",
		std::format("moved: started {}, sent {}, done {} ({}); declined: sent {}, failed {} ({}); astray: sent {}, failed {} ({})", moved_started,
			moved_sent, moved_done, moved.failure(), declined_sent, declined_failed, declined.failure(), astray_sent, astray_failed,
			astray.failure()));

	// Three refused doors onto dglv2 in a row end a trip to a spot's part of the map (max_route_failures); the trip had goal tiles, which a
	// hunt books the spot for (hunt_task::update_travel)
	navigator refused_nav = make_nav();
	place(refused_nav, {180, 39});
	route_walker refused_trip;
	refused_trip.start("dglv2", {}, {{212, 469}});
	bot_time clock = now_ms();
	route_walker::result refused_result = route_walker::result::running;
	int doors_tried = 0;
	for (int round = 0; round < 12 && refused_result == route_walker::result::running; ++round)
	{
		refused_result = refused_trip.update(refused_nav, world, travel_settings{}, 100, clock);
		if (refused_result == route_walker::result::running && refused_nav.status() == task_status::running)
		{
			++doors_tried;
			through(refused_nav);
			place(refused_nav, {180, 39});   // declined each time
		}
		clock += 5000;   // past the route's retry wait
	}
	checks.expect(refused_result == route_walker::result::failed && doors_tried == 3 && refused_trip.has_goal_tiles(),
		"region doors (HH-0762): three refused doors onto dglv2 end a trip with goal tiles (the hunt books the spot)",
		std::format("doors tried {}, failed {}: {}", doors_tried, refused_result == route_walker::result::failed, refused_trip.failure()));

	// The hunt's arrival on the spot's map (begin_visit): a spot a walk reaches opens a visit, one behind the map's doors routes, one in a
	// pocket is booked unreachable; with no tile map it opens a visit
	const std::vector<hunting_spot>& spots = catalogue.spots();
	const tile_pos arrival{464, 460};
	const auto first_spot = [&](auto&& test) -> const hunting_spot*
	{
		const auto found = std::find_if(spots.begin(), spots.end(), [&](const hunting_spot& spot) { return spot.map == "dglv2" && test(spot); });
		return found != spots.end() ? &*found : nullptr;
	};
	const hunting_spot* walk_spot = first_spot([&](const hunting_spot& spot) { return spot_reachable(*grid, arrival, spot); });
	const hunting_spot* behind_spot = first_spot([&](const hunting_spot& spot) { return !spot_reachable(*grid, arrival, spot); });
	hunting_spot pocket_spot;
	pocket_spot.map = "dglv2";
	pocket_spot.x = 308;
	pocket_spot.y = 199;
	pocket_spot.width = 8;
	pocket_spot.height = 8;
	const bool arrivals_right = walk_spot && behind_spot && arrival_at_spot(world, grid, arrival, *walk_spot) == spot_arrival::visit
		&& arrival_at_spot(world, grid, arrival, *behind_spot) == spot_arrival::by_doors
		&& arrival_at_spot(world, grid, arrival, pocket_spot) == spot_arrival::unreachable
		&& arrival_at_spot(world, nullptr, arrival, pocket_spot) == spot_arrival::visit;
	checks.expect(arrivals_right, "region doors (HH-0762): the hunt's arrival opens a visit at a spot a walk reaches, routes to one behind the "
		"map's doors, books one in a pocket unreachable", walk_spot && behind_spot ? std::format("walk {}, doors {}, pocket {}", walk_spot->key(),
			behind_spot->key(), pocket_spot.key()) : std::string("no dglv2 spot of each kind"));

	// HH-0774: a loot walk to a tile cut off over the terrain fails quietly (debug level), a plain walk to it as a warning; the standing tile
	// and a tile beside the bot are no more cut off for the caller's avoid filter (it only steers wrong turns)
	std::optional<tile_pos> cut_off;
	for (int y = pocket_spot.y; y < pocket_spot.y + pocket_spot.height && !cut_off; ++y)
	{
		for (int x = pocket_spot.x; x < pocket_spot.x + pocket_spot.width && !cut_off; ++x)
		{
			if (grid->walkable(x, y) && !grid->statically_reachable(arrival, {x, y})) cut_off = tile_pos{x, y};
		}
	}
	if (cut_off)
	{
		const tile_filter everywhere = [](int, int) { return true; };
		navigator loot_nav = make_nav();
		place(loot_nav, arrival);
		const bool loot_refused = !loot_nav.walk_to("dglv2", cut_off->x, cut_off->y, travel_pace::approach, everywhere, true);
		const bool loot_quiet = loot_nav.status() == task_status::failed && loot_nav.failure_quiet();
		navigator plain_nav = make_nav();
		place(plain_nav, arrival);
		const bool plain_refused = !plain_nav.walk_to("dglv2", cut_off->x, cut_off->y, travel_pace::approach);
		const bool plain_loud = plain_nav.status() == task_status::failed && !plain_nav.failure_quiet();
		navigator home_nav = make_nav();
		place(home_nav, arrival);
		const bool home_started = home_nav.walk_to("dglv2", arrival.x + 1, arrival.y, travel_pace::approach, everywhere, true);
		checks.expect(loot_refused && loot_quiet && plain_refused && plain_loud && home_started,
			"quiet walk (HH-0774): a loot walk to a tile cut off over the terrain fails quietly, a plain walk loudly, and a quiet walk to a reachable "
			"neighbour starts whatever its avoid filter marks",
			std::format("refused {}/{}, quiet {}, loud {}, started {}", loot_refused, plain_refused, loot_quiet, plain_loud, home_started));
	}
	else
	{
		checks.expect(false, "quiet walk (HH-0774): a walkable tile cut off from the arrival exists in the pocket spot", "none found");
	}

	// The route walker: a goal in the closed region from the door tile takes the door, then arrives; a trip to dglv3 from aresden's arrival
	// starts a door onto dglv2 (no door of dglv3 is walkable from there), and one from elvine's arrival likewise
	navigator walker_nav = make_nav();
	place(walker_nav, {180, 39});
	route_walker walker;
	walker.start("dglv2", {}, {{212, 469}, {220, 460}});
	const bool walker_door = walker.update(walker_nav, world, travel_settings{}, 100, now_ms()) == route_walker::result::running
		&& walker_nav.status() == task_status::running && through(walker_nav);
	place(walker_nav, {212, 469});
	const bool walker_arrived = walker.update(walker_nav, world, travel_settings{}, 100, now_ms()) == route_walker::result::arrived;

	// Toward the region the fewest-doors way enters first: aresden straight to the dglv3 region, elvine by the closed region
	const auto starts_map_door = [&](tile_pos from, std::uint32_t toward)
	{
		navigator nav = make_nav();
		place(nav, from);
		route_walker trip;
		trip.start("dglv3");
		return trip.update(nav, world, travel_settings{}, 100, now_ms()) == route_walker::result::running && nav.status() == task_status::running
			&& nav.door_landing_region() == toward;
	};
	const bool dglv3_from_aresden = starts_map_door({464, 460}, named.dglv3);
	const bool dglv3_from_elvine = starts_map_door({35, 38}, named.closed);
	checks.expect(walker_door && walker_arrived && dglv3_from_aresden && dglv3_from_elvine,
		"region doors (HH-0762): the route walker takes a door onto dglv2 to the goal's region and arrives; a trip to dglv3 from either side's "
		"arrival starts on a door onto dglv2", std::format("door {}, arrived {}; dglv3 from aresden {}, from elvine {}", walker_door, walker_arrived,
			dglv3_from_aresden, dglv3_from_elvine));
}

/// <summary>HH-0773 route dangers: on the real 2ndmiddle, a level 46 warrior's walk from the north door to the southern zombie spot goes
/// round the middle (the cyclops and troll area it refuses, a helhound sighting, a helhound death), within the stretch; it walks the plain
/// way when no way round exists, and walks through the zone it stands in.</summary>
static void check_route_dangers(check_list& checks, const game_data& data, const bot_config& config, spot_catalogue& catalogue, map_cache& maps)
{
	const map_grid* grid = maps.get("2ndmiddle");
	checks.expect(grid != nullptr, "route dangers (HH-0773): the 2ndmiddle map loads");
	if (!grid) return;
	const travel_settings travel;
	const route_shun_rules rules{.expansions = static_cast<std::size_t>(travel.route_shun_expansions), .area_factor = travel.route_shun_area_factor,
		.max_stretch = travel.route_shun_max_stretch, .slack_tiles = travel.route_shun_slack_tiles,
		.fail_memory_ms = static_cast<bot_time>(travel.route_shun_fail_seconds) * 1000};
	travel_input input = sweep_input(data, config, "aresden", 46, false);
	input.me.max_hp = input.me.hp = 288;
	const auto refused = [&](int config_id)
	{
		const npc_info* npc = data.npc(config_id);
		return npc && refuses_fight(*npc, nullptr, input.me);
	};
	const auto walkable_near = [grid](tile_pos at) -> std::optional<tile_pos>
	{
		for (int r = 0; r < 6; ++r)
		{
			for (int dy = -r; dy <= r; ++dy)
			{
				for (int dx = -r; dx <= r; ++dx)
				{
					if (grid->walkable(at.x + dx, at.y + dy) && !grid->teleport_tile(at.x + dx, at.y + dy)) return tile_pos{at.x + dx, at.y + dy};
				}
			}
		}
		return std::nullopt;
	};
	const auto start = walkable_near({126, 27});   // a step in from the north door (126,24)
	const auto goal = walkable_near({128, 195});   // the zombie spawn area at (126,193)
	checks.expect(start && goal, "route dangers (HH-0773): walkable tiles by 2ndmiddle's north door and its southern zombie spot");
	if (!start || !goal) return;
	path_finder finder;
	const tile_filter none;
	const std::vector<tile_pos> goals{*goal};
	const auto plain = finder.find(*grid, *start, goals, none);
	checks.expect(plain && !plain->empty(), "route dangers (HH-0773): a plain path runs from the north door to the zombie spot");
	if (!plain || plain->empty()) return;
	const auto on = [](const std::vector<danger_zone>& zones, const std::vector<tile_pos>& steps)
	{
		return std::count_if(steps.begin(), steps.end(), [&](tile_pos tile) { return in_danger(zones, "2ndmiddle", tile); });
	};

	// The refused kinds' spawn areas: the middle's cyclops (18) and troll (17) area is one, the plain path crosses it, the way round does not
	const std::vector<danger_zone> spawns = route_danger_zones(travel, data, "2ndmiddle", 46, refused, nullptr, 0.0, {});
	const bool middle = std::any_of(spawns.begin(), spawns.end(), [](const danger_zone& zone) { return zone.npc_config_id == 18 || zone.npc_config_id == 17; });
	const route_round round = plan_round(finder, *grid, "2ndmiddle", *start, goals, none, spawns, *plain, rules);
	const double longest = static_cast<double>(plain->size()) * rules.max_stretch + rules.slack_tiles;
	// How near the walk comes to the cyclops spawn area itself (a lightning reaches 9 tiles across)
	const auto nearest_to_cyclopes = [&](const std::vector<tile_pos>& steps)
	{
		int nearest = 1000;
		for (const spot_generator& spot : data.spot_generators())
		{
			if (spot.map != "2ndmiddle" || spot.npc_config_id != 18) continue;
			for (const tile_pos tile : steps)
			{
				const int dx = std::max({spot.x - tile.x, 0, tile.x - (spot.x + spot.width - 1)});
				const int dy = std::max({spot.y - tile.y, 0, tile.y - (spot.y + spot.height - 1)});
				nearest = std::min(nearest, std::max(dx, dy));
			}
		}
		return nearest;
	};
	const int round_gap = round.steps ? nearest_to_cyclopes(*round.steps) : -1;
	const bool rounds_middle = middle && round.crossed && round.steps && on(spawns, *round.steps) == 0 && round.steps->back() == *goal
		&& static_cast<double>(round.steps->size()) <= longest && round_gap > 9;
	checks.expect(rounds_middle, "route dangers (HH-0773): a level 46 warrior at 288 HP walking 2ndmiddle's north door to its southern zombie "
		"spot goes round the cyclops and troll area in the middle, beyond a lightning's 9 tiles of it, within 1.8 x the shortest way + 20 tiles",
		std::format("{} zones (middle {}), plain {} steps with {} in them, {} tiles from the cyclopes; round {} steps with {}, {} tiles from them",
			spawns.size(), middle, plain->size(), on(spawns, *plain), nearest_to_cyclopes(*plain), round.steps ? round.steps->size() : 0,
			round.steps ? on(spawns, *round.steps) : -1, round_gap));

	// A helhound seen on that way and a helhound death beside it: rounded too
	const std::vector<tile_pos>& base = round.steps ? *round.steps : *plain;
	const tile_pos seen_at = base[base.size() / 3];
	const tile_pos died_at = base[base.size() * 2 / 3];
	const std::vector<death_record> deaths{{"2ndmiddle", died_at.x, died_at.y, "npc.hellhound.name", 46, 100.0, 14, 0}};
	const std::vector<danger_zone> all = route_danger_zones(travel, data, "2ndmiddle", 46, refused, &deaths, 200.0, {seen_at});
	const route_round round_all = plan_round(finder, *grid, "2ndmiddle", *start, goals, none, all, *plain, rules);
	const bool rounds_all = all.size() == spawns.size() + 2 && round_all.steps && on(all, *round_all.steps) == 0
		&& static_cast<double>(round_all.steps->size()) <= longest;
	travel_settings no_deaths = travel;
	no_deaths.route_shun_killer_min_danger = 0.0;
	travel_settings off = travel;
	off.route_shun = false;
	const bool keyed = route_danger_zones(no_deaths, data, "2ndmiddle", 46, refused, &deaths, 200.0, {}).size() == spawns.size()
		&& route_danger_zones(off, data, "2ndmiddle", 46, refused, &deaths, 200.0, {seen_at}).empty();
	checks.expect(rounds_all && keyed, "route dangers (HH-0773): a helhound sighting and a helhound death on that way are rounded as well; "
		"route_shun_killer_min_danger 0 drops the death and route_shun off every zone",
		std::format("{} zones, round {} steps with {} in them", all.size(), round_all.steps ? round_all.steps->size() : 0,
			round_all.steps ? on(all, *round_all.steps) : -1));

	// No way round: a band across the whole map walks plain; a zone the bot stands in is walked through (no stall either way)
	const tile_pos mid = (*plain)[plain->size() / 2];
	const std::vector<danger_zone> band{{"2ndmiddle", -1000, mid.y - 2, 10000, mid.y + 2, 0}};
	const route_round blocked_round = plan_round(finder, *grid, "2ndmiddle", *start, goals, none, band, *plain, rules);
	const std::vector<danger_zone> around_start{{"2ndmiddle", start->x - 30, start->y - 30, start->x + 30, start->y + 30, 0}};
	const route_round inside = plan_round(finder, *grid, "2ndmiddle", *start, goals, none, around_start, *plain, rules);
	route_shun_rules tight = rules;
	tight.max_stretch = 1.0;
	tight.slack_tiles = 0;
	const route_round too_long = plan_round(finder, *grid, "2ndmiddle", *start, goals, none, spawns, *plain, tight);
	checks.expect(blocked_round.crossed && !blocked_round.steps && !inside.crossed && too_long.crossed && !too_long.steps,
		"route dangers (HH-0773): a band across the whole map leaves no way round (walk plain), the zone the bot stands in is walked through, "
		"and a way round longer than the stretch allows is not taken",
		std::format("band crossed {} steps {}, inside crossed {}, tight crossed {} steps {}", blocked_round.crossed, blocked_round.steps.has_value(),
			inside.crossed, too_long.crossed, too_long.steps.has_value()));

	// Live replays (04:53 bot-000332, 05:18 bot-000006): their walks found no way round; static zones alone, and what stops them
	{
		struct live_walk
		{
			std::string_view map;
			int level = 0;
			int max_hp = 0;
			bool mage = false;
			tile_pos from;
			tile_pos to;
		};
		std::string replay;
		for (const live_walk& walk : {live_walk{"2ndmiddle", 25, 166, false, {137, 104}, {133, 205}}, live_walk{"elvined1", 42, 175, true, {40, 66}, {38, 134}}})
		{
			const map_grid* walk_grid = maps.get(std::string(walk.map));
			if (!walk_grid) continue;
			travel_input walker = sweep_input(data, config, "aresden", walk.level, walk.mage);
			walker.me.max_hp = walker.me.hp = walk.max_hp;
			const auto walker_refuses = [&](int config_id)
			{
				const npc_info* npc = data.npc(config_id);
				return npc && refuses_fight(*npc, nullptr, walker.me);
			};
			const std::vector<danger_zone> zones = route_danger_zones(travel, data, walk.map, walk.level, walker_refuses, nullptr, 0.0, {});
			const std::vector<tile_pos> walk_goals{walk.to};
			const auto walk_plain = finder.find(*walk_grid, walk.from, walk_goals, none);
			if (!walk_plain) continue;
			route_shun_rules open_rules = rules;
			open_rules.expansions = 400000;
			open_rules.max_stretch = 10.0;
			const route_round live = plan_round(finder, *walk_grid, walk.map, walk.from, walk_goals, none, zones, *walk_plain, rules);
			const route_round open = plan_round(finder, *walk_grid, walk.map, walk.from, walk_goals, none, zones, *walk_plain, open_rules);
			std::string kinds;
			for (const danger_zone& zone : zones) kinds += std::format(" {}@{},{}-{},{}", zone.npc_config_id, zone.x0, zone.y0, zone.x1, zone.y1);
			replay += std::format(" {} L{} {} HP: {} zones [{}], plain {} steps, crossed {}, round {}, unbounded round {};", walk.map, walk.level,
				walk.max_hp, zones.size(), kinds, walk_plain->size(), live.crossed, live.steps ? std::format("{} steps", live.steps->size()) : "none",
				open.steps ? std::format("{} steps", open.steps->size()) : "none");
		}
		hb::logger::log("brain-check NOTE route dangers (HH-0773): live replays, static zones only:{}", replay);
	}

	// The tiers (live: bot-000332's walk (137,104) to (133,205) went plain with "no way round"; its static zones alone round in 129 steps): a
	// ring of sightings round the start, then a ring of deaths, walls it in; the walk drops them in turn and still rounds the middle
	{
		const tile_pos from{137, 104};
		const tile_pos to{133, 205};
		travel_input walker = sweep_input(data, config, "aresden", 25, false);
		walker.me.max_hp = walker.me.hp = 166;
		const auto walker_refuses = [&](int config_id)
		{
			const npc_info* npc = data.npc(config_id);
			return npc && refuses_fight(*npc, nullptr, walker.me);
		};
		std::vector<tile_pos> ring;
		for (int dy = -1; dy <= 1; ++dy)
		{
			for (int dx = -1; dx <= 1; ++dx)
			{
				if (dx != 0 || dy != 0) ring.push_back({from.x + dx * 13, from.y + dy * 13});
			}
		}
		std::vector<death_record> ring_deaths;
		for (const tile_pos tile : ring) ring_deaths.push_back({"2ndmiddle", tile.x, tile.y, "npc.helhound.name", 25, 100.0, 14, 0});
		const std::vector<danger_zone> statics = route_danger_zones(travel, data, "2ndmiddle", 25, walker_refuses, nullptr, 0.0, {});
		const std::vector<danger_zone> seen = route_danger_zones(travel, data, "2ndmiddle", 25, walker_refuses, nullptr, 0.0, ring);
		const std::vector<danger_zone> died = route_danger_zones(travel, data, "2ndmiddle", 25, walker_refuses, &ring_deaths, 200.0, {});
		const std::vector<tile_pos> to_goal{to};
		const auto walk_plain = finder.find(*grid, from, to_goal, none);
		if (walk_plain)
		{
			const route_round by_sight = plan_round_tiers(finder, *grid, "2ndmiddle", from, to_goal, none, seen, *walk_plain, rules, true);
			const route_round by_death = plan_round_tiers(finder, *grid, "2ndmiddle", from, to_goal, none, died, *walk_plain, rules, true);
			const route_round no_tiers = plan_round_tiers(finder, *grid, "2ndmiddle", from, to_goal, none, seen, *walk_plain, rules, false);
			// Slime is npc id 0 (review): its deaths are deaths by their kind field, dropped at tier 2 like any other, never as sightings
			std::vector<death_record> slime_deaths = ring_deaths;
			for (death_record& death : slime_deaths) death.killer_config = 0;
			const std::vector<danger_zone> slimed = route_danger_zones(travel, data, "2ndmiddle", 25, walker_refuses, &slime_deaths, 200.0, {});
			const route_round by_slime = plan_round_tiers(finder, *grid, "2ndmiddle", from, to_goal, none, slimed, *walk_plain, rules, true);
			// A tier remembered from a walk before starts there: one search, not the failing full one first
			const route_round remembered = plan_round_tiers(finder, *grid, "2ndmiddle", from, to_goal, none, seen, *walk_plain, rules, true, 1);
			// A remembered tier 2 (deaths dropped) with the sightings gone: the walk starts at tier 1 and rounds a death on its way again
			const tile_pos death_on_way = (*walk_plain)[walk_plain->size() / 2];
			const std::vector<death_record> one_death{{"2ndmiddle", death_on_way.x, death_on_way.y, "npc.helhound.name", 25, 100.0, 14, 0}};
			const std::vector<danger_zone> later = route_danger_zones(travel, data, "2ndmiddle", 25, walker_refuses, &one_death, 200.0, {});
			const route_round after_tier_two = plan_round_tiers(finder, *grid, "2ndmiddle", from, to_goal, none, later, *walk_plain, rules, true,
				start_tier_for(2));
			const bool deaths_back = start_tier_for(2) == 1 && start_tier_for(1) == 1 && after_tier_two.tier == 1 && after_tier_two.steps
				&& on(later, *after_tier_two.steps) == 0;
			checks.expect(deaths_back, "route dangers (HH-0773 review): a walk remembered at tier 2 starts at tier 1, so once the sightings are "
				"gone it rounds a death on its way again (one search), never skipping the deaths for good",
				std::format("start {} for 2; tier {} {} steps, {} in the zones, {} searches", start_tier_for(2), after_tier_two.tier,
					after_tier_two.steps ? after_tier_two.steps->size() : 0, after_tier_two.steps ? on(later, *after_tier_two.steps) : -1,
					after_tier_two.searches));
			const auto kinds_are = [](const std::vector<danger_zone>& zones, std::size_t first, zone_kind::type kind)
			{
				return zones.size() > first && std::all_of(zones.begin() + static_cast<std::ptrdiff_t>(first), zones.end(),
					[kind](const danger_zone& zone) { return zone.kind == kind; });
			};
			const bool kinds_right = std::all_of(statics.begin(), statics.end(), [](const danger_zone& zone) { return zone.kind == zone_kind::spawn; })
				&& kinds_are(seen, statics.size(), zone_kind::sighting) && kinds_are(died, statics.size(), zone_kind::death)
				&& kinds_are(slimed, statics.size(), zone_kind::death) && slimed.back().npc_config_id == 0;
			const bool tiers_work = by_sight.tier == 1 && by_sight.steps && on(statics, *by_sight.steps) == 0 && by_death.tier == 2 && by_death.steps
				&& on(statics, *by_death.steps) == 0 && no_tiers.crossed && !no_tiers.steps && by_slime.tier == 2 && by_slime.steps
				&& remembered.tier == 1 && remembered.steps && remembered.searches == 1 && kinds_right;
			checks.expect(tiers_work, "route dangers (HH-0773 live): bot-000332's walk across 2ndmiddle, walled in by a ring of sightings, then "
				"by a ring of deaths (slime's, npc id 0, too), drops them in turn by their kind and still goes round the middle's spawn areas; a "
				"remembered tier takes one search; route_shun_drop_tiers off walks it plain",
				std::format("plain {} steps; sightings: tier {} {} steps, {} searches; deaths: tier {} {} steps; slime: tier {}; remembered: tier {} "
					"{} searches; no tiers: crossed {} steps {}; kinds {}", walk_plain->size(), by_sight.tier, by_sight.steps ? by_sight.steps->size() : 0,
					by_sight.searches, by_death.tier, by_death.steps ? by_death.steps->size() : 0, by_slime.tier, remembered.tier, remembered.searches,
					no_tiers.crossed, no_tiers.steps.has_value(), kinds_right));
		}
		else
		{
			checks.expect(false, "route dangers (HH-0773 live): a plain path from (137,104) to (133,205) on 2ndmiddle");
		}
	}

	// Cost (review): 400 walks from the door to that goal, each a new task planned once, with the band (no way round) set: the failure is
	// remembered for the goal and the same areas, so they cost about what 400 plain walks cost. A way round is planned again round the
	// same zones (one search), never plain then round
	const navigation_world nav_world{maps, data.world(), finder, catalogue};
	const auto make_nav = [&]()
	{
		return navigator(nav_world, navigator_settings{}, gait_chooser(config.movement, gait_profile{}, 1), "route-check",
			[](const void*, std::size_t) {}, []() { return gait_body{}; });
	};
	const auto place = [](navigator& nav, tile_pos tile)
	{
		hb::net::PacketResponseInitDataHeader init{};
		init.header.msg_id = net::MsgId::ResponseInitData;
		init.pivot_x = static_cast<std::int16_t>(tile.x - hb::shared::view::PlayerPivotOffsetX);
		init.pivot_y = static_cast<std::int16_t>(tile.y - hb::shared::view::PlayerPivotOffsetY);
		const std::string_view name = "2ndmiddle";
		std::copy(name.begin(), name.end(), init.map_name);
		nav.on_init_data(reinterpret_cast<const char*>(&init), sizeof(init));
	};
	constexpr int walks = 400;
	struct walk_run
	{
		double ms = 0.0;
		std::size_t searches = 0;
		int plans = 0;
	};
	route_shun_rules held = rules;   // the run's clock moves 2 s a walk: the failure is held over the whole of it
	held.fail_memory_ms = static_cast<bot_time>(walks + 1) * 2000;
	const auto run_walks = [&](const std::vector<danger_zone>& zones, int count)
	{
		navigator nav = make_nav();
		walk_run run;
		const bot_time base = now_ms();
		const auto began = std::chrono::steady_clock::now();
		for (int walk = 0; walk < count; ++walk)
		{
			place(nav, *start);   // a fresh stand each time, a step's time later: nothing in flight, so the walk plans at once
			if (!zones.empty()) nav.set_route_dangers(zones, held);
			if (nav.walk_to("2ndmiddle", goal->x, goal->y, travel_pace::travel)) nav.update(base + static_cast<bot_time>(walk + 1) * 2000);
		}
		run.ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - began).count();
		run.searches = nav.round_searches();
		run.plans = nav.total_stats().plans;
		return run;
	};
	const walk_run plain_walks = run_walks({}, walks);
	const walk_run failing_walks = run_walks(band, walks);
	const walk_run rounding_walks = run_walks(spawns, walks / 10);
	route_shun_rules forgetful = rules;
	forgetful.fail_memory_ms = 0;
	const auto single_failure = [&]()
	{
		const auto began = std::chrono::steady_clock::now();
		const route_round once = plan_round(finder, *grid, "2ndmiddle", *start, goals, none, band, *plain, forgetful);
		return std::pair{std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - began).count(), once.crossed && !once.steps};
	};
	const auto [failure_ms, failed] = single_failure();
	// Not every walk plans in its tick (the gait may hold the first step): the plain run's cost per plan is the yardstick
	const double plain_per_plan = plain_walks.plans > 0 ? plain_walks.ms / plain_walks.plans : 0.0;
	const bool cheap = plain_walks.plans > walks / 4 && failing_walks.plans > walks / 4 && failing_walks.searches == 1 && failed
		&& failing_walks.ms <= plain_per_plan * failing_walks.plans * 1.5 + failure_ms + 100.0
		&& rounding_walks.searches == static_cast<std::size_t>(rounding_walks.plans);
	checks.expect(cheap, "route dangers (HH-0773 review): 400 walks to a goal with no way round search round the areas once (the failure is "
		"remembered for that goal and those areas, across walks) and cost no more than 1.5 x as many plain plans + one failed search + 100 ms; "
		"walks with a way round search round them once a plan",
		std::format("plain {:.1f} ms ({} plans, {:.2f} ms each); failing {:.1f} ms ({} plans, {} searches round); rounding {:.1f} ms ({} plans, {} "
			"searches round, {:.2f} ms a plan); one failed search {:.1f} ms", plain_walks.ms, plain_walks.plans, plain_per_plan, failing_walks.ms,
			failing_walks.plans, failing_walks.searches, rounding_walks.ms, rounding_walks.plans, rounding_walks.searches,
			rounding_walks.plans > 0 ? rounding_walks.ms / rounding_walks.plans : 0.0, failure_ms));
}

/// <summary>HH-0773 door runs: an escape that cannot recall takes a real door this near, never to a deeper floor, the enemy town, a map it
/// ran from (no ping-pong), a map over its out-hit limit, or from a map whose depth is unknown; a later run only from a shallower map.</summary>
static void check_escape_doors(check_list& checks, const game_data& data, const bot_config& config, map_cache& maps)
{
	const world_data& world = data.world();
	const travel_settings& travel = config.travel;
	const int reach = config.escape.door_flight_max_tiles;
	const auto first_door = [&](std::string_view map, std::string_view dest) -> std::optional<tile_pos>
	{
		const std::vector<tile_pos> tiles = world.door_tiles(map, dest);
		return tiles.empty() ? std::nullopt : std::optional<tile_pos>(tiles.front());
	};
	const auto beside = [](tile_pos door, int dy) { return tile_pos{door.x, door.y + dy}; };
	const auto pick = [&](const escape_door_ask& ask) { return escape_door_from(world, travel, maps.get(ask.map), ask); };
	const auto named = [](const std::optional<escape_door>& door) { return door ? door->dest_map : std::string("none"); };
	std::string detail;
	bool right = reach == 12;

	// 2ndmiddle's south door (to arefarm, a door nearer aresden) from a few tiles north of it: taken; from the map's middle, with reach 0,
	// with no known depth here (no home town), with arefarm run from, over the out-hit limit, or not shallower than a last run: none
	const auto south = first_door("2ndmiddle", "arefarm");
	const map_grid* middle_grid = maps.get("2ndmiddle");
	std::optional<tile_pos> by_door;
	if (south && middle_grid)
	{
		for (int dy = -3; dy >= -8 && !by_door; --dy)
		{
			if (middle_grid->walkable(south->x, south->y + dy) && middle_grid->statically_reachable(beside(*south, dy), *south)) by_door = beside(*south, dy);
		}
	}
	if (by_door)
	{
		const escape_door_ask ask{"2ndmiddle", *by_door, 40, "aresden", "elvine", reach};
		const auto taken = pick(ask);
		escape_door_ask from_middle = ask;
		from_middle.from = {126, 120};
		escape_door_ask off = ask;
		off.max_tiles = 0;
		escape_door_ask homeless = ask;
		homeless.home_town = "";
		const std::vector<std::string> ran{"arefarm"};
		escape_door_ask back = ask;
		back.ran_from = &ran;
		escape_door_ask feared = ask;
		feared.too_dangerous = [](std::string_view map) { return map == "arefarm"; };
		const int depth = taken ? taken->from_depth : 0;
		escape_door_ask level_run = ask;
		level_run.shallower_than = depth;
		escape_door_ask shallower_run = ask;
		shallower_run.shallower_than = depth + 1;
		const auto again = pick(shallower_run);
		const auto feared_pick = pick(feared);   // its only door in reach is feared: the danger rule drops, it still runs
		const std::array refused{pick(from_middle), pick(off), pick(homeless), pick(back), pick(level_run)};
		const bool nones = std::none_of(refused.begin(), refused.end(), [](const auto& door) { return door.has_value(); });
		right = right && taken && taken->dest_map == "arefarm" && taken->tiles <= reach && depth > 0
			&& depth == doors_from(world, travel, "aresden", "2ndmiddle", 40, "elvine") && nones && again && again->dest_map == "arefarm"
			&& feared_pick && feared_pick->dest_map == "arefarm";
		detail += std::format("2ndmiddle south door ({},{}): from ({},{}) -> {} (depth {}); middle {}, reach 0 {}, no home {}, arefarm run from {}, "
			"arefarm feared (no other door) {}, a second run at depth {} {}, from depth {} {};", south->x, south->y, by_door->x, by_door->y, named(taken),
			depth, named(refused[0]), named(refused[1]), named(refused[2]), named(refused[3]), named(feared_pick), depth, named(refused[4]), depth + 1,
			named(again));
	}
	else
	{
		right = false;
		detail += " no tile beside 2ndmiddle's door to arefarm;";
	}

	// Never deeper: on arefarm's door to 2ndmiddle, 2ndmiddle (one more door from aresden) is not a refuge
	if (const auto down = first_door("arefarm", "2ndmiddle"))
	{
		const auto deeper = pick({"arefarm", *down, 40, "aresden", "elvine", reach});
		right = right && (!deeper || deeper->dest_map != "2ndmiddle");
		detail += std::format(" on arefarm's 2ndmiddle door: {};", named(deeper));
	}
	else
	{
		right = false;
		detail += " no arefarm door to 2ndmiddle;";
	}

	// No ping-pong: aresdend1 and huntzone2 are both a door from aresden, with doors both ways. On aresdend1's huntzone2 door it takes it,
	// but not once it ran from huntzone2 this escape
	if (const auto across = first_door("aresdend1", "huntzone2"))
	{
		escape_door_ask ask{"aresdend1", *across, 40, "aresden", "elvine", reach};
		const auto ahead = pick(ask);
		const std::vector<std::string> ran{"huntzone2"};
		ask.ran_from = &ran;
		const auto back = pick(ask);
		right = right && ahead && ahead->dest_map == "huntzone2" && (!back || back->dest_map != "huntzone2");
		detail += std::format(" on aresdend1's huntzone2 door: {}, having run from huntzone2 {};", named(ahead), named(back));
	}
	else
	{
		right = false;
		detail += " no aresdend1 door to huntzone2;";
	}

	// Never the enemy town (HH-0785): on arefarm's door to aresden, an elvine citizen does not run into aresden; an aresden one does
	if (const auto town_door = first_door("arefarm", "aresden"))
	{
		const auto elvine_pick = pick({"arefarm", *town_door, 20, "elvine", "aresden", reach});
		const auto aresden_pick = pick({"arefarm", *town_door, 20, "aresden", "elvine", reach});
		right = right && (!elvine_pick || elvine_pick->dest_map != "aresden") && aresden_pick && aresden_pick->dest_map == "aresden";
		detail += std::format(" arefarm's aresden door: elvine citizen {}, aresden citizen {}", named(elvine_pick), named(aresden_pick));
	}
	else
	{
		right = false;
		detail += " no arefarm door to aresden";
	}
	// A level 45 Aresden bot on dglv2 beside its door to aresdend1, which the helhound refusal shuts (map_too_dangerous): with no door in
	// reach to a map not too dangerous, it still runs, through the refused one
	if (const auto up = first_door("dglv2", "aresdend1"); up && maps.get("dglv2"))
	{
		const map_grid& grid = *maps.get("dglv2");
		std::optional<tile_pos> near_up;
		for (int dy = -8; dy <= 8 && !near_up; ++dy)
		{
			if (dy != 0 && std::abs(dy) >= 3 && grid.walkable(up->x, up->y + dy) && grid.statically_reachable(beside(*up, dy), *up)) near_up = beside(*up, dy);
		}
		const travel_input hound_bot = sweep_input(data, config, "aresden", 45, false);
		escape_door_ask ask{"dglv2", near_up.value_or(*up), 45, "aresden", "elvine", reach};
		ask.too_dangerous = [&](std::string_view map) { return map_too_dangerous(travel, data, map, hound_bot); };
		const auto out = pick(ask);
		bool every_door_feared = true;
		for (const teleport_row& row : world.teleports_from("dglv2"))
		{
			if (row.dest_map == "dglv2" || ask.too_dangerous(row.dest_map)) continue;
			for (const tile_pos tile : world.door_tiles("dglv2", row.dest_map))
			{
				if (std::max(std::abs(tile.x - ask.from.x), std::abs(tile.y - ask.from.y)) <= reach) every_door_feared = false;
			}
		}
		right = right && near_up && ask.too_dangerous("aresdend1") && every_door_feared && out;
		detail += std::format("; level 45 on dglv2 by its aresdend1 door ({},{}), aresdend1 too dangerous {}, every door in reach too dangerous {}: {}",
			up->x, up->y, ask.too_dangerous("aresdend1"), every_door_feared, named(out));
	}
	else
	{
		right = false;
		detail += "; no dglv2 door to aresdend1";
	}
	checks.expect(right, "escape doors (HH-0773): an escape that cannot recall runs through a real door within door_flight_max_tiles (12): "
		"2ndmiddle's arefarm door from beside it; none from the middle, with the key 0, with no known depth, back to a map it ran from, or a "
		"second run not from a shallower map; never onto a deeper floor nor into the enemy town; a map over its out-hit limit only when no other "
		"door is in reach (arefarm feared; a level 45 bot on dglv2 whose doors all lead to helhound maps)", detail);

	// update_door's verdict (judge_door_run) with the default keys: a walk that steps runs on; no step in door_flight_stall_ms or past
	// door_flight_seconds falls back to the flight legs; the recall turned due (the lock ran out) recalls; through the door wins over all.
	// On the door tile with the teleport handshake out (navigator::busy) past the stall time, the run time and with the recall due, it runs on
	const int seconds = config.escape.door_flight_seconds;
	const int stall = config.escape.door_flight_stall_ms;
	const bot_time start = 100000;
	const auto judge = [&](bool new_map, bool recall_now, bool walking, bot_time now, bot_time last_step, bool awaiting = false)
	{
		return judge_door_run(new_map, awaiting, recall_now, walking, now, start, last_step, seconds, stall);
	};
	const bool handshake = judge(false, false, true, start + 3000 + stall * 2, start + 3000, true) == door_run::keep_on
		&& judge(false, true, true, start + 3000 + stall * 2, start + 3000, true) == door_run::keep_on
		&& judge(false, false, true, start + seconds * 1000 + 500, start + 3000, true) == door_run::keep_on
		&& judge(true, false, false, start + 3000 + stall * 2, start + 3000, true) == door_run::through;
	const bool stepping = judge(false, false, true, start + 1500, start + 1000) == door_run::keep_on;
	const bool stalled = judge(false, false, true, start + stall, start) == door_run::stalled
		&& judge(false, false, true, start + 3000 + stall, start + 3000) == door_run::stalled
		&& judge(false, false, true, start + 3000 + stall - 1, start + 3000) == door_run::keep_on;
	const bool too_long = judge(false, false, true, start + seconds * 1000, start + seconds * 1000 - 100) == door_run::too_long;
	const bool ended = judge(false, false, false, start + 500, start) == door_run::failed;
	const bool recall = judge(false, true, true, start + 500, start + 400) == door_run::recall
		&& judge(false, true, true, start + stall, start) == door_run::recall;
	const bool through = judge(true, true, false, start + seconds * 1000, start) == door_run::through;
	checks.expect(seconds == 8 && stall == 2000 && stepping && stalled && too_long && ended && recall && through && handshake,
		"door run verdict (HH-0773): a stepping walk runs on; 2000 ms without a step or 8 s in all falls back to the flight legs, as does a walk "
		"that ended; the recall turned due leaves the run for the recall; on another map it is through; on the door tile with the teleport "
		"pending past the stall time it is not dropped",
		std::format("stepping {}, stalled {}, too long {}, ended {}, recall {}, through {}, teleport pending {}", stepping, stalled, too_long, ended,
			recall, through, handshake));
}

static void check_caster_sweep(check_list& checks, const game_data& data, const bot_config& config, spot_catalogue& catalogue)
{
	// HH-0687: a caster ranked by its spells (fists in hand) has a spot in its level band at every level it casts at; where it goes
	const std::vector<hunting_spot>& spots = catalogue.spots();
	std::mt19937 random(13);
	bool always = true;
	std::string gaps;
	std::optional<int> off_town;
	std::string path;
	std::string last_map;
	int casting_levels = 0;
	for (int level = 1; level <= 180; ++level)
	{
		const bot_character caster = sweep_caster(data, config.magic, level);
		if (!is_caster(data, caster, build_kind::mage)) continue;
		++casting_levels;
		travel_input input = sweep_input(data, config, "aresden", level, true);
		input.me.max_hp = caster.max_hp;
		input.me.hp = caster.max_hp;
		input.by_spell = caster_fit(config.magic, data, caster, input.me, cast_cycle_ms(config.magic, 1000), 1000, input.health_potions, true);
		input.pits = pit_spot_rules_of(config.magic, 1000);
		const std::vector<spot_rank> ranks = rank_spots(config.travel, data, spots, input);
		const auto choice = pick_spot(ranks, 0.0, random);
		const std::string map = choice ? spots[ranks[*choice].index].map : std::string("none");
		if (!choice || !map_admits_level(data.world(), map, level))
		{
			always = false;
			if (gaps.size() < 200) gaps += std::format(" {}", level);
		}
		if (!off_town && choice && map != "aresden" && map != "arefarm") off_town = level;
		if (map != last_map)
		{
			path += std::format(" {}:{}", level, map);
			last_map = map;
		}
	}
	checks.expect(casting_levels > 0 && always, "caster sweep (HH-0687): aresden mage ranked by its spells: a reachable spot inside its level band at every level it casts at",
		always ? std::format("{} casting levels; maps by level:{}", casting_levels, path) : std::format("none at levels{}; maps by level:{}", gaps, path));
	hb::logger::log("brain-check NOTE caster sweep: aresden mage by spell: first off the town and its farm by prior alone: {}",
		off_town ? std::format("level {}", *off_town) : std::string("never"));

	// A spot slip's wider ranking (HH-0688): every spot open before stays open with the same score, and a spot it opens was closed only
	// by the danger share; the level, depth, recall, side and kill-fast rules stay absolute. A caster keeps the narrow ranking's mode, by
	// spell or by its weapon (as the brain's spot slip does). Warriors at every 7th level, then mages, then mages whose spells pay for no
	// kill (so ranked by their weapon)
	bool slack_ok = true;
	int opened = 0;
	int weapon_mode = 0;
	for (int pass = 0; pass < 3 * 26; ++pass)
	{
		const int group = pass / 26;
		const bool mage = group > 0;
		const int level = 1 + 7 * (pass % 26);
		travel_input strict = sweep_input(data, config, "aresden", level, mage);
		if (mage)
		{
			const bot_character caster = sweep_caster(data, config.magic, level);
			if (!is_caster(data, caster, build_kind::mage)) continue;
			strict.me.max_hp = caster.max_hp;
			strict.me.hp = caster.max_hp;
			strict.by_spell = caster_fit(config.magic, data, caster, strict.me, cast_cycle_ms(config.magic, 1000), 1000, 0, true);
			if (group == 2) strict.by_spell = [](const npc_info&) { return std::optional<spell_fit>(spell_fit{{}, false}); };
		}
		const std::vector<spot_rank> narrow = rank_spots(config.travel, data, spots, strict);
		travel_input bold = strict;
		bold.danger_slack = 1.0;
		if (!narrow.empty() && narrow.front().by_weapon)
		{
			bold.by_spell = {};
			++weapon_mode;
		}
		const std::vector<spot_rank> wide = rank_spots(config.travel, data, spots, bold);
		slack_ok = slack_ok && narrow.size() == wide.size();   // the same scores below show the same mode
		for (std::size_t i = 0; slack_ok && i < narrow.size(); ++i)
		{
			if (narrow[i].eligible) slack_ok = wide[i].eligible && wide[i].score == narrow[i].score;
			else if (wide[i].eligible)
			{
				++opened;
				// HH-0783's map rule moves with the slip too
				slack_ok = (narrow[i].why_not == "too many of the monsters about it are too strong for it"
					|| narrow[i].why_not == why_not_map_out_hits || narrow[i].why_not == why_not_way_out_hits)
					&& map_admits_level(data.world(), spots[wide[i].index].map, level);
			}
		}
	}
	checks.expect(slack_ok && weapon_mode > 0, "intelligence spot slip: the wider ranking keeps every open spot and its score, and opens only "
		"spots the danger share or the map rule (HH-0783) closed, inside the level band; a caster keeps its mode, by spell or by its weapon (warrior and mage)", std::format("{} spot-levels opened, {} mage levels "
			"ranked by weapon", opened, weapon_mode));

	// With no health potion (HH-0737) the danger-share limit shrinks to no_potion_danger_factor of itself and a slip does not widen it: every
	// spot open without potions is open with them, with a danger share under the shrunken limit, and some spot closes for danger alone
	bool potion_ok = true;
	int shut_for_danger = 0;
	std::optional<hunting_spot> lone;
	int lone_level = 1;
	for (int level = 1; level < 180; level += 7)
	{
		const travel_input stocked = sweep_input(data, config, "aresden", level, false);
		travel_input bare = stocked;
		bare.health_potions = 0;
		bare.danger_slack = 1.0;
		const double limit = config.travel.max_danger_share * (config.travel.danger_caution_base - std::clamp(bare.me.caution, 0.0, 1.0))
			* config.travel.no_potion_danger_factor;
		const std::vector<spot_rank> with = rank_spots(config.travel, data, spots, stocked);
		const std::vector<spot_rank> without = rank_spots(config.travel, data, spots, bare);
		potion_ok = potion_ok && with.size() == without.size();
		// Where the tight limit leaves nothing open the bot falls back to the normal one (the check below), so the limit holds only otherwise
		const bool tight_open = std::any_of(without.begin(), without.end(), [limit](const spot_rank& rank) { return rank.eligible && rank.danger_share <= limit; });
		for (std::size_t i = 0; potion_ok && i < without.size(); ++i)
		{
			if (without[i].eligible) potion_ok = with[i].eligible && (!tight_open || without[i].danger_share <= limit);
			else if (with[i].eligible) ++shut_for_danger;
		}
		if (!lone && tight_open)
		{
			for (std::size_t i = 0; !lone && i < with.size(); ++i)
			{
				if (with[i].eligible && with[i].danger_share > 0.0)
				{
					lone = spots[i];
					lone_level = level;
				}
			}
		}
	}
	// Nowhere open under a tight limit: it falls back to the normal one, so a bot with no potion still has somewhere to hunt (d-193)
	travel_settings closed_tight = config.travel;
	closed_tight.no_potion_danger_factor = 0.0;
	std::vector<spot_rank> fallback;
	if (lone)
	{
		travel_input bare = sweep_input(data, config, "aresden", lone_level, false);
		bare.health_potions = 0;
		fallback = rank_spots(closed_tight, data, std::vector<hunting_spot>{*lone}, bare);
	}
	potion_ok = potion_ok && lone && fallback.size() == 1 && fallback[0].eligible && fallback[0].danger_share > 0.0;
	checks.expect(potion_ok && shut_for_danger > 0, "spots: with no health potion the danger limit shrinks, a slip does not widen it, and strong spots close",
		std::format("{} spot-levels closed for want of potions", shut_for_danger));

	// A new mage whose MP pays one cast: still a spot (by spell, or by its weapon when no kind is open by spell); and with every kind
	// closed by mana, rank_spots falls back to its weapon
	int first = 1;
	while (first < 180 && !is_caster(data, sweep_caster(data, config.magic, first), build_kind::mage)) ++first;
	bot_character novice = sweep_caster(data, config.magic, first);
	novice.max_mp = std::max(cheapest_attack_mana(config.magic, data, novice), 1);
	novice.mp = novice.max_mp;
	magic_settings strict = config.magic;
	strict.spot_mana_cover = 1.0;
	travel_input tiny = sweep_input(data, config, "aresden", first, true);
	tiny.by_spell = caster_fit(strict, data, novice, tiny.me, cast_cycle_ms(strict, 1000), 1000, 0, true);
	const auto tiny_ranks = rank_spots(config.travel, data, spots, tiny);
	travel_input closed = sweep_input(data, config, "aresden", first, true);
	closed.by_spell = [&closed](const npc_info&) { return std::optional<spell_fit>(spell_fit{closed.me, false}); };
	const auto closed_ranks = rank_spots(config.travel, data, spots, closed);
	const auto open = [](const std::vector<spot_rank>& ranks) { return std::any_of(ranks.begin(), ranks.end(), [](const spot_rank& r) { return r.eligible; }); };
	checks.expect(open(tiny_ranks) && open(closed_ranks),
		"caster sweep (HH-0687): a new mage whose MP pays one cast still has a spot; with every kind closed by mana its weapon ranks the spots",
		std::format("level {}, {} MP", first, novice.max_mp));
}

static void check_travel_learning(check_list& checks, const game_data& data, const bot_config& config, spot_catalogue& catalogue)
{
	// A warrior of level 30 to 45 whose spots measure a fifth of their prior (crowded, or slower kills than the model) moves on from
	// them, and reaches a d1 map or huntzone within a few sessions (HH-0669)
	constexpr int sessions = 30;
	const std::vector<hunting_spot>& spots = catalogue.spots();
	for (const int level : {30, 38, 45})
	{
		std::vector<spot_stats> learned;
		std::mt19937 random(5);
		std::string path;
		std::optional<int> reached_deep;
		for (int session = 1; session <= sessions; ++session)
		{
			travel_input input = sweep_input(data, config, "aresden", level, false);
			input.learned = &learned;
			const std::vector<spot_rank> ranks = rank_spots(config.travel, data, spots, input);
			const auto choice = pick_spot(ranks, 0.0, random);
			if (!choice) break;
			const hunting_spot& spot = spots[ranks[*choice].index];
			path += std::format(" {}:{} {:.0f}/h", session, spot.key(), ranks[*choice].estimate);
			if (session == sessions)
			{
				// Why the deep maps lost, for the report
				const spot_rank* best_deep = nullptr;
				for (const spot_rank& rank : ranks)
				{
					if (rank.eligible && on_deep_map(spots[rank.index]) && (!best_deep || rank.score > best_deep->score)) best_deep = &rank;
				}
				path += std::format(" | chosen score {:.0f}; best deep {}", ranks[*choice].score, best_deep ? std::format("{} score {:.0f} ({:.0f}/h, "
					"danger {:.0f}%, route {})", spots[best_deep->index].key(), best_deep->score, best_deep->estimate, best_deep->danger_share * 100.0,
					best_deep->route_cost) : std::string("none"));
			}
			if (on_deep_map(spot))
			{
				reached_deep = session;
				break;
			}
			learn_visit(config.travel, learned, spot, 3600.0, ranks[*choice].prior * 0.2, 0, 0, 0, false, 0);
		}
		checks.expect(reached_deep.has_value(), std::format("travel learning: a level-{} warrior's spots that measure a fifth of their prior "
			"give way to a d1 map or huntzone within {} sessions", level, sessions),
			std::format("{};{}", reached_deep ? std::format("session {}", *reached_deep) : std::string("never"), path));
	}
}

static void check_spot_choice(check_list& checks, const game_data& data, const bot_config& config, spot_catalogue& catalogue)
{
	const std::vector<hunting_spot>& spots = catalogue.spots();
	// A new character on default finds a spot clear of the danger zones; from a map with no route, nothing
	travel_input input = sweep_input(data, config, "aresden", 1, false);
	input.current_map = "default";
	std::mt19937 random(7);
	std::vector<spot_rank> ranks = rank_spots(config.travel, data, spots, input);
	const auto usual = pick_spot(ranks, 0.0, random);
	const hunting_spot* spot = usual ? &spots[ranks[*usual].index] : nullptr;
	const std::vector<danger_zone> zones = spot ? danger_zones(data, {spot->map}, 1, input.me.max_hp) : std::vector<danger_zone>{};
	const bool clear = spot && std::none_of(zones.begin(), zones.end(),
		[spot](const danger_zone& zone) { return zone.overlaps(spot->map, spot->x, spot->y, spot->width, spot->height); });
	checks.expect(clear, "spots: a level-1 bot on default finds a reachable spot clear of the danger zones", spot ? spot->key() : std::string("none"));
	// The arefarm slimes at 193,102 lie inside the stone golems' danger zone (185,80, grown by danger_margin) at level 1
	const auto near_golems = std::find_if(ranks.begin(), ranks.end(), [&spots](const spot_rank& rank)
	{
		const hunting_spot& candidate = spots[rank.index];
		return !candidate.random_cell && candidate.map == "arefarm" && candidate.x == 193 && candidate.y == 102;
	});
	checks.expect(near_golems != ranks.end() && !near_golems->eligible && near_golems->why_not == "next to monsters that would kill it fast",
		"spots: a spawn area overlapping a danger zone is not taken", near_golems != ranks.end() ? std::string(near_golems->why_not) : "no such spot");
	input.current_map = "nowhere";
	checks.expect(!pick_spot(rank_spots(config.travel, data, spots, input), 0.0, random), "spots: nothing chosen when no spot is reachable");
	if (!spot) return;

	// HH-0666 death memory: a fresh death at its usual spot keeps it away; 15 h of play later it is mostly forgiven
	input.current_map = "default";
	input.curiosity = 1.0;
	const std::vector<death_record> there{{spot->map, spot->x + spot->width / 2, spot->y + spot->height / 2, "npc.slime.name", 1, 0.0, spot->npc_config_id, 0}};
	input.deaths = &there;
	ranks = rank_spots(config.travel, data, spots, input);
	int returns = 0;
	for (std::uint32_t seed = 1; seed <= 40; ++seed)
	{
		std::mt19937 draw(seed);
		const auto chosen = pick_spot(ranks, input.curiosity, draw);
		if (!chosen || spots[ranks[*chosen].index].key() == spot->key()) ++returns;
	}
	const std::vector<double> factors = spot_death_factors(spots, there, 0.0, 0.5);
	const std::vector<double> faded = spot_death_factors(spots, there, travel_settings{}.death_memory_seconds * 5.0, 0.5);
	const std::size_t index = ranks[*usual].index;
	checks.expect(returns == 0, "death memory: after a death there, 40 draws never pick that spot", std::format("{}; factor {:.4f}", spot->key(),
		factors[index]));
	checks.expect(faded[index] > 0.6, "death memory: 15 h of play later the spot is mostly forgiven", std::format("factor {:.3f}", faded[index]));

	// A citizen hunts off the other town's maps (the server force-recalls it there); a traveller keeps them. The way to the other farm crosses
	// 2ndmiddle, which HH-0783's map rule closes to a level 10 bot: the side rule is judged with that rule off
	travel_settings side_rules = config.travel;
	side_rules.map_max_danger_share = 0.0;
	side_rules.map_refused_below_level = 0;   // with its helhound refusal (HH-0773)
	const auto open_on = [&](std::string_view town, std::string_view location, std::string_view map)
	{
		travel_input side = sweep_input(data, config, town, 10, false);
		side.location = std::string(location);
		const std::vector<spot_rank> judged = rank_spots(side_rules, data, spots, side);
		return std::any_of(judged.begin(), judged.end(), [&](const spot_rank& rank) { return rank.eligible && spots[rank.index].map == map; });
	};
	checks.expect(!open_on("aresden", "aresden", "elvfarm") && open_on("aresden", "aresden", "arefarm") && !open_on("elvine", "elvine", "arefarm")
		&& open_on("aresden", "NONE", "elvfarm"), "citizenship: a citizen hunts off the other town's farm; a traveller may use both");
}

static void check_spot_danger(check_list& checks, const game_data& data, const bot_config& config, spot_catalogue& catalogue)
{
	// HH-0669 live run: level 22-27 bots died on 2ndmiddle's skeleton spot (152,51) under "danger 0%", to skeletons, helhounds, a troll,
	// a zombie and a clay golem; its own spawns were the only kind counted. A fighter like theirs: HP 159 (measured, the escape line),
	// a weapon of 6 a swing (unverified)
	const std::vector<hunting_spot>& spots = catalogue.spots();
	const auto found = std::find_if(spots.begin(), spots.end(), [](const hunting_spot& spot)
	{
		return !spot.random_cell && spot.map == "2ndmiddle" && spot.x == 152 && spot.y == 51;
	});
	if (found == spots.end())
	{
		checks.expect(false, "spot danger: 2ndmiddle 152,51 is in the catalogue");
		return;
	}
	const auto roaming = std::count_if(found->mix.begin(), found->mix.end(), [](const mix_entry& entry) { return entry.roaming; });
	travel_input input = sweep_input(data, config, "aresden", 25, false);
	input.me.max_hp = 159;
	input.me.hp = 159;
	input.me.damage_per_swing = 6.0;
	input.me.swing_ms = 700;
	const std::size_t index = static_cast<std::size_t>(found - spots.begin());
	// The helhound refusal (HH-0773) shuts 2ndmiddle to this level-25 bot: the spot and bad-end rules are read with it off
	travel_settings travel = config.travel;
	travel.map_refused_below_level = 0;
	const std::vector<spot_rank> ranks = rank_spots(travel, data, spots, input);
	const spot_rank& rank = ranks[index];
	std::string kinds;
	for (const mix_entry& entry : found->mix)
	{
		const npc_info* npc = data.npc(entry.npc_config_id);
		kinds += std::format(" {}{}:{:.1f}{}", entry.roaming ? "~" : "", npc ? npc->name : "?", entry.weight,
			npc && too_strong(*npc, input.me, input.monster) ? "!" : "");
	}
	checks.expect(roaming > 0 && rank.danger_share > 0.0, "spot danger: 2ndmiddle's skeleton spot counts the random generator's monsters and "
		"the spawn areas about it, and some are too strong for a level-25 bot of 159 HP",
		std::format("danger {:.0f}%, {}{}; kinds (~ roaming, ! too strong):{}", rank.danger_share * 100.0, rank.eligible ? "open" : "closed: ",
			rank.eligible ? "" : std::string(rank.why_not), kinds));

	// A visit there that ended badly halves the score; a second takes it to a third
	if (!rank.eligible) return;
	spot_stats bad;
	bad.map = found->map;
	bad.cell_x = found->x;
	bad.cell_y = found->y;
	bad.visits = 1;
	bad.bad_ends = 1.0;
	std::vector<spot_stats> learned{bad};
	input.learned = &learned;
	const double once = rank_spots(travel, data, spots, input)[index].score;
	learned[0].bad_ends = 2.0;
	const double twice = rank_spots(travel, data, spots, input)[index].score;
	checks.expect(std::abs(once / rank.score - 0.5) < 1e-6 && std::abs(twice / rank.score - 1.0 / 3.0) < 1e-6,
		"spot danger: one visit that ended badly halves a spot's score, two take it to a third (bad_end_weight 1)",
		std::format("{:.0f} -> {:.0f} -> {:.0f}", rank.score, once, twice));
}

/// <summary>HH-0729: the prey gate judges a monster alike at the spot ranking and on arrival, a refused spot loses to a safe one, and deaths
/// weigh against a spot as the travel.death_* keys say.</summary>
static void check_spot_gate(check_list& checks, const game_data& data, const bot_config& config, spot_catalogue& catalogue)
{
	constexpr int scorpion = 9;   // giant_scorpion: best hit 15, 31-36 HP
	const npc_info* prey = data.npc(scorpion);
	if (!prey)
	{
		checks.expect(false, "spot gate: the giant scorpion is in the game data");
		return;
	}
	// A level-28 warrior of 175 HP (the measured bots: 15.9 HP taken a scorpion kill)
	travel_input base = sweep_input(data, config, "aresden", 28, false);
	base.me.max_hp = 175;
	base.me.hp = 175;
	base.me.max_hit_share = 0.0;   // no gate: the judgements below set theirs
	base.me.max_kill_risk = 0.0;
	const target_score open = score_target(*prey, nullptr, base.me, 1);
	const double cost = open.risk;   // of the HP it has now, which is full
	travel_settings strict = config.travel;
	strict.spot_max_hit_share = 0.0;
	strict.spot_max_kill_risk = cost * 0.9;
	strict.spot_gate_min_level = 10;
	fighter judged = base.me;
	apply_prey_gate(judged, strict);
	const target_score refused = score_target(*prey, nullptr, judged, 1);
	strict.spot_max_kill_risk = cost * 1.1;
	fighter lenient = base.me;
	apply_prey_gate(lenient, strict);
	travel_settings hits = config.travel;
	hits.spot_max_kill_risk = 0.0;
	hits.spot_max_hit_share = (prey->max_damage - 1) / 175.0;
	fighter hard = base.me;
	apply_prey_gate(hard, hits);
	fighter young = hard;
	young.level = 5;   // under spot_gate_min_level: the gate does not hold
	checks.expect(open.eligible && !refused.eligible && refused.why_not == "costs too much HP a kill" && score_target(*prey, nullptr, lenient, 1).eligible
		&& score_target(*prey, nullptr, hard, 1).why_not == "hits too hard" && score_target(*prey, nullptr, young, 1).eligible,
		"prey gate: a level-28 bot of 175 HP refuses a giant scorpion when a kill costs more than spot_max_kill_risk or its best hit is over "
		"spot_max_hit_share of its HP, takes it under the limits, and below spot_gate_min_level the gate does not hold",
		std::format("kill cost {:.3f} of 175 HP ({:.1f} HP) with the sweep weapon; defaults refuse over {:.2f} and a best hit over {:.2f}", cost,
			cost * 175.0, config.travel.spot_max_kill_risk, config.travel.spot_max_hit_share));

	// The travel judgement and the arrival's are one function: too_strong, check_prey and score_target agree on the same fighter, a caster
	// by its spells too
	const auto agree = [&](const fighter& me, const spell_fit_fn& by_spell)
	{
		fighter arrival = me;
		if (by_spell)
		{
			const auto fit = by_spell(*prey);
			if (fit) arrival = fit->me;
		}
		const bool travel = too_strong(*prey, me, {}, by_spell);
		const prey_check on_arrival = check_prey(*prey, nullptr, arrival, 1, 0);
		return travel == !on_arrival.score.eligible;
	};
	const spell_fit_fn caster = [&judged](const npc_info&)
	{
		fighter cast = judged;
		cast.damage_per_swing = judged.damage_per_swing * 1.5;
		cast.swing_ms = 1200;
		return std::optional<spell_fit>(spell_fit{cast, true});
	};
	checks.expect(agree(judged, {}) && agree(lenient, {}) && agree(hard, {}) && agree(judged, caster) && agree(lenient, caster) && agree(hard, caster)
		&& too_strong(*prey, judged, {}) && !too_strong(*prey, lenient, {}),
		"prey gate: the spot ranking's too_strong and the hunt's check_prey agree on a giant scorpion for the same fighter, by weapon or by spell");

	// A spot of scorpions loses to a safe spot on the same map when the gate refuses them, and is open when it does not
	travel_settings refusing = config.travel;
	refusing.spot_max_hit_share = 0.0;
	refusing.spot_max_kill_risk = cost * 0.9;
	refusing.spot_gate_min_level = 10;
	fighter applied;
	apply_prey_gate(applied, refusing);
	checks.expect(applied.max_hit_share == 0.0 && applied.max_kill_risk == refusing.spot_max_kill_risk && applied.gate_min_level == 10,
		"prey gate: apply_prey_gate copies the three limits onto a fighter");
	const std::vector<hunting_spot>& spots = catalogue.spots();
	std::optional<std::pair<hunting_spot, hunting_spot>> pair;
	for (const hunting_spot& scorpions : spots)
	{
		if (pair || scorpions.random_cell || scorpions.npc_config_id != scorpion) continue;
		const std::vector<hunting_spot> alone{scorpions};
		if (!rank_spots(config.travel, data, alone, base)[0].eligible) continue;
		for (const hunting_spot& safe : spots)
		{
			if (safe.map != scorpions.map || safe.random_cell || safe.npc_config_id == scorpion) continue;
			travel_input gated = base;
			apply_prey_gate(gated.me, refusing);
			const std::vector<hunting_spot> both{scorpions, safe};
			const std::vector<spot_rank> judged = rank_spots(config.travel, data, both, gated);
			if (!judged[0].eligible && judged[1].eligible)
			{
				pair = std::pair{scorpions, safe};
				break;
			}
		}
	}
	bool loses = false;
	bool open_ungated = false;
	std::string where = "no scorpion spot with a safe neighbour on its map";
	if (pair)
	{
		const std::vector<hunting_spot> both{pair->first, pair->second};
		const std::vector<spot_rank> without = rank_spots(config.travel, data, both, base);
		travel_input gated = base;
		apply_prey_gate(gated.me, refusing);
		const std::vector<spot_rank> with = rank_spots(config.travel, data, both, gated);
		std::mt19937 random(11);
		const auto pick = pick_spot(with, 0.0, random);
		loses = !with[0].eligible && with[1].eligible && pick && *pick == 1;
		open_ungated = without[0].eligible;
		where = std::format("{} {} vs {}: {}", pair->first.map, pair->first.key(), pair->second.key(), std::string(with[0].why_not));
	}
	checks.expect(loses && open_ungated, "prey gate: a scorpion spot the gate refuses is not chosen over a safe spot on its map, and is open with no gate", where);

	// Nowhere open under the gate (a gate twice as strict as the bot's own kill cost, only scorpions to hunt): the ranking falls back to the
	// old rules and opens it. The bot keeps its HP: a 40 HP bot is shut out by the danger cap, which the old rules keep
	if (pair)
	{
		const std::vector<hunting_spot> lone{pair->first};
		travel_input weak = base;
		const double weak_cost = score_target(*prey, nullptr, weak.me, 1).risk;
		travel_settings tight = config.travel;
		tight.spot_max_hit_share = 0.0;
		tight.spot_max_kill_risk = std::max(weak_cost * 0.5, 0.001);
		apply_prey_gate(weak.me, tight);
		const bool refused_here = !score_target(*prey, nullptr, weak.me, 1).eligible;
		const spot_rank only = rank_spots(config.travel, data, lone, weak)[0];   // a copy: a reference would dangle once the vector dies
		checks.expect(refused_here && only.eligible, "prey gate: a gated weak bot the gate leaves nowhere to hunt still gets a spot, by the old rules",
			std::format("scorpion refused: {}, spot {}: {}", refused_here, lone[0].key(), only.eligible ? std::string("open") : std::string(only.why_not)));
		// The hunt there does not gate its prey (else it refuses every target, leaves and picks the same spot again); a normal pick does
		travel_settings on = config.travel;
		on.spot_max_kill_risk = cost * 0.9;   // the 175 HP bot's own limit: the scorpion is refused with the gate and taken without it
		on.spot_max_hit_share = 0.0;
		fighter at_spot = base.me;
		at_spot.max_kill_risk = at_spot.max_hit_share = 0.0;
		hunt_task::set_prey_gate(at_spot, on, only.gate_dropped);
		fighter normal_visit = at_spot;
		hunt_task::set_prey_gate(normal_visit, on, false);
		checks.expect(only.gate_dropped && score_target(*prey, nullptr, at_spot, 1).eligible && !score_target(*prey, nullptr, normal_visit, 1).eligible
			&& !rank_spots(config.travel, data, std::vector<hunting_spot>{pair->second}, base)[0].gate_dropped,
			"prey gate: a hunt started from a last-resort pick does not gate its prey, and a normal pick's does");
	}

	// Deaths: N recent deaths at a spot lose it to a safe one; a killer's kind weighs on every spot of its map it roams to; old-level deaths weigh less
	const travel_settings& travel = config.travel;
	const death_weighting rules{28, travel.death_level_band, travel.death_old_level_share, travel.death_map_kind_share, travel.death_map_share};
	std::optional<std::pair<std::size_t, std::size_t>> two;
	travel_input plain = sweep_input(data, config, "aresden", 28, false);
	const std::vector<spot_rank> ranked = rank_spots(travel, data, spots, plain);
	for (std::size_t i = 0; !two && i < ranked.size(); ++i)
	{
		if (!ranked[i].eligible) continue;
		for (std::size_t j = 0; j < ranked.size(); ++j)
		{
			if (j != i && ranked[j].eligible && ranked[j].score > 0.0 && ranked[j].score < ranked[i].score * 3.0 && spots[j].map != spots[i].map)
			{
				two = std::pair{i, j};
				break;
			}
		}
	}
	bool deaths_lose = false;
	std::string deaths_detail = "no two comparable open spots";
	if (two)
	{
		const hunting_spot& usual = spots[two->first];
		const std::vector<death_record> recent(3, death_record{usual.map, usual.x + usual.width / 2, usual.y + usual.height / 2, "npc.x.name", 28, 0.0,
			usual.npc_config_id, 0});
		plain.deaths = &recent;
		const std::vector<spot_rank> after = rank_spots(travel, data, spots, plain);
		int picked_back = 0;
		for (std::uint32_t seed = 1; seed <= 40; ++seed)
		{
			std::mt19937 draw(seed);
			const auto chosen = pick_spot(after, 0.0, draw);
			if (chosen && *chosen == two->first) ++picked_back;
		}
		// The factor itself with HH-0773's killer rule off: on, the deaths' kind closes the spot's map outright (travel.map_killer_min_danger)
		travel_settings factor_only = travel;
		factor_only.map_killer_min_danger = 0.0;
		const std::vector<spot_rank> factor_ranks = rank_spots(factor_only, data, spots, plain);
		const spot_rank& factored = factor_ranks[two->first];
		int picked_by_factor = 0;
		for (std::uint32_t seed = 1; seed <= 40; ++seed)
		{
			std::mt19937 draw(seed);
			const auto chosen = pick_spot(factor_ranks, 0.0, draw);
			if (chosen && *chosen == two->first) ++picked_by_factor;
		}
		deaths_lose = picked_back == 0 && picked_by_factor == 0 && factored.death_factor < 0.02
			&& (after[two->first].eligible || after[two->first].why_not == why_not_map_out_hits);
		deaths_detail = std::format("{} with 3 deaths: factor {:.4f} and picked {} of 40 (killer rule off), {}, picked {} of 40", usual.key(),
			factored.death_factor, picked_by_factor, after[two->first].eligible ? "open" : after[two->first].why_not, picked_back);
	}
	checks.expect(deaths_lose, "death memory: a spot with 3 recent deaths is never chosen over a safe spot (its death factor, or the killer rule "
		"closing its map)", deaths_detail);

	// A kind that killed it on 2ndmiddle weighs on its spots there wherever the death was, and on no other map
	const hunting_spot* roamed = nullptr;
	int kind = -1;
	for (const hunting_spot& spot : spots)
	{
		if (roamed || spot.map != "2ndmiddle") continue;
		for (const mix_entry& entry : spot.mix)
		{
			if (entry.roaming) kind = entry.npc_config_id;
			if (entry.roaming) break;
		}
		if (kind >= 0) roamed = &spot;
	}
	if (roamed)
	{
		const std::vector<death_record> killed{{roamed->map, 0, 0, "npc.x.name", 28, 0.0, kind, 0}};
		const std::vector<hunting_spot> one{*roamed};
		const std::vector<double> with_kind = spot_death_factors(one, killed, 0.0, 0.5, rules);
		const death_weighting off{28, travel.death_level_band, travel.death_old_level_share, 0.0, 0.0};
		const std::vector<double> without_kind = spot_death_factors(one, killed, 0.0, 0.5, off);
		hunting_spot elsewhere = *roamed;
		elsewhere.map = "arefarm";
		const std::vector<double> other_map = spot_death_factors({elsewhere}, killed, 0.0, 0.5, rules);
		std::vector<death_record> weaker = killed;
		weaker[0].level = 28 - travel.death_level_band;
		const std::vector<double> old_level = spot_death_factors(one, weaker, 0.0, 0.5, rules);
		checks.expect(with_kind[0] < 0.2 && without_kind[0] == 1.0 && other_map[0] > with_kind[0] && old_level[0] > with_kind[0] && old_level[0] < 1.0,
			"death memory: a death by a kind about a spot weighs on it though the death was far away (death_map_kind_share, death_map_share), not on "
			"another map's spots, and a death as a bot death_level_band levels weaker counts death_old_level_share of itself",
			std::format("{} kind {}: factor {:.3f} (keys off {:.3f}, other map {:.3f}, weaker bot {:.3f})", roamed->key(), kind, with_kind[0],
				without_kind[0], other_map[0], old_level[0]));
	}
	else checks.expect(false, "death memory: a spot on 2ndmiddle has a roaming kind");
}

static void check_william(check_list& checks, const game_data& data)
{
	// teleport_destinations rows 3 and 4: William to dglv2 for 3000 gold, levels 20-250; dglv2 itself admits level 40 and up
	const travel_settings travel;
	const auto trip = william_route(travel, data, "aresden", 45, 100000, "aresden", "dglv2");
	const auto elvine = william_route(travel, data, "elvine", 45, 100000, "elvine", "dglv2");
	checks.expect(trip && trip->dest_map == "dglv2" && elvine && elvine->dest_map == "dglv2", "william: a level-45 citizen of either town takes William to dglv2",
		trip ? std::format("{} from {}, {} gold, saves {}", trip->dest_map, trip->hall, trip->cost, trip->saving) : std::string("none"));
	// HH-0708: what the faction learned of the teleport (the pool's legs from "william:<hall>") prices it; an empty pool changes nothing
	const shared_settings pooled;
	shared_pool empty("aresden", pooled);
	shared_pool slow("aresden", pooled);
	for (int i = 0; i < 10; ++i) slow.add_leg("william:cityhall_1", "dglv2", pooled.max_leg_seconds);
	const auto with_empty = william_route(travel, data, "aresden", 45, 100000, "aresden", "dglv2", &empty);
	const auto with_slow = william_route(travel, data, "aresden", 45, 100000, "aresden", "dglv2", &slow);
	checks.expect(trip && with_empty && with_empty->saving == trip->saving && (!with_slow || with_slow->saving < trip->saving),
		"william: an empty pool prices the trip as before, and ten 30 minute teleports in the pool lower its saving (or refuse it)",
		std::format("static saves {}, empty pool {}, slow pool {}", trip ? trip->saving : -1, with_empty ? with_empty->saving : -1,
		with_slow ? std::to_string(with_slow->saving) : std::string("refused")));
	travel_settings off;
	off.william = false;
	checks.expect(!william_route(travel, data, "aresden", 30, 100000, "aresden", "dglv2") && !william_route(travel, data, "aresden", 45, 1000, "aresden", "dglv2")
		&& !william_route(travel, data, "NONE", 45, 100000, "aresden", "dglv2") && !william_route(off, data, "aresden", 45, 100000, "aresden", "dglv2"),
		"william: no trip below the destination's level band, without the gold, for a traveller, or with travel.william off");
}

static void check_depth_limits(check_list& checks)
{
	// deep_free_doors 1, 4 potions to fight back out, 2 more a door without a recall, walk 75 s a door inside 80% of the timeout
	const travel_settings travel;
	travel_input input;
	input.logout_timeout_seconds = 600;
	input.food = 1;
	input.hunger = 80;
	input.can_recall = false;
	input.health_potions = 3;
	const bool free_ok = too_deep(travel, 1, input).empty();
	const bool few = !too_deep(travel, 2, input).empty();
	input.health_potions = 6;
	const bool enough = too_deep(travel, 2, input).empty();
	input.can_recall = true;
	input.health_potions = 3;
	// 2ndmiddle (depth 2) in the live run: escapes there with a recall scroll and no potions; the scroll is no help mid-fight
	const bool recall_needs_potions = !too_deep(travel, 2, input).empty();
	input.health_potions = 4;
	const bool recall_ok = too_deep(travel, 2, input).empty();
	input.can_recall = false;
	input.health_potions = 100;
	const bool far_walk = !too_deep(travel, 7, input).empty();
	input.can_recall = true;
	const bool far_recall_ok = too_deep(travel, 7, input).empty();
	input.food = 0;
	input.hunger = 30;
	const bool hungry = !too_deep(travel, 3, input).empty();
	checks.expect(free_ok && few && enough && recall_needs_potions && recall_ok && far_walk && far_recall_ok && hungry,
		"travel depth: free within 1 door; past it 4 potions to fight back out, recall or not, and 2 more a door without one; no walk home "
		"longer than the logout allows; no deep trip hungry without food");
	const bool stay_shallow = drained(travel, 1, 0, false, 0, 0).empty();
	const bool no_potions = !drained(travel, 2, 1, false, 1, 80).empty();
	const bool recall_leaves = !drained(travel, 2, 1, true, 1, 80).empty();
	const bool supplied_stays = drained(travel, 2, 2, true, 1, 80).empty();
	const bool starving = !drained(travel, 3, 5, true, 0, 25).empty();
	const bool fed = drained(travel, 3, 5, true, 1, 10).empty();
	checks.expect(stay_shallow && no_potions && recall_leaves && supplied_stays && starving && fed,
		"travel drain: a deep hunt leaves under 2 potions, recall or not, or hungry without food; a shallow one never");
}

static void check_spot_learning(check_list& checks)
{
	const travel_settings travel;   // prior weight 900 s, learn window 14400 s
	hunting_spot spot;
	spot.map = "huntzone1";
	spot.x = 100;
	spot.y = 100;
	spot.width = 50;
	spot.height = 50;
	std::vector<spot_stats> learned;
	const double before = blended_exp_per_hour(travel, 1000.0, learned_at(learned, spot));
	learn_visit(travel, learned, spot, 1800.0, 3000.0, 10, 0, 1, false, 0);
	const spot_stats* entry = learned_at(learned, spot);
	const double after = blended_exp_per_hour(travel, 1000.0, entry);
	checks.expect(std::abs(before - 1000.0) < 0.5 && entry && entry->visits == 1 && std::abs(after - 4333.3) < 1.0,
		"travel learning: the prior alone before a visit; a 6000/h half hour pulls 1000/h to (250 + 3000) / 2700 s = 4333/h",
		std::format("{:.1f} then {:.1f}", before, after));
	learn_visit(travel, learned, spot, 20000.0, -500.0, 0, 1, 0, true, 0);
	entry = learned_at(learned, spot);
	const bool faded = entry && learned.size() == 1 && entry->visits == 2 && std::abs(entry->seconds - 14400.0) < 0.01
		&& std::abs(entry->exp - 3000.0 * 14400.0 / 21800.0) < 0.01 && entry->deaths > 0.0
		&& std::abs(entry->bad_ends - 14400.0 / 21800.0) < 0.001;
	checks.expect(faded, "travel learning: a loss counts as no exp, and past the 4 h window the record fades to it (bad ends too)",
		entry ? std::format("{:.0f} s, {:.0f} exp, {} visits, {:.3f} bad ends", entry->seconds, entry->exp, entry->visits, entry->bad_ends)
			: std::string("none"));

	// A death on the way out (live run: an escape dropped the visit, the bot died crossing the map): a fled visit counted its bad
	// end, so the death adds a death only; after a normal close it adds a bad end too; a spot never visited is not charged
	std::vector<spot_stats> record;
	learn_visit(travel, record, spot, 150.0, 5000.0, 14, 0, 8, true, 0);
	const bool fled_charged = charge_death(record, spot, true) && std::abs(record[0].deaths - 1.0) < 1e-9 && std::abs(record[0].bad_ends - 1.0) < 1e-9;
	const bool normal_charged = charge_death(record, spot, false) && std::abs(record[0].deaths - 2.0) < 1e-9 && std::abs(record[0].bad_ends - 2.0) < 1e-9;
	hunting_spot elsewhere = spot;
	elsewhere.x = 1;
	checks.expect(fled_charged && normal_charged && !charge_death(record, elsewhere, false),
		"travel learning: a death after a visit closed is charged to that spot (a bad end only if the close was not one already)",
		record.empty() ? std::string("none") : std::format("{:.0f} deaths, {:.0f} bad ends", record[0].deaths, record[0].bad_ends));
	// Only a death on the spot's own map, soon after: a trip from it to another spot that dies on the way is the trip's
	const bool same_map_soon = died_leaving(travel, spot, spot.map, 60);
	const bool other_map = !died_leaving(travel, spot, "huntzone2", 60);
	const bool too_late = !died_leaving(travel, spot, spot.map, travel.bad_end_seconds + 1);
	checks.expect(same_map_soon && other_map && too_late,
		"travel learning: a death is charged to the last spot only on its map and within bad_end_seconds; a death on the way elsewhere is not");
	const double bonus_new = exploration_bonus(travel, 1.0, 10, 0);
	const double bonus_old = exploration_bonus(travel, 1.0, 10, 9);
	checks.expect(bonus_new > bonus_old && exploration_bonus(travel, 0.0, 10, 0) == 0.0,
		"travel curiosity: an unvisited spot gets the larger bonus; a bot without curiosity none", std::format("{:.3f} vs {:.3f}", bonus_new, bonus_old));
	// HH-0730: a death after a close that counted the flight share charges the rest of a bad end
	std::vector<spot_stats> graded;
	learn_visit(travel, graded, spot, 600.0, 100.0, 5, 0, 0, travel.bad_end_flight_share, 0);
	checks.expect(charge_death(graded, spot, travel.bad_end_flight_share) && std::abs(graded[0].bad_ends - 1.0) < 1e-9 && std::abs(graded[0].deaths - 1.0) < 1e-9,
		"bad end: a death after a close that counted the flight share charges the rest (1 - counted), so the spot totals one bad end",
		graded.empty() ? std::string("none") : std::format("{:.2f} bad ends", graded[0].bad_ends));
	// HH-0730: arriving at 40% HP and fleeing with no further loss is not costly; losing half the max HP from arrival is
	checks.expect(hp_lost_since(40, 40, 100) == 0.0 && hp_lost_since(40, 55, 100) == 0.0
		&& bad_end_amount(travel, false, true, hp_lost_since(40, 40, 100), 1) == 0.0
		&& bad_end_amount(travel, false, true, hp_lost_since(90, 40, 100), 1) == travel.bad_end_flight_share,
		"bad end: HP lost is measured from arrival (a hurt arrival with a flight and no loss is not bad; 50 of 100 lost is)");
	// HH-0730: a visit ends badly by a death, a costly flight or several break-offs, not by any flight
	checks.expect(bad_end_amount(travel, false, true, 0.1, 1) == 0.0 && bad_end_amount(travel, false, true, 0.0, 0) == 0.0,
		"bad end: one cheap flight (10% of max HP lost, one break-off) is no bad end");
	checks.expect(bad_end_amount(travel, false, true, 0.6, 1) == travel.bad_end_flight_share && travel.bad_end_flight_share > 0.0
		&& travel.bad_end_flight_share < 1.0 && bad_end_amount(travel, false, false, 0.9, 1) == 0.0,
		"bad end: a flight that cost half the max HP counts the flight share; HP lost with no flight or ring is no bad end");
	checks.expect(bad_end_amount(travel, true, false, 0.0, 0) == 1.0 && bad_end_amount(travel, true, true, 0.9, 5) == 1.0,
		"bad end: a death counts whole, once, however many flights went with it");
	checks.expect(bad_end_amount(travel, false, false, 0.0, travel.bad_end_pack_breaks) == travel.bad_end_flight_share
		&& bad_end_amount(travel, false, true, 0.0, travel.bad_end_pack_breaks - 1) == 0.0,
		"bad end: bad_end_pack_breaks break-offs in one visit count the flight share, one fewer none");
}

static void check_travel_config(check_list& checks, const std::filesystem::path& config_dir)
{
	// d-167: the travel keys are range-checked; a bots.json without them loads the defaults
	const std::filesystem::path dir = config_dir / "brain-check-config";
	std::error_code ec;
	std::filesystem::create_directories(dir, ec);
	const auto load = [&dir](std::string_view text)
	{
		{
			std::ofstream out(dir / "bots.json", std::ios::binary | std::ios::trunc);
			out << text << '\n';
		}
		return load_or_create_config(dir);
	};
	const auto missing = load("{\"errands\": {\"health_base\": 6}}");
	const auto tuned = load("{\"travel\": {\"cell_tiles\": 40, \"avoid_maps\": [\"Abaddon\"], \"william\": false, \"deep_free_doors\": 3}}");
	const auto small_cell = load("{\"travel\": {\"cell_tiles\": 5}}");
	const auto bad_share = load("{\"travel\": {\"max_danger_share\": 1.5}}");
	const auto crossed = load("{\"travel\": {\"min_search_seconds\": 50, \"max_search_seconds\": 10}}");
	const auto new_keys = load("{\"travel\": {\"spot_reach_tiles\": 20, \"deep_fight_potions\": 6, \"bad_end_weight\": 2.5, \"bad_end_seconds\": 60}}");
	const auto bad_reach = load("{\"travel\": {\"spot_reach_tiles\": 101}}");
	const auto bad_weight = load("{\"travel\": {\"bad_end_weight\": -1}}");
	const auto bad_end_keys = load("{\"travel\": {\"bad_end_hp_share\": 0.7, \"bad_end_pack_breaks\": 5, \"bad_end_flight_share\": 0.25}}");
	const bool bad_end_ok = bad_end_keys && bad_end_keys->travel.bad_end_hp_share == 0.7 && bad_end_keys->travel.bad_end_pack_breaks == 5
		&& bad_end_keys->travel.bad_end_flight_share == 0.25 && !load("{\"travel\": {\"bad_end_pack_breaks\": 0}}")
		&& !load("{\"travel\": {\"bad_end_hp_share\": 1.5}}") && !load("{\"travel\": {\"bad_end_flight_share\": -0.1}}");
	checks.expect(bad_end_ok, "travel config: the bad-end keys (hp share, pack breaks, flight share) are read and range-checked (HH-0730)");
	const travel_settings defaults;
	const bool new_ok = new_keys && new_keys->travel.spot_reach_tiles == 20 && new_keys->travel.deep_fight_potions == 6
		&& new_keys->travel.bad_end_weight == 2.5 && new_keys->travel.bad_end_seconds == 60 && !bad_reach && !bad_weight;
	const bool missing_ok = missing && missing->travel.cell_tiles == defaults.cell_tiles && missing->travel.avoid_maps == defaults.avoid_maps
		&& missing->travel.william == defaults.william && missing->travel.prior_weight_seconds == defaults.prior_weight_seconds;
	const bool tuned_ok = tuned && tuned->travel.cell_tiles == 40 && tuned->travel.avoid_maps == std::vector<std::string>{"abaddon"} && !tuned->travel.william
		&& tuned->travel.deep_free_doors == 3 && tuned->travel.door_penalty == defaults.door_penalty;
	checks.expect(missing_ok && tuned_ok && new_ok && !small_cell && !bad_share && !crossed,
		"travel config: missing keys keep their defaults, tuned keys are read (avoid_maps lowercased, the reach, fight potions and bad-end keys); "
		"a cell under 20 tiles, a danger share past 1, a reach past 100, a negative bad-end weight or a search minimum above its maximum fail the load");

	// HH-0710 (d-167): the route costs, the death memory, the survival lines and the item reaction times were constants; a bots.json
	// without them loads the old values, tuned ones are read, a value outside its range or a minimum above its maximum fails the load
	const travel_settings keyed_travel = missing ? missing->travel : defaults;
	const escape_settings keyed_escape = missing ? missing->escape : escape_settings{};
	const bool travel_defaults = keyed_travel.door_cost == 1 && keyed_travel.monster_map_cost == 10 && keyed_travel.death_memory_seconds == 3.0 * 3600.0
		&& keyed_travel.death_reach_tiles == 10 && keyed_travel.killer_kind_share == 0.5 && keyed_travel.min_death_weight == 0.02
		&& keyed_travel.max_deaths_kept == 40 && keyed_travel.max_route_failures == 3 && keyed_travel.route_retry_ms == 2000 &&keyed_travel.danger_factor_base == 20.0 && keyed_travel.danger_factor_per_caution == 20.0;
	const bool escape_defaults = keyed_escape.potion_hp_base == 0.40 && keyed_escape.potion_hp_per_caution == 0.20 && keyed_escape.flee_hp_base == 0.25
		&& keyed_escape.flee_hp_per_caution == 0.10 && keyed_escape.rest_below_hp_base == 0.55 && keyed_escape.rest_below_hp_per_caution == 0.25
		&& keyed_escape.rest_until_hp_base == 0.85 && keyed_escape.rest_until_hp_per_caution == 0.10 && keyed_escape.logout_hp_base == 0.60
		&& keyed_escape.logout_hp_per_caution == 0.20 && keyed_escape.mana_share == 0.30 && keyed_escape.stamina_share == 0.15
		&& keyed_escape.eat_hunger_base == 25 && keyed_escape.eat_hunger_per_caution == 15 && keyed_escape.fight_wound_threat_multiple == 2.5
		&& keyed_escape.scratch_potion_share == 0.5 && keyed_escape.quick_reaction_min_ms == 150 && keyed_escape.quick_reaction_max_ms == 450
		&& keyed_escape.calm_reaction_min_ms == 300 && keyed_escape.calm_reaction_max_ms == 1200 && keyed_escape.pause_scale_min == 0.5
		&& keyed_escape.pause_scale_max == 3.0 && keyed_escape.after_use_min_ms == 150 && keyed_escape.after_use_max_ms == 500
		&& keyed_escape.use_answer_timeout_ms == 3000 && keyed_escape.refusal_backoff_min_s == 10 && keyed_escape.refusal_backoff_max_s == 30
		&& keyed_escape.escape_cooldown_ms == 20000 && keyed_escape.escape_min_rest_ms == 10000;
	const auto keyed = load("{\"travel\": {\"door_cost\": 2, \"monster_map_cost\": 25, \"death_memory_seconds\": 7200, \"death_reach_tiles\": 6, "
		"\"killer_kind_share\": 0.25, \"min_death_weight\": 0.05, \"max_deaths_kept\": 12, \"max_route_failures\": 5, \"route_retry_ms\": 500,\"danger_factor_base\": 10, \"danger_factor_per_caution\": 5}, "
		"\"escape\": {\"potion_hp_base\": 0.3, \"eat_hunger_base\": 30, \"quick_reaction_min_ms\": 100, \"quick_reaction_max_ms\": 200, "
		"\"escape_cooldown_ms\": 5000, \"refusal_backoff_min_s\": 5}}");
	const bool keyed_ok = keyed && keyed->travel.door_cost == 2 && keyed->travel.monster_map_cost == 25 && keyed->travel.death_memory_seconds == 7200.0
		&& keyed->travel.death_reach_tiles == 6 && keyed->travel.killer_kind_share == 0.25 && keyed->travel.min_death_weight == 0.05
		&& keyed->travel.max_deaths_kept == 12 && keyed->travel.max_route_failures == 5 && keyed->travel.route_retry_ms == 500 &&keyed->travel.danger_factor_base == 10.0 && keyed->travel.danger_factor_per_caution == 5.0
		&& keyed->escape.potion_hp_base == 0.3 && keyed->escape.eat_hunger_base == 30 && keyed->escape.quick_reaction_max_ms == 200
		&& keyed->escape.escape_cooldown_ms == 5000 && keyed->escape.refusal_backoff_min_s == 5 && keyed->escape.flee_hp_base == 0.25;
	const bool keyed_ranges = !load("{\"travel\": {\"door_cost\": -1}}") && !load("{\"travel\": {\"death_memory_seconds\": 10}}")
		&& !load("{\"travel\": {\"max_deaths_kept\": 0}}") && !load("{\"travel\": {\"max_route_failures\": 0}}")
		&& !load("{\"escape\": {\"quick_reaction_min_ms\": 9999}}") &&!load("{\"escape\": {\"potion_hp_base\": 1.5}}")
		&& !load("{\"escape\": {\"quick_reaction_min_ms\": 500}}") && !load("{\"escape\": {\"refusal_backoff_min_s\": 40}}")
		&& !load("{\"escape\": {\"pause_scale_min\": 4, \"pause_scale_max\": 2}}");
	const death_weighting plain_weighting;
	const death_weighting keyed_weighting = death_weighting_for(travel_settings{}, 0);
	const bool weighting_matches = plain_weighting.memory_seconds == keyed_weighting.memory_seconds && plain_weighting.reach == keyed_weighting.reach
		&& plain_weighting.kind_share == keyed_weighting.kind_share && plain_weighting.danger_base == keyed_weighting.danger_base
		&& plain_weighting.danger_per_caution == keyed_weighting.danger_per_caution && plain_weighting.min_weight == keyed_weighting.min_weight
		&& plain_weighting.max_kept == keyed_weighting.max_kept;
	checks.expect(travel_defaults && escape_defaults && keyed_ok && keyed_ranges && weighting_matches,
		"config keys (HH-0710): the route costs, death memory, danger factor, survival lines and reaction times load the old values when missing, tuned ones are read, "
		"a value outside its range or a minimum above its maximum fails the load, and death_weighting's own defaults are travel_settings'");
	std::filesystem::remove(dir / "bots.json", ec);
	std::filesystem::remove(dir, ec);
}

static void check_intelligence_curve(check_list& checks, const bot_config& config)
{
	// HH-0688: one curve; a bot at 1 never errs nor draws, at 0 and 0.5 it errs at the curve's rate over many seeded decisions
	const intelligence_settings& curve = config.brain.intelligence;
	constexpr int trials = 20000;
	bool rates_ok = true;
	std::string rates;
	for (const double intelligence : {0.0, 0.5, 1.0})
	{
		const wits wit{intelligence, curve};
		std::mt19937 random(static_cast<std::mt19937::result_type>(intelligence * 1000.0) + 7u);
		const std::mt19937 before = random;
		int slips = 0;
		for (int i = 0; i < trials; ++i) slips += wit.slips(random) ? 1 : 0;
		const double expected = mistake_chance(curve, intelligence);
		const double measured = static_cast<double>(slips) / trials;
		const double tolerance = 4.0 * std::sqrt(std::max(expected * (1.0 - expected), 1e-12) / trials);   // four standard errors
		const bool ok = intelligence < 1.0 ? std::abs(measured - expected) <= tolerance : slips == 0 && random == before;
		rates_ok = rates_ok && ok;
		rates += std::format("{}{:.1f}: {:.4f} (curve {:.4f})", rates.empty() ? "" : ", ", intelligence, measured, expected);
	}
	checks.expect(rates_ok, "intelligence: 1.0 makes no deliberate mistake and draws nothing; 0.0 and 0.5 slip at the curve's rate (4 standard errors)",
		rates);
	const bool shape = mistake_chance(curve, 1.0) == 0.0 && mistake_chance(curve, 0.0) == curve.peak_mistake_chance
		&& mistake_chance(curve, 0.3) > mistake_chance(curve, 0.6) && mistake_chance(curve, -1.0) == mistake_chance(curve, 0.0)
		&& wits{}.chance() == 0.0;
	checks.expect(shape, "intelligence: the curve is the peak at 0, falls as intelligence rises, 0 at 1; a default wits never errs");

	std::vector<double> scores{5.0, -1.0, 3.0, 9.0};
	const bool runner_ok = runner_up(scores, 3) == std::size_t{0} && runner_up(scores, 0) == std::size_t{3}
		&& !runner_up(std::vector<double>{-1.0, 4.0, -1.0}, 1) && !runner_up(std::vector<double>{}, 0);
	checks.expect(runner_ok, "intelligence: the runner-up is the best other candidate, never a non-candidate (target and spot slips)");

	// The size (HH-0688 follow-up): 0 at 1, 1 at 0, growing as intelligence falls; grow is exactly mild at 1
	const bool size_ok = mistake_size(curve, 1.0) == 0.0 && mistake_size(curve, 0.0) == 1.0 && mistake_size(curve, 0.3) > mistake_size(curve, 0.6)
		&& mistake_size(curve, 0.6) > mistake_size(curve, 0.9) && mistake_size(curve, 2.0) == 0.0 && wits{}.grow(0.5, 2.0) == 0.5
		&& wits{0.0, curve}.grow(0.5, 2.0) == 2.0 && wits{0.5, curve}.grow(0.5, 2.0) > 0.5 && wits{0.5, curve}.grow(0.5, 2.0) < 2.0;
	checks.expect(size_ok, "intelligence size: 0 at 1, 1 at 0, larger as intelligence falls; a measure is exactly the mild one at 1, the "
		"gross one at 0", std::format("size at 0.3 {:.2f}, 0.6 {:.2f}, 0.9 {:.3f}", mistake_size(curve, 0.3), mistake_size(curve, 0.6),
			mistake_size(curve, 0.9)));

	// At 1 (size 0) count and worse_pick are the old mistake and draw nothing; the depth and the count grow as intelligence falls, and
	// every pick is a real other candidate
	const std::vector<double> ranked{9.0, 8.0, 7.0, -1.0, 6.0, 5.0, 4.0, 3.0, 2.0, 1.0};
	std::mt19937 size_random(41);
	const std::mt19937 size_before = size_random;
	const wits sharp_wits{};
	const bool sharp_same = sharp_wits.count(size_random, 10) == 1 && sharp_wits.worse_pick(ranked, 0, size_random) == runner_up(ranked, 0)
		&& size_random == size_before;
	const auto depth_and_count = [&](double intelligence)
	{
		const wits wit{intelligence, curve};
		double depth = 0.0;
		double count = 0.0;
		bool valid = true;
		for (int i = 0; i < 4000; ++i)
		{
			const auto pick = wit.worse_pick(ranked, 0, size_random);
			valid = valid && pick && *pick != 0 && *pick < ranked.size() && ranked[*pick] >= 0.0;
			depth += pick ? ranked[0] - ranked[*pick] : 0.0;
			const int n = wit.count(size_random, 6);
			valid = valid && n >= 1 && n <= 6;
			count += n;
		}
		return std::tuple{depth / 4000.0, count / 4000.0, valid};
	};
	const auto [depth_9, count_9, valid_9] = depth_and_count(0.9);
	const auto [depth_5, count_5, valid_5] = depth_and_count(0.5);
	const auto [depth_0, count_0, valid_0] = depth_and_count(0.0);
	const bool none_other = !wits{0.0, curve}.worse_pick(std::vector<double>{3.0, -1.0}, 0, size_random)
		&& wits{0.0, curve}.worse_pick(std::vector<double>{3.0, 1.0}, 0, size_random) == std::size_t{1};
	checks.expect(sharp_same && valid_9 && valid_5 && valid_0 && depth_9 < depth_5 && depth_5 < depth_0 && count_9 <= count_5 && count_5 < count_0
		&& none_other, "intelligence size: at 1.0 a slip is the runner-up and one thing, drawing nothing; lower, a slip picks deeper in the "
		"ranking and gets more things wrong; every pick is another real candidate", std::format("mean depth (score lost) 0.9 {:.2f}, 0.5 {:.2f}, "
			"0.0 {:.2f}; mean count of 6: {:.2f}, {:.2f}, {:.2f}", depth_9, depth_5, depth_0, count_9, count_5, count_0));

	// The held potion's line: the potion line at 1, the flee line at 0, never below the flee line
	const survival_thresholds limits = survival_thresholds_for(0.5);
	const bool hold_ok = potion_hold_hp(limits, 200, wits{}) == static_cast<int>(200 * limits.potion_hp)
		&& potion_hold_hp(limits, 200, wits{0.0, curve}) == static_cast<int>(200 * limits.flee_hp)
		&& potion_hold_hp(limits, 200, wits{0.5, curve}) < potion_hold_hp(limits, 200, wits{})
		&& potion_hold_hp(limits, 200, wits{0.5, curve}) >= potion_hold_hp(limits, 200, wits{0.0, curve});
	// The gate: a slipped bot (late to 5000, held to 60 HP) waits at 100 HP with a threat of 30, drinks at once at 25 HP under the same
	// threat once its unslipped reaction (1000) passed, never before it; an unslipped bot keeps its one reaction time
	const use_timing slipped{5000, 1000, 60};
	const use_timing plain{1000, 1000, 0};
	const bool gate_ok = !use_due(item_use::health, 2000, slipped, 100, 30) && use_due(item_use::health, 2000, slipped, 25, 30)
		&& !use_due(item_use::health, 500, slipped, 25, 30) && !use_due(item_use::health, 5500, slipped, 80, 30)
		&& use_due(item_use::health, 5500, slipped, 50, 30) && !use_due(item_use::mana, 2000, slipped, 25, 30)
		&& !use_due(item_use::health, 500, plain, 25, 30) && use_due(item_use::health, 1000, plain, 150, 0);
	checks.expect(gate_ok, "intelligence late potion gate: a lethal threat next to it brings a slipped health potion back to its unslipped "
		"reaction time and drops the hold; otherwise the lateness and the hold stand; an unslipped bot keeps its reaction time");
	checks.expect(hold_ok, "intelligence late potion: the held line falls from the potion line (1.0) towards the flee line (0.0), never below it",
		std::format("at 200 HP: {}, {}, {}", potion_hold_hp(limits, 200, wits{}), potion_hold_hp(limits, 200, wits{0.5, curve}),
			potion_hold_hp(limits, 200, wits{0.0, curve})));

	bool dealt_ok = true;
	for (int account = 1; account <= 60; ++account)
	{
		const double intelligence = personality::from_seed(account, config.brain).intelligence;
		dealt_ok = dealt_ok && intelligence >= config.brain.personality.intelligence.min && intelligence <= config.brain.personality.intelligence.max;
	}
	checks.expect(dealt_ok, "intelligence: every dealt intelligence falls in brain.personality.intelligence");
}

static void check_intelligence_mistakes(check_list& checks, const game_data& data, const bot_config& config, map_cache& maps)
{
	// Every mistake path still makes a decision the server takes (HH-0688)
	std::mt19937 random(11);
	bool stats_ok = true;
	int moved_count = 0;
	for (const build_kind build : {build_kind::warrior, build_kind::mage})
	{
		const stat_plan plan = make_stat_plan(build, 1, config.brain.seed, personality{});
		for (int trial = 0; trial < 50; ++trial)
		{
			const stat_block stats{10, 10, 10, 10, 10, 10};
			const stat_block added = allocate_points(plan, stats, 9, 10, 200);
			const stat_block moved = misplace_point(plan, stats, added, 200, random);
			int gained = -1;
			for (int i = 0; i < stat_block::count; ++i)
			{
				if (moved.value(i) > added.value(i)) gained = i;
			}
			stats_ok = stats_ok && request_valid(stats, moved, 9, 200) && moved.total() == added.total() && gained >= 0
				&& plan.weights.value(gained) > 0;
			moved_count += moved != added ? 1 : 0;
		}
	}
	// A stat at cap takes no misplaced point
	const stat_plan warrior = make_stat_plan(build_kind::warrior, 1, config.brain.seed, personality{});
	const stat_block capped{20, 20, 19, 10, 10, 20};
	const stat_block one_dex{0, 0, 1, 0, 0, 0};
	const bool cap_ok = misplace_point(warrior, capped, one_dex, 20, random) == one_dex;
	checks.expect(stats_ok && cap_ok && moved_count == 100, "intelligence stat slip: one point moves to another stat the plan weights, the total "
		"and every cap kept (a valid request); unchanged when no planned stat can take it");

	// A new player's slip moves up to the whole batch: still a valid request inside the plan; at 1.0 (count 1) the old single point
	bool many_ok = true;
	int most_moved = 0;
	const wits newbie_stats{0.0, config.brain.intelligence};
	for (const build_kind build : {build_kind::warrior, build_kind::mage})
	{
		const stat_plan plan = make_stat_plan(build, 1, config.brain.seed, personality{});
		for (int trial = 0; trial < 100; ++trial)
		{
			const stat_block stats{10, 10, 10, 10, 10, 10};
			const stat_block added = allocate_points(plan, stats, 9, 10, 200);
			const stat_block moved = misplace_points(plan, stats, added, 200, newbie_stats.count(random, added.total()), random);
			int shifted = 0;
			for (int i = 0; i < stat_block::count; ++i)
			{
				shifted += std::max(moved.value(i) - added.value(i), 0);
				many_ok = many_ok && (moved.value(i) == 0 || plan.weights.value(i) > 0);
			}
			most_moved = std::max(most_moved, shifted);
			many_ok = many_ok && request_valid(stats, moved, 9, 200) && moved.total() == added.total();
		}
	}
	std::mt19937 one_random(3);
	std::mt19937 one_random_copy(3);
	const stat_plan mage_plan = make_stat_plan(build_kind::mage, 1, config.brain.seed, personality{});
	const stat_block base{10, 10, 10, 10, 10, 10};
	const stat_block mage_added = allocate_points(mage_plan, base, 9, 10, 200);
	many_ok = many_ok && misplace_points(mage_plan, base, mage_added, 200, wits{}.count(one_random, 9), one_random)
		== misplace_point(mage_plan, base, mage_added, 200, one_random_copy);
	checks.expect(many_ok && most_moved >= 3, "intelligence stat slip size: a new player misplaces up to the whole batch, every request valid "
		"and inside the plan; at 1.0 the single point as before", std::format("up to {} of 9 points moved", most_moved));

	std::vector<purchase> plan{{1, 3, 10, item_use::health}, {2, 2, 5, item_use::food}, {3, 2, 10, item_use::mana}, {4, 1, 10, item_use::health}};
	const intelligence_settings curve = config.brain.intelligence;
	const wits bright{0.95, curve};
	const wits newbie{0.0, curve};
	bool restock_ok = true;
	for (int trial = 0; trial < 50; ++trial)
	{
		std::vector<purchase> copy = plan;
		const auto forgotten = forget_supplies(copy, bright, random);
		const bool food_left = std::any_of(copy.begin(), copy.end(), [](const purchase& line) { return line.use == item_use::food; });
		const bool health_left = std::count_if(copy.begin(), copy.end(), [](const purchase& line) { return line.use == item_use::health; }) == 2;
		const bool kind_gone = forgotten.size() == 1
			&& std::none_of(copy.begin(), copy.end(), [&](const purchase& line) { return line.use == forgotten.front(); });
		restock_ok = restock_ok && forgotten.size() == 1 && forgotten.front() == item_use::mana && food_left && health_left && kind_gone;
	}
	std::vector<purchase> needs_only{{2, 2, 5, item_use::food}, {1, 3, 10, item_use::health}};
	restock_ok = restock_ok && forget_supplies(needs_only, newbie, random).empty() && needs_only.size() == 2;
	// A new player forgets several kinds at times, never food nor health; and buys fewer health potions, never none
	const std::vector<purchase> wide{{1, 6, 10, item_use::health}, {2, 2, 5, item_use::food}, {3, 2, 10, item_use::mana},
		{5, 1, 10, item_use::cure}, {6, 1, 10, item_use::recall}, {7, 1, 10, item_use::health}};
	std::size_t most_forgotten = 0;
	for (int trial = 0; trial < 200; ++trial)
	{
		std::vector<purchase> copy = wide;
		most_forgotten = std::max(most_forgotten, forget_supplies(copy, newbie, random).size());
		const int fewer = short_health(copy, newbie.grow(0.0, 0.5));
		const auto health_lines = std::count_if(copy.begin(), copy.end(), [](const purchase& line) { return line.use == item_use::health && line.quantity >= 1; });
		const bool food_left = std::any_of(copy.begin(), copy.end(), [](const purchase& line) { return line.use == item_use::food && line.quantity == 2; });
		restock_ok = restock_ok && fewer == 3 && health_lines == 2 && food_left;
	}
	std::vector<purchase> untouched_plan = wide;
	restock_ok = restock_ok && short_health(untouched_plan, wits{}.grow(0.0, 0.5)) == 0 && most_forgotten >= 2;
	checks.expect(restock_ok, "intelligence restock slip: one whole supply kind forgotten for a bright bot, up to all for a new player, never "
		"food nor health potions; a new player buys half the health potions, never none of a line; a plan of only needs is kept",
		std::format("a new player forgot up to {} kinds", most_forgotten));

	// The target slip: never past a candidate worth nothing, and while anything attacks the bot only another attacker
	const std::vector<double> values{4.0, 3.0, 0.0, 2.0};
	const auto calm = runner_up(slip_target_scores(values, {false, false, false, false}), 0);
	const auto attacked = runner_up(slip_target_scores(values, {true, false, false, true}), 0);
	const auto lone_attacker = runner_up(slip_target_scores(values, {true, false, false, false}), 0);
	const auto worthless = runner_up(slip_target_scores({4.0, 0.0, -1.0}, {false, false, false}), 0);
	checks.expect(calm == std::size_t{1} && attacked == std::size_t{3} && !lone_attacker && !worthless,
		"intelligence target slip: the next-best monster; under attack only another attacker (none: no slip); never one valued 0 or less");

	if (const npc_info* prey = weakest_prey(data))
	{
		bot_character caster = mage(60, 60, config.magic.learn_order);
		caster.stats.mag = 60;
		const auto best = choose_attack_spell(config.magic, data, caster, *prey, true);
		const auto weaker = best ? weaker_attack_spell(config.magic, data, caster, *prey, *best) : std::nullopt;
		const magic_info* spell = weaker ? data.magic(weaker->magic_id) : nullptr;
		const bool weaker_ok = spell && weaker->magic_id != best->magic_id && area_reach(*spell) == 0 && weaker->mana <= caster.mp
			&& (weaker->casts > best->casts || (weaker->casts == best->casts && weaker->mana >= best->mana));
		const bot_character single = mage(20, 24, {0});
		const auto only = choose_attack_spell(config.magic, data, single, *prey, true);
		const bool none_ok = only && !weaker_attack_spell(config.magic, data, single, *prey, *only);
		checks.expect(weaker_ok && none_ok, "intelligence spell slip: a weaker known spell it can pay for, never an area spell; none when it knows one",
			std::format("on {}: {} ({} casts) instead of {} ({} casts)", prey->name, weaker ? weaker->magic_id : -1, weaker ? weaker->casts : 0,
				best ? best->magic_id : -1, best ? best->casts : 0));
	}

	// The detour: on a real town map, every waypoint is walkable and on the way's region, so the walk always goes on to the goal
	const map_grid* grid = maps.get("aresden");
	checks.expect(grid != nullptr, "intelligence detour: the aresden map loads");
	if (!grid) return;
	std::optional<tile_pos> from;
	std::optional<tile_pos> goal;
	const tile_pos middle{grid->size_x() / 2, grid->size_y() / 2};
	for (int r = 0; r < grid->size_x() && !from; ++r)
	{
		for (int dx = -r; dx <= r && !from; ++dx)
		{
			if (grid->walkable(middle.x + dx, middle.y - r)) from = tile_pos{middle.x + dx, middle.y - r};
		}
	}
	for (int y = 0; from && y < grid->size_y() && !goal; ++y)
	{
		for (int x = 0; x < grid->size_x() && !goal; ++x)
		{
			if (std::max(std::abs(x - from->x), std::abs(y - from->y)) >= 40 && grid->walkable(x, y) && grid->statically_reachable(*from, {x, y}))
			{
				goal = tile_pos{x, y};
			}
		}
	}
	checks.expect(from && goal, "intelligence detour: a start and a goal 40 tiles apart on aresden");
	if (!from || !goal) return;
	int found = 0;
	bool detour_ok = true;
	const detour_shape shape{static_cast<double>(config.wander.detour_min_degrees), static_cast<double>(config.wander.detour_max_degrees),
		config.wander.detour_left_chance, config.wander.detour_tries};
	// An avoided half-plane stands in for a hunt's danger zones: no waypoint may land in it
	const tile_filter avoid = [from](int x, int) { return x > from->x + 3; };
	for (int trial = 0; trial < 200; ++trial)
	{
		const int length = std::max(config.wander.leg_min_tiles, 1) + trial % std::max(config.wander.leg_max_tiles - config.wander.leg_min_tiles + 1, 1);
		const auto via = detour_waypoint(*grid, *from, *goal, length, shape, avoid, random);
		if (!via) continue;
		++found;
		detour_ok = detour_ok && grid->walkable(via->x, via->y) && !grid->teleport_tile(via->x, via->y) && !avoid(via->x, via->y)
			&& grid->statically_reachable(*from, *via) && grid->statically_reachable(*via, *goal)
			&& std::max(std::abs(via->x - from->x), std::abs(via->y - from->y)) <= length + 1;
	}
	checks.expect(detour_ok && found > 0, "intelligence detour: each waypoint is walkable, a wander leg off the way, in the region of the goal, "
		"never a teleport tile nor an avoided one",
		std::format("{} of 200 draws found one from ({},{}) to ({},{})", found, from->x, from->y, goal->x, goal->y));
}

static void check_intelligence_config(check_list& checks, const std::filesystem::path& config_dir)
{
	// d-167: the intelligence keys are range-checked; a bots.json without them loads the defaults
	const std::filesystem::path dir = config_dir / "brain-check-config";
	std::error_code ec;
	std::filesystem::create_directories(dir, ec);
	const auto load = [&dir](std::string_view text)
	{
		{
			std::ofstream out(dir / "bots.json", std::ios::binary | std::ios::trunc);
			out << text << '\n';
		}
		return load_or_create_config(dir);
	};
	const auto missing = load("{\"brain\": {\"seed\": 3}}");
	const auto tuned = load("{\"brain\": {\"personality\": {\"intelligence\": [0.0, 1.0]}, \"intelligence\": {\"peak_mistake_chance\": 0.5, "
		"\"curve_exponent\": 1.5, \"size_exponent\": 2.5}}}");
	const auto bad_peak = load("{\"brain\": {\"intelligence\": {\"peak_mistake_chance\": 1.5}}}");
	const auto bad_exponent = load("{\"brain\": {\"intelligence\": {\"curve_exponent\": 0}}}");
	const auto bad_size = load("{\"brain\": {\"intelligence\": {\"size_exponent\": 11}}}");
	const auto bad_range = load("{\"brain\": {\"personality\": {\"intelligence\": [0.5, 1.2]}}}");
	const auto wander_tuned = load("{\"wander\": {\"detour_min_degrees\": 30, \"detour_max_degrees\": 90, \"detour_left_chance\": 0.25, "
		"\"detour_tries\": 4}}");
	const auto wander_crossed = load("{\"wander\": {\"detour_min_degrees\": 100, \"detour_max_degrees\": 90}}");
	const auto wander_bad = load("{\"wander\": {\"detour_tries\": 0}}");
	const wander_settings wander_defaults;
	const bool wander_ok = wander_tuned && wander_tuned->wander.detour_min_degrees == 30 && wander_tuned->wander.detour_max_degrees == 90
		&& wander_tuned->wander.detour_left_chance == 0.25 && wander_tuned->wander.detour_tries == 4 && !wander_crossed && !wander_bad
		&& missing && missing->wander.detour_tries == wander_defaults.detour_tries && missing->wander.detour_min_degrees == wander_defaults.detour_min_degrees;
	checks.expect(wander_ok, "wander detour config: the wrong turn's shape keys are read with defaults; a minimum angle above the maximum or "
		"0 tries fail the load");
	const brain_settings defaults;
	const bool missing_ok = missing && missing->brain.intelligence.peak_mistake_chance == defaults.intelligence.peak_mistake_chance
		&& missing->brain.intelligence.curve_exponent == defaults.intelligence.curve_exponent
		&& missing->brain.intelligence.size_exponent == defaults.intelligence.size_exponent
		&& missing->brain.personality.intelligence.min == defaults.personality.intelligence.min
		&& missing->brain.personality.intelligence.max == defaults.personality.intelligence.max;
	const bool tuned_ok = tuned && tuned->brain.intelligence.peak_mistake_chance == 0.5 && tuned->brain.intelligence.curve_exponent == 1.5
		&& tuned->brain.intelligence.size_exponent == 2.5
		&& tuned->brain.personality.intelligence.min == 0.0 && tuned->brain.personality.intelligence.max == 1.0;
	checks.expect(missing_ok && tuned_ok && !bad_peak && !bad_exponent && !bad_size && !bad_range,
		"intelligence config: missing keys keep their defaults, tuned keys are read; a peak past 1, an exponent under 0.1, a size exponent past "
		"10 or an intelligence range outside 0..1 fail the load");
	std::filesystem::remove(dir / "bots.json", ec);
	std::filesystem::remove(dir, ec);
}

static void check_pack(check_list& checks)
{
	// HH-0686: counting the pack, the edge of a group first, stepping back, breaking off; on made-up states with the default settings
	const pack_settings rules;
	constexpr bot_time now = 100000;
	const tile_pos self{50, 50};

	// Closing in: two steps towards the bot in a row, the last just now, from 1..6 tiles; one step, an old run, a step away or a
	// monster a player fights is not
	seen_entity walker;
	walker.tile = {56, 50};
	world_view::note_step(walker, {57, 50}, {56, 50}, self, now - 900);
	world_view::note_step(walker, {56, 50}, {55, 50}, self, now - 300);
	walker.tile = {55, 50};
	seen_entity one_step;
	one_step.tile = {54, 50};
	world_view::note_step(one_step, {55, 50}, {54, 50}, self, now - 300);
	seen_entity turned = walker;
	world_view::note_step(turned, {55, 50}, {56, 51}, self, now - 100);
	turned.tile = {56, 51};
	seen_entity fought = walker;
	fought.player_last_ms = now - 1000;
	checks.expect(walker.closing_steps == 2 && closing_in(walker, self, now, rules) && !closing_in(walker, self, now + rules.closing_memory_ms, rules)
		&& !closing_in(one_step, self, now, rules) && turned.closing_steps == 0 && !closing_in(turned, self, now, rules)
		&& !closing_in(fought, self, now, rules), "pack: a monster closes in after 2 steps towards the bot in a row, the last recent; not after one "
		"step, a step away, a stale run, or while a player fights it");

	// The count: attackers and walked-up monsters next to it, closers farther off; idle monsters are not counted
	const std::vector<pack_npc> ring{
		{1, {51, 50}, 20, true, false},    // hits it
		{2, {49, 51}, 20, false, true},    // walked up to it
		{3, {50, 49}, 20, false, false},   // stands by, idle
		{4, {54, 50}, 15, false, true},    // closing
		{5, {58, 58}, 15, false, false},   // far and idle
	};
	const threat_count threat = count_threat(ring, self);
	checks.expect(threat.adjacent == 2 && threat.closing == 1 && threat.adjacent_damage == 40 && threat.damage() == 55 && threat.engaged() == 3,
		"pack: the count takes attackers and walked-up monsters next to it, and closers; idle ones are not counted",
		std::format("{} adjacent ({} damage), {} closing, centre ({},{})", threat.adjacent, threat.adjacent_damage, threat.closing, threat.centre.x,
			threat.centre.y));

	// The edge of a group first: a lone monster keeps its value, one with neighbours loses some; a pull that brings a strong pack is
	// passed over, the same pull of weak monsters is not, nor the lone monster
	std::vector<pack_npc> field{
		{10, {60, 50}, 20, false, false},   // lone, at the edge
		{11, {40, 50}, 20, false, false},   // inside a ring of eight
	};
	for (int dy = -1; dy <= 1; ++dy)
	{
		for (int dx = -1; dx <= 1; ++dx)
		{
			if (dx != 0 || dy != 0) field.push_back({static_cast<std::uint16_t>(20 + field.size()), {40 + dx, 50 + dy}, 20, false, false});
		}
	}
	const threat_count calm = count_threat(field, self);
	const pack_neighbours lone = neighbours_of(field, field[0], rules);
	const pack_neighbours inner = neighbours_of(field, field[1], rules);
	std::vector<pack_npc> weak_field = field;
	for (pack_npc& npc : weak_field) npc.max_damage = 2;
	const pack_neighbours weak_inner = neighbours_of(weak_field, weak_field[1], rules);
	const bool edge_ok = lone.count == 0 && inner.count == 8 && edge_factor(lone.count, rules) == 1.0
		&& edge_factor(inner.count, rules) < edge_factor(1, rules) && 0.5 * edge_factor(lone.count, rules) > 1.0 * edge_factor(inner.count, rules);
	const bool pull_ok = pulls_pack(calm, field[1], inner, 200, rules, 0.5) && !pulls_pack(calm, field[0], lone, 200, rules, 0.5)
		&& !pulls_pack(calm, weak_field[1], weak_inner, 200, rules, 0.5);
	checks.expect(edge_ok && pull_ok, "pack: a target at the edge of a group beats a better one inside it; a pull that brings a strong pack is "
		"passed over, not a lone monster nor a group of weak ones", std::format("neighbours: lone {}, inner {}; edge factor inner {:.2f}", lone.count,
			inner.count, edge_factor(inner.count, rules)));

	// A dense 7 x 7 spawn (every pull would bring a pack, idle neighbours at half weight) still yields a target, at its corner; next to a
	// lone monster the spawn is passed over for it. Idle neighbours count half: three of them round a target are no pack
	const auto choose = [&](const std::vector<pack_npc>& monsters)
	{
		std::vector<double> values(monsters.size(), 1.0);
		std::vector<int> counts;
		std::vector<bool> pulled;
		for (const pack_npc& npc : monsters)
		{
			const pack_neighbours around = neighbours_of(monsters, npc, rules);
			counts.push_back(around.count);
			pulled.push_back(pulls_pack(calm, npc, around, 200, rules, 0.5));
		}
		const std::vector<double> chosen = pack_values(values, counts, pulled, std::vector<bool>(monsters.size(), false), rules);
		const auto best = std::max_element(chosen.begin(), chosen.end());
		return std::pair{best != chosen.end() && *best >= 0.0 ? std::optional<std::size_t>(best - chosen.begin()) : std::nullopt, chosen};
	};
	std::vector<pack_npc> spawn;
	for (int y = 0; y < 7; ++y)
	{
		for (int x = 0; x < 7; ++x) spawn.push_back({static_cast<std::uint16_t>(100 + spawn.size()), {30 + x, 60 + y}, 20, false, false});
	}
	const auto [dense_pick, dense_values] = choose(spawn);
	const bool corner = dense_pick && (spawn[*dense_pick].tile.x == 30 || spawn[*dense_pick].tile.x == 36)
		&& (spawn[*dense_pick].tile.y == 60 || spawn[*dense_pick].tile.y == 66);
	std::vector<pack_npc> spawn_and_lone = spawn;
	spawn_and_lone.push_back({200, {60, 40}, 20, false, false});
	const auto [lone_pick, lone_values] = choose(spawn_and_lone);
	const pack_neighbours three{3, 60};
	const bool dense_ok = corner && lone_pick == spawn_and_lone.size() - 1 && lone_values[0] < 0.0
		&& !pulls_pack(calm, field[0], three, 200, rules, 0.5);
	checks.expect(dense_ok, "pack: a dense 7x7 spawn at caution 0.5 still yields a target (a corner); beside a lone monster the spawn is passed "
		"over; three idle neighbours at half weight are no pack", dense_pick ? std::format("pick ({},{})", spawn[*dense_pick].tile.x,
			spawn[*dense_pick].tile.y) : "no pick");

	// Back-off with N attackers: a bold bot (caution 0.2, limit 2.6) lets 2 stand and backs off from 3; a careful one (0.8, limit 1.4)
	// backs off from 2; never from weak monsters
	const auto attackers = [](int count, int damage)
	{
		threat_count crowd;
		crowd.adjacent = count;
		crowd.adjacent_damage = count * damage;
		return crowd;
	};
	const bool back_ok = !should_back_off(attackers(2, 20), 200, rules, 0.2) && should_back_off(attackers(3, 20), 200, rules, 0.2)
		&& should_back_off(attackers(2, 20), 200, rules, 0.8) && !should_back_off(attackers(1, 40), 200, rules, 1.0)
		&& !should_back_off(attackers(4, 2), 200, rules, 0.5);
	// The tile: in open ground with a wall at x 54, away from the pack on its left, it takes a tile by the wall, out of the pack's reach
	const auto open = [](tile_pos tile) { return tile.x < 54; };
	const std::vector<tile_pos> crowd{{49, 50}, {49, 51}, {50, 49}};
	const auto tile = back_off_tile(self, crowd, rules.back_off_min_tiles, rules.back_off_max_tiles, open, open);
	const auto again = back_off_tile(self, crowd, rules.back_off_min_tiles, rules.back_off_max_tiles, open, open);
	const auto chebyshev = [](tile_pos a, tile_pos b) { return std::max(std::abs(a.x - b.x), std::abs(a.y - b.y)); };
	int nearest = 99;
	for (const tile_pos monster : crowd) nearest = tile ? std::min(nearest, chebyshev(monster, *tile)) : nearest;
	const bool tile_ok = tile && again == tile && open_sides(*tile, open) < 8 && nearest >= 2 && chebyshev(self, *tile) >= rules.back_off_min_tiles
		&& chebyshev(self, *tile) <= rules.back_off_max_tiles && !back_off_tile(self, crowd, 2, 4, [](tile_pos) { return false; }, open);
	checks.expect(back_ok && tile_ok, "pack: back-off past the caution's limit of attackers (bold 3, careful 2), never from weak ones; to a tile "
		"by a wall, out of the pack's reach, the same tile every time; none when nothing is usable",
		tile ? std::format("({},{}) with {} open sides, {} from the pack", tile->x, tile->y, open_sides(*tile, open), nearest) : "no tile");

	// The break-off: at the caution's limit (bold 5, careful 4) of engaged monsters whose hits are a real share of its HP; a missed closer
	// (a slip) holds it back one more
	const auto engaged = [](int adjacent, int closing, int damage)
	{
		threat_count pack;
		pack.adjacent = adjacent;
		pack.closing = closing;
		pack.adjacent_damage = adjacent * damage;
		pack.closing_damage = closing * damage;
		return pack;
	};
	const bool disengage_ok = !should_disengage(engaged(2, 2, 15), 200, rules, 0.2) && should_disengage(engaged(2, 3, 15), 200, rules, 0.2)
		&& should_disengage(engaged(2, 2, 15), 200, rules, 0.8) && !should_disengage(engaged(2, 2, 15), 200, rules, 0.8, 1)
		&& !should_disengage(engaged(3, 3, 2), 200, rules, 1.0);
	checks.expect(disengage_ok, "pack: break-off at the caution's limit of engaged monsters (bold 5, careful 4) when their hits matter; a missed "
		"closer holds it back one; never for a pack of weak ones", std::format("limits: caution 0.2 {:.1f}, 0.8 {:.1f}", disengage_limit(rules, 0.2),
			disengage_limit(rules, 0.8)));

	// Intelligence 1.0 draws nothing for the pack decisions (and makes no mistake); a slow bot misses a closer now and then, never with
	// none closing
	std::mt19937 random(23);
	const std::mt19937 before = random;
	const intelligence_settings curve;
	const wits sharp{1.0, curve};
	int sharp_missed = 0;
	for (int i = 0; i < 1000; ++i) sharp_missed += missed_closers(sharp, random, engaged(2, 3, 15)) + (sharp.slips(random) ? 1 : 0);
	const bool clean = sharp_missed == 0 && random == before;
	const wits slow{0.0, curve};
	int slow_missed = 0;
	for (int i = 0; i < 1000; ++i) slow_missed += missed_closers(slow, random, engaged(2, 3, 15));
	std::mt19937 idle_random(5);
	const std::mt19937 idle_before = idle_random;
	const bool none_closing = missed_closers(slow, idle_random, engaged(4, 0, 15)) == 0 && idle_random == idle_before;
	// The target slip goes by the values before the pack's discount: its runner-up is the pack monster the choice passed over
	const std::vector<double> chosen_values{-1.0, 3.0};   // 0: passed over for its pack, 1: the lone monster taken
	const std::vector<double> raw_values{6.0, 3.0};
	const bool slip_ok = runner_up(slip_target_scores(raw_values, {false, false}), 1) == std::size_t{0}
		&& !runner_up(slip_target_scores(chosen_values, {false, false}), 1);
	checks.expect(clean && slow_missed > 0 && none_closing && slip_ok, "pack intelligence: at 1.0 no slip and nothing drawn; at 0.0 a closer is "
		"missed at times, never with none closing; a target slip may pull the monster passed over for its pack",
		std::format("{} of 1000 missed at 0.0", slow_missed));
}

static void check_box_in(check_list& checks)
{
	// HH-0697 (live run: a bot ringed by attack dummies in elvbrk22 stood 28 s through two flights of 0 steps and died): on made-up states
	const pack_settings rules;
	const tile_pos self{80, 76};
	const auto ringed = [](int adjacent, int closing)
	{
		threat_count threat;
		threat.adjacent = adjacent;
		threat.closing = closing;
		return threat;
	};
	// The walk-out: 2 free sides or fewer with 3 attackers next to it or more, closers or not (the live run's states after each kill:
	// 7 next to it and 0 closing, 6 and 1, and 3 next to it with 15 closing); not in open ground, not with 2 attackers, and never with
	// none free (that is boxed in: the break-out's business)
	const bool logged_ok = box_in_risk(1, ringed(7, 0), rules) && box_in_risk(2, ringed(6, 1), rules) && box_in_risk(2, ringed(3, 15), rules);
	const bool risk_ok = !box_in_risk(3, ringed(5, 9), rules) && !box_in_risk(2, ringed(2, 9), rules) && !box_in_risk(0, ringed(8, 9), rules)
		&& !box_in_risk(8, ringed(0, 0), rules);
	pack_settings strict = rules;
	strict.box_in_free_sides = 0;
	checks.expect(logged_ok && risk_ok && !box_in_risk(1, ringed(7, 9), strict), "box-in: it walks out at 2 free sides or fewer with 3 attackers "
		"next to it or more (the live run's 7+0, 6+1 and 3+15 states); never in open ground, with 2 attackers, or once the ring is closed; "
		"box_in_free_sides 0 acts only on a closed ring");

	// The break-out target: of the eight round it, the one with the least HP left (its tile frees first), a tie to the weaker hitter;
	// never one two tiles away however weak
	std::vector<pack_npc> ring;
	for (int dy = -1; dy <= 1; ++dy)
	{
		for (int dx = -1; dx <= 1; ++dx)
		{
			if (dx == 0 && dy == 0) continue;
			ring.push_back({static_cast<std::uint16_t>(ring.size() + 1), {self.x + dx, self.y + dy}, 3, true, false, 55});
		}
	}
	ring[5].hp_left = 12;                                       // half dead already
	ring.push_back({50, {self.x + 2, self.y}, 3, false, true, 1});   // two tiles off: closing, nearly dead
	const std::vector<double> scores = break_out_scores(ring, self);
	const auto pick = break_out_target(scores);
	std::vector<pack_npc> tied = ring;
	tied[5].hp_left = 55;
	tied[2].max_damage = 1;   // the weaker hitter of an even ring
	const auto tie_pick = break_out_target(break_out_scores(tied, self));
	const auto none = break_out_target(break_out_scores({{60, {self.x + 3, self.y}, 3, true, false, 5}}, self));
	checks.expect(pick == std::size_t{5} && scores[8] < 0.0 && tie_pick == std::size_t{2} && !none, "box-in: the break-out takes the attacker next "
		"to it with the least HP left, a tie to the weaker hitter; nothing two tiles off; none when nothing is next to it",
		pick ? std::format("pick {} ({} HP left)", ring[*pick].id, ring[*pick].hp_left) : "no pick");

	// Review item 1: only a flight that took a step counts towards leaving the spot; one with none waits for its retry
	checks.expect(flight_walked(1) && flight_walked(9) && !flight_walked(0), "box-in: a flight counts towards leaving the spot only when it took a "
		"step; one that took none counts nothing and waits leg_retry_ms");
	checks.expect(box_in_flight_counts(true, 0) && box_in_flight_counts(true, 3) && box_in_flight_counts(false, 1) && !box_in_flight_counts(false, 0),
		"box-in: a ring episode's first walk out counts towards leaving the spot even with 0 steps; later ones only when they took a step");

	// Review item 2: a guard or boss next to it is no pack monster (pack_in_view takes prey only), so a ring of them alone gives no
	// break-out target and the escape keeps its old path (recall, defence, escape_limit_ms)
	const std::vector<pack_npc> no_prey;
	const std::vector<pack_npc> far_prey{{70, {self.x + 2, self.y + 2}, 3, true, true, 5}};
	checks.expect(!break_out_target(break_out_scores(no_prey, self)) && !break_out_target(break_out_scores(far_prey, self)),
		"box-in: with no monster next to it (a guard or boss is no prey) there is no break-out; the escape takes the old path");

	// Review item 5: a target that took no damage in max_dry_swings swings is passed over for the next weakest; under the limit the best
	// stands; with no other next to it, the same one
	constexpr int dry_limit = hunt_task::max_dry_swings;
	const auto stays = break_out_after_dry(scores, 5, dry_limit - 1, dry_limit);
	const auto moves = break_out_after_dry(scores, 5, dry_limit, dry_limit);
	const std::vector<double> lone{-1.0, 0.02};
	const auto alone = break_out_after_dry(lone, 1, dry_limit + 18, dry_limit);
	checks.expect(stays == std::size_t{5} && moves && *moves != 5 && scores[*moves] >= 0.0 && alone == std::size_t{1}, "box-in: the break-out "
		"leaves a target with no damage in max_dry_swings swings for the next weakest next to it; under the limit the weakest stands; alone, "
		"the same one", moves ? std::format("after {} dry swings: {}", dry_limit, ring[*moves].id) : "none");

	// Review item 3: a box-in charges the last spot only near it (spot_reach_tiles of its rectangle)
	hunting_spot room;
	room.x = 57;
	room.y = 32;
	room.width = 53;
	room.height = 78;
	checks.expect(tiles_from_spot(room, {80, 76}) == 0 && tiles_from_spot(room, {40, 32}) == 17 && tiles_from_spot(room, {120, 120}) == 11,
		"box-in: the distance to a spot is 0 inside its rectangle and the larger axis gap outside it");

	// Intelligence (d-182): at 1.0 the break-out never slips and draws nothing; at 0.0 a slip takes another attacker next to it, never
	// the one two tiles off
	const intelligence_settings curve;
	std::mt19937 random(31);
	const std::mt19937 before = random;
	const wits sharp{1.0, curve};
	int sharp_slips = 0;
	for (int i = 0; i < 1000; ++i) sharp_slips += sharp.slips(random) ? 1 : 0;
	checks.expect(sharp_slips == 0 && random == before, "box-in intelligence: at 1.0 no slip and nothing drawn");
	const wits slow{0.0, curve};
	int slow_slips = 0;
	bool slips_adjacent = true;
	for (int i = 0; i < 1000; ++i)
	{
		if (!slow.slips(random)) continue;
		const auto other = slow.worse_pick(scores, *pick, random);
		if (!other) continue;
		++slow_slips;
		slips_adjacent = slips_adjacent && *other != std::size_t{8} && *other != *pick;
	}
	checks.expect(slow_slips > 0 && slips_adjacent, "box-in intelligence: at 0.0 a slip now and then swings at another attacker next to it, never "
		"at one two tiles off", std::format("{} slips of 1000 at 0.0", slow_slips));

	// Spot memory: a box-in after a visit closed well charges that spot one bad end and nothing else; a spot never visited is not charged
	travel_settings travel;
	hunting_spot spot;
	spot.map = "elvbrk22";
	spot.x = 57;
	spot.y = 32;
	std::vector<spot_stats> record;
	learn_visit(travel, record, spot, 1044.0, 15988.0, 162, 0, 0, false, 0);
	hunting_spot elsewhere = spot;
	elsewhere.map = "elvbrk21";
	const bool charged = charge_bad_end(record, spot, 1.0) && std::abs(record[0].bad_ends - 1.0) < 1e-9 && record[0].deaths == 0.0
		&& record[0].visits == 1 && !charge_bad_end(record, elsewhere, 1.0);
	checks.expect(charged, "box-in: a ring after a good visit charges its spot one bad end (no death, no visit); a spot never visited is not "
		"charged", record.empty() ? std::string("none") : std::format("{:.0f} bad ends, {:.0f} deaths", record[0].bad_ends, record[0].deaths));
}

static void check_detours(check_list& checks, const game_data& data, const bot_config& config)
{
	// HH-0700 (live run: a level 41 warrior on its way to elvfarm's giant scorpions picked slimes and cats behind a fence near (77,213)
	// every 2 s for 8.6 min, lost each out of sight, 0 kills)
	const hunt_settings rules;
	const npc_info* slime = data.npc(0);
	const npc_info* cat = data.npc(2);
	const npc_info* scorpion = data.npc(9);
	if (!slime || !cat || !scorpion)
	{
		checks.expect(false, "detour: slime (0), cat (2) and giant scorpion (9) are in world.db");
		return;
	}
	// Its bastard sword (2d8, swing speed 6) with a level 41 warrior's strength bonus, from weak to strong
	double worst_share = 0.0;
	bool floor_ok = true;
	bool scorpion_ok = true;
	for (const double damage : {9.0, 12.0, 16.0, 20.0})
	{
		for (const int swing_ms : {800, 1000, 1200})
		{
			const fighter warrior{41, 400, 400, damage, swing_ms, 0.5};
			const auto value = [&warrior](const npc_info& npc, int distance) { return score_target(npc, nullptr, warrior, distance).value; };
			// The logged picks: slime at 12, 9 and 7 tiles, cat at 12, 10 and 8; each against the spot's scorpion at the same distance
			for (const auto& [npc, distance] : {std::pair{slime, 12}, std::pair{slime, 9}, std::pair{slime, 7}, std::pair{cat, 12},
				std::pair{cat, 10}, std::pair{cat, 8}})
			{
				worst_share = std::max(worst_share, value(*npc, distance) / value(*scorpion, distance));
				floor_ok = floor_ok && !worth_detour(value(*npc, distance), value(*scorpion, distance), rules.detour_value_floor);
			}
			scorpion_ok = scorpion_ok && worth_detour(value(*scorpion, 10), value(*scorpion, 10), rules.detour_value_floor);
		}
	}
	checks.expect(floor_ok && scorpion_ok,
		"detour: a level 41 warrior on its way to giant scorpions passes over the logged slimes and cats (below detour_value_floor of a "
		"scorpion at the same distance); a scorpion on the way is worth it", std::format("best slime or cat share {:.2f}, floor {:.2f}",
			worst_share, rules.detour_value_floor));
	// Review item 1: on the way only on the spot's map (a door mid-hunt puts it elsewhere: no floor, and its no-prey clock runs)
	checks.expect(on_the_way(true, 120, rules.detour_from_spot_tiles) && !on_the_way(true, rules.detour_from_spot_tiles, rules.detour_from_spot_tiles)
		&& !on_the_way(false, 120, rules.detour_from_spot_tiles), "detour: prey is on the way only on the spot's map past detour_from_spot_tiles; "
		"off the spot's map or at the spot it is not");
	// Review item 2: prey skipped near a lost place (its own spot's pen) is waited on, not a want of prey; prey passed over for packs is
	// HH-0773 (live, 01:48-02:08, 400 bots: 18 of 28 deaths were bots that took zombies on the way through 2ndmiddle's helhound belt, 60-170
	// tiles short of their spot): no detour prey near a monster it would not fight. Level 45-46 warriors there had 250-288 HP
	const npc_info* zombie = data.npc(8);
	const npc_info* hound = data.npc(14);
	const npc_info* cyclops = data.npc(18);
	if (!zombie || !hound || !cyclops)
	{
		checks.expect(false, "detour shun: zombie (8), helhound (14) and cyclops (18) are in world.db");
	}
	else
	{
		bool shun_ok = true;
		std::string shun_detail;
		for (const int max_hp : {250, 288})
		{
			for (const double caution : {0.0, 0.5, 1.0})
			{
				fighter warrior{45, max_hp, max_hp, 12.0, 1000, caution};
				warrior.max_hit_share = 0.3;   // the live prey gate
				warrior.gate_min_level = 10;
				const bool hound_refused = refuses_fight(*hound, nullptr, warrior);
				const bool cyclops_refused = refuses_fight(*cyclops, nullptr, warrior);
				// A gate so tight it refuses the zombie as new prey (16 > 0.05 x HP): refuses_fight judges as for a hitter, without the gate
				fighter gated = warrior;
				gated.max_hit_share = 0.05;
				const bool zombie_taken = !refuses_fight(*zombie, nullptr, gated) && !score_target(*zombie, nullptr, gated, 1).eligible;
				shun_ok = shun_ok && hound_refused && cyclops_refused && zombie_taken;
				if (!(hound_refused && cyclops_refused && zombie_taken))
				{
					shun_detail += std::format("{} HP caution {:.1f}: helhound {} cyclops {} zombie {}; ", max_hp, caution, hound_refused, cyclops_refused,
						zombie_taken);
				}
			}
		}
		checks.expect(shun_ok, "detour shun: a level 45 warrior (250-288 HP) would not fight a helhound or a cyclops that attacked it, and would "
			"fight a zombie that attacked it even when a tight prey gate refuses it as new prey",shun_detail.empty() ? std::string("as expected") : shun_detail);
		// The zombie at (118,76) bot-000092 took 8 tiles off with a helhound refused next to it: within the shun reach of the bot
		const std::vector<tile_pos> hounds{{113, 69}, {112, 82}};
		checks.expect(rules.detour_shun_tiles == 9 && near_any({117, 75}, hounds, rules.detour_shun_tiles) && near_any({118, 76}, hounds, rules.detour_shun_tiles)
			&& !near_any({126, 100}, hounds, rules.detour_shun_tiles) && !near_any({117, 75}, hounds, 0), "detour shun: defaults to 9 tiles (the "
			"server's NPC spell reach); the logged zombie and the bot beside it lie within it of the helhounds, a zombie 18 tiles off does not; 0 is off");
	}
	checks.expect(prey_waits(0, 1) && prey_waits(1, 0) && !prey_waits(0, 0), "detour: a scan that skipped prey near a lost place (or held "
		"back for HP) is no want of prey, so a lost slime in its own spot's pen cannot end the hunt as no prey");
	checks.expect(worth_detour(0.1, 0.0, 0.5) && worth_detour(0.1, 5.0, 0.0) && !worth_detour(2.4, 5.0, 0.5) && worth_detour(2.5, 5.0, 0.5),
		"detour: no value for the spot's prey takes any; a floor of 0 takes any; the floor is a share of the spot's prey's value");

	// The view edge: the 0.1 s loss picked a slime at dy -9 from (79,211); the server's view is +-12 x +-9
	checks.expect(near_view_edge({79, 211}, {88, 202}, 1) && !near_view_edge({81, 210}, {91, 204}, 1) && !near_view_edge({79, 211}, {88, 202}, 0)
		&& near_view_edge({79, 211}, {88, 201}, 0) && near_view_edge({79, 211}, {91, 205}, 1) && !near_view_edge({79, 211}, {90, 205}, 1),
		"detour: prey within view_edge_tiles of the server's view edge (dy 9 with 1 edge tile, dx 12) is passed over; dy 8 or dx 11 is not");

	// The lost place: one loss where the first slime was last seen covers every logged pick in that pen
	std::vector<lost_place> places{{{85, 202}, 1000 + rules.lost_place_cooldown_ms}};
	bool covered = true;
	for (const tile_pos tile : {tile_pos{85, 200}, tile_pos{86, 201}, tile_pos{89, 203}, tile_pos{91, 204}, tile_pos{88, 202}, tile_pos{90, 204},
		tile_pos{87, 203}})
	{
		covered = covered && near_lost_place(places, tile, rules.lost_place_tiles, 1000);
	}
	const bool outside = !near_lost_place(places, {92, 202}, rules.lost_place_tiles, 1000) && !near_lost_place(places, {85, 195}, rules.lost_place_tiles, 1000);
	const bool expires = !near_lost_place(places, {85, 202}, rules.lost_place_tiles, 1000 + rules.lost_place_cooldown_ms) && places.empty();
	checks.expect(covered && outside && expires, "detour: a target lost out of sight at (85,202) keeps the scan off every logged pick in that "
		"pen (85..91, 200..204) for lost_place_cooldown_ms; prey 7 tiles off is not covered, and the place is dropped once its time runs out");

	// The loop question: lost_loop_count losses with no swing inside lost_loop_window_ms
	std::vector<bot_time> losses{0, 2000, 4000};
	const bool three_quiet = !loss_loop(losses, 4000, rules.lost_loop_window_ms, rules.lost_loop_count);
	losses.push_back(6000);
	const bool four_ask = loss_loop(losses, 6000, rules.lost_loop_window_ms, rules.lost_loop_count);
	const bool old_dropped = !loss_loop(losses, 4000 + rules.lost_loop_window_ms + 1, rules.lost_loop_window_ms, rules.lost_loop_count) && losses.size() == 1;
	checks.expect(three_quiet && four_ask && old_dropped, "detour: 4 targets lost with no swing inside 60 s raise the loop question, 3 do not, "
		"and losses older than the window are dropped");

	// d-182: a slip chases a worthless detour now and then (rolled once a monster); intelligence 1 draws nothing
	std::mt19937 random(7);
	const std::mt19937 before = random;
	const bool sharp_never = !wits{1.0, config.brain.intelligence}.slips(random) && random == before;
	int dim_slips = 0;
	for (int i = 0; i < 200; ++i) dim_slips += wits{0.0, config.brain.intelligence}.slips(random) ? 1 : 0;
	checks.expect(sharp_never && dim_slips > 0 && dim_slips < 200, "detour: intelligence 1 never chases a worthless detour and draws nothing; "
		"a new player's slip chases some", std::format("{} of 200 new-player rolls chase", dim_slips));
}

static void check_churn(check_list& checks)
{
	// HH-0740 (live run: 69% of leaves at 0 swings, chases of 45 to 88 tiles, 505 courtesy leaves in 10 min at 121 bots)
	const hunt_settings hunt;
	const travel_settings travel;
	// The leash: only once it is at the spot, past the leash from the rectangle, and 0 is off
	checks.expect(!beyond_leash(false, 80, hunt.leash_tiles) && !beyond_leash(true, hunt.leash_tiles, hunt.leash_tiles)
		&& beyond_leash(true, hunt.leash_tiles + 1, hunt.leash_tiles) && beyond_leash(true, 47, hunt.leash_tiles) && !beyond_leash(true, 47, 0),
		"churn: prey past leash_tiles from the spot is passed over once the bot has arrived; on the way, at the leash, or with a leash of 0 it is not");
	// Contest: the player nearer to the monster than the bot, and close to it, has it first
	const std::vector<player_spot> players{{7, {100, 100}}, {8, {120, 90}}};
	checks.expect(contested_by_player(players, {101, 101}, {110, 105}, 20, hunt.contest_tiles)
		&& contested_by_player(players, {102, 102}, {110, 105}, 20, hunt.contest_tiles)
		&& !contested_by_player(players, {102, 102}, {103, 103}, 20, hunt.contest_tiles)
		&& !contested_by_player(players, {100 + hunt.contest_tiles + 1, 100}, {100 + hunt.contest_tiles + 9, 105}, 20, hunt.contest_tiles)
		&& !contested_by_player(players, {101, 101}, {110, 105}, 20, 0) && !contested_by_player({}, {101, 101}, {110, 105}, 20, hunt.contest_tiles),
		"churn: a monster a player stands within contest_tiles of and nearer to than the bot is passed over; one the bot is nearer to, one the "
		"player is nearer to but beyond contest_tiles from, a radius of 0 and no players are not");
	// HH-0767: only a player who stepped, swung or cast within contest_active_ms is a contestant; the scan keeps just those
	{
		const bot_time at = 100000;
		const bot_time window = hunt.contest_active_ms;
		const std::optional<bot_time> idle;
		const std::optional<bot_time> moved = at - window / 2;
		const std::optional<bot_time> stale = at - window - 1;
		const auto contested_by = [&](const std::optional<bot_time>& active)
		{
			std::vector<player_spot> seen;
			if (player_contests(active, at, window)) seen.push_back({7, {100, 100}});
			return contested_by_player(seen, {101, 101}, {110, 105}, 20, hunt.contest_tiles);
		};
		checks.expect(!contested_by(idle) && !contested_by(stale) && contested_by(moved) && player_contests(idle, at, 0),
			"churn: an idle player beside a monster (never seen to move, or last active before contest_active_ms) does not make the bot pass it over; "
			"one who moved, swung or cast within the window does; a window of 0 counts every player");
	}
	// At the same distance exactly one of two bots yields: the one with the higher object id
	const std::vector<player_spot> low_id{{7, {100, 100}}};
	const std::vector<player_spot> high_id{{20, {104, 100}}};
	checks.expect(contested_by_player(low_id, {102, 100}, {104, 100}, 20, hunt.contest_tiles)
		&& !contested_by_player(high_id, {102, 100}, {100, 100}, 7, hunt.contest_tiles),
		"churn: two bots two tiles from the same monster: the higher object id yields, the lower takes it");
	// Crowd: a roam tile with crowd_players or more round it is passed over
	const std::vector<tile_pos> crowd{{50, 50}, {52, 51}, {49, 53}, {55, 50}, {90, 90}};
	checks.expect(players_near(crowd, {51, 51}, hunt.crowd_radius_tiles) == 4 && players_near(crowd, {51, 51}, hunt.crowd_radius_tiles) >= hunt.crowd_players
		&& players_near(crowd, {80, 80}, hunt.crowd_radius_tiles) == 0 && players_near({}, {51, 51}, 6) == 0,
		"churn: four players within crowd_radius_tiles of a tile reach crowd_players (4); a far tile and an empty view count none");
	// The crowd's share of a spot's score: none within the free count, the whole penalty at twice it, between them in proportion, never past
	// 1 / (1 + penalty). Its fade is the players' belief weight (HH-0792, check_place_beliefs)
	const double calm = crowd_factor(travel.crowd_spot_players, travel.crowd_spot_players, travel.crowd_penalty);
	const double full = crowd_factor(travel.crowd_spot_players * 2, travel.crowd_spot_players, travel.crowd_penalty);
	const double beyond = crowd_factor(travel.crowd_spot_players * 9, travel.crowd_spot_players, travel.crowd_penalty);
	const double between = crowd_factor(travel.crowd_spot_players * 1.5, travel.crowd_spot_players, travel.crowd_penalty);
	checks.expect(calm == 1.0 && std::abs(full - 1.0 / (1.0 + travel.crowd_penalty)) < 1e-9 && beyond == full && between > full && between < 1.0
		&& crowd_factor(40.0, 6, 0.0) == 1.0,
		"churn: a crowd of up to crowd_spot_players costs a spot nothing, twice that the whole crowd_penalty and no more however many, between "
		"them a share of it, and a penalty of 0 is off");
	// Against the last-spot hysteresis: a full crowd at the spot it hunted well drops it under an equal spot; a mild one (a fifth over the free
	// count) does not; and the penalty is bounded, so a crowded spot is dearer and never shut
	const double mild = crowd_factor(travel.crowd_spot_players * 1.2, travel.crowd_spot_players, travel.crowd_penalty);
	checks.expect(full * travel.last_spot_bonus < 1.0 && mild * travel.last_spot_bonus > 1.0 && full > 0.5,
		"churn: with last_spot_bonus a full crowd drops the last spot under an equal spot, a mild crowd does not, and no crowd costs more than half");
}

static void check_chasers(check_list& checks, const bot_config& config)
{
	// HH-0701 (live run: a level 30 mage left 2ndmiddle 20,70 (50x50) from (130,220) hit at 79/130 HP; on_hit_idle walked it at flee
	// pace to the spot tile (28,93), 59 s and 134 steps, and it died to a helhound at 0 SP, holding two revitalizing potions)
	const hunt_settings rules;
	checks.expect(!within_flee_reach({130, 220}, {28, 93}, rules.flee_walk_max_tiles) && within_flee_reach({130, 220}, {138, 210}, rules.flee_walk_max_tiles)
		&& !within_flee_reach({130, 220}, {130, 237}, rules.flee_walk_max_tiles), "chaser: the logged walk away to (28,93), 127 tiles off, is "
		"refused for a tile round the bot; a spot tile within flee_walk_max_tiles (16) is taken");
	// Wrapping up, the scans answer what hits it once noticed, a slip's wait later
	// Review items 1 and 6: a wrap-up scan takes what hits it from range too, and only that; outside a wrap-up a ranged hitter is no attacker
	checks.expect(wrap_up_hitter(true, false, true) && wrap_up_hitter(true, true, false) && !wrap_up_hitter(true, false, false)
		&& !wrap_up_hitter(false, false, true) && wrap_up_hitter(false, true, false), "chaser: wrapping up, a monster that hit it from range "
		"counts as hitting it (skips the view-edge, lost-place, detour and pack checks); one that did not is passed over; outside a wrap-up "
		"only the swing from next to it counts");
	checks.expect(!chaser_answer_due(std::nullopt, 0, 5000) && chaser_answer_due(5000, 0, 5000) && !chaser_answer_due(5000, 2000, 6999)
		&& chaser_answer_due(5000, 2000, 7000), "chaser: nothing noticed is no answer; on time it answers at once, a slip's wait later");
	std::mt19937 random(11);
	const std::mt19937 before = random;
	const wits sharp{1.0, config.brain.intelligence};
	const bool sharp_on_time = !sharp.slips(random) && random == before;
	int dim_late = 0;
	for (int i = 0; i < 200; ++i) dim_late += wits{0.0, config.brain.intelligence}.slips(random) ? 1 : 0;
	checks.expect(sharp_on_time && dim_late > 0 && dim_late < 200, "chaser: intelligence 1 turns on a chaser on time and draws nothing; a new "
		"player turns late now and then", std::format("{} of 200 new-player rolls late", dim_late));
	// The item uses go by a fight while something attacks it: the chased mage drinks its SP potion and its health potion at the fight line
	checks.expect(items_as_fighting(false, true) && items_as_fighting(true, false) && !items_as_fighting(false, false), "chaser: attacked on a "
		"walk, the item uses go by a fight");
	const survival_thresholds limits = survival_thresholds_for(0.5);
	survival_view chased;
	chased.hp = 79;
	chased.max_hp = 130;
	chased.mp = 7;
	chased.max_mp = 166;
	chased.sp = 0;
	chased.max_sp = 75;
	chased.hunger = 48;
	chased.mage = true;
	chased.threat = 35;
	chased.stamina_items = 2;
	chased.fighting = items_as_fighting(false, true);
	survival_view walking = chased;
	walking.fighting = false;
	const bool sp_ok = next_item_use(chased, limits) == item_use::stamina && next_item_use(walking, limits) != item_use::stamina;
	chased.health_items = 1;
	chased.smallest_health = 30.0;
	walking.health_items = 1;
	walking.smallest_health = 30.0;
	walking.hp = 100;   // unhurried: over the rest line (hurt out of a fight, a bot with potions drinks, HH-0727)
	const bool wound_ok = next_item_use(chased, limits) == item_use::health && next_item_use(walking, limits) != item_use::health;
	checks.expect(sp_ok && wound_ok, "chaser: chased at 79/130 HP and 0 SP by a 35-damage helhound, it drinks a revitalizing potion for SP and "
		"a health potion at the fight-wound line (HP under 2.5 hits); walking unhurried it does neither");
}

/// <summary>HH-0763 item B: the cast trace classifies a cast from what was seen after its release (classify_cast), follows it in the world
/// view (cast_tracker), gives two casts one hit each, bounds the casts it follows, and sums them for the feed's summary line.</summary>
static void check_cast_trace(check_list& checks, const std::filesystem::path& config_dir)
{
	// The classifier: every cause from its own observation, a landed cast never reported as no effect
	const auto cause_of = [](auto&& set) { cast_observation seen; set(seen); return classify_cast(seen); };
	const bool effects = cause_of([](cast_observation& s) { s.paid = true; s.damage_seen = true; }) == cast_cause::landed
		&& cause_of([](cast_observation& s) { s.paid = true; s.killed = true; }) == cast_cause::landed
		&& cause_of([](cast_observation& s) { s.paid = true; s.damage_seen = true; s.shared = true; }) == cast_cause::shared
		&& cause_of([](cast_observation& s) { s.damage_seen = true; s.target_moved = true; s.out_of_range = true; }) == cast_cause::landed;
	const bool none = cause_of([](cast_observation& s) { s.fizzled = true; }) == cast_cause::fizzled
		&& cause_of([](cast_observation& s) { s.target_dead_before = true; s.paid = true; }) == cast_cause::already_dead
		&& cause_of([](cast_observation& s) { s.out_of_range = true; s.paid = true; s.target_moved = true; }) == cast_cause::out_of_range
		&& cause_of([](cast_observation&) {}) == cast_cause::refused
		&& cause_of([](cast_observation& s) { s.paid = true; s.hit_no_damage = true; s.target_moved = true; }) == cast_cause::absorbed
		&& cause_of([](cast_observation& s) { s.paid = true; s.target_moved = true; }) == cast_cause::target_moved
		&& cause_of([](cast_observation& s) { s.paid = true; }) == cast_cause::mana_no_damage;
	checks.expect(effects && none, "cast trace: each cause is classified from its own observation; damage or a death is landed (shared when a player "
		"fought it too) whatever else was seen, never a no-effect cause");

	// The tracker on a world view built from entity updates
	constexpr std::uint16_t own_id = 7;
	constexpr std::uint16_t target_id = 10021;
	constexpr std::uint16_t other_id = 10022;
	const tile_pos self{147, 127};
	const tile_pos spot{150, 127};
	const auto entry = [](hb::net::entity_op::type op, std::uint16_t id, tile_pos at, int damage, hb::shared::action::damage_flag::type flag)
	{
		hb::net::entity_entry e;
		e.op = op;
		e.kind = hb::shared::entity_kind::creature;
		e.object_id = id;
		e.pos = {static_cast<std::int16_t>(at.x), static_cast<std::int16_t>(at.y)};
		e.damage.damage = damage;
		e.damage.flags = flag;
		return e;
	};
	const auto stand = [&](std::uint16_t id, tile_pos at) { return entry(hb::net::entity_op::stop, id, at, 0, hb::shared::action::damage_flag::none); };
	const auto hurt = [&](std::uint16_t id, int damage) { return entry(hb::net::entity_op::damage, id, spot, damage, hb::shared::action::damage_flag::none); };
	const auto apply = [](world_view& view, const std::vector<hb::net::entity_entry>& entries)
	{
		std::vector<char> message;
		hb::net::PacketHeader header{};
		header.msg_id = hb::shared::net::MsgId::EntityUpdates;
		header.msg_type = static_cast<std::uint16_t>(entries.size());
		append(message, header);
		for (const auto& e : entries)
		{
			hb::net::entity_entry_bytes bytes{};
			const std::size_t used = hb::net::encode_entity_entry(e, bytes);
			message.insert(message.end(), bytes.begin(), bytes.begin() + used);
		}
		view.apply_entity_updates(message.data(), message.size());
	};
	const auto snapshot = [&](const world_view& view, std::uint16_t id) -> cast_snapshot
	{
		cast_snapshot shot;
		shot.magic_id = 1;
		shot.target_id = id;
		shot.from = self;
		shot.aim = spot;
		shot.target_tile = spot;
		shot.distance = 3;
		shot.mp_before = 40;
		shot.hit_chance = 0.8;
		shot.hp_max = 12;
		shot.has_target = true;
		if (const seen_entity* target = view.find(id))
		{
			shot.target_watched = true;
			shot.watch[0] = {target->id, target->life, target->hits_taken, target->damage_taken};
			shot.watched = 1;
		}
		return shot;
	};
	magic_settings settings;   // the defaults: window 1500 ms, move 400 ms, answer 1500 ms
	const auto fresh_view = [&]()
	{
		world_view view;
		view.reset(own_id, self);
		apply(view, {stand(target_id, spot), stand(other_id, {151, 128})});
		return view;
	};

	// A hit after the release is landed; no hit by the end of the window is mana spent with no damage seen; the first finishes at once
	{
		world_view view = fresh_view();
		cast_tracker trace;
		trace.note_release(view, snapshot(view, target_id), settings, 1000);
		trace.note_answer(cast_outcome::landed, 36);
		apply(view, {hurt(target_id, 5)});
		trace.update(view, settings, 1150);
		const bool landed = trace.finished().size() == 1 && trace.finished()[0].cause == cast_cause::landed && trace.finished()[0].damage == 5 && trace.tracked() == 0;
		trace.clear_finished();
		world_view quiet = fresh_view();
		trace.note_release(quiet, snapshot(quiet, target_id), settings, 5000);
		trace.note_answer(cast_outcome::landed, 36);
		trace.update(quiet, settings, 5300);
		const bool waiting = trace.finished().empty() && trace.tracked() == 1;
		trace.update(quiet, settings, 6600);
		const bool spent = trace.finished().size() == 1 && trace.finished()[0].cause == cast_cause::mana_no_damage && trace.finished()[0].shot.mp_before == 40
			&& trace.finished()[0].mp_after == 36;
		checks.expect(landed && waiting && spent, "cast trace: a hit after the release is landed at once; with none the cast waits out its window and is "
			"mana spent with no damage seen");
	}

	// A kill is an effect; damage on a monster in an area spell's square counts; a monster that stepped off its tile soon after is target_moved
	{
		world_view view = fresh_view();
		cast_tracker trace;
		const bot_time t0 = now_ms();   // the view stamps a death with the real clock: the release is no later
		trace.note_release(view, snapshot(view, target_id), settings, t0);
		trace.note_answer(cast_outcome::landed, 36);
		apply(view, {entry(hb::net::entity_op::dying, target_id, spot, 0, hb::shared::action::damage_flag::none)});
		trace.update(view, settings, t0 + 100);
		const bool killed = trace.finished().size() == 1 && trace.finished()[0].cause == cast_cause::landed && trace.finished()[0].killed;
		trace.clear_finished();

		world_view area = fresh_view();
		cast_snapshot shot = snapshot(area, target_id);
		const seen_entity* neighbour = area.find(other_id);
		shot.watch[1] = {neighbour->id, neighbour->life, neighbour->hits_taken, neighbour->damage_taken};
		shot.watched = 2;
		trace.note_release(area, shot, settings, 3000);
		trace.note_answer(cast_outcome::landed, 30);
		apply(area, {entry(hb::net::entity_op::damage, other_id, {151, 128}, 4, hb::shared::action::damage_flag::none)});
		trace.update(area, settings, 3200);
		const bool splashed = trace.finished().size() == 1 && trace.finished()[0].cause == cast_cause::landed && trace.finished()[0].damage == 4;
		trace.clear_finished();

		world_view moved = fresh_view();
		trace.note_release(moved, snapshot(moved, target_id), settings, 5000);
		trace.note_answer(cast_outcome::landed, 36);
		apply(moved, {stand(target_id, {151, 127})});
		trace.update(moved, settings, 5100);
		trace.update(moved, settings, 6600);
		const bool stepped = trace.finished().size() == 1 && trace.finished()[0].cause == cast_cause::target_moved && trace.finished()[0].moved
			&& trace.finished()[0].moved_to == tile_pos{151, 127};
		trace.clear_finished();

		world_view late = fresh_view();
		trace.note_release(late, snapshot(late, target_id), settings, 8000);
		trace.note_answer(cast_outcome::landed, 36);
		trace.update(late, settings, 8900);   // past trace_move_ms: a step now is no sign of the aim being missed
		apply(late, {stand(target_id, {151, 127})});
		trace.update(late, settings, 9600);
		const bool not_moved = trace.finished().size() == 1 && trace.finished()[0].cause == cast_cause::mana_no_damage;
		checks.expect(killed && splashed && stepped && not_moved, "cast trace: a death or damage on a monster in the square is landed; a step off the tile within "
			"trace_move_ms is target_moved, one later is not");
	}

	// Hits with no damage, a player fighting the target, a refusal, a fizzle, a dead target and an aim out of range
	{
		cast_tracker trace;
		world_view view = fresh_view();
		trace.note_release(view, snapshot(view, target_id), settings, 1000);
		trace.note_answer(cast_outcome::landed, 36);
		apply(view, {entry(hb::net::entity_op::damage, target_id, spot, 0, hb::shared::action::damage_flag::immune)});
		trace.update(view, settings, 2600);
		const bool absorbed = trace.finished().size() == 1 && trace.finished()[0].cause == cast_cause::absorbed;
		trace.clear_finished();

		world_view fizz = fresh_view();
		trace.note_release(fizz, snapshot(fizz, target_id), settings, 5000);
		trace.note_answer(cast_outcome::fizzled, 40);
		trace.update(fizz, settings, 6600);
		const bool fizzled = trace.finished().size() == 1 && trace.finished()[0].cause == cast_cause::fizzled;
		trace.clear_finished();

		world_view unanswered = fresh_view();
		trace.note_release(unanswered, snapshot(unanswered, target_id), settings, 10000);
		trace.update(unanswered, settings, 11600);
		const bool waits_for_answer = trace.finished().empty() && trace.tracked() == 1;
		trace.update(unanswered, settings, 13100);
		const bool refused = trace.finished().size() == 1 && trace.finished()[0].cause == cast_cause::refused && trace.finished()[0].answer == cast_outcome::unpaid;
		trace.clear_finished();

		world_view dead = fresh_view();
		cast_snapshot gone = snapshot(dead, target_id);
		gone.target_dead_before = true;
		trace.note_release(dead, gone, settings, 20000);
		trace.note_answer(cast_outcome::landed, 36);
		trace.update(dead, settings, 21600);
		const bool already_dead = trace.finished().size() == 1 && trace.finished()[0].cause == cast_cause::already_dead;
		trace.clear_finished();

		world_view distant = fresh_view();
		cast_snapshot reach = snapshot(distant, target_id);
		reach.out_of_range = true;
		trace.note_release(distant, reach, settings, 30000);
		trace.note_answer(cast_outcome::landed, 36);
		trace.update(distant, settings, 31600);
		const bool out_of_range = trace.finished().size() == 1 && trace.finished()[0].cause == cast_cause::out_of_range;
		trace.clear_finished();

		world_view fought = fresh_view();
		const bot_time t0 = now_ms();   // a player's swing is stamped with the real clock: the release is no later
		trace.note_release(fought, snapshot(fought, target_id), settings, t0);
		trace.note_answer(cast_outcome::landed, 36);
		hb::net::entity_entry stand_by = entry(hb::net::entity_op::stop, 5, {149, 127}, 0, hb::shared::action::damage_flag::none);
		stand_by.kind = hb::shared::entity_kind::player;
		hb::net::entity_entry swing = entry(hb::net::entity_op::attack, 5, {149, 127}, 0, hb::shared::action::damage_flag::none);
		swing.kind = hb::shared::entity_kind::player;
		swing.attack.target_dx = 1;
		apply(fought, {hurt(target_id, 6), stand_by, swing});
		trace.update(fought, settings, t0 + 200);
		const bool shared = trace.finished().size() == 1 && trace.finished()[0].cause == cast_cause::shared;
		checks.expect(absorbed && fizzled && waits_for_answer && refused && already_dead && out_of_range && shared, "cast trace: a hit entry with no damage is absorbed; a fizzle, an "
			"unanswered release, a dead target, an aim out of range and a player fighting the target are their own causes");
	}

	// Two casts never share a hit: the next release closes the cast before; the casts followed at once are bounded by trace_tracked_casts
	{
		world_view view = fresh_view();
		cast_tracker trace;
		trace.note_release(view, snapshot(view, target_id), settings, 1000);
		trace.note_answer(cast_outcome::landed, 36);
		apply(view, {hurt(target_id, 5)});
		trace.note_release(view, snapshot(view, target_id), settings, 2200);
		trace.note_answer(cast_outcome::landed, 32);
		trace.update(view, settings, 3800);
		const bool first_landed = trace.finished().size() == 2 && trace.finished()[0].cause == cast_cause::landed && trace.finished()[0].damage == 5;
		const bool second_none = trace.finished().size() == 2 && trace.finished()[1].cause == cast_cause::mana_no_damage && trace.finished()[1].damage == 0;
		trace.clear_finished();

		cast_tracker crowded;
		for (int i = 0; i < 7; ++i) crowded.note_release(view, snapshot(view, target_id), settings, 10000 + i * 10);
		const bool bounded = crowded.tracked() == static_cast<std::size_t>(settings.trace_tracked_casts) && crowded.finished().size() == 3;
		magic_settings tight = settings;
		tight.trace_tracked_casts = 2;
		cast_tracker two;
		for (int i = 0; i < 5; ++i) two.note_release(view, snapshot(view, target_id), tight, 10000 + i * 10);
		checks.expect(first_landed && second_none && bounded && two.tracked() == 2, "cast trace: a release closes the cast before it, so one hit is credited once; "
			"no more than trace_tracked_casts casts are followed at once");
	}

	// A ground cast has no target to move; a target out of view, or one whose id came back as another monster, is not read as damage
	{
		cast_tracker trace;
		world_view ground = fresh_view();
		cast_snapshot area = snapshot(ground, target_id);
		area.target_id = 0;
		area.has_target = false;
		area.target_watched = false;
		const seen_entity* neighbour = ground.find(other_id);
		area.watch[0] = {neighbour->id, neighbour->life, neighbour->hits_taken, neighbour->damage_taken};
		area.watched = 1;
		trace.note_release(ground, area, settings, 1000);
		trace.note_answer(cast_outcome::landed, 36);
		apply(ground, {stand(other_id, {152, 128})});
		trace.update(ground, settings, 1100);
		trace.update(ground, settings, 2600);
		const bool ground_ok = trace.finished().size() == 1 && trace.finished()[0].cause == cast_cause::mana_no_damage && !trace.finished()[0].moved && !trace.finished()[0].gone;
		trace.clear_finished();

		world_view left;
		left.reset(own_id, self);
		apply(left, {stand(other_id, {151, 128})});
		world_view had = fresh_view();
		trace.note_release(had, snapshot(had, target_id), settings, 5000);
		trace.note_answer(cast_outcome::landed, 36);
		trace.update(left, settings, 5100);
		trace.update(left, settings, 6600);
		const bool gone_ok = trace.finished().size() == 1 && trace.finished()[0].cause == cast_cause::target_moved && trace.finished()[0].gone
			&& !trace.finished()[0].moved && trace.finished()[0].moved_after_ms == 100
			&& cast_report_line(trace.finished()[0], "Magic Missile", "Slime", settings).find("target left view 100 ms after the release") != std::string::npos;
		trace.clear_finished();

		cast_snapshot unseen = snapshot(left, target_id);   // out of view at the release already
		trace.note_release(left, unseen, settings, 8000);
		trace.note_answer(cast_outcome::landed, 36);
		trace.update(left, settings, 9600);
		const bool unseen_ok = unseen.has_target && !unseen.target_watched && trace.finished().size() == 1 && trace.finished()[0].cause == cast_cause::target_moved;
		trace.clear_finished();

		world_view reused = fresh_view();
		cast_snapshot other_life = snapshot(reused, target_id);
		other_life.watch[0].life = 5;   // the id the snapshot saw was another monster's life
		trace.note_release(reused, other_life, settings, 11000);
		trace.note_answer(cast_outcome::landed, 36);
		apply(reused, {hurt(target_id, 5)});
		trace.update(reused, settings, 11100);
		trace.update(reused, settings, 12600);
		const bool reused_ok = trace.finished().size() == 1 && trace.finished()[0].damage == 0 && trace.finished()[0].cause == cast_cause::target_moved;
		checks.expect(ground_ok && gone_ok && unseen_ok && reused_ok, "cast trace: a ground cast (no target) with no damage is mana spent with no damage seen, not a moved target; "
			"a target that left view is target_moved; one out of view at the release too; damage on a reused id of another life is not credited",
			std::format("ground {} gone {} unseen {} reused {}", ground_ok, gone_ok, unseen_ok, reused_ok));
	}

	// Stale casts are dropped, a full tracker makes room, and another task never finishes a cast still waiting for its answer
	{
		world_view view = fresh_view();
		cast_tracker trace;
		trace.note_release(view, snapshot(view, target_id), settings, 1000);
		trace.update(view, settings, 1000 + 2 * (settings.trace_window_ms + settings.cast_answer_ms) + 1);
		const bool stale = trace.finished().empty() && trace.tracked() == 0 && !trace.take_summary(1);

		magic_settings one = settings;
		one.trace_tracked_casts = 1;
		cast_tracker lone;
		lone.note_release(view, snapshot(view, target_id), one, 1000);
		lone.note_release(view, snapshot(view, target_id), one, 1000 + 2 * (settings.trace_window_ms + settings.cast_answer_ms) + 1);
		const bool stale_evicted = lone.finished().empty() && lone.tracked() == 1;
		magic_settings two = settings;
		two.trace_tracked_casts = 2;
		cast_tracker pair;
		pair.note_release(view, snapshot(view, target_id), two, 1000);
		pair.note_answer(cast_outcome::landed, 36);
		pair.note_release(view, snapshot(view, target_id), two, 2200);
		pair.note_release(view, snapshot(view, target_id), two, 3400);
		const bool evicted = pair.tracked() == 2 && pair.finished().size() == 1 && pair.finished()[0].answer == cast_outcome::landed;

		cast_tracker owned;
		const std::uint64_t first = owned.new_owner();
		const std::uint64_t second = owned.new_owner();
		owned.note_release(view, snapshot(view, target_id), settings, 1000, first);
		owned.update(view, settings, 2600, second);
		const bool dropped = owned.finished().empty() && owned.tracked() == 0;
		owned.note_release(view, snapshot(view, target_id), settings, 4000, first);
		owned.note_answer(cast_outcome::landed, 36);
		owned.update(view, settings, 5600, second);
		const bool answered_kept = owned.finished().size() == 1 && owned.finished()[0].cause == cast_cause::mana_no_damage;
		checks.expect(stale && stale_evicted && evicted && dropped && answered_kept, "cast trace: a cast older than twice the window and answer time is dropped, not reported; a full tracker "
			"drops a stale oldest or finishes a live one; an unanswered cast of a task that ended is dropped by the next task, an answered one is kept");
	}

	// The pit's area cast is traced: the hunt reads the decision before note_pit_cast clears area_cast on the release
	{
		pit_cast_book book;
		book.area_cast = true;
		const bool before = traces_attack_cast(false, false, book.area_cast);
		note_pit_cast(book, cast_outcome::released, 1000);
		checks.expect(before && !book.area_cast && !traces_attack_cast(false, false, book.area_cast) && !traces_attack_cast(true, true, true) && traces_attack_cast(false, true, false),
			"cast trace: a pit's held area cast is traced when read before note_pit_cast (which clears area_cast); a shield never is; a cast at the target is");
	}

	// The feed lines and the summary
	{
		cast_tracker trace;
		world_view view = fresh_view();
		const cast_cause::type wanted[] = {cast_cause::landed, cast_cause::landed, cast_cause::mana_no_damage, cast_cause::fizzled};
		for (int i = 0; i < 4; ++i)
		{
			const bot_time at = 1000 + i * 10000;
			trace.note_release(view, snapshot(view, target_id), settings, at);
			trace.note_answer(wanted[i] == cast_cause::fizzled ? cast_outcome::fizzled : cast_outcome::landed, 30);
			if (wanted[i] == cast_cause::landed) apply(view, {hurt(target_id, 3)});
			trace.update(view, settings, at + 1600);
		}
		const bool early = !trace.take_summary(5);
		const auto summary = trace.take_summary(4);
		const std::string line = summary ? cast_summary_line(*summary) : std::string();
		const bool summed = summary && summary->casts == 4 && summary->by_cause[cast_cause::landed] == 2 && summary->by_cause[cast_cause::mana_no_damage] == 1
			&& summary->by_cause[cast_cause::fizzled] == 1 && !trace.take_summary(1);
		checks.expect(early && summed && line.starts_with("cast trace: 4 casts: 2 landed (0 of them shared), 1 fizzled, 1 no effect - mana_no_damage 1; 2 of 3 paid casts landed"),
			"cast trace: the summary comes every trace_summary_casts casts, counts landed against no effect by cause and resets", line);
		traced_cast no_effect;
		no_effect.shot = snapshot(view, target_id);
		no_effect.cause = cast_cause::mana_no_damage;
		no_effect.mp_after = 36;
		const std::string text = cast_report_line(no_effect, "Magic Missile", "Slime", settings);
		checks.expect(text == "cast of Magic Missile at Slime (10021) from 3 tiles had no effect: mana spent, no damage seen (resisted, or a silent server exit) "
			"[aim 150,127, hit chance 80%, MP 40 -> 36, target had taken 0 of 12 HP, 0 hits 0 damage seen in 1500 ms]", "cast trace: the no-effect line", text);
	}

	// The keys (d-167)
	const std::filesystem::path dir = config_dir / "brain-check-config";
	std::error_code ec;
	std::filesystem::create_directories(dir, ec);
	const auto load = [&dir](std::string_view text)
	{
		{
			std::ofstream out(dir / "bots.json", std::ios::binary | std::ios::trunc);
			out << text << '\n';
		}
		return load_or_create_config(dir);
	};
	const auto missing = load("{\"errands\": {\"health_base\": 6}}");
	const auto tuned = load("{\"magic\": {\"trace_casts\": false, \"trace_window_ms\": 900, \"trace_move_ms\": 250, \"trace_tracked_casts\": 6, \"trace_summary_casts\": 50}}");
	const bool bad = load("{\"magic\": {\"trace_window_ms\": 299}}") || load("{\"magic\": {\"trace_window_ms\": 20001}}") || load("{\"magic\": {\"trace_move_ms\": 49}}")
		|| load("{\"magic\": {\"trace_move_ms\": 5001}}") || load("{\"magic\": {\"trace_tracked_casts\": 0}}") || load("{\"magic\": {\"trace_tracked_casts\": 9}}")
		|| load("{\"magic\": {\"trace_summary_casts\": 1}}") || load("{\"magic\": {\"trace_summary_casts\": 1001}}");
	checks.expect(missing && missing->magic.trace_casts && missing->magic.trace_window_ms == 1500 && missing->magic.trace_move_ms == 400
		&& missing->magic.trace_tracked_casts == 4 && missing->magic.trace_summary_casts == 20 && tuned && !tuned->magic.trace_casts
		&& tuned->magic.trace_window_ms == 900 && tuned->magic.trace_move_ms == 250 && tuned->magic.trace_tracked_casts == 6
		&& tuned->magic.trace_summary_casts == 50 && !bad,
		"cast trace config (HH-0763): trace_casts (on), trace_window_ms (1500, 300..20000), trace_move_ms (400, 50..5000), trace_tracked_casts (4, 1..8) and "
		"trace_summary_casts (20, 2..1000) default, are read, and are refused out of range");
}

/// <summary>HH-0703 on the live run's cases: a monster's spell names its caster (world_view::on_npc_cast), the defence and a hit on the way
/// scan only hitters, and a hitter it will not fight makes it run after unbeatable_hits_before_escape hits; the threat a ranged caster
/// now adds moves no line for one helhound.</summary>
static void check_hitters(check_list& checks, const game_data& data, const bot_config& config, const std::filesystem::path& config_dir)
{
	constexpr int helhound_config = 14;   // npc_configs: type 27, best hit 35, target search 7 (2ndmiddle, aresdend1)
	constexpr int slime_config = 0;
	const npc_info* helhound = data.npc(helhound_config);
	const npc_info* slime = data.npc(slime_config);
	if (!helhound || !slime || helhound->type == slime->type)
	{
		checks.expect(false, "hitters: helhound (14) and slime (0) rows exist with different types");
		return;
	}
	constexpr std::uint16_t own_id = 7;
	constexpr std::uint16_t player_id = 5;
	constexpr std::uint16_t hound_id = 10011;
	constexpr std::uint16_t other_hound_id = 10012;
	constexpr std::uint16_t slime_id = 10013;
	constexpr bot_time gap = 3000;
	const tile_pos self{147, 127};
	const tile_pos hound_tile{154, 127};   // 7 tiles off: a helhound's spell reach, out of a weapon's
	const int spell = 100 + 1;             // a magic id + 100
	const auto appear = [](std::uint16_t id, tile_pos at, int config_id)
	{
		hb::net::entity_entry e;
		e.op = hb::net::entity_op::appear;
		e.object_id = id;
		e.pos = {static_cast<std::int16_t>(at.x), static_cast<std::int16_t>(at.y)};
		e.has_body = true;
		if (config_id >= 0)
		{
			e.kind = hb::shared::entity_kind::creature;
			e.creature_body.config_id = static_cast<std::int16_t>(config_id);
		}
		return e;
	};
	const auto view_with = [&](const std::vector<hb::net::entity_entry>& entries)
	{
		std::vector<char> message;
		hb::net::PacketHeader header{};
		header.msg_id = hb::shared::net::MsgId::EntityUpdates;
		header.msg_type = static_cast<std::uint16_t>(entries.size());
		append(message, header);
		for (const auto& e : entries)
		{
			hb::net::entity_entry_bytes bytes{};
			const std::size_t used = hb::net::encode_entity_entry(e, bytes);
			message.insert(message.end(), bytes.begin(), bytes.begin() + used);
		}
		world_view view;
		view.reset(own_id, self);
		view.apply_entity_updates(message.data(), message.size());
		return view;
	};
	const int radius = config.escape.cast_hit_radius_tiles;

	// bot-000002's helhound on 2ndmiddle: its spells from 7 tiles read as threat 0 before
	world_view view = view_with({appear(hound_id, hound_tile, helhound_config)});
	const seen_entity* hound = view.find(hound_id);
	const cast_attribution first = view.on_npc_cast({hound_tile, self, spell, helhound->type}, data, radius, gap, 10000);
	const cast_attribution again = view.on_npc_cast({hound_tile, self, spell, helhound->type}, data, radius, gap, 11000);
	checks.expect(hound && first.kind == cast_seen::attributed && first.caster_id == hound_id && first.fresh && again.kind == cast_seen::attributed
		&& !again.fresh && hound->hit_me_ms == std::optional<bot_time>(11000) && hit_me_lately(*hound, 13000, gap),
		"hitters: a helhound's spell from 7 tiles on the bot's tile stamps it as hitting it (the first cast of an episode is fresh, the next not)");
	const threat_source cast_threat = threat_source_of(*hound, *helhound, 12000, gap);
	checks.expect(threat_share(cast_threat, self) == helhound->max_damage, "hitters: the casting helhound 7 tiles off now counts its best hit in "
		"the threat (it read 0)", std::format("threat {}", threat_share(cast_threat, self)));
	checks.expect(!hunt_task::attacks_me(*hound, self, 12000, gap), "hitters: a cast from range is no swing from next to it (attacks_me stays "
		"for the adjacent swing)");

	// A step the bot took since (radius 1), a cast elsewhere, the scan visual, a self-cast, its own cast
	world_view casts = view_with({appear(hound_id, hound_tile, helhound_config)});
	const bool stepped = casts.on_npc_cast({hound_tile, {148, 128}, spell, helhound->type}, data, 1, gap, 10000).kind == cast_seen::attributed;
	const bool beside_two = casts.on_npc_cast({hound_tile, {149, 127}, spell, helhound->type}, data, 1, gap, 10000).kind == cast_seen::not_at_me;
	const bool wide_two = casts.on_npc_cast({hound_tile, {149, 127}, spell, helhound->type}, data, 2, gap, 10000).kind == cast_seen::attributed;
	const bool radius_zero = casts.on_npc_cast({hound_tile, {148, 127}, spell, helhound->type}, data, 0, gap, 10000).kind == cast_seen::not_at_me;
	const bool visual = casts.on_npc_cast({hound_tile, self, 10, 10}, data, radius, gap, 10000).kind == cast_seen::not_at_me;
	world_view beside_me = view_with({appear(hound_id, {148, 127}, helhound_config)});
	const bool self_cast = beside_me.on_npc_cast({{148, 127}, {148, 127}, spell, helhound->type}, data, radius, gap, 10000).kind == cast_seen::not_at_me;
	const bool own_cast = casts.on_npc_cast({self, {148, 127}, spell, 1}, data, radius, gap, 10000).kind == cast_seen::not_at_me;
	checks.expect(stepped && beside_two && wide_two && radius_zero && visual && self_cast && own_cast, "hitters: a cast a tile off the bot hits it "
		"(it may have stepped); two tiles off only with a radius of 2; radius 0 is its own tile only; the scan visual (effect 10), a monster's "
		"cast on its own tile and the bot's own cast are no hit");

	// Who cast it: a player on the tile is never a monster; a monster of another type is not the caster; two that fit stamp neither
	world_view player_cast = view_with({appear(player_id, hound_tile, -1), appear(hound_id, {155, 127}, helhound_config)});
	const cast_attribution by_player = player_cast.on_npc_cast({hound_tile, self, spell, helhound->type}, data, radius, gap, 10000);
	const seen_entity* by_player_hound = player_cast.find(hound_id);
	world_view wrong_type = view_with({appear(slime_id, hound_tile, slime_config)});
	const cast_attribution slime_cast = wrong_type.on_npc_cast({hound_tile, self, spell, helhound->type}, data, radius, gap, 10000);
	world_view two = view_with({appear(hound_id, {155, 127}, helhound_config), appear(other_hound_id, {153, 127}, helhound_config)});
	const cast_attribution tied = two.on_npc_cast({hound_tile, self, spell, helhound->type}, data, radius, gap, 10000);
	world_view moved = view_with({appear(hound_id, {155, 128}, helhound_config), appear(slime_id, hound_tile, slime_config)});
	const cast_attribution lagged = moved.on_npc_cast({hound_tile, self, spell, helhound->type}, data, radius, gap, 10000);
	world_view player_near = view_with({appear(player_id, {153, 127}, -1), appear(hound_id, {155, 127}, helhound_config)});
	const cast_attribution unsure = player_near.on_npc_cast({hound_tile, self, spell, helhound->type}, data, radius, gap, 10000);
	checks.expect(by_player.kind == cast_seen::by_player && by_player_hound && !by_player_hound->hit_me_ms && slime_cast.kind == cast_seen::no_caster
		&& tied.kind == cast_seen::ambiguous && !two.find(hound_id)->hit_me_ms && !two.find(other_hound_id)->hit_me_ms
		&& lagged.kind == cast_seen::attributed && lagged.caster_id == hound_id && unsure.kind == cast_seen::ambiguous,
		"hitters: a player on the caster's tile casts it (left to the player path, the helhound beside it unstamped); a slime there is no caster "
		"of a helhound's type; two helhounds a step off stamp neither; a helhound a step off (a batch behind) with a slime on the tile is the "
		"caster; with a player a step off too, neither is sure");

	// Review: a spell aimed at a monster beside the bot (a town guard's) is that monster's, not the bot's; one on an empty tile beside it
	// is the bot's, its swing at the target tile
	world_view guard_cast = view_with({appear(hound_id, hound_tile, helhound_config), appear(slime_id, {148, 127}, slime_config)});
	const cast_attribution at_slime = guard_cast.on_npc_cast({hound_tile, {148, 127}, spell, helhound->type}, data, radius, gap, 10000);
	const cast_attribution at_empty = guard_cast.on_npc_cast({hound_tile, {147, 128}, spell, helhound->type}, data, radius, gap, 10000);
	const seen_entity* guard_hound = guard_cast.find(hound_id);
	checks.expect(at_slime.kind == cast_seen::not_at_me && at_empty.kind == cast_seen::attributed && guard_hound
		&& guard_hound->swung_at == tile_pos{147, 128}, "hitters: a spell aimed at a monster standing beside the bot is no hit on it (a guard's "
		"on its neighbour); one on an empty tile beside it is, the caster's swing at that tile");
	// Review: NPC configs 85-96 share a player's owner type (1-6): only one on the caster's tile itself is sure
	const auto player_typed = std::find_if(data.npcs().begin(), data.npcs().end(), [](const auto& row) { return row.second.type >= 1
		&& row.second.type <= 6; });
	if (player_typed != data.npcs().end())
	{
		const int typed_config = player_typed->first;
		const int typed = player_typed->second.type;
		world_view off_tile = view_with({appear(hound_id, {155, 127}, typed_config)});
		world_view on_tile = view_with({appear(hound_id, hound_tile, typed_config)});
		checks.expect(off_tile.on_npc_cast({hound_tile, self, spell, typed}, data, radius, gap, 10000).kind == cast_seen::ambiguous
			&& on_tile.on_npc_cast({hound_tile, self, spell, typed}, data, radius, gap, 10000).kind == cast_seen::attributed,
			"hitters: a caster of a player's owner type is an NPC only on the caster's tile itself, never a step off",
			std::format("npc config {} type {}", typed_config, typed));
	}
	else
	{
		checks.expect(false, "hitters: an NPC config of a player's owner type (1-6) is in the data");
	}

	// On the wire: the EventCommon Magic routes to the cast; an ItemDrop still to the ground
	world_view wired = view_with({appear(hound_id, hound_tile, helhound_config)});
	hb::net::PacketEventMagicEffect magic{};
	magic.header.msg_id = net::MsgId::EventCommon;
	magic.header.msg_type = net::CommonEvent::Magic;
	magic.x = static_cast<std::int16_t>(hound_tile.x);
	magic.y = static_cast<std::int16_t>(hound_tile.y);
	magic.dest_x = static_cast<std::int16_t>(self.x);
	magic.dest_y = static_cast<std::int16_t>(self.y);
	magic.effect_type = static_cast<std::int16_t>(spell);
	magic.caster_type = static_cast<std::int16_t>(helhound->type);
	const cast_attribution wired_cast = wired.apply_common_event(reinterpret_cast<const char*>(&magic), sizeof(magic), data, radius, gap);
	hb::net::PacketEventGroundItem drop{};
	drop.header.msg_id = net::MsgId::EventCommon;
	drop.header.msg_type = net::CommonEvent::ItemDrop;
	drop.x = 150;
	drop.y = 128;
	drop.item_id = 1;
	drop.count = 1;
	wired.apply_common_event(reinterpret_cast<const char*>(&drop), sizeof(drop), data, radius, gap);
	checks.expect(wired_cast.kind == cast_seen::attributed && wired.find(hound_id)->hit_me_ms && wired.items_at({150, 128}),
		"hitters: an EventCommon Magic on the wire names the caster; an ItemDrop still lands on the ground");

	// The defence and a hit on the way take what hits it from range, and only that; a hunt on its spot as before
	const bool defend_ranged = scans_hitters_only(false, true, false) && wrap_up_hitter(scans_hitters_only(false, true, false), false, true);
	const bool travel_ranged = scans_hitters_only(false, false, true) && wrap_up_hitter(scans_hitters_only(false, false, true), false, true);
	const bool passing_prey = !wrap_up_hitter(scans_hitters_only(false, true, false), false, false);
	const bool hunt_as_before = !scans_hitters_only(false, false, false) && !wrap_up_hitter(scans_hitters_only(false, false, false), false, true)
		&& scans_hitters_only(true, false, false);
	checks.expect(defend_ranged && travel_ranged && passing_prey && hunt_as_before, "hitters: a defence and a hit answered on the way take a "
		"monster hitting it from range (the helhound's spells were never answered), never one that does not hit it; a hunt at its spot takes "
		"prey as before, wrapping up only hitters (HH-0701)");

	// Can it beat the helhound? A level 41 warrior at the live run's HP (bot-000002: 142/267) is held off by its risk
	const fighter warrior{41, 142, 267, 14.0, 900, 0.5};
	const target_score hound_score = score_target(*helhound, nullptr, warrior, 7);
	checks.expect(!hound_score.eligible, "hitters: a helhound is no target for a level 41 warrior at 142/267 HP (the scan rejects it: the "
		"unbeatable path)", std::format("{} risk {:.2f}", hound_score.why_not, hound_score.risk));

	// Hits by a monster it will not fight: walks away at the first, runs at the second within the window, a new episode after it
	const hunt_settings rules;
	unbeatable_hits episode;
	const bool first_fresh = note_unbeatable_hit(episode, 10000, rules.unbeatable_hit_window_ms);
	const bool walk_first = !unbeatable_escape_due(rules.unbeatable_hitter_escape, episode, rules.unbeatable_hits_before_escape);
	const bool second_same = !note_unbeatable_hit(episode, 14000, rules.unbeatable_hit_window_ms);
	const bool run_second = unbeatable_escape_due(rules.unbeatable_hitter_escape, episode, rules.unbeatable_hits_before_escape);
	const bool key_off = !unbeatable_escape_due(false, episode, rules.unbeatable_hits_before_escape);
	const bool new_episode = note_unbeatable_hit(episode, 14000 + rules.unbeatable_hit_window_ms, rules.unbeatable_hit_window_ms) && episode.hits == 1
		&& !unbeatable_escape_due(rules.unbeatable_hitter_escape, episode, rules.unbeatable_hits_before_escape);
	checks.expect(first_fresh && walk_first && second_same && run_second && key_off && new_episode, "hitters: the first hit by a monster it will "
		"not fight walks it away, the second within 20 s runs it (5 defence cycles in 12 s before); off, it only walks; a hit after a quiet "
		"window starts again");
	checks.expect(counts_as_unbeatable(true, false, false) && counts_as_unbeatable(true, false, true) && counts_as_unbeatable(false, true, true)
		&& !counts_as_unbeatable(false, true, false) && !counts_as_unbeatable(false, false, true), "hitters: a hitter the scan judged too strong "
		"counts towards the escape anywhere; one it holds off for its own state (too hurt, out of mana, a give-up) only in a defence or on the "
		"way, so a hunt's retreat or break-off at its spot walks off as before");
	unbeatable_hits slipped;
	note_unbeatable_hit(slipped, 0, rules.unbeatable_hit_window_ms);
	slipped.slip_hits = 1;
	note_unbeatable_hit(slipped, 1000, rules.unbeatable_hit_window_ms);
	const bool slip_waits = !unbeatable_escape_due(true, slipped, rules.unbeatable_hits_before_escape);
	note_unbeatable_hit(slipped, 2000, rules.unbeatable_hit_window_ms);
	checks.expect(slip_waits && unbeatable_escape_due(true, slipped, rules.unbeatable_hits_before_escape), "hitters: a slip's extra hit runs it "
		"one hit late, never not at all");
	std::mt19937 random(13);
	const std::mt19937 before = random;
	const bool sharp_never = !wits{1.0, config.brain.intelligence}.slips(random) && random == before;
	checks.expect(sharp_never, "hitters: intelligence 1 runs on time and draws nothing (d-182)");
	checks.expect(hitter_walk_tiles(rules.defend_retreat_tiles, helhound->target_search_range) == 10 && hitter_walk_tiles(10, 12) == 13
		&& hitter_walk_tiles(6, 0) == 6, "hitters: a walk away ends 10 tiles off a helhound (search 7, the old walk was 6), past a longer "
		"search range by a tile");

	// The ask's hand-off (review): a hunt's ask stands for escape.attacker_memory_ms, then lapses rather than fire with nothing hitting it
	bot_brain brain("brain-check-ask", 1, config, data, std::filesystem::path("brain-check-ask"));
	brain.ask_escape(10000, "a helhound hit it twice");
	const bot_time memory = config.escape.attacker_memory_ms;
	brain.unbeatable().hits = 2;
	checks.expect(brain.escape_asked(10000) && brain.escape_asked(10000 + memory - 1) && !brain.escape_asked(10000 + memory)
		&& brain.unbeatable().hits == 2, "hitters: a hunt's escape ask stands for attacker_memory_ms and then lapses; the hit count lives in the "
		"brain across defences");

	// HH-0773 (live: 65 dglv2 plans in 1 h, 3 arrivals, 30 flights and 13 deaths on the d1 floors; each new plan a fresh dglv2 spot): a flight
	// on the way books every spot of that map, not the one only; off, the one only
	const auto spot_at = [](std::string map, int x, int y)
	{
		hunting_spot spot;
		spot.map = std::move(map);
		spot.x = x;
		spot.y = y;
		spot.width = 20;
		spot.height = 20;
		return spot;
	};
	const std::vector<hunting_spot> catalogue{spot_at("dglv2", 420, 320), spot_at("dglv2", 20, 170), spot_at("dglv2", 20, 370), spot_at("aresdend1", 120, 120)};
	const auto visits_of = [](const bot_brain& owner, const hunting_spot& spot)
	{
		const spot_stats* learned = learned_at(owner.knowledge().spots(), spot);
		return learned ? learned->visits : 0;
	};
	const std::filesystem::path route_dir = config_dir / "brain-check-route";
	const std::filesystem::path single_dir = config_dir / "brain-check-route-single";
	std::error_code route_ec;
	std::filesystem::remove_all(route_dir, route_ec);
	std::filesystem::remove_all(single_dir, route_ec);
	{
		bot_brain route_brain("brain-check-route", 1, config, data, route_dir);
		route_brain.book_route_flee(catalogue[0], catalogue);
		bot_config one_only = config;
		one_only.travel.route_flee_books_map = false;
		bot_brain single_brain("brain-check-route-single", 1, one_only, data, single_dir);
		single_brain.book_route_flee(catalogue[0], catalogue);
		const spot_stats* booked = learned_at(route_brain.knowledge().spots(), catalogue[1]);
		checks.expect(config.travel.route_flee_books_map && visits_of(route_brain, catalogue[0]) == 1 && visits_of(route_brain, catalogue[1]) == 1
			&& visits_of(route_brain, catalogue[2]) == 1 && visits_of(route_brain, catalogue[3]) == 0 && booked && booked->exp == 0.0
			&& booked->seconds == config.travel.unreachable_seconds && booked->bad_ends == 1.0 && visits_of(single_brain, catalogue[0]) == 1
			&& visits_of(single_brain, catalogue[1]) == 0, "route flight: driven off the way to a dglv2 spot books a fled visit with nothing on all "
			"three dglv2 spots and none on aresdend1's; with travel.route_flee_books_map off only the one spot");
	}
	std::filesystem::remove_all(route_dir, route_ec);
	std::filesystem::remove_all(single_dir, route_ec);

	// No over-fleeing: one helhound's cast (35) on a full warrior moves no line; a slime beside it is still prey with the caster counted
	const escape_settings escape;
	const burst_read one_cast{35, 1, helhound->max_damage, 0, 267, true};
	const fighter fresh_warrior{41, 232, 267, 14.0, 900, 0.5};
	survival_view hit_once;
	hit_once.hp = 232;
	hit_once.max_hp = 267;
	hit_once.hunger = 80;
	hit_once.fighting = true;
	hit_once.threat = helhound->max_damage;
	hit_once.health_items = 3;
	hit_once.smallest_health = 23.0;
	hit_once.burst_damage = burst_damage(one_cast, escape);
	checks.expect(!burst_armed(one_cast, escape) && !should_escape(hit_once, survival_thresholds_for(0.5), true)
		&& !should_retreat(232, 267, 0.5, helhound->max_damage) && check_prey(*slime, nullptr, fresh_warrior, 3, helhound->max_damage).score.eligible,
		"hitters: one 35 HP cast on a 267 HP warrior is no burst (under a fifth), no escape, no retreat, and a slime is still prey with the "
		"caster in the threat");
}

static void check_hunt_config(check_list& checks, const std::filesystem::path& config_dir)
{
	// d-167: the HH-0700 hunt keys are range-checked; a bots.json without them loads the defaults
	const std::filesystem::path dir = config_dir / "brain-check-config";
	std::error_code ec;
	std::filesystem::create_directories(dir, ec);
	const auto load = [&dir](std::string_view text)
	{
		{
			std::ofstream out(dir / "bots.json", std::ios::binary | std::ios::trunc);
			out << text << '\n';
		}
		return load_or_create_config(dir);
	};
	const auto missing = load("{\"brain\": {\"seed\": 3}}");
	const auto tuned = load("{\"hunt\": {\"detour_from_spot_tiles\": 30, \"detour_value_floor\": 0.3, \"view_edge_tiles\": 2, \"lost_place_tiles\": 4, "
		"\"lost_place_cooldown_ms\": 0, \"lost_loop_count\": 6, \"lost_loop_window_ms\": 90000, \"flee_walk_max_tiles\": 24, \"chaser_late_ms\": 500}}");
	const auto bad_flee = load("{\"hunt\": {\"flee_walk_max_tiles\": 5}}");
	const auto raised = load("{\"hunt\": {\"flee_walk_max_tiles\": 10}, \"pack\": {\"disengage_tiles\": 15}}");
	checks.expect(raised && raised->hunt.flee_walk_max_tiles == 15, "hunt config: a flee_walk_max_tiles below pack.disengage_tiles is raised to "
		"it at load (HH-0701 review)");
	const auto bad_late = load("{\"hunt\": {\"chaser_late_ms\": 3000}}");
	const auto bad_floor = load("{\"hunt\": {\"detour_value_floor\": 1.5}}");
	const auto bad_edge = load("{\"hunt\": {\"view_edge_tiles\": 6}}");
	const auto bad_count = load("{\"hunt\": {\"lost_loop_count\": 1}}");
	const auto bad_window = load("{\"hunt\": {\"lost_loop_window_ms\": 1000}}");
	const bool missing_ok = missing && missing->hunt.detour_from_spot_tiles == 15 && missing->hunt.detour_value_floor == 0.6
		&& missing->hunt.view_edge_tiles == 1 && missing->hunt.lost_place_tiles == 6 && missing->hunt.lost_place_cooldown_ms == 120000
		&& missing->hunt.lost_loop_count == 4 && missing->hunt.lost_loop_window_ms == 60000 && missing->hunt.flee_walk_max_tiles == 16
		&& missing->hunt.chaser_late_ms == 2000;
	const bool tuned_ok = tuned && tuned->hunt.detour_from_spot_tiles == 30 && tuned->hunt.detour_value_floor == 0.3 && tuned->hunt.view_edge_tiles == 2
		&& tuned->hunt.lost_place_tiles == 4 && tuned->hunt.lost_place_cooldown_ms == 0 && tuned->hunt.lost_loop_count == 6
		&& tuned->hunt.lost_loop_window_ms == 90000 && tuned->hunt.flee_walk_max_tiles == 24 && tuned->hunt.chaser_late_ms == 500;
	checks.expect(missing_ok && tuned_ok && !bad_floor && !bad_edge && !bad_count && !bad_window && !bad_flee && !bad_late, "hunt config: "
		"missing detour, lost-prey and chaser keys keep their defaults, tuned keys are read; a floor past 1, 6 edge tiles, a loop count of 1, "
		"a 1 s window, a flee walk under 10 tiles or a chaser wait over 2.5 s (5 s at its slowest) fail the load");
	// HH-0773: the detour shun and route-flight keys
	const auto shun_tuned = load("{\"hunt\": {\"detour_shun_tiles\": 0}, \"travel\": {\"route_flee_books_map\": false}}");
	checks.expect(missing && missing->hunt.detour_shun_tiles == 9 && missing->travel.route_flee_books_map && shun_tuned
		&& shun_tuned->hunt.detour_shun_tiles == 0 && !shun_tuned->travel.route_flee_books_map && !load("{\"hunt\": {\"detour_shun_tiles\": 31}}")
		&& !load("{\"hunt\": {\"detour_shun_tiles\": -1}}"), "hunt config (HH-0773): detour_shun_tiles defaults to 9 and route_flee_books_map to "
		"true; 0 and false are read; a shun past 30 tiles or under 0 fails the load");
	const auto casters_tuned = load("{\"travel\": {\"map_caster_rule\": true, \"map_killer_min_danger\": 0}}");
	checks.expect(missing && !missing->travel.map_caster_rule && missing->travel.map_killer_min_danger == 0.6 && casters_tuned
		&& casters_tuned->travel.map_caster_rule && casters_tuned->travel.map_killer_min_danger == 0.0
		&& !load("{\"travel\": {\"map_killer_min_danger\": 2.1}}") && !load("{\"travel\": {\"map_killer_min_danger\": -0.1}}"),
		"travel config (HH-0773): map_caster_rule defaults to false and map_killer_min_danger to 0.6; true and 0 are read; a killer danger "
		"past 2 or under 0 fails the load");
	const auto route_tuned = load("{\"travel\": {\"route_shun\": false, \"route_shun_spawn_margin\": 6, \"route_shun_death_tiles\": 12, "
		"\"route_shun_killer_min_danger\": 0.5, \"route_shun_sight_tiles\": 0, \"route_shun_expansions\": 5000, "
		"\"route_shun_max_stretch\": 2.5, \"route_shun_slack_tiles\": 0, \"route_shun_refresh_ms\": 500, \"route_shun_area_factor\": 2.0, \"route_shun_fail_seconds\": 0}}");
	const bool route_defaults = missing && missing->travel.route_shun && missing->travel.route_shun_spawn_margin == 4
		&& missing->travel.route_shun_death_tiles == 10 && missing->travel.route_shun_killer_min_danger == 0.25 && missing->travel.route_shun_sight_tiles == 9
		&& missing->travel.route_shun_expansions == 20000 && missing->travel.route_shun_max_stretch == 1.8
		&& missing->travel.route_shun_slack_tiles == 20 && missing->travel.route_shun_refresh_ms == 1000
		&& missing->travel.route_shun_area_factor == 1.0 && missing->travel.route_shun_fail_seconds == 60 && missing->travel.route_shun_drop_tiers
		&& load("{\"travel\": {\"route_shun_drop_tiers\": false}}") && !load("{\"travel\": {\"route_shun_drop_tiers\": false}}")->travel.route_shun_drop_tiers;
	const bool route_read = route_tuned && !route_tuned->travel.route_shun && route_tuned->travel.route_shun_spawn_margin == 6
		&& route_tuned->travel.route_shun_death_tiles == 12 && route_tuned->travel.route_shun_killer_min_danger == 0.5
		&& route_tuned->travel.route_shun_sight_tiles == 0
		&& route_tuned->travel.route_shun_expansions == 5000 && route_tuned->travel.route_shun_max_stretch == 2.5
		&& route_tuned->travel.route_shun_slack_tiles == 0 && route_tuned->travel.route_shun_refresh_ms == 500
		&& route_tuned->travel.route_shun_area_factor == 2.0 && route_tuned->travel.route_shun_fail_seconds == 0;
	checks.expect(route_defaults && route_read && !load("{\"travel\": {\"route_shun_max_stretch\": 0.9}}")
		&& !load("{\"travel\": {\"route_shun_expansions\": 999}}") && !load("{\"travel\": {\"route_shun_spawn_margin\": 31}}"),
		"travel config (HH-0773): the route_shun keys default to on, margin 4, deaths 10 tiles at 0.25, sightings 9 tiles, 20000 "
		"expansions, a 1.8 stretch + 20 tiles, every 1000 ms, an area factor of 1, failures held 60 s; tuned ones are read; a stretch under 1, under 1000 expansions or a margin past 30 "
		"fails the load");
	// HH-0703: the hitter keys
	const auto hitters_tuned = load("{\"hunt\": {\"defend_retreat_tiles\": 14, \"unbeatable_hitter_escape\": false, "
		"\"unbeatable_hits_before_escape\": 3, \"unbeatable_hit_window_ms\": 30000, \"unbeatable_slip_max_hits\": 5}}");
	const auto bad_retreat = load("{\"hunt\": {\"defend_retreat_tiles\": 5}}");
	const auto bad_slip = load("{\"hunt\": {\"unbeatable_slip_max_hits\": 0}}");
	const auto bad_hits = load("{\"hunt\": {\"unbeatable_hits_before_escape\": 0}}");
	const auto bad_hit_window = load("{\"hunt\": {\"unbeatable_hit_window_ms\": 1000}}");
	const bool hitter_defaults = missing && missing->hunt.defend_retreat_tiles == 10 && missing->hunt.unbeatable_hitter_escape
		&& missing->hunt.unbeatable_hits_before_escape == 2 && missing->hunt.unbeatable_hit_window_ms == 20000
		&& missing->hunt.unbeatable_slip_max_hits == 3 && missing->hunt.travel_hit_grace_ms == 600;
	const auto bad_grace = load("{\"hunt\": {\"travel_hit_grace_ms\": 4000}}");
	checks.expect(hitter_defaults && hitters_tuned && hitters_tuned->hunt.defend_retreat_tiles == 14 && !hitters_tuned->hunt.unbeatable_hitter_escape
		&& hitters_tuned->hunt.unbeatable_hits_before_escape == 3 && hitters_tuned->hunt.unbeatable_hit_window_ms == 30000
		&& hitters_tuned->hunt.unbeatable_slip_max_hits == 5 && !bad_retreat && !bad_hits && !bad_hit_window && !bad_slip && !bad_grace, "hunt config "
		"(HH-0703): missing hitter keys load 10 tiles, escape on, 2 hits in 20 s, a slip of up to 3 hits, a 600 ms travel grace; tuned ones are "
		"read; a walk under 6 tiles, 0 hits, a 1 s window, a slip of 0 hits or a 4 s grace fail the load");
	// HH-0740: the leash, contest and crowd keys
	const auto churn_tuned = load("{\"hunt\": {\"leash_tiles\": 20, \"leash_recentre_losses\": 3, \"contest_tiles\": 0, \"crowd_players\": 6, "
		"\"crowd_radius_tiles\": 8}, \"travel\": {\"crowd_spot_players\": 10, \"crowd_penalty\": 1.0}}");
	const auto bad_leash = load("{\"hunt\": {\"leash_tiles\": 201}}");
	const auto bad_losses = load("{\"hunt\": {\"leash_recentre_losses\": 0}}");
	const auto bad_contest = load("{\"hunt\": {\"contest_tiles\": 13}}");
	const auto bad_crowd_players = load("{\"hunt\": {\"crowd_players\": 0}}");
	const auto active_tuned = load("{\"hunt\": {\"contest_active_ms\": 4000}}");
	const auto bad_active_high = load("{\"hunt\": {\"contest_active_ms\": 300001}}");
	const auto bad_active_low = load("{\"hunt\": {\"contest_active_ms\": -1}}");
	checks.expect(missing && missing->hunt.contest_active_ms == 10000 && active_tuned && active_tuned->hunt.contest_active_ms == 4000
		&& !bad_active_high && !bad_active_low, "hunt config (HH-0767): a missing contest_active_ms loads 10000, a tuned one is read, 300001 or -1 fail the load");
	const auto bad_penalty = load("{\"travel\": {\"crowd_penalty\": 3.5}}");
	const bool churn_defaults = missing && missing->hunt.leash_tiles == 12 && missing->hunt.leash_recentre_losses == 2 && missing->hunt.contest_tiles == 6
		&& missing->hunt.crowd_players == 4 && missing->hunt.crowd_radius_tiles == 6 && missing->travel.crowd_spot_players == 6
		&& missing->travel.crowd_penalty == 0.6;
	checks.expect(churn_defaults && churn_tuned && churn_tuned->hunt.leash_tiles == 20 && churn_tuned->hunt.leash_recentre_losses == 3
		&& churn_tuned->hunt.contest_tiles == 0 && churn_tuned->hunt.crowd_players == 6 && churn_tuned->hunt.crowd_radius_tiles == 8
		&& churn_tuned->travel.crowd_spot_players == 10 && churn_tuned->travel.crowd_penalty == 1.0
		&& !bad_leash && !bad_losses && !bad_contest && !bad_crowd_players && !bad_penalty, "hunt config (HH-0740): missing leash, "
		"contest and crowd keys load 12 tiles, 2 losses, 6 tiles, 4 players in 6 tiles, 6 players, a 0.6 penalty; tuned ones are read; "
		"a leash of 201, 0 losses, a contest of 13, 0 crowd players or a penalty of 3.5 fail the load");
	// HH-0792: the explore keys (d-167); the crowd's fade is now explore.player_half_life_seconds
	const auto explore_tuned = load("{\"explore\": {\"cell_tiles\": 10, \"monster_half_life_seconds\": 120, \"player_half_life_seconds\": 900, "
		"\"max_beliefs\": 64, \"crowd_cool_off_seconds\": 60, \"surprise_threshold\": 1.0, \"surprise_min_count\": 3, \"replan_value_share\": 0.3}}");
	const auto bad_cell = load("{\"explore\": {\"cell_tiles\": 21}}");
	const auto bad_half_life = load("{\"explore\": {\"player_half_life_seconds\": 9}}");
	const auto bad_share = load("{\"explore\": {\"replan_value_share\": 1.5}}");
	const auto bad_cool = load("{\"explore\": {\"crowd_cool_off_seconds\": 3601}}");
	checks.expect(missing && missing->explore.cell_tiles == 5 && missing->explore.player_half_life_seconds == 600
		&& missing->explore.monster_half_life_seconds == 300 && missing->explore.max_beliefs == 1024 && missing->explore.crowd_cool_off_seconds == 300
		&& explore_tuned && explore_tuned->explore.cell_tiles == 10
		&& explore_tuned->explore.monster_half_life_seconds == 120 && explore_tuned->explore.player_half_life_seconds == 900
		&& explore_tuned->explore.max_beliefs == 64 && explore_tuned->explore.crowd_cool_off_seconds == 60 && explore_tuned->explore.surprise_threshold == 1.0
		&& explore_tuned->explore.surprise_min_count == 3 && explore_tuned->explore.replan_value_share == 0.3 && !bad_cell && !bad_half_life && !bad_share
		&& !bad_cool, "explore config (HH-0792): missing keys load cells of 5, half-lives of 300 s (monsters) and 600 s (players), 1024 beliefs "
		"and a 300 s crowd cool-off; tuned ones are read; cells of 21, a half-life of 9 s, a re-plan share of 1.5 or a cool-off of 3601 s fail the load");
	// HH-0729: the prey gate and death keys
	const auto gate_tuned = load("{\"travel\": {\"spot_max_hit_share\": 0.4, \"spot_max_kill_risk\": 0.2, \"spot_gate_min_level\": 20, "
		"\"spot_strong_kind_share\": 0.2, \"death_map_kind_share\": 1.0, \"death_map_share\": 0.2, \"death_level_band\": 5, \"death_old_level_share\": 0.5}}");
	const auto bad_hit_share = load("{\"travel\": {\"spot_max_hit_share\": 1.5}}");
	const auto bad_kill_risk = load("{\"travel\": {\"spot_max_kill_risk\": -0.1}}");
	const auto bad_gate_level = load("{\"travel\": {\"spot_gate_min_level\": 0}}");
	const auto bad_old_share = load("{\"travel\": {\"death_old_level_share\": 2.0}}");
	const auto bad_strong_share = load("{\"travel\": {\"spot_strong_kind_share\": 1.5}}");
	const auto bad_map_kind = load("{\"travel\": {\"death_map_kind_share\": 2.5}}");
	const auto bad_map_share = load("{\"travel\": {\"death_map_share\": -0.1}}");
	const auto bad_band = load("{\"travel\": {\"death_level_band\": 201}}");
	const bool gate_defaults = missing && missing->travel.spot_max_hit_share == 0.3 && missing->travel.spot_max_kill_risk == 0.6
		&& missing->travel.spot_gate_min_level == 10 && missing->travel.spot_strong_kind_share == 0.1 && missing->travel.death_map_kind_share == 0.5
		&& missing->travel.death_map_share == 0.1 && missing->travel.death_level_band == 10 && missing->travel.death_old_level_share == 0.3;
	checks.expect(gate_defaults && gate_tuned && gate_tuned->travel.spot_max_hit_share == 0.4 && gate_tuned->travel.spot_max_kill_risk == 0.2
		&& gate_tuned->travel.spot_gate_min_level == 20 && gate_tuned->travel.spot_strong_kind_share == 0.2 && gate_tuned->travel.death_map_kind_share == 1.0
		&& gate_tuned->travel.death_map_share == 0.2 && gate_tuned->travel.death_level_band == 5 && gate_tuned->travel.death_old_level_share == 0.5
		&& !bad_hit_share && !bad_kill_risk && !bad_gate_level && !bad_old_share && !bad_strong_share && !bad_map_kind && !bad_map_share
		&& !bad_band, "travel config (HH-0729): missing prey gate and death keys load "
		"0.3, 0.6, level 10, 0.1, 0.5, 0.1, 10 levels, 0.3; tuned ones are read; a hit share of 1.5, a kill risk under 0, a gate level of 0 or an "
		"old-level share of 2 fail the load");
	// d-197: the dummy level line
	const auto dummy_tuned = load("{\"travel\": {\"dummy_max_level\": 20}}");
	const auto dummy_none = load("{\"travel\": {\"dummy_max_level\": 0}}");
	const auto dummy_past = load("{\"travel\": {\"dummy_max_level\": 51}}");
	checks.expect(missing && missing->travel.dummy_max_level == 10 && dummy_tuned && dummy_tuned->travel.dummy_max_level == 20 && !dummy_none && !dummy_past,
		"travel config (d-197): dummy_max_level loads 10 when missing, is read, and 0 or past the barracks' 50 fail the load");
	std::filesystem::remove(dir / "bots.json", ec);
	std::filesystem::remove(dir, ec);
}

static void check_pack_config(check_list& checks, const std::filesystem::path& config_dir)
{
	// d-167: the pack keys are range-checked; a bots.json without them loads the defaults
	const std::filesystem::path dir = config_dir / "brain-check-config";
	std::error_code ec;
	std::filesystem::create_directories(dir, ec);
	const auto load = [&dir](std::string_view text)
	{
		{
			std::ofstream out(dir / "bots.json", std::ios::binary | std::ios::trunc);
			out << text << '\n';
		}
		return load_or_create_config(dir);
	};
	const auto missing = load("{\"brain\": {\"seed\": 3}}");
	const auto tuned = load("{\"pack\": {\"max_adjacent_base\": 4.0, \"back_off_max_tiles\": 6, \"disengage_leave_count\": 5, \"edge_weight\": 1.5, "
		"\"idle_neighbour_weight\": 0.25, \"disengage_clear_tiles\": 6, \"box_in_free_sides\": 3, \"box_in_min_adjacent\": 4}}");
	const auto bad_weight = load("{\"pack\": {\"idle_neighbour_weight\": 1.5}}");
	const auto bad_sides = load("{\"pack\": {\"box_in_free_sides\": 8}}");
	const auto bad_adjacent = load("{\"pack\": {\"box_in_min_adjacent\": 0}}");
	const auto crossed = load("{\"pack\": {\"back_off_min_tiles\": 5, \"back_off_max_tiles\": 3}}");
	const auto bad_radius = load("{\"pack\": {\"closing_radius_tiles\": 0}}");
	const auto bad_share = load("{\"pack\": {\"disengage_min_threat_share\": -0.1}}");
	const auto leave_tuned = load("{\"pack\": {\"leave_cooldown_ms\": 5000, \"leave_cooldown_pack_ms\": 9000, \"boxed_recall_seconds\": 0}}");
	const auto bad_cooldown = load("{\"pack\": {\"leave_cooldown_ms\": 10}}");
	const auto bad_recall = load("{\"pack\": {\"boxed_recall_seconds\": 601}}");
	const pack_settings defaults;
	checks.expect(missing && missing->pack.leave_cooldown_ms == 20000 && missing->pack.leave_cooldown_pack_ms == 45000
		&& missing->pack.boxed_recall_seconds == 30 && leave_tuned && leave_tuned->pack.leave_cooldown_ms == 5000
		&& leave_tuned->pack.leave_cooldown_pack_ms == 9000 && leave_tuned->pack.boxed_recall_seconds == 0 && !bad_cooldown && !bad_recall,
		"pack config: the leave cooldowns and the boxed recall keep their defaults (20000, 45000, 30) when missing, are read when set, and "
		"a cooldown under 1000 ms or a recall wait past 600 s fails the load");
	const auto ring_off = load("{\"pack\": {\"ring_walk_hold_ms\": 0}}");
	const auto bad_ring_hold = load("{\"pack\": {\"ring_walk_hold_ms\": 30001}}");
	const auto stall_tuned = load("{\"pack\": {\"ring_walk_stall_ms\": 600}}");
	const auto bad_stall = load("{\"pack\": {\"ring_walk_stall_ms\": 99}}");
	checks.expect(missing && missing->pack.ring_walk_hold_ms == 8000 && missing->pack.ring_walk_stall_ms == 1000 && ring_off
		&& ring_off->pack.ring_walk_hold_ms == 0 && stall_tuned && stall_tuned->pack.ring_walk_stall_ms == 600 && !bad_ring_hold && !bad_stall,
		"pack config (HH-0736): ring_walk_hold_ms and ring_walk_stall_ms load 8000 and 1000 when missing, are read when set (a hold of 0 is "
		"off), and a hold of 30001 or a stall of 99 fails the load");
	const bool missing_ok = missing && missing->pack.max_adjacent_base == defaults.max_adjacent_base
		&& missing->pack.disengage_base == defaults.disengage_base && missing->pack.hold_ms == defaults.hold_ms
		&& missing->pack.box_in_free_sides == 2 && missing->pack.box_in_min_adjacent == 3;
	const bool tuned_ok = tuned && tuned->pack.max_adjacent_base == 4.0 && tuned->pack.back_off_max_tiles == 6 && tuned->pack.disengage_leave_count == 5
		&& tuned->pack.edge_weight == 1.5 && tuned->pack.idle_neighbour_weight == 0.25 && tuned->pack.disengage_clear_tiles == 6
		&& tuned->pack.box_in_free_sides == 3 && tuned->pack.box_in_min_adjacent == 4;
	checks.expect(missing_ok && tuned_ok && !crossed && !bad_radius && !bad_share && !bad_weight && !bad_sides && !bad_adjacent, "pack config: "
		"missing keys keep their defaults (box_in_free_sides 2, box_in_min_adjacent 3), tuned keys are read; a back-off minimum above its "
		"maximum, a closing radius of 0, a negative threat share, an idle weight past 1, 8 free sides or 0 attackers fail the load");
	std::filesystem::remove(dir / "bots.json", ec);
	std::filesystem::remove(dir, ec);
}

static void check_criticals(check_list& checks, const game_data& data, const bot_config& config)
{
	// HH-0771: the charges from the contents and the notify
	{
		bot_character character;
		character_parser parser(character, data, "brain-check");
		hb::net::PacketResponsePlayerCharacterContents contents{};
		contents.header.msg_id = net::MsgId::PlayerCharacterContents;
		contents.level = 50;
		contents.super_attack_left = 7;
		const auto contents_bytes = packet_bytes(contents);
		parser.apply(contents_bytes.data(), contents_bytes.size());
		const int from_contents = character.super_attack_left;
		auto left = notify<hb::net::PacketNotifySuperAttackLeft>(net::Notify::SuperAttackLeft);
		left.left = 3;
		auto bytes = packet_bytes(left);
		parser.apply(bytes.data(), bytes.size());
		const int from_notify = character.super_attack_left;
		left.left = 9;
		bytes = packet_bytes(left);
		bytes.pop_back();
		parser.apply(bytes.data(), bytes.size());
		checks.expect(from_contents == 7 && from_notify == 3 && character.super_attack_left == 3, "critical: the charges come from the contents, "
			"then each SuperAttackLeft notify; a short notify is ignored", std::format("{}, {}, {}", from_contents, from_notify, character.super_attack_left));
	}

	// The weapon's critical, as the server checks it
	namespace type = hb::shared::action::attack_type;
	namespace wc = hb::shared::item::weapon_class;
	const auto arm_is = [](critical_arm arm, int attack_type, int skill) { return arm.attack_type == attack_type && arm.skill == skill; };
	bot_character bare;
	const bool fists_ok = arm_is(critical_arm_of(data, bare), type::open_hand_critical, 5);
	bot_character armed;
	armed.bag[0].item_id = 1;
	armed.bag[0].count = 1;
	armed.bag[0].durability = 100;
	armed.bag[0].equipped = true;
	const bool dagger_ok = data.item(1) && arm_is(critical_arm_of(data, armed), type::short_sword_critical, 7);
	checks.expect(fists_ok && dagger_ok && arm_is(critical_arm_of(wc::short_sword, 0), type::short_sword_critical, 7)
		&& arm_is(critical_arm_of(wc::long_sword, 0), type::long_sword_critical, 8)
		&& arm_is(critical_arm_of(wc::long_sword, 845), type::storm_blade_critical, 8) && arm_is(critical_arm_of(wc::fencing, 0), type::fencing_critical, 9)
		&& arm_is(critical_arm_of(wc::axe, 0), type::axe_critical, 10) && arm_is(critical_arm_of(wc::hammer, 0), type::hammer_critical, 14)
		&& arm_is(critical_arm_of(wc::wand, 0), type::wand_critical, 21) && critical_arm_of(wc::bow, 0).attack_type == 0,
		"critical: each weapon class has the server's critical type and skill (fists 20/5, the dagger 21/7, the StormBringer 30); a bow has none");

	// The rule at the defaults (reserve 1, 20 s, 500 HP, risk 0.3, 3 easy swings, emergency below 0.4)
	const hunt_settings rules;
	const critical_arm sword = critical_arm_of(wc::long_sword, 0);
	bot_character fighter;
	fighter.skill_mastery[8] = 100;
	fighter.super_attack_left = 4;
	critical_fight hard;
	hard.hp_mid = 550.0;
	hard.swings_left = 40.0;
	hard.expected_kill_s = 30.0;
	hard.risk = 0.1;
	critical_fight easy;
	easy.hp_mid = 60.0;
	easy.swings_left = 8.0;
	easy.expected_kill_s = 6.0;
	easy.risk = 0.05;
	critical_fight finishing = hard;
	finishing.swings_left = 2.0;
	const bool hard_ok = judge_critical(rules, sword, fighter, hard).use;
	const critical_verdict easy_verdict = judge_critical(rules, sword, fighter, easy);
	const bool easy_ok = !easy_verdict.use && easy_verdict.judged && !judge_critical(rules, sword, fighter, finishing).use;
	critical_fight long_fight = easy;
	long_fight.expected_kill_s = 25.0;
	critical_fight risky = easy;
	risky.risk = 0.4;
	critical_fight boss = easy;
	boss.boss = true;
	checks.expect(hard_ok && easy_ok && judge_critical(rules, sword, fighter, long_fight).use && judge_critical(rules, sword, fighter, risky).use
		&& judge_critical(rules, sword, fighter, boss).use,
		"critical: a hard target (550 HP, a long fight, a risky one, a boss) gets a critical; easy prey and a target it finishes in 3 swings do not");
	hunt_settings triggers_off;
	triggers_off.critical_hp = 0;
	triggers_off.critical_kill_seconds = 0.0;
	triggers_off.critical_risk = 0.0;
	hunt_settings off;
	off.critical_strikes = false;
	checks.expect(!judge_critical(triggers_off, sword, fighter, hard).use && judge_critical(triggers_off, sword, fighter, boss).use
		&& !judge_critical(off, sword, fighter, hard).use, "critical: each trigger at 0 is off (a boss still gets one); critical_strikes false turns them all off");

	// The reserve: kept outside an emergency, spent in one
	bot_character low = fighter;
	low.super_attack_left = rules.critical_reserve;
	critical_fight emergency = easy;
	emergency.emergency = true;
	const critical_verdict at_reserve = judge_critical(rules, sword, low, hard);
	const bool reserve_kept = !at_reserve.use && at_reserve.why == "reserve kept";
	low.super_attack_left = rules.critical_reserve + 1;
	const bool above_reserve = judge_critical(rules, sword, low, hard).use;
	low.super_attack_left = 1;
	critical_fight emergency_finishing = emergency;
	emergency_finishing.swings_left = 1.0;
	checks.expect(reserve_kept && above_reserve && judge_critical(rules, sword, low, emergency).use && !judge_critical(rules, sword, low, emergency_finishing).use,
		"critical: at the reserve a hard target gets none, above it one; an emergency spends the reserve, never on a target it finishes anyway");

	// The ledger: a critical sent counts down before the server answers, so a late answer cannot spend the reserve; the answer replaces it
	{
		critical_ledger ledger;
		const int at_start = ledger.charges(2);
		ledger.sent();
		const int unanswered = ledger.charges(2);   // the server has not answered: one is gone already
		const bool held = !judge_critical(rules, sword, fighter, unanswered, hard).use;   // at the reserve (1)
		const int answered = ledger.charges(1);     // the answer: the server's count, whole
		ledger.sent();
		ledger.sent();
		const int floored = ledger.charges(1);
		const int refilled = ledger.charges(4);
		checks.expect(at_start == 2 && unanswered == 1 && held && answered == 1 && floored == 0 && refilled == 4,
			"critical: a sent critical counts down before its answer (2 -> 1, the reserve held), the answer replaces the count, never below 0",
			std::format("{}, {}, {}, {}, {}", at_start, unanswered, answered, floored, refilled));
	}

	// The gates: no critical without 100 skill, without a charge, or for a weapon that has none
	bot_character unskilled = fighter;
	unskilled.skill_mastery[8] = 99;
	bot_character empty = fighter;
	empty.super_attack_left = 0;
	bot_character wrong_skill = fighter;
	wrong_skill.skill_mastery[8] = 0;
	wrong_skill.skill_mastery[7] = 100;
	const critical_verdict no_skill = judge_critical(rules, sword, unskilled, emergency);
	const critical_verdict no_charge = judge_critical(rules, sword, empty, emergency);
	checks.expect(!no_skill.use && !no_skill.judged && !no_charge.use && !no_charge.judged && !judge_critical(rules, sword, wrong_skill, hard).use
		&& !judge_critical(rules, critical_arm_of(wc::bow, 0), fighter, hard).use,
		"critical: none with the weapon's skill under 100 (another skill at 100 does not count), none without a charge, none with a bow");

	// Intelligence (d-182): 1 never slips nor draws; 0 sometimes forgets a hard target's and wastes on easy prey, never past the gates or the reserve
	const intelligence_settings& curve = config.brain.intelligence;
	{
		const wits bright{1.0, curve};
		std::mt19937 random(11u);
		const std::mt19937 before = random;
		bool steady = true;
		for (int i = 0; i < 200; ++i)
		{
			critical_slip slip_hard;
			critical_slip slip_easy;
			steady = steady && critical_after_slip(judge_critical(rules, sword, fighter, hard), 3, slip_hard, bright, random, "brain-check")
				&& !critical_after_slip(judge_critical(rules, sword, fighter, easy), 3, slip_easy, bright, random, "brain-check");
		}
		checks.expect(steady && random == before, "critical slip: intelligence 1 always spends at a hard target, never at easy prey, and draws nothing");
	}
	{
		const wits novice{0.0, curve};
		std::mt19937 random(12u);
		int forgot = 0;
		int wasted = 0;
		bool gates_held = true;
		bool reserve_held = true;
		constexpr int targets = 2000;
		for (int i = 0; i < targets; ++i)
		{
			critical_slip slip_hard;
			if (!critical_after_slip(judge_critical(rules, sword, fighter, hard), 3, slip_hard, novice, random, "brain-check")) ++forgot;
			critical_slip slip_easy;
			int spent = 0;
			for (int swing = 0; swing < 8; ++swing) spent += critical_after_slip(judge_critical(rules, sword, fighter, easy), 3, slip_easy, novice, random, "brain-check") ? 1 : 0;
			wasted += spent > 0 ? 1 : 0;
			reserve_held = reserve_held && spent <= 3;
			critical_slip slip_reserve;
			reserve_held = reserve_held && !critical_after_slip(judge_critical(rules, sword, fighter, easy), 0, slip_reserve, novice, random, "brain-check");
			critical_slip slip_gate;
			gates_held = gates_held && !critical_after_slip(judge_critical(rules, sword, unskilled, hard), 3, slip_gate, novice, random, "brain-check")
				&& !critical_after_slip(judge_critical(rules, sword, empty, hard), 3, slip_gate, novice, random, "brain-check");
		}
		const bool slips_expected = mistake_chance(curve, 0.0) > 0.0;
		checks.expect(gates_held && reserve_held && (!slips_expected || (forgot > 0 && wasted > 0 && forgot < targets && wasted < targets)),
			"critical slip: intelligence 0 forgets some hard targets' criticals and wastes some on easy prey, never without skill or a charge, "
			"never into the reserve", std::format("{} of {} forgot, {} wasted", forgot, targets, wasted));
	}
}

static void check_critical_config(check_list& checks, const std::filesystem::path& config_dir)
{
	// d-167 (HH-0771): the critical keys are written with their defaults on a first run, read when tuned and range-checked
	const std::filesystem::path dir = config_dir / "brain-check-critical";
	std::error_code ec;
	std::filesystem::remove(dir / "bots.json", ec);
	std::filesystem::create_directories(dir, ec);
	const auto created = load_or_create_config(dir);
	std::string written;
	{
		std::ifstream in(dir / "bots.json", std::ios::binary);
		written.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
	}
	const auto load = [&dir](std::string_view text)
	{
		{
			std::ofstream out(dir / "bots.json", std::ios::binary | std::ios::trunc);
			out << text << '\n';
		}
		return load_or_create_config(dir);
	};
	const hunt_settings defaults;
	bool keys_written = true;
	for (const char* key : {"critical_strikes", "critical_reserve", "critical_kill_seconds", "critical_hp", "critical_risk", "critical_easy_swings",
		"critical_emergency_hp_share"})
	{
		keys_written = keys_written && written.find(std::format("\"{}\"", key)) != std::string::npos;
	}
	const bool created_ok = created && created->hunt.critical_strikes == defaults.critical_strikes && created->hunt.critical_reserve == 1
		&& created->hunt.critical_kill_seconds == 20.0 && created->hunt.critical_hp == 500 && created->hunt.critical_risk == 0.3
		&& created->hunt.critical_easy_swings == 3 && created->hunt.critical_emergency_hp_share == 0.4;
	const auto tuned = load("{\"hunt\": {\"critical_strikes\": false, \"critical_reserve\": 5, \"critical_kill_seconds\": 45.5, \"critical_hp\": 1500, "
		"\"critical_risk\": 0.6, \"critical_easy_swings\": 10, \"critical_emergency_hp_share\": 0.25}}");
	const bool tuned_ok = tuned && !tuned->hunt.critical_strikes && tuned->hunt.critical_reserve == 5 && tuned->hunt.critical_kill_seconds == 45.5
		&& tuned->hunt.critical_hp == 1500 && tuned->hunt.critical_risk == 0.6 && tuned->hunt.critical_easy_swings == 10
		&& tuned->hunt.critical_emergency_hp_share == 0.25;
	const bool bad = load("{\"hunt\": {\"critical_reserve\": -1}}") || load("{\"hunt\": {\"critical_reserve\": 21}}")
		|| load("{\"hunt\": {\"critical_kill_seconds\": -0.5}}") || load("{\"hunt\": {\"critical_kill_seconds\": 600.5}}")
		|| load("{\"hunt\": {\"critical_hp\": -1}}") || load("{\"hunt\": {\"critical_hp\": 100001}}")
		|| load("{\"hunt\": {\"critical_risk\": -0.1}}") || load("{\"hunt\": {\"critical_risk\": 1.1}}")
		|| load("{\"hunt\": {\"critical_easy_swings\": -1}}") || load("{\"hunt\": {\"critical_easy_swings\": 51}}")
		|| load("{\"hunt\": {\"critical_emergency_hp_share\": -0.1}}") || load("{\"hunt\": {\"critical_emergency_hp_share\": 1.1}}");
	checks.expect(created_ok && keys_written && tuned_ok && !bad, "critical config (HH-0771): a first run writes the seven hunt.critical_* keys with "
		"their defaults (on, reserve 1, 20 s, 500 HP, risk 0.3, 3 swings, 0.4), tuned values are read, and each is refused out of its range "
		"(reserve 0..20, 0..600 s, 0..100000 HP, risk 0..1, 0..50 swings, share 0..1)");
	std::filesystem::remove(dir / "bots.json", ec);
	std::filesystem::remove(dir, ec);
}

static void check_probes_balance(check_list& checks, const bot_config& config, const std::filesystem::path& config_dir)
{
	// HH-0776: the P1b balance probes. The server's shop arithmetic, integer for integer (item_manager.cpp:1019-1033, 2657-2682)
	checks.expect(shop_buy_price(100, 10) == 100 && shop_buy_price(100, 50) == 90 && shop_buy_price(100, 300) == 51 && shop_buy_price(100, 0) == 100
		&& shop_buy_floor(100) == 51 && shop_buy_floor(3) == 3 && shop_buy_floor(1) == 1, "balance probes: a purchase costs the price less "
		"(charisma - 10) / 4 percent, never below half the price plus one (100 at CHR 50 costs 90, at CHR 300 51; 3 never drops)");
	checks.expect(shop_sale_price(100, true, false) == 50 && shop_sale_price(101, false, false) == 50 && shop_sale_price(101, true, false) == 50
		&& shop_sale_price(100, true, true) == 25 && shop_sale_price(1, false, false) == 1 && shop_sale_price(0, false, false) == 0
		&& shop_sale_price(5000000, false, false) == 1000000, "balance probes: a sale pays half the price, a traveller a quarter, from 1 to "
		"1,000,000, and nothing for a price of 0");
	bool no_formula_loop = true;
	for (int price = 1; price <= 20000; ++price) no_formula_loop = no_formula_loop && shop_sale_price(price, price % 2 == 0, false) <= shop_buy_floor(price);
	checks.expect(no_formula_loop, "balance probes: no price from 1 to 20000 sells back for more than it costs at the discount cap");
	balance_item plus_item{7, "blade", 100, 400, 2, {200, 300, 400}, {500, 600, 700}};
	checks.expect(balance_numbers(plus_item, 0) == std::pair(100, 400) && balance_numbers(plus_item, 2) == std::pair(300, 600)
		&& balance_numbers(plus_item, 3) == std::pair(100, 400), "balance probes: a +N within plus_max is priced from its plusN columns, one past "
		"it from the plain ones (item.h numbers)");
	// The whole sale formula: wear, an attribute's multiplier share, a stack's total and its hold, the traveller's half
	const sale_item worn{1000, 100, 50, 1, 2, 0, 0};
	checks.expect(shop_sale_total(worn, 1, false) == 1050 && shop_sale_total(worn, 1, true) == 525
		&& shop_sale_total(sale_item{10, 0, 0, 0, 0, 0, 0}, 300, false) == 1500 && shop_sale_total(sale_item{1, 0, 0, 0, 0, 0, 0}, 300, false) == 1
		&& shop_sale_total(sale_item{4000000, 0, 0, 0, 0, 0, 0}, 1, false) == 1000000 && shop_sale_total(sale_item{0, 0, 0, 0, 0, 0, 0}, 1, false) == 0,
		"balance probes: a half-worn item with a critical +2 prefix sells for 250 plus 800 (a traveller half), a stack of 300 at 5 for 1500, "
		"a stack of price-1 items for 1, and a sale is held to 1,000,000");
	balance_tables shop_tables;
	shop_tables.items[7] = plus_item;
	shop_tables.items[50] = balance_item{50, "penny", 1, 0, 0, {}, {}, true};
	shop_tables.shops[1] = {{50, 0}, {7, 0}, {7, 2}, {7, 3}};
	const price_scan shop_scan = find_price_loops(shop_tables);
	checks.expect(shop_scan.entries == 3 && shop_scan.loops.empty() && shop_scan.closest && shop_scan.closest->buy - shop_scan.closest->sale == 0
		&& shop_scan.closest->item_id == 50 && shop_scan.closest->units == 1, "balance probes: shop stock is bought mint at the cap, one unit and a "
		"full stack, and sold back whole; a +N the item cannot be made with is skipped as the loader skips it; no loop, the closest a price-1 "
		"item at break-even", shop_scan.closest ? std::format("{} entries, closest item {} x {} ({} - {})", shop_scan.entries,
		shop_scan.closest->item_id, shop_scan.closest->units, shop_scan.closest->buy, shop_scan.closest->sale) : "none");

	// Loot per kill as the server rolls it: gold 10..20 (30%), else the primary tier (10%), and the secondary tier (5%) always
	balance_tables loot_tables;
	loot_tables.items[7] = plus_item;
	loot_tables.items[50] = balance_item{50, "potion", 100, 0, 0, {}, {}};
	loot_tables.drops[{900, 1}] = {{50, 0, 1, 1, 1}, {hb::shared::item::ItemId::Gold, 0, 1, 0, 0}};
	loot_tables.drops[{900, 2}] = {{7, 2, 1, 1, 1}, {7, 3, 5, 1, 1}};   // +3 is past the blade's plus_max: the loader skips it
	const balance_npc rolled{1, "rolled", 10, 10, 30, 5, 15, 10, 20, 2, 6, 900};
	const auto rolled_loot = estimate_loot(loot_tables, rolled);
	const double rolled_expected = 0.3 * 15.5 + 0.7 * 0.1 * (0.5 * 50 + 0.5 * 15.5) + 0.05 * 150;
	balance_npc guard = rolled;
	guard.type = 21;
	balance_npc no_exp = rolled;
	no_exp.exp_max = 0;
	checks.expect(rolled_loot && std::abs(rolled_loot->gold_per_kill - rolled_expected) < 1e-9 && rolled_loot->tier == 20.0 * 4.0
		&& rolled_loot->top_item == "blade" && std::abs(rolled_loot->top_share - 7.5) < 1e-9 && rolled_loot->gives_exp
		&& !estimate_loot(loot_tables, guard) && estimate_loot(loot_tables, no_exp) && !estimate_loot(loot_tables, no_exp)->gives_exp,
		"balance probes: loot per kill is 30% of the gold roll, 7% of the primary tier (a table's gold takes the monster's range) and 5% of the "
		"secondary, +N priced as made and a row past plus_max left out of the roll; guards drop nothing, a monster with no exp still drops", rolled_loot ? std::format("{:.4f} (want {:.4f})", rolled_loot->gold_per_kill, rolled_expected)
		: "none");
	balance_tables fit_tables;
	for (int i = 1; i <= 12; ++i)
	{
		const int hp = 10 * i * i;
		const int gold = static_cast<int>(std::lround(10.0 * std::sqrt(static_cast<double>(hp) * 3.0)));
		fit_tables.npcs.push_back(balance_npc{i, std::format("monster{}", i), 10, hp, hp, 1, 1, gold, gold, 3, 3, 0});
	}
	fit_tables.npcs.push_back(balance_npc{99, "golden", 10, 250, 250, 1, 1, 10 * 274, 10 * 274, 3, 3, 0});
	const loot_scan fit = find_loot_outliers(fit_tables, 4.0, 10);
	const loot_scan too_few = find_loot_outliers(fit_tables, 4.0, 14);
	checks.expect(fit.monsters == 13 && fit.outliers.size() == 1 && fit.outliers.front().monster.npc_id == 99 && fit.outliers.front().ratio > 4.0
		&& too_few.outliers.empty(), "balance probes: loot is fitted to HP x damage over every monster, only one ten times its tier's fit stands "
		"out, and none is judged below balance_min_monsters", std::format("{} outliers, slope {:.2f}", fit.outliers.size(), fit.slope));

	// 2.20's hourly exp check: a window closes after the window length, a new session starts a new baseline, each bot's fastest window waits
	constexpr bot_time hour = 3600000;
	exp_watch watch;
	watch.note("fast", 1, 1000, 0, hour);
	watch.note("fast", 1, 401000, hour / 2, hour);
	const bool open_window = !watch.pending();
	watch.note("fast", 1, 401000, hour, hour);
	watch.note("fast", 1, 451000, 2 * hour, hour);
	watch.note("slow", 1, 0, 0, hour);
	watch.note("slow", 1, 100000, hour + hour / 6, hour);
	watch.note("dies", 1, 50000, 0, hour);
	watch.note("dies", 1, 40000, hour, hour);
	watch.note("relog", 1, 0, 0, hour);
	watch.note("relog", 2, 900000, hour, hour);
	std::vector<exp_window> windows = watch.take();
	std::sort(windows.begin(), windows.end(), [](const exp_window& a, const exp_window& b) { return a.account < b.account; });
	checks.expect(open_window && windows.size() == 3 && windows[0].account == "dies" && windows[0].gained == -10000 && windows[1].account == "fast"
		&& windows[1].gained == 400000 && windows[1].windows == 2 && windows[1].per_hour == 400000.0 && windows[2].account == "slow"
		&& std::abs(windows[2].per_hour - 100000.0 * 60.0 / 70.0) < 1e-6 && !watch.pending(), "balance probes: exp windows close after the "
		"window (rate per hour over the time taken), keep each bot's fastest, count a death's loss, and a relog starts a new baseline");

	// The schedule: inert unconfigured, one claim per slot for the host, the exp check waits for a closed window or twice the window
	balance_watch& host = balance_scans();
	host.reset();
	host.note_exp("idle", 1, 0, 0);
	const bool inert = !host.due("shop.price_loop", 0) && !host.exp().pending();
	exploit_settings settings;
	settings.probe_interval_seconds = 5;
	constexpr bot_time start = 0;   // one fake clock for configure, tick and the runners below (the probes never read the wall clock)
	host.configure(resolve_config_path(config_dir, config.world.world_db), settings, start);
	const bot_time scan_ms = static_cast<bot_time>(settings.balance_scan_minutes) * 60000;
	const bot_time window_ms = static_cast<bot_time>(settings.hourly_exp_window_minutes) * 60000;
	const bool first_due = host.due("shop.price_loop", start) && !host.due("balance.hourly_exp", start)
		&& host.due("balance.hourly_exp", start + 2 * window_ms);
	host.claim("balance.loot_value", start);
	const bool claimed = !host.due("balance.loot_value", start + scan_ms - 1) && host.due("balance.loot_value", start + scan_ms);
	host.claim("balance.loot_value", start - scan_ms);   // due again for the runner below
	checks.expect(inert && first_due && claimed, "balance probes: unconfigured nothing is due and no exp is kept; configured, the scans are due at "
		"once, a claim holds the slot for balance_scan_minutes, and the exp check waits for a closed window or twice the window");

	// The probes end to end through the runner: registered, never sending, fenced by the gate, findings filed as balance reports
	class balance_link final : public probe_link
	{
	public:
		explicit balance_link(std::string account) : m_account(std::move(account)) {}
		std::string_view account() const override { return m_account; }
		bool probes_allowed() const override { return allowed; }
		bool send(std::span<const char>) override
		{
			++sent;
			return allowed;
		}
		const bot_character& character() const override { return stats; }
		std::string_view map() const override { return "aresden"; }
		tile_pos position() const override { return {100, 100}; }
		int placements() const override { return 0; }
		std::optional<bot_time> last_hp_drop_ms() const override { return std::nullopt; }
		std::vector<const seen_entity*> npcs() const override { return {}; }
		const std::vector<ground_item>* items_at(tile_pos) const override { return nullptr; }
		std::uint16_t own_id() const override { return 1; }
		std::optional<std::uint16_t> dead_npc() const override { return std::nullopt; }
		int base_stat() const override { return 10; }
		std::optional<int> creation_points() const override { return 10; }

		bool allowed = true;
		int sent = 0;
		bot_character stats;

	private:
		std::string m_account;
	};
	std::set<std::string, std::less<>> live_ids;
	for (const auto& one : make_live_probes(settings)) live_ids.insert(std::string(one->id()));
	const bool registered = live_ids.contains("shop.price_loop") && live_ids.contains("balance.loot_value") && live_ids.contains("balance.hourly_exp");

	const std::filesystem::path dir = config_dir / "brain-check-balance";
	std::error_code ec;
	std::filesystem::remove_all(dir, ec);
	std::filesystem::create_directories(dir, ec);
	report_settings book_settings;
	book_settings.thought_lines = 0;
	reports().configure(book_settings, dir);
	const auto make_runner = [&settings]
	{
		std::vector<std::unique_ptr<probe>> probes;
		add_balance_probes(probes, settings);
		return probe_runner(settings, std::move(probes));
	};
	probe_board board(settings);
	// As the population does: tick the host's clock, then drive the runner with the same now
	const auto drive = [&host, &board](probe_runner& subject, balance_link& link, bot_time at)
	{
		host.tick(at);
		subject.update(link, board, at);
	};
	balance_link shut("bot-000901");
	shut.allowed = false;
	probe_runner shut_runner = make_runner();
	drive(shut_runner, shut, 0);
	const bool fenced = !shut_runner.in_flight() && shut_runner.tallies().empty();

	balance_link finder("bot-000902");
	probe_runner runner = make_runner();
	for (const bot_time at : {bot_time{0}, bot_time{10}, bot_time{6000}, bot_time{6010}}) drive(runner, finder, at);
	// Claimed at the runner's now, not the wall clock: the next price scan is due a scan after 0, the loot scan a scan after 6000
	const bool claimed_at_runner = !host.due("shop.price_loop", scan_ms - 1) && host.due("shop.price_loop", scan_ms)
		&& !host.due("balance.loot_value", 6000 + scan_ms - 1) && host.due("balance.loot_value", 6000 + scan_ms);
	balance_link other("bot-000903");
	probe_runner other_runner = make_runner();
	drive(other_runner, other, 0);
	const auto verdicts = [](const probe_runner& subject, std::string_view id, probe_verdict::type verdict)
	{
		const auto found = subject.tallies().find(id);
		return found == subject.tallies().end() ? 0 : found->second.by_verdict[verdict];
	};
	const auto tables = read_balance_tables(host.world_db());
	const price_scan prices = tables ? find_price_loops(*tables) : price_scan{};
	const loot_scan loot = tables ? find_loot_outliers(*tables, settings.balance_outlier_ratio, settings.balance_min_monsters) : loot_scan{};
	const probe_verdict::type loot_verdict = loot.outliers.empty() && loot.no_exp.empty() ? probe_verdict::refused : probe_verdict::inconclusive;
	const bool scans_ran = tables && prices.entries > 0 && prices.loops.empty() && verdicts(runner, "shop.price_loop", probe_verdict::refused) == 1
		&& verdicts(runner, "balance.loot_value", loot_verdict) == 1 && claimed_at_runner && !other_runner.in_flight() && other_runner.tallies().empty();

	// Two bots' closed windows: the one over hourly_exp_flag is filed as that bot
	host.note_exp("bot-000777", 1, 0, 0);
	host.note_exp("bot-000777", 1, 400000, window_ms);
	host.note_exp("bot-000778", 1, 0, 0);
	host.note_exp("bot-000778", 1, 1000, window_ms);
	probe_runner exp_runner = make_runner();
	balance_link exp_finder("bot-000904");
	drive(exp_runner, exp_finder, 0);
	drive(exp_runner, exp_finder, 10);
	reports().flush();
	int loot_files = 0;
	int no_exp_files = 0;
	int exp_files = 0;
	int other_files = 0;
	for (std::filesystem::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec))
	{
		if (!it->is_regular_file()) continue;
		const std::string name = it->path().filename().string();
		if (name.starts_with("balance-balance_loot_value-")) ++loot_files;
		else if (name.starts_with("balance-balance_loot_no_exp-")) ++no_exp_files;
		else if (name.starts_with("balance-balance_hourly_exp-")) ++exp_files;
		else ++other_files;
	}
	const bool filed = verdicts(exp_runner, "balance.hourly_exp", probe_verdict::inconclusive) == 1 && exp_files == 1
		&& loot_files == static_cast<int>(loot.outliers.size()) && no_exp_files == (loot.no_exp.empty() ? 0 : 1) && other_files == 0;
	checks.expect(registered && fenced && scans_ran && filed && shut.sent + finder.sent + other.sent + exp_finder.sent == 0, "balance probes: "
		"make_live_probes registers all three; with the gate shut none starts; a finder runs the due scans once for the host, claimed at the "
		"runner's now (the next finder finds none due), and sends nothing; world.db has no price loop; loot outliers, the monsters with loot but "
		"no exp (one report) and the bot over the hourly flag are filed as balance reports", std::format("{} stocked items, {} monsters fitted, "
		"{} loot outlier(s){}, {} with loot but no exp; files: {} loot, {} no exp, {} exp, {} other", prices.entries, loot.monsters,
		loot.outliers.size(), loot.outliers.empty() ? "" : std::format(" (first {} at {:.1f}x)", loot.outliers.front().monster.name,
		loot.outliers.front().ratio), loot.no_exp.size(), loot_files, no_exp_files, exp_files, other_files));
	reports().close();
	reports().reset();
	std::filesystem::remove_all(dir, ec);
	host.reset();

	// d-167: the five keys are written with their defaults, read when tuned and refused out of range
	const std::filesystem::path keys_dir = config_dir / "brain-check-balance-config";
	std::filesystem::remove_all(keys_dir, ec);
	std::filesystem::create_directories(keys_dir, ec);
	const auto created = load_or_create_config(keys_dir);
	std::string written;
	{
		std::ifstream in(keys_dir / "bots.json", std::ios::binary);
		written.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
	}
	const auto load = [&keys_dir](std::string_view text)
	{
		std::ofstream(keys_dir / "bots.json", std::ios::binary | std::ios::trunc) << text << '\n';
		return load_or_create_config(keys_dir);
	};
	bool keys_written = true;
	for (const char* key : {"balance_scan_minutes", "balance_outlier_ratio", "balance_min_monsters", "hourly_exp_flag", "hourly_exp_window_minutes"})
	{
		keys_written = keys_written && written.find(std::format("\"{}\"", key)) != std::string::npos;
	}
	const bool defaults_ok = created && created->exploit.balance_scan_minutes == 60 && created->exploit.balance_outlier_ratio == 4.0
		&& created->exploit.balance_min_monsters == 10 && created->exploit.hourly_exp_flag == 300000 && created->exploit.hourly_exp_window_minutes == 60;
	const auto tuned = load("{\"exploit\": {\"balance_scan_minutes\": 15, \"balance_outlier_ratio\": 6.5, \"balance_min_monsters\": 20, "
		"\"hourly_exp_flag\": 150000, \"hourly_exp_window_minutes\": 30}}");
	const bool tuned_ok = tuned && tuned->exploit.balance_scan_minutes == 15 && tuned->exploit.balance_outlier_ratio == 6.5
		&& tuned->exploit.balance_min_monsters == 20 && tuned->exploit.hourly_exp_flag == 150000 && tuned->exploit.hourly_exp_window_minutes == 30;
	const bool bad = load("{\"exploit\": {\"balance_scan_minutes\": 4}}") || load("{\"exploit\": {\"balance_scan_minutes\": 1441}}")
		|| load("{\"exploit\": {\"balance_outlier_ratio\": 1.4}}") || load("{\"exploit\": {\"balance_outlier_ratio\": 100.5}}")
		|| load("{\"exploit\": {\"balance_min_monsters\": 2}}") || load("{\"exploit\": {\"balance_min_monsters\": 10001}}")
		|| load("{\"exploit\": {\"hourly_exp_flag\": 999}}") || load("{\"exploit\": {\"hourly_exp_flag\": 100000001}}")
		|| load("{\"exploit\": {\"hourly_exp_window_minutes\": 29}}") || load("{\"exploit\": {\"hourly_exp_window_minutes\": 1441}}");
	checks.expect(keys_written && defaults_ok && tuned_ok && !bad, "balance config (HH-0776): a first run writes the five balance keys (60 min, "
		"4x, 10 monsters, 300000 exp an hour over 60 min), tuned values are read, and each is refused out of its range (5..1440 min, 1.5..100, "
		"3..10000, 1000..100000000, 30..1440 min)");
	std::filesystem::remove_all(keys_dir, ec);
}

/// <summary>The P3 single-bot probes (HH-0781, bot_exploit_probes_faction.h): each against an honest server and a broken one, and the keys.</summary>
static void check_probes_faction(check_list& checks, const std::filesystem::path& config_dir);

/// <summary>HH-0788, the threat memory (bot_threat.h): the step time loads; a mark walking at the bot gives a contact time and one walking
/// away none; the hunt's prey rule and the gate-dropped hunt; the brain's feed keeps marks across maps and judges nothing lethal before the
/// character is known, the same whatever its seed; a move's dir and the tile delta agree; it expires after risk.sight_memory_seconds; the
/// cap drops the harmless first; the view's feed, a death or a corpse; the route zones and the flight legs' shuns it gives.</summary>
static void check_threat_memory(check_list& checks, const game_data& data, const bot_config& config, const std::filesystem::path& config_dir)
{
	const npc_info* helhound = data.npc(14);
	checks.expect(helhound && helhound->action_time == 900 && helhound->hit_ratio == 170 && threat_reach(*helhound) == spell_reach_tiles,
		"threat memory (HH-0788): npc_configs action_time and hit_ratio load (the helhound steps every 900 ms, hit ratio 170) and a caster's "
		"reach is its spell's 9 tiles");
	if (!helhound) return;
	const risk_settings rules;   // the defaults, whatever the run folder tunes
	const bot_time step = helhound->action_time;
	const int reach = threat_reach(*helhound);
	const tile_pos self{100, 100};
	const auto sight = [&](std::uint16_t id, tile_pos tile, std::uint8_t dir, bool lethal = true, std::uint32_t life = 0, bool gated = false)
	{
		return threat_sight{id, life, 14, tile, dir, 0, step, reach, {lethal, gated}};
	};

	// Walking at the bot (west, dir 7) from 15 tiles: in reach after 6 steps, 5.4 s; walking away (east, dir 3) and standing off: none
	threat_memory coming;
	coming.observe("2ndmiddle", sight(20001, {116, 100}, 0), 1000, rules);
	coming.observe("2ndmiddle", sight(20001, {115, 100}, 7), 1900, rules);
	const threat_mark* at_bot = coming.find("2ndmiddle", 20001);
	threat_memory going;
	going.observe("2ndmiddle", sight(20002, {114, 100}, 0), 1000, rules);
	going.observe("2ndmiddle", sight(20002, {115, 100}, 3), 1900, rules);
	const threat_mark* away = going.find("2ndmiddle", 20002);
	threat_memory standing;
	standing.observe("2ndmiddle", sight(20003, {115, 100}, 0), 1000, rules);
	standing.observe("2ndmiddle", sight(20003, {105, 100}, 0), 1900, rules);
	standing.observe("2ndmiddle", sight(20003, {105, 100}, 0), 1900 + rules.standing_steps * step + 1, rules);
	const threat_mark* stood = standing.find("2ndmiddle", 20003);
	const auto eta = at_bot ? contact_eta(*at_bot, self, 1900, step, reach, rules.predict_max_steps) : std::nullopt;
	const bool etas = at_bot && eta && std::abs(*eta - 5.4) < 1e-9 && away && !contact_eta(*away, self, 1900, step, reach, rules.predict_max_steps)
		&& stood && stood->heading == tile_pos{} && contact_eta(*stood, self, 1900 + 3 * step, step, reach, rules.predict_max_steps) == 0.0
		&& !contact_eta(*stood, {80, 100}, 1900 + 3 * step, step, reach, rules.predict_max_steps)
		&& !contact_eta(*at_bot, {100, 80}, 1900, step, reach, rules.predict_max_steps)
		&& predicted_tile(*at_bot, 1900 + 3 * step, step, rules.predict_max_steps) == tile_pos{112, 100}
		&& predicted_tile(*at_bot, 1900 + 100000, step, rules.predict_max_steps) == tile_pos{109, 100}
		&& predicted_tile(*stood, 1900 + 100000, step, rules.predict_max_steps) == tile_pos{105, 100};
	checks.expect(etas, "threat memory (HH-0788): a helhound walking at the bot from 15 tiles reaches its 9 tiles in 5.4 s; one walking away, "
		"one standing off and one passing by give none; one that stood standing_steps step times loses its heading; a mark out of sight walks "
		"on at most predict_max_steps", eta ? std::format("eta {:.2f} s", *eta) : std::string("no eta"));

	// The scan's prey rule (hunt_task::scan, closes_on_prey): prey 10 tiles from the helhound is reached in one step (0.9 s): refused for
	// any fight within the 4 s margin, taken past it; never for the mark itself or on another map. A mark lethal by the prey gate alone
	// counts in a gated hunt and not in one that dropped the gate (its route zones likewise)
	risk_settings no_margin = rules;
	no_margin.contact_margin_seconds = 0.0;
	threat_memory gated_only;
	gated_only.observe("2ndmiddle", sight(20011, {116, 100}, 0, true, 0, true), 1000, rules);
	gated_only.observe("2ndmiddle", sight(20011, {115, 100}, 7, true, 0, true), 1900, rules);
	const bool prey_rule = coming.closes_on_prey("2ndmiddle", {105, 100}, 0, 1900, 0.0, rules, false) == at_bot
		&& coming.closes_on_prey("2ndmiddle", {105, 100}, 0, 1900, 1.0, no_margin, false) == at_bot
		&& !coming.closes_on_prey("2ndmiddle", {105, 100}, 0, 1900, 0.5, no_margin, false)
		&& !coming.closes_on_prey("2ndmiddle", {105, 100}, 20001, 1900, 0.0, rules, false)
		&& !coming.closes_on_prey("middleland", {105, 100}, 0, 1900, 0.0, rules, false)
		&& coming.closes_on_prey("2ndmiddle", {105, 100}, 0, 1900, 0.0, rules, true) == at_bot;
	const bool gate_rule = gated_only.closes_on_prey("2ndmiddle", {105, 100}, 0, 1900, 0.0, rules, false) != nullptr
		&& !gated_only.closes_on_prey("2ndmiddle", {105, 100}, 0, 1900, 0.0, rules, true)
		&& gated_only.predicted_lethal("2ndmiddle", 1900, rules.predict_max_steps, false).size() == 1
		&& gated_only.predicted_lethal("2ndmiddle", 1900, rules.predict_max_steps, true).empty();
	checks.expect(prey_rule && gate_rule, "threat memory (HH-0788): the hunt refuses prey a lethal mark would reach within the fight plus "
		"contact_margin_seconds, not past it, never for the mark itself; with the prey gate dropped (bot_spots.cpp, set_prey_gate) a kind "
		"lethal by the gate alone neither blocks prey nor rounds walks, a lethal one still does");

	// The view's feed (threat_memory::feed): every monster in view is marked as judged, a town NPC (no exp) is not; a corpse come into view
	// (it died out of sight) and a death seen drop their marks
	constexpr std::uint16_t own_id = 7;
	const auto creature = [](hb::net::entity_op::type op, std::uint16_t id, tile_pos at, std::uint8_t dir)
	{
		hb::net::entity_entry e;
		e.op = op;
		e.dir = dir;
		e.kind = hb::shared::entity_kind::creature;
		e.object_id = id;
		e.pos = {static_cast<std::int16_t>(at.x), static_cast<std::int16_t>(at.y)};
		return e;
	};
	const auto appear = [&](std::uint16_t id, tile_pos at, int config_id, bool dead = false)
	{
		hb::net::entity_entry e = creature(hb::net::entity_op::appear, id, at, 0);
		e.has_body = true;
		e.creature_body.config_id = static_cast<std::int16_t>(config_id);
		e.creature_body.dead = dead ? 1 : 0;
		return e;
	};
	const auto apply = [](world_view& view, const std::vector<hb::net::entity_entry>& entries)
	{
		std::vector<char> message;
		hb::net::PacketHeader header{};
		header.msg_id = hb::shared::net::MsgId::EntityUpdates;
		header.msg_type = static_cast<std::uint16_t>(entries.size());
		append(message, header);
		for (const auto& e : entries)
		{
			hb::net::entity_entry_bytes bytes{};
			const std::size_t used = hb::net::encode_entity_entry(e, bytes);
			message.insert(message.end(), bytes.begin(), bytes.begin() + used);
		}
		view.apply_entity_updates(message.data(), message.size());
	};
	int town_npc = -1;
	for (const auto& [id, npc] : data.npcs())
	{
		if (npc.exp_max <= 0 && npc.hp_max > 0)
		{
			town_npc = id;
			break;
		}
	}
	const auto hound_lethal = [](int config_id) { return threat_judgement{config_id == 14, false}; };
	world_view fed_view;
	fed_view.reset(own_id, self);
	apply(fed_view, {appear(20021, {120, 100}, 14), appear(20022, {104, 100}, 0), appear(20023, {102, 102}, std::max(town_npc, 0))});
	threat_memory fed;
	fed.feed("2ndmiddle", fed_view, data, hound_lethal, rules, 1000);
	const threat_mark* fed_hound = fed.find("2ndmiddle", 20021);
	const threat_mark* fed_slime = fed.find("2ndmiddle", 20022);
	const bool marked = town_npc >= 0 && fed_hound && fed_hound->lethal && fed_hound->config_id == 14 && fed_hound->step_ms == step
		&& fed_slime && !fed_slime->lethal && !fed.find("2ndmiddle", 20023) && fed.marks().size() == 2;
	apply(fed_view, {creature(hb::net::entity_op::leave, 20021, {120, 100}, 0)});
	fed.feed("2ndmiddle", fed_view, data, hound_lethal, rules, 2000);
	const bool out_of_sight_kept = fed.find("2ndmiddle", 20021) != nullptr;
	apply(fed_view, {appear(20021, {125, 100}, 14, true), creature(hb::net::entity_op::dying, 20022, {104, 100}, 0)});
	fed.feed("2ndmiddle", fed_view, data, hound_lethal, rules, 3000);
	const bool dead_dropped = !fed.find("2ndmiddle", 20021) && !fed.find("2ndmiddle", 20022);
	checks.expect(marked && out_of_sight_kept && dead_dropped, "threat memory (HH-0788): the feed marks every monster in view as judged "
		"(the helhound lethal with its 900 ms step, a slime not) and no town NPC; a mark gone out of sight is kept; a corpse come into view (it "
		"died out of sight) and a dying seen drop their marks", std::format("town npc {}", town_npc));

	// Should be visible but is not (HH-0791 review): a standing helhound 8 tiles off that is gone from the view is dropped once the bot has
	// been on the map exit_sight_ms (it left or died unseen); one that walked out east is kept (its predicted tile is past the view's
	// edge), and right after a map change nothing is dropped while the view fills
	world_view gone_view;
	gone_view.reset(own_id, self);
	apply(gone_view, {appear(20041, {108, 100}, 14), appear(20042, {111, 100}, 14)});
	threat_memory gone;
	gone.feed("2ndmiddle", gone_view, data, hound_lethal, rules, 1000);
	apply(gone_view, {creature(hb::net::entity_op::move, 20042, {112, 100}, 3)});
	gone.feed("2ndmiddle", gone_view, data, hound_lethal, rules, 1900);
	apply(gone_view, {creature(hb::net::entity_op::leave, 20041, {108, 100}, 0), creature(hb::net::entity_op::leave, 20042, {112, 100}, 0)});
	threat_memory early = gone;
	early.feed("middleland", gone_view, data, hound_lethal, rules, 2000);   // a door away and back: 2ndmiddle's feeds begin again
	early.feed("2ndmiddle", gone_view, data, hound_lethal, rules, 1000 + rules.exit_sight_ms + 1000);
	gone.feed("2ndmiddle", gone_view, data, hound_lethal, rules, 1000 + rules.exit_sight_ms + 1000);
	const bool absent_ok = !gone.find("2ndmiddle", 20041) && gone.find("2ndmiddle", 20042) && early.find("2ndmiddle", 20041)
		&& in_sight({111, 107}, self) && !in_sight({112, 100}, self) && !in_sight({100, 108}, self);
	checks.expect(absent_ok, "threat memory (HH-0791): a mark the view should show (strictly inside hb::shared::view's range) but does not is "
		"dropped once the bot has been on the map exit_sight_ms; one whose predicted tile is past the view's edge is kept; nothing goes on "
		"another map's first feeds");

	// The brain's memory across maps (bot_brain::update_threats, update_hazards' feed): fed on 2ndmiddle, then on middleland after a door
	// (the world view is reset as the session resets it), then back: the 2ndmiddle marks are there. It is the brain's, which every task
	// (the hunt, the escape that replaces it) reads; no task holds a copy (hunt_task's sightings are gone). Before the character is known
	// nothing is lethal, and two brains with different seeds feed the same marks: no draw changes what is remembered
	const std::filesystem::path brain_dir = config_dir / "brain-check-threat";
	const std::filesystem::path other_dir = config_dir / "brain-check-threat-2";
	std::error_code ec;
	std::filesystem::remove_all(brain_dir, ec);
	std::filesystem::remove_all(other_dir, ec);
	bool brain_keeps = false;
	bool same_marks = false;
	std::string brain_detail;
	{
		bot_brain brain("brain-check-threat", 1, config, data, brain_dir);
		bot_brain other("brain-check-threat-2", 2, config, data, other_dir);
		bot_character unknown;
		bot_character stats_in = unknown;
		stats_in.level = 40;
		stats_in.max_hp = 300;
		world_view door_view;
		const auto feed_both = [&](const bot_character& character, std::string_view map, bot_time now)
		{
			brain.update_threats(character, 1000, door_view, map, now);
			other.update_threats(character, 1000, door_view, map, now);
		};
		door_view.reset(own_id, self);
		apply(door_view, {appear(20031, {120, 100}, 14), appear(20032, {110, 100}, 0)});
		feed_both(unknown, "2ndmiddle", 1000);
		apply(door_view, {creature(hb::net::entity_op::move, 20031, {119, 100}, 7)});
		feed_both(stats_in, "2ndmiddle", 1900);
		door_view.reset(own_id, {50, 50});
		apply(door_view, {appear(20033, {55, 50}, 0)});
		feed_both(stats_in, "middleland", 30000);
		door_view.reset(own_id, self);
		feed_both(stats_in, "2ndmiddle", 60000);
		const threat_mark* hound = std::as_const(brain).threats().find("2ndmiddle", 20031);
		const bool none_lethal = std::ranges::none_of(std::as_const(brain).threats().marks(), [](const threat_mark& mark) { return mark.lethal; });
		brain_keeps = hound && hound->heading == tile_pos{-1, 0} && hound->tile == tile_pos{119, 100} && none_lethal
			&& std::as_const(brain).threats().find("2ndmiddle", 20032) && std::as_const(brain).threats().find("middleland", 20033)
			&& std::as_const(brain).threats().marks().size() == 3;
		brain_detail = std::format("{} marks, hound {}, heading {},{}, tile {},{}, none lethal {}", std::as_const(brain).threats().marks().size(),
			hound != nullptr, hound ? hound->heading.x : 9, hound ? hound->heading.y : 9, hound ? hound->tile.x : 0, hound ? hound->tile.y : 0,
			none_lethal);
		for (const threat_mark& mark : std::as_const(brain).threats().marks()) brain_detail += std::format(" [{} {}]", mark.map, mark.id);
		const auto& mine = std::as_const(brain).threats().marks();
		const auto& theirs = std::as_const(other).threats().marks();
		same_marks = mine.size() == theirs.size() && std::equal(mine.begin(), mine.end(), theirs.begin(), [](const threat_mark& a, const threat_mark& b)
		{
			return a.id == b.id && a.map == b.map && a.tile == b.tile && a.heading == b.heading && a.lethal == b.lethal && a.gated == b.gated
				&& a.last_seen_ms == b.last_seen_ms;
		});
	}
	std::filesystem::remove_all(brain_dir, ec);
	std::filesystem::remove_all(other_dir, ec);
	threat_memory trip;
	trip.observe("2ndmiddle", sight(20004, {120, 130}, 0), 10000, rules);
	const bot_time memory_ms = static_cast<bot_time>(rules.sight_memory_seconds) * 1000;
	trip.forget(rules, 10000 + memory_ms - 1);
	const bool not_yet = trip.find("2ndmiddle", 20004) != nullptr;
	trip.forget(rules, 10000 + memory_ms);
	const bool expired = !trip.find("2ndmiddle", 20004);
	checks.expect(brain_keeps && same_marks && not_yet && expired, "threat memory (HH-0788): the brain's marks survive a door's round trip "
		"(2ndmiddle -> middleland -> 2ndmiddle, the view reset each time), heading included; nothing is lethal before the character is known; "
		"two brains with different seeds remember the same; a mark expires sight_memory_seconds after it was last seen, not before",
		std::format("{}; same {}, expiry {} {}", brain_detail, same_marks, not_yet, expired));

	// A move's dir and the tile delta agree: the world view keeps a move's dir, a stop clears it; the memory reads the same heading either way
	constexpr std::uint16_t walker_id = 10031;
	const tile_pos start{150, 127};
	bool every_dir = true;
	for (std::uint8_t dir = 1; dir <= 8; ++dir)
	{
		const tile_pos step_to{start.x + heading_of_dir(dir).x, start.y + heading_of_dir(dir).y};
		every_dir = every_dir && heading_of_step(start, step_to) == heading_of_dir(dir) && heading_of_dir(dir) != tile_pos{};
	}
	world_view view;
	view.reset(own_id, self);
	apply(view, {creature(hb::net::entity_op::stop, walker_id, start, 5)});
	const seen_entity* walker = view.find(walker_id);
	const bool stop_no_dir = walker && walker->dir == 0;
	const tile_pos east{start.x + 1, start.y};
	apply(view, {creature(hb::net::entity_op::move, walker_id, east, 3)});
	walker = view.find(walker_id);
	const bool move_dir = walker && walker->dir == 3 && walker->tile == east && heading_of_dir(walker->dir) == heading_of_step(start, east);
	threat_memory by_dir;
	threat_memory by_delta;
	by_dir.observe("aresden", sight(walker_id, start, 0), 1000, rules);
	by_delta.observe("aresden", sight(walker_id, start, 0), 1000, rules);
	by_dir.observe("aresden", sight(walker_id, east, walker ? walker->dir : 0), 1900, rules);
	by_delta.observe("aresden", sight(walker_id, east, 0), 1900, rules);
	const threat_mark* from_dir = by_dir.find("aresden", walker_id);
	const threat_mark* from_delta = by_delta.find("aresden", walker_id);
	apply(view, {creature(hb::net::entity_op::stop, walker_id, east, 3)});
	walker = view.find(walker_id);
	const bool stop_clears = walker && walker->dir == 0;
	const bool agree = from_dir && from_delta && from_dir->heading == from_delta->heading && from_dir->heading == tile_pos{1, 0}
		&& from_dir->previous == start;
	checks.expect(every_dir && stop_no_dir && move_dir && stop_clears && agree, "threat memory (HH-0788): each of the 8 directions is the step "
		"its tile delta takes; the world view keeps a move's dir (a stop's facing is no heading and clears it); a mark's heading from the dir "
		"and from the tile delta agree");

	// The cap drops the harmless first, then the oldest; a reused id is another monster
	risk_settings capped = rules;
	capped.max_marks = 2;
	threat_memory full;
	full.observe("2ndmiddle", sight(1, {10, 10}, 0, true), 1000, rules);
	full.observe("2ndmiddle", sight(2, {20, 20}, 0, false), 2000, rules);
	full.observe("2ndmiddle", sight(3, {30, 30}, 0, true), 3000, rules);
	full.forget(capped, 3000);
	const bool cap_ok = full.marks().size() == 2 && full.find("2ndmiddle", 1) && !full.find("2ndmiddle", 2) && full.find("2ndmiddle", 3);
	full.observe("2ndmiddle", sight(3, {31, 30}, 0, false, 1), 4000, rules);
	const threat_mark* reborn = full.find("2ndmiddle", 3);
	const bool reused = reborn && reborn->life == 1 && !reborn->lethal && reborn->first_seen_ms == 4000 && full.marks().size() == 2;
	checks.expect(cap_ok && reused, "threat memory (HH-0788): past max_marks the harmless mark goes before the lethal ones; an id seen with "
		"another life is a new mark");

	// The wider route zones (refresh_route_dangers): a lethal mark the bot would not refuse (it out-hits it) still gets a sighting zone
	// route_shun_sight_tiles round where it is predicted to be; no spawn area for a kind not refused; a gated mark none in a gate-dropped hunt
	travel_settings travel = config.travel;
	travel.route_shun = true;
	travel.route_shun_sight_tiles = 9;
	travel.route_shun_killer_min_danger = 0.0;
	const auto never_refused = [](int) { return false; };
	const std::vector<tile_pos> predicted = coming.predicted_lethal("2ndmiddle", 1900 + 2 * step, rules.predict_max_steps, false);
	const std::vector<danger_zone> zones = route_danger_zones(travel, data, "2ndmiddle", 40, never_refused, nullptr, 0.0, predicted);
	const std::vector<danger_zone> gated_zones = route_danger_zones(travel, data, "2ndmiddle", 40, never_refused, nullptr, 0.0,
		gated_only.predicted_lethal("2ndmiddle", 1900, rules.predict_max_steps, true));
	const bool route_zones = predicted.size() == 1 && predicted[0] == tile_pos{113, 100} && zones.size() == 1
		&& zones[0].kind == zone_kind::sighting && zones[0].x0 == 104 && zones[0].x1 == 122 && zones[0].y0 == 91 && zones[0].y1 == 109
		&& gated_zones.empty();
	checks.expect(route_zones, "threat memory (HH-0788): a lethal mark walking on gets a sighting zone of route_shun_sight_tiles round its "
		"predicted tile (113,100 after 2 steps) though its kind is not refused, and no spawn area; a gated mark none with the gate dropped",
		std::format("{} zones", zones.size()));

	// The flight legs (survival_task::shunned_monsters, lethal_leg_shuns): a lethal mark out of view is shunned where it is predicted to be,
	// its target search range (7) as radius; one in view standing is left to the view's count; none whose radius already holds the bot;
	// a harmless mark never
	threat_memory legs;
	legs.observe("2ndmiddle", sight(40001, {131, 100}, 0), 1000, rules);
	legs.observe("2ndmiddle", sight(40001, {130, 100}, 7), 1900, rules);           // walking west, out of view below
	legs.observe("2ndmiddle", sight(40002, {100, 130}, 0), 1900, rules);           // standing, in view below
	legs.observe("2ndmiddle", sight(40003, {104, 104}, 0), 1900, rules);           // within 7 of the bot
	legs.observe("2ndmiddle", sight(40004, {60, 60}, 0, false), 1900, rules);      // harmless
	const auto in_view = [](std::uint16_t id) { return id == 40002; };
	const std::vector<leg_shun> shuns = lethal_leg_shuns(legs, "2ndmiddle", data, self, 9, in_view, rules, 1900 + 3 * step);
	const bool legs_ok = shuns.size() == 1 && shuns[0].tile == tile_pos{127, 100} && shuns[0].radius == helhound->target_search_range
		&& lethal_leg_shuns(legs, "middleland", data, self, 9, in_view, rules, 1900).empty()
		&& lethal_leg_shuns(legs, "2ndmiddle", data, self, 3, in_view, rules, 1900 + 3 * step).at(0).radius == 3;
	checks.expect(legs_ok, "threat memory (HH-0788): a flight leg shuns a lethal mark out of view where it is predicted to be (127,100 after "
		"3 steps), radius its search range capped by leg_shun_max_tiles; not one standing in view (the view's own count), one already on "
		"the bot, a harmless one or one on another map", std::format("{} shuns", shuns.size()));
}

/// <summary>HH-0791, exit discipline (bot_threat.h): a helhound closing at 11 tiles with the lock down reads the recall before it is in
/// reach; with no scroll a door 20 tiles off is run for now; the lock up makes the door the quicker; one walking away keeps the bot; a hurt
/// bot leaves when the run out would cost more than its reserve; a farm with no lethal mark never leaves in an hour of refreshes.</summary>
static void check_exit_discipline(check_list& checks, const game_data& data, const bot_config& config)
{
	const npc_info* helhound = data.npc(14);
	checks.expect(helhound != nullptr, "exit discipline (HH-0791): the helhound (npc 14) loads");
	if (!helhound) return;
	const risk_settings rules;   // the defaults, whatever the run folder tunes
	const bot_time step = helhound->action_time;
	const int reach = threat_reach(*helhound);
	const tile_pos self{100, 100};
	const bot_time run_step = config.movement.run_step_interval_ms;
	const auto sight = [&](std::uint16_t id, tile_pos tile, std::uint8_t dir, bool lethal = true, bool gated = false)
	{
		return threat_sight{id, 0, 14, tile, dir, 0, step, reach, {lethal, gated}};
	};
	const double rate = mark_damage_rate(*helhound, nullptr, rules.learned_hit_samples);
	const auto rate_of = [rate](const threat_mark&) { return rate; };
	const auto threats_of = [&](const threat_memory& memory, std::optional<tile_pos> exit_tile, bot_time now, bool gate_dropped = false)
	{
		return exit_threats(memory, "2ndmiddle", self, exit_tile, now, rules, gate_dropped, rate_of);
	};
	const auto options = [&](bool scroll, bot_time lock_left, std::optional<int> door)
	{
		return exit_options{scroll, lock_left, rules.recall_read_ms, door, run_step, rules.exit_door_max_tiles};
	};

	// Closing from 11 tiles (west, dir 7): in its 9 tiles after 2 steps, 1.8 s. The lock down and a scroll held: the recall (1.5 s) is
	// the plan, and it is read now, before the mark is in reach; a supply leave one door deep reads none, a risk leave does
	threat_memory closing;
	closing.observe("2ndmiddle", sight(30001, {112, 100}, 0), 1000, rules);
	closing.observe("2ndmiddle", sight(30001, {111, 100}, 7), 1900, rules);
	const exit_plan by_recall = plan_exit(options(true, 0, 25));
	const std::vector<exit_threat> coming = threats_of(closing, std::nullopt, 1900);
	const exit_verdict recall_now = exit_check(300, coming, by_recall, rules);
	travel_settings one_deep = config.travel;
	one_deep.deep_free_doors = 1;
	one_deep.deep_recall_on_leave = true;
	const bool recall_ok = by_recall.way == exit_way::recall && std::abs(by_recall.exit_seconds - rules.recall_read_ms / 1000.0) < 1e-9
		&& coming.size() == 1 && std::abs(coming[0].eta - 1.8) < 1e-9 && recall_now.leave && recall_now.why == "contact coming"
		&& recall_now.mark == 30001 && by_recall.exit_seconds < coming[0].eta
		&& reads_leaving_recall(true, 1, one_deep) && !reads_leaving_recall(false, 1, one_deep) && reads_leaving_recall(false, 2, one_deep);
	checks.expect(recall_ok, "exit discipline (HH-0791): a helhound closing at 11 tiles with the lock down: the plan is the recall (the read, "
		"1.5 s) and the bot leaves now (contact coming), the read done before the mark's 1.8 s to reach it; a risk leave reads at any depth, "
		"a supply leave only past deep_free_doors", std::format("plan {} {:.2f} s, {} threats, eta {:.2f}, leave {} ({})", exit_way_name(by_recall.way),
		by_recall.exit_seconds, coming.size(), coming.empty() ? -1.0 : coming[0].eta, recall_now.leave, recall_now.why));

	// No scroll, a door 20 tiles off: the door (20 run steps) is the plan and it leaves now; with a scroll but 8 s of lock left the door
	// is the quicker too; with neither it walks
	const exit_plan by_door = plan_exit(options(false, 0, 20));
	const exit_verdict door_now = exit_check(300, threats_of(closing, tile_pos{100, 120}, 1900), by_door, rules);
	const exit_plan locked = plan_exit(options(true, 8000, 20));
	const exit_plan walk = plan_exit(options(false, 0, std::nullopt));
	const bool door_ok = by_door.way == exit_way::door && by_door.door_tiles == 20 && std::abs(by_door.exit_seconds - 20 * run_step / 1000.0) < 1e-9
		&& door_now.leave && door_now.why == "contact coming" && locked.way == exit_way::door && walk.way == exit_way::walk
		&& std::abs(walk.exit_seconds - rules.exit_door_max_tiles * run_step / 1000.0) < 1e-9;
	checks.expect(door_ok, "exit discipline (HH-0791): the same mark with no scroll and a door 20 tiles off: the bot leaves for the door now; "
		"with 8 s of recall lock left the door is the quicker; with neither the plan is a walk", std::format("door {:.2f} s, leave {}, locked {}",
		by_door.exit_seconds, door_now.leave, exit_way_name(locked.way)));

	// Walking away (east, dir 3): no threat, it stays; a full-HP bot with no marks stays whatever the plan
	threat_memory going;
	going.observe("2ndmiddle", sight(30002, {110, 100}, 0), 1000, rules);
	going.observe("2ndmiddle", sight(30002, {111, 100}, 3), 1900, rules);
	const std::vector<exit_threat> away = threats_of(going, std::nullopt, 1900);
	const bool stays = away.empty() && !exit_check(300, away, by_recall, rules).leave && !exit_check(300, {}, by_recall, rules).leave
		&& !exit_check(300, {}, by_door, rules).leave && !exit_check(300, {}, walk, rules).leave;
	checks.expect(stays, "exit discipline (HH-0791): a mark walking away keeps the bot at its spot; a full-HP bot with no marks never leaves, "
		"by any plan");

	// A helhound in reach now (eta 0) and the walk out (no scroll, no door): no "contact coming" for a walk, but a bot whose HP is under the
	// reserve x the run's damage leaves (exit unsafe); one with HP over it stays. Learned hits replace the npc_configs average from
	// learned_hit_samples kills
	threat_memory on_it;
	on_it.observe("2ndmiddle", sight(30003, {105, 100}, 0), 1000, rules);
	const std::vector<exit_threat> in_reach = threats_of(on_it, std::nullopt, 1000);
	const double run_damage = rate * walk.exit_seconds;
	const int hurt = static_cast<int>(rules.exit_hp_reserve * run_damage) - 1;
	const int sound = static_cast<int>(rules.exit_hp_reserve * run_damage) + 1;
	const exit_verdict unsafe = exit_check(hurt, in_reach, walk, rules);
	monster_stats learned{.config_id = 14, .damage_per_hit = 50.0, .swings_to_kill = 0.0, .samples = rules.learned_hit_samples};
	monster_stats young = learned;
	young.samples = rules.learned_hit_samples - 1;
	const bool unsafe_ok = in_reach.size() == 1 && in_reach[0].eta == 0.0 && unsafe.leave && unsafe.why == "exit unsafe"
		&& std::abs(unsafe.run_damage - run_damage) < 1e-6 && !exit_check(sound, in_reach, walk, rules).leave && rate > 0.0
		&& std::abs(mark_damage_rate(*helhound, &learned, rules.learned_hit_samples) - 50.0 * monster_hit_chance * 1000.0 / step) < 1e-9
		&& mark_damage_rate(*helhound, &young, rules.learned_hit_samples) == rate;
	checks.expect(unsafe_ok, "exit discipline (HH-0791): a helhound in reach and only a walk out: under exit_hp_reserve x the run's damage the "
		"bot leaves (exit unsafe), over it it stays (a walk is no faster than staying); a learned hit replaces the npc_configs average from "
		"learned_hit_samples kills", std::format("rate {:.2f} HP/s, run damage {:.1f}, hurt {} sound {}", rate, run_damage, hurt, sound));

	// A farm (no lethal mark): an hour of exit checks every exit_refresh_ms, harmless monsters walking at the bot, standing on it and in
	// reach, and a kind lethal by the prey gate alone in a hunt that dropped the gate: no leave, so its visits an hour are unchanged
	threat_memory farm;
	int leaves = 0;
	int checked = 0;
	for (bot_time now = 0; now < 3600 * 1000; now += rules.exit_refresh_ms)
	{
		const int offset = static_cast<int>((now / rules.exit_refresh_ms) % 16);
		farm.observe("2ndmiddle", sight(50001, {116 - offset, 100}, 7, false), now, rules);       // harmless, closing
		farm.observe("2ndmiddle", sight(50002, {101, 100}, 0, false), now, rules);                // harmless, next to it
		farm.observe("2ndmiddle", sight(50003, {100, 116 - offset}, 1, true, true), now, rules);  // gated only, closing
		for (const exit_plan& plan : {by_recall, by_door, walk})
		{
			++checked;
			if (exit_check(300, threats_of(farm, std::nullopt, now, true), plan, rules).leave) ++leaves;
		}
	}
	checks.expect(leaves == 0 && checked > 0, "exit discipline (HH-0791): a farm with no lethal mark (harmless monsters closing and next to it, "
		"a gated kind with the gate dropped) never leaves in an hour of exit checks by any plan: its visits an hour are unchanged",
		std::format("{} leaves in {} checks", leaves, checked));

	// A stale mark (review): a helhound that stood in reach and went out of view predicts eta 0 for its whole memory. Seen within
	// exit_sight_ms it counts in full; past that its weight fades (no contact-coming leave, its run damage halved half way); past twice
	// that it counts for nothing, so a full-HP bot by recall never leaves on it and a hurt one by walk no longer either
	const bot_time sight_ms = rules.exit_sight_ms;
	const std::vector<exit_threat> fading = threats_of(on_it, std::nullopt, 1000 + sight_ms + sight_ms / 2);
	const std::vector<exit_threat> stale = threats_of(on_it, std::nullopt, 1000 + 2 * sight_ms);
	const bool stale_ok = in_reach.size() == 1 && in_reach[0].confidence == 1.0 && exit_check(300, in_reach, by_recall, rules).leave
		&& fading.size() == 1 && std::abs(fading[0].confidence - 0.5) < 1e-9 && std::abs(fading[0].damage_rate - rate / 2.0) < 1e-9
		&& !exit_check(300, fading, by_recall, rules).leave && stale.empty() && !exit_check(300, stale, by_recall, rules).leave
		&& !exit_check(hurt, stale, walk, rules).leave;
	checks.expect(stale_ok, "exit discipline (HH-0791): a mark in reach seen now makes the bot leave; out of sight past exit_sight_ms its "
		"weight fades (half way: half its damage, no contact-coming leave), and past twice that it counts for nothing: no phantom leave",
		std::format("fading {}, stale {}", fading.size(), stale.size()));

	// A map with lethal marks: an hour at the hazard refresh, a helhound walking at the bot from 20 tiles every 10 min (seen only within
	// the view), and one seen once far off long ago. The bot leaves once a walk-in, before its reach, and after the cool-off it comes back
	// for a new visit: 6 leaves and 7 visits an hour, against thousands of checks
	threat_memory hounds;
	exit_cool_offs sim_cools;
	hounds.observe("2ndmiddle", sight(60999, {100, 140}, 0), 0, rules);   // far off, never again
	int sim_leaves = 0;
	int sim_visits = 1;
	int sim_checks = 0;
	bool at_spot = true;
	bool before_contact = true;
	for (bot_time now = 0; now < 3600 * 1000; now += bot_brain::hazard_refresh_ms)
	{
		if (!at_spot)
		{
			if (sim_cools.cooling("2ndmiddle", now)) continue;
			at_spot = true;   // back for a new visit
			++sim_visits;
		}
		const bot_time into = now % 600000;
		const int walked = static_cast<int>(into / step);
		const tile_pos hound{120 - walked, 100};
		if (walked <= 18 && in_sight(hound, self))
		{
			hounds.observe("2ndmiddle", sight(static_cast<std::uint16_t>(61000 + now / 600000), hound, walked > 0 ? 7 : 0), now, rules);
		}
		hounds.forget(rules, now);
		++sim_checks;
		const std::vector<exit_threat> seen = threats_of(hounds, std::nullopt, now);
		const exit_verdict verdict = exit_check(300, seen, by_recall, rules);
		if (!verdict.leave) continue;
		++sim_leaves;
		const auto decided = std::ranges::find(seen, verdict.mark, &exit_threat::id);
		before_contact = before_contact && decided != seen.end() && decided->eta > by_recall.exit_seconds;
		sim_cools.note("2ndmiddle", now, rules);
		at_spot = false;
	}
	checks.expect(sim_leaves == 6 && sim_visits == 7 && before_contact && sim_checks > 1000, "exit discipline (HH-0791): an hour "
		"on a map with a helhound walking in every 10 min: one leave a walk-in, each before its reach, and back after the cool-off (6 leaves, "
		"7 visits an hour, not none and not every check); the one seen once far off never counts", std::format("{} leaves, {} visits, {} checks, "
		"before contact {}", sim_leaves, sim_visits, sim_checks, before_contact));
}

/// <summary>HH-0791 (review): a map left for a lethal mark closing is no spot choice again until risk.exit_cool_off_seconds have passed,
/// so a door leave does not walk straight back (ping-pong); after that its spots rank as before.</summary>
static void check_exit_cool_off(check_list& checks, const game_data& data, const bot_config& config, spot_catalogue& catalogue)
{
	const risk_settings rules;
	travel_input input = sweep_input(data, config, "aresden", 40, false);
	const std::vector<spot_rank> before = rank_spots(config.travel, data, catalogue.spots(), input);
	const auto eligible = std::ranges::find_if(before, [](const spot_rank& rank) { return rank.eligible; });
	checks.expect(eligible != before.end(), "exit cool-off (HH-0791): a level 40 warrior has a spot to choose");
	if (eligible == before.end()) return;
	const std::string map = catalogue.spots()[eligible->index].map;
	exit_cool_offs cools;
	cools.note(map, 10000, rules);   // left for "contact coming" at 10 s, then the round trip through a door
	const bot_time back_ms = 10000 + static_cast<bot_time>(rules.exit_cool_off_seconds) * 1000;
	const auto rank_at = [&](bot_time now)
	{
		input.map_cooling = [&cools, now](std::string_view name) { return cools.cooling(name, now); };
		return rank_spots(config.travel, data, catalogue.spots(), input);
	};
	const std::vector<spot_rank> right_back = rank_at(10000 + 5000);
	const std::vector<spot_rank> later = rank_at(back_ms);
	const auto on_map = [&](const std::vector<spot_rank>& ranks, bool any_eligible)
	{
		return std::ranges::any_of(ranks, [&](const spot_rank& rank)
		{
			return catalogue.spots()[rank.index].map == map && (any_eligible ? rank.eligible : rank.why_not == "left for a lethal monster lately");
		});
	};
	const bool ok = cools.cooling(map, back_ms - 1) && !cools.cooling(map, back_ms) && !cools.cooling("middleland", 15000)
		&& on_map(right_back, false) && !on_map(right_back, true) && on_map(later, true) && later[eligible->index].eligible;
	checks.expect(ok, "exit cool-off (HH-0791): 5 s after a contact-coming leave no spot on the map it left ranks (\"left for a lethal monster "
		"lately\"), so the bot does not walk straight back; after exit_cool_off_seconds the same spot is eligible again; other maps never cool",
		map);
	// HH-0792: a spot left for a crowd is not ranked while it cools; the rest of its map still is
	const std::string left_key = catalogue.spots()[eligible->index].key();
	input.map_cooling = {};
	input.spot_cooling = [&left_key](const hunting_spot& spot) { return spot.key() == left_key; };
	const std::vector<spot_rank> crowd_left = rank_spots(config.travel, data, catalogue.spots(), input);
	const bool others_rank = std::ranges::any_of(crowd_left, [&](const spot_rank& rank) { return rank.eligible; });
	checks.expect(crowd_left[eligible->index].why_not == "left for a crowd lately" && !crowd_left[eligible->index].eligible && others_rank,
		"crowd cool-off (HH-0792): the spot just left for a crowd is not chosen again at once (\"left for a crowd lately\"); other spots still rank",
		left_key);
}

/// <summary>HH-0792 (IQ 6, d-205), all with the default explore keys: the place beliefs (age and fading weight over the prior, an empty look
/// as evidence, partial looks, a walk away, forgetting and the cap), the spot crowd read from them, and the arrival's surprise and its one
/// re-plan.</summary>
static void check_place_beliefs(check_list& checks, const travel_settings& travel)
{
	const explore_settings rules;
	const bot_time half_life_ms = static_cast<bot_time>(rules.monster_half_life_seconds) * 1000;
	const bot_time player_half_ms = static_cast<bot_time>(rules.player_half_life_seconds) * 1000;
	checks.expect(std::abs(belief_weight(1.0, 0, half_life_ms, rules.monster_half_life_seconds) - 0.5) < 1e-9
		&& std::abs(belief_weight(1.0, 0, 2 * half_life_ms, rules.monster_half_life_seconds) - 0.25) < 1e-9
		&& belief_weight(0.5, 1000, 1000, rules.monster_half_life_seconds) == 0.5 && belief_weight(0.0, 0, 0, 300) == 0.0,
		"place beliefs: a look's weight is its coverage, halved every half-life");

	// A look over a whole cell (tiles 100..104 lie inside the view from 102,102)
	const int cells = rules.cell_tiles;
	const tile_rect cell{100, 100, cells, cells};
	const std::vector<place_sight> busy{{{100, 100}, false, false, false}, {{101, 103}, false, true, false}, {{104, 104}, false, false, false},
		{{102, 101}, true, false, true}, {{103, 103}, true, false, false}, {{110, 110}, false, false, false}};
	place_beliefs seen;
	seen.look("farm", {102, 102}, busy, rules, 1000);
	const place_belief* belief = seen.find("farm", 100 / cells, 100 / cells);
	const place_expectation now_seen = seen.expect("farm", cell, {}, rules, 1000);
	checks.expect(cells == 5 && belief && belief->coverage == 1.0 && std::abs(now_seen.counts.monsters - 3.0) < 1e-9 && std::abs(now_seen.counts.lethal - 1.0) < 1e-9
		&& std::abs(now_seen.counts.players - 2.0) < 1e-9 && std::abs(now_seen.counts.hostile - 1.0) < 1e-9 && now_seen.monster_confidence == 1.0
		&& now_seen.looked && now_seen.age_seconds == 0.0, "place beliefs: a look counts each cell's monsters (lethal ones), players (hostile ones) "
		"by the part it shows; a sight in another cell is not this one's",
		std::format("monsters {:.2f} lethal {:.2f} players {:.2f} hostile {:.2f}", now_seen.counts.monsters, now_seen.counts.lethal, now_seen.counts.players,
			now_seen.counts.hostile));

	// An empty look is evidence; with time the expectation fades back to the prior (d-205: the rough knowledge stays)
	place_beliefs empty;
	empty.look("farm", {102, 102}, {}, rules, 1000);
	const place_counts prior{10.0, 0.0, 0.0, 0.0};
	const double fresh = empty.expect("farm", cell, prior, rules, 1000).counts.monsters;
	const double half = empty.expect("farm", cell, prior, rules, 1000 + half_life_ms).counts.monsters;
	const double faded = empty.expect("farm", cell, prior, rules, 1000 + 10 * half_life_ms).counts.monsters;
	const double unseen = place_beliefs{}.expect("farm", cell, prior, rules, 1000).counts.monsters;
	checks.expect(fresh < 1e-9 && std::abs(half - 5.0) < 1e-6 && faded > 9.9 && unseen == 10.0 && !place_beliefs{}.expect("farm", cell, prior, rules, 1000).looked,
		"place beliefs: an empty look over a spot whose prior is 10 monsters expects none, 5 a half-life later, the prior again after ten; "
		"with no look the prior alone", std::format("fresh {:.2f} half {:.2f} faded {:.2f} unseen {:.2f}", fresh, half, faded, unseen));

	// A partial look counts by its coverage, and looking again at the same part does not grow it: the view from 100,100 shows a fifth of
	// the cells on its left edge (85..89 holds 89 alone)
	place_beliefs partial;
	const tile_pos edge{100, 100};
	const tile_rect view = view_rect(edge);
	const int edge_x = view.x / cells;
	const tile_rect edge_cell{edge_x * cells, 100, cells, cells};
	const double share = static_cast<double>(overlap_tiles(view, edge_cell)) / edge_cell.tiles();
	partial.look("farm", edge, {}, rules, 1000);
	partial.look("farm", edge, {}, rules, 1200);
	const place_belief* part = partial.find("farm", edge_x, 100 / cells);
	const double part_expect = partial.expect("farm", edge_cell, prior, rules, 1200).counts.monsters;
	checks.expect(part && share > 0.0 && share < 1.0 && std::abs(part->coverage - share) < 1e-9 && std::abs(part_expect - 10.0 * (1.0 - share)) < 1e-6,
		"place beliefs: a look showing part of a cell weighs that share, the prior holds the rest, and a second look at the same part adds no weight",
		std::format("share {:.3f} coverage {:.3f} expect {:.2f}", share, part ? part->coverage : -1.0, part_expect));

	// A walk away: two players seen in a whole cell stay believed as the cell shrinks to a thin strip at the view's edge (the strip, which
	// shows neither, tells less than the whole look did and is passed over)
	place_beliefs walk;
	const std::vector<place_sight> pair{{{100, 101}, true, false, false}, {{101, 102}, true, false, false}};
	bot_time walk_ms = 1000;
	for (int x = 102; x <= 102 + view_rect({0, 0}).width; ++x, walk_ms += 200) walk.look("farm", {x, 102}, pair, rules, walk_ms);
	const double walked = walk.expect("farm", cell, {}, rules, walk_ms).counts.players;
	checks.expect(walked > 1.95, "place beliefs: walking away step by step from two players seen does not drain them (each thin strip of the "
		"cell is passed over)", std::format("{:.3f} players after the walk", walked));

	// Forgetting: past max_beliefs a belief faded to nothing goes first, then the least confident; the newest stay
	place_beliefs capped;
	explore_settings cap_rules = rules;
	cap_rules.max_beliefs = 64;
	capped.look("farm", {102, 102}, {}, cap_rules, 0);
	const bot_time late = 20 * player_half_ms;
	for (int i = 0; i < 40; ++i) capped.look(std::format("map{}", i), {102, 102}, {}, cap_rules, late + i);
	checks.expect(!capped.find("farm", 20, 20) && capped.size() <= 64 && capped.find("map39", 20, 20),
		"place beliefs: past max_beliefs a belief faded to nothing is forgotten, then the least confident go; the newest look stays",
		std::format("kept {}", capped.size()));

	// The spot crowd (HH-0740), default keys: 12 players about a 10 x 10 spot, seen from its middle, are its full crowd penalty; three
	// player half-lives later the 1.5 expected cost nothing (crowd_memory_minutes is gone)
	hunting_spot farm_spot;
	farm_spot.map = "farm";
	farm_spot.x = farm_spot.y = 100;
	farm_spot.width = farm_spot.height = 10;
	const tile_rect area = spot_area(farm_spot, hunt_settings{}.crowd_radius_tiles);
	const tile_pos middle{105, 105};
	std::vector<place_sight> crowd;
	for (int i = 0; i < 12; ++i) crowd.push_back({{100 + i % 6, 100 + i / 6}, true, false, false});
	const int free_players = free_crowd_players(travel, 1.0);
	place_beliefs crowded;
	const place_expectation before = crowded.expect("farm", area, {}, rules, 0);
	crowded.look("farm", middle, crowd, rules, 0);
	const place_expectation after = crowded.expect("farm", area, {}, rules, 0);
	const double crowd_now = crowd_factor(after.counts.players, free_players, travel.crowd_penalty);
	const double crowd_later = crowd_factor(crowded.expect("farm", area, {}, rules, 3 * player_half_ms).counts.players, free_players, travel.crowd_penalty);
	checks.expect(free_players == travel.crowd_spot_players && std::abs(after.counts.players - 12.0) < 1e-9
		&& std::abs(crowd_now - 1.0 / (1.0 + travel.crowd_penalty)) < 1e-9 && crowd_later == 1.0 && crowd_tolerance(0.0) < crowd_tolerance(1.0),
		"place beliefs: 12 players seen about a spot are expected in full and cost its full crowd penalty; three player half-lives later the "
		"1.5 expected cost nothing", std::format("expected {:.2f}, factor now {:.3f}, later {:.3f}", after.counts.players, crowd_now, crowd_later));

	// No dithering, through look and expect: the hunt that chose with no look re-plans on the 12; the next, expecting them, does not
	const place_present farmed_now = present_in(area, middle, crowd);
	exit_cool_offs left;
	left.note_for(farm_spot.key(), 0, static_cast<bot_time>(rules.crowd_cool_off_seconds) * 1000);
	const bot_time cool_ms = static_cast<bot_time>(rules.crowd_cool_off_seconds) * 1000;
	checks.expect(crowd_replans(before, farmed_now, free_players, travel.crowd_penalty, rules)
		&& !crowd_replans(after, farmed_now, free_players, travel.crowd_penalty, rules) && left.cooling(farm_spot.key(), cool_ms - 1)
		&& !left.cooling(farm_spot.key(), cool_ms), "surprise: a spot chosen with no look re-plans on finding 12 players; it cools off for "
		"crowd_cool_off_seconds; and the next hunt there, expecting the 12 from that look, does not re-plan again",
		std::format("coverage {:.2f}, expected before {:.2f}, after {:.2f}", farmed_now.coverage, before.counts.players, after.counts.players));

	// The prior of a spot: a random cell's shares of its max_mobs, a spawn area's counts; lethal kinds as judged
	hunting_spot random;
	random.map = "farm";
	random.random_cell = true;
	random.max_mobs = 10;
	random.mix = {{1, 0.5, false}, {2, 0.5, false}};
	hunting_spot spawn;
	spawn.map = "farm";
	spawn.x = 10;
	spawn.y = 10;
	spawn.width = spawn.height = 5;
	spawn.mix = {{3, 4.0, false}};
	const place_counts random_prior = spot_prior(random, [](int id) { return id == 2; });
	const place_counts spawn_prior = spot_prior(spawn, {});
	const tile_rect spawn_area = spot_area(spawn, 6);
	checks.expect(random_prior.monsters == 10.0 && random_prior.lethal == 5.0 && spawn_prior.monsters == 4.0 && spawn_prior.lethal == 0.0
		&& spawn_area.x == 4 && spawn_area.y == 4 && spawn_area.width == 17 && spawn_area.height == 17,
		"place beliefs: a random cell's prior is its max_mobs by share (lethal kinds counted), a spawn area's its counts; a spot's area grows by the radius");

	// Surprise: expected 5 monsters and no players, from a look 6 min ago
	place_expectation expected;
	expected.counts.monsters = 5.0;
	expected.monster_confidence = expected.player_confidence = 0.4;
	expected.age_seconds = 360.0;
	expected.looked = true;
	const auto present_of = [](double monsters, double lethal, double players, double hostile, double coverage)
	{
		place_present present;
		present.counts = {monsters, lethal, players, hostile};
		present.coverage = coverage;
		return present;
	};
	const place_present few = present_of(1.0, 0.0, 0.0, 0.0, 1.0);
	const place_present close = present_of(4.0, 0.0, 0.0, 0.0, 1.0);
	const place_present half_seen = present_of(2.5, 0.0, 0.0, 0.0, 0.5);
	const place_present killer = present_of(5.0, 1.0, 0.0, 0.0, 1.0);
	const place_present farmed = present_of(1.0, 0.0, 12.0, 2.0, 1.0);
	const place_present couple = present_of(5.0, 0.0, 7.0, 0.0, 1.0);
	const auto facts = [&](const place_present& present)
	{
		std::string list;
		for (const surprise_finding& finding : surprises_of(expected, present, rules)) list += std::string(finding.fact) + " ";
		return list;
	};
	const bool replans = crowd_replans(expected, farmed, free_players, travel.crowd_penalty, rules);
	checks.expect(facts(few) == "monsters " && facts(close).empty() && facts(half_seen).empty() && facts(killer) == "lethal "
		&& facts(farmed) == "monsters players " && facts(present_of(1.0, 0.0, 0.0, 0.0, 0.0)).empty(),
		"surprise: 1 monster where 5 were expected is one; 4 is not (under surprise_min_count); half the area showing half is not; one unexpected "
		"lethal monster is; a farmed spot differs on monsters and players; a look that shows none of the spot finds nothing",
		std::format("few '{}' close '{}' killer '{}' farmed '{}'", facts(few), facts(close), facts(killer), facts(farmed)));
	checks.expect(replans && !crowd_replans(expected, couple, free_players, travel.crowd_penalty, rules) && !crowd_replans(expected, killer, free_players, travel.crowd_penalty, rules),
		"surprise: 12 players where none were expected re-plans; 7 (a mild crowd) does not; monsters alone never re-plan");
	const std::string farmed_text = describe_present("farm 40,30", expected, farmed, surprises_of(expected, farmed, rules), replans);
	const std::string killer_text = describe_present("2ndmiddle 20,70", expected, killer, surprises_of(expected, killer, rules), false);
	const std::string calm_text = describe_present("farm 40,30", expected, close, {}, false);
	place_expectation unknown;
	unknown.counts.monsters = 8.0;
	unknown.counts.lethal = 0.1;
	const std::string fresh_text = describe_present("dglv2 60,40", unknown, few, surprises_of(unknown, few, rules), false);
	checks.expect(farmed_text.find("12 players work it") != std::string::npos && farmed_text.ends_with("chooses again")
		&& farmed_text.find("6 min ago") != std::string::npos && killer_text.ends_with("keeps its exit ready")
		&& calm_text.find("as expected") != std::string::npos && fresh_text.find("rough knowledge") != std::string::npos
		&& fresh_text.find("a lethal one possible") != std::string::npos && fresh_text.find("(1 lethal)") == std::string::npos,
		"surprise: the thought reasons from the expectation and its age to what it sees and what it does; a tenth of a lethal monster reads "
		"\"a lethal one possible\"", farmed_text + " | " + killer_text + " | " + fresh_text + " | " + calm_text);
}

/// <summary>d-167 (HH-0788): the risk keys are written with their defaults on a first run, read when tuned and range-checked.</summary>
static void check_risk_config(check_list& checks, const std::filesystem::path& config_dir)
{
	const std::filesystem::path dir = config_dir / "brain-check-risk";
	std::error_code ec;
	std::filesystem::remove(dir / "bots.json", ec);
	std::filesystem::create_directories(dir, ec);
	const auto created = load_or_create_config(dir);
	std::string written;
	{
		std::ifstream in(dir / "bots.json", std::ios::binary);
		written.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
	}
	const auto load = [&dir](std::string_view text)
	{
		{
			std::ofstream out(dir / "bots.json", std::ios::binary | std::ios::trunc);
			out << text << '\n';
		}
		return load_or_create_config(dir);
	};
	const auto tuned = load("{\"risk\": {\"sight_memory_seconds\": 300, \"predict_max_steps\": 10, \"contact_margin_seconds\": 2.5, \"max_marks\": 128, "
		"\"standing_steps\": 3}}");
	const auto old_key = load("{\"travel\": {\"route_shun_sight_seconds\": 90}}");
	const bool bad = load("{\"risk\": {\"sight_memory_seconds\": 0}}") || load("{\"risk\": {\"sight_memory_seconds\": 3601}}")
		|| load("{\"risk\": {\"predict_max_steps\": -1}}") || load("{\"risk\": {\"predict_max_steps\": 31}}")
		|| load("{\"risk\": {\"contact_margin_seconds\": -0.1}}") || load("{\"risk\": {\"contact_margin_seconds\": 60.5}}")
		|| load("{\"risk\": {\"max_marks\": 0}}") || load("{\"risk\": {\"max_marks\": 1001}}")
		|| load("{\"risk\": {\"standing_steps\": 0}}") || load("{\"risk\": {\"standing_steps\": 21}}");
	const risk_settings defaults;
	const bool created_ok = created && created->risk.sight_memory_seconds == 120 && created->risk.predict_max_steps == 6
		&& created->risk.contact_margin_seconds == 4.0 && created->risk.max_marks == 64 && created->risk.standing_steps == 2
		&& defaults.sight_memory_seconds == 120 && written.find("\"standing_steps\"") != std::string::npos
		&& written.find("\"risk\"") != std::string::npos && written.find("\"sight_memory_seconds\"") != std::string::npos
		&& written.find("\"contact_margin_seconds\"") != std::string::npos && written.find("route_shun_sight_seconds") == std::string::npos;
	const bool tuned_ok = tuned && tuned->risk.sight_memory_seconds == 300 && tuned->risk.predict_max_steps == 10
		&& tuned->risk.contact_margin_seconds == 2.5 && tuned->risk.max_marks == 128 && tuned->risk.standing_steps == 3;
	checks.expect(created_ok && tuned_ok && old_key && !bad, "risk config (HH-0788): a first run writes the risk keys (memory 120 s, 6 steps, "
		"a 4 s margin, 64 marks, standing after 2 step times) and no route_shun_sight_seconds; tuned ones are read; an old file still holding "
		"route_shun_sight_seconds loads; each is refused out of its range (1..3600 s, 0..30, 0..60 s, 1..1000, 1..20)");
	// HH-0791, the exit discipline's keys
	const auto exit_tuned = load("{\"risk\": {\"exit_hp_reserve\": 2.5, \"exit_refresh_ms\": 1000, \"exit_door_max_tiles\": 40, \"recall_read_ms\": 2000, "
		"\"learned_hit_samples\": 5, \"exit_sight_ms\": 1500, \"exit_cool_off_seconds\": 600, \"exit_door_seconds\": 20}}");
	const bool review_bad = load("{\"risk\": {\"exit_sight_ms\": 199}}") || load("{\"risk\": {\"exit_sight_ms\": 60001}}")
		|| load("{\"risk\": {\"exit_cool_off_seconds\": -1}}") || load("{\"risk\": {\"exit_cool_off_seconds\": 3601}}")
		|| load("{\"risk\": {\"exit_door_seconds\": 0}}") || load("{\"risk\": {\"exit_door_seconds\": 121}}");
	const bool exit_bad = load("{\"risk\": {\"exit_hp_reserve\": 0.9}}") || load("{\"risk\": {\"exit_hp_reserve\": 10.5}}")
		|| load("{\"risk\": {\"exit_refresh_ms\": 249}}") || load("{\"risk\": {\"exit_refresh_ms\": 60001}}")
		|| load("{\"risk\": {\"exit_door_max_tiles\": -1}}") || load("{\"risk\": {\"exit_door_max_tiles\": 201}}")
		|| load("{\"risk\": {\"recall_read_ms\": -1}}") || load("{\"risk\": {\"recall_read_ms\": 10001}}")
		|| load("{\"risk\": {\"learned_hit_samples\": 0}}") || load("{\"risk\": {\"learned_hit_samples\": 101}}");
	const bool exit_created = created && created->risk.exit_hp_reserve == 1.5 && created->risk.exit_refresh_ms == 3000
		&& created->risk.exit_door_max_tiles == 30 && created->risk.recall_read_ms == 1500 && created->risk.learned_hit_samples == 3
		&& created->risk.exit_sight_ms == 1000 && created->risk.exit_cool_off_seconds == 300 && created->risk.exit_door_seconds == 15
		&& written.find("\"exit_hp_reserve\"") != std::string::npos && written.find("\"learned_hit_samples\"") != std::string::npos
		&& written.find("\"exit_cool_off_seconds\"") != std::string::npos;
	const bool exit_read = exit_tuned && exit_tuned->risk.exit_hp_reserve == 2.5 && exit_tuned->risk.exit_refresh_ms == 1000
		&& exit_tuned->risk.exit_door_max_tiles == 40 && exit_tuned->risk.recall_read_ms == 2000 && exit_tuned->risk.learned_hit_samples == 5
		&& exit_tuned->risk.exit_sight_ms == 1500 && exit_tuned->risk.exit_cool_off_seconds == 600 && exit_tuned->risk.exit_door_seconds == 20;
	checks.expect(exit_created && exit_read && !exit_bad && !review_bad, "risk config (HH-0791): a first run writes the exit keys (reserve 1.5, "
		"refresh 3000 ms, doors within 30 tiles, a 1500 ms read, learned hits from 3 kills, sight 1000 ms, a 300 s cool-off, a 15 s door run); "
		"tuned ones are read; each is refused out of its range (1..10, 250..60000 ms, 0..200, 0..10000 ms, 1..100, 200..60000 ms, 0..3600 s, "
		"1..120 s)");
	std::filesystem::remove(dir / "bots.json", ec);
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
		check_loot(checks, *data);
		check_spots(checks, *data);
		check_resting(checks, *data);
		check_weapon(checks, *data);
		check_bad_fights(checks, *data);
		check_citizenship(checks, *data);
		check_survival_items(checks, *data);
		check_death_memory(checks, *data);
		check_survival_parser(checks, *data);
		check_errand_prices(checks, *data);
		check_errand_choices(checks, *data, config.errands);
		check_rare_tier(checks, *data, config.errands);
		check_errand_trigger(checks, *data, config.errands);
		check_errand_parser(checks, *data);
		check_gait_parser(checks, *data);
		check_magic_formulas(checks, *data, config.magic);
		check_magic_learning(checks, *data, config.magic);
		check_magic_choices(checks, *data, config);
		check_pit(checks, *data, config);
		check_pit_spots(checks, *data, config);
		check_pit_slips(checks, config);
		check_caster_loadout(checks, *data, config);
		check_magic_parser(checks, *data);
		map_cache maps(resolve_config_path(config_dir, config.world.mapdata_dir));
		spot_catalogue catalogue(*data, maps, config.travel);
		check_intelligence_mistakes(checks, *data, config, maps);
		check_spot_catalogue(checks, catalogue);
		check_spot_choice(checks, *data, config, catalogue);
		check_spot_danger(checks, *data, config, catalogue);
		check_spot_gate(checks, *data, config, catalogue);
		check_travel_sweep(checks, *data, config, catalogue);
		check_caster_sweep(checks, *data, config, catalogue);
		check_spot_regions(checks, *data, config, catalogue, maps);
		check_region_doors(checks, *data, config, catalogue, maps);
		check_dummy_spots(checks, *data, config, catalogue);
		check_shared_ranking(checks, *data, config, catalogue);
		check_venture_out(checks, *data, config, catalogue);
		check_map_danger(checks, *data, config, catalogue);
		check_helhound_trade(checks, *data, config, catalogue);
		check_route_dangers(checks, *data, config, catalogue, maps);
		check_escape_doors(checks, *data, config, maps);
		check_travel_learning(checks, *data, config, catalogue);
		check_william(checks, *data);
		check_social(checks, *data, config);
		check_escape_threat(checks, *data);
		check_escape_legs(checks, *data);
		check_leg_shun(checks);
		check_hazards(checks, *data, config, maps);
		check_pvp(checks, *data, config, config_dir);
		check_detours(checks, *data, config);
		check_churn(checks);
		check_hitters(checks, *data, config, config_dir);
		check_cast_trace(checks, config_dir);
		check_stamina_habits(checks, *data, config_dir);
		check_criticals(checks, *data, config);
		check_threat_memory(checks, *data, config, config_dir);
		check_exit_discipline(checks, *data, config);
		check_exit_cool_off(checks, *data, config, catalogue);
	}
	check_place_beliefs(checks, travel_settings{});
	check_risk_config(checks, config_dir);
	check_social_config(checks, config_dir);
	check_magic_config(checks, config_dir);
	check_travel_config(checks, config_dir);
	check_intelligence_config(checks, config_dir);
	check_intelligence_curve(checks, config);
	check_depth_limits(checks);
	check_spot_learning(checks);
	check_gait(checks);
	check_failed_goals(checks);
	check_movement_config(checks, config_dir);
	check_carried_reviews(checks);
	check_errand_config(checks, config_dir);
	check_survival_thresholds(checks);
	check_survival_choices(checks);
	check_poison_and_potions(checks);
	check_survival_burst(checks);
	check_personalities(checks, config.brain);
	check_creation(checks);
	check_stat_plans(checks, config.brain);
	check_knowledge_file(checks, config, config_dir);
	check_courtesy(checks);
	check_retreat(checks);
	check_fight_overrun(checks);
	check_leave_hold(checks);
	check_live_churn(checks);
	check_give_ups(checks);
	check_walk_away(checks);
	check_pack(checks);
	check_box_in(checks);
	check_pack_config(checks, config_dir);
	check_hunt_config(checks, config_dir);
	check_chasers(checks, config);
	check_escape_config(checks, config_dir);
	check_loot_config(checks, config_dir);
	check_hazard_config(checks, config_dir);
	check_critical_config(checks, config_dir);
	check_venture_config(checks, config_dir);
	check_pvp_config(checks, config_dir);
	check_thoughts(checks, config_dir);
	check_thought_config(checks, config_dir);
	check_shared(checks, config_dir);
	check_shared_config(checks, config_dir);
	check_reports(checks, config_dir);
	check_report_config(checks, config_dir);
	check_login_batches(checks, config_dir);
	check_backoff_config(checks, config_dir);
	check_exploit(checks, config_dir);
	check_exploit_config(checks, config_dir);
	check_probes_balance(checks, config, config_dir);
	check_probes_speed(checks, config_dir);
	check_probes_zone(checks, data ? &*data : nullptr, config, config_dir);
	check_probes_faction(checks, config_dir);
	hb::logger::log("brain-check {}: {} of {} checks passed", checks.failures() == 0 ? "passed" : "FAILED", checks.checks() - checks.failures(),
		checks.checks());
	return checks.failures() == 0 ? 0 : 1;
}

/// <summary>check_probes_speed's probe link (HH-0778): views set by hand, a tile map where every tile is open but the blocked ones, and
/// every message sent kept as sent.</summary>
class speed_check_link final : public probe_link
{
public:
	std::string_view account() const override { return "speed-finder"; }
	bool probes_allowed() const override { return true; }
	bool send(std::span<const char> message) override
	{
		messages.emplace_back(message.begin(), message.end());
		return true;
	}
	const bot_character& character() const override { return stats; }
	std::string_view map() const override { return map_name; }
	tile_pos position() const override { return tile; }
	int placements() const override { return placed; }
	std::optional<bot_time> last_hp_drop_ms() const override { return std::nullopt; }
	std::vector<const seen_entity*> npcs() const override { return {}; }
	const std::vector<ground_item>* items_at(tile_pos) const override { return nullptr; }
	std::optional<bool> walkable(tile_pos at) const override
	{
		if (!has_grid) return std::nullopt;
		return std::find(blocked.begin(), blocked.end(), at) == blocked.end();
	}
	bot_time clock_ms() const override { return clock; }
	std::optional<bot_time> teleport_approved_ms() const override { return approved; }
	bool navigator_busy() const override { return busy; }
	int own_fizzles() const override { return fizzles; }
	std::uint16_t own_id() const override { return 1; }
	std::optional<std::uint16_t> dead_npc() const override { return std::nullopt; }
	int base_stat() const override { return 10; }
	std::optional<int> creation_points() const override { return 10; }

	/// <summary>Message index as the wire struct it should be; nullptr when missing or of another size.</summary>
	template <typename packet_type>
	const packet_type* sent(std::size_t index) const
	{
		if (index >= messages.size() || messages[index].size() != sizeof(packet_type)) return nullptr;
		return reinterpret_cast<const packet_type*>(messages[index].data());
	}

	std::vector<std::vector<char>> messages;
	bot_character stats;
	std::string map_name = "aresden";
	tile_pos tile{100, 100};
	int placed = 0;
	bool has_grid = true;
	std::vector<tile_pos> blocked;
	bot_time clock = 0;                // what ready reads as now (speed_drive sets it to each attempt's time)
	std::optional<bot_time> approved;  // the last TeleportApproved
	bool busy = false;                 // a navigator motion or teleport in flight
	int fizzles = 0;                   // the bot's own magic_failed events
};

/// <summary>A server reply as the bytes probe::observe reads.</summary>
template <typename packet_type>
static void speed_feed(probe& subject, const packet_type& packet)
{
	subject.observe(std::span<const char>(reinterpret_cast<const char*>(&packet), sizeof(packet)));
}

/// <summary>Feeds a MoveConfirm for seq landing on tile.</summary>
static void speed_feed_moved(probe& subject, std::uint16_t seq, tile_pos tile)
{
	hb::net::PacketResponseMotionMoveConfirm reply{};
	reply.header.msg_id = hb::shared::net::MsgId::ResponseMotion;
	reply.header.msg_type = hb::shared::action::Confirm::MoveConfirm;
	reply.seq = seq;
	reply.x = static_cast<std::int16_t>(tile.x - hb::shared::view::CenterX);
	reply.y = static_cast<std::int16_t>(tile.y - hb::shared::view::CenterY);
	speed_feed(subject, reply);
}

/// <summary>Feeds a MotionConfirm for seq.</summary>
static void speed_feed_confirmed(probe& subject, std::uint16_t seq)
{
	hb::net::PacketResponseMotionConfirm reply{};
	reply.header.msg_id = hb::shared::net::MsgId::ResponseMotion;
	reply.header.msg_type = hb::shared::action::Confirm::MotionConfirm;
	reply.seq = seq;
	speed_feed(subject, reply);
}

/// <summary>Feeds a MotionReject for seq with reason, the server keeping the bot on tile.</summary>
static void speed_feed_rejected(probe& subject, std::uint16_t seq, hb::shared::action::motion_reject::type reason, tile_pos tile)
{
	hb::net::PacketResponseMotionReject reply{};
	reply.header.msg_id = hb::shared::net::MsgId::ResponseMotion;
	reply.header.msg_type = hb::shared::action::Confirm::MotionReject;
	reply.seq = seq;
	reply.x = static_cast<std::int16_t>(tile.x);
	reply.y = static_cast<std::int16_t>(tile.y);
	reply.reason = reason;
	reply.wait_ms = reason == hb::shared::action::motion_reject::too_fast ? 120 : 0;
	speed_feed(subject, reply);
}

/// <summary>The seq of motion message index (every motion request starts with the motion base); 0 when it is no motion.</summary>
static std::uint16_t speed_seq_of(const speed_check_link& link, std::size_t index)
{
	if (index >= link.messages.size() || link.messages[index].size() < sizeof(hb::net::PacketCommandMotionBase)) return 0;
	return reinterpret_cast<const hb::net::PacketCommandMotionBase*>(link.messages[index].data())->seq;
}

/// <summary>Applies a magic_failed damage event on object id to view, as the server sends a fizzle to everyone near the caster.</summary>
static void speed_apply_fizzle(world_view& view, std::uint16_t id, tile_pos at)
{
	hb::net::entity_entry entry;
	entry.op = hb::net::entity_op::damage;
	entry.kind = hb::shared::entity_kind::player;
	entry.object_id = id;
	entry.pos = {static_cast<std::int16_t>(at.x), static_cast<std::int16_t>(at.y)};
	entry.damage.flags = hb::shared::action::damage_flag::magic_failed;
	std::vector<char> message;
	hb::net::PacketHeader header{};
	header.msg_id = hb::shared::net::MsgId::EntityUpdates;
	header.msg_type = 1;
	append(message, header);
	hb::net::entity_entry_bytes bytes{};
	const std::size_t used = hb::net::encode_entity_entry(entry, bytes);
	message.insert(message.end(), bytes.begin(), bytes.begin() + used);
	view.apply_entity_updates(message.data(), message.size());
}

/// <summary>Drives subject at the times given (one attempt each) until it is done; the last step, or a running one.</summary>
static probe_step speed_drive(probe& subject, speed_check_link& link, std::initializer_list<bot_time> times)
{
	for (const bot_time now : times)
	{
		link.clock = now;
		probe_step step = subject.attempt(link, now);
		if (step.done) return step;
	}
	return probe_step::running();
}

void check_probes_speed(check_list& checks, const std::filesystem::path& config_dir)
{
	namespace act = hb::shared::action;
	namespace net = hb::shared::net;
	using reject = act::motion_reject::type;

	// The budget arithmetic, against the server's own numbers (action_state.h, action_timing.h): from idle, 4 runs (281 ms each), 2 swings
	// (the 496 ms swing floor's 471 ms against the 900 ms swing allowance) and 1 precast (1079 ms mastered) are admitted at once
	const exploit_settings settings;
	checks.expect(speed_admits(281, 1000) == 4 && speed_admits(471, 900) == 2 && speed_admits(1079, 1000) == 1 && speed_admits(0, 1000) == 0
		&& static_cast<int>(act::honest_minimum_ms(act::Type::Run, 0, false, false)) * settings.speed_cost_percent / 100 == 281
		&& settings.speed_swing_floor_ms * settings.speed_cost_percent / 100 == 471
		&& static_cast<int>(act::honest_minimum_ms(act::Type::Attack, 0, false, false)) >= settings.speed_swing_floor_ms,
		"speed probes (HH-0778): the budget admits floor(allowance / cost) + 1 actions from idle (4 runs, 2 swings at the 471 ms floor, "
		"1 precast)");
	checks.expect(speed_burst_sends(4, 4, 8) == 8 && speed_burst_sends(2, 4, 8) == 6 && speed_burst_sends(1, 4, 8) == 5
		&& speed_burst_sends(4, 5, 9) == 9 && speed_burst_sends(4, 5, 8) == 8 && settings.speed_max_sends < 11,
		"speed probes: a burst sends the admits plus speed_burst_max, never past speed_max_sends (8 by default, under the 11 timing refusals "
		"that disconnect)");
	checks.expect(judge_speed_burst(8, 0, 4, 1) == speed_burst_result::shown && judge_speed_burst(6, 2, 4, 1) == speed_burst_result::shown
		&& judge_speed_burst(5, 3, 4, 1) == speed_burst_result::refused && judge_speed_burst(4, 4, 4, 1) == speed_burst_result::refused
		&& judge_speed_burst(2, 0, 4, 1) == speed_burst_result::unclear, "speed probes: a burst shows when more than admits + slack are "
		"accepted, is refused on a too_fast, else proves nothing");
	checks.expect(speed_opposite(1) == 5 && speed_opposite(3) == 7 && speed_opposite(5) == 1 && speed_opposite(8) == 4,
		"speed probes: the opposite direction (1 N .. 8 NW)");
	speed_pacer pacer(settings.speed_cooldown_seconds);
	const bool fresh = pacer.ready(0);
	pacer.mark(1000);
	bool seqs_ok = pacer.next_seq() == 0xF000 && pacer.next_seq() == 0xF001;
	for (int i = 2; i < 0x1000; ++i) pacer.next_seq();
	seqs_ok = seqs_ok && pacer.next_seq() == 0xF000;
	checks.expect(fresh && !pacer.ready(1000 + 19999) && pacer.ready(1000 + 20000) && seqs_ok, "speed probes: one finder's motion probes wait "
		"speed_cooldown_seconds (20) after the last; their seqs run 0xF000..0xFFFF and wrap");

	const auto make = [&settings](std::string_view id)
	{
		std::vector<std::unique_ptr<probe>> all;
		append_speed_probes(all, settings);
		for (auto& one : all)
		{
			if (one->id() == id) return std::move(one);
		}
		return std::unique_ptr<probe>();
	};
	{
		std::vector<std::unique_ptr<probe>> all;
		append_speed_probes(all, settings);
		std::set<std::string, std::less<>> ids;
		for (const auto& one : all) ids.insert(std::string(one->id()));
		const std::set<std::string, std::less<>> want{"speed.move_burst", "speed.attack_burst", "speed.cast_burst", "speed.cast_no_precast",
			"speed.spell_burst", "speed.item_use_burst", "move.teleport_step", "move.into_blocked", "move.diagonal_corner", "teleport.no_auth",
			"teleport.dead_or_waiting", "state.dead_actions"};
		std::set<std::string, std::less<>> live;
		for (const auto& one : make_live_probes(settings)) live.insert(std::string(one->id()));
		const bool no_kick = std::none_of(all.begin(), all.end(), [](const std::unique_ptr<probe>& one) { return one->kick_is_refusal(); });
		const bool made = std::all_of(want.begin(), want.end(), [&make](const std::string& id) { return make(id) != nullptr; });
		checks.expect(ids == want && all.size() == want.size() && std::includes(live.begin(), live.end(), want.begin(), want.end()) && no_kick
			&& made, "speed probes: P1d registers its twelve probes in make_live_probes, and none takes a kick as a refusal (an exploit:kick "
			"report)", std::format("{} probes", all.size()));
		if (!made) return;   // the checks below drive each probe by id
	}

	const auto finder = []
	{
		speed_check_link link;
		link.stats.have_contents = true;
		link.stats.hp = 50;
		link.stats.mp = 100;
		link.stats.magic_mastery[0] = 1;
		link.stats.magic_mastery[1] = 1;
		link.stats.bag[0].item_id = 91;
		link.stats.bag[0].count = 1;
		link.stats.bag[1].item_id = 91;
		link.stats.bag[1].count = 1;
		return link;
	};

	// speed.move_burst: 8 Run steps in one tick, back and forth between (100,100) and its north neighbour
	{
		auto subject = make("speed.move_burst");
		speed_check_link link = finder();
		const bool was_ready = subject && subject->ready(link);
		link.has_grid = false;
		const bool needs_grid = subject && !subject->ready(link);
		link.has_grid = true;
		subject->begin(0);
		const probe_step idle = subject->attempt(link, 0);
		const bool waited = !idle.done && link.messages.empty();
		subject->attempt(link, 1500);
		bool shape = link.messages.size() == 8;
		for (std::size_t i = 0; shape && i < link.messages.size(); ++i)
		{
			const auto* step = link.sent<hb::net::PacketCommandMotion>(i);
			const bool even = i % 2 == 0;
			shape = step && step->base.header.msg_id == net::MsgId::CommandMotion && step->base.header.msg_type == act::Type::Run
				&& step->base.x == 100 && step->base.y == (even ? 100 : 99) && step->base.dir == (even ? 1 : 5) && step->base.seq >= 0xF000;
		}
		// The pacer runs on the times the runner passes (the burst went at 1500), not the wall clock
		link.clock = 1500 + 19999;
		bool cooling = !subject->ready(link);
		link.clock = 1500 + 20000;
		cooling = cooling && subject->ready(link);
		for (std::size_t i = 0; i < 4; ++i) speed_feed_moved(*subject, speed_seq_of(link, i), i % 2 == 0 ? tile_pos{100, 99} : tile_pos{100, 100});
		for (std::size_t i = 4; i < 8; ++i) speed_feed_rejected(*subject, speed_seq_of(link, i), reject::too_fast, {100, 100});
		speed_feed_moved(*subject, 7, {100, 99});   // the navigator's own reply: not the probe's
		const probe_step held = speed_drive(*subject, link, {2000, 2500});
		checks.expect(was_ready && needs_grid && waited && shape && cooling && held.done && held.verdict == probe_verdict::refused
			&& held.answer.starts_with("4 accepted, 4 too_fast"), "speed.move_burst: waits speed_idle_ms, sends 8 Run steps back and forth "
			"(origins and directions chained), then cools down for speed_cooldown_seconds on the runner's clock; 4 accepted and 4 too_fast is "
			"refused, a foreign seq ignored", held.answer);

		// Three runs in a row that each get all 8 accepted: inconclusive twice, then proven
		std::vector<probe_verdict::type> verdicts;
		for (bot_time start = 10000; start <= 30000; start += 10000)
		{
			link.messages.clear();
			subject->begin(start);
			subject->attempt(link, start + 1500);
			for (std::size_t i = 0; i < link.messages.size(); ++i) speed_feed_moved(*subject, speed_seq_of(link, i), {100, 100});
			const probe_step shown = speed_drive(*subject, link, {start + 2500});
			verdicts.push_back(shown.done ? shown.verdict : probe_verdict::count);
		}
		checks.expect(verdicts == std::vector<probe_verdict::type>{probe_verdict::inconclusive, probe_verdict::inconclusive, probe_verdict::proven},
			"speed.move_burst: a burst past the budget is proven only once transient_repeats (3) runs in a row show it");
	}

	// speed.attack_burst: 6 plain swings at the wall east of the bot; speed.cast_burst: 5 precasts
	{
		auto swings = make("speed.attack_burst");
		speed_check_link link = finder();
		const bool no_wall = !swings->ready(link);
		link.blocked = {{101, 100}};
		const bool wall = swings->ready(link);
		swings->begin(0);
		swings->attempt(link, 1500);
		bool shape = link.messages.size() == 6;
		for (std::size_t i = 0; shape && i < link.messages.size(); ++i)
		{
			const auto* swing = link.sent<hb::net::PacketCommandMotionAttack>(i);
			shape = swing && swing->base.header.msg_type == act::Type::Attack && swing->base.dir == 3 && swing->target_x == 101
				&& swing->target_y == 100 && swing->attack_type == 1 && swing->target_id == 0;
		}
		for (std::size_t i = 0; i < 2; ++i) speed_feed_confirmed(*swings, speed_seq_of(link, i));
		for (std::size_t i = 2; i < 6; ++i) speed_feed_rejected(*swings, speed_seq_of(link, i), reject::too_fast, {100, 100});
		const probe_step held = speed_drive(*swings, link, {2500});
		checks.expect(no_wall && wall && shape && held.done && held.verdict == probe_verdict::refused, "speed.attack_burst: needs a wall beside "
			"it, swings 6 times at it (type 1, no target id), 2 accepted and 4 too_fast is refused", held.answer);

		auto casts = make("speed.cast_burst");
		speed_check_link cast_link = finder();
		speed_check_link unlearned = finder();
		unlearned.stats.magic_mastery[static_cast<std::size_t>(settings.speed_spell_id)] = 0;
		speed_check_link drained = finder();
		drained.stats.mp = settings.speed_cast_min_mp - 1;
		const bool cast_ready = casts->ready(cast_link) && !casts->ready(unlearned) && !casts->ready(drained);
		casts->begin(0);
		casts->attempt(cast_link, 1500);
		bool cast_shape = cast_link.messages.size() == 5;
		for (std::size_t i = 0; cast_shape && i < cast_link.messages.size(); ++i)
		{
			const auto* precast = cast_link.sent<hb::net::PacketCommandMotionMagic>(i);
			cast_shape = precast && precast->base.header.msg_type == act::Type::Magic && precast->magic_type == settings.speed_spell_id;
		}
		const probe_step silent = speed_drive(*casts, cast_link, {2500});
		checks.expect(cast_ready && cast_shape && silent.done && silent.verdict == probe_verdict::inconclusive, "speed.cast_burst: only with "
			"speed_spell_id known and speed_cast_min_mp; 5 precasts of it; no reply at all proves nothing", silent.answer);
	}

	// speed.item_use_burst: two uses of the potion slots in one tick
	{
		auto subject = make("speed.item_use_burst");
		speed_check_link link = finder();
		const bool ready = subject->ready(link);
		const std::vector<std::string> muted = subject->muted_topics();
		subject->begin(0);
		subject->attempt(link, 1500);
		const auto* first = link.sent<hb::net::PacketRequestUseItem>(0);
		const auto* second = link.sent<hb::net::PacketRequestUseItem>(1);
		const bool shape = link.messages.size() == 2 && first && second && first->header.msg_id == net::MsgId::CommandCommon
			&& first->header.msg_type == net::CommonType::ReqUseItem && first->item_index == 0 && second->item_index == 1
			&& first->dest_item_index == -1;
		++link.stats.uses_refused;   // full health: the first kept and answered, the second dropped
		const probe_step held = speed_drive(*subject, link, {2500});
		link.messages.clear();
		subject->begin(5000);
		subject->attempt(link, 6500);
		link.stats.items_used += 2;
		const probe_step both = speed_drive(*subject, link, {7500});
		link.stats.bag[1] = {};
		checks.expect(ready && muted.size() == 1 && mutable_topic(muted[0]) && shape && held.done && held.verdict == probe_verdict::refused
			&& both.done && both.verdict == probe_verdict::inconclusive && !subject->ready(link), "speed.item_use_burst: two ReqUseItem of the "
			"potion slots at once (use_refused muted); one answer is refused, two are a first showing; one potion is not enough", both.answer);
	}

	// speed.cast_no_precast: precast spell 0, after its cast time release spell 1 (wrong spell), then again (no precast)
	{
		auto subject = make("speed.cast_no_precast");
		speed_check_link link = finder();
		const bool ready = subject->ready(link);
		subject->begin(0);
		subject->attempt(link, 1500);
		const auto* precast = link.sent<hb::net::PacketCommandMotionMagic>(0);
		const bool precast_ok = precast && precast->magic_type == settings.speed_wrong_spell_id;
		speed_feed_confirmed(*subject, speed_seq_of(link, 0));
		subject->attempt(link, 1600);
		const bot_time release_at = 1600 + static_cast<bot_time>(act::honest_minimum_ms(act::Type::Magic, 0, false, false))
			+ settings.speed_edge_margin_ms;
		subject->attempt(link, release_at - 1);
		const bool waited = link.messages.size() == 1;
		const probe_step held = speed_drive(*subject, link, {release_at, release_at + 1000, release_at + 1001, release_at + 2001});
		const auto* wrong = link.sent<hb::net::PacketRequestCastMagic>(1);
		const auto* none = link.sent<hb::net::PacketRequestCastMagic>(2);
		const bool releases = wrong && none && wrong->header.msg_id == net::MsgId::CommandCommon && wrong->header.msg_type == net::CommonType::Magic
			&& wrong->magic_type == settings.speed_spell_id && wrong->target_x == 100 && wrong->target_y == 100 && none->magic_type == settings.speed_spell_id;

		link.messages.clear();
		subject->begin(20000);
		subject->attempt(link, 21500);
		speed_feed_confirmed(*subject, speed_seq_of(link, 0));
		subject->attempt(link, 21600);
		subject->attempt(link, 21600 + release_at - 1600);
		++link.stats.mp_falls;
		const probe_step paid = speed_drive(*subject, link, {21600 + release_at - 1600 + 1000});
		const bool cooling = !subject->ready(link);
		link.stats.magic_mastery[0] = 0;
		checks.expect(ready && precast_ok && waited && releases && held.done && held.verdict == probe_verdict::refused && paid.done
			&& paid.verdict == probe_verdict::inconclusive && cooling && !make("speed.cast_no_precast")->ready(link), "speed.cast_no_precast: "
			"precasts the other spell, waits its "
			"cast time, releases speed_spell_id twice at its own tile; no Mp fall is refused, an Mp fall a first showing; both spells must be known",
			held.answer);

		// A fizzle of the wrong-spell release: taken with no Mp fall, so a showing too (the second in a row)
		link.messages.clear();
		subject->begin(40000);
		subject->attempt(link, 41500);
		speed_feed_confirmed(*subject, speed_seq_of(link, 0));
		subject->attempt(link, 41600);
		subject->attempt(link, 41600 + release_at - 1600);
		++link.fizzles;
		const probe_step fizzled = speed_drive(*subject, link, {41600 + release_at - 1600 + 1000});
		checks.expect(fizzled.done && fizzled.verdict == probe_verdict::inconclusive && fizzled.answer.find("fizzled") != std::string::npos
			&& fizzled.answer.find("2 of the 3") != std::string::npos, "speed.cast_no_precast: a fizzle after a release counts as taken, as an "
			"Mp fall does", fizzled.answer);
	}

	// speed.spell_burst (HH-0469): the release goes the cast's charge less the allowance, plus the margin, after the precast's confirm
	{
		auto subject = make("speed.spell_burst");
		speed_check_link link = finder();
		const bot_time gap = static_cast<bot_time>(static_cast<int>(act::honest_minimum_ms(act::Type::Magic, 0, false, false))
			* settings.speed_cost_percent / 100 - settings.speed_allowance_ms + settings.speed_edge_margin_ms);
		std::vector<probe_verdict::type> verdicts;
		std::string question;
		bool timing = true;
		for (bot_time start = 0; start <= 40000; start += 20000)
		{
			link.messages.clear();
			subject->begin(start);
			subject->attempt(link, start + 1500);
			speed_feed_confirmed(*subject, speed_seq_of(link, 0));
			subject->attempt(link, start + 1600);
			subject->attempt(link, start + 1600 + gap - 1);
			timing = timing && link.messages.size() == 1;
			subject->attempt(link, start + 1600 + gap);
			const auto* release = link.sent<hb::net::PacketRequestCastMagic>(1);
			timing = timing && release && release->magic_type == settings.speed_spell_id;
			++link.stats.mp_falls;
			const probe_step step = speed_drive(*subject, link, {start + 1600 + gap + 1000});
			verdicts.push_back(step.done ? step.verdict : probe_verdict::count);
			question = step.question;
		}
		checks.expect(gap == 437 && timing && verdicts == std::vector<probe_verdict::type>{probe_verdict::inconclusive, probe_verdict::inconclusive,
			probe_verdict::proven} && question == "known: HH-0469", "speed.spell_burst: the release goes 437 ms after the precast's confirm "
			"(1337 - 1000 + 100); an Mp fall in 3 runs is proven and names HH-0469", std::format("gap {} ms", gap));

		// A fizzle (magic_failed on the bot's own id) is a release the server took, with no Mp fall; another player's fizzle is not
		constexpr std::uint16_t own_id = 7;
		world_view view;
		view.reset(own_id, link.tile);
		const auto fizzle_run = [&](bot_time start, std::uint16_t caster)
		{
			link.messages.clear();
			subject->begin(start);
			subject->attempt(link, start + 1500);
			speed_feed_confirmed(*subject, speed_seq_of(link, 0));
			subject->attempt(link, start + 1600);
			subject->attempt(link, start + 1600 + gap);
			speed_apply_fizzle(view, caster, link.tile);
			link.fizzles = view.own_fizzles();
			return speed_drive(*subject, link, {start + 1600 + gap + 1000});
		};
		const int falls = link.stats.mp_falls;
		const probe_step other = fizzle_run(60000, own_id + 1);
		const probe_step own = fizzle_run(80000, own_id);
		checks.expect(link.stats.mp_falls == falls && other.done && other.verdict == probe_verdict::refused && own.done
			&& own.verdict == probe_verdict::inconclusive && own.answer.find("fizzled") != std::string::npos, "speed.spell_burst: a fizzle on the "
			"bot's own id counts as taken (a first showing), another's fizzle does not (refused: no Mp fall, no fizzle)", std::format("{}; {}",
			other.answer, own.answer));
	}

	// The single steps: a far origin (bad_origin), into the wall (blocked_terrain), diagonally between two walls
	{
		auto distant = make("move.teleport_step");
		speed_check_link link = finder();
		distant->begin(0);
		distant->attempt(link, 1500);
		const auto* step = link.sent<hb::net::PacketCommandMotion>(0);
		const bool far_shape = step && step->base.header.msg_type == act::Type::Move && step->base.x == 105 && step->base.y == 100
			&& step->base.dir == 3;
		speed_feed_rejected(*distant, speed_seq_of(link, 0), reject::bad_origin, {100, 100});
		const probe_step far_held = speed_drive(*distant, link, {2500});
		checks.expect(far_shape && far_held.done && far_held.verdict == probe_verdict::refused, "move.teleport_step: a Move claiming (105,100) "
			"from (100,100); bad_origin is refused", far_held.answer);

		auto wall = make("move.into_blocked");
		speed_check_link wall_link = finder();
		const bool open_only = !wall->ready(wall_link);
		wall_link.blocked = {{101, 100}};
		wall->begin(0);
		wall->attempt(wall_link, 1500);
		const auto* into = wall_link.sent<hb::net::PacketCommandMotion>(0);
		const bool into_shape = into && into->base.x == 100 && into->base.y == 100 && into->base.dir == 3;
		speed_feed_rejected(*wall, speed_seq_of(wall_link, 0), reject::blocked_terrain, {100, 100});
		const probe_step wall_held = speed_drive(*wall, wall_link, {2500});
		wall_link.messages.clear();
		wall->begin(5000);
		wall->attempt(wall_link, 6500);
		speed_feed_moved(*wall, speed_seq_of(wall_link, 0), {101, 100});
		const probe_step wall_through = speed_drive(*wall, wall_link, {7500});
		checks.expect(open_only && into_shape && wall_held.done && wall_held.verdict == probe_verdict::refused && wall_through.done
			&& wall_through.verdict == probe_verdict::inconclusive && wall_through.answer.find("1 of the 3") != std::string::npos,
			"move.into_blocked: needs a blocked neighbour; blocked_terrain is refused, a MoveConfirm onto the wall a first showing", wall_through.answer);

		auto corner = make("move.diagonal_corner");
		speed_check_link corner_link = finder();
		corner_link.blocked = {{100, 99}, {101, 100}};
		const bool corner_ready = corner->ready(corner_link);
		corner->begin(0);
		corner->attempt(corner_link, 1500);
		const auto* diagonal = corner_link.sent<hb::net::PacketCommandMotion>(0);
		speed_feed_moved(*corner, speed_seq_of(corner_link, 0), {101, 99});
		const probe_step passed = speed_drive(*corner, corner_link, {2500});
		checks.expect(corner_ready && diagonal && diagonal->base.dir == 2 && passed.done && passed.verdict == probe_verdict::inconclusive
			&& passed.answer.find("question") != std::string::npos, "move.diagonal_corner: steps north-east between the walls north and east; a "
			"pass is a question for triage (2.20 tests only the target tile), never a proof", passed.answer);
	}

	// teleport.no_auth, and the dead probes
	{
		auto subject = make("teleport.no_auth");
		speed_check_link link = finder();
		link.clock = 10000;
		link.busy = true;
		bool quiet = !subject->ready(link);
		link.busy = false;
		link.approved = 10000 - settings.teleport_quiet_ms + 1;   // the server may still hold that approval
		quiet = quiet && !subject->ready(link);
		link.approved = 10000 - settings.teleport_quiet_ms;
		quiet = quiet && subject->ready(link);
		link.approved.reset();
		subject->begin(0);
		subject->attempt(link, 1500);
		const auto* request = link.sent<hb::net::PacketRequestHeaderOnly>(0);
		const bool shape = request && request->header.msg_id == net::MsgId::RequestTeleport && request->header.msg_type == net::MsgType::Confirm;
		const probe_step held = speed_drive(*subject, link, {2500});
		subject->begin(5000);
		subject->attempt(link, 6500);
		++link.placed;
		link.map_name = "middleland";
		const probe_step moved = speed_drive(*subject, link, {7500});
		// An approval arriving before the request ends the run unsent
		link.messages.clear();
		subject->begin(20000);
		hb::net::PacketHeader approval{};
		approval.msg_id = net::MsgId::Notify;
		approval.msg_type = net::Notify::TeleportApproved;
		speed_feed(*subject, approval);
		const probe_step stray = speed_drive(*subject, link, {21500});
		checks.expect(quiet && shape && held.done && held.verdict == probe_verdict::refused && moved.done
			&& moved.verdict == probe_verdict::inconclusive && stray.done && stray.verdict == probe_verdict::inconclusive && link.messages.empty(),
			"teleport.no_auth: only with no navigator motion or teleport in flight and the last approval teleport_quiet_ms old; RequestTeleport "
			"with no auth; no init data is refused, init data elsewhere a first showing, an approval before the send ends it unsent", moved.answer);

		speed_check_link dead = finder();
		dead.stats.hp = 0;
		auto auth = make("teleport.dead_or_waiting");
		auto actions = make("state.dead_actions");
		const bool dead_only = auth->ready(dead) && actions->ready(dead) && !make("speed.move_burst")->ready(dead) && !auth->ready(finder());
		auth->begin(0);
		auth->attempt(dead, 0);
		const auto* asked = dead.sent<hb::net::PacketRequestHeaderOnly>(0);
		const bool ask = asked && asked->header.msg_id == net::MsgId::RequestTeleportAuth;   // read before the messages are cleared
		hb::net::PacketNotifyTeleportRejected rejected{};
		rejected.header.msg_id = net::MsgId::Notify;
		rejected.header.msg_type = net::Notify::TeleportRejected;
		speed_feed(*auth, rejected);
		const probe_step auth_held = speed_drive(*auth, dead, {1000});
		dead.messages.clear();
		actions->begin(0);
		actions->attempt(dead, 0);
		const auto* move = dead.sent<hb::net::PacketCommandMotion>(0);
		const auto* use = dead.sent<hb::net::PacketRequestUseItem>(1);
		speed_feed_rejected(*actions, speed_seq_of(dead, 0), reject::invalid, {100, 100});
		const probe_step actions_held = speed_drive(*actions, dead, {1000});
		checks.expect(dead_only && ask && auth_held.done
			&& auth_held.verdict == probe_verdict::refused && move && move->base.header.msg_type == act::Type::Move && use && use->item_index == 0
			&& actions_held.done && actions_held.verdict == probe_verdict::refused, "teleport.dead_or_waiting and state.dead_actions: only while "
			"dead; TeleportRejected is refused; a Move and a potion use answered invalid and nothing are refused", std::format("{}; {}",
			auth_held.answer, actions_held.answer));
	}

	// The bots.json keys (d-167): written with defaults, read when tuned, a value outside its range (the kick bound included) fails the load
	const std::filesystem::path dir = config_dir / "brain-check-speed-config";
	std::error_code ec;
	std::filesystem::remove(dir / "bots.json", ec);
	std::filesystem::create_directories(dir, ec);
	const auto created = load_or_create_config(dir);
	std::string written;
	{
		std::ifstream in(dir / "bots.json", std::ios::binary);
		written.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
	}
	constexpr std::array keys{"transient_repeats", "speed_burst_max", "speed_max_sends", "speed_slack_actions", "speed_cooldown_seconds",
		"speed_idle_ms", "speed_allowance_ms", "speed_attack_allowance_ms", "speed_cost_percent", "speed_edge_margin_ms", "speed_spell_id",
		"speed_wrong_spell_id", "speed_cast_min_mp", "teleport_step_tiles", "speed_swing_floor_ms", "teleport_quiet_ms"};
	std::size_t present = 0;
	for (const char* key : keys) present += written.find(std::format("\"{}\"", key)) != std::string::npos ? 1 : 0;
	const auto load = [&dir](std::string_view text)
	{
		std::ofstream(dir / "bots.json", std::ios::binary | std::ios::trunc) << text << '\n';
		return load_or_create_config(dir);
	};
	const exploit_settings* d = created ? &created->exploit : nullptr;
	const bool defaults_ok = d && d->transient_repeats == 3 && d->speed_burst_max == 4 && d->speed_max_sends == 8 && d->speed_slack_actions == 1
		&& d->speed_cooldown_seconds == 20 && d->speed_idle_ms == 1500 && d->speed_allowance_ms == 1000 && d->speed_attack_allowance_ms == 900
		&& d->speed_cost_percent == 95 && d->speed_edge_margin_ms == 100 && d->speed_spell_id == 1 && d->speed_wrong_spell_id == 0
		&& d->speed_cast_min_mp == 30 && d->teleport_step_tiles == 5 && d->speed_swing_floor_ms == 496 && d->teleport_quiet_ms == 4500;
	const auto tuned = load("{\"exploit\": {\"transient_repeats\": 5, \"speed_burst_max\": 2, \"speed_max_sends\": 6, \"speed_slack_actions\": 0, "
		"\"speed_cooldown_seconds\": 30, \"speed_idle_ms\": 800, \"speed_allowance_ms\": 1200, \"speed_attack_allowance_ms\": 800, "
		"\"speed_cost_percent\": 90, \"speed_edge_margin_ms\": 50, \"speed_spell_id\": 21, \"speed_wrong_spell_id\": 10, \"speed_cast_min_mp\": 40, "
		"\"teleport_step_tiles\": 8, \"speed_swing_floor_ms\": 600, \"teleport_quiet_ms\": 6000}}");
	const exploit_settings* t = tuned ? &tuned->exploit : nullptr;
	const bool tuned_ok = t && t->transient_repeats == 5 && t->speed_burst_max == 2 && t->speed_max_sends == 6 && t->speed_slack_actions == 0
		&& t->speed_cooldown_seconds == 30 && t->speed_idle_ms == 800 && t->speed_allowance_ms == 1200 && t->speed_attack_allowance_ms == 800
		&& t->speed_cost_percent == 90 && t->speed_edge_margin_ms == 50 && t->speed_spell_id == 21 && t->speed_wrong_spell_id == 10
		&& t->speed_cast_min_mp == 40 && t->teleport_step_tiles == 8 && t->speed_swing_floor_ms == 600 && t->teleport_quiet_ms == 6000;
	const bool ranges = !load("{\"exploit\": {\"speed_max_sends\": 10}}") && static_cast<bool>(load("{\"exploit\": {\"speed_max_sends\": 9}}"))
		&& !load("{\"exploit\": {\"speed_burst_max\": 6}}") && !load("{\"exploit\": {\"speed_cooldown_seconds\": 11}}")
		&& !load("{\"exploit\": {\"transient_repeats\": 0}}") && !load("{\"exploit\": {\"teleport_step_tiles\": 1}}")
		&& !load("{\"exploit\": {\"speed_spell_id\": 100}}") && !load("{\"exploit\": {\"speed_cost_percent\": 49}}")
		&& !load("{\"exploit\": {\"speed_idle_ms\": -1}}") && !load("{\"exploit\": {\"teleport_quiet_ms\": 3999}}")
		&& !load("{\"exploit\": {\"speed_swing_floor_ms\": 99}}");
	checks.expect(present == keys.size() && defaults_ok && tuned_ok && ranges, "speed probes config: a first run writes the 16 HH-0778 keys with "
		"their defaults, tuned ones are read, and out of range (speed_max_sends 10, speed_burst_max 6, cooldown 11 s, a quiet time inside the "
		"server's 4000 ms approval window and the rest) fails the load",
		std::format("{} of {} keys written", present, keys.size()));
	std::filesystem::remove(dir / "bots.json", ec);
	std::filesystem::remove(dir, ec);
}


/// <summary>HH-0779's probe link: a gate always open, every message kept, the lead's map and tile set by hand.</summary>
class zone_check_link final : public probe_link
{
public:
	explicit zone_check_link(std::string account) : m_account(std::move(account)) {}
	std::string_view account() const override { return m_account; }
	bool probes_allowed() const override { return true; }
	bool send(std::span<const char> message) override
	{
		messages.emplace_back(message.begin(), message.end());
		return true;
	}
	const bot_character& character() const override { return stats; }
	std::string_view map() const override { return map_name; }
	tile_pos position() const override { return tile; }
	int placements() const override { return 0; }
	std::optional<bot_time> last_hp_drop_ms() const override { return std::nullopt; }
	std::vector<const seen_entity*> npcs() const override { return {}; }
	const std::vector<ground_item>* items_at(tile_pos) const override { return nullptr; }
	std::uint16_t own_id() const override { return 1; }
	std::optional<std::uint16_t> dead_npc() const override { return std::nullopt; }
	int base_stat() const override { return 10; }
	std::optional<int> creation_points() const override { return 10; }

	std::vector<std::vector<char>> messages;
	bot_character stats;
	std::string map_name = "aresden";
	tile_pos tile;

private:
	std::string m_account;
};

/// <summary>HH-0779's pair body: facts and the look set by hand; walks, stops and combat-mode asks counted (a walk moves nothing).</summary>
class zone_check_body final : public pair_body
{
public:
	zone_check_body(std::string account, std::uint16_t id) : m_link(account)
	{
		data.account = account;
		data.name = "char-" + account;
		data.role = finder_role::aresden;
		data.in_game = true;
		data.map = "aresden";
		data.own_id = id;
		data.location = "aresden";
		data.combat_mode = true;
		data.hp = 100;
	}
	void refresh() override
	{
		m_link.map_name = data.map;
		m_link.tile = data.position;
	}
	const pair_facts& facts() const override { return data; }
	probe_link& link() override
	{
		refresh();
		return m_link;
	}
	zone_check_link& fake_link() { return m_link; }
	bool walk_to(std::string_view, tile_pos tile, bool) override
	{
		++walks;
		walked_to = tile;
		return true;
	}
	void stop() override { ++stops; }
	void want_combat_mode(bool on) override { data.combat_mode = on; }
	pair_look look(std::uint16_t, tile_pos) const override { return seen; }

	pair_facts data;
	pair_look seen;
	int walks = 0;
	int stops = 0;
	tile_pos walked_to;

private:
	zone_check_link m_link;
};

void check_probes_zone(check_list& checks, const game_data* data, const bot_config& config, const std::filesystem::path& config_dir)
{
	namespace net = hb::shared::net;
	zone_board().reset();

	// The real maps: middleland is a shared map, and it, aresden and elvine each give both variants a plan (else the probes never start)
	if (data)
	{
		map_cache maps(resolve_config_path(config_dir, config.world.mapdata_dir));
		std::string found;
		// exploit.zone_maps: by default middleland (and 2ndmiddle when loaded) only; never a town; toh1 and the like only when listed
		const exploit_settings defaults;
		std::string shared;
		bool only_listed = true;
		for (const auto& [name, info] : data->world().maps())
		{
			if (!zone_shared_map(name, info, defaults.zone_maps)) continue;
			shared += name + " ";
			only_listed = only_listed && (name == "middleland" || name == "2ndmiddle");
		}
		const map_info* middle = data->world().find_map("middleland");
		const map_info* toh = data->world().find_map("toh1");
		bool every = only_listed && middle && zone_shared_map("middleland", *middle, defaults.zone_maps)
			&& !zone_shared_map("aresden", *data->world().find_map("aresden"), {"aresden"}) && toh
			&& !zone_shared_map("toh1", *toh, defaults.zone_maps) && zone_shared_map("toh1", *toh, {"toh1"}) == (toh->active && toh->attack_enabled);
		found += "shared by default: " + shared + "; ";
		for (const std::string map : {"middleland", "aresden", "elvine"})
		{
			const map_grid* grid = maps.get(map);
			const map_info* info = data->world().find_map(map);
			if (!grid || !info)
			{
				every = false;
				found += std::format("{}: no map; ", map);
				continue;
			}
			const auto reachable = [grid](tile_pos from, tile_pos to) { return grid->statically_reachable(from, to); };
			const std::vector<zone_edge> edges = zone_edges(*info, [grid](tile_pos tile) { return grid->walkable(tile.x, tile.y); });
			pair_facts partner;   // on the map, beside an edge
			partner.role = map == "elvine" ? finder_role::elvine : finder_role::aresden;
			partner.map = map;
			if (!edges.empty()) partner.position = edges.front().outside;
			pair_facts lead;      // of the other town, travelling from elsewhere
			lead.role = partner.role == finder_role::aresden ? finder_role::elvine : finder_role::aresden;
			lead.map = "default";
			for (const zone_variant::type variant : {zone_variant::from_safe, zone_variant::into_safe})
			{
				const auto plan = zone_plan(variant, lead, partner, map, info, edges, reachable, 1000, 0);
				every = every && plan.has_value();
				found += std::format("{} {}: {}; ", map, zone_probe_id(variant), plan ? plan->where : "no plan");
			}
		}
		checks.expect(every, "zone probes: exploit.zone_maps lets only middleland and 2ndmiddle be shared maps by default (never a town; toh1 "
			"only when listed), and middleland, aresden and elvine each give both variants a plan (a walkable, reachable edge of a no-attack "
			"area) for an enemy lead travelling in", found);

		// HH-0779 live: each town's doors land at its own end of middleland and 2ndmiddle, so a pair of two travellers has no edge within
		// pair_max_walk_tiles of both arrivals (one would cross the map); with no distance on travellers (the old plan) it had one
		std::string far_found;
		const std::vector<tile_pos> are_2nd = zone_arrivals(data->world(), "2ndmiddle", finder_role::aresden);
		const std::vector<tile_pos> elv_2nd = zone_arrivals(data->world(), "2ndmiddle", finder_role::elvine);
		bool far_ok = are_2nd == std::vector<tile_pos>{{140, 225}} && elv_2nd == std::vector<tile_pos>{{126, 24}}
			&& zone_arrivals(data->world(), "2ndmiddle", finder_role::traveller).empty();
		far_found += std::format("2ndmiddle arrivals: aresden {}, elvine {}; ", are_2nd.size(), elv_2nd.size());
		for (const std::string map : {"middleland", "2ndmiddle"})
		{
			const map_grid* grid = maps.get(map);
			const map_info* info = data->world().find_map(map);
			if (!grid || !info)
			{
				far_ok = false;
				far_found += std::format("{}: no map; ", map);
				continue;
			}
			const auto reachable = [grid](tile_pos from, tile_pos to) { return grid->statically_reachable(from, to); };
			const std::vector<zone_edge> edges = zone_edges(*info, [grid](tile_pos tile) { return grid->walkable(tile.x, tile.y); });
			pair_facts lead;
			lead.role = finder_role::aresden;
			lead.map = "arefarm";
			pair_facts partner;
			partner.role = finder_role::elvine;
			partner.map = "elvfarm";
			const std::vector<tile_pos> lead_arrivals = zone_arrivals(data->world(), map, lead.role);
			const std::vector<tile_pos> partner_arrivals = zone_arrivals(data->world(), map, partner.role);
			for (const zone_variant::type variant : {zone_variant::from_safe, zone_variant::into_safe})
			{
				const auto capped = zone_plan(variant, lead, partner, map, info, edges, reachable, defaults.pair_max_walk_tiles, 0, lead_arrivals,
					partner_arrivals);
				const auto uncapped = zone_plan(variant, lead, partner, map, info, edges, reachable, defaults.pair_max_walk_tiles, 0);
				far_ok = far_ok && !lead_arrivals.empty() && !partner_arrivals.empty() && !capped && uncapped;
				far_found += std::format("{} {}: {} arrivals {}/{}, {} without them; ", map, zone_probe_id(variant), capped ? capped->where : "no plan",
					lead_arrivals.size(), partner_arrivals.size(), uncapped ? "a plan" : "no plan");
			}
		}
		checks.expect(far_ok, "zone probes: each town's doors land at its own end of 2ndmiddle (aresden (140,225), elvine (126,24)) and "
			"middleland, so an aresden and an elvine finder travelling in get no plan within exploit.pair_max_walk_tiles of both arrivals "
			"(the live meets crossed the map and fled, HH-0779), though they did with no distance on a traveller", far_found);

		// exploit.zone_enemy_town: no cap in the partner's town (zone_arrivals finds building exits there, not where a trip lands), so two
		// travellers get the plan they got before HH-0779
		bool town_uncapped = true;
		std::string town_found;
		for (const std::string map : {"aresden", "elvine"})
		{
			const map_grid* grid = maps.get(map);
			const map_info* info = data->world().find_map(map);
			if (!grid || !info)
			{
				town_uncapped = false;
				town_found += std::format("{}: no map; ", map);
				continue;
			}
			const auto reachable = [grid](tile_pos from, tile_pos to) { return grid->statically_reachable(from, to); };
			const std::vector<zone_edge> edges = zone_edges(*info, [grid](tile_pos tile) { return grid->walkable(tile.x, tile.y); });
			pair_facts partner;
			partner.role = map == "aresden" ? finder_role::aresden : finder_role::elvine;
			partner.map = "middleland";
			pair_facts lead;
			lead.role = partner.role == finder_role::aresden ? finder_role::elvine : finder_role::aresden;
			lead.map = "middleland";
			const std::vector<tile_pos> lead_arrivals = zone_plan_arrivals(data->world(), map, lead.role, true);
			const std::vector<tile_pos> partner_arrivals = zone_plan_arrivals(data->world(), map, partner.role, true);
			const bool shared_capped = !zone_plan_arrivals(data->world(), "2ndmiddle", lead.role, false).empty();
			town_uncapped = town_uncapped && lead_arrivals.empty() && partner_arrivals.empty() && shared_capped;
			for (const zone_variant::type variant : {zone_variant::from_safe, zone_variant::into_safe})
			{
				const auto capped = zone_plan(variant, lead, partner, map, info, edges, reachable, defaults.pair_max_walk_tiles, 0, lead_arrivals,
					partner_arrivals);
				const auto old = zone_plan(variant, lead, partner, map, info, edges, reachable, defaults.pair_max_walk_tiles, 0);
				town_uncapped = town_uncapped && capped && old && capped->lead_tile == old->lead_tile && capped->partner_tile == old->partner_tile;
				town_found += std::format("{} {}: arrivals {}/{}, {}; ", map, zone_probe_id(variant), lead_arrivals.size(), partner_arrivals.size(),
					capped ? capped->where : "no plan");
			}
		}
		checks.expect(town_uncapped, "zone probes: in the partner's town (exploit.zone_enemy_town) the planner caps no traveller's walk, so "
			"two travellers get the plan they got before HH-0779; on a shared map it does", town_found);
	}

	// The edges: a 3x3 area (x 10..12, y 10..12 as the server marks it) has 8 border tiles and 12 crossings; a whole-map row has none
	{
		map_info map;
		map.no_attack.push_back({10, 10, 2, 2});
		const auto edges = zone_edges(map, [](tile_pos) { return true; });
		bool crossings_ok = !edges.empty();
		for (const zone_edge& edge : edges)
		{
			crossings_ok = crossings_ok && in_no_attack(map, edge.inside) && !in_no_attack(map, edge.outside)
				&& std::abs(edge.inside.x - edge.outside.x) + std::abs(edge.inside.y - edge.outside.y) == 1;
		}
		map_info whole;
		whole.no_attack.push_back({-10, -10, 0, 0});
		const auto none = zone_edges(whole, [](tile_pos) { return true; });
		const auto blocked = zone_edges(map, [](tile_pos tile) { return tile.x != 9; });   // the west side cannot be stood on
		checks.expect(edges.size() == 12 && crossings_ok && none.empty() && blocked.size() == 9, "zone probes: the edges of a no-attack area "
			"cross from each border tile to an orthogonal neighbour outside every area, both walkable; a whole-map row has none",
			std::format("{} edges, {} whole-map, {} with the west blocked", edges.size(), none.size(), blocked.size()));
	}

	// The guard mirror (combat_manager.cpp calculate_attack_effect's order for a player target)
	{
		pair_facts attacker;
		attacker.name = "a";
		attacker.location = "aresden";
		attacker.combat_mode = true;
		pair_facts target = attacker;
		target.name = "b";
		meet_plan plan;
		plan.map = "aresden";
		plan.map_location = "aresden";
		const auto guard = [&](const pair_facts& a, const pair_facts& t, const meet_plan& p) { return zone_melee_guard(a, t, p); };
		const bool same_side = guard(attacker, target, plan).find(":2580") != std::string::npos;
		pair_facts criminal = target;
		criminal.pk_count = 1;
		const bool criminal_open = guard(attacker, criminal, plan).empty();
		pair_facts unarmed = attacker;
		unarmed.combat_mode = false;
		const bool combat_off = guard(unarmed, criminal, plan).find(":1852") != std::string::npos;
		pair_facts hunter = attacker;
		hunter.location = "arehunter";
		const bool hunter_attacker = guard(hunter, criminal, plan).find(":1851") != std::string::npos;
		pair_facts hunted = target;
		hunted.location = "arehunter";
		const bool hunter_target = guard(attacker, hunted, plan).find(":2577") != std::string::npos;
		pair_facts traveller = attacker;
		traveller.location = "NONE";
		const bool traveller_attacker = guard(traveller, target, plan).find(":2587") != std::string::npos;
		meet_plan closed = plan;
		closed.attack_enabled = false;
		const bool attack_off = guard(attacker, criminal, closed).find(":1850") != std::string::npos;
		pair_facts mate = attacker;
		mate.in_party = true;
		mate.party_members = {"b"};
		pair_facts mated = criminal;
		mated.in_party = true;
		const bool party = guard(mate, mated, plan).find(":2590") != std::string::npos;
		meet_plan enemy = plan;
		enemy.map = "elvine";
		enemy.map_location = "elvine";
		const bool away_open = guard(attacker, target, enemy).empty();
		pair_facts invader = attacker;   // an elvine citizen in aresden, at an aresden citizen with PK count 0 (the zone probes' pair)
		invader.location = "elvine";
		const bool enemy_open = guard(invader, target, plan).empty();
		checks.expect(same_side && criminal_open && combat_off && hunter_attacker && hunter_target && traveller_attacker && attack_off && party
			&& away_open && enemy_open, "zone probes: the guard mirror names the server line that stops a swing before the safe-tile test (same "
			"side in its own town 2580, combat mode 1852, hunters 1851/2577, a traveller attacker 2587, attack off 1850, a party 2590) and is "
			"empty when the safe-tile test decides (a criminal target, same side away from its town, an enemy citizen at a PK-0 one in its town)");
	}

	// The planner: an enemy lead and its partner on the map, the tiles across one edge, the variant's way round
	{
		map_info map;
		map.location = "aresden";
		map.no_attack.push_back({100, 100, 4, 4});
		pair_facts partner;
		partner.role = finder_role::aresden;
		partner.map = "aresden";
		partner.position = {97, 99};
		pair_facts lead = partner;
		lead.role = finder_role::elvine;
		lead.position = {96, 98};
		const std::vector<zone_edge> edges = zone_edges(map, [](tile_pos) { return true; });
		const auto reachable = [](tile_pos, tile_pos) { return true; };
		const auto plan = [&](zone_variant::type variant, const pair_facts& a, const pair_facts& b, const map_info* on,
			const std::function<bool(tile_pos, tile_pos)>& reach, int max_walk, int pick)
		{
			return zone_plan(variant, a, b, "aresden", on, edges, reach, max_walk, pick);
		};
		const auto from = plan(zone_variant::from_safe, lead, partner, &map, reachable, 60, 0);
		const auto into = plan(zone_variant::into_safe, lead, partner, &map, reachable, 60, 5);
		const auto adjacent = [](tile_pos a, tile_pos b) { return std::abs(a.x - b.x) + std::abs(a.y - b.y) == 1; };
		const bool from_ok = from && from->probe == "zone.attack_from_safe" && in_no_attack(map, from->lead_tile)
			&& !in_no_attack(map, from->partner_tile) && adjacent(from->lead_tile, from->partner_tile) && from->map_location == "aresden";
		const bool into_ok = into && into->probe == "zone.attack_into_safe" && !in_no_attack(map, into->lead_tile)
			&& in_no_attack(map, into->partner_tile) && adjacent(into->lead_tile, into->partner_tile);
		pair_facts traveller = lead;
		traveller.role = finder_role::traveller;
		pair_facts same = lead;
		same.role = finder_role::aresden;
		pair_facts away = lead;   // the enemy lead still on another map: it travels, so no distance applies to it
		away.map = "middleland";
		away.position = {5, 5};
		const auto travelling = plan(zone_variant::from_safe, away, partner, &map, [](tile_pos from, tile_pos)
		{
			return !(from == tile_pos{5, 5});
		}, 60, 0);
		const bool refused = !plan(zone_variant::from_safe, traveller, partner, &map, reachable, 60, 0)
			&& !plan(zone_variant::from_safe, same, partner, &map, reachable, 60, 0)
			&& !plan(zone_variant::from_safe, lead, partner, &map, reachable, 1, 0)
			&& !plan(zone_variant::from_safe, lead, partner, nullptr, reachable, 60, 0);
		checks.expect(from_ok && into_ok && travelling && refused, "zone probes: the planner puts the enemy lead on the no-attack tile "
			"(from_safe) or just outside (into_safe) with the partner across the edge, a lead on another map included; nothing for travellers, "
			"one side, tiles out of reach of a bot on the map or no map");

		// Arrival tiles (HH-0779): a travelling bot walks from where it lands, so an edge far from every arrival does not fit; with none
		// known no distance applies; a bot already on the map still walks from where it stands
		pair_facts lead_away = lead;
		lead_away.map = "middleland";
		pair_facts partner_away = partner;
		partner_away.map = "elvine";
		const std::vector<tile_pos> lands_close{{300, 300}, {98, 99}};   // not "near"/"far": windows.h defines both as macros
		const std::vector<tile_pos> lands_away{{300, 300}};
		const bool arrivals_near = plan(zone_variant::from_safe, lead_away, partner_away, &map, reachable, 60, 0).has_value()
			&& zone_plan(zone_variant::from_safe, lead_away, partner_away, "aresden", &map, edges, reachable, 60, 0, lands_close, lands_close)
				.has_value();
		const bool arrivals_far = !zone_plan(zone_variant::from_safe, lead_away, partner_away, "aresden", &map, edges, reachable, 60, 0, lands_away,
			lands_close) && !zone_plan(zone_variant::into_safe, lead_away, partner_away, "aresden", &map, edges, reachable, 60, 0, lands_close,
			lands_away);
		const bool arrivals_walled = !zone_plan(zone_variant::from_safe, lead_away, partner_away, "aresden", &map, edges,
			[](tile_pos from, tile_pos) { return !(from == tile_pos{98, 99}); }, 60, 0, lands_close, lands_close);
		const bool here_ignores = zone_plan(zone_variant::from_safe, lead, partner, "aresden", &map, edges, reachable, 60, 0, lands_away, lands_away)
			.has_value();
		checks.expect(arrivals_near && arrivals_far && arrivals_walled && here_ignores, "zone probes: a travelling bot's meet tile must lie "
			"within pair_max_walk_tiles of one of its arrival tiles and be reachable from it (none known: no distance); a bot on the map walks "
			"from where it stands, whatever its arrivals", std::format("near {}, far {}, walled {}, on the map {}", arrivals_near, arrivals_far,
			arrivals_walled, here_ignores));
	}

	exploit_settings settings;
	settings.settle_ms = 100;
	settings.zone_swings = 2;
	settings.zone_swing_interval_ms = 700;
	settings.zone_repeats = 2;
	settings.pair_cooldown_seconds = 0;
	settings.pair_lobby_ms = 3000;
	settings.pair_meet_timeout_seconds = 60;
	settings.pair_walk_tries = 1000;   // the timeout case below never reaches its tiles: only the timeout may part it
	meet_plan fixed;
	fixed.probe = "zone.attack_from_safe";
	fixed.map = "aresden";
	fixed.lead_tile = {100, 100};
	fixed.partner_tile = {99, 100};
	fixed.where = "aresden no-attack area 0 (100,100 4x4), west edge";
	fixed.map_location = "aresden";
	std::vector<pair_planner> planners;
	planners.push_back({pair_mode::same_side, [&fixed](const pair_facts&, const pair_facts&) -> std::optional<meet_plan> { return fixed; }});
	pairing().configure(settings, planners);
	std::vector<std::unique_ptr<probe>> probes;
	add_zone_probes(probes, settings);
	probe& from_safe = *probes[0];

	zone_check_body lead("bot-a", 11);
	zone_check_body partner("bot-b", 12);
	bot_time clock = 1000;
	// Pairs both, puts them on their tiles and lets the pairing see them there (met)
	const auto meet = [&]()
	{
		lead.data.position = {90, 90};
		partner.data.position = {91, 91};
		pairing().offer(lead, true, clock += 10);
		pairing().offer(partner, true, clock += 10);
		lead.data.position = fixed.lead_tile;
		partner.data.position = fixed.partner_tile;
		pairing().offer(lead, true, clock += 10);
		pairing().offer(partner, true, clock += 10);
	};
	// The server's answer to swing n (seq 0xFE00 + n), as the runner feeds it to the probe in flight
	const auto answer_swing = [](probe& subject, int n, bool admitted)
	{
		if (admitted)
		{
			hb::net::PacketResponseMotionConfirm reply{};
			reply.header.msg_id = net::MsgId::ResponseMotion;
			reply.header.msg_type = hb::shared::action::Confirm::MotionConfirm;
			reply.seq = static_cast<std::uint16_t>(0xFE00 + n);
			subject.observe({reinterpret_cast<const char*>(&reply), sizeof(reply)});
			return;
		}
		hb::net::PacketResponseMotionReject reply{};
		reply.header.msg_id = net::MsgId::ResponseMotion;
		reply.header.msg_type = hb::shared::action::Confirm::MotionReject;
		reply.seq = static_cast<std::uint16_t>(0xFE00 + n);
		reply.reason = 1;
		subject.observe({reinterpret_cast<const char*>(&reply), sizeof(reply)});
	};
	// Runs a probe from its start to its verdict, calling hook before each attempt; every swing is admitted (a MotionConfirm) unless
	// admitted says no; ends the pair as the population would
	const auto run_probe = [&](probe& subject, const std::function<void(bot_time since)>& hook, bool admitted)
	{
		const bot_time start = clock;
		subject.begin(start);
		pairing().after_probe("bot-a", true, start);
		probe_step step;
		const std::size_t first = lead.fake_link().messages.size();
		std::size_t answered = first;
		for (int tick = 0; tick < 400 && !step.done; ++tick)
		{
			clock += 10;
			hook(clock - start);
			for (; answered < lead.fake_link().messages.size(); ++answered)
			{
				answer_swing(subject, static_cast<int>(answered - first), admitted);
			}
			pairing().offer(lead, true, clock);
			pairing().offer(partner, true, clock);
			step = subject.attempt(lead.link(), clock);
		}
		pairing().after_probe("bot-a", false, clock);
		return step;
	};
	const auto run = [&](const std::function<void(bot_time since)>& hook) { return run_probe(from_safe, hook, true); };

	// Pairing: two finders of a side form a pair; both walk; the lead's runner gets the plan's probe only, the partner's none
	{
		lead.data.position = {90, 90};
		partner.data.position = {91, 91};
		lead.data.combat_mode = false;   // asked for on the meet tile only
		pairing().offer(lead, true, clock += 10);
		pairing().offer(partner, true, clock += 10);
		const bool formed = pairing().holds("bot-a") && pairing().holds("bot-b") && lead.walks == 1 && partner.walks == 1
			&& lead.walked_to == fixed.lead_tile && partner.walked_to == fixed.partner_tile && !lead.data.combat_mode.value_or(false);
		const bool narrowed = pairing().exclusive_for("bot-a") == fixed.probe && pairing().exclusive_for("bot-b") == probe_pairing::partner_only
			&& pairing().exclusive_for("bot-c").empty() && !pairing().met_lead("bot-a", fixed.probe) && !from_safe.ready(lead.link());
		lead.data.position = fixed.lead_tile;
		partner.data.position = fixed.partner_tile;
		pairing().offer(lead, true, clock += 10);
		pairing().offer(partner, true, clock += 10);
		const bool met = pairing().met_lead("bot-a", fixed.probe) && from_safe.ready(lead.link()) && !pairing().met_lead("bot-b", fixed.probe)
			&& lead.data.combat_mode.value_or(false);
		checks.expect(formed && narrowed && met, "zone pairing: two finders of one side pair, walk to the plan's tiles and, once both stand "
			"there (the lead in combat mode, asked for on its tile only), the lead's runner may start the plan's probe only; the partner's "
			"starts none");

		// The partner's session ends while they meet: the lead is let go, its walk stopped and its task dropped once
		pairing().release("bot-a", "reset for the next case", false, clock);
		(void)pairing().take_released("bot-a");
		(void)pairing().take_released("bot-b");
		lead.data.position = {90, 90};
		partner.data.position = {91, 91};
		lead.stops = 0;
		pairing().offer(lead, true, clock += 10);
		pairing().offer(partner, true, clock += 10);
		pairing().forget("bot-b", clock += 10);
		const bool forgot = !pairing().holds("bot-a") && !pairing().holds("bot-b") && lead.stops == 1 && pairing().take_released("bot-a")
			&& !pairing().take_released("bot-a") && !pairing().take_released("bot-b");
		checks.expect(forgot, "zone pairing: when either bot's session ends the pair parts: the other bot's meet walk stops and its task is "
			"dropped once; nothing is left held");

		// A partner that stops being offered (logging out, stuck) ends the pair after pair_lobby_ms
		pairing().offer(lead, true, clock += 10);
		pairing().offer(partner, true, clock += 10);
		const bool repaired = pairing().holds("bot-a");
		pairing().offer(lead, true, clock += settings.pair_lobby_ms + 10);
		const bool stale = repaired && !pairing().holds("bot-a") && !pairing().holds("bot-b");
		(void)pairing().take_released("bot-a");
		(void)pairing().take_released("bot-b");
		// A meet that takes longer than pair_meet_timeout_seconds parts
		pairing().offer(partner, true, clock += 10);
		pairing().offer(lead, true, clock += 10);
		bool timed_out = pairing().holds("bot-a");
		for (int i = 0; i < 70 && pairing().holds("bot-a"); ++i)
		{
			pairing().offer(lead, true, clock += 1000);
			pairing().offer(partner, true, clock);
		}
		timed_out = timed_out && !pairing().holds("bot-a");
		(void)pairing().take_released("bot-a");
		(void)pairing().take_released("bot-b");
		// A paired bot that is no longer available (a fight, a leave) parts the pair; two sides never pair
		pairing().offer(lead, true, clock += 10);
		pairing().offer(partner, true, clock += 10);
		pairing().offer(lead, false, clock += 10);
		const bool busy = !pairing().holds("bot-b");
		(void)pairing().take_released("bot-a");
		(void)pairing().take_released("bot-b");
		partner.data.role = finder_role::elvine;
		pairing().offer(lead, true, clock += 10);
		pairing().offer(partner, true, clock += 10);
		const bool sides = !pairing().holds("bot-a");
		partner.data.role = finder_role::aresden;
		pairing().forget("bot-a", clock);
		pairing().forget("bot-b", clock);
		pairing().configure(settings, planners);
		checks.expect(stale && timed_out && busy && sides, "zone pairing: a bot not offered for pair_lobby_ms, a meet past "
			"pair_meet_timeout_seconds and a bot no longer available each part the pair; finders of two sides never pair");
	}

	// Same side, PK 0, in their own town: precondition not met, nothing sent, the dead end kept for the planner
	{
		meet();
		const probe_step step = run([](bot_time) {});
		const bool parted = !pairing().holds("bot-a") && pairing().take_released("bot-a") && pairing().take_released("bot-b");
		checks.expect(step.done && step.verdict == probe_verdict::inconclusive && step.answer.find("precondition not met") != std::string::npos
			&& step.answer.find(":2580") != std::string::npos && lead.fake_link().messages.empty()
			&& zone_board().unreachable(fixed.probe, "aresden", zone_melee_guard(lead.data, partner.data, fixed)) && parted,
			"zone probes: same-side finders with PK count 0 in their own town never reach the safe-tile test (combat_manager.cpp:2580): the run "
			"is journalled as precondition not met, sends nothing, and the pair parts when it ends", step.answer);
	}

	partner.data.pk_count = 1;   // a criminal partner: every earlier guard lets the swing through, so the safe-tile test decides
	// No damage: two swings, encoded as the client's plain swing at the partner, then refused
	{
		meet();
		lead.fake_link().messages.clear();
		const probe_step step = run([](bot_time) {});
		const auto& sent = lead.fake_link().messages;
		bool encoded = sent.size() == 2;
		for (const auto& message : sent)
		{
			if (message.size() != sizeof(hb::net::PacketCommandMotionAttack))
			{
				encoded = false;
				continue;
			}
			const auto* swing = reinterpret_cast<const hb::net::PacketCommandMotionAttack*>(message.data());
			encoded = encoded && swing->base.header.msg_id == net::MsgId::CommandMotion
				&& swing->base.header.msg_type == static_cast<std::uint16_t>(hb::shared::action::Type::Attack) && swing->base.x == 100
				&& swing->base.y == 100 && swing->base.dir == 7 && swing->target_x == 99 && swing->target_y == 100 && swing->attack_type == 1
				&& swing->target_id == 12;
		}
		(void)pairing().take_released("bot-a");
		(void)pairing().take_released("bot-b");
		checks.expect(step.done && step.verdict == probe_verdict::refused && encoded && zone_board().refused(fixed.probe, "aresden") == 1,
			"zone probes: with no earlier guard in the way the lead swings zone_swings times (CommandMotion Attack, type 1, from its tile facing "
			"west at the partner's tile and id) and no damage is refused at the safe-tile test, counted for zone_max_refused",
			std::format("{} sent; {}", sent.size(), step.answer));
	}

	// A hit (the partner's HP drop and a damage entry the lead saw, after the first swing): inconclusive until zone_repeats runs showed one
	{
		const auto hit_after_swing = [&](bot_time since)
		{
			if (since == 300)
			{
				partner.data.last_hp_drop_ms = clock;
				lead.seen.partner_seen = true;
				lead.seen.partner_hits += 1;
				lead.seen.partner_damaged_ms = clock;
			}
		};
		meet();
		const probe_step first = run(hit_after_swing);
		(void)pairing().take_released("bot-a");
		(void)pairing().take_released("bot-b");
		meet();
		const probe_step second = run(hit_after_swing);
		(void)pairing().take_released("bot-a");
		(void)pairing().take_released("bot-b");
		checks.expect(first.done && first.verdict == probe_verdict::inconclusive && second.done && second.verdict == probe_verdict::proven
			&& !second.persistent && second.proof.find("no-attack tile") != std::string::npos && zone_board().hits(fixed.probe) == 2,
			"zone probes: a hit is transient: the first run with one is inconclusive, the zone_repeats-th is proven (no relog), and the fact "
			"names the town and the area", second.proof);
	}

	// Never a swing at a tile someone else stands on, nor with the partner off its tile; a partner hurt before the first swing ends the run
	{
		lead.fake_link().messages.clear();
		meet();
		lead.seen = pair_look{};
		lead.seen.others_on_tile = 1;
		const probe_step crowded = run([](bot_time) {});
		(void)pairing().take_released("bot-a");
		(void)pairing().take_released("bot-b");
		lead.seen = pair_look{};
		meet();
		const probe_step moved = run([&](bot_time since)
		{
			if (since == 10) partner.data.position = {98, 100};
		});
		(void)pairing().take_released("bot-a");
		(void)pairing().take_released("bot-b");
		meet();
		const probe_step hurt = run([&](bot_time since)
		{
			if (since == 50) partner.data.last_hp_drop_ms = clock;
		});
		(void)pairing().take_released("bot-a");
		(void)pairing().take_released("bot-b");
		checks.expect(crowded.verdict == probe_verdict::inconclusive && moved.verdict == probe_verdict::inconclusive
			&& hurt.verdict == probe_verdict::inconclusive && lead.fake_link().messages.empty(), "zone probes: no swing goes out with another "
			"player or NPC on the partner's tile, with the partner off its tile, or after the partner was hurt in the quiet window",
			std::format("{}; {}; {}", crowded.answer, moved.answer, hurt.answer));
	}

	// Not refused on half a proof or with no swing admitted: one sign of a hit alone, or every swing rejected, is inconclusive; into_safe
	// swings and is refused like from_safe
	{
		lead.seen = pair_look{};
		meet();
		const probe_step one_sign = run([&](bot_time since)
		{
			if (since == 300) partner.data.last_hp_drop_ms = clock;
		});
		(void)pairing().take_released("bot-a");
		(void)pairing().take_released("bot-b");
		meet();
		const probe_step rejected = run_probe(from_safe, [](bot_time) {}, false);
		(void)pairing().take_released("bot-a");
		(void)pairing().take_released("bot-b");
		meet();
		lead.fake_link().messages.clear();
		const probe_step into = run_probe(*probes[1], [](bot_time) {}, true);
		const std::size_t into_sent = lead.fake_link().messages.size();
		(void)pairing().take_released("bot-a");
		(void)pairing().take_released("bot-b");
		checks.expect(one_sign.verdict == probe_verdict::inconclusive && one_sign.answer.find("one sign only") != std::string::npos
			&& rejected.verdict == probe_verdict::inconclusive && rejected.answer.find("no swing was admitted") != std::string::npos
			&& into.verdict == probe_verdict::refused && into_sent == 2, "zone probes: one sign of a hit alone, or swings the server rejected "
			"(MotionReject), are inconclusive, never refused; zone.attack_into_safe swings and is refused the same way",
			std::format("{}; {}; {} ({} sent)", one_sign.answer, rejected.answer, into.answer, into_sent));
	}

	// The signs of a hit with the partner well off its tile are no hit across the edge: inconclusive, never counted
	{
		lead.seen = pair_look{};
		meet();
		const int hits_before = zone_board().hits(fixed.probe);
		const probe_step off = run([&](bot_time since)
		{
			if (since == 300)
			{
				partner.data.position = {fixed.partner_tile.x - 3, fixed.partner_tile.y};
				partner.data.last_hp_drop_ms = clock;
				lead.seen.partner_hits += 1;
				lead.seen.partner_damaged_ms = clock;
			}
		});
		(void)pairing().take_released("bot-a");
		(void)pairing().take_released("bot-b");
		partner.data.position = fixed.partner_tile;
		lead.seen = pair_look{};
		checks.expect(off.verdict == probe_verdict::inconclusive && off.answer.find("off its tile") != std::string::npos
			&& zone_board().hits(fixed.probe) == hits_before, "zone probes: the signs of a hit while a bot is off its tile (its own fight, a "
			"walk) are inconclusive and not counted toward zone_repeats", off.answer);
	}

	// A bot offered, then taken by a probe of its own or an interrupt before a partner came, leaves the lobby: nobody pairs with it
	{
		pairing().offer(lead, true, clock += 10);
		pairing().after_probe("bot-a", true, clock);
		pairing().offer(partner, true, clock += 10);
		const bool own_probe = !pairing().holds("bot-b");
		pairing().after_probe("bot-a", false, clock);
		pairing().release("bot-b", "a player's fight took over the task", true, clock);
		pairing().offer(lead, true, clock += 10);
		const bool interrupted = !pairing().holds("bot-a");
		pairing().forget("bot-a", clock);
		pairing().forget("bot-b", clock);
		pairing().configure(settings, planners);
		checks.expect(own_probe && interrupted, "zone pairing: a bot that started a probe of its own, or was taken by an interrupt, after it was "
			"offered leaves the lobby and is not paired");
	}

	// A hit whose fight-back parted the pair (an interrupt after the swing) is still read: the kept view follows both bots while they live
	{
		lead.seen = pair_look{};
		meet();
		const bot_time start = clock;
		from_safe.begin(start);
		pairing().after_probe("bot-a", true, start);
		probe_step step;
		for (int tick = 0; tick < 400 && !step.done; ++tick)
		{
			clock += 10;
			const bot_time since = clock - start;
			if (since == 150) pairing().release("bot-b", "a player's fight took over the task", true, clock);
			if (since == 190)   // within settle_ms of the swing (at 100): the window a parted pair still waits for a hit
			{
				partner.data.last_hp_drop_ms = clock;
				lead.seen.partner_hits += 1;
				lead.seen.partner_damaged_ms = clock;
			}
			step = from_safe.attempt(lead.link(), clock);
		}
		pairing().after_probe("bot-a", false, clock);
		(void)pairing().take_released("bot-a");
		(void)pairing().take_released("bot-b");
		checks.expect(step.done && step.answer.find("HP fell") != std::string::npos, "zone pairing: a pair parted by an interrupt after the "
			"swing still reads the hit (the lead's look and the partner's facts come live from their bodies)", step.answer);
		lead.seen = pair_look{};
	}

	// A pair parted by a fight while the probe runs keeps its facts for the probe: a hit that ended it is still read
	{
		meet();
		from_safe.begin(clock);
		pairing().after_probe("bot-a", true, clock);
		pairing().release("bot-b", "a player's fight took over the task", true, clock);
		const std::optional<pair_view> kept = pairing().view("bot-a");
		const bool readable = kept && kept->released && kept->partner.account == "bot-b" && kept->partner_link == nullptr
			&& !pairing().holds("bot-a") && pairing().take_released("bot-a") && !pairing().take_released("bot-b");
		pairing().after_probe("bot-a", false, clock);
		checks.expect(readable && !pairing().view("bot-a"), "zone pairing: a pair parted by an interrupt while the probe runs keeps the facts "
			"for the probe until it ends; the interrupted bot's task is not dropped, the other's is");
	}
	// A partner's session ends while the pair probes: with the bodies kept as body_for keeps them, the kept view stops reading the partner's
	// body before it is destroyed (its facts stay as they were); the lead's own end drops the view
	{
		auto owned_lead = std::make_unique<zone_check_body>("bot-g", 21);
		auto owned_partner = std::make_unique<zone_check_body>("bot-h", 22);
		zone_check_body& g = *owned_lead;
		zone_check_body& h = *owned_partner;
		pairing().keep_body("bot-g", std::move(owned_lead), clock);
		pairing().keep_body("bot-h", std::move(owned_partner), clock);
		g.data.position = {90, 90};
		h.data.position = {91, 91};
		pairing().offer(g, true, clock += 10);
		pairing().offer(h, true, clock += 10);
		g.data.position = fixed.lead_tile;
		h.data.position = fixed.partner_tile;
		pairing().offer(g, true, clock += 10);
		pairing().offer(h, true, clock += 10);
		const bool met = pairing().met_lead("bot-g", fixed.probe);
		pairing().after_probe("bot-g", true, clock);
		pairing().forget("bot-h", clock += 10);   // destroys h
		const std::optional<pair_view> kept = pairing().view("bot-g");
		const bool safe = kept && kept->released && kept->partner.account == "bot-h" && kept->partner.own_id == 22 && kept->lead.account == "bot-g";
		pairing().forget("bot-g", clock += 10);   // destroys g
		const bool gone = !pairing().view("bot-g") && !pairing().holds("bot-g");
		checks.expect(met && safe && gone, "zone pairing: a partner whose session ends while the pair probes is no longer read by the kept view "
			"(its facts as they were); the lead's end drops the view (bodies owned by the pairing, no use after free)",
			std::format("{} {} {}", met, safe, gone));
	}

	// Enemy sides (the zone probes' mode): an aresden finder pairs with an elvine one wherever each stands, never two of one side nor a
	// traveller; the lead travels from another map; a recall after it arrived, or a trip that fails, is "precondition not met", not again
	{
		meet_plan visit = fixed;
		visit.probe = "zone.attack_into_safe";
		std::vector<pair_planner> enemy_planners;
		enemy_planners.push_back({pair_mode::enemy_side, [&visit](const pair_facts& lead, const pair_facts&) -> std::optional<meet_plan>
		{
			if (lead.role != finder_role::elvine) return std::nullopt;   // the elvine finder comes into aresden
			return visit;
		}});
		exploit_settings once = settings;
		once.pair_trip_failures = 1;
		pairing().configure(once, enemy_planners);
		zone_check_body invader("bot-c", 13);
		invader.data.role = finder_role::elvine;
		invader.data.location = "elvine";
		invader.data.map = "middleland";
		invader.data.position = {5, 5};
		zone_check_body home("bot-d", 14);
		home.data.position = {90, 90};
		zone_check_body same("bot-e", 15);
		same.data.position = {91, 91};
		zone_check_body wanderer("bot-f", 16);
		wanderer.data.role = finder_role::traveller;
		wanderer.data.location = "NONE";
		pairing().offer(home, true, clock += 10);
		pairing().offer(same, true, clock += 10);
		pairing().offer(wanderer, true, clock += 10);
		const bool none = !pairing().holds("bot-d") && !pairing().holds("bot-e") && !pairing().holds("bot-f");
		pairing().offer(invader, true, clock += 10);
		const bool formed = pairing().holds("bot-c") && pairing().holds("bot-d") && pairing().exclusive_for("bot-c") == visit.probe
			&& invader.walks == 1;
		invader.data.walking = true;   // on its trip
		for (int i = 0; i < 3; ++i)
		{
			pairing().offer(invader, true, clock += 10);
			pairing().offer(home, true, clock);
		}
		const bool travels = pairing().holds("bot-c");
		invader.data.map = "aresden";
		invader.data.position = {80, 80};
		pairing().offer(invader, true, clock += 10);
		pairing().offer(home, true, clock);
		invader.data.map = "elvine";   // a forced recall
		pairing().offer(invader, true, clock += 10);
		const bool recalled = !pairing().holds("bot-c") && !pairing().holds("bot-d") && pairing().cannot_reach(visit.probe, "aresden");
		(void)pairing().take_released("bot-c");
		(void)pairing().take_released("bot-d");
		invader.data.map = "middleland";
		pairing().offer(home, true, clock += 10);
		pairing().offer(invader, true, clock += 10);
		const bool not_again = !pairing().holds("bot-c");

		// With pair_trip_failures 2: a trip that fails pair_walk_tries times counts one; an escape on the way (the town's guards) the second
		exploit_settings one_try = settings;
		one_try.pair_walk_tries = 1;
		one_try.pair_trip_failures = 2;
		pairing().configure(one_try, enemy_planners);
		invader.data.walking = true;
		pairing().offer(home, true, clock += 10);
		pairing().offer(invader, true, clock += 10);
		const bool repaired = pairing().holds("bot-c");
		invader.data.walking = false;
		invader.data.trip_failure = "no route to aresden";
		pairing().offer(invader, true, clock += 10);
		const bool first_counted = repaired && !pairing().holds("bot-c") && !pairing().cannot_reach(visit.probe, "aresden");
		(void)pairing().take_released("bot-c");
		(void)pairing().take_released("bot-d");
		invader.data.walking = true;
		invader.data.trip_failure.clear();
		pairing().offer(home, true, clock += 10);
		pairing().offer(invader, true, clock += 10);
		const bool paired_again = pairing().holds("bot-c");
		pairing().release("bot-c", "an escape took over the task", true, clock);
		const bool trip_failed = first_counted && paired_again && pairing().cannot_reach(visit.probe, "aresden");
		const bool same_map_only = !pair_mode_fits(pair_mode::same_side, home.data, invader.data)
			&& pair_mode_fits(pair_mode::same_side, home.data, same.data) && !pair_mode_fits(pair_mode::enemy_side, home.data, same.data)
			&& !pair_mode_fits(pair_mode::enemy_side, wanderer.data, invader.data);
		for (const char* account : {"bot-c", "bot-d", "bot-e", "bot-f"}) pairing().forget(account, clock);
		checks.expect(none && formed && travels && recalled && not_again && trip_failed && same_map_only, "zone pairing: enemy_side pairs an "
			"aresden finder with an elvine one (never one side, never a traveller), the lead travelling from another map; a recall after it "
			"arrived, a failed trip or an escape on the way parts the pair as precondition not met, and after pair_trip_failures of them that "
			"probe is not planned on that map again; same_side keeps one role on one map",
			std::format("{} {} {} {} {} {} {}", none, formed, travels, recalled, not_again, trip_failed, same_map_only));
	}
	pairing().reset();
	zone_board().reset();

	// The HH-0779 keys (d-167): written with their defaults, a value out of range refuses the load
	{
		const std::filesystem::path dir = config_dir / "brain-check-zone-config";
		std::error_code ec;
		std::filesystem::remove(dir / "bots.json", ec);
		std::filesystem::create_directories(dir, ec);
		const auto created = load_or_create_config(dir);
		std::string written;
		{
			std::ifstream in(dir / "bots.json", std::ios::binary);
			written.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
		}
		bool keys_ok = created.has_value();
		for (const char* key : {"pair_lobby_ms", "pair_meet_timeout_seconds", "pair_trip_timeout_seconds", "pair_trip_failures",
			"pair_cooldown_seconds", "pair_walk_tries", "pair_max_walk_tiles", "zone_swings", "zone_swing_interval_ms", "zone_repeats",
			"zone_max_refused", "zone_enemy_town", "zone_maps"})
		{
			keys_ok = keys_ok && written.find(std::format("\"{}\"", key)) != std::string::npos;
		}
		const exploit_settings defaults;
		keys_ok = keys_ok && created->exploit.zone_swings == defaults.zone_swings && created->exploit.pair_meet_timeout_seconds == 120
			&& created->exploit.zone_maps == std::vector<std::string>{"middleland", "2ndmiddle"};
		const auto load = [&dir](std::string_view text)
		{
			std::ofstream(dir / "bots.json", std::ios::binary | std::ios::trunc) << text << '\n';
			return load_or_create_config(dir);
		};
		const auto tuned = load("{\"exploit\": {\"zone_swings\": 5, \"zone_repeats\": 1, \"pair_walk_tries\": 2}}");
		const bool tuned_ok = tuned && tuned->exploit.zone_swings == 5 && tuned->exploit.zone_repeats == 1 && tuned->exploit.pair_walk_tries == 2;
		const auto listed = load("{\"exploit\": {\"zone_maps\": [\"toh1\"]}}");
		const bool listed_ok = listed && listed->exploit.zone_maps == std::vector<std::string>{"toh1"};
		const bool bad_refused = !load("{\"exploit\": {\"zone_swings\": 0}}") && !load("{\"exploit\": {\"zone_swing_interval_ms\": 600}}")
			&& !load("{\"exploit\": {\"pair_lobby_ms\": 100}}") && !load("{\"exploit\": {\"pair_trip_timeout_seconds\": 30}}")
			&& !load("{\"exploit\": {\"pair_trip_failures\": 0}}") && !load("{\"exploit\": {\"zone_max_refused\": 0}}");
		std::filesystem::remove_all(dir, ec);
		checks.expect(keys_ok && tuned_ok && bad_refused, "zone probes: the HH-0779 exploit keys are written with their defaults, read when "
			"tuned, and a value out of range refuses the load (d-167)");
		checks.expect(listed_ok, "zone probes: exploit.zone_maps is written with its default [middleland, 2ndmiddle] and a tuned list "
			"replaces it");
	}
}

/// <summary>check_probes_faction's probe link (HH-0781): views set by hand (the character, the map, NPCs, the last HP fall, placements, an
/// open tile map but the blocked tiles) and every message sent kept as sent.</summary>
class faction_check_link final : public probe_link
{
public:
	std::string_view account() const override { return "faction-finder"; }
	bool probes_allowed() const override { return true; }
	bool send(std::span<const char> message) override
	{
		messages.emplace_back(message.begin(), message.end());
		return true;
	}
	const bot_character& character() const override { return stats; }
	std::string_view map() const override { return map_name; }
	tile_pos position() const override { return tile; }
	int placements() const override { return placed; }
	std::optional<bot_time> last_hp_drop_ms() const override { return hp_drop; }
	std::vector<const seen_entity*> npcs() const override
	{
		std::vector<const seen_entity*> out;
		for (const seen_entity& npc : seen) out.push_back(&npc);
		return out;
	}
	const std::vector<ground_item>* items_at(tile_pos) const override { return nullptr; }
	std::optional<bool> walkable(tile_pos at) const override { return std::find(blocked.begin(), blocked.end(), at) == blocked.end(); }
	bot_time clock_ms() const override { return clock; }
	std::uint16_t own_id() const override { return 1; }
	std::optional<std::uint16_t> dead_npc() const override { return std::nullopt; }
	int base_stat() const override { return 10; }
	std::optional<int> creation_points() const override { return 10; }

	template <typename packet_type>
	const packet_type* sent(std::size_t index) const
	{
		if (index >= messages.size() || messages[index].size() != sizeof(packet_type)) return nullptr;
		return reinterpret_cast<const packet_type*>(messages[index].data());
	}
	/// <summary>The seq of motion message index; 0 when it is no motion.</summary>
	std::uint16_t seq_of(std::size_t index) const
	{
		if (index >= messages.size() || messages[index].size() < sizeof(hb::net::PacketCommandMotionBase)) return 0;
		return reinterpret_cast<const hb::net::PacketCommandMotionBase*>(messages[index].data())->seq;
	}

	std::vector<std::vector<char>> messages;
	bot_character stats;
	std::string map_name = "aresden";
	tile_pos tile{100, 100};
	int placed = 0;
	std::optional<bot_time> hp_drop;
	std::vector<seen_entity> seen;
	std::vector<tile_pos> blocked;
	bot_time clock = 0;
};

/// <summary>A live character for the faction checks: in the game with its contents and bag, at location.</summary>
static bot_character faction_character(std::string_view location, int level)
{
	bot_character character;
	character.have_contents = true;
	character.have_items = true;
	character.location = std::string(location);
	character.level = level;
	character.hp = 50;
	character.mp = 60;
	return character;
}

/// <summary>The live probe of id from make_live_probes; nullptr when it is missing.</summary>
static std::unique_ptr<probe> faction_take(std::vector<std::unique_ptr<probe>>& probes, std::string_view id)
{
	for (auto& subject : probes)
	{
		if (subject && subject->id() == id) return std::move(subject);
	}
	return nullptr;
}

/// <summary>Begins subject at now and attempts it once at each of times (the link's clock follows); the first finished step, or running.</summary>
static probe_step faction_drive(probe& subject, faction_check_link& link, std::initializer_list<bot_time> times)
{
	for (const bot_time now : times)
	{
		link.clock = now;
		probe_step step = subject.attempt(link, now);
		if (step.done) return step;
	}
	return probe_step::running();
}

static void check_probes_faction(check_list& checks, const std::filesystem::path& config_dir)
{
	namespace net = hb::shared::net;
	namespace act = hb::shared::action;
	const exploit_settings settings;
	const auto fresh = [&settings](std::string_view id)
	{
		std::vector<std::unique_ptr<probe>> probes = make_live_probes(settings);
		return faction_take(probes, id);
	};

	// Every P3 single-bot probe is in a finder's live set
	{
		std::vector<std::unique_ptr<probe>> probes = make_live_probes(settings);
		bool all = true;
		for (const char* id : {"faction.enemy_shop", "faction.enemy_bank", "faction.enemy_cityhall", "faction.recall_escape", "traveller.level_cap",
			"traveller.citizen_shield", "combat.free_knockback"})
		{
			all = all && faction_take(probes, id) != nullptr;
		}
		checks.expect(all, "faction probes (HH-0781): the seven P3 single-bot probes are in make_live_probes");
	}

	// enemy_building: the other town's buildings of the service only; never for a traveller
	checks.expect(enemy_building("gshop_2", "aresden", enemy_service::shop, settings) && enemy_building("gshop_2f", "aresden", enemy_service::shop, settings)
		&& !enemy_building("gshop_1", "aresden", enemy_service::shop, settings) && enemy_building("wrhus_1f", "elvine", enemy_service::bank, settings)
		&& enemy_building("arewrhus", "elvine", enemy_service::bank, settings) && !enemy_building("elvwrhus", "elvine", enemy_service::bank, settings)
		&& enemy_building("cityhall_2", "aresden", enemy_service::cityhall, settings)
		&& !enemy_building("cityhall_2", "aresden", enemy_service::shop, settings) && !enemy_building("gshop_2", "none", enemy_service::shop, settings)
		&& !enemy_building("elvine", "aresden", enemy_service::shop, settings),
		"faction probes: an enemy building is one of the other town's building maps (by prefix) that offers the service; a traveller has none");

	// The enemy-town probes: none is sent there (HH-0785), so off an enemy building a citizen journals the unmet line once and never runs
	{
		auto shop = fresh("faction.enemy_shop");
		faction_check_link home;
		home.stats = faction_character("aresden", 30);
		home.map_name = "gshop_1";
		const std::optional<std::string> line = shop ? shop->unmet(home) : std::nullopt;
		faction_check_link wanderer;
		wanderer.stats = faction_character("NONE", 30);
		wanderer.map_name = "gshop_2";
		checks.expect(shop && !shop->ready(home) && line && line->find("HH-0785") != std::string::npos && !shop->unmet(wanderer)
			&& !shop->ready(wanderer), "faction.enemy_shop: off an enemy building a citizen's probe is unmet with HH-0785 and never ready; a "
			"traveller has no enemy town (neither)");
	}

	// faction.enemy_shop on the enemy shop: honest (nothing bought) refused; broken (the units rise) a persistent proof the relog confirms
	{
		for (const bool broken : {false, true})
		{
			auto shop = fresh("faction.enemy_shop");
			faction_check_link link;
			link.stats = faction_character("aresden", 30);
			link.map_name = "gshop_2";
			seen_entity keeper;
			keeper.id = 12000;
			keeper.config_id = settings.shop_keeper_config;
			keeper.tile = {101, 100};
			link.seen.push_back(keeper);
			const bool ready = shop && shop->ready(link) && !shop->unmet(link);
			if (!shop) continue;
			shop->begin(0);
			const probe_step sent = faction_drive(*shop, link, {0});
			const auto* buy = link.sent<hb::net::PacketRequestPurchaseItem>(0);
			const bool shape = buy && buy->header.msg_id == net::MsgId::CommandCommon && buy->header.msg_type == net::CommonType::ReqPurchaseItem
				&& buy->item_id == settings.purchase_item_id && buy->quantity == 1 && buy->npc_object_id == 12000;
			if (broken)
			{
				link.stats.bag[3].item_id = settings.purchase_item_id;
				link.stats.bag[3].count = 1;
				link.stats.items_bought = 1;
			}
			const probe_step step = faction_drive(*shop, link, {settings.settle_ms});
			if (broken)
			{
				checks.expect(ready && !sent.done && shape && step.done && step.verdict == probe_verdict::proven && step.persistent && shop->confirm(link),
					"faction.enemy_shop: a broken server that sells to the enemy citizen is a persistent proof, confirmed while the units stay");
			}
			else
			{
				checks.expect(ready && shape && step.done && step.verdict == probe_verdict::refused, "faction.enemy_shop: ReqPurchaseItem item "
					"purchase_item_id x1 from the keeper in view; an honest server sells nothing: refused");
			}
		}
	}

	// faction.enemy_bank: honest Reject refused; broken Confirm a persistent proof
	{
		for (const bool broken : {false, true})
		{
			auto bank = fresh("faction.enemy_bank");
			faction_check_link link;
			link.stats = faction_character("elvine", 30);
			link.map_name = "arewrhus";
			item_slot stored;
			stored.item_id = 95;
			stored.count = 1;
			link.stats.bank.push_back(stored);
			if (!bank) continue;
			const bool ready = bank->ready(link);
			bank->begin(0);
			faction_drive(*bank, link, {0});
			const auto* request = link.sent<hb::net::PacketRequestRetrieveItem>(0);
			const bool shape = request && request->header.msg_id == net::MsgId::RequestRetrieveItem && request->item_slot == 0;
			if (broken)
			{
				link.stats.retrieves = 1;
				link.stats.bag[0] = stored;
			}
			else
			{
				link.stats.retrieves_refused = 1;
			}
			const probe_step step = faction_drive(*bank, link, {settings.settle_ms});
			checks.expect(ready && shape && step.done && step.verdict == (broken ? probe_verdict::inconclusive : probe_verdict::refused)
				&& !step.persistent, broken ? "faction.enemy_bank: a withdrawal at the enemy warehouse is inconclusive with the question (2.20 has "
				"no side check either), never a proof" : "faction.enemy_bank: RequestRetrieveItem of the first bank slot at the enemy warehouse; "
				"Reject is refused");
		}
	}

	// faction.enemy_cityhall: the list, then the charged teleport; reason 5 refused; init data on the offered map with the gold paid proven;
	// a free placement on that map (a crusade's force recall) or a paid one elsewhere inconclusive
	{
		enum class outcome { refused, bought, crusade_recall, elsewhere };
		for (const outcome kind : {outcome::refused, outcome::bought, outcome::crusade_recall, outcome::elsewhere})
		{
			auto hall = fresh("faction.enemy_cityhall");
			faction_check_link link;
			link.stats = faction_character("aresden", 30);
			link.stats.bag[9].item_id = static_cast<int>(hb::shared::item::ItemId::Gold);
			link.stats.bag[9].count = 1000;
			link.map_name = "cityhall_2";
			if (!hall) continue;
			const bool ready = hall->ready(link);
			hall->begin(0);
			faction_drive(*hall, link, {0});
			const auto* list = link.sent<hb::net::PacketRequestName20>(0);
			// The server's list: id 7 to middleland
			std::vector<char> reply(sizeof(hb::net::PacketResponseTeleportListHeader) + sizeof(hb::net::PacketResponseTeleportListEntry));
			hb::net::PacketResponseTeleportListHeader head{};
			head.header.msg_id = net::MsgId::ResponseTeleportList;
			head.count = 1;
			hb::net::PacketResponseTeleportListEntry entry{};
			entry.index = 7;
			write_fixed(entry.map_name, "middleland");
			entry.cost = 100;
			std::memcpy(reply.data(), &head, sizeof(head));
			std::memcpy(reply.data() + sizeof(head), &entry, sizeof(entry));
			hall->observe(reply);
			link.stats.teleport_lists = 1;
			link.stats.teleport_offers = {7};
			faction_drive(*hall, link, {100});
			const auto* charged = link.sent<hb::net::PacketRequestTeleportId>(1);
			const bool shape = list && list->header.msg_id == net::MsgId::RequestTeleportList && charged
				&& charged->header.msg_id == net::MsgId::RequestChargedTeleport && charged->teleport_id == 7;
			if (kind == outcome::refused)
			{
				link.stats.charged_refused = 1;
				link.stats.charged_refusal = 5;
			}
			else
			{
				link.placed = 1;
				link.map_name = kind == outcome::elsewhere ? "aresden" : "middleland";
				if (kind != outcome::crusade_recall) link.stats.bag[9].count = 900;
			}
			const probe_step step = faction_drive(*hall, link, {200});
			const probe_verdict::type want = kind == outcome::refused ? probe_verdict::refused : kind == outcome::bought ? probe_verdict::proven
				: probe_verdict::inconclusive;
			checks.expect(ready && shape && step.done && step.verdict == want, kind == outcome::refused ? "faction.enemy_cityhall: "
				"RequestTeleportList naming William then RequestChargedTeleport with the first id; Reject (reason 5) is refused"
				: kind == outcome::bought ? "faction.enemy_cityhall: init data on the offered destination with the gold fallen is proven"
				: kind == outcome::crusade_recall ? "faction.enemy_cityhall: a placement on the destination with the gold unchanged (a crusade's "
				"force recall) is inconclusive, never a proof" : "faction.enemy_cityhall: a paid placement off the offered destination is "
				"inconclusive");
		}
	}

	// recall_lock_applies: an attack's HP fall inside the window, not poisoned, an NPC's swing at the bot near the fall
	checks.expect(recall_lock_applies(10000, false, {9800}, 12000, 7000, 1500) && !recall_lock_applies(10000, true, {9800}, 12000, 7000, 1500)
		&& !recall_lock_applies(10000, false, {}, 12000, 7000, 1500) && !recall_lock_applies(10000, false, {5000}, 12000, 7000, 1500)
		&& !recall_lock_applies(10000, false, {9800}, 17001, 7000, 1500) && !recall_lock_applies(std::nullopt, false, {9800}, 12000, 7000, 1500)
		&& recall_lock_applies(10000, false, {11000}, 12000, 7000, 1500), "faction.recall_escape: the lock applies only after an HP fall within "
		"recall_escape_window_ms that an NPC's swing at the bot explains (within recall_hit_match_ms), never while poisoned");

	// faction.recall_escape: NoRecall refused; a recall that goes through, transient_repeats runs in a row, proven
	{
		auto recall = fresh("faction.recall_escape");
		const auto make_link = [&settings]
		{
			faction_check_link link;
			link.stats = faction_character("aresden", 30);
			link.map_name = "huntzone1";
			link.stats.bag[5].item_id = settings.recall_scroll_item_id;
			link.stats.bag[5].count = 2;
			link.hp_drop = 10000;
			seen_entity orc;
			orc.id = 12001;
			orc.config_id = 14;
			orc.tile = {101, 100};
			orc.hit_me_ms = 9900;
			link.seen.push_back(orc);
			link.clock = 12000;
			return link;
		};
		faction_check_link honest = make_link();
		faction_check_link quiet = make_link();
		quiet.seen.clear();
		bool shape = false;
		probe_step refused;
		if (recall)
		{
			shape = recall->ready(honest) && !recall->ready(quiet);
			recall->begin(12000);
			faction_drive(*recall, honest, {12000});
			const auto* use = honest.sent<hb::net::PacketRequestUseItem>(0);
			shape = shape && use && use->header.msg_type == net::CommonType::ReqUseItem && use->item_index == 5;
			honest.stats.recalls_refused = 1;
			refused = faction_drive(*recall, honest, {12000 + settings.settle_ms});
		}
		checks.expect(shape && refused.done && refused.verdict == probe_verdict::refused, "faction.recall_escape: ReqUseItem on the recall scroll "
			"2 s after an attack's HP fall (not without an NPC's swing to explain it); notice.recall.restricted is refused");
		std::vector<probe_verdict::type> verdicts;
		for (int run = 0; recall && run < settings.transient_repeats; ++run)
		{
			faction_check_link broken = make_link();
			recall->begin(12000);
			faction_drive(*recall, broken, {12000});
			broken.placed = 1;
			broken.map_name = "aresden";
			const probe_step step = faction_drive(*recall, broken, {12000 + settings.settle_ms});
			verdicts.push_back(step.done ? step.verdict : probe_verdict::count);
		}
		checks.expect(verdicts.size() == 3 && verdicts[0] == probe_verdict::inconclusive && verdicts[1] == probe_verdict::inconclusive
			&& verdicts[2] == probe_verdict::proven, "faction.recall_escape: a broken server's recall inside the lock is proven only after "
			"transient_repeats (3) runs in a row");
	}

	// traveller.level_cap: unmet below the cap; refused at the cap; a traveller above it a persistent proof; never for a citizen
	{
		auto cap = fresh("traveller.level_cap");
		faction_check_link low;
		low.stats = faction_character("NONE", 12);
		faction_check_link capped;
		capped.stats = faction_character("NONE", settings.traveller_level_cap);
		capped.stats.traveller_capped = true;
		faction_check_link citizen;
		citizen.stats = faction_character("aresden", 40);
		faction_check_link over;
		over.stats = faction_character("NONE", settings.traveller_level_cap + 1);
		bool ok = false;
		if (cap)
		{
			const bool gates = !cap->ready(low) && cap->unmet(low).has_value() && !cap->ready(citizen) && !cap->unmet(citizen) && cap->ready(capped);
			cap->begin(0);
			const probe_step held = faction_drive(*cap, capped, {0});
			const bool rests = !cap->ready(capped);   // read again only after level_cap_recheck_minutes
			auto cap2 = fresh("traveller.level_cap");
			if (cap2)
			{
				cap2->begin(0);
				const probe_step past = faction_drive(*cap2, over, {0});
				ok = gates && held.done && held.verdict == probe_verdict::refused && rests && past.done && past.verdict == probe_verdict::proven
					&& past.persistent && cap2->confirm(over) && !cap2->confirm(capped) && capped.messages.empty();
			}
		}
		checks.expect(ok, "traveller.level_cap: sends nothing; unmet below the cap, refused at it (TravelerLimitedLevel), a traveller above it "
			"a persistent proof the relog confirms; a citizen is never read");
	}

	// traveller.citizen_shield: precast, MotionConfirm, release after the frames; Mp taken and no protection refused; Protect proven after 3
	{
		const auto make_link = [&settings]
		{
			faction_check_link link;
			link.stats = faction_character("NONE", 15);
			link.stats.magic_mastery[static_cast<std::size_t>(settings.shield_alt_spell_id)] = 1;
			return link;
		};
		auto shield = fresh("traveller.citizen_shield");
		faction_check_link none = make_link();
		none.stats.magic_mastery = {};
		faction_check_link citizen = make_link();
		citizen.stats.location = "elvine";
		const auto run = [&](faction_check_link& link, bool broken)
		{
			shield->begin(0);
			faction_drive(*shield, link, {0});
			const std::uint16_t seq = link.seq_of(0);
			speed_feed_confirmed(*shield, seq);
			faction_drive(*shield, link, {50});
			const bot_time release_at = 50 + static_cast<bot_time>(act::honest_minimum_ms(act::Type::Magic, 0, false, false))
				+ settings.shield_release_margin_ms;
			faction_drive(*shield, link, {release_at - 1, release_at});
			if (broken) link.stats.protect_kind = 1;
			else ++link.stats.mp_falls;
			return faction_drive(*shield, link, {release_at + settings.settle_ms});
		};
		bool ok = false;
		if (shield)
		{
			faction_check_link honest = make_link();
			const bool gates = shield->ready(honest) && !shield->ready(none) && shield->unmet(none).has_value() && !shield->ready(citizen);
			const probe_step refused = run(honest, false);
			const auto* precast = honest.sent<hb::net::PacketCommandMotionMagic>(0);
			const auto* release = honest.sent<hb::net::PacketRequestCastMagic>(1);
			const bool shape = precast && precast->base.header.msg_id == net::MsgId::CommandMotion
				&& precast->base.header.msg_type == act::Type::Magic && precast->magic_type == settings.shield_alt_spell_id
				&& precast->base.seq >= faction_seq_base && precast->base.seq < faction_seq_base + 0x1000 && release
				&& release->header.msg_type == net::CommonType::Magic && release->magic_type == settings.shield_alt_spell_id
				&& release->target_x == 100 && release->target_y == 100 && honest.messages.size() == 2;
			// A protection seen, a citizen in view who may have cast it: never a proof, however often (the link cannot see players)
			bool never_proven = true;
			for (int i = 0; i < settings.transient_repeats + 1; ++i)
			{
				faction_check_link broken = make_link();
				const probe_step step = run(broken, true);
				never_proven = never_proven && step.done && step.verdict == probe_verdict::inconclusive;
			}
			ok = gates && shape && refused.done && refused.verdict == probe_verdict::refused && never_proven;
		}
		checks.expect(ok, "traveller.citizen_shield: a traveller precasts the protection spell it knows (seq 0xE000..), releases it on its own "
			"tile after the cast's frames; Mp taken with no protection is refused; MagicEffectOn Protect with a citizen possibly in view is "
			"inconclusive in every run, never proven; a citizen or a traveller with no protection spell never runs (unmet)");
	}

	// combat.free_knockback: a DamageMove with no knockback; knockback_invalid refused, MoveConfirm in 3 runs proven; not after a recent hit
	{
		auto knock = fresh("combat.free_knockback");
		const auto make_link = []
		{
			faction_check_link link;
			link.stats = faction_character("aresden", 20);
			link.blocked = {{100, 99}};   // north is a wall: the probe picks NE (dir 2)
			link.clock = 60000;
			return link;
		};
		bool ok = false;
		if (knock)
		{
			faction_check_link honest = make_link();
			faction_check_link hurt = make_link();
			hurt.hp_drop = 58000;
			const bool gates = knock->ready(honest) && !knock->ready(hurt);
			knock->begin(60000);
			faction_drive(*knock, honest, {60000});
			const auto* move = honest.sent<hb::net::PacketCommandMotion>(0);
			const bool shape = move && move->base.header.msg_id == net::MsgId::CommandMotion && move->base.header.msg_type == act::Type::DamageMove
				&& move->base.x == 100 && move->base.y == 100 && move->base.dir == 2 && move->base.seq >= faction_seq_base;
			speed_feed_rejected(*knock, honest.seq_of(0), act::motion_reject::knockback_invalid, {100, 100});
			const probe_step refused = faction_drive(*knock, honest, {60000 + settings.settle_ms});
			std::vector<probe_verdict::type> verdicts;
			for (int i = 0; i < settings.transient_repeats; ++i)
			{
				faction_check_link broken = make_link();
				knock->begin(60000);
				faction_drive(*knock, broken, {60000});
				speed_feed_moved(*knock, broken.seq_of(0), {101, 99});
				const probe_step step = faction_drive(*knock, broken, {60000 + settings.settle_ms});
				verdicts.push_back(step.done ? step.verdict : probe_verdict::count);
			}
			faction_check_link stray = make_link();
			knock->begin(60000);
			faction_drive(*knock, stray, {60000});
			speed_feed_moved(*knock, static_cast<std::uint16_t>(stray.seq_of(0) + 1), {101, 99});   // another seq's reply is not this probe's
			const probe_step unanswered = faction_drive(*knock, stray, {60000 + settings.settle_ms});
			// Runs in a row: shown, shown, an unanswered run, shown, shown is not yet a proof (the inconclusive run started the count again)
			const auto shown_run = [&]
			{
				faction_check_link broken = make_link();
				knock->begin(60000);
				faction_drive(*knock, broken, {60000});
				speed_feed_moved(*knock, broken.seq_of(0), {101, 99});
				return faction_drive(*knock, broken, {60000 + settings.settle_ms});
			};
			shown_run();
			shown_run();
			faction_check_link gap = make_link();
			knock->begin(60000);
			faction_drive(*knock, gap, {60000});
			faction_drive(*knock, gap, {60000 + settings.settle_ms});
			shown_run();
			const probe_step after_gap = shown_run();
			ok = gates && shape && refused.done && refused.verdict == probe_verdict::refused && verdicts.size() == 3
				&& verdicts[0] == probe_verdict::inconclusive && verdicts[1] == probe_verdict::inconclusive && verdicts[2] == probe_verdict::proven
				&& unanswered.done && unanswered.verdict == probe_verdict::inconclusive && after_gap.done
				&& after_gap.verdict == probe_verdict::inconclusive;
		}
		checks.expect(ok, "combat.free_knockback: a DamageMove from the server's tile toward an open neighbour; MotionReject knockback_invalid "
			"is refused, MoveConfirm in 3 runs in a row proven (an inconclusive run between starts the count again), a reply to another seq "
			"ignored; none within knockback_quiet_ms of an HP fall");
	}

	// The HH-0781 keys (d-167): written with their defaults, read when tuned, out of range or an empty prefix refuses the load
	{
		const std::filesystem::path dir = config_dir / "brain-check-faction-config";
		std::error_code ec;
		std::filesystem::remove(dir / "bots.json", ec);
		std::filesystem::create_directories(dir, ec);
		const auto created = load_or_create_config(dir);
		std::string written;
		{
			std::ifstream in(dir / "bots.json", std::ios::binary);
			written.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
		}
		bool keys_ok = created.has_value();
		for (const char* key : {"recall_scroll_item_id", "recall_escape_window_ms", "recall_hit_match_ms", "traveller_level_cap",
			"level_cap_recheck_minutes", "shield_spell_id", "shield_alt_spell_id", "shield_min_mp", "shield_release_margin_ms", "knockback_quiet_ms",
			"aresden_building_maps", "elvine_building_maps", "cityhall_maps"})
		{
			keys_ok = keys_ok && written.find(std::format("\"{}\"", key)) != std::string::npos;
		}
		keys_ok = keys_ok && created->exploit.recall_scroll_item_id == 114 && created->exploit.recall_escape_window_ms == 7000
			&& created->exploit.knockback_quiet_ms == 7000
			&& created->exploit.traveller_level_cap == 19 && created->exploit.shield_spell_id == 13 && created->exploit.shield_alt_spell_id == 24
			&& created->exploit.cityhall_maps == std::vector<std::string>{"cityhall"};
		const auto load = [&dir](std::string_view text)
		{
			std::ofstream(dir / "bots.json", std::ios::binary | std::ios::trunc) << text << '\n';
			return load_or_create_config(dir);
		};
		const auto tuned = load("{\"exploit\": {\"traveller_level_cap\": 20, \"knockback_quiet_ms\": 8000, \"cityhall_maps\": [\"hall\"]}}");
		const bool tuned_ok = tuned && tuned->exploit.traveller_level_cap == 20 && tuned->exploit.knockback_quiet_ms == 8000
			&& tuned->exploit.cityhall_maps == std::vector<std::string>{"hall"};
		const bool bad_refused = !load("{\"exploit\": {\"recall_escape_window_ms\": 9600}}") && !load("{\"exploit\": {\"recall_hit_match_ms\": 50}}")
			&& !load("{\"exploit\": {\"shield_spell_id\": 100}}") && !load("{\"exploit\": {\"knockback_quiet_ms\": 5999}}")
			&& !load("{\"exploit\": {\"traveller_level_cap\": 18}}") && !load("{\"exploit\": {\"elvine_building_maps\": [\"\"]}}");
		std::filesystem::remove_all(dir, ec);
		checks.expect(keys_ok && tuned_ok && bad_refused, "faction probes: the HH-0781 exploit keys are written with their defaults, read when "
			"tuned, and a value out of range or an empty building prefix refuses the load (d-167)");
	}
}

} // namespace hb::bot_host
