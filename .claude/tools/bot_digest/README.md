# bot_digest

Reads the bot host's live feeds, dedupes them into patterns, and prints a short digest, so an agent reads a
~75-line summary every 10 minutes instead of the raw feeds. Stdlib Python, ASCII output, read-only against the host.

```
python .claude/tools/bot_digest/digest.py collect                 # one incremental pass
python .claude/tools/bot_digest/digest.py collect --watch 60      # loop every 60 s (prints its PID; stop by PID)
python .claude/tools/bot_digest/digest.py report [--since-last]    # writes digest_<time>.md, prints the compact digest
python .claude/tools/bot_digest/digest.py report --minutes 30      # window length when not --since-last (default 10)
python .claude/tools/bot_digest/digest.py ack <id> [--ticket HH-NNNN]   # known pattern: leaves NEW/RISING
python .claude/tools/bot_digest/digest.py ack --list | ack <id> --remove
```

## Inputs

- Thought server (`HB_THOUGHT_URL`, default `http://127.0.0.1:9921`): `/thoughts?since=<cursor>&limit=1000` pages
  forward until caught up (the cursor is saved; a host restart that resets the sequence is detected and the cursor
  restarts), `/bots` for the online count. Questions are thoughts of kind `question`, so `/thoughts` already carries
  them; `/questions` is not polled separately (it would count each twice).
- Logs by byte offset: `game/bot_server/bots/logs/bot_brain.log`, `bot_sessions.log`, `bot_network.log` (every line);
  `bot_host.log` (only channels the first three do not carry, since it repeats them); newest `population_*.csv` (last
  row). The host's stdout copy `bothost.log` repeats `bot_host.log` whole and is not read. DEBUG lines are counted and
  skipped. A file that shrinks or whose first 256 bytes change restarts from its top; first sight reads the last 2 MB;
  more than 24 MB behind skips ahead and records a gap. Offsets of files that no longer exist are pruned.
- `game/bot_server/bots/reports/*.json` (top level only; `.writing/` is skipped): each file is one JSON object
  (`kind`, `fact`, `count`, `bot_count`, `bots`, `topic`, ...) rewritten in place by the host, never an appended log.
  Keyed by file name; a file that does not parse is retried next pass. A new file is a NEW report (kind, topic, fact,
  count, bots); a rising `count` is a delta in the window. The digest's BOT REPORTS section groups by kind with window
  delta and total. Test options: `--out-dir <dir>` and `--reports-dir <dir>` (before the command).
- A thought and its log copy (same bot, same text, different source, within 45 s) count once, with a pending count so
  3 thoughts and 3 log copies count 3.
- Failures: each stage (thoughts, bots, each log, reports, population) has its own try/except; an error is recorded in
  the digest notes and the state is still saved. A state file that exists but cannot be read stops the pass (collector)
  or the command (report, ack) instead of starting fresh. Thought sequence gaps (ring overrun) and cursor resets are
  counted and shown as notes.

## Patterns

Key = text with timestamps, bot ids, numbers, monster ids, map names, `snake_case` item/spell names and character
names replaced by `N`, `<mob>`, `<map>`, `<w>`, `<who>` (the names are kept per pattern as a separate dimension), cut at 110
characters. Id = first 7 hex of sha1(key), stable across runs. Per pattern: total, per-minute buckets (3 h), first and
last seen, distinct-bot bitmask, newest 3 verbatim examples, top names, sources, worst log level. Severity hints:
ERROR, WARN, REPORT, DEATH, REFUSE, FAIL, QUESTION, ESCAPE, LEFT, IDLE. Counters (deaths by killer, escapes with or
without potions, rests and seconds, refusals by reason, items left, pickups, sells, repairs, mana waits, recall
refusals, kills, walk failures) are bucketed the same way, so the report shows window against previous window.

## State (all under `.claude/metrics/bot_digest/`, gitignored)

- `state.json` - collector-owned: cursor, file offsets, patterns, counters, dedupe memory. Bounded: 3000 patterns,
  2 examples of 160 characters each, patterns unseen for 24 h dropped unless total >= 5, buckets pruned past 3 h.
- `acks.json` (ack-owned: id, ticket, key) and `last_report.json` (report-owned) - separate files, so `report`
  and `ack` never overwrite each other or the watcher. Writes go through a per-process temp file and `os.replace`.
- `digest_<time>.md` - the full digest of each report (newest 100 kept).
- `collect.lock`, `watch.pid` - one collector at a time; the lock goes stale after 4 intervals (min 3 min).

## Notes

- NEW is judged by when the collector first saw a pattern (not the log line's time), so a backfill does not look old.
  The printed digest is about 50 lines of at most 140 characters.
- The first report has no previous report: every pattern is "new" (baseline). `report` sets the marker; later
  `report --since-last` shows only patterns first seen after it.
- Window history is 3 h, so windows are capped at 90 minutes.
- Nothing here starts, stops or writes to the bot host, the server or `game/`.
