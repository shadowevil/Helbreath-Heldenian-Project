// bot_social_check.cpp: --brain-check's HH-0670 cases (chat, party, trade). Notes: bot_brain_check.h.

#include "bot_brain_check.h"
#include "bot_character.h"
#include "bot_chat.h"
#include "bot_errands.h"
#include "bot_game_data.h"
#include "bot_intelligence.h"
#include "bot_online.h"
#include "bot_party.h"
#include "bot_social.h"
#include "bot_survival.h"
#include "bot_tasks_hunt.h"
#include "bot_trade.h"
#include "bot_wire.h"
#include "item/item_enums.h"
#include "net_messages.h"
#include "packet/shared_packets.h"
#include <algorithm>
#include <cmath>
#include <format>
#include <fstream>
#include <random>
#include <system_error>
#include <tuple>
#include <vector>

namespace hb::bot_host
{

namespace net = hb::shared::net;

/// <summary>A notify of type packet_type with its header set.</summary>
template <typename packet_type>
static packet_type social_notify(std::uint16_t code)
{
	packet_type packet{};
	packet.header.msg_id = net::MsgId::Notify;
	packet.header.msg_type = code;
	return packet;
}

/// <summary>A header-only notify.</summary>
static hb::net::PacketHeader notify_header(std::uint16_t code)
{
	hb::net::PacketHeader header{};
	header.msg_id = net::MsgId::Notify;
	header.msg_type = code;
	return header;
}

/// <summary>An exchange offer notify: side, item and amount, owner and revision.</summary>
static hb::net::PacketNotifyExchangeOffer offer_notify(std::uint16_t code, std::uint8_t side, int item_id, std::uint64_t count,
	std::string_view owner, std::uint32_t revision, int slot = 0xFF)
{
	auto offer = social_notify<hb::net::PacketNotifyExchangeOffer>(code);
	offer.side = side;
	offer.item_index = static_cast<std::uint8_t>(slot);
	offer.amount = static_cast<std::int32_t>(count);
	write_fixed(offer.owner_name, owner);
	offer.item.item_id = static_cast<std::int16_t>(item_id);
	offer.item.count = count;
	offer.item.cur_durability = 100;
	offer.offer_revision = revision;
	return offer;
}

/// <summary>A level 20 warrior with room in its bag and the carry limit of its stats.</summary>
static bot_character social_character(const game_data& data)
{
	bot_character character;
	character.level = 20;
	character.stats = {40, 20, 30, 10, 10, 10};
	character.max_load = data.max_load(character.level, character.stats.str);
	character.location = "aresden";
	character.gender = 1;
	return character;
}

/// <summary>The cheapest item a shop sells for a supply kind; 0 when none.</summary>
static int shop_supply(const game_data& data, item_use::type use)
{
	int best = 0;
	int price = 0;
	for (const auto& [id, info] : data.items())
	{
		if (!serves(info, use) || info.sell_price <= 0 || !data.sold_in_shop(id)) continue;
		if (best == 0 || info.sell_price < price)
		{
			best = id;
			price = info.sell_price;
		}
	}
	return best;
}

/// <summary>A trade offer of an item at the given durability (a potion's is 1, its full durability).</summary>
static trade_offer offer_of(int item_id, std::uint64_t amount, int slot = -1, int durability = 1)
{
	trade_offer offer;
	offer.slot = slot;
	offer.item.item_id = item_id;
	offer.item.count = amount;
	offer.item.durability = durability;
	offer.amount = amount;
	return offer;
}

static void check_chat_templates(check_list& checks)
{
	const chat_book book = default_chat_book();
	chat_fill full{{"item", "Long Sword"}, {"price", "1250"}, {"count", "3"}, {"spot", "huntzone2"}, {"map", "huntzone2"}, {"level", "42"},
		{"me", "Alwen"}, {"name", "Tester"}};
	std::string bad;
	for (const auto& [group, lines] : book.groups)
	{
		if (lines.empty()) bad += std::format(" {} is empty;", group);
		for (const std::string& line : lines)
		{
			if (!fill_template(line, full)) bad += std::format(" {} '{}' does not fill;", group, line);
		}
	}
	checks.expect(bad.empty(), "chat: every default template fills from a full set of values within 90 bytes", bad);

	const auto filled = fill_template("Selling {item} for {price} gold", full);
	checks.expect(filled && *filled == "Selling Long Sword for 1250 gold", "chat: placeholders fill from the bot's values", filled.value_or("none"));
	checks.expect(!fill_template("hi {player}", full) && !template_valid("hi {player}"), "chat: a template naming an unknown placeholder is refused");
	checks.expect(!fill_template("hi {name}", chat_fill{{"me", "Alwen"}}), "chat: a placeholder with no value leaves the template unused");
	const auto slash = fill_template("/kick {name}", full);
	const auto shout = fill_template("!!~$ free stuff", full);
	checks.expect(slash && (*slash)[0] != '/' && shout && *shout == "free stuff", "chat: a leading slash command or chat prefix is removed (data, "
		"never a command)", std::format("'{}', '{}'", slash.value_or(""), shout.value_or("")));
	checks.expect(!fill_template(std::string(91, 'a'), full) && sanitize_chat(std::string(200, 'b')).size() == max_chat_bytes
		&& sanitize_chat("hi\x01\x7F there\xC3\xA9") == "hi there", "chat: a line past 90 bytes is not sent, control and non-ASCII bytes are dropped");
	checks.expect(is_valid_whisper_name("Alwen") && !is_valid_whisper_name("Al wen") && !is_valid_whisper_name("Bob;/kick") && !is_valid_whisper_name(""),
		"chat: /to takes a plain character name only");
}

static void check_chat_intents(check_list& checks)
{
	const chat_book book = default_chat_book();
	wits perfect;   // intelligence 1: never errs
	std::mt19937 random(7);
	bool slipped = false;
	const auto read = [&](std::string_view text) { return read_intent(book, text, perfect, random, slipped); };
	checks.expect(read("hi Alwen") == chat_intent::greeting && read("how much for the sword?") == chat_intent::price
		&& read("want to party?") == chat_intent::party && read("wts long sword, trade?") == chat_intent::trade
		&& read("the weather is nice") == chat_intent::unknown, "chat: intents read from key words (greeting, price, party, trade, unknown)");
	checks.expect(read("ship it") == chat_intent::unknown && read("this is hilarious") == chat_intent::unknown, "chat: a key word inside another "
		"word is not a match (hi in ship, hilarious)");
	checks.expect(names_me("hey alwen, wts?", "Alwen") && !names_me("alwenson is here", "Alwen") && names_me("ALWEN!", "Alwen"),
		"chat: a line names the bot by its whole name, any case");

	// A weak bot misreads now and then: always another intent the line could mean, never something it has no reading for
	wits weak;
	weak.intelligence = 0.0;
	weak.curve.peak_mistake_chance = 1.0;
	std::mt19937 weak_random(11);
	const std::string_view line = "hi, want to party?";
	const chat_intent right = read(line);
	const chat_intent misread = read_intent(book, line, weak, weak_random, slipped);
	const bool plausible = misread == chat_intent::greeting || misread == chat_intent::party || misread == chat_intent::unknown;
	checks.expect(slipped && misread != right && plausible, "chat: a slip takes the runner-up reading of the line (the other of greeting and "
		"party, or unknown, for 'hi, want to party?'; never price or trade)", std::format("{} read as {}", intent_name(right), intent_name(misread)));
}

static void check_chat_limits(check_list& checks)
{
	chat_settings settings;
	settings.sender_cooldown_seconds = 45;
	settings.sender_max_replies = 2;
	settings.max_replies = 3;
	settings.reply_window_minutes = 10;
	reply_limiter limiter;
	bool ok = limiter.allow(settings, "Tester", 0);
	limiter.note("Tester", 0);
	ok = ok && !limiter.allow(settings, "tester", 10000);         // inside the cooldown (any case)
	ok = ok && limiter.allow(settings, "Tester", 46000);
	limiter.note("Tester", 46000);
	ok = ok && !limiter.allow(settings, "Tester", 200000);        // two to one sender within the window
	ok = ok && limiter.allow(settings, "Other", 200000);
	limiter.note("Other", 200000);
	ok = ok && !limiter.allow(settings, "Third", 210000);         // three in all within the window
	ok = ok && limiter.allow(settings, "Tester", 10 * 60000 + 47000);   // the window passed
	checks.expect(ok, "chat: replies are limited per sender (cooldown, count) and in all, and the limits pass with the window");

	// Two bots whispering each other: each reply is a whisper the other would answer, and the cooldown ends the chain
	reply_limiter a;
	reply_limiter b;
	int lines = 0;
	bot_time now = 0;
	for (int i = 0; i < 20; ++i, now += 3000)
	{
		reply_limiter& replier = i % 2 == 0 ? a : b;
		const std::string_view sender = i % 2 == 0 ? "BotB" : "BotA";
		if (!replier.allow(settings, sender, now)) break;
		replier.note(sender, now);
		++lines;
	}
	checks.expect(lines == 2, "chat: a reply chain between two bots ends at the first line inside a sender's cooldown", std::format("{} lines", lines));
}

static void check_chat_book_file(check_list& checks, const std::filesystem::path& config_dir)
{
	const std::filesystem::path dir = config_dir / "brain-check-chat";
	std::error_code ec;
	std::filesystem::remove(dir / "bot-chat.json", ec);
	std::filesystem::create_directories(dir, ec);
	const auto written = load_or_create_chat_book(dir);
	const auto reread = load_or_create_chat_book(dir);
	const bool round_trip = written && reread && reread->groups == written->groups && reread->keywords == written->keywords;
	{
		std::ofstream out(dir / "bot-chat.json", std::ios::binary | std::ios::trunc);
		out << R"({"groups": {"local": ["fine {me}", "bad {player}", "/stuck"], "reply.unknown": []}, "intents": {"party": ["Raid"]}})" << '\n';
	}
	const auto edited = load_or_create_chat_book(dir);
	const bool edited_ok = edited && edited->group("local").size() == 2 && edited->group("local")[0] == "fine {me}" && edited->group("reply.unknown").empty()
		&& !edited->group("shout.sell").empty() && edited->keywords[static_cast<std::size_t>(chat_intent::party)] == std::vector<std::string>{"raid"};
	{
		std::ofstream out(dir / "bot-chat.json", std::ios::binary | std::ios::trunc);
		out << "{ not json" << '\n';
	}
	const auto broken = load_or_create_chat_book(dir);
	checks.expect(round_trip && edited_ok && !broken, "chat: bot-chat.json is written on first run and read back the same; an edited file keeps the "
		"defaults for groups it lacks and skips a bad template; a file that does not parse fails the load");
	std::filesystem::remove(dir / "bot-chat.json", ec);
	std::filesystem::remove(dir, ec);
}

static void check_party(check_list& checks)
{
	party_settings settings;
	settings.accept_base = 0.3;
	settings.accept_per_sociability = 0.7;
	std::mt19937 random(5);
	const auto accepts = [&](double sociability)
	{
		int yes = 0;
		for (int i = 0; i < 2000; ++i) yes += std::uniform_real_distribution<double>(0.0, 1.0)(random) < party_accept_chance(settings, sociability) ? 1 : 0;
		return yes;
	};
	const int shy = accepts(0.1);
	const int social = accepts(0.9);
	checks.expect(party_accept_chance(settings, 0.0) == 0.3 && party_accept_chance(settings, 2.0) == 1.0 && shy > 600 && shy < 1000
		&& social > 1800, "party: a sociable bot accepts most asks, a shy one about a third (sociability 0.1: 37%, 0.9: 93%)",
		std::format("{} and {} of 2000", shy, social));

	const std::map<std::string, bot_time> asked{{"recent", 1000}};
	const std::vector<party_candidate> seen{{"Near", 3, false}, {"Fighting", 2, true}, {"Far", 12, false}, {"Recent", 2, false}, {"Member", 1, false},
		{"", 1, false}, {"Enemy", 2, false, false}};
	party_misses misses;
	const auto targets = party_targets(settings, seen, asked, {"member"}, 60000, &misses);
	checks.expect(targets == std::vector<std::string>{"Near"}, "party: it asks only a named player of its side near it, out of combat mode, "
		"not asked lately and not in its party", std::format("{} target(s)", targets.size()));
	checks.expect(misses.armed == 1 && misses.too_far == 1 && misses.asked == 1 && misses.member == 1 && misses.bad_name == 1
		&& misses.other_side == 1 && misses.describe().find("armed 1") != std::string::npos, "party: each player passed over counts its first "
		"reason for the miss line", misses.describe());

	// The invite (d-179): whom it invites, the line, the target reading it, and the wait
	const std::vector<party_candidate> nearby{{"Armed", 3, true}, {"Busy", 2, true, true, true}, {"Free", 2, false}, {"FarArmed", 12, true},
		{"EnemyArmed", 2, true, false}, {"Recent", 2, true}};
	party_misses invite_misses;
	checks.expect(invite_targets(settings, nearby, asked, {}, 60000, &invite_misses) == std::vector<std::string>{"Armed"}
		&& invite_misses.armed_fighting == 1, "party: it invites only a player held back by combat mode alone: not one fighting (counted for "
		"the miss line), one it could ask, one too far, of the other side or asked lately");
	const chat_book book = default_chat_book();
	const chat_fill values{{"me", "Alwen"}, {"level", "31"}, {"map", "arefarm"}, {"spot", "arefarm"}, {"name", "Brin"}};
	wits perfect;
	std::mt19937 read_random(5);
	std::string unread;
	for (const std::string& line : book.group("party.invite"))
	{
		bool slipped = false;
		const auto text = fill_template(line, values);
		if (!text || read_intent(book, *text, perfect, read_random, slipped) != chat_intent::party) unread += std::format("[{}] ", line);
	}
	checks.expect(!book.group("party.invite").empty() && unread.empty() && acts_unanswered(chat_kind::whisper, chat_intent::party)
		&& !acts_unanswered(chat_kind::local, chat_intent::party) && !acts_unanswered(chat_kind::whisper, chat_intent::greeting),
		"party: every invite line fills and the target reads it as a party ask, acted on even when it does not answer in words (a whisper "
		"only)", unread.empty() ? std::string("all read") : unread);
	party_invite invite{"Brin", 30000};
	const bool waits_armed = next_invite_step(invite, 1000, false, false) == invite_step::wait;
	const bool says_sheathed = next_invite_step(invite, 2000, true, false) == invite_step::say;
	invite.said = true;
	const bool then_waits = next_invite_step(invite, 3000, true, false) == invite_step::wait;
	checks.expect(waits_armed && says_sheathed && then_waits && next_invite_step(invite, 30000, true, false) == invite_step::timed_out
		&& next_invite_step(invite, 4000, true, true) == invite_step::aborted, "party: an invite whispers once its weapon is away, waits, times "
		"out at invite_wait_seconds and stops at once when threatened");
	invite_board board;
	const bool free_first = board.free("Brin", 1000, 300000);
	board.claim("Brin", 1000);
	checks.expect(free_first && !board.free("brin", 200000, 300000) && board.free("Cato", 200000, 300000) && board.free("Brin", 301000, 300000)
		&& asks_first("alwen", "Brin") && !asks_first("Brin", "alwen"), "party: one invite to a player from the whole host per "
		"invite_target_cooldown_seconds (any case); of two bots inviting each other the lower name asks");
	board.note_bot("Alwen");
	checks.expect(board.is_bot("alwen") && !board.is_bot("Brin"), "party: the lower-name rule knows the host's own bots (a real player "
		"answering an invite always gets the ask)");

	// The hold's ledger: a 60 s cap in a 600 s window
	constexpr bot_time window = 600000;
	hold_ledger ledger;
	const bool first = ledger.extend(0, 30, 60, window);               // 0..30 s, 30 charged
	const bool inside = ledger.extend(10000, 10, 60, window);          // ends at 20 s, inside: nothing charged
	const int after_inside = ledger.charged(10000, window);
	const bool longer = ledger.extend(10000, 50, 60, window);          // to 60 s, the 30 added are charged: 60
	const bool capped = !ledger.extend(20000, 70, 60, window);         // the cap is spent
	const int full = ledger.charged(20000, window);
	ledger.release_to(20000, 40000);                                   // back to 40 s: 20 s refunded
	const int after_partial = ledger.charged(20000, window);
	const bot_time cut_end = ledger.until();
	ledger.release_to(20000, 50000);                                   // never lengthens
	const bool kept = ledger.until() == 40000;
	ledger.release_to(20000, 0);                                       // ends now: 20 s more refunded
	const int after_end = ledger.charged(20000, window);
	ledger.release_to(20000, 0);                                       // nothing left to refund: no negative counts
	checks.expect(first && inside && after_inside == 30 && longer && capped && full == 60 && after_partial == 40 && cut_end == 40000 && kept
		&& after_end == 20 && ledger.charged(20000, window) == 20 && !ledger.holding(20000) && ledger.extend(20000, 30, 60, window)
		&& ledger.until() == 50000, "social: a hold only extends and only what it adds is charged; the cap holds; a release refunds just the "
		"seconds it cuts (to an earlier hold's end or now), never lengthens a hold and never counts below zero",
		std::format("charged {} {} {} {}", after_inside, full, after_partial, after_end));

	// The server's messages: an ask, its own ask refused, joining, a member leaving, leaving itself
	party_state state;
	std::vector<char> query = packet_bytes(notify_header(net::Notify::QueryJoinParty));
	const std::string inviter = "Tester1234XYZ";   // more than 10 bytes and no NUL: only 10 are the name
	query.insert(query.end(), inviter.begin(), inviter.end());
	state.on_notify(net::Notify::QueryJoinParty, query.data(), query.size(), "Alwen");
	const auto name = state.take_query();
	auto refused = social_notify<hb::net::PacketNotifyPartyResult>(net::Notify::Party);
	refused.event = net::party_event::already_in_party;
	const auto refused_bytes = packet_bytes(refused);
	state.on_notify(net::Notify::Party, refused_bytes.data(), refused_bytes.size(), "Alwen");
	const bool refused_ok = state.refusals() == 1 && !state.in_party();
	auto joined = social_notify<hb::net::PacketNotifyPartyMember>(net::Notify::PartyMember);
	joined.event = net::party_event::member_joined;
	joined.result = 1;
	write_fixed(joined.name, "Leader");
	auto joined_bytes = packet_bytes(joined);
	state.on_notify(net::Notify::PartyMember, joined_bytes.data(), joined_bytes.size(), "Alwen");
	const bool joined_ok = state.in_party() && state.members() == std::vector<std::string>{"Leader"};
	auto left = joined;
	left.event = net::party_event::member_left;
	write_fixed(left.name, "alwen");
	const auto left_bytes = packet_bytes(left);
	state.on_notify(net::Notify::PartyMember, left_bytes.data(), left_bytes.size(), "Alwen");
	checks.expect(name && *name == "Tester1234" && !state.take_query() && refused_ok && joined_ok && !state.in_party() && state.joins() == 1
		&& state.leaves() == 1, "party: an ask's name (10 bytes, unterminated), its ask refused (event 7), joining (member_joined) and its own leave "
		"(member_left naming it) are read from the server's messages", name.value_or("none"));
}

static void check_trade_values(check_list& checks, const game_data& data, const bot_config& config)
{
	const trade_settings& settings = config.trade;
	bot_character character = social_character(data);
	const supply_targets targets = supply_targets_for(config.errands, build_kind::warrior, 0.5, 1);
	const int potion = shop_supply(data, item_use::health);
	checks.expect(potion > 0, "trade: world.db has a health potion a shop sells", std::to_string(potion));
	if (potion <= 0) return;
	const item_info* potion_info = data.item(potion);
	constexpr int gold = hb::shared::item::ItemId::Gold;

	// Rarity: a shop item is common; an item only monsters drop is rarer, and its value higher than a shop item of the same price
	int rare = 0;
	for (const auto& [id, info] : data.items())
	{
		if (info.sell_price > 0 && !data.sold_in_shop(id) && data.drop_chance(id) > 0.0 && data.drop_chance(id) < 0.001)
		{
			rare = id;
			break;
		}
	}
	const auto rarity_by = [&](std::string_view source, int item_id)
	{
		trade_settings by = settings;
		by.rarity_source = std::string(source);
		return item_rarity(by, data, item_id);
	};
	const double rare_rarity = rare ? rarity_by("drops", rare) : 0.0;
	item_slot rare_item;
	rare_item.item_id = rare;
	rare_item.count = 1;
	rare_item.durability = rare && data.item(rare) ? data.item(rare)->durability : 0;
	const double rare_value = rare ? item_value(settings, data, rare_item, 1, false) : 0.0;
	checks.expect(rarity_by("drops", potion) == 0.0 && rarity_by("drops", gold) == 0.0 && rare && rare_rarity > 0.4
		&& rare_value > data.item(rare)->sell_price * 1.5 && rarity_by("none", rare) == 0.0 && rarity_by("shop", rare) == 1.0,
		"trade: a shop item and gold are common; an item a kill drops below 1 in 1000 is rare and worth well past its listed price",
		std::format("item {} rarity {:.2f} value {:.0f} (listed {})", rare, rare_rarity, rare_value, rare ? data.item(rare)->sell_price : 0));

	// A broken item is worth nothing (as a shop pays), whatever its price and rarity: 1 gold and a broken rare item for a sale is unfair
	if (rare && data.item(rare)->durability > 0)
	{
		bot_character seller = social_character(data);
		seller.bag[2] = rare_item;
		const std::vector<trade_offer> broken_deal{offer_of(gold, 1), offer_of(rare, 1, -1, 0)};
		const trade_view broken = view_trade(settings, data, seller, targets, {}, broken_deal, {offer_of(rare, 1, 2, rare_item.durability)});
		checks.expect(item_value(settings, data, broken_deal[1].item, 1, true) == 0.0 && judge_trade(settings, broken) == trade_verdict::unfair
			&& judge_trade(settings, broken, settings.value_slip_share) == trade_verdict::unfair,
			"trade: a broken item is worth nothing to it, so gold and a broken rare item for its own is unfair, a slip included",
			std::format("takes {:.0f} for {:.0f}", broken.theirs, broken.mine));
	}

	// The review's exploit: 1 gold (so it adds its advertised item) plus a made-only item with a weak attribute it may even use. Made-only
	// is neutral rarity, a weak attribute adds little, and what it takes at a shop's price must pay what a shop pays for what it gives
	int made = 0;
	for (const auto& [id, info] : data.items())
	{
		if (info.sell_price > 0 && info.durability > 0 && !data.sold_in_shop(id) && data.drop_chance(id) <= 0.0 && id != rare)
		{
			made = id;
			break;
		}
	}
	if (rare && made)
	{
		bot_character seller = social_character(data);
		seller.bag[2] = rare_item;
		trade_offer crafted = offer_of(made, 1, -1, data.item(made)->durability);
		crafted.item.prefix_type = 1;
		crafted.item.prefix_value = 1;
		trade_offer strong = crafted;
		strong.item.prefix_value = 13;
		const std::vector<trade_offer> mine_rare{offer_of(rare, 1, 2, rare_item.durability)};
		const trade_view exploit = view_trade(settings, data, seller, targets, {}, {offer_of(gold, 1), crafted}, mine_rare);
		const double rare_floor = give_floor(data, rare_item, 1);
		const trade_view genuine = view_trade(settings, data, seller, targets, {},
			{offer_of(gold, static_cast<std::uint64_t>(std::max(exploit.mine, rare_floor) * settings.fair_ratio) + 1)}, mine_rare);
		const double weak_value = item_value(settings, data, crafted.item, 1, false);
		const double strong_value = item_value(settings, data, strong.item, 1, false);
		const double plain_value = static_cast<double>(data.item(made)->sell_price);
		checks.expect(rarity_by("drops", made) == 0.0 && weak_value < strong_value && std::abs(strong_value - plain_value * settings.attribute_factor) < 0.01
			&& judge_trade(settings, exploit) == trade_verdict::unfair && judge_trade(settings, exploit, settings.value_slip_share) == trade_verdict::unfair
			&& judge_trade(settings, genuine) == trade_verdict::fair,
			"trade: 1 gold and a crafted item with a weak attribute for its advertised rare item is declined (made-only rarity neutral, attribute by "
			"strength, what it takes at a shop's price must pay what a shop pays for what it gives); fair gold still buys it",
			std::format("crafted {}: weak {:.0f}, strong {:.0f}; exploit takes {:.0f} (shop {:.0f}) for floor {:.0f}", made, weak_value, strong_value,
				exploit.theirs, exploit.take_floor, exploit.floor));
	}
	checks.expect(rare && made, "trade: world.db has a drop-only item and a made-only item for the exploit case", std::format("{}, {}", rare, made));

	// Rarity only adds on top of the floor: a rare drop it values past its own shop item still does not buy that item when a shop pays less
	// for the drop than for its own (a pair from world.db: the drop priced below the shop item, its rarity lifting its value past it)
	bool pair_found = false;
	for (const auto& [drop_id, drop] : data.items())
	{
		if (pair_found || drop.sell_price <= 0 || drop.durability <= 0 || data.sold_in_shop(drop_id) || rarity_by("drops", drop_id) < 0.3) continue;
		for (const auto& [shop_id, shop] : data.items())
		{
			if (shop.durability <= 0 || !data.sold_in_shop(shop_id) || shop.sell_price <= drop.sell_price || shop.sell_price > drop.sell_price * 3 / 2)
			{
				continue;
			}
			bot_character seller = social_character(data);
			item_slot own;
			own.item_id = shop_id;
			own.count = 1;
			own.durability = shop.durability;
			seller.bag[4] = own;
			const trade_view view = view_trade(settings, data, seller, targets, {}, {offer_of(drop_id, 1, -1, drop.durability)},
				{offer_of(shop_id, 1, 4, shop.durability)});
			checks.expect(view.theirs >= view.mine && view.take_floor < view.floor && judge_trade(settings, view) == trade_verdict::unfair,
				"trade: rarity never stands in for the floor: a rare drop valued past its shop item is declined when a shop pays less for it",
				std::format("drop {} (listed {}) for shop item {} (listed {}): values {:.0f} vs {:.0f}, shop {:.0f} vs {:.0f}", drop_id, drop.sell_price,
					shop_id, shop.sell_price, view.theirs, view.mine, view.take_floor, view.floor));
			pair_found = true;
			break;
		}
	}
	checks.expect(pair_found, "trade: world.db has a rare drop priced a little under a shop item, for the floor case");

	// Own use: potions it is short of are worth more to it than potions it has plenty of
	// A potion is one item per slot (not stackable) at durability 1, its full durability
	item_slot a_potion;
	a_potion.item_id = potion;
	a_potion.count = 1;
	a_potion.durability = potion_info->durability;
	const bool short_of = useful_to_bot(data, character, targets, potion, {});
	bot_character stocked = character;
	for (int i = 0; i < targets.health + 1; ++i) stocked.bag[static_cast<std::size_t>(i)] = a_potion;
	const bool full = useful_to_bot(data, stocked, targets, potion, {});
	const double needed = item_value(settings, data, a_potion, 1, short_of);
	const double spare = item_value(settings, data, a_potion, 1, full);
	checks.expect(short_of && !full && needed > spare && std::abs(needed - spare * settings.own_use_factor) < 0.01,
		"trade: an item the bot can use is worth own_use_factor more to it (potions short of its target vs a full stock)",
		std::format("{:.1f} vs {:.1f}", needed, spare));

	// Verdicts on hand-built trades: a gift, a fair sale, a low offer, a bag that cannot take it
	bot_character seller = character;
	seller.bag[3] = a_potion;
	const std::vector<trade_offer> mine{offer_of(potion, 1, 3)};
	const trade_view gift = view_trade(settings, data, character, targets, {}, {offer_of(potion, 1)}, {});
	const double ask = item_value(settings, data, a_potion, 1, false);
	const trade_view fair = view_trade(settings, data, seller, targets, {}, {offer_of(gold, static_cast<std::uint64_t>(ask * settings.fair_ratio) + 1)}, mine);
	const trade_view low = view_trade(settings, data, seller, targets, {}, {offer_of(gold, 1)}, mine);
	bot_character laden = character;
	laden.max_load = 0;
	const trade_view heavy = view_trade(settings, data, laden, targets, {}, {offer_of(potion, 1)}, {});
	bot_character crammed = character;
	for (item_slot& slot : crammed.bag) slot = a_potion;
	crammed.max_load = 1000000;
	const trade_view no_room = view_trade(settings, data, crammed, targets, {}, {offer_of(potion, 1)}, {});
	checks.expect(judge_trade(settings, gift) == trade_verdict::gift && judge_trade(settings, fair) == trade_verdict::fair
		&& judge_trade(settings, low) == trade_verdict::unfair && judge_trade(settings, heavy) == trade_verdict::cannot_carry
		&& judge_trade(settings, no_room) == trade_verdict::cannot_carry && judge_trade(settings, trade_view{}) == trade_verdict::empty,
		"trade: a gift is taken, gold at its value or more is fair, a low offer unfair, a trade past its carry weight or free slots refused",
		std::format("gift {}, fair {:.0f} for {:.0f}, low {:.0f}", verdict_name(judge_trade(settings, gift)), fair.theirs, fair.mine, low.theirs));

	// The floor: whatever a slip makes it think, it never gives an item for less than a shop pays
	// (valued by hand: what a slip may move, and where the floor stops it)
	const double floor = give_floor(data, seller.bag[3], 1);
	const trade_view near_floor{.theirs = 940.0, .mine = 1000.0, .floor = 950.0, .take_floor = 960.0, .their_items = 1, .my_items = 1};
	const trade_view slip_window{.theirs = 950.0, .mine = 1000.0, .floor = 500.0, .take_floor = 950.0, .their_items = 1, .my_items = 1};
	const double full_slip = settings.value_slip_share;
	checks.expect(floor > 0.0 && floor <= ask && judge_trade(settings, near_floor, full_slip) == trade_verdict::unfair
		&& judge_trade(settings, slip_window) == trade_verdict::unfair && judge_trade(settings, slip_window, full_slip) == trade_verdict::fair,
		"trade: a slip prices its side a little low (950 for 1000 taken at a full slip), never below what a shop pays (the floor)",
		std::format("potion floor {:.0f}, value {:.0f}", floor, ask));

	// What it sells and buys: never worn gear; potions when short, at no more than a shop asks
	bot_character owner = character;
	item_slot worn;
	worn.item_id = 1;   // a dagger
	worn.count = 1;
	worn.durability = data.item(1) ? data.item(1)->durability : 0;
	worn.equipped = true;
	owner.bag[0] = worn;
	const auto worn_sale = pick_sale(config, data, owner, build_kind::warrior, targets, {});
	bot_character rich = character;
	rich.bag[0].item_id = gold;
	rich.bag[0].count = 100000;
	const auto purchase = pick_purchase(config, data, rich, build_kind::warrior, targets);
	checks.expect(!(worn_sale && worn_sale->slot == 0) && purchase && purchase->item_id == potion
		&& purchase->price <= buy_price(potion_info->sell_price, rich.stats.chr) && purchase->price > sale_price(*potion_info, a_potion, false)
		&& purchase->count == static_cast<std::uint64_t>(targets.health),
		"trade: it never offers worn gear for sale; it asks to buy the potions it lacks, above what a shop would pay the seller and no more "
		"than a shop asks",
		purchase ? std::format("{} x{} at {}", purchase->item_id, purchase->count, purchase->price) : std::string("none"));
	if (!purchase) return;

	// Its advertised purchase goes through at its own price: the potions it lacks count at a shop's price (the take floor's buy branch)
	std::vector<trade_offer> potions_offered(static_cast<std::size_t>(purchase->count), offer_of(potion, 1));
	const auto paid = static_cast<std::uint64_t>(purchase->price) * purchase->count;
	const trade_view bought = view_trade(settings, data, rich, targets, {}, potions_offered, {offer_of(gold, paid, 0)});
	// Past its need, or broken, the buy branch adds nothing: extra potions count at what a shop pays, a broken one at 0
	std::vector<trade_offer> surplus(potions_offered.size() * 3, offer_of(potion, 1));
	const trade_view glut = view_trade(settings, data, rich, targets, {}, surplus, {});
	const double expected_glut = static_cast<double>(buy_price(potion_info->sell_price, rich.stats.chr)) * static_cast<double>(purchase->count)
		+ shop_pays(data, a_potion, 1, rich.side() == "none") * static_cast<double>(surplus.size() - purchase->count);
	std::uint64_t one_needed = 1;
	trade_offer broken_potion = offer_of(potion, 1, -1, 0);
	checks.expect(judge_trade(settings, bought) == trade_verdict::fair && std::abs(glut.take_floor - expected_glut) < 0.01
		&& take_floor(data, rich, broken_potion.item, 1, one_needed) == 0.0,
		"trade: its advertised purchase at its own price is fair; past its shortfall a supply counts at what a shop pays, a broken one at 0",
		std::format("pays {} for {}: shop value {:.0f}; {} offered: {:.0f}", paid, purchase->count, bought.take_floor, surplus.size(), glut.take_floor));

	// The ask for an attributed item is at least what a shop pays for it, attributes included (item_manager.cpp sale_price)
	item_slot attributed = worn;
	attributed.equipped = false;
	attributed.prefix_type = 3;
	attributed.prefix_value = 1;
	bot_character banker = character;
	banker.bag[5] = attributed;
	const double plain_floor = give_floor(data, worn, 1);
	const double attributed_floor = give_floor(data, attributed, 1);
	const auto ask_attributed = pick_sale(config, data, banker, build_kind::warrior, targets, {});
	checks.expect(attributed_floor > plain_floor * 10.0 && ask_attributed && ask_attributed->slot == 5
		&& static_cast<double>(ask_attributed->price) >= attributed_floor,
		"trade: an attributed item's floor counts its attribute as a shop does (prefix 3 at value 1: over ten times plain), and its ask is no lower",
		std::format("plain {:.0f}, attributed {:.0f}, ask {}", plain_floor, attributed_floor, ask_attributed ? ask_attributed->price : 0));

	// A traveller bot gives at the citizen's floor (a citizen buyer sells it on at full price) but values what it takes at its own half
	bot_character traveller = banker;
	traveller.location = "none";   // no town: a traveller (side "none")
	std::uint64_t no_need = 0;
	const double traveller_take = take_floor(data, traveller, attributed, 1, no_need);
	trade_offer attributed_offer = offer_of(attributed.item_id, 1, 5, attributed.durability);
	attributed_offer.item = attributed;
	const trade_view traveller_view = view_trade(settings, data, traveller, targets, {}, {}, {attributed_offer});
	const auto traveller_ask = pick_sale(config, data, traveller, build_kind::warrior, targets, {});
	checks.expect(traveller.side() == "none" && std::abs(traveller_view.floor - attributed_floor) < 0.01
		&& std::abs(traveller_take - shop_pays(data, attributed, 1, true)) < 0.01 && traveller_take < attributed_floor && traveller_ask
		&& static_cast<double>(traveller_ask->price) >= attributed_floor,
		"trade: a traveller bot gives an attributed item no cheaper than a citizen would sell it to a shop, and values what it takes at its own "
		"traveller price", std::format("give floor {:.0f} (citizen {:.0f}), take floor {:.0f}, ask {}", traveller_view.floor, attributed_floor,
			traveller_take, traveller_ask ? traveller_ask->price : 0));

	// An old advert is checked again: a spare weapon sells while a better one is wielded, and is kept once that one broke
	int strong = 0;
	int weak = 0;
	for (const auto& [id, info] : data.items())
	{
		const bool melee = (info.equip_pos == static_cast<int>(hb::shared::item::EquipPos::RightHand))
			&& static_cast<hb::shared::item::ItemEffectType>(info.effect_type) == hb::shared::item::ItemEffectType::Attack && info.sell_price > 0
			&& info.durability > 0 && can_wear(info, character) && weapon_rate(&info, character.stats.str) > 0.0;
		if (!melee) continue;
		if (!weak || weapon_rate(&info, character.stats.str) < weapon_rate(data.item(weak), character.stats.str)) weak = id;
		if (!strong || weapon_rate(&info, character.stats.str) > weapon_rate(data.item(strong), character.stats.str)) strong = id;
	}
	if (strong && weak && strong != weak)
	{
		bot_character fighter = character;
		fighter.skill_mastery.fill(20);   // it knows its weapons' skills (a weapon whose skill is 0 is no use to it, HH-0667)
		item_slot main_hand;
		main_hand.item_id = strong;
		main_hand.count = 1;
		main_hand.durability = data.item(strong)->durability;
		main_hand.equipped = true;
		item_slot spare = main_hand;
		spare.item_id = weak;
		spare.durability = data.item(weak)->durability;
		spare.equipped = false;
		fighter.bag[0] = main_hand;
		fighter.bag[1] = spare;
		const bool sells_spare = still_for_sale(config, data, fighter, build_kind::warrior, targets, {}, 1);
		fighter.bag[0].durability = 0;
		fighter.bag[0].equipped = false;   // the server takes a broken weapon off
		const bool keeps_spare = !still_for_sale(config, data, fighter, build_kind::warrior, targets, {}, 1);
		checks.expect(sells_spare && keeps_spare, "trade: an advertised spare weapon stays for sale while a better one is wielded and is "
			"withdrawn once that one broke", std::format("wielded {}, spare {}: {} then {}", strong, weak, sells_spare, keeps_spare));
	}
	checks.expect(strong && weak && strong != weak, "trade: world.db has two wieldable melee weapons for the advert case");
}

static void check_trade_guard(check_list& checks)
{
	// The swap guard: a confirm only for the revision it valued, after its delay
	const bool guard_ok = confirm_guard(5, 6, 1000, false, 5000) == confirm_step::revalue
		&& confirm_guard(5, 5, 1000, false, 500) == confirm_step::wait && confirm_guard(5, 5, std::nullopt, false, 5000) == confirm_step::wait
		&& confirm_guard(5, 5, 1000, false, 5000) == confirm_step::confirm && confirm_guard(5, 5, 1000, true, 5000) == confirm_step::wait;
	checks.expect(guard_ok, "trade: the swap guard confirms only the revision it valued once its delay passed; a later offer values again");

	// The window as the server sends it: a player opens with gold (revision 1), the bot adds its item (2), the player adds a second
	// offer at the last second (3): a confirm for 2 would be refused, so the guard values 3 first
	exchange_state window;
	constexpr int gold = hb::shared::item::ItemId::Gold;
	const auto open = offer_notify(net::Notify::OpenExchangeWindow, net::exchange_side::theirs, gold, 500, "Tester", 1);
	const auto own = offer_notify(net::Notify::set_exchange_item, net::exchange_side::mine, 1, 1, "Alwen", 2, 4);
	const auto swap = offer_notify(net::Notify::set_exchange_item, net::exchange_side::theirs, 1, 1, "Tester", 3);
	const auto feed = [&window](const auto& packet)
	{
		const auto bytes = packet_bytes(packet);
		window.on_notify(packet.header.msg_type, bytes.data(), bytes.size());
	};
	feed(open);
	const bool opened = window.open() && window.partner() == "Tester" && window.theirs().size() == 1 && window.theirs()[0].amount == 500
		&& window.revision() == 1 && window.opens() == 1;
	feed(own);
	const std::uint32_t valued = window.revision();
	feed(swap);
	const bool swapped = window.mine().size() == 1 && window.mine()[0].slot == 4 && window.theirs().size() == 2
		&& confirm_guard(valued, window.revision(), 0, false, 10000) == confirm_step::revalue;
	const auto cancel = notify_header(net::Notify::cancel_exchange_item);
	const auto cancel_bytes = packet_bytes(cancel);
	window.on_notify(net::Notify::cancel_exchange_item, cancel_bytes.data(), cancel_bytes.size());
	checks.expect(opened && swapped && !window.open() && window.cancels() == 1 && window.theirs().empty(), "trade: the exchange window is read from "
		"the server's messages (open, offers by side, revisions, cancel); an offer after the valued one sends the guard to value again");
}

static void check_social_intelligence(check_list& checks, const bot_config& config)
{
	// Intelligence 1 draws nothing: its stream is where it was after every social decision that rolls a slip
	wits perfect;
	perfect.intelligence = 1.0;
	perfect.curve = config.brain.intelligence;
	std::mt19937 random(99);
	const std::mt19937 before = random;
	bool slipped = false;
	const chat_book book = default_chat_book();
	for (int i = 0; i < 50; ++i) read_intent(book, "hi, how much for that?", perfect, random, slipped);
	for (int i = 0; i < 50; ++i) perfect.slips(random);
	checks.expect(random == before && !slipped && perfect.chance() == 0.0, "intelligence 1.0: chat and trade decisions draw nothing from the random "
		"stream and never slip");
}

/// <summary>One OnlineList page of plain entries (name, side, flags), built from the shared structs.</summary>
static std::vector<char> online_page(std::uint8_t page_flags, std::uint32_t refresh_ms,
	const std::vector<std::tuple<std::string, std::uint8_t, std::uint8_t>>& entries, bool detail = false)
{
	auto head = social_notify<hb::net::PacketNotifyOnlineList>(net::Notify::OnlineList);
	head.count = static_cast<std::uint16_t>(entries.size());
	head.flags = static_cast<std::uint8_t>(page_flags | (detail ? hb::net::online_list_flag::detail : 0));
	head.refresh_ms = refresh_ms;
	std::vector<char> bytes = packet_bytes(head);
	for (const auto& [name, side, flags] : entries)
	{
		hb::net::PacketOnlineListDetailEntry full{};
		write_fixed(full.entry.name, name);
		full.entry.side = side;
		full.entry.flags = flags;
		full.level = 120;
		const std::vector<char> entry = detail ? packet_bytes(full) : packet_bytes(full.entry);
		bytes.insert(bytes.end(), entry.begin(), entry.end());
	}
	return bytes;
}

static std::vector<char> online_delta(std::uint8_t op, std::string_view name, std::uint8_t side, std::uint8_t flags)
{
	auto delta = social_notify<hb::net::PacketNotifyOnlineListDelta>(net::Notify::OnlineListDelta);
	delta.op = op;
	write_fixed(delta.entry.name, name);
	delta.entry.side = side;
	delta.entry.flags = flags;
	return packet_bytes(delta);
}

/// <summary>HH-0678: the OnlineList parse round-trips the shared structs (plain, detail, paged, cut), deltas follow the client's rules.</summary>
static void check_online_list(check_list& checks)
{
	namespace flag = hb::net::online_list_flag;
	namespace entry_flag = hb::net::online_entry_flag;
	using entries_type = std::vector<std::tuple<std::string, std::uint8_t, std::uint8_t>>;
	const entries_type three{{"Alwen", 1, 0}, {"Brin", 2, entry_flag::gm_tag}, {"Cato", 0, 0}};

	online_view view;
	const auto page = online_page(flag::first_page | flag::last_page, 30000, three);
	const bool complete = view.on_list(page.data(), page.size(), 5000);
	const online_player* brin = view.find("BRIN");
	const bool read = complete && view.has_list() && view.players().size() == 3 && view.received_ms() == 5000 && view.refresh_ms() == 30000
		&& view.players()[0].name == "Alwen" && view.players()[0].side == "aresden" && view.players()[2].side == "none"
		&& brin && brin->side == "elvine" && brin->gm_tag && !brin->admin_invisible && view.others("alwen") == 2;
	checks.expect(read, "online: an OnlineList page built from the shared structs is read back: names, sides, GM tag, the server's refresh time");

	// The GM detail stride: each entry is a PacketOnlineListDetailEntry, still read by its first bytes
	online_view detailed;
	const auto detail_page = online_page(flag::first_page | flag::last_page, 15000, three, true);
	const bool detail_read = detailed.on_list(detail_page.data(), detail_page.size(), 1) && detailed.players().size() == 3
		&& detailed.players()[1].name == "Brin" && detailed.players()[1].gm_tag && detailed.players()[2].name == "Cato"
		&& detail_page.size() == sizeof(hb::net::PacketNotifyOnlineList) + 3 * sizeof(hb::net::PacketOnlineListDetailEntry);
	checks.expect(detail_read, "online: a GM detail page (the wider entry) is read by its stride");

	// A list in pages replaces the old one only at its last page; a cut page changes nothing
	online_view paged;
	paged.on_list(page.data(), page.size(), 100);
	const auto first = online_page(flag::first_page, 30000, {{"Dov", 1, 0}});
	const auto last = online_page(flag::last_page, 30000, {{"Elm", 2, 0}});
	const bool first_done = paged.on_list(first.data(), first.size(), 200);
	const bool old_stands = paged.players().size() == 3 && paged.received_ms() == 100;
	const bool last_done = paged.on_list(last.data(), last.size(), 300);
	const bool replaced = paged.players().size() == 2 && paged.players()[0].name == "Dov" && paged.players()[1].name == "Elm" && paged.received_ms() == 300;
	const bool cut = !paged.on_list(page.data(), page.size() - 3, 400) && !paged.on_list(page.data(), 4, 400) && paged.received_ms() == 300;
	checks.expect(!first_done && old_stands && last_done && replaced && cut && paged.lists() == 2,
		"online: a paged list replaces the old one at its last page only, and a short or cut message is ignored");

	// Deltas: ignored before a list, then join, change and leave as the client's dialog applies them
	online_view live;
	const auto joined = online_delta(hb::net::online_delta_op::joined, "Fay", 1, 0);
	const bool early = !live.on_delta(joined.data(), joined.size());
	live.on_list(page.data(), page.size(), 1);
	const bool added = live.on_delta(joined.data(), joined.size()) && live.players().size() == 4 && live.find("fay") && live.find("Fay")->side == "aresden";
	const auto changed = online_delta(hb::net::online_delta_op::changed, "Alwen", 2, entry_flag::gm_tag);
	const bool updated = live.on_delta(changed.data(), changed.size()) && live.find("Alwen")->side == "elvine" && live.find("Alwen")->gm_tag
		&& live.players().size() == 4;
	const auto left = online_delta(hb::net::online_delta_op::left, "Cato", 0, 0);
	const bool removed = live.on_delta(left.data(), left.size()) && !live.find("Cato") && live.players().size() == 3;
	const bool unknown_left = !live.on_delta(left.data(), left.size());
	checks.expect(early && added && updated && removed && unknown_left, "online: a delta before the first list is ignored; then joined adds, changed updates and left removes");

	// A count the bytes cannot hold (the detail flag widens each entry), an undefined delta op and a list past the limit change nothing
	std::vector<char> wide = page;
	hb::net::PacketCast<hb::net::PacketNotifyOnlineList>(wide.data(), wide.size())->flags |= flag::detail;
	online_view guarded;
	guarded.on_list(page.data(), page.size(), 10);
	const bool count_refused = !guarded.on_list(wide.data(), wide.size(), 20) && guarded.received_ms() == 10 && guarded.players().size() == 3;
	bool ops_ignored = true;
	for (const std::uint8_t op : {0, 4, 9, 255})
	{
		const auto odd = online_delta(op, "Zed", 1, 0);
		ops_ignored = ops_ignored && !guarded.on_delta(odd.data(), odd.size()) && !guarded.find("Zed") && guarded.players().size() == 3;
	}
	checks.expect(count_refused && ops_ignored, "online: a count the message cannot hold (detail flag set) and a delta op other than 1, 2, 3 are ignored");

	online_view limited;
	limited.set_limit(2);
	const auto big_first = online_page(flag::first_page, 30000, three);
	const auto big_last = online_page(flag::last_page, 30000, {{"Gus", 1, 0}});
	const bool over = !limited.on_list(big_first.data(), big_first.size(), 1) && !limited.on_list(big_last.data(), big_last.size(), 2) && !limited.has_list();
	limited.on_list(page.data(), page.size(), 3);   // 3 entries in one page: over the limit too
	const auto two = online_page(flag::first_page | flag::last_page, 30000, {{"Hal", 1, 0}, {"Ivo", 2, 0}});
	const bool under = limited.on_list(two.data(), two.size(), 4) && limited.players().size() == 2;
	checks.expect(over && !limited.find("Gus") && under, "online: a list past online.max_list_entries is dropped whole, its later pages too; the next list within it is read");

	// The inbox routes both codes and the session's reset forgets the list
	social_inbox inbox;
	inbox.on_notify(net::Notify::OnlineList, page.data(), page.size(), "Alwen");
	const bool routed = inbox.online.has_list() && inbox.online.players().size() == 3;
	inbox.reset();
	checks.expect(routed && !inbox.online.has_list(), "online: the inbox takes the list from the notify and forgets it at a relog");
}

/// <summary>HH-0678: the protocol 21 chat relay (the 19-byte header with its flags byte) reads without shifting a line.</summary>
static void check_chat_relay_flag(check_list& checks)
{
	const auto relay = [](std::uint8_t flags, std::string_view text)
	{
		hb::net::PacketChatRelayHeader header{};
		header.header.msg_id = net::MsgId::CommandChatMsg;
		header.header.msg_type = 77;
		write_fixed(header.name, "Brin");
		header.chat_type = chat_kind::shout;
		header.flags = flags;
		std::vector<char> bytes = packet_bytes(header);
		bytes.insert(bytes.end(), text.begin(), text.end());
		bytes.push_back('\0');
		return bytes;
	};
	const auto tagged = relay(hb::net::chat_relay_flag::gm_tag, "selling a sword");
	const auto plain = relay(0, "selling a sword");
	const auto line_tagged = parse_chat_relay(tagged.data(), tagged.size());
	const auto line_plain = parse_chat_relay(plain.data(), plain.size());
	const bool tagged_ok = line_tagged && line_tagged->gm && line_tagged->text == "selling a sword" && line_tagged->sender == "Brin"
		&& line_tagged->kind == chat_kind::shout && line_tagged->sender_id == 77;
	const bool plain_ok = line_plain && !line_plain->gm && line_plain->text == "selling a sword" && line_plain->sender == "Brin";
	checks.expect(sizeof(hb::net::PacketChatRelayHeader) == 19 && tagged_ok && plain_ok,
		"online: the protocol 21 chat relay reads its flags byte (GM tag) and the text after it unshifted");
	const bool short_ok = !parse_chat_relay(tagged.data(), 18) && parse_chat_relay(tagged.data(), 19) && parse_chat_relay(tagged.data(), 19)->text.empty();
	checks.expect(short_ok, "online: a relay shorter than its 19-byte header is refused, one with no text reads an empty line");
}

/// <summary>HH-0678: the bot's own cooldown, the server's refresh floor, the rate cap, and the back-off after an unanswered request.</summary>
static void check_online_gate(check_list& checks)
{
	online_settings settings;   // cooldown 300 s, 3 per 60 min, reply wait 10 s, back-off 900 s up to 7200 s
	online_gate gate;
	const bool first = gate.check(settings, 0) == online_verdict::send;
	gate.sent(settings, 0);
	const bool waits = gate.check(settings, 1000) == online_verdict::waiting;
	gate.answered(settings, 2000, 30000);
	const bool cools = gate.check(settings, 100000) == online_verdict::cooling && gate.check(settings, 299999) == online_verdict::cooling;
	const bool again = gate.check(settings, 300000) == online_verdict::send;
	checks.expect(first && waits && cools && again, "online: one request out at a time, then the bot's cooldown (300 s) before the next");

	// The server's cooldown is a floor: a refresh time longer than the bot's own holds it
	online_gate slow;
	slow.sent(settings, 0);
	slow.answered(settings, 1000, 600000);
	checks.expect(slow.check(settings, 400000) == online_verdict::cooling && slow.check(settings, 601000 + 1000) == online_verdict::send,
		"online: the server's refresh time (carried by the list) is a floor under the cooldown");

	// A forged refresh time is cut to online.max_refresh_seconds: it cannot silence a bot for weeks
	online_gate forged;
	forged.sent(settings, 0);
	forged.answered(settings, 1000, 0xFFFFFFFFu);
	const bot_time limit = 1000 + static_cast<bot_time>(settings.max_refresh_seconds) * 1000 + 1000;
	checks.expect(forged.next_ms() == limit && forged.check(settings, limit) == online_verdict::send,
		"online: a refresh time past online.max_refresh_seconds is cut to it", std::format("next {} ms", forged.next_ms()));

	// The cap: three in the window, the fourth waits for the first to age out
	online_settings quick = settings;
	quick.cooldown_seconds = 30;
	online_gate capped;
	bot_time at = 0;
	int sent = 0;
	for (; at < 3600000 && capped.check(quick, at) == online_verdict::send; at += 40000)
	{
		capped.sent(quick, at);
		capped.answered(quick, at + 500, 1000);
		++sent;
	}
	const bool held = sent == 3 && capped.check(quick, 3500000) == online_verdict::capped;
	const bool freed = capped.check(quick, 3600000 + 1) == online_verdict::send;
	checks.expect(held && freed, "online: at most online.max_per_window requests within online.window_minutes, however the draws fall",
		std::format("{} sent in the first hour", sent));

	// A request the server leaves unanswered: noted once, backed off, the back-off doubling to its ceiling, never resent in a loop
	online_gate silent;
	silent.sent(settings, 0);
	const bool too_soon = !silent.expire(settings, 9999);
	const bool noted = silent.expire(settings, 10000) && !silent.waiting() && silent.unanswered() == 1 && !silent.expire(settings, 20000);
	const bool backed_off = silent.check(settings, 10000 + 899000) == online_verdict::cooling && silent.backoff_seconds(settings) == 900;
	silent.sent(settings, 2000000);
	silent.expire(settings, 2010000);
	const bool doubled = silent.backoff_seconds(settings) == 1800 && silent.check(settings, 2010000 + 1799000) == online_verdict::cooling;
	online_gate hopeless;
	for (int miss = 0; miss < 6; ++miss)
	{
		hopeless.sent(settings, 0);
		hopeless.expire(settings, 10000);
	}
	const bool ceiling = hopeless.backoff_seconds(settings) == settings.max_backoff_seconds;
	silent.answered(settings, 2020000, 30000);
	checks.expect(too_soon && noted && backed_off && doubled && ceiling && silent.unanswered() == 0,
		"online: an unanswered request is noted once and backed off (900 s, doubling to 7200 s); an answer clears the misses");
}

/// <summary>HH-0678: before a party check or a trade shout, an old list is asked for and a fresh one is used as it is.</summary>
static void check_online_triggers(check_list& checks)
{
	online_settings settings;   // a list is fresh 600 s
	online_view view;
	online_gate gate;
	const bool old_asks = online_look_decision(settings, view, gate, 1000) == online_look::maybe;   // no list yet
	const auto page = online_page(hb::net::online_list_flag::first_page | hb::net::online_list_flag::last_page, 30000, {{"Alwen", 1, 0}});
	view.on_list(page.data(), page.size(), 1000);
	const bool fresh_skips = online_look_decision(settings, view, gate, 500000) == online_look::skip;
	const bool stale_asks = online_look_decision(settings, view, gate, 601000) == online_look::maybe;
	gate.sent(settings, 601000);
	const bool out_waits = online_look_decision(settings, view, gate, 603000) == online_look::wait;
	gate.expire(settings, 611000);
	const bool timed_out_goes_on = online_look_decision(settings, view, gate, 612000) == online_look::skip;   // backed off: the check goes on
	checks.expect(old_asks && fresh_skips && stale_asks && out_waits && timed_out_goes_on,
		"online: an old or missing list may be asked for before a party check, a fresh one is used as it is, a request out is waited for, and an "
		"unanswered one never stalls the check");

	online_settings off = settings;
	off.enabled = false;
	online_gate idle;
	online_settings cool = settings;
	online_gate recent;
	recent.sent(cool, 0);
	recent.answered(cool, 500, 1000);
	checks.expect(online_look_decision(off, online_view{}, idle, 0) == online_look::skip
		&& online_look_decision(cool, online_view{}, recent, 100000) == online_look::skip,
		"online: switched off, or inside the cooldown, a check never asks");

	// Who draws: sociability for a party, chattiness for a trade, both held to 0..1
	const bool chances = std::abs(online_look_chance(settings, online_reason::party, 0.5, 0.9) - 0.25) < 1e-9
		&& std::abs(online_look_chance(settings, online_reason::trade, 0.5, 0.5) - 0.2) < 1e-9
		&& std::abs(online_look_chance(settings, online_reason::random_look, 1.0, 0.0) - settings.random_chance) < 1e-9
		&& online_look_chance(settings, online_reason::party, 9.0, 0.0) <= 1.0 && online_look_chance(settings, online_reason::trade, 0.0, 0.0) == 0.0;
	checks.expect(chances, "online: the chance of a look scales with sociability (party, random) or chattiness (trade)");

	// A party check passes over a player the list tags a GM
	party_settings party;
	std::vector<party_candidate> seen{{"Plain", 2, false, true, false, false}, {"Tagged", 2, false, true, false, true}};
	party_misses misses;
	const auto names = party_targets(party, seen, {}, {}, 60000, &misses);
	checks.expect(names == std::vector<std::string>{"Plain"} && misses.gm == 1, "online: a party check passes over a player the list tags a GM");
}

static void check_online(check_list& checks)
{
	check_online_list(checks);
	check_chat_relay_flag(checks);
	check_online_gate(checks);
	check_online_triggers(checks);
}

void check_social(check_list& checks, const game_data& data, const bot_config& config)
{
	check_online(checks);
	check_chat_templates(checks);
	check_chat_intents(checks);
	check_chat_limits(checks);
	check_party(checks);
	check_trade_values(checks, data, config);
	check_trade_guard(checks);
	check_social_intelligence(checks, config);

	// bot-chat.json item names come from the localization, not the row's name
	const item_info* dagger = data.item(1);
	checks.expect(dagger && !dagger->display_name.empty() && dagger->display_name != dagger->name, "chat: item names come from the localization "
		"(what a player calls them)", dagger ? std::format("{} -> {}", dagger->name, dagger->display_name) : std::string("no item 1"));
}

/// <summary>The hunt's sheathe between fights (HH-0670): after the idle delay, never while a monster attacks or closes in or inside a danger
/// zone, never for a bot of low sociability, and an engage (no idle time) re-arms it.</summary>
static void check_sheathe(check_list& checks)
{
	const hunt_settings hunt;   // 4000 ms idle, share 0.7: sociability 0.3 or more sheathes
	const threat_count calm;
	threat_count attacked;
	attacked.adjacent = 1;
	threat_count closing;
	closing.closing = 1;
	const bot_time start = 10000;
	const double social = 0.8;
	const double caution = 0.5;   // delay 4000 x 1.5 = 6000 ms
	checks.expect(!sheathe_now(hunt, social, caution, start, start + 5999, calm, false)
		&& sheathe_now(hunt, social, caution, start, start + 6000, calm, false), "hunt: a bot sheathes once idle between fights for the delay times 1 + caution, not before");
	checks.expect(!sheathe_now(hunt, social, caution, start, start + 60000, attacked, false)
		&& !sheathe_now(hunt, social, caution, start, start + 60000, closing, false), "hunt: it never sheathes while a monster attacks it or closes in");
	checks.expect(!sheathe_now(hunt, social, caution, start, start + 60000, calm, true), "hunt: it never sheathes inside a danger zone");
	checks.expect(!sheathe_now(hunt, social, caution, std::nullopt, start + 60000, calm, false), "hunt: an engage clears the idle time, so it re-arms "
		"(the swing turns combat mode on) and does not sheathe again until idle anew");
	hunt_settings off = hunt;
	off.sheathe_between_fights = false;
	checks.expect(!sheathe_now(hunt, 0.2, caution, start, start + 60000, calm, false)
		&& !sheathe_now(off, social, caution, start, start + 60000, calm, false), "hunt: a bot of low sociability (below 1 - sheathe_share) keeps its weapon out, and so does every bot with sheathing off");
}

void check_social_config(check_list& checks, const std::filesystem::path& config_dir)
{
	check_sheathe(checks);
	check_chat_book_file(checks, config_dir);
	const std::filesystem::path dir = config_dir / "brain-check-social-config";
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
	const auto tuned = load("{\"chat\": {\"shout_chance\": 0.5, \"enabled\": false, \"hold_cap_seconds\": 30}, "
		"\"party\": {\"ask_radius_tiles\": 5, \"answer_cooldown_seconds\": 5, \"miss_log_seconds\": 60, \"invite_wait_seconds\": 40}, "
		"\"trade\": {\"fair_ratio\": 1.2, \"rarity_source\": \"shop\", \"rarity_rare_drop\": 0.0001}}");
	const auto bad_chance = load("{\"chat\": {\"shout_chance\": 1.5}}");
	const auto bad_source = load("{\"trade\": {\"rarity_source\": \"price\"}}");
	const auto bad_ratio = load("{\"trade\": {\"fair_ratio\": 0.5}}");
	const auto bad_wait = load("{\"party\": {\"invite_wait_seconds\": 1}}");
	const auto crossed = load("{\"party\": {\"answer_delay_min_ms\": 9000, \"answer_delay_max_ms\": 1000}}");
	const auto crossed_rarity = load("{\"trade\": {\"rarity_common_drop\": 0.01, \"rarity_rare_drop\": 0.05}}");
	const auto hunt_tuned = load("{\"hunt\": {\"sheathe_between_fights\": false, \"sheathe_idle_ms\": 9000, \"sheathe_share\": 0.25}}");
	const auto bad_idle = load("{\"hunt\": {\"sheathe_idle_ms\": 100}}");
	const auto bad_share = load("{\"hunt\": {\"sheathe_share\": 1.5}}");
	const online_settings online;
	const auto online_tuned = load("{\"online\": {\"cooldown_seconds\": 60, \"max_per_window\": 2, \"before_party_chance\": 0.9, \"use_list\": false, "
		"\"backoff_seconds\": 120, \"max_backoff_seconds\": 240, \"random_chance\": 0.0}}");
	const auto online_bad_cooldown = load("{\"online\": {\"cooldown_seconds\": 5}}");
	const auto online_bad_cap = load("{\"online\": {\"max_per_window\": 0}}");
	const auto online_bad_chance = load("{\"online\": {\"before_trade_chance\": 1.5}}");
	const auto online_crossed = load("{\"online\": {\"backoff_seconds\": 900, \"max_backoff_seconds\": 100}}");
	checks.expect(missing && missing->online.cooldown_seconds == online.cooldown_seconds && missing->online.max_per_window == 3
		&& missing->online.window_minutes == 60 && missing->online.before_party_chance == online.before_party_chance && missing->online.enabled
		&& online_tuned && online_tuned->online.cooldown_seconds == 60 && online_tuned->online.max_per_window == 2
		&& online_tuned->online.before_party_chance == 0.9 && !online_tuned->online.use_list && online_tuned->online.random_chance == 0.0
		&& !online_bad_cooldown && !online_bad_cap && !online_bad_chance && !online_crossed,
		"online config: missing keys keep their defaults, tuned keys are read; a cooldown under 30 s, a cap of 0, a chance past 1 or a "
		"back-off ceiling below its start fail the load");
	const hunt_settings hunt;
	checks.expect(missing && missing->hunt.sheathe_between_fights == hunt.sheathe_between_fights && missing->hunt.sheathe_idle_ms == hunt.sheathe_idle_ms
		&& missing->hunt.sheathe_share == hunt.sheathe_share && hunt_tuned && !hunt_tuned->hunt.sheathe_between_fights
		&& hunt_tuned->hunt.sheathe_idle_ms == 9000 && hunt_tuned->hunt.sheathe_share == 0.25 && !bad_idle && !bad_share,
		"hunt config: missing sheathe keys keep their defaults, tuned ones are read; an idle delay under 500 ms or a share past 1 fails the load");
	const chat_settings chat;
	const trade_settings trade;
	const bool missing_ok = missing && missing->chat.shout_chance == chat.shout_chance && missing->trade.rarity_source == trade.rarity_source
		&& missing->party.ask_cooldown_minutes == 10 && missing->party.miss_log_seconds == 300
		&& missing->trade.rarity_common_drop == trade.rarity_common_drop;
	const bool tuned_ok = tuned && tuned->chat.shout_chance == 0.5 && !tuned->chat.enabled && tuned->party.ask_radius_tiles == 5
		&& tuned->party.miss_log_seconds == 60 && tuned->party.invite_wait_seconds == 40 && tuned->chat.hold_cap_seconds == 30
		&& tuned->party.answer_cooldown_seconds == 5 && tuned->trade.fair_ratio == 1.2 && tuned->trade.rarity_source == "shop"
		&& tuned->trade.rarity_rare_drop == 0.0001;
	checks.expect(missing_ok && tuned_ok && !bad_chance && !bad_source && !bad_ratio && !bad_wait && !crossed && !crossed_rarity,
		"social config: missing "
		"chat, party and trade keys keep their defaults, tuned keys are read; a chance past 1, an unknown rarity source, a fair ratio below 1, "
		"crossed delays or a rare drop chance not below the common one fail the load");
	std::filesystem::remove(dir / "bots.json", ec);
	std::filesystem::remove(dir, ec);
}

} // namespace hb::bot_host
