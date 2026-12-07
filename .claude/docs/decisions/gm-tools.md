# decisions: GM tools

*Sidecar of `../decisions.md` (top index, scope rule and entry format live there; the Contents block below lists every entry). Each entry is a settled user ruling with the user's exact quote.*

## Contents (one line per entry; "Before ..." is WHEN to read it)

- d-177 /spectate refuses a target of a higher admin rank than the GM. Before changing who a GM may spectate.
- d-180 Bare /spectate starts on the first watchable player; spectating turns on admin invis; cycle controls go in the action bar. Before changing /spectate.

## d-177 /spectate refuses higher ranks

- Date: 2026-12-06.
- Quote: "Refuse higher ranks is fine" (asked whether a GameMaster may spectate a higher-ranked Administrator or Owner; refusing was the default proposed).
- Decided: a GM cannot spectate a player whose admin level is higher than the GM's own; the server refuses the start or switch.
- Recorded in: HH-0679.

## d-180 /spectate: bare command, admin invis, the action bar

- Date: 2026-12-06.
- Quotes (after testing it): "/spectate should work headless - instead of having to specify a name", "we should have reused the action bar, hiding the content", "Also going into /spectate should invoke admin invis", and "if admin invis fails, the spectate should as well".
- Decided: a bare `/spectate` starts on the first player the GM may watch. Starting a watch turns on the same admin invisibility as /invis; leaving restores the GM's earlier /invis state. If turning on admin invisibility fails, the watch does not start. The cycle controls live in the game's own action bar with its normal content hidden, not in a separate dialog (in-game mockup shown to the user before it is built).
- Recorded in: HH-0679.
