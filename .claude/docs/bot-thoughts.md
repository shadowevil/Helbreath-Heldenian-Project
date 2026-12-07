# Bot thought stream (HH-0698)

Every bot's reasoning, choices and questions, kept in memory by the bot host and served on loopback, for fine-tuning bot behaviour from a live run. Read before reading a live run's bot behaviour or adding a bot reasoning line.

## Reading it

`python .claude/tools/thoughts.py` (stdlib, ASCII output). The port comes from `game/server/bots/bots.json` `thoughts.port` (default 9911), or `--port`.

- `--bot bot-000008,Arwen` - accounts or character names (case-insensitive).
- `--kind escape,question` - plan, choice, target, spot, fight, pvp, mistake, escape, hazard, errand, social, question.
- `--last 120` - the last 120 seconds. `--limit N` - at most N lines (default `default_lines`).
- `--since N` - only thoughts after cursor N, oldest first; every reply ends `cursor: N`, so polling with it never repeats a line.
- `--questions` - questions across bots. `--bots` - each online bot, its thought count and latest thought, plus the offline count.
- `--save [--bot ...]` - writes `game/server/bots/logs/thoughts-<UTC time>.log` and prints its path.

Line: `[HH:MM:SS.mmmZ +S.Ss] #seq account (Name) kind: text` (UTC wall clock, host ms clock).

## What feeds it

One call, `think(kind, account, text)` in `sources/bot_host/bot_thoughts.h`, stores the thought and (when `to_log`) writes the old log line. `keep_thought` is memory only (choices, flight legs). `think_choice` lists the options with scores, the pick and the runner-up; when the runner-up is within `close_share` it also asks. `ask(account, topic, ...)` is throttled per bot and topic by `question_repeat_seconds`. `report_candidate` always logs and also asks.

Questions are asked for: close choices (spot, pvp target), `refusals_to_ask` server refusals, an escape from a foe it could take in `beatable_rounds` hits, an escape that died or gave up short of its HP, running from a pvp fight with odds of 1 or more, `max_task_failures`, an unknown NPC or item, and every report candidate.

## Settings (`bots.json` `thoughts`)

`enabled` true, `to_log` true, `buffer_size` 500 per bot, `port` 9911, `close_share` 0.05, `question_repeat_seconds` 300, `beatable_rounds` 8, `refusals_to_ask` 2, `max_connections` 4, `default_lines` 100, `max_reply_lines` 1000, `max_reply_kb` 256, `request_timeout_ms` 3000, `save_cooldown_seconds` 30. `buffer_size` is 20..5000; `question_repeat_seconds` at least 10.

## Endpoint limits

127.0.0.1 only (non-loopback peers are closed), GET only, browser requests refused (403 on `Origin`, `Referer`, `Sec-Fetch-*` or a Host other than 127.0.0.1/localhost), one `/save` per `save_cooldown_seconds` (429), 4 KB request cap, `request_timeout_ms` per connection, `max_connections` at once (more get 503), replies capped by `max_reply_lines` and `max_reply_kb`. A busy port logs a warning and the bots run on unserved. Nothing touches disk except `/save`.
