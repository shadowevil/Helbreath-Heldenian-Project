// bot_brain_check.cpp: --brain-check. Notes: bot_brain_check.h.

#include "bot_brain_check.h"
#include "bot_character.h"
#include "bot_game_data.h"
#include "bot_knowledge.h"
#include "bot_wire.h"
#include "item/item_enums.h"
#include "log.h"
#include "net_messages.h"
#include "packet/shared_packets.h"
#include <algorithm>
#include <format>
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
	}
	check_personalities(checks, config.brain);
	check_creation(checks);
	hb::logger::log("brain-check {}: {} of {} checks passed", checks.failures() == 0 ? "passed" : "FAILED", checks.checks() - checks.failures(),
		checks.checks());
	return checks.failures() == 0 ? 0 : 1;
}

} // namespace hb::bot_host
