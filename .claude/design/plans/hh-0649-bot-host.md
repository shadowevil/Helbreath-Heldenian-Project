# HH-0649: bot host (simulated players)

*Design plan, 2026-12-05. Rulings d-147 to d-152 (`.claude/docs/decisions/git-tickets-workflow.md`). Evidence with file:line: `hh-0649-bot-host/research.md` (read it before building any part).*

## What it is

A separate C++20 program, `sources/bot_host/`, that runs on the server machine and plays up to a few hundred real characters through the player protocol. It connects to a server socket that admits only local peers holding the shared secret. Bots are real `bot-NNNNNN` accounts saved like players. They come and go on a sine wave, finish their task before leaving, and log out inside a building in their own town. They report what a player would notice. Settings live in `bots.json`.

## Parts

1. **Server admission hook** (the only server change). A third listener beside game and login in `start_listening()` (`wmain.cpp:398-418`), opened only when `bots.enabled` is true in `server.local.json` (off by default on every environment; d-153). It binds to 127.0.0.1 and checks the peer is loopback. The server sends a 16-byte challenge, and the bot answers with its bot protocol version, its role and HMAC-SHA256(challenge, role) keyed by the secret, compared in constant time. Any failure is refused with one rate-capped security log line. A bot flag then rides on the connection, the pending entry and the client. It skips the per-IP cap and the creation limit, admits only `^bot-[0-9]{6}$` accounts on this channel, and refuses bot- accounts on the normal ports. Handlers and saves are unchanged.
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
   - `safety`: an opt-in reminder; the server side decides (d-153).

## Build order (each its own ticket, blocking in order)

1. Admission hook and secret (server, security-sensitive: Opus author and reviewer).
2. Bot host skeleton: bots.json, the handshake, login of one bot, keepalive, clean logout.
3. World model and A*, then walking and doors.
4. Population wave and indoor logout.
5. Behaviours, one ticket each: hunt, party, trade/shop/bank, crusade.
6. Bug detection and reports.
7. Scale run: 200 bots on DEV. Measure the tick time and fix hot spots.

## Settled by the user (2026-12-05)

- d-153: any environment, opt-in by the server's host (`bots.enabled` false by default everywhere; no PROD refusal).
- d-154: character names drawn from `bot-names.json` (1000 names, generated beside bots.json, editable).
- d-155: full interaction with real players.
- d-156: reports to `game/server/bots/reports/`; the coordinator triages them into HH- tickets.
- d-157: the bot host uses hb::logger.

## Not verified

Account deletion cascades, the bank deposit path, and 200-bot capacity (nothing measured).
