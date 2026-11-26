# Decisions: action system and time

## d-043 SDL's entity framework on SQLite, three databases, configuration in JSON

- Date: 2026-11-26.
- Quote: "I would also like to adopt SDL's entity framework library but using SQLite. As well as the database layout. gamedata - Dynamic throw away but persisted data generated always if not found / player - accounts/player information items etc... / world - static game data localization tables etc... Then move all of the configuration into a json similar to SDL's but with our configuration."
- Decided: the server's data access moves to Helbreath-SDL's entity framework (schema models, ensure, migrations), backed by SQLite instead of MySQL. Data splits into three databases: `gamedata` (dynamic, disposable but persisted, regenerated when missing), `player` (accounts, characters, items) and `world` (static game data, localization). Server configuration moves to a JSON file shaped like SDL's, holding our settings.
- Addendum, 2026-11-26: "We can also have a logistics database like SDL's but in SQLite format" - a fourth database, `logistics`, as in SDL, on SQLite.
- Recorded in: the database/config task ticket (HH-0142).

## d-040 Action/reaction overhaul: keep today's feel, take SDL's structure

- Date: 2026-11-26.
- Quote: "We would keep our frame timings" / "This is a short delay to avoid animation canceling, good to adopt though for proper feel" / "So if we keep the feel of the action system today. But adopt the benefits of SDL's?" / "Moving to a well rounded structure instead of what we have now?" / "Outside of that, this plan sounds solid. Lets do it".
- Decided: the action command system is rebuilt as an action/reaction system on the structure in the plan (shared action table, one server pipeline for players and NPCs, typed reactions, a client controller state machine). Today's frame timings and feel stay. SDL's 100 ms post-action hold is adopted.
- Recorded in: `.claude/design/plans/action-system-overhaul.md`; the overhaul task ticket.

## d-042 Player and entity animations get a well-structured, smooth, tweakable system

- Date: 2026-11-26.
- Quote: "And player and entity animations need to become well structured instead of what they are today. We want to make sure we can make everything super smooth and tweakable as needed".
- Decided: player and NPC/entity animation is rebuilt as part of the action overhaul (d-040) into a structured system whose timings and motion can be tuned, and which plays smoothly.
- Recorded in: the animation sub-task of the overhaul task; `.claude/design/plans/action-system-overhaul.md`.

## d-041 Server time sync; the System Menu's General tab shows date, time and server time

- Date: 2026-11-26.
- Quote: "We also want to implement a time sync like SDL's has so the client always sees the server time. And in the general menu we should see a date/time and server time with seconds. Client counts on it's own, but syncs with the server every so often."
- Decided: the client keeps its own running clock of the server's time and re-syncs with the server periodically, as Helbreath-SDL does. The General tab shows the local date and time and the server time, with seconds.
- Recorded in: the time sync ticket.
