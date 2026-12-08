// bot_chat.h: bot chat (HH-0670, d-172, d-159): bot-chat.json's templates, filling them from the bot's real state, reading what is said
// to it (the chat relay, intents, its own name) and the limits that keep it sparse. The pure parts are checked by --brain-check.

#pragma once

#include "bot_clock.h"
#include "bot_config.h"
#include "bot_intelligence.h"
#include <array>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <filesystem>
#include <map>
#include <optional>
#include <random>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace hb::bot_host
{

struct social_tick;

/// <summary>The longest line a bot sends: the server takes 91 bytes with the NUL (chat_handler.cpp).</summary>
inline constexpr std::size_t max_chat_bytes = 90;
/// <summary>The server's shout gate (chat_handler.cpp): above level 10 and 5 SP, else the line silently goes local.</summary>
inline constexpr int shout_min_level = 11;
inline constexpr int shout_sp_cost = 5;

/// <summary>The chat relay's chat_type (packet_chat.h).</summary>
namespace chat_kind
{
	enum : std::uint8_t
	{
		local = 0,
		shout = 2,
		faction = 3,
		party = 4,
		gm = 10,
		whisper = 20,
	};
}

/// <summary>One line the server relayed: the sender's object id and name, its chat type, whether the sender wore the GM tag, and text.</summary>
/// <tags>chat, relay, game master</tags>
struct chat_line
{
	std::uint16_t sender_id = 0;
	std::string sender;
	std::uint8_t kind = chat_kind::local;
	bool gm = false;   // chat_relay_flag::gm_tag (protocol 21): a GM in GM mode spoke; the text starts after the flags byte, so no line shifts
	std::string text;
};

/// <summary>A CommandChatMsg relay (PacketChatRelayHeader, 19 bytes with the protocol 21 flags byte, then the text up to its NUL or the
/// message's end); nullopt when it is short.</summary>
std::optional<chat_line> parse_chat_relay(const char* data, std::size_t size);

/// <summary>What a line said to a bot asks for.</summary>
enum class chat_intent : std::uint8_t
{
	greeting,
	price,
	party,
	trade,
	unknown,
	count,
};

std::string_view intent_name(chat_intent intent);

/// <summary>bot-chat.json: the template groups ("shout.sell", "reply.greeting", ...) and each intent's key words.</summary>
/// <tags>chat, bot-chat.json, templates</tags>
/// <remarks>Data, never executed: a filled line is cleaned (sanitize_chat) and the bot adds a shout's prefix itself. Placeholders:
/// {item} {price} {count} {spot} {map} {level} {me} {name}; a template naming another is skipped at load with a warning.</remarks>
struct chat_book
{
	std::map<std::string, std::vector<std::string>, std::less<>> groups;
	std::array<std::vector<std::string>, static_cast<std::size_t>(chat_intent::count)> keywords;

	/// <summary>A group's templates; empty when it has none.</summary>
	const std::vector<std::string>& group(std::string_view name) const;
};

/// <summary>The templates bot-chat.json is written with: plain English, short, as players type.</summary>
chat_book default_chat_book();

/// <summary>Reads bot-chat.json from the config folder, writing default_chat_book first when it does not exist (as bot-names.json).</summary>
/// <remarks>An existing file is never rewritten. A group it lacks keeps the defaults; a bad template is skipped with a warning; nullopt
/// when the file cannot be read or does not parse.</remarks>
std::optional<chat_book> load_or_create_chat_book(const std::filesystem::path& config_dir);

/// <summary>A template's placeholder values, by name without braces.</summary>
using chat_fill = std::map<std::string, std::string, std::less<>>;

/// <summary>Whether every placeholder of a template is a known one.</summary>
bool template_valid(std::string_view text);

/// <summary>The template with its placeholders filled and the result cleaned (sanitize_chat); nullopt when a placeholder is unknown or
/// has no value, or the line comes out empty or longer than max_chat_bytes.</summary>
std::optional<std::string> fill_template(std::string_view text, const chat_fill& values);

/// <summary>A line safe to send as local chat: printable ASCII only, no leading slash-command or chat-prefix character (/ ! ~ $ @ ^ #),
/// no surrounding spaces, cut to max_chat_bytes.</summary>
std::string sanitize_chat(std::string_view text);

/// <summary>ASCII lowercase: key words, and names as the server compares them (ignoring case).</summary>
std::string ascii_lower(std::string_view text);

/// <summary>Whether two character names are the same one (the server ignores case).</summary>
bool same_name(std::string_view a, std::string_view b);

/// <summary>Whether a name may follow /to: 1 to 10 ASCII letters and digits (a character name), so nothing else rides on the command.</summary>
bool is_valid_whisper_name(std::string_view name);

/// <summary>Whether the text names the bot: its name as a whole word, any case.</summary>
bool names_me(std::string_view text, std::string_view name);

/// <summary>Each intent's score for a line: the key words found in it (whole words or phrases, any case), -1 for an intent with none;
/// unknown scores 0 always.</summary>
std::array<double, static_cast<std::size_t>(chat_intent::count)> intent_scores(const chat_book& book, std::string_view text);

/// <summary>The intent of the best score (unknown when none matched). A slip (HH-0688, one roll per line read) takes the runner-up
/// instead (a misread line); slipped tells whether that changed the intent.</summary>
chat_intent read_intent(const chat_book& book, std::string_view text, const wits& mind, std::mt19937& random, bool& slipped);

/// <summary>Whether a line the bot does not answer in words is still acted on: a whispered party invite (the accept roll decides).</summary>
/// <tags>chat, party</tags>
inline bool acts_unanswered(std::uint8_t kind, chat_intent intent)
{
	return kind == chat_kind::whisper && intent == chat_intent::party;
}

/// <summary>The replies a bot made lately: per sender and in all, so it answers sparsely and a chain of replies between two bots ends
/// at the first line inside a sender's cooldown.</summary>
/// <tags>chat, rate limit</tags>
class reply_limiter
{
public:
	/// <summary>Whether a reply to sender may go out now: none to it within sender_cooldown_seconds, fewer than sender_max_replies to it
	/// and max_replies in all within reply_window_minutes.</summary>
	bool allow(const chat_settings& settings, std::string_view sender, bot_time now);
	void note(std::string_view sender, bot_time now);

private:
	std::deque<std::pair<std::string, bot_time>> m_replies;   // lowercase sender, when
};

/// <summary>One line waiting to go out: when, what, how (local, shout or a whisper to a name).</summary>
struct outgoing_line
{
	bot_time due_ms = 0;
	std::string text;
	std::uint8_t kind = chat_kind::local;
	std::string to;   // whisper only
};

/// <summary>A bot's chat for one session (HH-0670): the lines said to it, its replies, shouts and idle lines, and the whisper handshake
/// (/to name, the server's WhisperModeOn, the line, /to).</summary>
/// <tags>chat, shout, whisper, bot</tags>
/// <remarks>Never a shout while whisper mode is on or below the server's gate. A whisper whose WhisperModeOn does not come within
/// whisper_answer_ms (the player left) is dropped, never sent as local. A player's line is logged at debug only: its length and intent.</remarks>
class chat_driver
{
public:
	void reset();
	/// <summary>Every tick in the game: reads the inbox, then shouts, idle lines and the queue.</summary>
	void update(social_tick& tick);
	/// <summary>Queues a line from a group after a human delay (typing time included); to names a whisper's target, empty for local.
	/// False when the group has no template that fills.</summary>
	bool say(social_tick& tick, std::string_view group, chat_fill values, std::string_view to, bot_time extra_delay_ms = 0);
	/// <summary>Queues a party.invite whisper to name (its own name, level and map filled in): when it is due to go, or none when no
	/// template fills.</summary>
	std::optional<bot_time> invite(social_tick& tick, std::string_view name);
	/// <summary>Drops whispers to name still waiting in the queue (an invite given up must not go out late).</summary>
	void drop_whispers_to(std::string_view name);
	/// <summary>Whether a line is waiting or a whisper is open.</summary>
	bool busy() const { return !m_queue.empty() || m_whisper_until_ms != 0; }
	int lines_sent() const { return m_sent; }

private:
	void read_inbox(social_tick& tick);
	void answer(social_tick& tick, const chat_line& line);
	/// <summary>A price or trade question: its advertised sale (advertising one if it has none) filled in; the reply group.</summary>
	std::string_view answer_trade(social_tick& tick, chat_intent intent, chat_fill& values);
	/// <summary>A party question: yes (it holds and asks to join the speaker) by sociability, or at once from a player it invited; the
	/// yes group only when the ask went out. Empty (no reply) when both invited each other and the other asks (asks_first).</summary>
	std::string_view answer_party(social_tick& tick, std::string_view sender);
	void maybe_shout(social_tick& tick);
	void maybe_idle_line(social_tick& tick);
	void send_due(social_tick& tick);
	/// <summary>The shout kinds the bot's state backs now, with their weights.</summary>
	std::vector<std::pair<std::string_view, int>> shout_kinds(social_tick& tick) const;

	std::deque<outgoing_line> m_queue;
	reply_limiter m_limiter;
	bot_time m_next_shout_check_ms = 0;
	bot_time m_next_local_check_ms = 0;
	std::optional<bot_time> m_last_shout_ms;
	std::optional<bot_time> m_last_local_ms;
	bot_time m_whisper_until_ms = 0;   // a /to is out, waiting for WhisperModeOn; 0 when none
	std::string m_whisper_to;
	int m_sent = 0;
};

} // namespace hb::bot_host
