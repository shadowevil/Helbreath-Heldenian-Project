# HH-0649: bot host (simulated players)

*Design plan, 2026-12-05. Rulings d-147 to d-152 (`.claude/docs/decisions/git-tickets-workflow.md`). Evidence with file:line: `hh-0649-bot-host/research.md` (read it before building any part).*

## What it is

A separate C++20 program, `sources/bot_host/`, that runs on the server machine and plays up to a few hundred real characters through the player protocol. It connects to a server socket that admits only local peers holding the shared secret. Bots are real `bot-NNNNNN` accounts saved like players. They come and go on a sine wave, finish their task before leaving, and log out inside a building in their own town. They report what a player would notice. Settings live in `bots.json`.

## Parts

1. **Server admission hook** (the only server change). A third listener beside game and login in `start_listening()` (`wmain.cpp:398-418`), opened only when `bots.enabled` is true in `server.local.json` and never when player.db says PROD. It binds to 127.0.0.1 and checks the peer is loopback. The server sends a 16-byte challenge, and the bot answers with its bot protocol version, its role and HMAC-SHA256(challenge, role) keyed by the secret, compared in constant time. Any failure is refused with one rate-capped security log line. A bot flag then rides on the connection, the pending entry and the client. It skips the per-IP cap and the creation limit, admits only `^bot-[0-9]{6}$` accounts on this channel, and refuses bot- accounts on the normal ports. Handlers and saves are unchanged.
2. **Secret.** 32 random bytes generated on first start into `game/server/bots/bot_secret.key`, protected from deploy, never committed, printed or logged.
3. **Bot host core.** Shared/ only (frame format and cipher in `asio_socket.h`, packet structs, build proof). Its own network thread modelled on `client/net_link.cpp`. Login is LoginRequest, then EnterGame, then RequestInitPlayer. Keepalives and motion are paced like a real client (`packet_guard.cpp`).
4. **World model.** Reads map tile files and world.db read-only. Its own A* pathing (neither side has real pathfinding). Building entrances come from `map_teleport_locations`.
5. **Behaviours.** Weighted types (hunter, party hunter, trader, shopper, banker, crusader, idler) with maps and level ranges. Each is a small state machine with a "finish current task" exit.
6. **Population.** The target is midpoint + amplitude x sin(2 pi t / period + phase), plus jitter, limited by logins per minute. A bot over the target finishes its task, walks to the nearest own-town building, stands untouched for 11 s or more, then disconnects (the server saves it; `forced_logout.cpp`).
7. **Reports.** Each bot notes refusals, kicks, getting stuck, missing replies and impossible state. The host also watches `audit_events` and `gamelogs/`. Output goes per the answer to question 5.
8. **bots.json.** Generated with defaults at `game/server/bots/bots.json` on first run, kept and protected from deploy (d-006 pattern). Sections:
   - `server`: host, port and secret path.
   - `accounts`: prefix, digits, start and pool size.
   - `population`: min, max, period, phase, jitter, logins per minute.
   - `behaviours`: weights, maps, level ranges.
   - `logout`: buildings, idle seconds, task timeout.
   - `reports`.
   - `safety`: allowed environments.

## Build order (each its own ticket, blocking in order)

1. Admission hook and secret (server, security-sensitive: Opus author and reviewer).
2. Bot host skeleton: bots.json, the handshake, login of one bot, keepalive, clean logout.
3. World model and A*, then walking and doors.
4. Population wave and indoor logout.
5. Behaviours, one ticket each: hunt, party, trade/shop/bank, crusade.
6. Bug detection and reports.
7. Scale run: 200 bots on DEV. Measure the tick time and fix hot spots.

## Open questions (user)

1. Environments: DEV only, or DEV and TEST?
2. Bot character names: what pattern? No hyphen is allowed, and players see these names.
3. May bots trade, party and fight real players?
4. May the bot host use the project logging library (today limited to client and server)?
5. Reports: files under `game/server/bots/reports/`, or filed automatically as HH- tickets?

## Not verified

Account deletion cascades, the bank deposit path, and 200-bot capacity (nothing measured).
