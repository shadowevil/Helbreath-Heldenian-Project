# Logging Reference

*Assessed 2026-11-23 (docs standard sect. 1): kept whole, about 5 KB. One small reference read before adding logging.*

Contents: Files - How to Include - Channel Behavior - Server Channels - Client Channels - Initialization / Shutdown.

- `bot-thoughts.md` - the bot host's thought stream (`think()` feeds memory and the log; `thoughts.py` reads it); read before adding a bot reasoning line or reading a live run's bot behaviour.

Shared logging system in `sources/dependencies/shared/log/`. Uses `std::format` and multi-channel file output.

**Client and Server targets only.** The `shared/` library itself must not depend on or use the logging system — it has no knowledge of backends or channels. If diagnostic output is needed in Shared code, use `std::printf` or standard I/O (`<cstdio>`, `<iostream>`).

## Files

Paths under `log/` are in `sources/dependencies/shared/`; `server/` and `client/` here mean `sources/server/` and `sources/client/` (the channel headers sit directly in those folders).

| File | Purpose |
|------|---------|
| `log/log.h` | **Public API** — include this to log. Provides `hb::logger::error`, `warn`, `log`, `debug` |
| `log/log_level.h` | Level constants (`error=0, warn=1, log=2, debug=3`) and `level_name()` |
| `log/log_backend.h` | `log_backend` base class — multi-channel file writer, virtual `write_console()` |
| `log/log_backend.cpp` | Implementation — timestamp formatting, per-channel + main dual-write, mutex-protected |
| `server/server_log_channels.h` | Server channel enum (15 channels: main, events, security, pvp, network, chat, etc.) |
| `server/server_log.cpp` | Server wiring — `server_log_backend` subclass routes to `ServerConsole`; the audit channels go to `logistics.db` |
| `server/db/logistics_log.h` | Chat and audit rows in `logistics.db`: queue, write, purge, `record_chat()` |
| `client/client_log_channels.h` | Client channel enum (2 channels: main, network) |
| `client/client_log.cpp` | Client wiring — console output only in `_DEBUG` builds |

## How to Include

**Basic logging (channel 0 / main)** — only need `log.h`:
```cpp
#include "log.h"

hb::logger::error("SQLite open failed: {}", sqlite3_errmsg(db));
hb::logger::warn("Unexpected value: {}", val);
hb::logger::log("Player '{}' connected", name);
hb::logger::debug("Tick took {}ms", elapsed);
```

**Logging to a specific channel** — also include the channels header and `using` declaration:
```cpp
#include "log.h"
#include "server_log_channels.h"   // or "client_log_channels.h"

using hb::log_channel;

hb::logger::warn<log_channel::security>("Swing hack: IP={} player={}", ip, name);
hb::logger::debug<log_channel::chat>("[ChatMsg] client={} size={}", client_h, size);
hb::logger::log<log_channel::events>("Player '{}' crafting '{}'", name, item);
```

## Channel Behavior

- Channel 0 (`main`) is the default when no template argument is given.
- A text channel writes to **both** its own log file and the main log file (`server.log`).
- Format: `[HH:MM:SS.mmm] [LEVEL] [channel_name] message` (channel name omitted for main).

## Server Channels (`hb::log_channel`)

| Channel | Destination |
|---|---|
| `main` | `server.log` and the console |
| `events`, `pvp`, `network`, `log_events`, `items_misc` | `events.log`, `pvpevents.log`, `xsocket.log`, `logevents.log`, `misc.log` (plus `server.log`) |
| `security`, `commands`, `drops`, `trade`, `shop`, `crafting`, `upgrades`, `bank` | **audit channels:** `logistics.db` `audit_events` only, no text file (HH-0148, d-044) |
| `chat` | packet diagnostics only, to `server.log`; delivered chat lines are `logistics.db` `chat_messages` |

**Audit channels** (`server_log.cpp`): a line is queued and the main thread writes it to `logistics.db`
(`paths.databases.logistics`) about once a second. The line goes to `server.log` under its own channel tag when the
queue does not take it: the queue is full of audit rows, or no logistics database is open (before boot opens it,
after shutdown closes it). It is also written there as `[audit:<channel>]` when its write to the database fails.
Rows still queued when the process crashes or is killed (about one second's worth) are lost; a clean shutdown writes
them. Rows older than `logistics.retention_days` (server.json, default 7) are purged at boot and hourly, every 5 s
while a backlog remains.

**Chat** is written with `hb::server::db::record_chat()` (`db/logistics_log.h`), not through the logger. A full queue
drops chat before audit lines; chat dropped that way or by a failed write is counted in `server.log` and lost, and chat
sent while no logistics database is open is dropped. The console command
`showchat [count]` prints the last lines (default 30) from `chat_messages`, with control bytes shown as `?`.

## Client Channels (`hb::log_channel`)

`main`, `network`

## Initialization / Shutdown

Already wired in both targets — do not call manually:
- **Server**: `hb::logger::initialize("gamelogs/")` in `wmain.cpp`, `shutdown()` on exit.
- **Client**: `hb::logger::initialize("logs")` in `game.cpp`, `shutdown()` on exit.
