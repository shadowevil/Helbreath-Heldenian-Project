// bot_chat.cpp: bot-chat.json, template filling, intents and the chat driver. Notes: bot_chat.h.

#include "bot_chat.h"
#include "bot_character.h"
#include "bot_game_data.h"
#include "bot_log_channels.h"
#include "bot_session.h"
#include "bot_social.h"
#include "bot_survival.h"
#include "bot_tasks.h"
#include "bot_wire.h"
#include "json.hpp"
#include "log.h"
#include "packet/shared_packets.h"
#include <algorithm>
#include <array>
#include <format>
#include <fstream>
#include <numeric>
#include <system_error>
#include <utility>

namespace hb::bot_host
{

constexpr std::string_view chat_file_name = "bot-chat.json";
constexpr std::array<std::string_view, 8> placeholders{"item", "price", "count", "spot", "map", "level", "me", "name"};
constexpr std::array<std::string_view, static_cast<std::size_t>(chat_intent::count)> intent_names{"greeting", "price", "party", "trade", "unknown"};

std::string_view intent_name(chat_intent intent)
{
	const auto index = static_cast<std::size_t>(intent);
	return index < intent_names.size() ? intent_names[index] : "unknown";
}

std::string ascii_lower(std::string_view text)
{
	std::string out(text);
	for (char& c : out)
	{
		if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
	}
	return out;
}

bool same_name(std::string_view a, std::string_view b)
{
	return a.size() == b.size() && ascii_lower(a) == ascii_lower(b);
}

/// <summary>A letter or digit: what a word is made of.</summary>
static bool word_char(char c)
{
	return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9');
}

/// <summary>Whether needle (lowercase) stands in haystack (lowercase) as a whole word or phrase.</summary>
static bool has_word(std::string_view haystack, std::string_view needle)
{
	if (needle.empty()) return false;
	for (std::size_t at = haystack.find(needle); at != std::string_view::npos; at = haystack.find(needle, at + 1))
	{
		const bool starts = at == 0 || !word_char(haystack[at - 1]);
		const std::size_t end = at + needle.size();
		const bool ends = end >= haystack.size() || !word_char(haystack[end]);
		if (starts && ends) return true;
	}
	return false;
}

std::optional<chat_line> parse_chat_relay(const char* data, std::size_t size)
{
	const auto* relay = hb::net::PacketCast<hb::net::PacketChatRelayHeader>(data, size);
	if (!relay) return std::nullopt;
	chat_line line;
	line.sender_id = relay->header.msg_type;
	line.sender = read_fixed(relay->name);
	line.kind = relay->chat_type;
	line.gm = (relay->flags & hb::net::chat_relay_flag::gm_tag) != 0;
	const char* text = data + sizeof(hb::net::PacketChatRelayHeader);
	const char* end = data + size;
	line.text.assign(text, std::find(text, end, '\0'));
	return line;
}

const std::vector<std::string>& chat_book::group(std::string_view name) const
{
	static const std::vector<std::string> none;
	const auto found = groups.find(name);
	return found != groups.end() ? found->second : none;
}

chat_book default_chat_book()
{
	chat_book book;
	book.groups = {
		{"shout.sell", {"Selling {item} for {price} gold, whisper me", "WTS {item}, {price} gold. /to {me}", "{item} for sale, {price}g",
			"anyone need {item}? {price} gold"}},
		{"shout.buy", {"Buying {item}, paying {price} each", "WTB {item}, {price}g each, whisper {me}", "need {item}, {price} gold each"}},
		{"shout.party", {"LF party at {map}, level {level}", "anyone want to hunt {map}? lvl {level}", "looking for group, {map}"}},
		{"shout.help", {"low on potions at {map}, anyone selling?", "need potions at {map}", "anyone have spare potions? at {map}"}},
		{"local", {"nice", "this place is busy today", "slow spawn here", "anyone else hunting here?", "ugh, almost out of potions", "brb",
			"good hunting", "lol"}},
		{"reply.greeting", {"hi {name}", "hey", "hello {name}", "yo", "hi there"}},
		{"reply.price", {"{item} for {price} gold", "{price} for the {item}", "asking {price} gold for {item}"}},
		{"reply.price_none", {"not selling anything right now", "nothing for sale atm, sorry", "nah, nothing to sell"}},
		{"reply.trade", {"I have {item}, {price} gold. open a trade", "sure, {item} for {price}, trade me", "{item}, {price}g, send a trade"}},
		{"reply.trade_none", {"nothing to trade right now", "sorry, got nothing you'd want", "not trading atm"}},
		{"reply.party_yes", {"sure", "ok, sending a request", "sure, one sec", "yeah let's go"}},
		{"reply.party_no", {"no thanks, soloing", "maybe later", "nah, I'm good"}},
		{"party.invite", {"{name}, want to party? hunting {map}", "pt? I'm lvl {level}", "{name}, join me? we can hunt together",
			"want to group up at {map}?"}},
		{"reply.unknown", {"?", "what?", "huh", "sorry, busy", "hm?"}},
		{"trade.thanks_gift", {"thanks!", "oh, thank you", "ty {name}", "thx"}},
		{"trade.thanks_deal", {"thanks, good trade", "ty", "pleasure doing business", "deal, thanks"}},
		{"trade.decline", {"sorry, not worth it to me", "no thanks", "that's too low", "can't do that one, sorry"}},
		{"trade.cannot_carry", {"bag's full, sorry", "can't carry that", "too heavy for me right now"}},
		{"trade.busy", {"busy, sorry", "not now", "one sec, fighting"}},
	};
	book.keywords[static_cast<std::size_t>(chat_intent::greeting)] = {"hi", "hello", "hey", "yo", "sup", "greetings", "hiya", "morning"};
	book.keywords[static_cast<std::size_t>(chat_intent::price)] = {"price", "how much", "cost", "pc", "what for", "how many gold"};
	book.keywords[static_cast<std::size_t>(chat_intent::party)] = {"party", "pt", "group", "join me", "hunt together", "team"};
	book.keywords[static_cast<std::size_t>(chat_intent::trade)] = {"trade", "buy", "sell", "wts", "wtb", "exchange", "selling", "buying"};
	return book;
}

/// <summary>bot-chat.json as written on first run.</summary>
static nlohmann::ordered_json chat_json(const chat_book& book)
{
	nlohmann::ordered_json root;
	root["note"] = "Bot chat templates (HH-0670, d-172). Placeholders: {item} {price} {count} {spot} {map} {level} {me} {name}. "
		"Lines are cut to 90 characters; a leading / ! ~ $ @ ^ or # is removed (the bot adds a shout's prefix itself). Edit freely; "
		"a group left out keeps its defaults.";
	nlohmann::ordered_json groups = nlohmann::ordered_json::object();
	for (const auto& [name, lines] : book.groups) groups[name] = lines;
	root["groups"] = groups;
	nlohmann::ordered_json intents = nlohmann::ordered_json::object();
	for (std::size_t i = 0; i + 1 < intent_names.size(); ++i) intents[std::string(intent_names[i])] = book.keywords[i];
	root["intents"] = intents;
	return root;
}

/// <summary>A parsed bot-chat.json over the defaults: groups and intents it holds replace the defaults' (bad templates skipped).</summary>
static chat_book chat_from_json(const nlohmann::json& root, const std::filesystem::path& file)
{
	chat_book book = default_chat_book();
	std::size_t skipped = 0;
	if (const auto groups = root.find("groups"); groups != root.end() && groups->is_object())
	{
		for (const auto& [name, lines] : groups->items())
		{
			std::vector<std::string> kept;
			for (const auto& line : lines.get<std::vector<std::string>>())
			{
				if (template_valid(line) && !sanitize_chat(line).empty())
				{
					kept.push_back(line);
				}
				else
				{
					++skipped;
				}
			}
			book.groups[name] = std::move(kept);
		}
	}
	if (const auto intents = root.find("intents"); intents != root.end() && intents->is_object())
	{
		for (std::size_t i = 0; i + 1 < intent_names.size(); ++i)
		{
			const auto words = intents->find(std::string(intent_names[i]));
			if (words == intents->end()) continue;
			book.keywords[i].clear();
			for (const auto& word : words->get<std::vector<std::string>>())
			{
				if (!word.empty()) book.keywords[i].push_back(ascii_lower(word));
			}
		}
	}
	if (skipped > 0) hb::logger::warn("{}: {} template(s) skipped (an unknown placeholder, or nothing left once cleaned)", file.string(), skipped);
	return book;
}

std::optional<chat_book> load_or_create_chat_book(const std::filesystem::path& config_dir)
{
	const std::filesystem::path file = config_dir / chat_file_name;
	std::error_code ec;
	const bool exists = std::filesystem::exists(file, ec);
	if (ec)
	{
		// Unknown is not missing: writing now could truncate a file that is there
		hb::logger::error("Cannot tell whether {} exists ({})", file.string(), ec.message());
		return std::nullopt;
	}
	if (!exists)
	{
		chat_book book = default_chat_book();
		std::ofstream out(file, std::ios::binary | std::ios::trunc);
		out << chat_json(book).dump(1, '\t') << '\n';
		if (!out)
		{
			hb::logger::error("Could not write {}", file.string());
			return std::nullopt;
		}
		hb::logger::log("Wrote {} with the default chat templates", file.string());
		return book;
	}
	std::ifstream in(file, std::ios::binary);
	if (!in)
	{
		hb::logger::error("Could not read {}", file.string());
		return std::nullopt;
	}
	try
	{
		chat_book book = chat_from_json(nlohmann::json::parse(in), file);
		hb::logger::log("Loaded {} ({} template groups)", file.string(), book.groups.size());
		return book;
	}
	catch (const nlohmann::json::exception& e)
	{
		hb::logger::error("{} is not valid ({}); fix or delete it, it is never rewritten", file.string(), e.what());
		return std::nullopt;
	}
}

bool template_valid(std::string_view text)
{
	for (std::size_t open = text.find('{'); open != std::string_view::npos; open = text.find('{', open + 1))
	{
		const std::size_t close = text.find('}', open);
		if (close == std::string_view::npos) return false;
		const std::string_view name = text.substr(open + 1, close - open - 1);
		if (std::find(placeholders.begin(), placeholders.end(), name) == placeholders.end()) return false;
	}
	return true;
}

std::string sanitize_chat(std::string_view text)
{
	constexpr std::string_view leading = "/!~$@^#";
	std::string out;
	out.reserve(text.size());
	for (const char c : text)
	{
		if (c >= 0x20 && c <= 0x7E) out.push_back(c);   // printable ASCII; control and other bytes dropped
	}
	std::size_t start = 0;
	while (start < out.size() && (out[start] == ' ' || leading.find(out[start]) != std::string_view::npos)) ++start;
	out.erase(0, start);
	while (!out.empty() && out.back() == ' ') out.pop_back();
	if (out.size() > max_chat_bytes) out.resize(max_chat_bytes);
	return out;
}

std::optional<std::string> fill_template(std::string_view text, const chat_fill& values)
{
	if (!template_valid(text)) return std::nullopt;
	std::string out;
	std::size_t at = 0;
	for (std::size_t open = text.find('{'); open != std::string_view::npos; open = text.find('{', at))
	{
		const std::size_t close = text.find('}', open);
		out.append(text.substr(at, open - at));
		const auto value = values.find(text.substr(open + 1, close - open - 1));
		if (value == values.end() || value->second.empty()) return std::nullopt;
		out += value->second;
		at = close + 1;
	}
	out.append(text.substr(at));
	if (out.size() > max_chat_bytes) return std::nullopt;   // whole or not at all: a cut line reads like a bot
	std::string clean = sanitize_chat(out);
	if (clean.empty()) return std::nullopt;
	return clean;
}

bool is_valid_whisper_name(std::string_view name)
{
	return !name.empty() && name.size() <= 10 && std::all_of(name.begin(), name.end(), word_char);
}

bool names_me(std::string_view text, std::string_view name)
{
	return !name.empty() && has_word(ascii_lower(text), ascii_lower(name));
}

std::array<double, static_cast<std::size_t>(chat_intent::count)> intent_scores(const chat_book& book, std::string_view text)
{
	std::array<double, static_cast<std::size_t>(chat_intent::count)> scores{};
	const std::string said = ascii_lower(text);
	for (std::size_t i = 0; i < scores.size(); ++i)
	{
		if (i == static_cast<std::size_t>(chat_intent::unknown))
		{
			scores[i] = 0.0;
			continue;
		}
		int hits = 0;
		for (const std::string& word : book.keywords[i])
		{
			if (has_word(said, word)) ++hits;
		}
		scores[i] = hits > 0 ? hits : -1.0;
	}
	return scores;
}

chat_intent read_intent(const chat_book& book, std::string_view text, const wits& mind, std::mt19937& random, bool& slipped)
{
	const auto scores = intent_scores(book, text);
	std::size_t best = static_cast<std::size_t>(chat_intent::unknown);
	for (std::size_t i = 0; i < scores.size(); ++i)
	{
		if (scores[i] > scores[best]) best = i;
	}
	slipped = false;
	if (!mind.slips(random)) return static_cast<chat_intent>(best);
	const auto other = runner_up(scores, best);
	if (!other) return static_cast<chat_intent>(best);
	slipped = true;
	return static_cast<chat_intent>(*other);
}

bool reply_limiter::allow(const chat_settings& settings, std::string_view sender, bot_time now)
{
	const bot_time window = static_cast<bot_time>(settings.reply_window_minutes) * 60000;
	while (!m_replies.empty() && reached(now, m_replies.front().second + window)) m_replies.pop_front();
	if (static_cast<int>(m_replies.size()) >= settings.max_replies) return false;
	const std::string who = ascii_lower(sender);
	int to_sender = 0;
	for (const auto& [name, at] : m_replies)
	{
		if (name != who) continue;
		++to_sender;
		if (!reached(now, at + static_cast<bot_time>(settings.sender_cooldown_seconds) * 1000)) return false;
	}
	return to_sender < settings.sender_max_replies;
}

void reply_limiter::note(std::string_view sender, bot_time now)
{
	m_replies.emplace_back(ascii_lower(sender), now);
}

void chat_driver::reset()
{
	*this = chat_driver{};
}

/// <summary>The values every template may name: the bot's name, level and map, and the speaker's name.</summary>
static chat_fill base_fill(const social_tick& tick, std::string_view speaker)
{
	chat_fill values;
	values["me"] = tick.session.character_name();
	values["level"] = std::to_string(tick.session.level());
	values["map"] = tick.session.navigation().map_name();
	values["spot"] = tick.session.navigation().map_name();
	if (!speaker.empty()) values["name"] = std::string(speaker);
	return values;
}

/// <summary>An advert's item, count and price as template values.</summary>
static void fill_ad(chat_fill& values, const game_data& data, const trade_ad& ad)
{
	const item_info* info = data.item(ad.item_id);
	values["item"] = info ? info->display_name : std::string("item");
	values["count"] = std::to_string(ad.count);
	values["price"] = std::to_string(ad.price);
}

bool chat_driver::say(social_tick& tick, std::string_view group, chat_fill values, std::string_view to, bot_time extra_delay_ms)
{
	const auto& lines = tick.book.group(group);
	if (lines.empty()) return false;
	// Templates in a random order: the first that fills (one may name a value this moment lacks)
	std::vector<std::size_t> order(lines.size());
	std::iota(order.begin(), order.end(), std::size_t{0});
	std::shuffle(order.begin(), order.end(), tick.random);
	for (const std::size_t index : order)
	{
		const auto text = fill_template(lines[index], values);
		if (!text) continue;
		const chat_settings& settings = tick.config.chat;
		const bot_time typing = static_cast<bot_time>(text->size()) * settings.reply_ms_per_char;
		outgoing_line line;
		line.due_ms = tick.now + extra_delay_ms + tick.paced(settings.reply_delay_min_ms, settings.reply_delay_max_ms) + typing;
		line.text = *text;
		line.kind = to.empty() ? chat_kind::local : chat_kind::whisper;
		line.to = std::string(to);
		m_queue.push_back(std::move(line));
		return true;
	}
	return false;
}

std::optional<bot_time> chat_driver::invite(social_tick& tick, std::string_view name)
{
	if (!say(tick, "party.invite", base_fill(tick, name), name)) return std::nullopt;
	return m_queue.back().due_ms;
}

void chat_driver::drop_whispers_to(std::string_view name)
{
	std::erase_if(m_queue, [name](const outgoing_line& line) { return line.kind == chat_kind::whisper && same_name(line.to, name); });
}

void chat_driver::update(social_tick& tick)
{
	read_inbox(tick);
	if (!tick.config.chat.enabled)
	{
		m_queue.clear();
		return;
	}
	maybe_shout(tick);
	maybe_idle_line(tick);
	send_due(tick);
}

void chat_driver::read_inbox(social_tick& tick)
{
	social_inbox& inbox = tick.session.social();
	while (!inbox.chat.empty())
	{
		const chat_line line = std::move(inbox.chat.front());
		inbox.chat.pop_front();
		if (!tick.config.chat.enabled) continue;
		if (line.sender.empty() || same_name(line.sender, tick.session.character_name())) continue;   // its own echo
		const bool addressed = line.kind == chat_kind::whisper || (line.kind == chat_kind::local && names_me(line.text, tick.session.character_name()));
		if (addressed) answer(tick, line);
	}
}

void chat_driver::answer(social_tick& tick, const chat_line& line)
{
	const chat_settings& settings = tick.config.chat;
	const std::string_view how = line.kind == chat_kind::whisper ? "whisper" : "local";
	// The limiter gates everything (asking again and again rerolls nothing); the chattiness roll decides words or silence
	const bool allowed = m_limiter.allow(settings, line.sender, tick.now);
	const bool reply = allowed && tick.chance(settings.reply_chance_base + settings.reply_chance_per_chattiness * tick.traits.chattiness);
	if (!allowed || (!reply && line.kind != chat_kind::whisper))
	{
		hb::logger::debug<hb::log_channel::brain>("{}: chat: {} line of {} bytes from {}: not answered", tick.account(), how, line.text.size(),
			line.sender);
		return;
	}
	// A line it answers, or a whisper, is read (and maybe misread) once
	bool slipped = false;
	const chat_intent intent = read_intent(tick.book, line.text, tick.mind, tick.random, slipped);
	// Never the player's words at info: their length and what the bot read into them
	hb::logger::debug<hb::log_channel::brain>("{}: chat: {} line of {} bytes from {}: intent {}{}", tick.account(), how, line.text.size(),
		line.sender, intent_name(intent), reply ? "" : ", not answered");
	if (slipped)
	{
		tick.mind.note(tick.account(), "chat", std::format("misread a line from {} as {}", line.sender, intent_name(intent)));
	}
	if (!reply)
	{
		// A whispered party invite it does not answer in words is still taken or left by the accept roll (d-179: as players do)
		if (!acts_unanswered(line.kind, intent)) return;
		m_limiter.note(line.sender, tick.now);
		answer_party(tick, line.sender);
		return;
	}
	m_limiter.note(line.sender, tick.now);

	const std::string to = line.kind == chat_kind::whisper ? line.sender : std::string();
	chat_fill values = base_fill(tick, line.sender);
	std::string_view group = "reply.unknown";
	switch (intent)
	{
	case chat_intent::greeting:
		group = "reply.greeting";
		break;
	case chat_intent::price:
	case chat_intent::trade:
		group = answer_trade(tick, intent, values);
		break;
	case chat_intent::party:
		group = answer_party(tick, line.sender);
		break;
	default:
		break;
	}
	if (say(tick, group, std::move(values), to))
	{
		hb::logger::log<hb::log_channel::brain>("{}: chat: answers {} ({}, {})", tick.account(), line.sender, intent_name(intent), group);
	}
}

std::string_view chat_driver::answer_trade(social_tick& tick, chat_intent intent, chat_fill& values)
{
	bot_social& social = tick.social;
	const bot_character& character = tick.session.character();
	std::optional<trade_ad> ad = social.sale(character, tick.now);
	if (!ad && tick.config.trade.enabled)
	{
		ad = pick_sale(tick.config, tick.data, character, tick.traits.build, bot_social::targets_of(tick),
			tick.session.refused_equips());
		if (ad)
		{
			ad->until_ms = tick.now + static_cast<bot_time>(tick.config.chat.ad_memory_minutes) * 60000;
			social.advertise(*ad);
		}
	}
	if (!ad) return intent == chat_intent::price ? "reply.price_none" : "reply.trade_none";
	fill_ad(values, tick.data, *ad);
	if (intent == chat_intent::trade) social.hold(tick, "a player asked to trade");
	return intent == chat_intent::price ? "reply.price" : "reply.trade";
}

std::string_view chat_driver::answer_party(social_tick& tick, std::string_view sender)
{
	party_driver& party = tick.social.party();
	const bool invited = party.invited(sender);
	// Two bots that invited each other: the lower name asks, this one waits for that ask (and takes it) and says nothing. A real player
	// who answers in chat always gets the ask
	const bool fellow_bot = tick.invites && tick.invites->is_bot(sender);
	if (invited && fellow_bot && !asks_first(tick.session.character_name(), sender)) return {};
	bool yes = tick.config.party.enabled && !tick.session.social().party.in_party() && !tick.leaving
		&& (invited || tick.chance(party_accept_chance(tick.config.party, tick.traits.sociability)))
		&& tick.social.hold(tick, "a player asked for a party");
	if (yes) yes = party.ask(tick, sender, invited ? "they answered its invite" : "a player asked in chat");   // the yes only once it is sent
	return yes ? "reply.party_yes" : "reply.party_no";
}

std::vector<std::pair<std::string_view, int>> chat_driver::shout_kinds(social_tick& tick) const
{
	const chat_settings& settings = tick.config.chat;
	const bot_character& character = tick.session.character();
	const supply_targets targets = bot_social::targets_of(tick);
	std::vector<std::pair<std::string_view, int>> kinds;
	if (tick.config.trade.enabled && settings.shout_weight_sell > 0
		&& pick_sale(tick.config, tick.data, character, tick.traits.build, targets, tick.session.refused_equips())) kinds.emplace_back("sell", settings.shout_weight_sell);
	if (tick.config.trade.enabled && settings.shout_weight_buy > 0
		&& pick_purchase(tick.config, tick.data, character, tick.traits.build, targets)) kinds.emplace_back("buy", settings.shout_weight_buy);
	const bool at_spot = !tick.spot.empty();
	if (at_spot && tick.config.party.enabled && settings.shout_weight_party > 0 && !tick.session.social().party.in_party())
	{
		kinds.emplace_back("party", settings.shout_weight_party);
	}
	// Help: at a spot with no health potion left, a real need
	if (at_spot && settings.shout_weight_help > 0 && count_for(tick.data, character, item_use::health) == 0)
	{
		kinds.emplace_back("help", settings.shout_weight_help);
	}
	return kinds;
}

void chat_driver::maybe_shout(social_tick& tick)
{
	const chat_settings& settings = tick.config.chat;
	if (!reached(tick.now, m_next_shout_check_ms)) return;
	m_next_shout_check_ms = tick.now + static_cast<bot_time>(settings.shout_check_seconds) * 1000;
	if (tick.fighting || tick.leaving || busy()) return;
	if (m_last_shout_ms && !reached(tick.now, *m_last_shout_ms + static_cast<bot_time>(settings.shout_spacing_minutes) * 60000)) return;
	const bot_character& character = tick.session.character();
	if (character.level < shout_min_level || character.sp < shout_sp_cost) return;   // a failed gate would go out as local chat
	if (!tick.chance(settings.shout_chance * tick.traits.chattiness)) return;
	const auto kinds = shout_kinds(tick);
	int total = 0;
	for (const auto& kind : kinds) total += kind.second;
	if (total <= 0) return;
	int roll = random_between(tick.random, 1, total);
	std::string_view kind = kinds.front().first;
	for (const auto& [name, weight] : kinds)
	{
		roll -= weight;
		if (roll <= 0)
		{
			kind = name;
			break;
		}
	}

	chat_fill values = base_fill(tick, {});
	const supply_targets targets = bot_social::targets_of(tick);
	if (kind == "sell" || kind == "buy")
	{
		std::optional<trade_ad> ad = kind == "sell" ? pick_sale(tick.config, tick.data, character, tick.traits.build, targets, tick.session.refused_equips())
			: pick_purchase(tick.config, tick.data, character, tick.traits.build, targets);
		if (!ad) return;
		// As a player looks at who is on before shouting for a trade partner (HH-0678), with an ad to shout: an old list is asked for, the
		// shout waits a moment for it, and a fresh list that shows too few others on keeps the shout back
		const online_settings& online = tick.config.online;
		if (tick.social.online().look_before(tick, online_reason::trade))
		{
			m_next_shout_check_ms = tick.now + static_cast<bot_time>(online.settle_seconds) * 1000;
			return;
		}
		const online_view& list = tick.session.social().online;
		if (online.enabled && online.use_list && list.fresh(tick.now, static_cast<bot_time>(online.fresh_seconds) * 1000)
			&& list.others(tick.session.character_name()) < online.trade_min_others)
		{
			return;
		}
		// A slip (HH-0688) prices it a little off; never a sale below what a shop pays, never a purchase above what a shop asks
		if (tick.mind.slips(tick.random))
		{
			const double share = std::uniform_real_distribution<double>(-tick.config.trade.value_slip_share, tick.config.trade.value_slip_share)(tick.random);
			const std::int64_t was = ad->price;
			ad->price = std::max<std::int64_t>(1, static_cast<std::int64_t>(static_cast<double>(ad->price) * (1.0 + share)));
			if (ad->sell && ad->slot >= 0)
			{
				const auto floor = static_cast<std::int64_t>(give_floor(tick.data, character.bag[static_cast<std::size_t>(ad->slot)], ad->count));
				ad->price = std::max(ad->price, floor);
			}
			else if (const item_info* info = tick.data.item(ad->item_id); info && tick.data.sold_in_shop(ad->item_id))
			{
				ad->price = std::min<std::int64_t>(ad->price, buy_price(info->sell_price, character.stats.chr));
			}
			if (ad->price != was) tick.mind.note(tick.account(), "chat", std::format("priced its {} shout at {} instead of {}", kind, ad->price, was));
		}
		ad->until_ms = tick.now + static_cast<bot_time>(settings.ad_memory_minutes) * 60000;
		tick.social.advertise(*ad);
		fill_ad(values, tick.data, *ad);
	}
	const std::string group = std::format("shout.{}", kind);
	if (!say(tick, group, std::move(values), {}, 0)) return;
	if (m_queue.back().text.size() >= max_chat_bytes)
	{
		m_queue.pop_back();   // no room for the shout's '!': a whole line or none
		return;
	}
	m_queue.back().kind = chat_kind::shout;
	m_queue.back().due_ms = tick.now;   // a shout is typed on the spot, no reply delay
	m_last_shout_ms = tick.now;
	hb::logger::log<hb::log_channel::brain>("{}: chat: shouts ({})", tick.account(), kind);
}

void chat_driver::maybe_idle_line(social_tick& tick)
{
	const chat_settings& settings = tick.config.chat;
	if (!reached(tick.now, m_next_local_check_ms)) return;
	m_next_local_check_ms = tick.now + static_cast<bot_time>(settings.local_check_seconds) * 1000;
	if (tick.fighting || tick.leaving || busy()) return;
	if (m_last_local_ms && !reached(tick.now, *m_last_local_ms + static_cast<bot_time>(settings.local_spacing_minutes) * 60000)) return;
	if (tick.session.navigation().view().players().empty()) return;   // nobody to hear it
	if (!tick.chance(settings.local_chance * tick.traits.chattiness)) return;
	if (!say(tick, "local", base_fill(tick, {}), {})) return;
	m_last_local_ms = tick.now;
}

void chat_driver::send_due(social_tick& tick)
{
	bot_session& session = tick.session;
	social_inbox& inbox = session.social();
	if (m_whisper_until_ms != 0)
	{
		// A /to is out: the line goes once the server switched whisper mode on to that player, never as local chat
		const auto mode = std::exchange(inbox.whisper_mode, std::nullopt);
		if (mode && same_name(*mode, m_whisper_to) && !m_queue.empty())
		{
			session.send_chat(m_queue.front().text);
			session.send_chat("/to");
			++m_sent;
			m_queue.pop_front();
			m_whisper_until_ms = 0;
			return;
		}
		if (!reached(tick.now, m_whisper_until_ms)) return;
		hb::logger::log<hb::log_channel::brain>("{}: chat: no whisper mode for {}; the reply is dropped", tick.account(), m_whisper_to);
		session.send_chat("/to");
		if (!m_queue.empty()) m_queue.pop_front();
		m_whisper_until_ms = 0;
		return;
	}
	if (m_queue.empty() || !reached(tick.now, m_queue.front().due_ms) || tick.fighting) return;
	outgoing_line& line = m_queue.front();
	switch (line.kind)
	{
	case chat_kind::whisper:
		if (!is_valid_whisper_name(line.to))
		{
			m_queue.pop_front();
			return;
		}
		inbox.whisper_mode.reset();
		session.send_chat("/to " + line.to);
		m_whisper_to = line.to;
		m_whisper_until_ms = tick.now + tick.config.chat.whisper_answer_ms;
		return;
	case chat_kind::shout:
	{
		const bot_character& character = session.character();
		if (character.level >= shout_min_level && character.sp >= shout_sp_cost)
		{
			session.send_chat("!" + line.text);
			++m_sent;
		}
		m_queue.pop_front();
		return;
	}
	default:
		session.send_chat(line.text);
		++m_sent;
		m_queue.pop_front();
		return;
	}
}

} // namespace hb::bot_host
