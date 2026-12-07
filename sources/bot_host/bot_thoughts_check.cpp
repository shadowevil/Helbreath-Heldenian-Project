// bot_thoughts_check.cpp: HH-0698's offline checks (the ring, the query filter and cursor, question throttling, choices, the routes and
// the bots.json keys), run by --brain-check with no socket. Notes: bot_brain_check.h.

#include "asio_socket.h"
#include "bot_brain_check.h"
#include "bot_thought_server.h"
#include "bot_thoughts.h"
#include <array>
#include <cstdint>
#include <filesystem>
#include <format>
#include <fstream>
#include <iterator>
#include <string>
#include <string_view>
#include <system_error>

namespace hb::bot_host
{

/// <summary>How many lines of text contain needle.</summary>
static int lines_with(std::string_view text, std::string_view needle)
{
	int found = 0;
	std::size_t start = 0;
	while (start < text.size())
	{
		const std::size_t end = text.find('\n', start);
		const std::string_view line = text.substr(start, end == std::string_view::npos ? std::string_view::npos : end - start);
		if (line.find(needle) != std::string_view::npos) ++found;
		if (end == std::string_view::npos) break;
		start = end + 1;
	}
	return found;
}

/// <summary>The number on a reply's "cursor: N" line; 0 when it has none.</summary>
static std::uint64_t cursor_of(std::string_view text)
{
	const std::size_t at = text.rfind("cursor: ");
	return at == std::string_view::npos ? 0 : std::stoull(std::string(text.substr(at + 8)));
}

static void check_thought_ring(check_list& checks)
{
	thought_ring ring(3);
	for (std::uint64_t seq = 1; seq <= 5; ++seq) ring.push(seq, 0, 0, thought_kind::plan, seq == 5 ? "line\nbreak \xC3\xA9" : "x");
	std::string order;
	ring.for_each([&order](const thought& entry) { order += std::to_string(entry.seq); });
	const thought* latest = ring.latest();
	checks.expect(ring.size() == 3 && order == "345" && latest && latest->seq == 5 && latest->text == "line?break ??", "thoughts: a ring of 3 "
		"keeps the newest 3, oldest first, and a control or non-ASCII byte becomes '?'", std::format("order {}, latest '{}'", order,
		latest ? latest->text : ""));

	// A cursor skips the older part of a wrapped ring: after 3 of 3,4,5 is 4,5; after 0 all; past the head nothing
	std::string after_three;
	std::string after_zero;
	std::string after_head;
	ring.for_each_after(3, [&after_three](const thought& entry) { after_three += std::to_string(entry.seq); });
	ring.for_each_after(0, [&after_zero](const thought& entry) { after_zero += std::to_string(entry.seq); });
	ring.for_each_after(9, [&after_head](const thought& entry) { after_head += std::to_string(entry.seq); });
	thought_ring wide(50);
	for (std::uint64_t seq = 10; seq < 130; seq += 2) wide.push(seq, 0, 0, thought_kind::plan, "x");
	std::string wide_after;
	wide.for_each_after(121, [&wide_after](const thought& entry) { wide_after += std::format("{} ", entry.seq); });
	checks.expect(after_three == "45" && after_zero == "345" && after_head.empty() && wide_after == "122 124 126 128 ", "thoughts: a poll with a "
		"cursor reads a ring from the first thought after it (a binary search over a wrapped ring), none past the head",
		std::format("'{}' '{}' '{}' '{}'", after_three, after_zero, after_head, wide_after));
}

static void check_thought_queries(check_list& checks)
{
	thought_settings settings;
	settings.buffer_size = 50;
	settings.default_lines = 100;
	thought_stream stream;
	stream.configure(settings);
	stream.set_online("bot-000001", true);
	stream.set_character("bot-000001", "Arwen");
	stream.set_online("bot-000002", true);
	stream.add("bot-000001", thought_kind::plan, "hunt 0.80", 1000, 0);
	stream.add("bot-000002", thought_kind::escape, "flees", 2000, 0);
	stream.add("bot-000001", thought_kind::escape, "flees too", 3000, 0);
	stream.add("bot-000001", thought_kind::hazard, "keeps out", 4000, 0);
	stream.add("bot-000002", thought_kind::question, "is this known?", 5000, 0);
	const auto ask = [&stream](std::string_view target) { return stream.handle(target, 10000, {}); };

	const thought_reply mine = ask("/thoughts?bot=ARWEN&kind=escape,hazard");
	checks.expect(mine.status == 200 && lines_with(mine.body, "bot-000001 (Arwen)") == 2 && lines_with(mine.body, "bot-000002") == 0
		&& cursor_of(mine.body) == 5, "thoughts: a query by character name (any case) and kinds returns that bot's escape and hazard lines, cursor "
		"at the head", mine.body);
	const thought_reply newer = ask("/thoughts?since=3");
	checks.expect(lines_with(newer.body, "] #4 ") == 1 && lines_with(newer.body, "] #5 ") == 1 && lines_with(newer.body, "] #3 ") == 0
		&& cursor_of(newer.body) == 5, "thoughts: since=3 returns only the thoughts after the cursor", newer.body);
	const thought_reply tail = ask("/thoughts?limit=2");
	checks.expect(lines_with(tail.body, "] #4 ") == 1 && lines_with(tail.body, "] #5 ") == 1 && cursor_of(tail.body) == 5
		&& lines_with(tail.body, "3 more matching") == 1, "thoughts: limit=2 with no cursor returns the newest two and says how many were left out",
		tail.body);
	const thought_reply page = ask("/thoughts?since=0&limit=2");
	const thought_reply next = ask(std::format("/thoughts?since={}&limit=2", cursor_of(page.body)));
	checks.expect(lines_with(page.body, "] #1 ") == 1 && lines_with(page.body, "] #2 ") == 1 && cursor_of(page.body) == 2
		&& lines_with(next.body, "] #3 ") == 1 && lines_with(next.body, "] #4 ") == 1 && cursor_of(next.body) == 4, "thoughts: a cut-short poll "
		"returns the oldest after the cursor and a cursor at its last line, so the next poll skips nothing", page.body + next.body);
	const thought_reply recent = ask("/thoughts?last=7");
	checks.expect(lines_with(recent.body, "] #") == 3, "thoughts: last=7 at 10 s returns the thoughts of the last 7 s", recent.body);
	const thought_reply questions = ask("/questions?kind=plan");
	checks.expect(lines_with(questions.body, "] #") == 1 && lines_with(questions.body, "question: is this known?") == 1, "thoughts: /questions "
		"returns only questions, whatever kind= says", questions.body);
	const thought_reply bad_kind = ask("/thoughts?kind=plans");
	const thought_reply bad_key = ask("/thoughts?kinds=plan");
	const thought_reply bad_limit = ask("/thoughts?limit=0");
	const thought_reply unknown = ask("/nothing");
	checks.expect(bad_kind.status == 400 && bad_kind.body.find("question") != std::string::npos && bad_key.status == 400 && bad_limit.status == 400
		&& unknown.status == 404, "thoughts: an unknown kind (answered with the kinds), an unknown key, limit=0 and an unknown path are refused",
		bad_kind.body + bad_key.body + bad_limit.body);

	stream.set_online("bot-000002", false);
	const thought_reply bots = ask("/bots");
	checks.expect(lines_with(bots.body, "bot-000001 (Arwen): 3 thoughts") == 1 && lines_with(bots.body, "bot-000002:") == 0
		&& lines_with(bots.body, "1 online, 1 offline kept") == 1, "thoughts: /bots lists the online bots with their latest thought; an offline "
		"bot's ring is kept", bots.body);
	std::string saved;
	const thought_reply save = stream.handle("/save?bot=bot-000002", 10000, [&saved](std::string_view text)
	{
		saved = text;
		return std::string("thoughts-test.log");
	});
	// save_cooldown_seconds (30 by default): a second save inside it is a 429 and writes nothing
	bool wrote_too_soon = false;
	const thought_reply too_soon = stream.handle("/save", 39999, [&wrote_too_soon](std::string_view)
	{
		wrote_too_soon = true;
		return std::string("x");
	});
	const thought_reply failed = stream.handle("/save", 40000, [](std::string_view) { return std::string(); });
	checks.expect(save.status == 200 && save.body == "saved 2 thoughts to thoughts-test.log\n" && lines_with(saved, "bot-000002") == 2
		&& too_soon.status == 429 && !wrote_too_soon && failed.status == 500, "thoughts: /save writes the matching buffers (an offline bot's too) "
		"and names the file; another inside save_cooldown_seconds is a 429 that writes nothing; a failed write is a 500", save.body + too_soon.body);

	// A browser's request, or one for another Host (DNS rebinding), is refused before any route
	const auto allowed = [](std::string_view head)
	{
		std::string why;
		return thought_request_allowed(head, why);
	};
	const bool tool_ok = allowed("GET /thoughts HTTP/1.1\r\nHost: 127.0.0.1:9911\r\nUser-Agent: Python-urllib/3.13\r\n\r\n")
		&& allowed("GET /save HTTP/1.1\r\nHost: LocalHost\r\n\r\n") && allowed("GET /save HTTP/1.1\r\n\r\n");
	const bool browser_refused = !allowed("GET /save HTTP/1.1\r\nHost: 127.0.0.1:9911\r\nOrigin: http://example.com\r\n\r\n")
		&& !allowed("GET /save HTTP/1.1\r\nHost: 127.0.0.1:9911\r\nreferer: http://example.com/\r\n\r\n")
		&& !allowed("GET /save HTTP/1.1\r\nHost: 127.0.0.1:9911\r\nSec-Fetch-Mode: no-cors\r\n\r\n")
		&& !allowed("GET /thoughts HTTP/1.1\r\nHost: evil.example:9911\r\n\r\n") && !allowed("GET /thoughts HTTP/1.1\r\nHost: 127.0.0.1.evil\r\n\r\n")
		&& !allowed("GET /thoughts HTTP/1.1\r\nHost: 127.0.0.1:99x\r\n\r\n");
	checks.expect(tool_ok && browser_refused, "thoughts: a tool's request (Host 127.0.0.1 or localhost, a port allowed, or none) passes; Origin, "
		"Referer, Sec-Fetch-* or another Host is refused");

	// %XX needs two hex digits: "%-1" and "%4" stay as written
	std::string parse_error;
	const auto odd_escape = parse_thought_query("bot=%-1x,%4,%41rwen", parse_error);
	checks.expect(odd_escape && odd_escape->bots == std::vector<std::string>{"%-1x", "%4", "Arwen"}, "thoughts: a %-escape decodes only with "
		"two hex digits; '%-1' and a lone '%4' are kept as written");

	// Bounded replies: the lines past limit, and those past max_reply_kb
	thought_settings tight = settings;
	tight.max_reply_kb = 16;
	thought_stream big;
	big.configure(tight);
	const std::string long_text(1000, 'a');
	for (int i = 0; i < 40; ++i) big.add("bot-000003", thought_kind::plan, long_text, i, 0);
	const thought_reply capped = big.handle("/thoughts?limit=40", 100, {});
	checks.expect(capped.body.size() < 17 * 1024 && lines_with(capped.body, "more matching not shown") == 1 && cursor_of(capped.body) == 40,
		"thoughts: a reply stops at max_reply_kb and says so", std::format("{} bytes", capped.body.size()));
}

static void check_thought_questions(check_list& checks)
{
	thought_settings settings;
	settings.question_repeat_seconds = 300;
	thought_stream stream;
	stream.configure(settings);
	const bool first = stream.may_ask("bot-000001", "close:spot", 1000);
	const bool again = stream.may_ask("bot-000001", "close:spot", 200000);
	const bool other_topic = stream.may_ask("bot-000001", "refused:stat", 200000);
	const bool other_bot = stream.may_ask("bot-000002", "close:spot", 200000);
	const bool later = stream.may_ask("bot-000001", "close:spot", 301000);
	checks.expect(first && !again && other_topic && other_bot && later, "thoughts: one question per bot and topic per question_repeat_seconds; "
		"another topic or bot asks at once");

	// The global stream, as the bots feed it: a close choice asks, a clear one does not
	thought_stream& global = thoughts();
	const thought_settings before = global.settings();
	global.configure(settings);
	global.clear();
	const std::array<double, 4> close_scores{68400.0, 66100.0, -1.0, 12000.0};
	const auto label = [](std::size_t i) { return std::array<std::string, 4>{"elvfarm 124,201", "arefarm 79,203", "closed", "huntzone1"}[i]; };
	think_choice("bot-000009", "spot", close_scores, 0, label, "", "is the farther one worth the walk");
	const std::array<double, 2> clear_scores{0.9, 0.4};
	think_choice("bot-000010", "target", clear_scores, 0, [](std::size_t i) { return i == 0 ? std::string("slime") : std::string("rat"); }, "", "");
	const thought_reply all = global.handle("/thoughts", now_ms(), {});
	global.clear();
	global.configure(before);
	checks.expect(lines_with(all.body, "choice: spot: picks elvfarm 124,201 (68400) over arefarm 79,203 (66100, runner-up), huntzone1 (12000); "
		"3 options weighed") == 1
		&& lines_with(all.body, "question: Two spot options within 3.4%: elvfarm 124,201 (68400) vs arefarm 79,203 (66100) - is the farther one "
			"worth the walk?") == 1
		&& lines_with(all.body, "choice: target: picks slime (0.90) over rat (0.40, runner-up)") == 1 && lines_with(all.body, "question") == 1,
		"thoughts: a choice names the pick, the runner-up and the rest with their scores (closed options left out); a runner-up within "
		"close_share asks a question, a clear pick does not", all.body);
}

/// <summary>One raw request to 127.0.0.1:port and the whole reply, read until the endpoint closes; an error text when it cannot connect.</summary>
static std::string fetch(int port, std::string_view request)
{
	asio::io_context io;
	asio::ip::tcp::socket socket(io);
	asio::error_code ec;
	socket.connect({asio::ip::address_v4::loopback(), static_cast<unsigned short>(port)}, ec);
	if (ec) return std::format("connect failed: {}", ec.message());
	asio::write(socket, asio::buffer(request.data(), request.size()), ec);
	std::string reply;
	std::array<char, 1024> chunk{};
	while (!ec)
	{
		const std::size_t got = socket.read_some(asio::buffer(chunk), ec);
		reply.append(chunk.data(), got);
	}
	return reply;
}

static void check_thought_endpoint(check_list& checks, const std::filesystem::path& config_dir)
{
	// The socket path on a port the system picks (no bots.json port is touched), served for the few requests below only
	thought_settings settings;
	settings.port = 0;
	thought_stream stream;
	stream.configure(settings);
	stream.add("bot-000001", thought_kind::escape, "flees", now_ms(), unix_ms_now());
	const std::filesystem::path save_dir = config_dir / "brain-check-thoughts-save";
	thought_server server(stream, save_dir);
	const bool started = server.start();
	const int port = server.port();
	const std::string ok = fetch(port, "GET /thoughts?bot=bot-000001&kind=escape HTTP/1.1\r\nHost: 127.0.0.1\r\n\r\n");
	const std::string post = fetch(port, "POST /thoughts HTTP/1.1\r\n\r\n");
	const std::string huge = fetch(port, std::format("GET /thoughts?bot={} HTTP/1.1\r\n\r\n", std::string(5000, 'a')));
	const std::string browser = fetch(port, "GET /save HTTP/1.1\r\nHost: 127.0.0.1\r\nOrigin: http://example.com\r\n\r\n");
	const std::string save = fetch(port, "GET /save HTTP/1.1\r\nHost: localhost\r\n\r\n");
	const std::string again = fetch(port, "GET /save HTTP/1.1\r\n\r\n");
	server.stop();
	const std::size_t at = save.find("saved 1 thoughts to ");
	const std::string file = at == std::string::npos ? std::string() : save.substr(at + 20, save.find('\n', at) - at - 20);
	std::error_code ec;
	const bool file_ok = !file.empty() && file.find("thoughts-") != std::string::npos && file.ends_with(".log")
		&& std::filesystem::exists(std::filesystem::path(file), ec);
	if (!file.empty()) std::filesystem::remove(std::filesystem::path(file), ec);
	std::filesystem::remove(save_dir, ec);
	checks.expect(started && port > 0 && ok.starts_with("HTTP/1.1 200 OK") && ok.find("escape: flees") != std::string::npos
		&& ok.find("cursor: 1") != std::string::npos && post.starts_with("HTTP/1.1 405") && huge.starts_with("HTTP/1.1 413")
		&& browser.starts_with("HTTP/1.1 403") && again.starts_with("HTTP/1.1 429") && file_ok,
		"thoughts endpoint: on 127.0.0.1 a GET is answered with the lines and the cursor, a POST is refused (405), a request over 4 KB is refused "
		"(413), a browser's is refused (403), /save writes thoughts-<time>.log and names it, a second save at once is a 429",
		std::format("port {}, {} | {} | {} | {} | {} | {}", port, ok.substr(0, ok.find("\r\n")), post.substr(0, post.find("\r\n")),
		huge.substr(0, huge.find("\r\n")), browser.substr(0, browser.find("\r\n")), again.substr(0, again.find("\r\n")), file));
}

void check_thoughts(check_list& checks, const std::filesystem::path& config_dir)
{
	check_thought_ring(checks);
	check_thought_queries(checks);
	check_thought_questions(checks);
	check_thought_endpoint(checks, config_dir);
}

void check_thought_config(check_list& checks, const std::filesystem::path& config_dir)
{
	// d-167 (HH-0698): the thoughts keys are written with their defaults on a first run, read when tuned and range-checked
	const std::filesystem::path dir = config_dir / "brain-check-thoughts";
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
	const auto tuned = load("{\"thoughts\": {\"enabled\": false, \"to_log\": false, \"buffer_size\": 2000, \"port\": 9950, \"close_share\": 0.1, "
		"\"question_repeat_seconds\": 60, \"beatable_rounds\": 5, \"refusals_to_ask\": 3, \"max_connections\": 8, \"default_lines\": 50, "
		"\"max_reply_lines\": 500, \"max_reply_kb\": 64, \"request_timeout_ms\": 1000, \"save_cooldown_seconds\": 120}}");
	const auto low_port = load("{\"thoughts\": {\"port\": 80}}");
	const auto small_buffer = load("{\"thoughts\": {\"buffer_size\": 10}}");
	const auto big_buffer = load("{\"thoughts\": {\"buffer_size\": 6000}}");
	const auto fast_questions = load("{\"thoughts\": {\"question_repeat_seconds\": 5}}");
	const auto no_cooldown = load("{\"thoughts\": {\"save_cooldown_seconds\": 0}}");
	const auto wide_close = load("{\"thoughts\": {\"close_share\": 0.6}}");
	const auto lines_order = load("{\"thoughts\": {\"default_lines\": 600, \"max_reply_lines\": 500}}");
	const thought_settings defaults;
	const bool created_ok = created && created->thoughts.enabled && created->thoughts.to_log && created->thoughts.buffer_size == defaults.buffer_size
		&& created->thoughts.port == defaults.port && created->thoughts.close_share == defaults.close_share
		&& created->thoughts.question_repeat_seconds == defaults.question_repeat_seconds && written.find("\"thoughts\"") != std::string::npos
		&& created->thoughts.save_cooldown_seconds == defaults.save_cooldown_seconds && written.find("\"buffer_size\"") != std::string::npos
		&& written.find("\"request_timeout_ms\"") != std::string::npos && written.find("\"save_cooldown_seconds\"") != std::string::npos;
	const thought_settings* t = tuned ? &tuned->thoughts : nullptr;
	const bool tuned_ok = t && !t->enabled && !t->to_log && t->buffer_size == 2000 && t->port == 9950 && t->close_share == 0.1
		&& t->question_repeat_seconds == 60 && t->beatable_rounds == 5 && t->refusals_to_ask == 3 && t->max_connections == 8 && t->default_lines == 50
		&& t->max_reply_lines == 500 && t->max_reply_kb == 64 && t->request_timeout_ms == 1000 && t->save_cooldown_seconds == 120;
	checks.expect(created_ok && tuned_ok && !low_port && !small_buffer && !big_buffer && !fast_questions && !no_cooldown && !wide_close
		&& !lines_order, "thoughts config: a first run writes the thoughts keys with their defaults (port 9911, 500 a bot, a save per 30 s), tuned "
		"keys are read; a port under 1024, a buffer outside 20..5000, questions more often than 10 s, a save cooldown under 1 s, a close share over "
		"0.5 or default_lines above max_reply_lines fails the load");
	std::filesystem::remove(dir / "bots.json", ec);
	std::filesystem::remove(dir, ec);
}

} // namespace hb::bot_host
