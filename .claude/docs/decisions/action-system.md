# Decisions: action system and time

## d-040 Action/reaction overhaul: keep today's feel, take SDL's structure

- Date: 2026-11-26.
- Quote: "We would keep our frame timings" / "This is a short delay to avoid animation canceling, good to adopt though for proper feel" / "So if we keep the feel of the action system today. But adopt the benefits of SDL's?" / "Moving to a well rounded structure instead of what we have now?" / "Outside of that, this plan sounds solid. Lets do it".
- Decided: the action command system is rebuilt as an action/reaction system on the structure in the plan (shared action table, one server pipeline for players and NPCs, typed reactions, a client controller state machine). Today's frame timings and feel stay. SDL's 100 ms post-action hold is adopted.
- Recorded in: `.claude/design/plans/action-system-overhaul.md`; the overhaul task ticket.

## d-041 Server time sync; the System Menu's General tab shows date, time and server time

- Date: 2026-11-26.
- Quote: "We also want to implement a time sync like SDL's has so the client always sees the server time. And in the general menu we should see a date/time and server time with seconds. Client counts on it's own, but syncs with the server every so often."
- Decided: the client keeps its own running clock of the server's time and re-syncs with the server periodically, as Helbreath-SDL does. The General tab shows the local date and time and the server time, with seconds.
- Recorded in: the time sync ticket.
