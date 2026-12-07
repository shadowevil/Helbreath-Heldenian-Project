# Bot dashboard

A read-only local web page for the bot population: level, exp/h, kills, deaths, network
responsiveness, server and host performance, and bug/exploit reports. Python stdlib only; no
downloads, no CDN. It never writes to `game/` and never touches a server or the bot host.

    python tools/bot_dashboard/serve.py            # http://127.0.0.1:18560/

Options: `--port 18560`, `--root game/bot_server`, `--host-log <bot host stdout log>` (default
`.claude/scratch/pm/side/bothost.log`), `--server-log` (default `<root>/gamelogs/server.log`),
`--brain-log` (default `<root>/bots/logs/bot_brain.log`). Binds 127.0.0.1 only. Logs are read
incrementally by file offset.

The page loads full history from the JSON API, then stays live over Server-Sent Events
(`/api/stream?run=&hours=`): new log windows, server ticks and population rows arrive about 1 s
after they are written, a KPI snapshot every 3 s, brain/progress/report changes every 6 s, and
the bot thought stream (127.0.0.1:9921) relayed live. The header shows "Live" with the last log
event time, or "Reconnecting" while the connection is down (the browser retries by itself).

API (JSON): `/api/runs`, `/api/population?run=`, `/api/progress`, `/api/bots`,
`/api/log?hours=`, `/api/server?hours=`, `/api/spots?hours=`, `/api/reports`, `/api/questions`.

`/api/spots` powers the "Best exp per hour" section: top visits, a per-spot leaderboard and each
bot's best spot, from the host's spot visit lines. Visits under `MIN_BEST_MINUTES` (2 min, a
constant in `serve.py`) are ignored for "best". The monster hunted is not in those lines.

Data not in the logs is marked unavailable on its panel: ping (request-to-reply latency stands
in), disconnects and timeouts, and per-bot logout levels.
